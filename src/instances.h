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
    void rename(std::size_t index, const std::string& name);      // 폴더 이름은 그대로 둔다. 켜 둔 채로도 바꿀 수 있다
    void dress(std::size_t index, const std::string& icon, const Image* picture = nullptr);  // 아이콘. picture 가 있으면 icon.png 로 적는다
    void remove(std::size_t index);                               // 휴지통으로. 마지막 하나와 켜 둔 것은 못 지운다
    std::size_t indexOf(const std::filesystem::path& home) const; // 없으면 list.size()
    void touch(const std::filesystem::path& home);                // 지금 켰다고 적는다

    void equip(std::size_t index, std::set<std::string> addons, const std::string& version, std::set<std::string> off = {}, std::pair<int, int> size = {});  // 다음에 켤 때부터
    static Instance at(const std::filesystem::path& home);        // 목록 없이 이 하나만

    static bool recycle(const std::filesystem::path& what);                // 휴지통으로. 못 옮기면 거짓
    static std::shared_ptr<void> hold(const std::filesystem::path& home);  // 들고 있는 동안 켜 둔 것으로 보인다. 같은 것을 창 여럿이 함께 들어도 된다
    static std::wstring mark(const std::filesystem::path& at);             // 이 폴더를 가리키는 커널 물체의 이름

private:
    std::filesystem::path folder;
    std::string version;
    std::size_t add(const std::string& name, const std::string& version);
};

}  // namespace mc
