#pragma once
// 뒤에 있는 세션을 보기만 하는 창 (docs/ADDONS.md 의 session:detach). 애드온이 열 때만 있고, 없으면 여기 있는 것은 하나도 돌지 않는다
// 키와 마우스는 게임에 가지 않는다. 눌렀는지와 닫았는지만 안다
#include "gpu.h"

#include <optional>

struct SDL_Window;
union SDL_Event;

namespace mc {

class ViewWindow {
public:
    // x, y: 모든 모니터를 이은 자리. 비면 윈도우가 고른다. 안 되면 예외
    ViewWindow(gpu::Device& device, const std::string& title, std::optional<std::pair<int, int>> at, int width, int height, bool hidden);
    ~ViewWindow();
    ViewWindow(const ViewWindow&) = delete;

    std::pair<int, int> size();        // 그릴 크기(픽셀). 내려 두었거나 다 가려졌거나 크기를 바꾸는 중이라 그릴 까닭이 없으면 0, 0
    void present(const gpu::Texture& image);  // 더 내보낼 수 없으면 예외
    void title(const std::string& text);
    bool broken() const { return screen->broken; }
    bool clicked = false, closed = false;

    static bool any() { return !all.empty(); }
    static bool take(const SDL_Event& e);  // 이 창들 가운데 하나의 일이면 참. 게임은 모르고 지나간다
    void poke(const std::string& what);    // 시험: 누르거나(click) 닫은(close) 것처럼, 창이 갑자기 사라진(break) 것처럼

private:
    static inline std::vector<ViewWindow*> all;
    SDL_Window* window = nullptr;
    std::string shown;
    const bool hidden;
    std::pair<int, int> real;              // 창의 픽셀
    std::uint64_t moved = 0;               // 크기가 마지막으로 바뀐 때
    std::optional<gpu::Swapchain> screen;
};

}  // namespace mc
