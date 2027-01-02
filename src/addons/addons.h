#pragma once
// 애드온: 바닐라에 없는 큰 기능. 인스턴스마다 켜고 끈다 (런처의 Edit. 제작자: "인스턴스 edit에서 에드온 활성 비활성처럼 조작하게"). 처음에는 모두 꺼져 있다
// 건의가 오면 제작자가 하나둘씩 더한다
#include "addon_api.h"
#include "../bytes.h"
#include "../version.h"

#include <array>
#include <filesystem>
#include <functional>
#include <set>

namespace mc {

struct Component;
struct Language;
class Game;
class KeyBinds;
class ParticleEngine;

namespace addons {

const std::vector<const Addon*>& all();
// 기본 애드온: 쉐이더(늘 있는 기능) 말고 우리가 주는 것들. 인스턴스 밖의 폴더 하나(exe 옆의 addons)에 <id>.eqa 로 놓인다 (제작자)
//   그 파일이 없으면 어느 인스턴스에서도 보이지 않고 돌지 않는다. 함께 빌드한 것의 파일은 이름뿐이고, 크로노브레이크는 진짜 패키지다
inline std::filesystem::path shelf;                                 // 비었으면 (개발 판, 시험) 모두 있는 것으로 본다
constexpr const char* kChrono = "chronobreak";                      // GPL 이라 함께 묶지 않는다. 런처가 그 저장소에서 받아 이름뿐인 파일과 바꾼다
bool basic(const Addon& a);                                         // 기본 애드온인가
bool shelved(const Addon& a);                                       // 지금 쓸 수 있나
void stock(bool on);                                                // 모두 놓거나 모두 치운다
std::vector<std::shared_ptr<const Package>> shared(const std::string& version);  // 그 폴더의 진짜 패키지들. 켠 인스턴스에서만 돈다
std::set<std::string> usual(const std::filesystem::path& home);  // 아직 정한 적이 없는 인스턴스에서 켜 둘 것: 애드온이 되기 전부터 쓰던 것만
void enable(const std::set<std::string>& ids);                   // 게임을 켤 때 설정을 읽기 전에 한 번. 부르지 않으면 (개발 판, 시험) 모두 꺼져 있다
bool on(std::string_view id);
std::vector<std::unique_ptr<ChatGuest>> chat(const ChatPlace& at);  // 켠 것 가운데 채팅에 붙는 것들. 없으면 빈 것
std::vector<const Addon*> active();                              // 켠 것들. 함께 빌드한 것 다음에 패키지
std::unique_ptr<SceneSource> look(RenderContext& gfx);              // 켠 것 가운데 월드의 빛을 바꾸는 것. 없으면 빈 것

// 패키지 (addon_api.h 의 Package). 읽는 쪽(Loader)이 없으면 늘 비어 있다
std::vector<std::shared_ptr<const Package>> packages(const std::filesystem::path& folder, const std::string& version = MC_NAME, const std::set<std::string>& off = {});  // 런처는 고른 버전으로 본다
void load(const std::filesystem::path& folder, const std::set<std::string>& off);          // 게임을 켤 때 enable 다음에 한 번. off: 런처에서 끈 것. shared 가운데 enable 이 받은 것도 함께
bool adopt(const std::filesystem::path& from, const std::filesystem::path& folder);        // 끌어다 놓은 .eqa 나 폴더를 addons 폴더로 베낀다. 패키지가 아니면 거짓, 못 베끼면 예외
void appendResources(std::vector<std::shared_ptr<Pack>>& packs, bool top);
void reload();  // 자원을 다시 읽을 때 (F3+T)
Reconnect depart(Departure info, const Component& reason, const Language* language, bool denied = false);
std::string plain(const Component& text, const Language* language);  // 꾸밈을 뺀 글

// 서버 하나와 이어진 동안. 애드온들과 이 접속을 잇는다
struct Bridge {
    Game& game;
    const KeyBinds& keys;
    std::function<void(const Bytes&)> send;       // 추가 신호의 몸통
    std::function<bool()> screen;
    std::function<int()> camera;
    std::function<void(int)> look;
    std::function<ParticleEngine*()> particles;
};
class Link {
public:
    explicit Link(Bridge bridge);
    Link(const Link&) = delete;
    void event(Event what);
    void payload(const Bytes& body);
    void tick();
    void frame(double seconds);
    void away(bool on);

private:
    friend struct Desk;
    Bridge to;
    std::vector<std::unique_ptr<Session>> open;
    struct Lead { int id = 0, steps = 0, ahead = 0; std::uint64_t life = 0; bool known = false, asked = false; std::array<double, 3> expected{}; } mount;
    void lead(int steps, double ahead, int most);
    void release();
    template <class F> void each(F f);
};

}  // namespace addons
}  // namespace mc
