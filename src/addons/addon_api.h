#pragma once
// 애드온과 본체 사이의 창구. 애드온마다 이 폴더 안에 자기 폴더(gcb, previews ...)가 있다 (제작자: "그냥 에드온 프로젝트 폴더를 유지하고 엑세스하기 편하게 분리해두는느낌"). 되도록 본체의 속을 모른 채 이것만 쓴다
// 본체와 함께 빌드해 함께 나간다 (제작자: "런처 버전따라가는게 맞음"). 새 애드온은 폴더를 만들면 되고, 폴더를 지우면 없어진다. 본체의 다른 파일은 고치지 않는다 (README.md)
// 세계의 자료는 바닐라의 패킷에 적히는 모양 그대로다. 글은 모두 UTF-8
#include "../monitor.h"
#include "../view_tweaks.h"
#include "../words.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace mc {
class ChatGuest;
class GuiGraphics;
class Pack;
class ParticleEngine;
class World;
class Entities;
class Game;
struct Component;
struct Entity;
struct EntityLook;
struct HitResult;
struct BlockPos;
struct ItemStack;
struct Image;
struct ItemLines;
class Screen;
struct SoundRequest;
struct OptionHooks;
class RenderContext;
struct SceneSource;
struct ChatPlace;
struct ChatInfo;
struct TabItem;  // 탭을 오른쪽 단추로 눌렀을 때 뜨는 메뉴의 한 줄 (chat_guest.h)
struct Language;
struct ScreenHost;
}

