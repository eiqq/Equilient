#pragma once
// 창과 키보드·마우스·글자 입력 (SDL3, 바닐라와 같은 DLL. com.mojang.blaze3d.platform.Window, SDLEventHandler, TextInputManager)
#include "gpu.h"
#include "image.h"
#include "monitor.h"

#include <optional>
#include <set>

struct SDL_Window;

namespace mc {

struct WindowEvent {
    enum Kind { KeyDown, KeyUp, Text, Compose, ButtonDown, ButtonUp, Move, Wheel, Drop, FocusGained, FocusLost, Quit } kind;
    int key = 0;                           // 자판의 자리(SDL_Scancode) 또는 마우스 단추 (1 왼쪽, 2 가운데, 3 오른쪽)
    int code = 0;                          // 글자(SDL_Keycode)
    int mods = 0;                          // SDL_Keymod
    bool repeat = false;
    float x = 0, y = 0, dx = 0, dy = 0;    // 마우스 자리(창 좌표)와 움직인 거리. Wheel 이면 x 가로, y 세로
    bool fresh = false;                    // Move: 창에 들어오거나 마우스를 놓은 뒤 처음 온 자리
    std::string text;                      // Text: 입력이 끝난 글자. Compose: 조합 중인 글자(비면 끝났다). Drop: 파일
    int caret = 0, selected = 0;           // Compose 의 글자 수 단위
};

class Window {
public:
    bool asleep = false;                   // 뒤에 있는 탭이 도는 동안 (tabs.h). 마우스도 키도 없는 것처럼 답하고, 시켜도 창을 건드리지 않는다
    // natives: SDL3.dll 이 있는 폴더. 다른 SDL 함수를 부르기 전에 먼저 만든다
    // hidden: 창을 띄우지 않는다 (대본대로 움직이는 시험). app: 크기를 윈도우의 배율만큼 키우고, 모니터보다 크면 줄인다 (런처)
    // fit: 모니터가 작아졌으면 제목 줄까지 화면에 들게 줄인다 (기억해 둔 크기)
    Window(const std::filesystem::path& natives, const std::string& title, int width, int height, bool hidden = false, bool app = false, bool fit = false);
    ~Window();
    Window(const Window&) = delete;

    static std::vector<const char*> vulkanExtensions();
    VkSurfaceKHR createSurface(VkInstance instance);

    std::vector<WindowEvent> poll();       // 쌓인 것을 온 차례대로
    void moved(const WindowEvent& e) { mouseX = e.x, mouseY = e.y; }  // Move 를 처리할 때마다. 그때의 mouse() 가 된다
    void pretend(WindowEvent e);           // 온 셈 친다 (대본). 창이 앞에 있는 셈도 된다
    bool focused() const { return focus; }
    bool unseen() const { return hidden; }  // 대본대로 움직이는 시험이라 띄우지 않았다
    bool pressed(int key) const;
    std::pair<int, int> size() const;      // 픽셀
    std::pair<int, int> points() const;    // 마우스 자리와 같은 단위

    void grabMouse(bool on);               // 숨기고 움직인 거리만 받는다. 놓으면 가운데에 나타난다
    bool mouseGrabbed() const { return grabbed && !asleep; }
    std::pair<float, float> mouse() const; // 지금 자리
    const bool* keyboard(int& count) const;  // [SDL_Scancode] 눌려 있는가

    void textInput(bool on);               // 글자와 한글 조합을 받는다
    void textArea(int x, int y, int w, int h);  // 입력기의 창이 붙을 곳 (창 좌표)

    std::pair<int, int> desktop() const;   // 주 모니터의 크기
    float displayScale() const;            // 윈도우의 화면 배율 (150% 면 1.5)
    std::string refreshRate() const;       // VideoMode.refreshRateLabel
    void setTitle(const std::string& title);
    void setIcon(const std::vector<Image>& sizes);  // 큰 것부터. 부르지 않으면 exe 의 아이콘
    struct Placement { int width, height; bool maximized; } placement{};  // 전체 화면이 아닐 때의 크기. 다음에 그대로 연다
    void show(bool maximized = false);                           // 만든 창은 이것을 부를 때까지 보이지 않는다. 작업 표시줄이 처음 본 아이콘을 기억하므로 아이콘부터 단다
    struct Mode { int width, height, red, green, blue; float rate; std::string id() const; };  // id 는 options.txt 의 fullscreenResolution (VideoMode.write)
    std::vector<Mode> modes() const;       // 지금 있는 모니터가 되는 것
    // exclusive: 모니터를 독차지한다. mode: 그때의 해상도, 비면 지금 것. monitor: Monitor::id. 비었거나 뽑아 갔으면 창이 있는 곳
    void setFullscreen(bool on, bool exclusive = false, const std::string& mode = {}, const std::string& monitor = {});
    std::vector<Monitor> monitors() const;
    void confine(bool on);                 // 테두리 없는 전체 화면에서도 마우스가 다른 모니터로 나가지 않게 한다. 독차지한 화면에서는 늘 그렇다
    void minimizeWhenLeft(std::optional<bool> on);  // 독차지한 전체 화면에서 다른 창으로 가면 최소화한다. 비면 그 버전의 바닐라대로
    bool resting() const;                  // 최소화했거나, 독차지한 전체 화면에서 다른 창으로 갔다 (FramerateLimitTracker 의 WINDOW_ICONIFIED)
    void quitShortcuts(bool on);           // Alt+F4 로 끌 수 있는가
    void raise();                          // 앞으로 데려온다
    void flash();                          // 뒤에 있으면 작업 표시줄에서 깜박인다. 앞으로 오면 그친다
    void* handle() const;                  // HWND
    void cursor(int shape);                // GuiGraphics::cursor
    void showCursor(bool on);              // 26.4: 키보드로 화면을 다루는 동안 감춘다
    static std::string clipboard();
    static void copy(const std::string& text);
    static void browse(const std::string& url);

private:
    SDL_Window* window = nullptr;
    std::vector<WindowEvent> pretended;
    std::set<int> acting;                  // 대본이 누르고 있는 키
    std::array<int, 4> area{};
    std::optional<std::pair<int, int>> home;  // 다른 모니터에서 전체 화면이 된 동안: 창으로 돌아올 자리
    bool confined = false;
    void holdMouse();
    bool grabbed = false, focus = true, hidden = false, typing = false, skip = true;  // skip: 다음에 온 자리는 기준으로만 삼는다 (ignoreFirstMove)
    float mouseX = 0, mouseY = 0;
    int shape = 0;
};

}  // namespace mc
