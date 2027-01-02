#pragma once
// 접속 하나를 설정 단계의 처음부터 파일로 남긴다 (애드온의 replay). 받은 패킷과 틱에, 서버가 돌려보내지 않는 내 몸과 가방을 더한다
//   파일: 머리 4096바이트 "EQRP" · 덩어리들 "EQCH" (1초쯤이 하나, 시각 넷과 gzip) · 차례표 "EQIX". 수는 모두 빅 엔디언이다
//   덩어리를 쓸 때마다 머리도 고쳐 쓴다. 그래서 도중에 꺼져도 머리만으로 길이를 알고, 차례표가 없으면 덩어리를 훑어 만든다
//   덩어리를 풀면 캡처와 같은 모양이다 (capture.h). 무엇을 적지 않는지는 recording.cpp 의 표에 있다
#include "capture.h"
#include "item_stack.h"
#include "recorded_body.h"

#include <atomic>
#include <memory>
#include <mutex>

namespace mc {

class Game;
class Interaction;
class PlayerPhysics;
struct InteractionEvent;
struct ServerData;

// State::Tick 은 번호가 틱의 차례이고 내용이 i32 ms(접속한 때부터), u8 내 몸이 움직이는 틱인가(불러오는 동안에는 아니다) 다. 그 틱의 Body 와 Item 은 바로 뒤에, 같은 덩어리에 있다. State::Own 의 번호와 내용은 이것이다
struct Own { enum Id {
    Me,    // 누가 나인가: uuid, utf 이름. 로그인 단계에만 오는데 그 단계는 적지 않는다. 접속자 목록에 모두에게 보이는 것과 같다
    Body,  // 틱을 끝낸 내 몸. 앞의 것과 다를 때만. 차례는 Recording::body
    Item,  // 가방의 한 칸: u8 칸(0~42), 나머지는 SNBT (Inventory::storedItem. 빈 칸은 {})
    Act,   // 휘두름, 캐는 금, 내가 낸 소리: InteractionEvent. 차례는 Recording::event
    Start, // 여기서 녹화를 켰다. 바로 앞에 그때의 몸과 가방 전부가 있다
    Pack,  // 서버의 팩이 화면에 걸렸다: uuid, utf 받아 둔 파일의 이름(SHA-1. 서버가 해시를 주지 않아도 있다). 이것이 없는 팩은 내가 거절했거나 쓰지 못했다
}; };

struct RecordingHead {
    static constexpr int kSize = 4096;
    std::string game, server;                      // 게임 버전 · 화면에 보이는 서버의 이름
    int protocol = 0;
    std::int64_t date = 0, index = 0;              // 1970년부터의 ms · 차례표의 자리. 0 이면 끝까지 쓰지 못했다
    int startTick = 0, startMs = 0, ticks = 0, ms = 0;  // 녹화를 켠 때 · 지금까지. 켜기 전의 것은 세계를 채우는 데만 쓴다
    struct Pack { Uuid id{}; std::string hash; };
    std::vector<Pack> packs;

    double length() const { return (ms - startMs) / 1000.0; }
    bool playable() const;
    Bytes bytes() const;
    static RecordingHead read(const std::filesystem::path& file);  // 녹화가 아니거나 모르는 형식이면 예외
    static std::string hash(std::string text);     // 소문자 SHA-1. 아니면 빈 글. 파일 이름이 되는 것이다
};

struct RecordingChunk { std::int64_t at = 0; int tick = 0, ms = 0, lastTick = 0, lastMs = 0; };

class RecordingFile {
public:
    explicit RecordingFile(const std::filesystem::path& file);
    const RecordingHead head;
    std::vector<RecordingChunk> chunks;
    std::vector<Captured> read(std::size_t chunk);

private:
    std::mutex lock;  // 앞에 시킨 것을 아직 읽는 중일 수 있다
    std::ifstream in;
    std::int64_t size = 0;
};

// 적는 스레드와 Lua 의 손잡이가 함께 본다. 접속이 끝난 뒤에도 남는다
struct RecordingProgress {
    enum Stage { Armed, Running, Saving, Saved, Slow, Full, Large, Broken, Empty };  // Saved 부터는 끝난 것이다. Empty: 내 몸이 월드에 서기 전에 끝나 파일이 없다
    static constexpr const char* kStages[] = {"armed", "recording", "saving", "saved", "the disk is too slow", "no space", "too large", "the file could not be written", "nothing was recorded"};
    std::atomic<int> stage{Armed}, last{0};  // last: 줄에 세운 데까지의 길이 (ms). 다 적지 못하고 끝났으면 적은 데까지
    std::atomic<std::int64_t> bytes{0};
    std::chrono::steady_clock::time_point begun{};  // 0초가 되는 때. 켰어도 내 몸이 아직 서지 않았으면 비어 있다
    double seconds() const;
    void turn(Stage to);  // 끝난 것은 그대로 둔다
};

class Recording {
public:
    using Progress = RecordingProgress;
    static constexpr const char *kFolder = "replays", *kEnding = ".eqr";

    Recording(const Game& game, const std::filesystem::path& folder, const std::string& server);
    ~Recording();
    Recording(const Recording&) = delete;
    static bool keeps(State state, int id);  // 적는 패킷인가. 되읽을 때에도 이것만 받는다: 남이 준 파일일 수 있다
    static std::shared_ptr<void> reserve(const std::filesystem::path& file);  // 이 이름을 맡아 둔다. 다른 탭이 먼저 맡았으면 없다
    static bool busy(const std::filesystem::path& file);  // 지금 이 이름으로 적는 중인가
    static std::string shownName(const ServerData& server, const std::string& host, bool hideAddress);