namespace mc::addons {

// 플레이어의 설정은 그대로 두고, 켜 둔 동안에만 덧씌운다
struct Panel {
    const char* name = nullptr;
    bool protectedMenu = false;
    std::string type = {};
    int x = 0, y = 0, w = 0, h = 0;
    int below = 0;  // 필수 화면에서 게임의 마지막 단추 밑. 여기부터는 너비를 다 써서 애드온의 위젯을 놓을 수 있다. 0 이면 없다
};
struct ScreenInput {  // 게임 화면에 온 입력. 화면이 받기 앞서 애드온에 보인다 (ScreenKeyboardEvents, ScreenMouseEvents)
    enum Kind { Key, Button, Drag, Wheel } kind;
    int code = 0;      // 키의 자리 (SDL_Scancode), 마우스 단추 (SDL)
    bool down = true;  // Key, Button: 눌렀다, 뗐다
    double x = 0, y = 0, dx = 0, dy = 0;
    int mods = 0;      // Key: 함께 눌린 것 (InputMods)
};
struct Command {
    std::shared_ptr<const Component> help, usage;
    std::function<void(const std::string&)> run;
    std::function<std::vector<std::string>(const std::string&)> complete;
};
struct Departure {
    enum Kind { Left, Kicked, Lost, Transfer, Failed, Tab } kind = Left;
    std::string address, target, reason;
    int attempt = 0;
};
struct Reconnect {
    using Votes = std::vector<std::weak_ptr<const double>>;
    Votes waits, homes, backs;          // homes: 플레이어가 처음 고른 서버로, backs: 넘겨지기 바로 전의 서버로 돌아가 달라고 한 것들
    std::function<void()> connect;
    bool moved = false, passed = false;  // 처음 서버가, 바로 전 서버가 있고 끊긴 곳이 아니다
    bool now = false;                    // 끊긴 화면 없이 바로 잇는다
    bool barred = false;                 // 끊긴 서버가 나를 받지 않는다 (차단, 화이트리스트). 다른 서버로만 간다
    std::string first, last;             // 그 서버들을 끊긴 화면에 적을 이름. 적지 않을 것이면 비어 있다
    std::optional<double> delay() const;  // 부탁한 것이 남아 있지 않으면 없다. 0 은 바로
    static bool any(const Votes& votes) { return std::any_of(votes.begin(), votes.end(), [](const auto& v) { return !v.expired(); }); }
    bool home() const { return moved && any(homes); }
    bool back() const { return passed && !any(homes) && any(backs); }  // 둘 다 바라면 처음 서버로. 그것이 끊긴 곳이어도
};
struct PackHost {  // 본체가 해 주는 일: 팩을 다시 읽기와 언어
    using Language = std::array<std::string, 3>;  // "ko_kr", "한국어", "대한민국"
    static inline PackHost* now = nullptr;
    std::function<void()> reload;                             // F3+T
    std::function<void(const std::string& code)> language;    // 고르고 저장하고 다시 읽는다
    std::function<std::vector<Language>()> languages;
};
struct Suggestion {  // 명령어의 자동 완성에 더할 것
    std::size_t from = 0;  // 이 자리(바이트)부터 커서까지를 바꾼다
    std::string text;
    std::shared_ptr<const Component> tooltip;
    bool first = false;    // 게임의 것보다 앞에
};
struct TransferAsk {  // 넘어갈지 묻는 화면(menus::transfer)
    struct Status { bool known = false, online = false; int players = -1, most = -1, ping = -1; std::string version, text; };
    std::string target;
    virtual ~TransferAsk() = default;
    virtual bool choose(int what) = 0;  // 0 넘어간다, 1 넘어온 것을 알리지 않고, 2 그만둔다, 3 요청을 버리고 이 서버에 남는다. 처음 고른 것만 듣는다
    virtual Status status() = 0;        // 마지막으로 들은 것. 1초가 지났으면 다시 묻는다
};
enum class ChunkEvent { Load, Unload, Replace };
struct DebugLines {  // 애드온 하나가 F3 에 더하는 줄
    std::string name;
    std::vector<std::string> left, right;
};
struct Controls {
    static inline bool watchHands = false;
    static inline void (*tooltip)(GuiGraphics&, const ItemStack&, ItemLines&) = nullptr;
    static inline void (*item)(GuiGraphics&, const ItemStack&, int, int, const char*) = nullptr;
    static inline bool (*attack)(const HitResult&, const ItemStack&) = nullptr;
    static inline bool (*use)(const HitResult&, const ItemStack&, int) = nullptr;
    static inline void (*broken)(const BlockPos&, int) = nullptr;
    static inline void (*entity)(const Entities&, const Entity&, bool) = nullptr;
    static inline void (*chunk)(const World&, ChunkEvent, int, int) = nullptr;
    static inline void (*block)(const World&, const BlockPos&, int, int) = nullptr;
    static inline bool (*title)(const char*, Component*, int*) = nullptr;
    static inline bool (*toast)(const char* kind, const Component& title, const Component* text) = nullptr;  // 게임이 알림을 띄우려 한다. 거짓이면 띄우지 않는다
    static inline bool (*screenshot)(const Image&) = nullptr;
    static inline void (*screenshotSaved)(const std::string&) = nullptr;
    static inline void (*leaving)(const Departure&, Reconnect&) = nullptr;
    enum Transferral { Follow = 0, AskFirst = 1, AskOrStay = 3, Back = 4 };  // 바로 따라간다 · 플레이어에게 먼저 묻는다 · 그리고 Esc 는 떠나지 않고 남는 것이다 | 들어가다 취소하면 이 서버로 돌아온다
    static inline int (*transfer)(const std::string& address, const std::string& target) = nullptr;  // 서버가 다른 서버로 보내려 한다
    static inline bool (*press)(const std::string&, bool) = nullptr;
    static inline bool (*slot)(int, int, int) = nullptr;
    static inline bool (*screen)(ScreenHost&, Screen&, const Panel&, std::shared_ptr<Screen>&) = nullptr;
    static inline bool screens = false;  // 월드에 있는 애드온이 screen 을 듣는다. 아니면 타이틀만 알린다
    static inline bool (*input)(ScreenHost&, const Screen&, const Panel&, const ScreenInput&) = nullptr;  // 거짓이면 화면이 받지 않는다
    static inline bool (*sound)(SoundRequest&) = nullptr;
    static inline float (*particle)(const std::string&) = nullptr;
    static inline const EntityLook& (*look)(const Game&, const Entity&) = nullptr;  // 이 엔티티를 어떻게 그리나 (entity_look.h). 돌려준 것은 다시 부르기 전까지만 쓴다
    static inline bool (*send)(std::string&, bool) = nullptr;
    static inline std::vector<Suggestion> (*suggest)(const std::string& typed) = nullptr;  // '/' 부터 커서까지. 로그인 명령어로는 부르지 않는다
    static inline bool acting = false;
    struct Action {
        bool prior = acting;
        Action() { acting = true; }
        ~Action() { acting = prior; }
    };
    struct Lens { double magnification = 1, mouse = 1; ViewTweaks view; };
    static inline Lens (*lens)(double seconds) = nullptr;
    static inline bool (*turn)(double yaw, double pitch) = nullptr;  // 마우스로 시점을 돌린다 (도). 참이면 몸은 돌지 않는다
    static inline bool (*wheel)(double amount) = nullptr;
    static inline void (*debug)(const std::function<void(const DebugLines&)>& show) = nullptr;  // F3 를 띄운 동안 그릴 때마다. 애드온에는 틱마다 한 번만 묻는다
    static inline bool unsignedChat = false;  // 다음 접속부터 열쇠를 알리지 않는다. 열쇠가 없으면 서명도 없다
    static inline bool record = false, again = false;  // 다음 접속부터 처음부터 적어 둔다 (recording.h) · 녹화를 멈춘 뒤에도 계속 따라가 또 켤 수 있게
    static inline const std::string *language = nullptr, *brand = nullptr;
    static inline int chatLimit = 100, sentLimit = 100, filters = 0;
    static inline int serverColumns = 1;  // 서버 목록의 한 줄에 많아야 몇
    enum ServerSort { Saved, Recent, Name, Players, Ping };
    static inline int serverSort = Saved, serverRecent = 0;  // 보여 주는 차례 · 맨 위에 둘 최근 서버의 수
    static inline bool serverAddress = false;  // 서버 목록의 이름 옆에 주소도 적는다
    static inline bool serverPreview = false;
    static inline bool packScreen = true;      // 월드 안에서 팩을 다시 읽을 때 로딩 화면으로 덮는다
    static inline bool confirmLeave = false;   // 일시 정지 화면의 연결 끊기를 누르면 한 번 묻는다
    static inline int backgroundFps = 0;       // 창이 앞에 없을 때의 프레임 상한. 0 이면 게임대로
    // 게임의 일에 끼어드는 것 모두. 뒤에 있는 탭이 도는 동안에는 비워 둔다 (tabs.cpp)
    static auto hands() { return std::tie(watchHands, tooltip, item, attack, use, broken, entity, chunk, block, title, toast, leaving, transfer, press, slot, screen, input, sound, particle, look, send, suggest, acting, lens, turn, wheel); }
};

struct Host {  // 본체가 해 주는 일. 본체가 애드온을 부른 동안에만 부른다
    void (*log)(const char* text);
    void (*send)(const char* channel, const void* data, std::size_t size);       // 서버에 추가 신호(custom payload)를 보낸다. 월드에 있을 때만
    int (*key)(const char* name);                                           // 키의 번호 ("key.attack"). 없으면 -1
    int (*down)(int key);                                                   // 눌려 있는가
    int (*screen)(void);                                                    // 화면(채팅, 가방, 메뉴)이 떠 있는가
    int (*camera)(void);                                                    // 0 1인칭, 1 뒤에서, 2 앞에서
    void (*look)(int camera);                                               // 시점을 바꾼다. F5 를 누른 것과 같다
    int (*id)(const char* registry, const char* name);                      // 등록부의 번호 ("minecraft:particle_type", "minecraft:dust"). 없으면 -1
    int (*block)(const char* name);                                         // 블록의 기본 상태 번호. 없는 이름이면 0 (공기)
    int (*serializer)(const char* name);                                    // 메타데이터 종류의 번호 ("VECTOR3")
    int (*display)(int entity, const void* metadata, std::size_t size);          // 디스플레이 엔티티에 메타데이터를 넣는다 (SET_ENTITY_DATA 에서 번호 뒤의 부분). 그런 것이 없으면 0
    int (*where)(const std::uint8_t uuid[16], double pos[3]);                    // 엔티티의 자리. 없으면 0
    int (*particle)(const void* wire, std::size_t size, const double pos[3], const double velocity[3], int force);  // 입자 하나 (ParticleTypes.STREAM_CODEC). 모양이 틀리면 0
    ParticleEngine* (*particles)(void);                                     // 지금 장면의 입자. 없을 수 있다
    void (*lead)(int steps, double ahead, int most);                        // 이번 틱: 내가 탄, 서버가 움직이는 몹을 steps 틱에 나눠 옮기고 속도로 ahead 틱 앞을 그린다. 소식이 끊기면 most 틱까지 이어 간다
    void (*renew)(void);                                                    // 내 몸이 쥐고 있는 접속자 정보(스킨)를 버리고 접속자 목록의 것을 새로 읽는다
};

// 한 창의 접속들 (tabs.h)
struct Tab {
    int id = 0, unread = 0;
    bool front = false;
    const char* state = "";                   // connecting, playing, lost
    std::string name, address, reason;        // reason: 끊긴 까닭
    double volume = 0;                        // 뒤에 있을 때의 소리
    bool replay = false;                      // 서버가 아니라 녹화를 다시 보는 중이다
    bool window = false;                      // 보기만 하는 창이 있다
    std::string previous, origin;             // 넘겨지기 바로 전에 놀던 서버와 처음 고른 서버. 지금 서버와 같거나 없으면 비어 있다
};
struct FilmOrder {  // 다시 보기를 영상으로 (s:export). 위는 애드온이 정하고 아래는 본체가 적는다 (film.h)
    static constexpr const char *kExporting = "exporting", *kSaving = "saving";
    std::filesystem::path file;
    int frames = 0, fps = 60, width = 1920, height = 1080, bitrate = 20;
    bool hud = false, sound = false;
    std::function<bool(int number, std::optional<double>& at)> frame;  // 장마다 그리기 앞에 부른다. at: 이 장이 녹화의 몇 초인가. 비워 두면 빠르기대로 흐른다. 거짓이면 그만둔다
    bool cancel = false;                      // 애드온도 켠다
    int done = 0;
    std::string state = kExporting;
    std::optional<double> at;                 // 지금 찍는 장의 시각
    bool there = false;                       // 녹화가 그 시각까지 갔다
    void end(const char* why) { if (state == kExporting || state == kSaving) state = why; }
    void fail(const char* why) { end(why), cancel = true; }
};
struct Reel {  // 다시 보는 세션의 시계 (초). speed 와 goal 은 애드온이 고치고 나머지는 본체가 적는다
    std::shared_ptr<FilmOrder> film;          // 영상으로 뽑는 중이다
    double time = 0, length = 0, speed = 1;
    std::optional<double> goal;               // 이리로 옮겨 가는 중이다. 다 가면 비워진다
};
struct TabPicture {  // 뒤에 있는 세션의 그림
    bool live = false;  // 뒤로 갈 때의 화면이 아니라 지금의 월드. 아래는 이때만 본다
    int width = 480, height = 270, distance = 6, fps = 30;
};
struct TabWindow {  // 뒤에 있는 세션을 보기만 하는 창
    std::optional<std::pair<int, int>> at;
    int width = 854, height = 480, distance = 10, fps = 30;
    bool hud = true;
};
struct TabHost {
    virtual ~TabHost() = default;
    virtual std::vector<Tab> list() = 0;
    using Own = std::vector<std::pair<std::string, std::string>>;  // Options::Own
    virtual int open(const std::string& address, Own own) = 0;  // 빈 글이면 서버 목록에서 고르게 한다. own: 이 탭이 앞에 있는 동안만의 설정과 팩. 새 탭의 번호, 열 수 없으면 0
    virtual bool show(int id) = 0;
    virtual bool close(int id) = 0;
    virtual bool say(int id, const std::string& text) = 0;      // 뒤에 있는 것에서 채팅이나 명령어를 보낸다. 월드에 있지 않으면 거짓
    virtual bool volume(int id, double value) = 0;              // 뒤에 있을 때 서버의 소리를 이 크기로 낸다
    virtual bool rename(int id, const std::string& name) = 0;   // 빈 글이면 처음 이름으로
    virtual bool move(int id, int place) = 0;                   // 왼쪽에서 몇 번째 (0부터)
    virtual bool reconnect(int id, bool origin, bool previous) = 0;  // 같은 계정으로 다시 잇는다: 뒤에 있으면 끊긴 것을, 앞에 있으면 나갔다가. origin: 처음 고른 서버로, previous: 넘겨지기 바로 전의 서버로
    virtual std::string picture(int id, const TabPicture& how) = 0;  // 그릴 그림의 이름. 앞에 있거나 아직 없으면 빈 글. live 는 계속 부르는 동안만 움직인다
    virtual std::string detach(int, const TabWindow&) { return "unsupported"; }  // 그 창을 연다. 열려 있으면 at 과 크기 말고 나머지만 바꾼다. 안 되면 까닭
    virtual bool attach(int) { return false; }                  // 닫는다. 없었으면 거짓
    virtual void bar(bool on) = 0;                              // 창 위의 줄을 보이거나 감춘다
    virtual int watch(const std::string&) { return 0; }         // replays 폴더의 이 녹화를 새 탭에서 연다. 그 번호, 열 수 없으면 0
    virtual Reel* reel(int) { return nullptr; }                 // 다시 보는 탭이 아니면 없다
    static inline TabHost* now = nullptr;                                       // 없으면 탭을 열 수 없는 곳이다 (런처, 시험)
    static inline void (*event)(const char* kind, const Tab&) = nullptr;        // 듣는 애드온이 있을 때만
    static inline void (*chat)(const Tab&, const Component& text, const ChatInfo&, const std::string& sender, const Language*) = nullptr;
    static inline void (*title)(const Tab&, const char* kind, const Component& text, const Language*) = nullptr;  // 뒤에 있는 것의 제목과 액션바
    static inline std::vector<TabItem> (*menu)(const Tab&) = nullptr;           // 이 탭의 메뉴에 넣을 것을 묻는다
};

// 게임 창 (display.h)
struct WindowHost {
    enum Mode { Windowed, Borderless, Exclusive };
    static constexpr const char* kModes[] = {"windowed", "borderless", "exclusive", nullptr};  // Mode 의 이름. Lua 와 options.txt 에서
    virtual ~WindowHost() = default;
    virtual Mode mode() const = 0;
    virtual void mode(Mode next) = 0;                                        // F11 이나 비디오 설정에서 바꾼 것과 같다. 창은 다음 프레임에 바뀐다
    enum When { Opening, Entering };                                         // 게임을 켤 때 · 로비에서 월드에 들어갈 때마다
    virtual void start(const std::string& addon, When, std::optional<Mode>) = 0;  // 이 애드온이 켜져 있는 동안 그때 이 모양으로 맞춘다. 비면 있던 모양 그대로
    virtual std::vector<Monitor> monitors() const = 0;
    virtual std::string monitor() const = 0;                                 // 전체 화면에 쓰려고 골라 둔 것. 비었으면 창이 있는 곳
    virtual bool monitor(const std::string& id) = 0;                         // 그런 모니터가 없으면 거짓
    struct Habits {                        // 애드온이 켜져 있는 동안의 버릇
        bool grab = false;                 // 테두리 없는 전체 화면에서도 마우스를 가둔다
        std::optional<bool> minimize;      // 독차지한 화면을 떠나면 최소화한다. 비면 게임대로
        std::string title;                 // 창의 제목. 비면 게임대로
    };
    virtual void habits(const Habits&) = 0;
    virtual std::pair<int, int> size() const = 0;                            // 픽셀
    virtual void flash() = 0;                                                // 창이 뒤에 있으면 작업 표시줄에서 깜박인다
    virtual void option(const std::string& name, const std::string& value) = 0;  // 게임 설정. 다음 프레임에 바뀌고 저장된다. value 는 Options::valid 가 준 것
    static inline WindowHost* now = nullptr;                                 // 없으면 게임 창이 없는 곳이다 (시험)
};

struct Key {  // 조작 설정에 더하는 키
    const char *name, *category;  // options.txt 에는 key_<name>, 갈래의 이름은 그 언어의 글로 바뀐다
    int scancode;                 // 처음 값 (SDL_Scancode). 0 이면 비워 둔다
};
struct Text {  // 게임에 더하는 글. 한국어 인스턴스에서는 한국어로, 나머지 언어에서는 영어로 나온다
    const char* key;
    Words words;
    constexpr Text(const char* k, const char* english, const char* hangul) : key(k), words(english, hangul) {}
};

using Values = std::function<int(const char* id)>;  // 애드온 설정의 지금 값
struct Setting {  // 게임의 Equilient 설정에 더하는 줄. 화면과 저장은 본체가 한다
    enum Kind { Header, Toggle, Choice, Slider, KeyRow, ButtonRow, TextRow } kind;
    const char* id;                                  // options.txt 에는 equilient.<id>. 글은 options.equilient.<id>, 설명은 그 뒤에 .tooltip, 고를 것은 .0 .1 ... (없으면 꺼짐, 켜짐)
    int initial = 0, least = 0, most = 1, step = 1;
    Words unit{"", ""};                              // Slider 의 숫자 뒤에
    const char* key = nullptr;                       // KeyRow: keys 에 더한 어느 키. Toggle 에 적으면 게임 안에서 그 키로 켜고 끈다
    bool (*shown)(const Values& at) = nullptr;       // 언제 보이나. 없으면 늘
    // ButtonRow 또는 KeyRow 로 여는 화면. back 은 닫을 때 (비었으면 게임으로). 명령어로 열면 hooks 가 없다
    void (*open)(ScreenHost&, const std::filesystem::path& home, std::function<void()> back, const OptionHooks* hooks) = nullptr;
    const char* command = nullptr;                   // 같은 화면을 여는 클라이언트 명령어 (/ 제외)
    std::string (*caption)() = nullptr;              // 있으면 줄의 이름 옆 단추에 지금 값을 적는다
    void (*press)() = nullptr;                       // 게임 안에서 key 를 누를 때마다
    const char* initialText = "";
    bool (*secret)(const std::filesystem::path&, std::string&, bool write) = nullptr;  // 있으면 options.txt 밖에 따로 둔다
};

enum Event { Join, Leave, Dimension, Rewind, Skip };  // 월드에 들어왔다, 다시 설정하러 나갔다(다음 서버일 수 있다), 차원이 바뀌었다, 다시 보기를 뒤로 돌리거나 녹화 속의 서버가 바뀌어 세계를 처음부터 새로 채웠다, 다시 보기를 다른 때로 옮겼다(그리다 만 것을 버린다)

struct Session;
struct Addon {
    const char* id;
    Words name, about;                                         // 이름과 한 문장은 런처의 목록에 보인다. 런처의 언어를 따른다
    std::vector<Key> keys;
    std::vector<Text> texts;
    std::function<std::unique_ptr<Session>(const Host& host)> open;  // 서버와 이어졌다. 없으면 켜고 끄는 것만 있고 속은 본체에 있다
    std::function<std::unique_ptr<ChatGuest>(const ChatPlace& at)> chat = nullptr;  // 채팅과 게임 화면에 붙는 것 (chat_guest.h)
    std::vector<Setting> settings = {};
    const char* before = nullptr;                              // 애드온이 되기 전부터 쓰던 사람의 options.txt 에 있는 줄의 머리. 그 뒤가 0 이 아니면 켜 둔다
    std::set<std::string> without = {};                        // 되지 않는 마인크래프트 버전 (version.h 의 kVersions). 그 버전의 인스턴스에서는 켤 수 없다
    std::unique_ptr<SceneSource> (*look)(RenderContext& gfx) = nullptr;   // 월드의 빛 (scene_look.h). 켠 것 가운데 하나만
    void (*init)(const std::filesystem::path&) = nullptr;
    std::map<std::string, std::string> channels = {};          // 월드에 무언가를 그리게 하는 추가 신호. 녹화에도 남긴다 (recording.cpp). 개인의 것이 오가는 채널은 적지 않는다. 값: 이렇게 시작하는 글은 그때만 보이는 것이라 녹화를 켜기 전의 것은 남기지 않는다
};
struct Listed { explicit Listed(const Addon& a); };  // 애드온의 .cpp 에 static const Listed 하나를 두면 런처의 목록에 오른다

// 빌드하지 않고 넣는 애드온: 인스턴스의 addons 폴더에 둔 .eqa 나 폴더 (docs/ADDONS.md). addon 이 가리키는 글은 읽은 쪽이 이것과 함께 들고 있다
struct Package {
    std::function<std::shared_ptr<Pack>()> resources;
    bool top = false;
    std::vector<std::string> needs;
    std::function<void()> enable;
    Addon addon{"", {"", ""}, {"", ""}, {}, {}, nullptr};
    std::string version, author, file;  // file: addons 폴더 안에서의 이름
    bool known = false;                 // addon.json 에 적힌 id 를 읽었다. 아니면 id 는 파일 이름이다
    std::string problem;                // 쓸 수 없는 까닭. 런처에 빨갛게 보이고 켤 수 없다. 비었으면 멀쩡하다
};
// 그런 것을 읽는 쪽 (lua/). .cpp 에 static const Loader 하나를 둔다. 그 폴더가 없으면 읽는 쪽도 없고 패키지도 없다
struct Loader {
    using Read = std::vector<std::shared_ptr<Package>> (*)(const std::filesystem::path& folder, const std::string& version);  // 파일 이름 순으로 addon.json 만 읽는다
    using Again = void (*)();                                                                     // 자원을 다시 읽는다 (F3+T). 다음 장면부터 새것으로 돈다
    Read read;
    Again again;
    Loader(Read r, Again a);
};
struct Session {  // 서버 하나와 이어진 동안
    virtual ~Session() = default;
    virtual void event(Event) {}
    virtual void payload(const std::string& channel, const std::uint8_t* data, std::size_t size) = 0;  // 서버가 보낸 추가 신호(custom payload)
    virtual void tick() {}                                     // 틱의 끝마다. 월드에 있을 때만
    virtual void frame(double /*seconds*/) {}                  // 프레임마다
    virtual void away(bool /*on*/) {}                          // 한 창에 접속이 여럿일 때: 다른 탭이 앞으로 나왔다, 이 접속이 다시 앞으로 왔다. 그동안에도 위의 것은 온다
};

}  // namespace mc::addons
