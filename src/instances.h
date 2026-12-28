#pragma once
// 인스턴스: 설정, 서버 목록, 리소스팩, 스크린샷을 따로 가진 .minecraft 여러 개 (MultiMC 처럼)
// 첫 번째 것은 exe 옆의 .minecraft 이고, 나머지는 그 옆의 instances/<이름>/.minecraft 이다. 게임 파일(assets, versions, bin)과 계정은 첫 번째 것에 있고 모두 함께 쓴다
#include "image.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace mc {

struct Instance {
    std::filesystem::path home;  // 이 인스턴스의 .minecraft
    std::string name;
    std::int64_t played = 0;     // 마지막으로 켠 때 (1970년부터 초). 0 이면 아직
    std::string icon;            // 비었으면 기본, "file" 이면 home/icon.png, 아니면 준비된 것의 이름
    bool first = false;          // 게임 파일이 들어 있어 지울 수 없다
    bool running() const;        // 다른 창에서 켜 둔 것인가
};

class Instances {
public:
    Instances(std::filesystem::path first, std::string version);  // version: 새로 만들 때의 이름
    std::vector<Instance> list;  // 첫 번째 것, 그다음은 이름 순
    void load();
    std::string fresh(const std::string& name) const;             // 이미 있는 이름이면 뒤에 (2), (3) 을 붙인다
    std::string suggestion() const { return fresh(version); }
    std::size_t create(const std::string& name);                  // 만든 것의 차례를 돌려준다
    std::size_t copy(std::size_t from, const std::string& name);  // 설정과 팩까지. 기록과 게임 파일은 빼고
    void rename(std::size_t index, const std::string& name);      // 폴더 이름은 그대로 둔다. 켜 둔 채로도 바꿀 수 있다
    void dress(std::size_t index, const std::string& icon, const Image* picture = nullptr);  // 아이콘. picture 가 있으면 icon.png 로 적는다
    void remove(std::size_t index);                               // 휴지통으로
    std::size_t indexOf(const std::filesystem::path& home) const; // 없으면 list.size()
    void touch(const std::filesystem::path& home);                // 지금 켰다고 적는다

    // 이 인스턴스를 내가 쓰는 동안 들고 있는다. 이미 쓰이고 있으면 빈 것
    static std::shared_ptr<void> hold(const std::filesystem::path& home);

private:
    std::filesystem::path first, folder;
    std::string version;
    std::size_t add(const std::string& name);
};

}  // namespace mc
