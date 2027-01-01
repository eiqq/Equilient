#pragma once
// 서버가 보낸 것과 게임 상태를 HUD 가 보는 모양으로 바꾼다 (ClientPacketListener 의 화면 쪽 처리, ChatListener, BossHealthOverlay.update)
#include "game.h"
#include "hud.h"
#include "waypoints.h"
#include "interaction.h"
#include "options.h"
#include <limits>

namespace mc {

class BlockOutline;

class HudFeed {
public:
    HudFeed(Game& game, const Options& options) : game(game), options(options) {}

    bool handle(int packet, Reader r, std::int64_t millis);  // 게임 단계 패킷. Game::handle 다음에. HUD 와 상관없는 것이면 거짓
    void tick();                                             // Game::tick 다음에
    // 프레임마다. seen, fov: 화면을 그린 카메라(투영까지)와 세로 시야각. 길잡이 막대가 본다
    const HudInput& input(float partial, std::int64_t millis, float deltaTicks, bool tabHeld, const Camera* seen = nullptr, float fov = 70);
    const HudInput& seen() const { return in; }               // 지난 틱에 채운 그대로. 붙은 애드온이 본다 (ChatPlace::feed)

    Hud hud;
    bool canJump() const { return waypoints.canJump(); }
    const Interaction* play = nullptr;  // 직접 조작할 때. 핫바와 조준점이 본다
    const HitResult* hit = nullptr;
    const BlockOutline* outliner = nullptr;
    bool hidden = false;                // F1
    std::function<bool()> debugOpen;    // F3 가 떠 있는가. 애드온이 묻는다
    void setLanguage(const Language* value) { hud.language = language = value, labelCodes.fill(std::numeric_limits<int>::max()); }
    bool firstPerson = true;            // F5
    void look(bool eyes) { firstPerson = in.firstPerson = eyes; }  // 틱이 없는 동안 카메라가 바뀌어도 조준점이 맞게
    bool online = false;                // 암호로 이어진 서버. 접속자 목록에 얼굴이 나온다
    bool hardcore = false, inGameScreen = false, effectsOnScreen = false;
    std::function<int()> queued;
    std::function<void(GuiGraphics&, const HudInput::Player&, int x, int y, int size, std::uint32_t color)> head;  // 얼굴 그리기
    const Sprite* portalSprite = nullptr;  // 네더 차원문 블록의 그림. 팩이 바뀔 때마다

private:
    struct Effect { int duration = 0, amplifier = 0; bool ambient = false, visible = true, icon = true; };
    Game& game;
    const Options& options;
    HudInput in;
    std::pair<int, int> listed{-1, -1};  // 팀과 접속자 목록을 마지막으로 만들었을 때의 번호 (Scoreboard::changes, Game::playersChanges)
    Waypoints waypoints;
    std::map<std::string, Effect> effects;
    std::map<Uuid, HudInput::Boss> bosses;
    std::vector<Uuid> bossOrder;
    const Language* language = nullptr;
    std::array<int, 9> labelCodes{};
    std::array<StyledText, 9> labels;
    std::optional<Component> header, footer;
    float experience = 0, saturation = 5;
    int level = 0, xpAge = 100, epoch = -1;
    void hands(const Entity& me);

    void chat(Component text, std::optional<HudInput::Tag> tag) { hud.addChat(std::move(text), std::move(tag), 0, Hud::ChatSource::Player); }
    void playerChat(Reader& r);
    Component decorate(Reader& r, Component content, Component* from = nullptr) const;  // ChatType.Bound.decorate
    void boss(Reader& r, std::int64_t millis);
};

}  // namespace mc
