#pragma once
// 빌드 없이 넣는 애드온: 인스턴스의 addons 폴더에 둔 .eqa (zip) 나 폴더. 쓰는 법은 docs/ADDONS.md
//   loader.cpp 폴더와 addon.json · script.cpp Lua 상태, 가두기, 본체가 부르는 자리 · script_client, script_world, script_hud Lua 에 내준 함수 · lua_library.cpp Lua 자체
// 런처는 addon.json 만 읽고 Lua 는 돌리지 않는다. 이 폴더를 지우면 이런 애드온이 없을 뿐 나머지는 그대로 빌드된다
#include "../chat_guest.h"
#include "../../pack.h"
#include "../../version.h"

#include <deque>

namespace mc::addons::lua {

constexpr int kApi = 1;  // 2~10 은 12/31 에 이름을 모두 정리하기 전의 것이다. 그때의 애드온은 받지 않는다
constexpr std::size_t kPackages = 256, kFiles = 4096;
constexpr std::uint64_t kPackageBytes = 64u << 20, kManifestBytes = 256u << 10, kScriptBytes = 1u << 20;  // 펴기 전에 본다

struct Running;
bool privateSettings(const std::filesystem::path& file, std::string& data, bool write);
struct Loaded : Package {
    bool enabled = false;
    std::vector<std::weak_ptr<Loaded>> peers;
    struct Option { std::string id, saved; Setting::Kind kind; bool secret = false; };  // Lua 가 부르는 이름과 Options::extra 의 이름
    std::filesystem::path path;                             // .eqa 나 폴더
    std::deque<std::string> words;                          // addon 의 글자들이 가리키는 곳
    std::vector<std::pair<std::string, std::string>> keys;  // Lua 가 부르는 이름과 KeyBinds 의 이름
    std::vector<Option> options;
    std::set<std::string> web;
    std::shared_ptr<Running> running;                       // 게임에서 도는 것 (script.h). 첫 장면에서 생긴다
    std::shared_ptr<Pack> open() const;                     // 지금 디스크에 있는 그대로. 이름은 꾸러미 안의 열쇠일 뿐 아무것도 디스크에 펴지 않는다
};

std::shared_ptr<Loaded> one(const std::filesystem::path& at, const std::string& version = MC_NAME);  // 틀렸으면 problem 에 까닭이 적힌다
std::vector<std::shared_ptr<Package>> read(const std::filesystem::path& folder, const std::string& version = MC_NAME);  // 파일 이름 순
std::unique_ptr<Session> connect(Loaded& package, const Host& host);                     // script.cpp
std::unique_ptr<ChatGuest> attach(Loaded& package, const ChatPlace& at);                 // script.cpp. 화면은 script_hud.cpp
void again();                                                                             // 다음 장면에서 Lua 와 그림을 다시 읽는다

}  // namespace mc::addons::lua
