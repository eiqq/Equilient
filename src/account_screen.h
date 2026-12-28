#pragma once
// 계정을 고르고 로그인하는 화면. 바닐라에는 없다 (공식 런처가 하던 일)
#include "accounts.h"
#include "widgets.h"

namespace mc {

struct AccountHooks {
    std::shared_ptr<Accounts> accounts;
    std::string client;                           // 마이크로소프트에 등록한 우리 앱의 번호. 비었으면 로그인 단추가 눌리지 않는다
    std::function<void()> play, quit;             // 고른 계정으로 타이틀에 간다, 게임을 끈다
    std::function<void(GuiGraphics&)> background; // 로비의 파노라마
    std::optional<login::Why> failed;             // 저장해 둔 계정으로 들어가다가 안 된 까닭
};
std::unique_ptr<Screen> accountScreen(ScreenHost&, AccountHooks);

}  // namespace mc
