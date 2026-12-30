#pragma once
// 저장해 둔 계정들 (.minecraft/accounts.json). 토큰은 이 PC 의 이 윈도우 사용자만 풀 수 있게 잠가서 적는다 (DPAPI)
#include "login.h"

#include <filesystem>

namespace mc {

class Accounts {
public:
    // mine: 런처가 이 게임에 준 계정. 이 프로그램만 그것을 쓰고, 파일에 적힌 고른 계정은 런처의 것이라 그대로 둔다
    explicit Accounts(std::filesystem::path file, const Uuid& mine = {});
    std::vector<login::Player> list;     // 적힌 차례. 다른 PC 에서 베껴 온 것은 토큰이 비어 있다 (다시 로그인하면 된다)
    login::Player* active();             // 지금 쓰는 것. 없으면 nullptr
    void choose(std::size_t index);
    void remember(login::Player player); // 새로 로그인했거나 갱신했다. 쓰는 계정이 된다
    void remove(std::size_t index);

private:
    std::filesystem::path file;
    Uuid current{}, chosen{};        // 여기서 쓰는 것, 파일에 고른 것으로 적는 것. mine 이 없으면 같다
    bool guest = false;
    void save() const;
    bool reread();                   // 다른 창에서 그사이 넣거나 뺀 것을 먼저 받아들인다. 지금 쓰는 것을 다른 창이 지웠으면 거짓
};

}  // namespace mc
