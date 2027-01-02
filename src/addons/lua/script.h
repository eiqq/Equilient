#pragma once
// 패키지 하나가 게임에서 도는 동안: Lua 상태와 가두기, 본체가 부르는 자리. Lua 에서 보이는 것은 docs/ADDONS.md 에 모두 적혀 있다
//   가두기: 파일, 운영 체제, 디버그 라이브러리가 없고 (lua_library.cpp), 글이 아닌 코드는 읽지 않고, 시간과 메모리에 한도가 있다
//   본체의 포인터는 Lua 에 주지 않는다. 내준 함수는 이 상태의 주인(Script)을 통해서만 본체에 닿는다
#include "loader.h"
#include "../../crypto.h"
#include "../../entity_look.h"
#include "../../gui.h"
#include "../../hud.h"
#include "../../view_clock.h"
#include "../../http.h"
#include "../../../third_party/lua/lua.h"
#include "../../../third_party/lua/lauxlib.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <variant>

namespace mc {
class BlockGroup;
class Game;
class KeyBinds;
class Screen;
struct GhostBlock;
struct ItemStack;
struct Options;
struct RecordingProgress;
class Recording;
}

namespace mc::packet { struct PlayerInfo; }
namespace mc::addons::lua {

constexpr int kCallMs = 100, kLoadMs = 2000;  // 본체가 한 번 부를 때와 처음 읽을 때 쓸 수 있는 시간
constexpr int kErrors = 10, kEvery = 1000;    // 이만큼 틀리면 끈다 · 이 명령 수마다 시간을 본다
constexpr std::size_t kMemory = 64u << 20, kSaved = 1u << 20, kDraws = 4096, kLogLines = 5000, kHandlers = 64;
constexpr std::uint64_t kAssetBytes = 16u << 20;
constexpr std::size_t kSendBytes = 256u << 10, kBlock = 64u << 10;  // 1초에 서버로 보낼 수 있는 양 · 이만큼 큰 메모리를 달라고 하면 시간을 본다
constexpr int kPicture = 512, kPictures = 8, kScanSide = 128, kFound = 4096, kIds = 64;
constexpr std::uintmax_t kStored = 64u << 20;                         // file 로 둘 수 있는 양
constexpr std::size_t kWrite = 1u << 20, kRead = 16u << 20;           // 1초에 file 로 쓸 수 있는 양 (save 와 같다) · 한 번에 읽을 수 있는 양
constexpr std::size_t kData = 1u << 20;                               // crypto 와 bytes 가 한 번에 다루는 양
constexpr int kRay = 256;                                             // world.ray 의 길이
constexpr std::size_t kLooks = 4096, kName = 256;                     // entity.look 의 규칙 수 · 이름표 하나의 바이트
constexpr std::size_t kMarks = 1024, kLetters = 8192, kStacked = 8192;  // 세계에 한 번에 그리는 도형, 글자, 블록
constexpr std::size_t kGroups = 64, kGrouped = 1u << 20, kGroupSections = 4096;  // client.blocks: 묶음의 수, 그 블록의 수, 블록이 든 16칸 구역의 수 (하나에 8 KB)
constexpr int kWrites = 16, kStoredFiles = 1024, kSaid = 20;          // 1초에 쓰는 횟수 · 파일의 수 · 1초에 보내는 채팅

class Script;
class View;
extern Running* runningHead;
class Page;
struct Colors;
struct Changes;
struct Art;
struct Film;    // script_video.cpp
struct Thumbs;
struct Tone;    // script_sound.cpp
using Clock = std::chrono::steady_clock;
inline double seconds() { return ViewClock::now(); }  // 카메라와 소리가 움직이는 시계
struct Transition {
    double from = 1, to = 1, start = 0, duration = 0;
    bool smooth = true;
    double at(double now) const {
        if (!duration || now >= start + duration) return to;
        const double t = std::clamp((now - start) / duration, 0., 1.);
        return from + (to - from) * (smooth ? t * t * (3 - 2 * t) : t);
    }
    bool resting(double rest, double now) const { return to == rest && now >= start + duration; }  // 아무것도 하지 않는다
};
struct Adjustments {
    struct Drawer { int fn = LUA_NOREF; std::uint64_t order = 0; };  // 그리는 함수와 그것을 건 차례
    struct Part {
        int dx = 0, dy = 0, visibility = 0;
        float scale = 1, opacity = 1;
        Drawer drawers[3];  // 대신, 바로 앞, 바로 뒤
    };
    struct Bar { int side = 0, height = 0; bool shown = true; Drawer drawer; };
    std::array<Part, HudParts::Count> parts{};
    std::map<int, Bar> bars;  // hud.bar. 열쇠는 HudParts::Rows 에 만든 차례를 더한 것
    Drawer debug;             // hud.debug
    const Drawer* drawer(int id) const {  // id: HudParts 의 번호. 없거나 감춘 줄이면 nullptr
        const Drawer* d = nullptr;
        if (id < HudParts::Rows) d = &parts[std::size_t(id % HudParts::Count)].drawers[id / HudParts::Count];
        else if (const auto it = bars.find(id); it != bars.end() && it->second.shown) d = &it->second.drawer;
        return d && d->fn >= 0 ? d : nullptr;
    }
    bool hud = false, wheel = false, filter = false, unsignedChat = false, record = false, again = false;
    int history = 100, sent = 100;
    WindowHost::Habits window;
    bool bar = true;  // 창 위의 세션 줄
    int serverColumns = 1, backgroundFps = 0, serverSort = 0, serverRecent = 0;
    std::uint64_t sortOrder = 0;
    bool serverAddress = false, serverPreview = false, confirmLeave = false, barePacks = false;
    std::string language, brand;
    std::uint64_t languageOrder = 0, brandOrder = 0;
    struct Tint { std::uint32_t color; std::uint64_t order; };
    struct Camera {  // script_camera.cpp. 월드를 떠나면 처음으로 돌아간다
        Transition zoom, fov, mouse, light{0, 0}, fog;
        bool automatic = true;    // 줌만큼 마우스를 늦춘다
        ViewTweaks view;          // 서서히 바뀌지 않는 것들. 빛과 안개의 거리는 위의 값을 쓴다
        std::uint64_t order = 0;  // 카메라의 자리를 정한 차례. 애드온이 여럿이면 나중 것이 이긴다
        std::uint64_t timeOrder = 0, weatherOrder = 0;  // 보이는 시각과 날씨도
        std::map<int, Tint> tints;                      // [블록 상태] world.tint (script_blocks.cpp)
        std::uint64_t tinted = 0;                       // 그것을 마지막으로 바꾼 차례
        bool resting(double now) const;
    } camera;
};
using Drawing = std::vector<std::function<void(GuiGraphics&)>>;
struct DrawingBudget {
    std::uint64_t letters = 0, tiled = 0, retained = 0;
    std::size_t calls = 0, maxCalls = kDraws, maxLetters = 65536;
    Clock::duration spent{};  // 이 애드온의 함수 안에서 쓴 시간
};
struct Picture {  // client.picture 가 만든 그림. Lua 의 userdata 안에 점들과 함께 있어 메모리 한도에 든다. Lua 는 그 속을 보지 못한다
    int width, height, number;  // number: 이 애드온의 몇 번째 그림인가. 올릴 때의 이름에 든다
    int shown;                  // 마지막으로 올린 화면(View::serial). 장면이 바뀌면 다시 올린다
    unsigned tick;
    bool dirty;
    std::uint8_t* pixels() { return reinterpret_cast<std::uint8_t*>(this + 1); }  // RGBA, 위에서부터
};
struct Mark {  // 세계에 그릴 것 하나 (world 의 w). 블록은 수천 개라 GhostBlock 으로 따로 모은다
    enum Kind { Line, Box, Text, Image, Item, Group } kind;
    double a[3], b[3];
    std::uint32_t color, fill;  // fill: Box 를 채울 색. 0 이면 테두리만
    float size;                 // 선의 굵기, 글과 아이템의 크기, 그림의 너비
    bool top;                   // 벽에 가려지지 않는다
    StyledText text;
    std::string image;          // 그림: 올려 둔 이름
    float height, uv[4];        // 그림: 높이, 쓸 조각 (u0 v0 u1 v1)
    int facing;                 // 그림이 바라보는 쪽 (Direction). 음수면 언제나 카메라를 본다. 아이템은 0 이면 uv 의 앞 셋이 도는 각이다
    int light;                  // 아이템의 빛
    int bottom, high;           // 블록 묶음에서 보일 층
    std::shared_ptr<struct Thing> thing;  // 아이템과 그 모델 (script_shapes.cpp)
    std::shared_ptr<BlockGroup> group;
};

struct Running {  // 게임에서 도는 패키지 하나. 한 번 생기면 프로그램이 끝날 때까지 있다
    explicit Running(Loaded& p, bool worker = false);  // worker: 일꾼의 것. 게임에 붙지 않고, 세고 적는 데에만 쓴다
    ~Running();
    Running(const Running&) = delete;

