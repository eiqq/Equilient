#pragma once
// 인스턴스를 파일 하나(zip)로 내보내고, 그 파일로 다시 만든다. 폴더의 모양이 MultiMC 와 같아서 거기나 프리즘에서 내보낸 것도 읽는다 (모드와 월드는 빼고)
//   남에게 주기도 하는 파일이다. 뺄 것이 아니라 넣을 것을 골라 둔다(partOf): 나중에 생긴 파일이 모르는 사이에 따라가지 않는다
//   친 명령어(비밀번호가 있을 수 있다), 서명 열쇠, 애드온의 비밀 설정, 로그, 녹화, 계정은 고를 수도 없다
#include "bytes.h"
#include "instances.h"

#include <atomic>
#include <map>

namespace mc::instance_zip {

enum Part : unsigned { Settings = 1, Servers = 2, Packs = 4, Addons = 8, Saved = 16, Pictures = 32 };
unsigned partOf(const std::string& path);  // .minecraft 안의 자리 (/ 로 나눈 UTF-8. 폴더는 / 로 끝난다). 0 이면 어디에도 들지 않는다
bool safe(const std::string& path);        // 이 이름으로 풀어도 되는가. 밖이나 장치를 가리키거나 탐색기가 실행하는 것은 안 된다
using Weights = std::map<unsigned, std::uint64_t>;
Weights weigh(const std::filesystem::path& home);  // 저마다 몇 바이트인가

struct Job {  // 뒤에서 도는 동안 화면과 나누는 것
    std::atomic<bool> stop{false};
    std::atomic<float> progress{0};
};
struct Stopped : std::runtime_error { Stopped() : std::runtime_error("그만둠") {} };

// 안 되면 사람에게 보일 글을 담은 std::runtime_error. 다 적은 다음에 to 가 생긴다
int pack(const Instance& from, unsigned parts, const std::filesystem::path& to, Job& job);  // 담지 않은 파일의 수: 이름이 이상하거나 실행 파일이라 다시 풀 수 없는 것

struct Taken {
    std::string name, version;  // 적혀 있던 것. 없으면 빈 글
    Bytes icon;                 // 그림 파일 그대로
    int mods = 0, files = 0;    // 두고 온 모드 · 이름이 이상하거나 실행 파일이라 풀지 않은 것
};
Taken unpack(const std::filesystem::path& zip, const std::filesystem::path& into, Job& job);  // into: 아직 없는 폴더. 안 되면 지우고 던진다

}  // namespace mc::instance_zip
