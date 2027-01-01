#pragma once
// 인스턴스: 설정, 서버 목록, 리소스팩, 스크린샷을 따로 가진 .minecraft 여러 개. 폴더의 모양은 MultiMC 와 같다 (제작자)
//   instances/<이름>/instance.json (이름, 아이콘, 마지막으로 켠 때), icon.png, .minecraft/ (게임이 읽고 쓰는 것. 바닐라와 같다)
// 게임 파일(assets, versions, bin)과 계정은 exe 옆에 있고 모두 함께 쓴다
#include "image.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace mc {

struct Instance {
    std::filesystem::path home;  // 이 인스턴스의 .minecraft
    std::string name;
    std::int64_t played = 0;     // 마지막으로 켠 때 (1970년부터 초). 0 이면 아직
    std::set<std::string> addons;  // 켠 애드온 (addons/addons.h)
    std::string icon;            // 비었으면 기본, "file" 이면 icon.png, 아니면 준비된 것의 이름
    std::string version;         // 마인크래프트의 버전 (version.h)
    std::set<std::string> off;   // 끈 패키지. addons 폴더에 넣은 것은 넣은 것이 고른 것이라 처음부터 켜져 있다
    std::pair<int, int> size{};  // 게임 창의 크기. 0 이면 마지막에 쓰던 크기, 처음이면 바닐라의 854x480
    std::int64_t spent = 0;      // 월드에 있은 시간 (초). PlayTime 이 적는다
    bool running() const;        // 다른 창에서 켜 둔 것인가
};

class Instances {
public:
    Instances(std::filesystem::path folder, std::string version);  // folder: instances. 하나도 없으면 만든다. version: 새로 만들 때의 버전이자 이름
    std::vector<Instance> list;  // 이름 순. 비지 않는다
    const Instance& latest();    // 이 버전의 것 가운데 마지막으로 켠 것. 없으면 만든다
    void load();
    std::string fresh(const std::string& name) const;             // 이미 있는 이름이면 뒤에 (2), (3) 을 붙인다
    std::size_t create(const std::string& name, const std::string& version);  // 만든 것의 차례를 돌려준다. 이름이 비었으면 버전
    std::size_t copy(std::size_t from, const std::string& name);  // 설정과 팩까지. 기록과 게임 파일은 빼고
    std::size_t adopt(const std::filesystem::path& made, const std::string& name, const std::string& version, const Image* icon, int* left = nullptr);  // 다른 데서 받은 것(instance_zip.h)을 목록에 넣는다. made 를 옮겨 온다. 이름과 버전은 이름표가 없을 때 쓴다. addons 폴더에 든 것은 모두 끈다: 남이 준 것이 저절로 돌지 않게. 누구인지 알 수 없어 끌 수 없는 것은 지우고 그 수를 left 에 준다
    void rename(std::size_t index, const std::string& name);      // 폴더 이름은 그대로 둔다. 켜 둔 채로도 바꿀 수 있다
    void dress(std::size_t index, const std::string& icon, const Image* picture = nullptr);  // 아이콘. picture 가 있으면 icon.png 로 적는다
    void remove(std::size_t index);                               // 휴지통으로. 마지막 하나와 켜 둔 것은 못 지운다
    std::size_t indexOf(const std::filesystem::path& home) const; // 없으면 list.size()
    void touch(const std::filesystem::path& home);                // 지금 켰다고 적는다

    void equip(std::size_t index, std::set<std::string> addons, const std::string& version, std::set<std::string> off = {}, std::pair<int, int> size = {});  // 다음에 켤 때부터
    static Instance at(const std::filesystem::path& home);        // 목록 없이 이 하나만
    static std::string label(const Instance& i);                  // instance.json 에 적는 것

    std::filesystem::path incoming() const { return folder / kIncoming; }  // 받은 것을 다 풀 때까지 두는 곳. 목록에는 보이지 않는다
    static constexpr const wchar_t* kIncoming = L"~equilient-incoming";

    static bool recycle(const std::filesystem::path& what);                // 휴지통으로. 못 옮기면 거짓
    static std::shared_ptr<void> hold(const std::filesystem::path& home);  // 들고 있는 동안 켜 둔 것으로 보인다. 같은 것을 창 여럿이 함께 들어도 된다
    static std::wstring mark(const std::filesystem::path& at);             // 이 폴더를 가리키는 커널 물체의 이름

    static std::int64_t spent(const std::filesystem::path& home);          // playtime.txt. 없거나 깨졌으면 0
    static std::string hours(std::int64_t seconds);                        // "125시간 17분". 1분이 안 되면 빈 글

private:
    std::filesystem::path folder;
    std::string version;
    std::size_t add(const std::string& name, const std::string& version);
    std::filesystem::path place(const std::string& name) const;   // 이 이름으로 만들 새 폴더
};

// 월드에 있은 시간을 센다. instance.json 은 런처가 적고 이것은 게임이 적으므로 파일이 따로다
//   같은 인스턴스로 여러 창에서 놀아도 하나만 센다. 그 창이 월드에서 나오면 다음 창이 이어서 센다
class PlayTime {
public:
    explicit PlayTime(const std::filesystem::path& home);  // 인스턴스가 아니면(instance.json 이 없으면) 아무것도 하지 않는다
    ~PlayTime();
    PlayTime(const PlayTime&) = delete;
    void tick(bool playing, double now);  // 프레임마다. now: 초
private:
    std::filesystem::path home;
    void* turn = nullptr;                 // 이 인스턴스의 시간을 적을 차례 (뮤텍스)
    bool mine = false, was = false;       // was: 바로 앞에도 월드에 있었다
    double last = -1, noted = 0, spent = 0;
    void note();
};

}  // namespace mc