    Loaded& package;
    const bool worker;
    Running* next = nullptr;
    std::unique_ptr<Script> script;       // 첫 장면에서 만들어 다시 읽기(F3+T)나 끝까지 간다
    std::vector<View*> views;             // 살아 있는 화면들 (로비, 접속). 맨 뒤가 지금 것
    bool stale = false;                   // 다음 장면을 만들 때 디스크에서 다시 읽는다
    int generation = 0;                   // 다시 읽을 때마다 커진다. 올려 둔 그림과 소리의 이름에 든다
    bool joined = false, greet = false;   // 월드에 있다 · 월드 안에서 다시 읽었으니 join 을 한 번 더 알린다
    bool due = true;                      // 틱이 지났다. HUD 를 다시 그리게 한다
    bool screen = false;                  // 접속이 틱마다 알려 주는 것: 화면이 떠 있는가, 시점
    bool front = true;                    // 지난 틱에 게임 창이 앞에 있었다
    int camera = 0;
    // Lua 가 시킨 일. 본체가 그 일을 할 수 있는 자리에서 한다
    std::vector<std::variant<Hud::ChatLine, std::function<void(Hud&)>>> shows;            // 채팅, 제목, 액션바 (View::frame)
    std::vector<std::pair<std::string, std::string>> sends;  // 서버로 보낼 추가 신호 (접속이 부른 동안)
    std::vector<std::function<void(ParticleEngine&)>> puffs;  // particles.spawn (Link::flush)
    int spawned = 0;                                          // 지난 틱의 끝부터 뿌린 입자
    std::vector<std::string> says;                           // client.chat. 채팅을 받는 도중에 보내지 않게 미룬다
    std::optional<int> look;
    std::set<std::string> channels, sounds;  // net.on 으로 듣는 것 · 소리 장치에 맡긴 파일
    const std::set<std::string>* audience = nullptr;  // 앞에 있는 접속의 서버가 듣는다고 알린 채널
    bool setup = false;                      // 월드에 들어가기 앞의 접속 설정 단계에서 온 신호를 다루는 중이다
    std::size_t lines = 0;                   // 로그에 적은 줄
    int played = 0;                          // 이 1초에 낸 소리
    Clock::time_point since;
    std::vector<std::shared_ptr<Tone>> tones;  // sound.play 가 낸 것 가운데 아직 나거나 곧 날 것
    std::map<int, Transition> ducks;         // sound.volume 으로 줄여 둔 분류 (SoundSource)
    bool arriving = false;                   // join 을 알리는 중부터 첫 틱까지. 프록시가 서버를 바꾸면 그사이에 장면을 새로 짓는다
    std::size_t sent = 0;                    // 이 1초에 서버로 보낸 양
    Clock::time_point sentAt;
    unsigned ticks = 0;                      // 지나간 틱. 세계에 그린 것과 그림은 틱마다 한 번만 새로 한다
    std::shared_ptr<Film> film;              // video.play. 서버를 떠나거나 다시 읽거나 꺼지면 끝난다
    std::deque<Clock::time_point> requests;
    std::vector<std::weak_ptr<void>> workers;
    std::shared_ptr<Thumbs> thumbs;          // video.thumbnail
    bool noVideo = false;                    // 플레이어가 영상을 거절했다. 게임을 끌 때까지
    std::set<std::string> noWeb;             // 거절한 호스트도
    KeyBinds* keys = nullptr;                // input 이 누른 키가 있는 곳. 붙은 화면이 있는 동안에만
    std::set<int> holds;                     // input.hold 로 누르고 있는 동작 (KeyBinds 의 번호)
    std::set<int> taps;                      // 움직임을 한 번 읽을 때까지
    int actions = 0, placements = 0;
    int said = 0, writes = 0;                // 이 1초에 보낸 채팅 · file 로 쓴 횟수와 양
    std::size_t wrote = 0;
    Clock::time_point saidAt, wroteAt;
    Adjustments changes;
    Clock::time_point opened, informed;
    unsigned changesSent = 0;
    void refresh(bool send = true);
    void commands();
    void hooks();
    struct Rule { bool hide = false; double scale = 1; };
    std::map<std::string, Rule> particles;
    struct Styled { EntityLook look; Uuid uuid{}; };              // uuid: 번호에 건 것이면 그때 그 번호이던 엔티티
    std::map<std::variant<int, std::string>, Styled> looks;      // entity.look: 번호, "minecraft:종류", 소문자로 적은 플레이어 이름, "*"
    void dropLooks();                                       // 틱마다: 사라진 엔티티의 번호에 건 것
    void updateHud(Hud& hud);
    void leave();
    void tuneSounds();                                     // 틱마다: 기다리던 소리를 내고 끝난 것을 버린다
    void silence(bool placed = false);                     // 낸 소리를 멈추고 줄여 둔 것을 돌려준다. placed 면 자리가 있는 소리만 멈춘다
    std::vector<std::string> chosen;                       // 지난번에 본 제 설정의 값 (package.options 의 차례). "setting" 을 듣는 동안에만
    std::vector<std::string> settings() const;
    void watchSettings();                                  // 틱마다: 바뀐 것을 알린다
    void carryCamera();                                    // 틱의 처음에: 놓아 둔 카메라의 지난 자리. 죽었으면 놓는다

