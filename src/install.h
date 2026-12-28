#pragma once
// exe 하나를 아무 폴더에 넣고 누르면 되게 한다. 게임이 쓰는 것은 모두 exe 옆의 .minecraft 에 들어간다 (자리는 바닐라와 같게)
//   exe 뒤에 붙은 묶음(표와 DLL, dev/tools/dist.py)은 bin 에 풀고, 모장의 게임 파일은 이 PC 의 공식 설치본에서 가져오거나 내려받는다
#include <filesystem>
#include <optional>
#include <string>

namespace mc::install {

struct Files {
    std::filesystem::path home;   // .minecraft
    std::filesystem::path tools;  // data 와 dev/natives 가 있는 곳. 프로그램은 여기서 돈다
    std::filesystem::path jar, assets;
    std::string index;            // 에셋 목록의 이름
    std::string client;           // 마이크로소프트에 등록한 앱 번호
    bool first = false;           // 이 폴더에서 처음 켰다
};
struct Cancelled {};                                                          // 받는 도중에 그만두었다
std::optional<Files> prepare(const std::filesystem::path& exe, bool quiet);  // 묶음이 붙어 있지 않으면 (개발 판) 빈 것. quiet: 창을 띄우지 않는다
void offerShortcut(const std::filesystem::path& exe);    // 바탕화면 바로가기를 만들지 묻는다
std::filesystem::path report(const std::filesystem::path& home, const std::string& text);  // crash-reports 에 적고 그 자리를 돌려준다

}  // namespace mc::install
