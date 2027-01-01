#pragma once
// 채팅과 게임 화면에 무언가를 붙이는 애드온의 창구 (링크 미리보기). 본체는 이것만 알고, 그런 애드온이 꺼져 있거나 폴더째 없으면 아무 일도 하지 않는다
// 여럿이 함께 붙는다 (Hud::guests). ponytail: 말 아래에 비워 두는 줄은 먼저 달라고 한 하나만 갖는다. 둘이 줄을 달라고 하게 되면 Hud::Message 에 애드온마다의 줄 수를
#include "addon_api.h"
#include "../bytes.h"
#include "../component.h"

#include <filesystem>

namespace mc {

class BlockModels;
struct BiomeTint;
class Gizmos;
class GuiGraphics;
class Hud;
class ModelDrawer;
class HudFeed;
class SoundEngine;
struct GuiRect;
struct HudInput;
struct Image;
struct MousePress;
struct Options;
struct ScreenHost;
class ToastManager;

struct ChatPlace {
    ScreenHost& ui;              // 소리, 화면 열기, 링크 열기
    void* window = nullptr;      // 게임 창 (HWND)
    std::filesystem::path home;  // 이 인스턴스의 .minecraft
    std::function<void(const std::string& id, const Image& image)> texture;  // 이 이름으로 그릴 수 있게 올린다
    HudFeed* feed = nullptr;     // 이 화면의 HUD 와 그것이 보는 것: 체력, 효과, 겨눈 곳 (hud_feed.h). 없을 수 있다
    std::function<void(const std::string& id, std::string ogg)> offer;       // 이 이름으로 낼 수 있게 소리를 맡긴다 (SoundEngine::play). 빈 것을 주면 치운다
    std::function<SoundEngine*()> sound;  // 지금 장면의 소리. 장면을 새로 짓는 동안에는 nullptr
    const BlockModels* models = nullptr;  // 이 장면의 블록 모델: 어느 그림으로 그리는가. 없을 수 있다
    const std::vector<BiomeTint>* tints = nullptr;
    std::function<void(bool world)> watch;  // 세계를 그릴 때(true)나 화면에서 키를 누를 때(false) 불러 달라
    std::function<bool(const std::filesystem::path&)> folder;
    ToastManager* toasts = nullptr;  // 이 화면의 알림. 없을 수 있다
};

struct TabItem {
    Component text;
    std::optional<bool> checked;  // 있으면 앞에 네모를 그린다
    std::function<void()> run;    // 플레이어가 눌렀다
};

struct ChatInfo {
    const char* kind = "system";
    const Component* sender = nullptr;
    const Uuid* uuid = nullptr;
    const char* trust = nullptr;
    bool overlay = false;
    std::uint64_t serial = 0;
};
using ChatShade = std::vector<std::pair<const void*, float>>;  // 이 말을 흐리게 한 애드온마다의 투명도. 서로 곱한다
void shade(ChatShade& all, const void* who, std::optional<float> opacity);
struct ChatEdit {
    std::vector<Component> before, after;
    std::vector<std::pair<std::size_t, Component>> inserts;  // 글의 이 바이트 앞에 끼울 것
    const Language* words = nullptr;                         // 그 자리를 센 말
    ChatShade shades;
    std::optional<Component> replacement;
    std::size_t bytes = 0;
    bool hide = false;
    std::optional<Component> display;
    bool removed = false;
};

class ChatGuest {
public:
    struct Note { virtual ~Note() = default; };  // 말 하나에 딸린 것
    struct Said {
        const Component& text;
        const Language& language;
        std::shared_ptr<Note>& note;             // 처음에는 비어 있다. 애드온이 만들어 둔다
        bool local = false;                      // 서버가 보낸 것이 아니라 이 클라이언트가 만든 말이다
        const StyledText* hovered = nullptr;      // 가리킨 줄
    };
    struct Tail { int rows = 0, width = 0; Style style; };  // 말 아래에 비워 둘 줄. style 은 누를 수 있게
    virtual ~ChatGuest() = default;
    virtual bool settings(const addons::Values& at) = 0;                         // 프레임마다. 지난 말들을 다시 늘어놓아야 하면 참
    virtual bool keys(Options& options, Hud& hud) = 0;                           // 틱마다. 설정을 바꿨으면 참
    virtual void spare(int /*key*/, bool /*down*/) {}                            // 칸이 있는 화면의 키 (ScreenHost::spare)
    virtual void idle() {}                                                       // 월드 밖(타이틀, 접속하는 중)의 틱마다
    virtual bool frame(int scale, bool seen) = 0;                                // 프레임마다. 화면이 달라졌으면 참. scale: GUI 배율, seen: 다른 화면에 가려지지 않았다
    virtual Tail said(const Said& m, bool fresh, int width, std::int64_t now) = 0;  // 말을 늘어놓을 때. fresh: 처음이다. width: 채팅의 너비
    virtual void row(GuiGraphics& g, const HudInput& in, Note& note, const GuiRect& area, int from, int to, float opacity) = 0;  // 비워 둔 줄들. from, to: 보이는 높이
    virtual void draw(GuiGraphics& g, const HudInput& in) = 0;                   // 채팅 다음에
    virtual void part(int /*id*/, GuiGraphics&, const HudInput&, const GuiRect&) {}  // HUD 의 요소에 끼어들어 그리기로 한 것 (HudParts 의 번호)
    virtual void filter(const Component&, const ChatInfo&, ChatEdit&) {}
    virtual void beforeChat(GuiGraphics&, const HudInput&) {}
    virtual void chatOverlay(GuiGraphics&, int, int, int) {}  // 채팅 입력란 위. 마우스 x, y, 한 쪽 줄 수
    virtual bool scrolled(double, double, double) { return false; }
    virtual void overlay(const Component&, Hud&) {}            // 서버에서 온 겹침말
    virtual void left() {}
    virtual void world(Gizmos& /*shapes*/, ModelDrawer& /*drawer*/, float /*partial*/) {}  // 프레임마다 세계를 그릴 때: 세계 안에 더 그릴 선, 상자, 글 (F3 의 도형과 같은 길)
    virtual void hover(GuiGraphics& g, const Said& m, int x, int y) = 0;         // 채팅창에서 이 말을 가리키고 있다
    virtual bool pressed(const MousePress& e, Note* on) = 0;                     // 채팅창에서. on: 비워 둔 줄을 눌렀으면 그 말의 것. 참이면 본체는 더 보지 않는다
    virtual bool dragged(double x, double y) = 0;
    virtual void released() = 0;
    virtual void cleared() = 0;                                                  // 채팅을 모두 지웠다
};

}  // namespace mc