    View* view() const { return views.empty() ? nullptr : views.back(); }
    void release();                                        // input 이 누르고 있던 것을 모두 뗀다
    void lift(int key);                                    // 그 가운데 하나. 다른 애드온이 누르고 있으면 그대로 둔다
    void start();                                          // Lua 상태를 새로 만들고 main.lua 를 돌린다
    std::uint64_t tell(Component line);                             // 이 플레이어만 보는 채팅 한 줄
    void say(const std::string& text);                     // 애드온의 이름을 붙여 빨갛게
    void log(const std::string& text);
    void announce(const std::string& channel = {});        // minecraft:register. 비우면 듣는 것 모두
};

inline constexpr const char* kEvents[] = {"join", "leave", "dimension", "tick", "draw_hud", "chat", "key", "draw_world", "stop", "wheel", "control", "slot", "screen", "screen_closed", "sound", "chat_send", "tooltip", "draw_item", "attack", "use", "break", "entities", "block_entities", "chunks", "title", "toast", "session", "session_chat", "session_title", "session_menu", "focus", "turn", "screen_key", "screen_click", "screen_drag", "screen_wheel", "transfer", "screenshot", "screenshot_saved", "suggest", "setting", nullptr};  // Script::Event 의 차례대로
struct ScreenLock {
    static inline int depth = 0;
    ScreenLock() { ++depth; }
    ~ScreenLock() { --depth; }
};
struct Hire {  // 일꾼 하나 (worker.start). 게임 스레드와 일꾼의 스레드가 함께 본다
    static constexpr std::size_t kQueue = 64u << 20;
    struct Pipe {
        std::deque<std::string> items;  // ValuesCopy 로 싼 값 하나씩
        std::size_t bytes = 0;
        bool room(std::size_t more) const { return items.empty() || bytes + more <= kQueue; }
        void put(std::string one) { bytes += one.size(), items.push_back(std::move(one)); }
        std::string take() {
            std::string one = std::move(items.front());
            bytes -= one.size(), items.pop_front();
            return one;
        }
    };
    std::mutex lock;  // 아래 넷을 지킨다
    std::condition_variable wake;
    Pipe in, out;     // 일꾼에게 · 일꾼에게서
    bool ended = false;
    std::string why;  // 끝난 까닭
    std::atomic<bool> stop{false};
    std::filesystem::path home;
    std::thread thread;
    int fn = LUA_NOREF;  // 알릴 함수. 게임 스레드만 본다
    void quit() { { const std::lock_guard guard(lock); stop = true; } wake.notify_all(); }
    ~Hire() { quit(); if (thread.joinable()) thread.join(); }
};

class Script {
public:
    enum Event { Join, Leave, Dimension, Tick, Draw, Chat, Key, World, Stop, Wheel, Press, Slot, ScreenEvent, Closed, Sound, Send, Tooltip, Item, Attack, Use, Break, Entities, BlockEntities, Chunks, Title, Toast, Session, SessionChat, SessionTitle, SessionMenu, Focus, Turn, ScreenKey, ScreenClick, ScreenDrag, ScreenWheel, Transfer, Screenshot, ScreenshotSaved, Suggest, Setting, Events };
    Script(Running& owner, std::shared_ptr<Pack> files);
    Script(Running& owner, std::shared_ptr<Pack> files, Hire& hire);  // 일꾼: 제 스레드에서 만들고 돌리고 버린다. 게임은 만지지 못한다
    ~Script();
    Script(const Script&) = delete;

