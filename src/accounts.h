#pragma once
// 저장해 둔 계정들 (.minecraft/accounts.json). 토큰은 이 PC 의 이 윈도우 사용자만 풀 수 있게 잠가서 적는다 (DPAPI)
#include "login.h"

#include <filesystem>

namespace mc {

class Accounts {
public:
    explicit Accounts(std::filesystem::path file);
    std::vector<login::Player> list;     // 적힌 차례. 다른 PC 에서 베껴 온 것은 토큰이 비어 있다 (다시 로그인하면 된다)
    login::Player* active();             // 지금 쓰는 것. 없으면 nullptr
    void choose(std::size_t index);
    void remember(login::Player player); // 새로 로그인했거나 갱신했다. 쓰는 계정이 된다
    void remove(std::size_t index);

private:
    std::filesystem::path file;
    Uuid current{};
    void save() const;
    void reread();                   // 다른 창에서 그사이 넣거나 뺀 것을 먼저 받아들인다
};

}  // namespace mc
