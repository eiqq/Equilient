#pragma once
// 패키지 하나가 게임에서 도는 동안: Lua 상태와 가두기, 본체가 부르는 자리. Lua 에서 보이는 것은 docs/ADDONS.md 에 모두 적혀 있다
//   가두기: 파일, 운영 체제, 디버그 라이브러리가 없고 (lua_library.cpp), 글이 아닌 코드는 읽지 않고, 시간과 메모리에 한도가 있다
//   본체의 포인터는 Lua 에 주지 않는다. 내준 함수는 이 상태의 주인(Script)을 통해서만 본체에 닿는다
#include "loader.h"
#include "../../crypto.h"
#include "../../gui.h"
#include "../../hud.h"
#include "../../../third_party/lua/lua.h"
#include "../../../third_party/lua/lauxlib.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <optional>
#include <set>

namespace mc {
class Game;
class KeyBinds;
class Screen;
struct ItemStack;
struct Options;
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
using Clock = std::chrono::steady_clock;
inline double seconds() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }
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
    struct Part {
        int dx = 0, dy = 0, visibility = 0, fn = LUA_NOREF;
        float scale = 1;
        std::uint64_t order = 0;
    };
    std::array<Part, HudParts::Count> parts{};
    bool hud = false, wheel = false, filter = false, unsignedChat = false;
    int history = 100, sent = 100;
    WindowHost::Habits window;
    std::string language, brand;
    std::uint64_t languageOrder = 0, brandOrder = 0;
    struct Camera {  // script_camera.cpp. 월드를 떠나면 처음으로 돌아간다
        Transition zoom, fov, mouse, light{0, 0}, fog;
        bool automatic = true;    // 줌만큼 마우스를 늦춘다
        ViewTweaks view;          // 서서히 바뀌지 않는 것들. 빛과 안개의 거리는 위의 값을 쓴다
        std::uint64_t order = 0;  // 카메라의 자리를 정한 차례. 애드온이 여럿이면 나중 것이 이긴다
        bool resting(double now) const;
    } camera;
};
using Drawing = std::vector<std::function<void(GuiGraphics&)>>;
struct DrawingBudget {
    std::uint64_t letters = 0, tiled = 0, retained = 0;
    std::size_t calls = 0, maxCalls = kDraws, maxLetters = 65536;
    Clock::time_point start = Clock::now();
};
struct Picture {  // client.picture 가 만든 그림. Lua 의 userdata 안에 점들과 함께 있어 메모리 한도에 든다. Lua 는 그 속을 보지 못한다
    int width, height, number;  // number: 이 애드온의 몇 번째 그림인가. 올릴 때의 이름에 든다
    int shown;                  // 마지막으로 올린 화면(View::serial). 장면이 바뀌면 다시 올린다
    unsigned tick;
    bool dirty;
    std::uint8_t* pixels() { return reinterpret_cast<std::uint8_t*>(this + 1); }  // RGBA, 위에서부터
};
struct Mark {  // 세계에 그릴 것 하나 (world 의 w)
    enum Kind { Line, Box, Text, Image } kind;
    double a[3], b[3];
    std::uint32_t color, fill;  // fill: Box 를 채울 색. 0 이면 테두리만
    float size;                 // 선의 굵기, 글의 크기, 그림의 너비
    bool top;                   // 벽에 가려지지 않는다
    StyledText text;
    std::string image;          // 그림: 올려 둔 이름
    float height, uv[4];        // 그림: 높이, 쓸 조각 (u0 v0 u1 v1)
    int facing;                 // 그림이 바라보는 쪽 (Direction). 음수면 언제나 카메라를 본다
};

struct Running {  // 게임에서 도는 패키지 하나. 한 번 생기면 프로그램이 끝날 때까지 있다
    explicit Running(Loaded& p);
    ~Running();
    Running(const Running&) = delete;

    Loaded& package;
    Running* next;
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
    std::vector<std::function<void(Hud&)>> shows;            // 채팅, 제목, 액션바 (View::frame)
    std::vector<std::pair<std::string, std::string>> sends;  // 서버로 보낼 추가 신호 (접속이 부른 동안)
    struct Puff { std::string name; double pos[3], way[3]; };
    std::vector<Puff> puffs;
    std::vector<std::string> says;                           // client.chat. 채팅을 받는 도중에 보내지 않게 미룬다
    std::optional<int> look;
    std::set<std::string> channels, sounds;  // net.on 으로 듣는 것 · 소리 장치에 맡긴 파일
    const std::set<std::string>* audience = nullptr;  // 앞에 있는 접속의 서버가 듣는다고 알린 채널
    bool setup = false;                      // 월드에 들어가기 앞의 접속 설정 단계에서 온 신호를 다루는 중이다
    std::size_t lines = 0;                   // 로그에 적은 줄
    int played = 0;                          // 이 1초에 낸 소리
    Clock::time_point since;
    std::size_t sent = 0;                    // 이 1초에 서버로 보낸 양
    Clock::time_point sentAt;
    unsigned ticks = 0;                      // 지나간 틱. 세계에 그린 것과 그림은 틱마다 한 번만 새로 한다
    std::shared_ptr<Film> film;              // video.play. 서버를 떠나거나 다시 읽거나 꺼지면 끝난다
    std::shared_ptr<Thumbs> thumbs;          // video.thumbnail
    bool noVideo = false;                    // 플레이어가 영상을 거절했다. 게임을 끌 때까지
    KeyBinds* keys = nullptr;                // input 이 누른 키가 있는 곳. 붙은 화면이 있는 동안에만
    std::set<int> holds;                     // input.hold 로 누르고 있는 동작 (KeyBinds 의 번호)
    std::set<int> taps;                      // 움직임을 한 번 읽을 때까지
    int actions = 0;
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
    void updateHud(Hud& hud);
    void leave();
    void carryCamera();                                    // 틱의 처음에: 놓아 둔 카메라의 지난 자리. 죽었으면 놓는다