    Running& owner;
    const std::shared_ptr<Pack> files;
    Hire* const hire = nullptr;                         // 일꾼이면 제 일
    std::map<int, std::shared_ptr<Hire>> hires;         // worker.start 로 쓴 일꾼들
    void hear();                                        // 그들이 보낸 것을 알린다
    int heard = 0;                                      // 마지막으로 들은 일꾼
    std::vector<std::shared_ptr<struct Tape>> tapes;     // 일꾼이 연 녹화 (script_replay.cpp)
    std::filesystem::path home() const;                 // 인스턴스의 게임 폴더. 아직 없으면 빈 길
    std::array<std::vector<int>, Events> handlers;      // client.on 으로 건 함수들 (레지스트리의 자리)
    std::vector<int> choices;                           // 떠 있는 세션 메뉴에서 부를 함수들
    int asked = 0;                                      // 그 메뉴의 번호. 메뉴가 바뀌거나 다시 읽으면 옛 줄은 아무 일도 하지 않는다
    std::map<std::string, std::vector<int>> listeners;  // net.on
    bool off = false;                // 꺼졌다. 다시 읽을 때까지 부르지 않는다
    bool inKey = false, gesture = false;
    std::function<void()> afterClose;
    std::vector<std::function<void()>> later;  // 지금 부른 것이 끝난 다음에 할 일 (게임의 단추 누르기)
    void finish();
    std::shared_ptr<const double> retry;              // key 를 다루는 중 (client.copy 는 이때만)
    bool inClick = false, fromPause = false, stopping = false, stopped = false, processing = false, closing = false;
    Page *page = nullptr, *layer = nullptr;
    struct Local {
        int run = LUA_NOREF, complete = LUA_NOREF;
        std::shared_ptr<const Component> help, usage;
        std::uint64_t order = 0;
        bool warned = false;
    };
    std::map<std::string, Local> commands;
    std::map<std::string, int> offers;
    std::set<std::string> requiring;
    bool busy = false, runningCommand = false;
    struct Incoming { const Component& body; const ChatInfo& info; const std::string& sender; ChatEdit& edit; };
    Incoming* incoming = nullptr;
    const Image* shot = nullptr;
    std::uint64_t shotNumber = 0;
    std::shared_ptr<struct PictureData> received;
    std::vector<std::shared_ptr<PictureData>> decoding;
    struct Encoding { std::shared_future<std::optional<std::string>> data; int fn; };
    std::vector<Encoding> encoding;  // shot:bytes
    void pollShots();
    std::shared_ptr<struct Web> web;
    std::string* borrowed = nullptr;
    Clock::time_point until() const { return deadline; }
    void detachLayer();
    std::unique_ptr<Screen> pending;
    void stop(bool end);
    void settle();
    void closeScreen();
    void forget(int ref) { if (ref >= 0) luaL_unref(L, LUA_REGISTRYINDEX, ref); }
    struct Canvas* canvas = nullptr; // hud 를 다루는 중이면 그리는 곳
    int pen = LUA_NOREF;
    std::shared_ptr<Changes> changes;
    std::shared_ptr<Art> art;
    unsigned redraw = 0;
    bool drawingItem = false, redrawNext = false, refreshTooltip = false;
    int stacks = LUA_NOREF;             // hud 에 넘기는 g
    std::vector<Mark>* sketch = nullptr;  // world 를 다루는 중이면 그린 것이 쌓이는 곳
    std::vector<GhostBlock>* stack = nullptr;  // 그 가운데 블록
    int states = LUA_NOREF;          // 글로 적은 블록 -> 상태 번호. 같은 글을 다시 풀지 않게
    std::map<int, std::shared_ptr<BlockGroup>> groups;  // client.blocks 로 만든 것들
    struct Taped { std::weak_ptr<Recording> on; std::shared_ptr<RecordingProgress> progress; };
    std::map<int, Taped> recordings;    // replay.record 로 켠 것들. on: 접속이 끝나면 없다. 다른 탭에 있어도 그것을 멈춘다
    int handles = LUA_NOREF;         // 그 번호 (녹화는 음수) -> Lua 의 손잡이. 약한 표라 Lua 가 버리면 사라진다
    int brush = LUA_NOREF;           // world 에 넘기는 w
    bool through = false, smooth = false;  // w:through, w:smooth
    std::map<int, std::shared_ptr<FilmOrder>> films;  // session:export 로 켠 것들. 번호 -> 영상
    bool shooting = false;           // 영상의 한 장을 정하는 중이다 (FilmOrder::frame)
    void cutFilms(bool all) {  // all: 적는 일만 남은 것까지. 아니면 그 세션을 떠나 더 찍지 못하는 것만
        for (auto& f : films) if (all || f.second->state == FilmOrder::kExporting) {
            if (f.second->state == FilmOrder::kExporting || f.second->state == FilmOrder::kSaving) f.second->fail("cancelled");
            f.second->frame = nullptr;  // 이 스크립트의 함수다
        }
    }
    std::size_t letters = 0;         // 이 장면의 세계에 적은 글자
    float partial = 1;               // 프레임마다 도는 world 안에서: 엔티티의 자리를 이만큼 보간해 준다
    int names = LUA_NOREF;           // 블록 종류마다의 이름 (world.block 이 같은 글을 다시 만들지 않게)
    int drawn = 0;                   // 그 가운데 client.picture 로 만든 수
    std::vector<Picture*> pictures;  // client.picture 로 만든 것들. 레지스트리가 잡고 있어 상태를 닫을 때까지 있다
    std::size_t used = 0;            // 쓰고 있는 메모리
    std::optional<std::string> kept; // save 의 지금 내용. 처음 물을 때 디스크에서 읽는다
    std::filesystem::path store;     // 그것을 적을 파일
    bool unsaved = false;            // 아직 디스크에 적지 않았다 (flush)
    Clock::time_point wrote;
    lua_State* thread = nullptr;     // 지금 도는 스레드. 코루틴 안이면 그 코루틴

