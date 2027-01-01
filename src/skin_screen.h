#pragma once
// 계정의 스킨과 망토를 바꾸는 화면 (런처에서 고른 계정을 한 번 더 누르면). 왼쪽은 입어 본 모습, 오른쪽은 스킨 보관함과 가진 망토를 그림으로 늘어놓은 표 (제작자: "공식 런처처럼"). 게임에 든 기본 스킨 아홉은 처음부터 보관함에 있다
//   "적용"을 눌러야 진짜로 바뀐다. 입던 것과 새로 입은 것은 보관함에 남는다
#include "accounts.h"
#include "skins.h"
#include "wardrobe.h"
#include "widgets.h"

namespace mc {

struct SkinHooks {
    std::shared_ptr<Accounts> accounts;                   // 지금 고른 계정의 것을 바꾼다
    std::string client;                                   // 하루가 지난 토큰을 다시 받을 때 (LauncherHooks::client)
    login::Transport send = login::send;
    wardrobe::Fetch fetch = wardrobe::fetch;
    std::filesystem::path folder;                         // 보관함
    std::vector<wardrobe::Standard> standard;             // 게임에 든 기본 스킨들. 이름마다 보통 팔과 얇은 팔
    std::function<PlayerSkin(const Uuid&, const std::string& textures)> dressed;              // 이 textures 속성대로 입은 모습. 받는 동안에는 기본 스킨
    std::function<void(const std::string& id, const Image&)> texture;                         // 이 이름으로 그릴 수 있게 올린다
    std::function<std::string(const std::string& url)> cloth;                                 // 이 망토의 그림을 그릴 이름. 받는 동안에는 빈 글
    std::function<void(GuiGraphics&, GuiRect, const PlayerSkin&, float x, float y)> body;     // 몸을 그린다
    std::function<void(const Uuid&, const std::string& textures)> worn;                       // 바뀌었다
    std::function<std::optional<std::filesystem::path>()> chooseFile;
    std::function<void()> openFolder;
    std::shared_ptr<bool> busy;                           // 바꾸는 중이다. 그동안 다른 까닭으로 화면을 바꾸지 않는다
    std::function<int(int w, int h)> scale;
    std::function<void(GuiGraphics&)> background;
    std::function<void(std::optional<login::Why>)> back;  // 런처로. 로그인을 다시 해야 하면 그 까닭
};
std::unique_ptr<Screen> skinScreen(ScreenHost&, SkinHooks);

}  // namespace mc
