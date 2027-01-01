#pragma once
// 지금 떠 있는 화면(가방, 채팅, 메뉴) 하나. 창에서 온 입력을 화면과 키 설정에 나눠 준다 (Gui.setScreen, MouseHandler, KeyboardHandler)
#include "screen.h"
#include "window.h"

namespace mc {

class ScreenStack {
public:
    ScreenStack(Window& window, Game& game, Interaction& play, Options& options);
    ~ScreenStack();

    ScreenHost host;  // send, sound, link, dialog, disconnect 는 만든 쪽이 채운다
    Screen* now() const { return screen.get(); }
    // 화면을 바꾼다. 비면 닫는다. 앞의 화면은 settle 까지 살아 있다 (자기 함수 안에서 스스로 닫을 수 있게)
    void open(std::unique_ptr<Screen> next);
    std::unique_ptr<Screen> take();                       // 떠 있는 화면을 닫지 않고 떼어 낸다 (대화 상자가 뒤에 깔아 둘 때)
    void adopt(std::unique_ptr<Screen> next);             // take 로 떼어 낸 뒤에 앉힌다. 떼어 낸 그 화면이면 아무 일도 없던 것이 된다
    std::function<std::unique_ptr<Screen>()> fallback;    // 닫았을 때 대신 뜰 것 (죽었으면 사망 화면). 빈 것을 주면 게임으로 돌아간다
    std::function<void(const std::vector<std::shared_ptr<Pack>>&)> applyPacks;  // 월드가 생기기 전에는 접속 화면에 얹는다
    bool playable = false;                                // 화면이 없으면 마우스를 잡고 논다. 로비면 거짓
    bool overlay = false;                                 // 리소스를 다시 읽는 동안 클릭과 글자는 가린다

    // 입력. 화면이 없을 때의 키와 단추는 options.keys 로 간다
    void input(const std::vector<WindowEvent>& events);
    std::function<bool(int key, bool control)> global;    // 어디서나 듣는 키 (전체 화면, 사진). 처리했으면 참. 마우스 단추는 음수
    std::function<bool(const KeyPress&, bool down)> debugKey;  // 화면이 안 쓴 키. F3 을 누른 채 누른 것이면 참
    std::function<void(float x, float y)> wheel;          // 화면이 없을 때
    std::function<void()> escape;                         // 화면이 없을 때의 Esc
    double turnX = 0, turnY = 0;                          // 잡힌 마우스가 이번에 움직인 거리

    void layout(int width, int height);  // GUI 좌표의 크기. 바뀌었을 때만 화면에 알린다
    void tick() { if (screen) screen->tick(), settle(); }
    void draw(GuiGraphics& g, float partial, bool pointer = true);  // 화면, 툴팁. pointer 가 거짓이면 마우스가 없는 셈 친다 (extractWithoutMouse)
    void settle();                              // 한 프레임의 입력과 틱이 끝난 뒤
    void refresh() { if (screen) arrange(false); }  // 글꼴이나 언어가 바뀌었다
    std::pair<double, double> mouse() const;    // GUI 좌표
    int width = 0, height = 0;

private:
    Window& window;
    std::unique_ptr<Screen> screen;
    std::vector<std::unique_ptr<Screen>> leaving;
    int active = 0;           // 화면 위에서 누르고 있는 단추
    int lastButton = 0;
    std::uint64_t lastScreen = 0;  // Screen::serial
    std::uint64_t taken = 0;
    bool lifted = false;      // take 로 떼어 낸 화면이 있다: 화면이 떠 있던 셈이다
    std::int64_t lastClick = 0;
    double movedX = 0, movedY = 0;
    bool usedModifier = false;
#if MC >= 260400
    std::pair<float, float> anchor;  // 키보드로 바꾼 때의 마우스 자리. 여기서 7 넘게 움직여야 다시 마우스다 (inputTypeAnchor)
    void setInput(InputType type);
#else
    bool escaping = false;    // 마지막 키가 Esc 다
#endif

    std::shared_ptr<Screen> extra;
    bool early = false;       // 창의 크기를 알기 전에 열려 아직 보이지 못했다
    bool fresh = false;       // 애드온이 아직 보지 않은 화면이다. 이때만 여는 것을 막을 수 있다
    unsigned decorated = 0;   // 애드온이 위젯을 붙인 때의 Screen::rebuilt
    std::map<int, bool> heard;  // 애드온이 누른 것을 들은 키와 단추(음수), 뗄 때까지. 참이면 화면에 넘기지 않았다. 여기 없는 것은 뗀 것도 알리지 않는다
    void arrange(bool first);
    void decorate();
    std::optional<bool> tell(const addons::ScreenInput& in);
    std::optional<bool> letGo(int code);
    void grab();
    void button(const WindowEvent& e, bool down);
    void key(const WindowEvent& e, bool down);
    std::pair<double, double> scaled(double x, double y) const;
};

}  // namespace mc
