#pragma once
#include "screen.h"

namespace mc {
struct DialogOptions;
class ChatSession;
class Hud;
namespace menus {

using Action = std::function<void()>;
using Answer = std::function<void(bool)>;
using ScreenPtr = std::unique_ptr<Screen>;
struct MenuData;
using MenuSession = std::shared_ptr<MenuData>;
MenuSession makeSession();
bool handle(const MenuSession&, const Game&, const Packet&);
bool hidden(const MenuSession&, const Uuid&);
bool hasStatistic(const MenuSession&, const std::set<int>* entries, bool crafting);
ScreenPtr statistics(ScreenHost&, MenuSession, Action back = {});
ScreenPtr advancements(ScreenHost&, MenuSession, Action back = {});
struct SocialOptions {
    std::string serverName;
    std::function<void(const Component&)> chat;
    std::function<std::string(const Uuid&)> skin;
    std::function<bool(const Uuid&)> hasRecentMessages;  // 최근 채팅 기록에 서명된 메시지가 있는지
    std::shared_ptr<Screen> below;                       // 26.4: 뒤에 비치는 화면 (backgroundScreen)
};
ScreenPtr social(ScreenHost&, MenuSession, Action back = {}, SocialOptions = {});

// 접속 중에는 같은 세션과 서버가 보낸 링크·태그를 유지한다.
struct PauseOptions {
    MenuSession session;
    std::shared_ptr<DialogOptions> dialogs;
    Action options, worldOptions;
    std::function<void(GuiGraphics&)> nowPlaying;
    bool showMenu = true;
    bool topmost = true;  // 다른 화면의 뒤에 비칠 때는 흐리지 않는다 (26.4)
    SocialOptions social;
};
ScreenPtr pause(ScreenHost&, PauseOptions = {});
ScreenPtr win(ScreenHost&, std::string player, std::function<void(GuiGraphics&)> portal, Action removed);
void demoEvent(ScreenHost&, Hud&, float value);
ScreenPtr death(ScreenHost&, std::optional<Component> cause, int score, bool hardcore = false);
ScreenPtr disconnected(ScreenHost&, Component title, Component reason, Action back = {},
                       std::string reportLink = {}, Action openReport = {}, Component button = Component::translatable("gui.toMenu"), addons::Reconnect retry = {});
// 서버가 다른 서버로 보내려 할 때, 애드온이 물어 달라고 했으면. choose: 0 넘어간다, 1 넘어온 것을 알리지 않고, 2 그만둔다, 3 여기 남는다. escapeStays: Esc 는 2 가 아니라 3 이다
ScreenPtr transfer(ScreenHost&, std::string target, std::function<void(int what)> choose, bool escapeStays = false);
ScreenPtr message(ScreenHost&, Component title, bool inWorld = false);
ScreenPtr reconfiguring(ScreenHost&, Action disconnect);
ScreenPtr waiting(ScreenHost&, Component title, Component message = {}, Component label = {}, Action button = {},
                  bool completed = false, bool inWorld = true);
ScreenPtr confirm(ScreenHost&, Component title, Component message, Answer answer,
                  Component yes = Component::translatable("gui.yes"), Component no = Component::translatable("gui.no"),
                  int delay = 0, bool inWorld = true);
// answer가 없으면 수락 시 browse를 부르고 닫는다. 원래 화면을 복구하려면 answer에서 처리한다.
ScreenPtr confirmLink(ScreenHost&, std::string url, bool trusted = false, Answer answer = {}, bool inWorld = true);
ScreenPtr codeOfConduct(ScreenHost&, ScreenPtr parent, const std::string& text, std::function<void(bool, bool)> answer);

struct PackRequest {
    Session::PackPush pack;
    std::optional<Component> prompt;
};
PackRequest readPack(Reader);
using PackAnswer = std::function<void(const Session::PackPush&, Session::PackReply)>;
ScreenPtr resourcePacks(ScreenHost&, std::vector<PackRequest> pending, PackAnswer reply = {}, Action back = {}, bool inWorld = true);

enum class LoadReason { Other, Nether, End };
struct Terrain {
    LoadReason reason = LoadReason::Other;
    bool packetsReceived = false, sectionReady = false, outsideHeight = false;
    int closeDelayMs = 0;
    std::optional<float> progress;
    std::function<const Sprite*()> nether;  // 로딩 중 팩이 교체되어도 예전 아틀라스를 참조하지 않는다
    std::function<void(GuiGraphics&)> portal;
};
ScreenPtr loading(ScreenHost&, std::shared_ptr<Terrain>);
bool isLoading(const Screen* screen);
ScreenPtr restrictions(ScreenHost&, Action back, Action settings);
ScreenPtr sleeping(ScreenHost&, ChatSession&, Hud&, std::string initial = {});
void background(ScreenHost&, GuiGraphics&, bool inWorld = true);
const std::string& loadingDots(std::int64_t millis);

}  // namespace menus
}  // namespace mc