    View* view() const { return views.empty() ? nullptr : views.back(); }
    void release();                                        // input 이 누르고 있던 것을 모두 뗀다
    void lift(int key);                                    // 그 가운데 하나. 다른 애드온이 누르고 있으면 그대로 둔다
    void start();                                          // Lua 상태를 새로 만들고 main.lua 를 돌린다
    void tell(Component line);                             // 이 플레이어만 보는 채팅 한 줄
    void say(const std::string& text);                     // 애드온의 이름을 붙여 빨갛게
    void log(const std::string& text);
    void announce(const std::string& channel = {});        // minecraft:register. 비우면 듣는 것 모두
};

struct ScreenLock {
    static inline int depth = 0;
    ScreenLock() { ++depth; }
    ~ScreenLock() { --depth; }
};
class Script {
public:
    enum Event { Join, Leave, Dimension, Tick, Draw, Chat, Key, World, Stop, Wheel, Press, Slot, ScreenEvent, Closed, Sound, Send, Tooltip, Item, Attack, Use, Break, Entities, BlockEntities, Chunks, Title, Tab, TabChat, Focus, Turn, Events };
    Script(Running& owner, std::shared_ptr<Pack> files);
    ~Script();
    Script(const Script&) = delete;

    Running& owner;
    const std::shared_ptr<Pack> files;
    std::array<std::vector<int>, Events> handlers;      // client.on 으로 건 함수들 (레지스트리의 자리)
    std::map<std::string, std::vector<int>> listeners;  // net.on
    bool off = false;                // 꺼졌다. 다시 읽을 때까지 부르지 않는다
    bool inKey = false, gesture = false;
    std::function<void()> afterClose;
    std::shared_ptr<const double> retry;              // key 를 다루는 중 (client.copy 는 이때만)
    bool inClick = false, stopping = false, stopped = false, processing = false, closing = false;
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
    int brush = LUA_NOREF;           // world 에 넘기는 w
    bool through = false, smooth = false;  // w:through, w:smooth
    std::size_t letters = 0;         // 이 장면의 세계에 적은 글자
    float partial = 1;               // 프레임마다 도는 world 안에서: 엔티티의 자리를 이만큼 보간해 준다
    int names = LUA_NOREF;           // 블록 종류마다의 이름 (world.block 이 같은 글을 다시 만들지 않게)
    std::vector<Picture*> pictures;  // client.picture 로 만든 것들. 레지스트리가 잡고 있어 상태를 닫을 때까지 있다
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
    void filter(const Component&, const ChatInfo&, ChatEdit&) override;
    void replace(int id, GuiGraphics&, const HudInput&, const GuiRect&) override;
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
    std::string texture(const std::string& file);  // 그릴 때 쓸 이름. 꾸러미의 그림이면 처음 쓸 때 올린다
    std::string texture(Picture& p);               // client.picture 의 그림. 이 화면에 아직 없으면 올린다
    int binding(const std::string& id) const;
    void rebind(int index, int value);
    bool down(const std::string& id, bool& known) const;  // 애드온의 키가 눌려 있는가
    const std::vector<Mark>& sketch(float partial);       // 세계에 그릴 것들. 틱이 지났거나 w:smooth 면 world 를 불러 새로 받는다
    std::uint32_t color(int state, int x, int y, int z);  // 위에서 본 블록의 색 (0xRRGGBB). 모르면 0xff000000 (공기, 그림을 아직 읽지 못함)

private:
    std::vector<Mark> marks;  // 지난번에 world 가 그린 것
    bool smoothWorld = false;
    unsigned marked = ~0u;
    std::shared_ptr<Colors> colors;        // world.color 가 알아낸 것 (script_world.cpp). 처음 물을 때 생긴다
    void upload(Picture& p);
    bool film(int scale, bool seen);  // script_video.cpp. HUD 에 그린 영상의 장면이 바뀌었으면 참
    void uploads(Script& s);  // client.picture 가운데 그릴 것과 바뀐 것
    Drawing drawn;
    struct Replacement {
        Drawing drawn;
        unsigned tick = ~0u;
        std::uint64_t order = 0;
        int generation = 0;
        int width = 0, height = 0;
        std::uint64_t letters = 0, tiled = 0;
        std::size_t calls = 0;
        bool smooth = false;
    };
    std::map<int, Replacement> replacements;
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
void library(lua_State* l, const char* name, std::initializer_list<Entry> entries);  // 전역 name 에 함수의 표를 둔다. name 이 없으면 전역에 바로
std::string str(lua_State* l, int index, std::size_t most = 32767);                  // 글 인자. 너무 길면 오류
int whole(lua_State* l, int index, int least = -1000000, int most = 1000000);        // 정수 인자. 소수는 반올림한다
std::string plain(const Component& text, const Language* language);                  // script_world.cpp: 꾸밈을 뺀 글
void json(lua_State* l, int index, std::string& out);                                // script_client.cpp: Lua 의 값을 JSON 으로
void unjson(lua_State* l, const std::string& text);                                  // JSON 을 Lua 의 값으로 쌓는다
bool flush(Script& s, bool now);                                                     // script_client.cpp: save 의 내용을 디스크에. now 가 아니면 1초에 한 번만. 못 썼으면 거짓
bool pushItem(lua_State* l, const ItemStack& stack, const Language* language);      // script_world.cpp: player.item 이 주는 표. 빈 칸이면 쌓지 않고 거짓
std::uint32_t tint(lua_State* l, int index, std::uint32_t otherwise = 0xffffffff);  // script_hud.cpp: 색 인자. 0xRRGGBB 는 불투명
Picture* picture(lua_State* l, int index);                                           // script_shapes.cpp: client.picture 의 그림이면 그것, 아니면 nullptr
void openClient(lua_State* l);  // client, net, key, particle, setting, save, json
void openWorld(lua_State* l);   // player, world, server
void openHud(lua_State* l);     // hud 에 넘기는 g
void openShapes(lua_State* l);  // world 에 넘기는 w, client.picture
void openAct(lua_State* l);     // input, screen, file, 그리고 player 와 client 에서 플레이어 대신 하는 것
void openFiles(lua_State* l);
void openTabs(lua_State* l);    // tabs (script_tabs.cpp)
void openVideo(lua_State* l);   // video (script_video.cpp)
void openWindow(lua_State* l);  // window (script_window.cpp)
void openOptions(lua_State* l); // options (script_options.cpp)
void openCrypto(lua_State* l);  // crypto (script_crypto.cpp)
void openBytes(lua_State* l);   // bytes (script_bytes.cpp)
Data data(lua_State* l, int index);  // script_bytes.cpp: 바이트 인자. 1 MB 까지
void tabEvent(const char* kind, const Tab& tab);
void tabChat(int id, const Component& text, const ChatInfo& info, const std::string& sender, const Language* language);
void pushChat(lua_State* l, const Component& text, const ChatInfo& info, const std::string& sender, const Language* language);  // script_hud.cpp: "chat" 이 받는 text 와 info
void openControls(lua_State* l);
void openCamera(lua_State* l);  // camera (script_camera.cpp)
Controls::Lens lens(double now);  // 애드온들의 camera 를 모은 것. Controls::lens 가 부른다
bool turned(double yaw, double pitch);  // "turn" 을 듣는 애드온이 있으면 Controls::turn
void openScreens(lua_State* l);
void openHooks(lua_State* l);
void openItems(lua_State* l);
void watchWorld(Script* s);
void batches(Script& s);
void pushTarget(lua_State* l, const HitResult& hit);
void remember(lua_State* l, const ItemStack& stack);
ItemStack stackAt(lua_State* l, int index);
std::size_t stackBytes(const ItemStack&);
void decorateItem(GuiGraphics&, const ItemStack&, int x, int y, const char* where);
void tooltip(GuiGraphics&, const ItemStack&, ItemLines&);
Component styled(lua_State* l, int index, std::size_t limit, std::size_t* size = nullptr);
void parts(lua_State* l, const Component& text, const Language* language);
bool titleEvent(const char* kind, Component* text, int* times);
bool decorate(ScreenHost&, Screen&, const Panel&, std::shared_ptr<Screen>&);
bool validId(const std::string& id);
bool active(const Running& r);
Script* peer(const std::string& id);
void clearCommands(ScreenHost&);
int module(lua_State* l);
std::string uuidText(const Uuid& id);
std::string drawable(lua_State* l, int index);  // script_hud.cpp: 그림 인자(client.picture, 영상, 꾸러미의 파일, 게임의 텍스처)를 올려 두고 그 이름을 준다. 아직 그릴 것이 없는 영상이면 빈 글
bool scene(lua_State* l, int index, std::string& name);  // script_video.cpp: 영상이면 참과 그 장면의 이름
bool focused(const void* window);                // script_file.cpp: 이 창이 앞에 있는가. 영상 플레이어처럼 이 창에 든 것을 눌러도 앞이다
std::optional<Uuid> uuidFrom(const std::string& text);
const std::pair<const Uuid, packet::PlayerInfo>* listed(const Game& game, const std::string& who);  // 접속자 목록에서 이름이나 UUID 로 찾은 사람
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
bool readSaved(Script& s, std::string& out);
bool writeSaved(Script& s);

}  // namespace mc::addons::lua