    int errors = 0;                  // 지금까지 난 오류
    std::shared_ptr<const void> alive;  // hud.toast 가 띄운 알림은 이것이 없어지면 함께 사라진다. 처음 띄울 때 생긴다

    bool wants(Event e) const { return !off && !handlers[e].empty(); }
    // 디스크를 기다린 시간은 애드온이 쓴 것이 아니다 (백신이 쓰기를 붙잡는 일이 있다). 한 번의 부름에서 1초까지 빼 준다
    struct Waiting {
        Script& s;
        const bool outer;
        explicit Waiting(Script& script) : s(script), outer(!s.waiting) { if (outer) s.waiting = Clock::now(); }
        ~Waiting() {
            if (!outer) return;
            const auto took = std::min(Clock::now() - *std::exchange(s.waiting, std::nullopt), s.slack);
            s.slack -= took, s.deadline += took, excused += took;
        }
        Waiting(const Waiting&) = delete;
    };
    static constexpr Clock::duration kSlack = std::chrono::seconds(1);
    static inline thread_local Clock::duration excused{};                               // 지금까지 빼 준 것을 모두 더한 것
    static Clock::time_point now() { return Clock::now() - excused; }      // 빼 준 동안에는 가지 않는 시계. 사건 하나를 듣는 함수가 여럿이면 이것으로 남은 시간을 나눈다 (left)
    bool late() const { if (hire) return hire->stop; const auto now = Clock::now(); return now - (waiting ? std::min(now - *waiting, slack) : Clock::duration::zero()) >= deadline; }
    // Lua 의 명령을 거치지 않는 긴 일(패턴 찾기, 큰 메모리, 코루틴으로 넘어가기)이 묻는다. look 이 거짓이면 시계는 보지 않는다.
    // 늦었으면 이번 부름은 시간을 다 쓴 것이고, 지금 도는 스레드는 바로 다음 명령에서 멈춘다. 오류를 pcall 로 삼켜도 이어 가지 못한다
    bool overdue(bool look = true) {
        if (!spent && look && late()) spent = true;
        if (spent && thread) lua_sethook(thread, hook, LUA_MASKCOUNT, 1);
        return spent;
    }
    void check(lua_State* l) { if (overdue()) luaL_error(l, "took too long"); }
    std::string file(const std::string& path, std::uint64_t most) const;  // 꾸러미 안의 파일. 없거나 크면 예외

    // 본체에서 Lua 로 들어가는 문은 이것 하나다. body 는 보호된 채로 돌고, 시간이 한도를 넘거나 오류가 나면 거짓
    template <class F> bool call(F&& body, int ms = kCallMs) {
        using Body = std::remove_reference_t<F>;
        return guarded([](lua_State* l) -> int {
            try {
                return (*static_cast<Body*>(lua_touserdata(l, 1)))(l), 0;
            } catch (const std::exception& e) {
                lua_pushstring(l, e.what());
            }
            return lua_error(l);
        }, &body, ms);
    }
    // 한 사건을 듣는 함수가 여럿이면 그 시간을 나눠 쓴다. 함수를 많이 걸어 한도를 늘리지 못한다
    static int left(Clock::time_point since) { return std::max(0, kCallMs - int(std::chrono::duration_cast<std::chrono::milliseconds>(now() - since).count())); }
    template <class Push> void fire(Event e, Push&& push) {  // push: 인자를 쌓고 그 수를 준다
        const auto since = now();
        for (std::size_t i = 0; i < handlers[e].size() && !off; i++)
            call([&](lua_State* l) { lua_rawgeti(l, LUA_REGISTRYINDEX, handlers[e][i]), lua_call(l, push(l), 0); }, left(since));
    }
    void fire(Event e) { fire(e, [](lua_State*) { return 0; }); }

private:
    lua_State* L = nullptr;
    Clock::time_point deadline;
    std::optional<Clock::time_point> waiting;  // 디스크를 기다리기 시작한 때
    Clock::duration slack = kSlack;            // 이번 부름에서 더 빼 줄 수 있는 시간
    int limit = kCallMs;
    bool spent = false;
    std::set<std::string> told;  // 플레이어에게 이미 알린 오류

