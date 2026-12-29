#pragma once
// 패키지 하나가 게임에서 도는 동안: Lua 상태와 가두기, 본체가 부르는 자리. Lua 에서 보이는 것은 docs/ADDONS.md 에 모두 적혀 있다
//   가두기: 파일, 운영 체제, 디버그 라이브러리가 없고 (lua_library.cpp), 글이 아닌 코드는 읽지 않고, 시간과 메모리에 한도가 있다
//   본체의 포인터는 Lua 에 주지 않는다. 내준 함수는 이 상태의 주인(Script)을 통해서만 본체에 닿는다
#include "loader.h"
#include "../../gui.h"
#include "../../../third_party/lua/lua.h"
#include "../../../third_party/lua/lauxlib.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <optional>
#include <set>

namespace mc {
struct Options;
}

namespace mc::addons::lua {

constexpr int kCallMs = 100, kLoadMs = 2000;  // 본체가 한 번 부를 때와 처음 읽을 때 쓸 수 있는 시간
constexpr int kErrors = 10, kEvery = 1000;    // 이만큼 틀리면 끈다 · 이 명령 수마다 시간을 본다
constexpr std::size_t kMemory = 64u << 20, kSaved = 1u << 20, kDraws = 4096, kLogLines = 5000, kHandlers = 64;
constexpr std::uint64_t kAssetBytes = 16u << 20;
constexpr std::size_t kSendBytes = 256u << 10, kBlock = 64u << 10;  // 1초에 서버로 보낼 수 있는 양 · 이만큼 큰 메모리를 달라고 하면 시간을 본다

class Script;
class View;
using Clock = std::chrono::steady_clock;

struct Running {  // 게임에서 도는 패키지 하나. 한 번 생기면 프로그램이 끝날 때까지 있다
    explicit Running(Loaded& p);
    ~Running();
    Running(const Running&) = delete;

    Loaded& package;
    std::unique_ptr<Script> script;       // 첫 장면에서 만들어 다시 읽기(F3+T)나 끝까지 간다
    std::vector<View*> views;             // 살아 있는 화면들 (로비, 접속). 맨 뒤가 지금 것
    bool stale = false;                   // 다음 장면을 만들 때 디스크에서 다시 읽는다
    int generation = 0;                   // 다시 읽을 때마다 커진다. 올려 둔 그림과 소리의 이름에 든다
    bool joined = false, greet = false;   // 월드에 있다 · 월드 안에서 다시 읽었으니 join 을 한 번 더 알린다
    bool due = true;                      // 틱이 지났다. HUD 를 다시 그리게 한다
    bool screen = false;                  // 접속이 틱마다 알려 주는 것: 화면이 떠 있는가, 시점
    int camera = 0;
    // Lua 가 시킨 일. 본체가 그 일을 할 수 있는 자리에서 한다
    std::vector<std::function<void(Hud&)>> shows;            // 채팅, 제목, 액션바 (View::frame)
    std::vector<std::pair<std::string, std::string>> sends;  // 서버로 보낼 추가 신호 (접속이 부른 동안)
    struct Puff { std::string name; double pos[3], way[3]; };
    std::vector<Puff> puffs;
    std::optional<int> look;
    std::set<std::string> channels, sounds;  // net.on 으로 듣는 것 · 소리 장치에 맡긴 파일
    std::size_t lines = 0;                   // 로그에 적은 줄
    int played = 0;                          // 이 1초에 낸 소리
    Clock::time_point since;
    std::size_t sent = 0;                    // 이 1초에 서버로 보낸 양
    Clock::time_point sentAt;

    View* view() const { return views.empty() ? nullptr : views.back(); }
    void start();                                          // Lua 상태를 새로 만들고 main.lua 를 돌린다
    void tell(Component line);                             // 이 플레이어만 보는 채팅 한 줄
    void say(const std::string& text);                     // 애드온의 이름을 붙여 빨갛게
    void log(const std::string& text);
    void announce(const std::string& channel = {});        // minecraft:register. 비우면 듣는 것 모두
};

class Script {
public:
    enum Event { Join, Leave, Dimension, Tick, Draw, Chat, Key, Events };
    Script(Running& owner, std::shared_ptr<Pack> files);
    ~Script();
    Script(const Script&) = delete;

