#pragma once
#include "option_screens.h"
#include "server_list.h"

namespace mc {

// host.open이 소유권을 받는다. join은 주소와 팩 정책을 복사해 접속을 시작한다.
struct LobbyHooks {
    OptionHooks options;
    std::function<void(ServerData)> join;
    std::function<void()> quit, credits;
    std::shared_ptr<std::optional<Component>> blocked;  // 이 계정이 멀티플레이를 할 수 없는 까닭 (TitleScreen.getMultiplayerDisabledReason)
    std::shared_ptr<std::string> update;  // 새로 나온 판 (v0.2.0). 비었으면 없다. 타이틀 왼쪽 아래에 알린다
    std::function<void()> launcher;  // Realms 단추를 반으로 줄이고 그 옆에, 첫 화면으로 돌아가는 단추를 둔다. 공식 런처가 켰으면 없다 (바닐라에는 없는 것)
    std::function<void(GuiGraphics&, float yaw)> panorama;  // 배경 큐브만, 단위는 도
    std::function<float()> realtimeTicks;
    std::function<void(const std::string&, const Image*)> icon;  // nullptr이면 해제
    std::filesystem::path serversFile = "servers.dat";
    std::shared_ptr<ServerList> servers;  // 지정하면 이미 읽은 목록
    bool network = true, fade = false;
    Uuid user{};                      // launcher 가 있으면 타이틀 오른쪽 위에 지금 계정의 머리와 이름을 적는다
    std::string username, version = "Minecraft 26.3";  // 타이틀 왼쪽 아래의 글자
    std::optional<std::string> splash;
    std::optional<std::int64_t> seed;
};

std::unique_ptr<Screen> titleScreen(ScreenHost&, LobbyHooks = {});
std::unique_ptr<Screen> multiplayerScreen(ScreenHost&, LobbyHooks = {});
std::unique_ptr<Screen> directJoinScreen(ScreenHost&, LobbyHooks = {});
std::unique_ptr<Screen> connectingScreen(ScreenHost&, std::function<Component()> status,
                                         std::function<void()> cancel, LobbyHooks = {});

}  // namespace mc
