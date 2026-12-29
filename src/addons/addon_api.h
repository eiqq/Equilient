#pragma once
// 애드온과 본체 사이의 창구. 애드온마다 이 폴더 안에 자기 폴더(gcb, previews ...)가 있다 (제작자: "그냥 에드온 프로젝트 폴더를 유지하고 엑세스하기 편하게 분리해두는느낌"). 되도록 본체의 속을 모른 채 이것만 쓴다
// 본체와 함께 빌드해 함께 나간다 (제작자: "런처 버전따라가는게 맞음"). 새 애드온은 폴더를 만들면 되고, 폴더를 지우면 없어진다. 본체의 다른 파일은 고치지 않는다 (README.md)
// 세계의 자료는 바닐라의 패킷에 적히는 모양 그대로다. 글은 모두 UTF-8
#include "../words.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace mc {
class ChatGuest;
class Screen;
struct SoundRequest;
class RenderContext;
class SceneLook;
struct ChatPlace;
struct ScreenHost;
}

namespace mc::addons {

// 플레이어의 설정은 그대로 두고, 켜 둔 동안에만 덧씌운다
struct Panel {
    const char* name = nullptr;
    bool protectedMenu = false;
    std::string type = {};
    int x = 0, y = 0, w = 0, h = 0;
};
struct Command {
    std::string help, usage;
    std::function<void(const std::string&)> run;
    std::function<std::vector<std::string>(const std::string&)> complete;
};
struct Departure {
    enum Kind { Left, Kicked, Lost, Transfer, Failed } kind = Left;
    std::string address, target, reason;
    int attempt = 0;
};
struct Reconnect {
    std::vector<std::weak_ptr<const double>> waits;
    std::function<void()> connect;
    double delay() const;
};
struct Controls {
    static inline void (*leaving)(const Departure&, Reconnect&) = nullptr;
    static inline bool (*press)(const std::string&, bool) = nullptr;
    static inline bool (*slot)(int, int, int) = nullptr;
    static inline bool (*screen)(ScreenHost&, Screen&, const Panel&, std::shared_ptr<Screen>&) = nullptr;
    static inline bool (*sound)(SoundRequest&) = nullptr;
    static inline float (*particle)(const std::string&) = nullptr;
    static inline bool (*send)(std::string&, bool) = nullptr;
    static inline bool acting = false;
    struct Action {
        bool prior = acting;
        Action() { acting = true; }
        ~Action() { acting = prior; }
    };
    struct Lens { double magnification = 1, mouse = 1; };
    static inline Lens (*lens)(double seconds) = nullptr;
    static inline bool (*wheel)(double amount) = nullptr;
    static inline bool unsignedChat = false;  // 다음 접속부터 열쇠를 알리지 않는다. 열쇠가 없으면 서명도 없다
    static inline const std::string *language = nullptr, *brand = nullptr;
    static inline int chatLimit = 100, sentLimit = 100, filters = 0;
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
    void (*lead)(int steps, double ahead, int most);                        // 이번 틱: 내가 탄, 서버가 움직이는 몹을 steps 틱에 나눠 옮기고 속도로 ahead 틱 앞을 그린다. 소식이 끊기면 most 틱까지 이어 간다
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
    enum Kind { Header, Toggle, Choice, Slider, KeyRow, ButtonRow } kind;
    const char* id;                                  // options.txt 에는 equilient.<id>. 글은 options.equilient.<id>, 설명은 그 뒤에 .tooltip, 고를 것은 .0 .1 ... (없으면 꺼짐, 켜짐)
    int initial = 0, least = 0, most = 1, step = 1;
    Words unit{"", ""};                              // Slider 의 숫자 뒤에
    const char* key = nullptr;                       // KeyRow: keys 에 더한 어느 키. Toggle 에 적으면 게임 안에서 그 키로 켜고 끈다
    bool (*shown)(const Values& at) = nullptr;       // 언제 보이나. 없으면 늘
    void (*open)(ScreenHost&, const std::filesystem::path& home, std::function<void()> back) = nullptr;
    const char* command = nullptr;                   // 같은 화면을 여는 클라이언트 명령어 (/ 제외)
};

enum Event { Join, Leave, Dimension };  // 월드에 들어왔다, 다시 설정하러 나갔다(다음 서버일 수 있다), 차원이 바뀌었다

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
    std::unique_ptr<SceneLook> (*look)(RenderContext& gfx) = nullptr;   // 월드의 빛 (scene_look.h). 켠 것 가운데 하나만
};
struct Listed { explicit Listed(const Addon& a); };  // 애드온의 .cpp 에 static const Listed 하나를 두면 런처의 목록에 오른다

// 빌드하지 않고 넣는 애드온: 인스턴스의 addons 폴더에 둔 .eqa 나 폴더 (docs/ADDONS.md). addon 이 가리키는 글은 읽은 쪽이 이것과 함께 들고 있다
struct Package {
    std::vector<std::string> needs;
    std::function<void()> enable;
    Addon addon{"", {"", ""}, {"", ""}, {}, {}, nullptr};
    std::string version, author, file;  // file: addons 폴더 안에서의 이름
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
};

}  // namespace mc::addons