    Running& owner;
    const std::shared_ptr<Pack> files;
    std::array<std::vector<int>, Events> handlers;      // client.on 으로 건 함수들 (레지스트리의 자리)
    std::map<std::string, std::vector<int>> listeners;  // net.on
    bool off = false;                // 꺼졌다. 다시 읽을 때까지 부르지 않는다
    bool inKey = false;              // key 를 다루는 중 (client.copy 는 이때만)
    struct Canvas* canvas = nullptr; // hud 를 다루는 중이면 그리는 곳
    int pen = LUA_NOREF;             // hud 에 넘기는 g
    std::size_t used = 0;            // 쓰고 있는 메모리
    std::optional<std::string> kept; // save 의 지금 내용. 처음 물을 때 디스크에서 읽는다
    std::filesystem::path store;     // 그것을 적을 파일
    bool unsaved = false;            // 아직 디스크에 적지 않았다 (flush)
    Clock::time_point wrote;
    lua_State* thread = nullptr;     // 지금 도는 스레드. 코루틴 안이면 그 코루틴

    int errors = 0;                  // 지금까지 난 오류

    bool wants(Event e) const { return !off && !handlers[e].empty(); }
    bool late() const { return Clock::now() >= deadline; }
    // Lua 의 명령을 거치지 않는 긴 일(패턴 찾기, 큰 메모리, 코루틴으로 넘어가기)이 묻는다. look 이 거짓이면 시계는 보지 않는다.
    // 늦었으면 이번 부름은 시간을 다 쓴 것이고, 지금 도는 스레드는 바로 다음 명령에서 멈춘다. 오류를 pcall 로 삼켜도 이어 가지 못한다
    bool overdue(bool look = true) {
        if (!spent && look && late()) spent = true;
        if (spent && thread) lua_sethook(thread, hook, LUA_MASKCOUNT, 1);
        return spent;
    }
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
    static int left(Clock::time_point since) { return std::max(0, kCallMs - int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count())); }
    template <class Push> void fire(Event e, Push&& push) {  // push: 인자를 쌓고 그 수를 준다
        const auto since = Clock::now();
        for (std::size_t i = 0; i < handlers[e].size() && !off; i++)
            call([&](lua_State* l) { lua_rawgeti(l, LUA_REGISTRYINDEX, handlers[e][i]), lua_call(l, push(l), 0); }, left(since));
    }
    void fire(Event e) { fire(e, [](lua_State*) { return 0; }); }

private:
    lua_State* L = nullptr;
    Clock::time_point deadline;
    int limit = kCallMs;
    bool spent = false;
    std::set<std::string> told;  // 플레이어에게 이미 알린 오류

    bool guarded(lua_CFunction body, void* arg, int ms);
    void failed(int status);
    void open(lua_State* l);
    static void* allot(void* self, void* block, std::size_t before, std::size_t after);
    static void hook(lua_State* l, lua_Debug*);
};

class View final : public ChatGuest {  // 장면 하나에 붙어 있는 동안. 본체의 것은 이것을 거쳐서만 본다
public:
    View(Running& on, const ChatPlace& at);
    ~View() override;
    bool settings(const Values&) override { return false; }
    bool keys(Options& options, Hud& hud) override;
    bool frame(int scale, bool seen) override;
    Tail said(const Said& m, bool fresh, int width, std::int64_t now) override;
    void row(GuiGraphics&, const HudInput&, Note&, const GuiRect&, int, int, float) override {}
    void draw(GuiGraphics& g, const HudInput& in) override;
    void hover(GuiGraphics&, const Said&, int, int) override {}
    bool pressed(const MousePress&, Note*) override { return false; }
    bool dragged(double, double) override { return false; }
    void released() override {}
    void cleared() override {}

    Running& on;
    const ChatPlace at;
    int fps = 0;
    std::string texture(const std::string& file);  // 그릴 때 쓸 이름. 꾸러미의 그림이면 처음 쓸 때 올린다

private:
    std::vector<std::function<void(GuiGraphics&)>> drawn;  // 지난번에 hud 가 그린 것. 다음 틱까지는 Lua 를 부르지 않고 이것을 다시 그린다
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
void library(lua_State* l, const char* name, std::initializer_list<Entry> entries);  // 전역 name 에 함수의 표를 둔다. name 이 없으면 전역에 바로
std::string str(lua_State* l, int index, std::size_t most = 32767);                  // 글 인자. 너무 길면 오류
int whole(lua_State* l, int index, int least = -1000000, int most = 1000000);        // 정수 인자. 소수는 반올림한다
std::string plain(const Component& text, const Language* language);                  // script_world.cpp: 꾸밈을 뺀 글
void json(lua_State* l, int index, std::string& out);                                // script_client.cpp: Lua 의 값을 JSON 으로
void unjson(lua_State* l, const std::string& text);                                  // JSON 을 Lua 의 값으로 쌓는다
bool flush(Script& s, bool now);                                                     // script_client.cpp: save 의 내용을 디스크에. now 가 아니면 1초에 한 번만. 못 썼으면 거짓
void openClient(lua_State* l);  // client, net, key, camera, particle, setting, save, json
void openWorld(lua_State* l);   // player, world, server
void openHud(lua_State* l);     // hud 에 넘기는 g

}  // namespace mc::addons::lua