    void birth();
    bool guarded(lua_CFunction body, void* arg, int ms);
    void failed(int status);
    void report(const std::string& whole);  // 오류를 로그에, 처음 보는 것이면 플레이어에게도
    Clock::duration ran{};  // 시간을 다 쓴 부름이 쓴 시간. 디스크를 기다린 것은 뺀다
    void open(lua_State* l);
    static void* allot(void* self, void* block, std::size_t before, std::size_t after);
    static void hook(lua_State* l, lua_Debug*);
};

class View final : public ChatGuest {  // 장면 하나에 붙어 있는 동안. 본체의 것은 이것을 거쳐서만 본다
public:
    View(Running& on, const ChatPlace& at);
    ~View() override;
    bool settings(const Values&) override { return false; }
    void idle() override;
    bool keys(Options& options, Hud& hud) override;
    bool frame(int scale, bool seen) override;
    Tail said(const Said& m, bool fresh, int width, std::int64_t now) override;
    void row(GuiGraphics&, const HudInput&, Note&, const GuiRect&, int, int, float) override {}
    void draw(GuiGraphics& g, const HudInput& in) override;
    void filter(const Component&, const ChatInfo&, ChatEdit&) override;
    void part(int id, GuiGraphics&, const HudInput&, const GuiRect&) override;
    const DebugLines& debug();  // hud.debug 가 이 틱에 준 줄. 틱마다 처음 그릴 때 묻는다
    bool paint(GuiGraphics&, int fn, const std::function<int(lua_State*)>& push, DrawingBudget&, Drawing&, bool& smooth);
    void replay(GuiGraphics&, Drawing&);
    bool invalidated = false;
    void world(Gizmos& shapes, ModelDrawer& drawer, float partial) override;
    void spare(int key, bool down) override;
    void hover(GuiGraphics&, const Said&, int, int) override {}
    bool pressed(const MousePress&, Note*) override { return false; }
    bool dragged(double, double) override { return false; }
    void released() override {}
    void cleared() override {}

