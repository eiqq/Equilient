#include "view_window.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace mc {

ViewWindow::ViewWindow(gpu::Device& device, const std::string& title, std::optional<std::pair<int, int>> at, int width, int height, bool hide) : shown(title), hidden(hide) {
    all.reserve(all.size() + 1);
    window = SDL_CreateWindow(title.c_str(), width, height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    try {
        if (!window || !SDL_Vulkan_CreateSurface(window, device.instance(), nullptr, &surface)) throw std::runtime_error(SDL_GetError());
        screen.emplace(device, surface, true);
        SDL_SetWindowMinimumSize(window, 160, 90);
        if (at) SDL_SetWindowPosition(window, at->first, at->second);
        SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");  // 놀던 창이 앞에 남는다
        const bool up = hidden || SDL_ShowWindow(window);
        SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
        if (!up) throw std::runtime_error(SDL_GetError());
    } catch (...) {
        if (screen) screen.reset();
        else if (surface) SDL_Vulkan_DestroySurface(device.instance(), surface, nullptr);
        if (window) SDL_DestroyWindow(window);
        throw;
    }
    SDL_GetWindowSizeInPixels(window, &real.first, &real.second);
    all.push_back(this);
}

ViewWindow::~ViewWindow() {
    all.erase(std::find(all.begin(), all.end(), this));
    screen.reset();
    SDL_DestroyWindow(window);
}

std::pair<int, int> ViewWindow::size() {
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    if (!hidden && flags & SDL_WINDOW_HIDDEN) closed = true;  // 우리는 숨기지 않는다. 창이 없어졌다
    if (closed || (!hidden && flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED))) return {0, 0};
    std::pair<int, int> now;
    SDL_GetWindowSizeInPixels(window, &now.first, &now.second);
    if (now != real) real = now, moved = SDL_GetTicks();
    if (moved && SDL_GetTicks() - moved < 150) return {0, 0};  // 끄는 동안 크기마다 화면 버퍼를 다시 만들면 놀던 창까지 끊긴다
    const double k = std::min(1., std::sqrt(2560. * 1440 / std::max(1., double(now.first) * now.second)));  // 큰 창은 늘려서 보인다
    return {int(now.first * k), int(now.second * k)};
}

void ViewWindow::present(const gpu::Texture& image) {
    if (!screen->broken) screen->present(image, real.first, real.second, false);
    if (screen->broken) throw std::runtime_error("the window is gone");
}

void ViewWindow::title(const std::string& text) {
    if (shown != text) SDL_SetWindowTitle(window, (shown = text).c_str());
}

bool ViewWindow::take(const SDL_Event& e) {
    SDL_Window* const of = SDL_GetWindowFromEvent(&e);
    const auto it = std::find_if(all.begin(), all.end(), [&](const ViewWindow* w) { return of && w->window == of; });
    if (it == all.end()) return false;
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) (*it)->clicked = true;
    if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) (*it)->closed = true;
    return true;
}

void ViewWindow::poke(const std::string& what) {
    SDL_Event e{};
    e.type = what == "close" ? SDL_EVENT_WINDOW_CLOSE_REQUESTED : SDL_EVENT_MOUSE_BUTTON_UP;
    if (what == "close") e.window.windowID = SDL_GetWindowID(window);
    else e.button.windowID = SDL_GetWindowID(window), e.button.button = SDL_BUTTON_LEFT;
    if (what == "click" || what == "close") SDL_PushEvent(&e);
#ifdef _WIN32
    if (what == "break") DestroyWindow(static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)));
#endif
}

}  // namespace mc
