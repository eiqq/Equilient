#pragma once
// 녹화를 처음부터 차례로 내어 주고, 다음 틱이 언제인지 안다. 세계에 넣는 것은 play_replay.cpp 가 한다
#include "recording.h"

#include <future>

namespace mc {

class Replay {
public:
    explicit Replay(const std::filesystem::path& file);  // 열 수 없으면 까닭을 말하는 예외
    [[noreturn]] static void unreadable();                // 읽을 수 없다는 예외
    const RecordingHead& head() const { return file->head; }
    double end() const { return std::min(last, shown); }  // 볼 수 있는 끝 (ms, 접속한 때부터)
    void cut(double at) { shown = at; }                   // 그 뒤에는 세계가 없다

    bool await(double seconds);          // here 가 답할 수 있을 때까지. 이만큼만 기다리고, 아직이면 거짓
    Captured* here() { return next < now.size() ? &now[next] : nullptr; }  // 다음 것. await 가 참인데 없으면 끝났거나 거기서부터 깨졌다. 틱 바로 뒤의 몸과 가방은 기다리지 않아도 있다
    void pop() { next++; }
    void rewind();

    // 이 State::Tick 을 돌릴 때 (ms). 틱은 프레임 사이에 돌아 적힌 때가 몇 ms 씩 들쭉날쭉하다. 고르게 편다. 크게 벌어지면 (멈칫, 서버를 옮김) 적힌 때를 따른다
    double due(const Captured& tick, double length) const {
        const double stamp = Reader(tick.packet.body).i32(), even = ticked + length;
        return std::min(stamp - even > 250 || stamp - even < -25 ? stamp : even, started ? last : double(head().startMs));  // 편 것이 켠 때나 끝을 넘어가지 않게
    }
    static inline double slice = .05;    // 한 프레임에 이만큼(초)까지만 돈다. 멀리 옮겨도 화면이 얼지 않는다 (검사에서 바꿔 본다)

    // 지금의 것 (ms)
    double clock = 0, ticked = 0;        // 어디까지 왔나 · 마지막 틱의 때
    bool rushing = true;                 // 옮겨 가는 중이다. 소리와 입자와 알림 없이 몰아 돈다
    bool met = false;                    // 애드온에 들어왔다고 알렸다
    bool started = false, past = false;  // 녹화를 켠 때(Own::Start)를 지났다 · 그 뒤의 것도 하나라도 넣었다
    double left = 0;                     // 마지막으로 서버를 옮기러 나간 때
    bool simple = true, skipping = false;  // simple: 등록부가 처음 받은 그대로다. 그러면 되감을 때 설정 단계를 건너뛰어(skipping) 장면을 다시 짓지 않는다
    bool hushed = false, rewound = false;  // 멈춰서 소리도 멈춰 두었다 · 옮기는 동안 처음부터 다시 돌렸다
    const void* scene = nullptr;         // 지난번에 본 장면. 새로 지은 동안의 시간은 세지 않는다
    const void* drawn = nullptr;         // 세계의 틱을 한 번이라도 돈 장면. 멈춘 채로 장면이 바뀌거나 옮겨 와도 그려지게
    std::set<std::string> missed;        // 없다고 알린 팩
    std::int64_t looked = -1;            // 지난번에 본 실제 시각
    std::string dimension;               // 애드온에 알린 차원
    std::optional<RecordedBody> body;
    std::vector<Session::PackPush> packs, given;  // 녹화한 사람이 지금 쓰는 팩 (hash 가 비었으면 아직 받는 중) · 우리가 건 팩

private:
    std::shared_ptr<RecordingFile> file;  // 푸는 스레드와 함께 쥔다
    double last = 0, shown = 1e18;       // 읽을 수 있는 끝 · cut
    std::size_t chunk = 0, next = 0;     // 다음에 읽을 덩어리 · 지금 것의 몇 번째
    std::vector<Captured> now;
    std::future<std::vector<Captured>> ahead;  // 하나 앞을 뒤에서 풀어 둔다
    void fetch();
};

}  // namespace mc