    Running& on;
    const ChatPlace at;
    int fps = 0;
    const int serial;                               // 화면마다 다른 수
    std::string texture(const Script& s, const std::string& file);  // 그릴 때 쓸 이름. 꾸러미의 그림이면 처음 쓸 때 올린다. main.lua 를 읽는 동안에는 on.script 가 아직 비어 있어 s 를 받는다
    std::string texture(Picture& p);                                // client.picture 의 그림. 이 화면에 아직 없으면 올린다
    int binding(const std::string& id) const;
    void rebind(int index, int value);
    bool down(const std::string& id, bool& known) const;  // 애드온의 키가 눌려 있는가
    const std::vector<Mark>& sketch(float partial);       // 세계에 그릴 것들. 틱이 지났거나 w:smooth 면 world 를 불러 새로 받는다
    void uploads(Script& s);                              // client.picture 가운데 그릴 것과 바뀐 것을 올린다
    const std::vector<GhostBlock>& ghosts() const;        // 그때 함께 받은 블록들
    unsigned ghostVersion() const;                        // 블록이 달라질 때마다 커진다
    std::uint32_t color(int state, int x, int y, int z);  // 위에서 본 블록의 색 (0xRRGGBB). 모르면 0xff000000 (공기, 그림을 아직 읽지 못함)

private:
    std::vector<Mark> marks;  // 지난번에 world 가 그린 것
    std::shared_ptr<struct Stacked> stacked;  // 그 가운데 블록 (script_shapes.cpp)
    bool smoothWorld = false;
    unsigned marked = ~0u;
    std::shared_ptr<Colors> colors;        // world.color 가 알아낸 것 (script_world.cpp). 처음 물을 때 생긴다
    void upload(Picture& p);
    bool film(int scale, bool seen);  // script_video.cpp. HUD 에 그린 영상의 장면이 바뀌었으면 참
    Drawing drawn;
    struct Replacement {  // HUD 의 요소를 대신하거나 앞뒤에 붙거나 줄로 쌓인 것 하나. 열쇠는 HudParts 의 번호
        Drawing drawn;
        unsigned tick = ~0u;
        std::uint64_t order = 0;
        int generation = 0;
        int width = 0, height = 0;
        GuiRect box{};
        std::uint64_t letters = 0, tiled = 0, retained = 0;
        std::size_t calls = 0;
        bool smooth = false;
    };
    std::map<int, Replacement> replacements;
    struct { unsigned tick = ~0u; std::uint64_t order = 0; DebugLines lines; } told;
    std::optional<DrawingBudget> partsBudget;
    bool smooth = false, redo = true;  // 프레임마다 다시 그린다 (g:smooth) · 틱이 지나 다시 그릴 차례다
    int width = 0, height = 0, frames = 0;
    Clock::time_point counted = Clock::now();
    std::map<std::string, std::string> uploaded;  // 꾸러미의 그림 -> 올려 둔 이름
    std::uint64_t pixels = 0;
    std::vector<int> bound;   // 애드온의 키가 KeyBinds 에서 몇 번째인가
    std::vector<bool> held;
    void record(Script& s, GuiGraphics& g);
    void key(Script* s, const std::string& id, bool pressed);
};

// ---- Lua 에 내주는 함수를 적을 때 쓰는 것 ----
inline Script& script(lua_State* l) { return **static_cast<Script**>(lua_getextraspace(l)); }
template <lua_CFunction F> int safe(lua_State* l) {  // 우리 함수가 던진 것을 Lua 의 오류로 바꾼다. Lua 의 오류는 그대로 지나간다
    try {
        return F(l);
    } catch (const std::exception& e) {
        lua_pushstring(l, e.what());
    }
    return lua_error(l);
}
struct Entry { const char* name; lua_CFunction call; };
constexpr const char* kGameModes[] = {"survival", "creative", "adventure", "spectator"};
void library(lua_State* l, const char* name, std::initializer_list<Entry> entries);  // 전역 name 에 함수의 표를 둔다. name 이 없으면 전역에 바로
std::string str(lua_State* l, int index, std::size_t most = 32767);                  // 글 인자. 너무 길면 오류
int whole(lua_State* l, int index, int least = -1000000, int most = 1000000);        // 정수 인자. 소수는 반올림한다
std::string plain(const Component& text, const Language* language);                  // script_world.cpp: 꾸밈을 뺀 글
void json(lua_State* l, int index, std::string& out);                                // script_client.cpp: Lua 의 값을 JSON 으로
void unjson(lua_State* l, const std::string& text);                                  // JSON 을 Lua 의 값으로 쌓는다
bool flush(Script& s, bool now);                                                     // script_client.cpp: save 의 내용을 디스크에. now 가 아니면 1초에 한 번만. 못 썼으면 거짓
bool pushItem(lua_State* l, const ItemStack& stack, const Language* language);      // script_world.cpp: player.item 이 주는 표. 빈 칸이면 쌓지 않고 거짓
std::uint32_t tint(lua_State* l, int index, std::uint32_t otherwise = 0xffffffff);  // script_hud.cpp: 색 인자. 0xRRGGBB 는 불투명
Picture* newPicture(lua_State* l, int w, int h);                                     // script_shapes.cpp: 빈 그림을 만들어 스택에 쌓는다
Picture* picture(lua_State* l, int index);                                           // script_shapes.cpp: client.picture 의 그림이면 그것, 아니면 nullptr
void pushLine(lua_State* l, std::uint64_t serial);
void openClient(lua_State* l);  // client, net, key, particle, setting, save, json
void openWorld(lua_State* l);   // player, world, server
void openServer(lua_State* l);  // server 가운데 서버가 화면에 보이는 것 (script_server.cpp)
void openHud(lua_State* l);     // hud 에 넘기는 g
bool screenshot(const Image& picture);
void screenshotSaved(const std::string& path);
std::shared_ptr<PictureData> decodeReceived(const std::string& bytes);
void openShapes(lua_State* l);  // world 에 넘기는 w, client.picture
void openAct(lua_State* l);     // input, screen, file, 그리고 player 와 client 에서 플레이어 대신 하는 것
void openContainer(lua_State* l);  // screen 가운데 열린 상자의 숫자 (script_container.cpp)
void openFiles(lua_State* l);
void openSessions(lua_State* l);  // sessions (script_sessions.cpp)
void openVideo(lua_State* l);   // video (script_video.cpp)
extern WebReply (*webTransport)(const WebRequest&);
void openWeb(lua_State* l);
void pollWeb(Script& s, ScreenHost& ui);
void openSound(lua_State* l);   // sound, particles (script_sound.cpp)
void openWindow(lua_State* l);  // window (script_window.cpp)
void openOptions(lua_State* l); // options (script_options.cpp)
void openWorker(lua_State* l);  // worker (script_worker.cpp)
void openJson(lua_State* l);
void openCrypto(lua_State* l);  // crypto (script_crypto.cpp)
void openBytes(lua_State* l);   // bytes (script_bytes.cpp)
void openReplay(lua_State* l);  // replay (script_replay.cpp)
Data data(lua_State* l, int index, std::size_t most = kData);  // script_bytes.cpp: 바이트 인자
void sessionEvent(const char* kind, const Tab& tab);
int pushSession(lua_State* l, const Tab& tab);  // script_sessions.cpp: sessions.get 이 주는 것
void sessionChat(const Tab& tab, const Component& text, const ChatInfo& info, const std::string& sender, const Language* language);
void sessionTitle(const Tab& tab, const char* kind, const Component& text, const Language* language);
std::vector<TabItem> sessionMenu(const Tab& tab);
void pushChat(lua_State* l, const Component& text, const ChatInfo& info, const std::string& sender, const Language* language, bool line = false);
void openControls(lua_State* l);
void openEntity(lua_State* l);  // entity (script_entity.cpp)
void lookHooks();               // 규칙이 있는 애드온이 늘거나 줄었을 수 있다: Controls::look 을 걸거나 뗀다
void openOverlay(lua_State* l);  // hud.bar, hud.debug, hud.toast (script_overlay.cpp)
void debugLines(const std::function<void(const DebugLines&)>& show);  // Controls::debug
void openCamera(lua_State* l);  // camera (script_camera.cpp)
void openBlocks(lua_State* l);  // world.tint (script_blocks.cpp)
void tidy(Script& s);           // script_shapes.cpp: Lua 가 버린 client.blocks 를 놓는다
int blockState(lua_State* l, int index);  // script_blocks.cpp: "oak_stairs[facing=east]" 를 상태 번호로. 적지 않은 속성은 처음 값
std::shared_ptr<const Dyes> dyes();       // 애드온들의 world.tint 를 모은 것. 그대로면 같은 것을 준다
Controls::Lens lens(double now);  // 애드온들의 camera 를 모은 것. Controls::lens 가 부른다
bool turned(double yaw, double pitch);  // "turn" 을 듣는 애드온이 있으면 Controls::turn
void openScreens(lua_State* l);
void openHooks(lua_State* l);
void openItems(lua_State* l);
void watchWorld(Script* s);
void batches(Script& s);
void pushTarget(lua_State* l, const HitResult& hit);
void pushSound(lua_State* l, const SoundRequest& r);  // script_sound.cpp: "sound" 와 sound.list 가 주는 표
void remember(lua_State* l, const ItemStack& stack);
ItemStack stackAt(lua_State* l, int index);
void pushData(lua_State* l, const Nbt& data, const Language* language);  // script_items.cpp: 블록 엔티티의 내용을 표로
std::size_t stackBytes(const ItemStack&);
void decorateItem(GuiGraphics&, const ItemStack&, int x, int y, const char* where);
void tooltip(GuiGraphics&, const ItemStack&, ItemLines&);
Component styled(lua_State* l, int index, std::size_t limit, std::size_t* size = nullptr);
void parts(lua_State* l, const Component& text, const Language* language);
void textField(lua_State* l, const char* key, const char* styled, const Component& text, const Language* language);  // script_text.cpp: 맨 위의 표에 글을 두 칸으로. key 에는 보이는 글자만, styled 에는 꾸민 조각들
Component readText(const Nbt& text);  // script_text.cpp: 서버가 보낸 글. 없거나 깨졌으면 빈 글
bool titleEvent(const char* kind, Component* text, int* times);
bool decorate(ScreenHost&, Screen&, const Panel&, std::shared_ptr<Screen>&);
void pushPanel(lua_State* l, const Panel& info, const std::string& title);  // script_screen.cpp: "screen" 이 받는 info
std::string keyName(int code);                                              // "a", "left.shift", "mouse.left"
bool validId(const std::string& id);
bool active(const Running& r);
inline bool titled(const Panel& info) { return info.name && std::string_view(info.name) == "title"; }  // 월드 밖에서 애드온에 보이는 화면은 이것뿐이다
bool attached(const Running& r);  // 월드에 있지 않아도 부를 수 있다
Script* peer(const std::string& id);
void clearCommands(ScreenHost&);
int module(lua_State* l);
std::string uuidText(const Uuid& id);
std::string drawable(lua_State* l, int index);  // script_hud.cpp: 그림 인자(client.picture, 영상, 꾸러미의 파일, 게임의 텍스처)를 올려 두고 그 이름을 준다. 아직 그릴 것이 없는 영상이면 빈 글
bool scene(lua_State* l, int index, std::string& name);  // script_video.cpp: 영상이면 참과 그 장면의 이름
bool mine(const Script* s, const Screen* screen);  // script_screen.cpp: 이 애드온이 연 화면인가
bool dataName(const std::string& name);          // script_file.cpp: 폴더와 파일의 이름으로 받는 글인가
bool focused(const void* window);                // script_file.cpp: 이 창이 앞에 있는가. 영상 플레이어처럼 이 창에 든 것을 눌러도 앞이다
std::optional<Uuid> uuidFrom(const std::string& text);
const std::pair<const Uuid, packet::PlayerInfo>* listed(const Game& game, const std::string& who);  // 접속자 목록에서 이름이나 UUID 로 찾은 사람
std::string optionName(lua_State* l, int index, int argument);                            // 스크립트가 바꿔도 되는 게임 설정의 이름 (script_options.cpp). 아니면 이 인자의 오류
std::string optionValue(lua_State* l, int index, const std::string& name, int argument);  // 스크립트의 값을 options.txt 의 모양으로. 게임이 받지 않는 값이면 오류
inline bool option(lua_State* l, int index, const char* name) {
    index = lua_absindex(l, index);
    lua_pushstring(l, name);
    if (lua_rawget(l, index) != LUA_TNIL) return true;
    lua_pop(l, 1);
    return false;
}
inline double range(lua_State* l, int i, double lo, double hi) {
    luaL_checktype(l, i, LUA_TNUMBER);
    const double v = lua_tonumber(l, i);
    if (!(v >= lo && v <= hi)) luaL_argerror(l, i, "number out of range");
    return v;
}
inline int integer(lua_State* l, int i, int lo, int hi) {
    range(l, i, lo, hi);
    return int(luaL_checkinteger(l, i));
}
inline double numberField(lua_State* l, int table, const char* name, double lo, double hi, double otherwise) {  // 옵션 표의 수. 틀리면 어느 칸인지 말한다
    if (!option(l, table, name)) return otherwise;
    const double v = lua_type(l, -1) == LUA_TNUMBER ? lua_tonumber(l, -1) : lo - 1;
    if (!(v >= lo && v <= hi)) luaL_error(l, "%s: a number from %f to %f is expected", name, lo, hi);
    return lua_pop(l, 1), v;
}
int sendFile(lua_State* l);  // script_file.cpp. (경로, WebFile*): 그 파일을 읽을 수 있게 열어 둔다. 읽어도 되는 곳은 file.read 와 같다
bool readSaved(Script& s, std::string& out);
bool writeSaved(Script& s);

}  // namespace mc::addons::lua