    std::shared_ptr<Progress> progress = std::make_shared<Progress>();  // 마지막으로 켠 녹화의 것. 켤 수 있으면 Armed 다
    void packet(State state, const Packet& p);                    // 처리하기 전에
    void event(const InteractionEvent& e);
    void stored(const Uuid& pack, const std::string& hash);      // 서버의 팩이 화면에 걸렸다
    void tick(bool loaded = true);                                // Game::tick 바로 앞에서. loaded: 이 틱에 내 몸이 움직인다
    void body(const Interaction& play, const PlayerPhysics& me);  // 그 틱의 조작과 움직임이 끝난 다음
    // 여기부터가 녹화다. 들어오는 중이면 내 몸이 처음 선 틱부터다. 안 되면 까닭. 적던 파일이 그대로 녹화가 된다
    //   follow: 접속은 켜지 않은 것처럼 새 파일로 계속 따라간다. 앞부분은 뒤에서 베낀다. 그것이 끝나면 또 켤 수 있다. 아니면 이것이 이 접속의 마지막 녹화다
    //   more: 앞에 시작한 녹화가 있어도 켠다
    const char* begin(const std::string& name, bool follow = false, bool more = false);
    const std::string& name() const { return title; }
    const std::string& last() const { return made; }              // 이 접속에서 마지막으로 시작한 녹화. 끝났어도 남는다
    void stop();                                                  // 도는 녹화를 마친다. 켜지 않은 것은 접속과 함께 사라진다

    // 검사에서 바꿔 본다
    static inline std::size_t waiting = 64u << 20;      // 디스크가 느려 이만큼 밀리면 거기서 끝낸다. 게임은 기다리지 않는다
    static inline std::uint64_t largest = 2ull << 30;
    static inline int patience = 30;                    // begin 이 디스크의 답을 기다리는 시간 (ms). Lua 가 한 번에 쓸 수 있는 100 ms 보다 넉넉히 짧게
    static bool (*write)(void* file, const void* data, unsigned size);
    static int writers();                               // 적고 있는 스레드의 수

private:
    friend class RecordingWriter;
    using Clock = std::chrono::steady_clock;
    struct Disk;
    struct File;
    struct Track {  // 파일 하나로 가는 것
        std::shared_ptr<Progress> progress;
        std::shared_ptr<File> file;
        RecordingChunk from;
        Writer pending;
        bool live() const { return progress->stage <= Progress::Running; }
    };
    const Game& game;
    const std::filesystem::path folder;
    const std::shared_ptr<Disk> disk;
    std::unique_ptr<Track> tape, take;  // 접속을 처음부터 따라가는 것 · 도는 녹화. 켜면 tape 가 take 가 된다
    const Clock::time_point opened = Clock::now();
    RecordingHead head;
    std::string title, made;  // begin 이 받은 이름 · 정말 시작한 것의 이름
    int ticks = 0;
    bool introduced = false;
    Bytes lastBody;
    std::set<Uuid> awaited;      // 서버가 보냈지만 아직 걸리지 않은 팩
    std::vector<ItemStack> bag;  // 마지막으로 적은 가방. 비었으면 다음 틱에 모두 적는다
    const Interaction* hands = nullptr;   // 지난 틱의 body 가 받은 것. 켜는 때의 모습을 여기서 적는다. 불러오는 동안에는 없다
    const PlayerPhysics* self = nullptr;
    std::filesystem::path asked;           // 켰지만 아직 시작하지 못한 녹화의 파일과 맡아 둔 이름
    std::shared_ptr<void> claim;
    const char* start();

    int now() const { return int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - opened).count()); }
    bool live() const { return (tape && tape->live()) || (take && take->live()); }
    bool running() const { return take && take->progress->stage == Progress::Running; }
    const char* refusal(bool more) const;
    void pack(State state, const Packet& p);
    void add(State state, int id, const Bytes& body, bool passing = false);  // passing: 도는 녹화에만. 켜기 전의 것은 세계를 채우는 데만 쓴다
    bool flush(Track& t, std::filesystem::path name = {}, std::shared_ptr<void> claim = {});  // 줄에 세웠으면 참
    void end(Track& t, Progress::Stage why);
};

// 녹화를 새로 짓는다 (일꾼의 replay.write). 틱의 번호와 시각은 여기서 다시 매기고, 팩의 목록은 지나가는 것에서 모은다. 내용은 보지 않는다: 읽는 쪽이 남이 준 파일로 여긴다
class RecordingWriter {
public:
    RecordingWriter(const std::filesystem::path& folder, const RecordingHead& like);
    ~RecordingWriter();  // finish 하지 않았으면 파일이 남지 않는다
    RecordingWriter(const RecordingWriter&) = delete;
    bool room() const;   // 디스크가 따라왔다
    void add(double seconds, State state, int id, const Bytes& body);  // 틱이면 body 는 u8 하나 (내 몸이 움직이는 틱인가)
    bool started() const { return begun; }
    void finish(const std::filesystem::path& file, std::shared_ptr<void> claim);  // Recording::reserve 로 맡은 이름. 끝나면 progress 가 Saved 나 그 뒤의 것이 된다
    const std::shared_ptr<RecordingProgress> progress = std::make_shared<RecordingProgress>();

private:
    const std::shared_ptr<Recording::Disk> disk;
    const std::shared_ptr<Recording::File> file;
    RecordingHead head;
    RecordingChunk from;
    Writer pending;
    double zero = 0;
    int ticks = 0, ms = -1;
    bool begun = false;
    void flush(const std::filesystem::path& name = {}, std::shared_ptr<void> claim = {});
};

}  // namespace mc
