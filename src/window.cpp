#include "window.h"
#include "view_window.h"

#include "version.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <charconv>

namespace mc {

static std::runtime_error sdlError(const char* what) { return std::runtime_error(std::string(what) + ": " + SDL_GetError()); }

Window::Window(const std::filesystem::path& natives, const std::string& title, int width, int height, bool hide, bool app, bool fit) : hidden(hide) {
    SetDllDirectoryW(std::filesystem::absolute(natives).c_str());  // SDL3.dll 은 처음 부를 때 여기서 찾는다
    // RenderSystem.initBackendSystem
    for (const auto& [name, value] : {std::pair{"SDL_NO_SIGNAL_HANDLERS", "1"}, {"SDL_QUIT_ON_LAST_WINDOW_CLOSE", "0"}, {"SDL_MOUSE_FOCUS_CLICKTHROUGH", "1"}, {"SDL_ENABLE_SCREEN_KEYBOARD", "0"}, {"SDL_IME_IMPLEMENTED_UI", "composition"}})
        SDL_SetHint(name, value);
    minimizeWhenLeft({});
    if (!SDL_Init(SDL_INIT_VIDEO)) throw sdlError("Could not start SDL");
    if (app) {
        const SDL_DisplayID display = SDL_GetPrimaryDisplay();
        const float scale = std::max(1.f, SDL_GetDisplayContentScale(display));
        SDL_Rect room{0, 0, width, height};
        SDL_GetDisplayUsableBounds(display, &room);
        width = std::min(int(float(width) * scale), room.w * 9 / 10), height = std::min(int(float(height) * scale), room.h * 9 / 10);
    }
    window = SDL_CreateWindow(title.c_str(), width, height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (!window) throw sdlError("Could not create the window");
    SDL_SetWindowMinimumSize(window, 320, 240);
    // 게임은 주 모니터의 가운데에 뜬다. 모니터만 한 창은 제목 줄이 화면 밖으로 나가 화면에 꼭 맞는다
    if (SDL_Rect m{}, room{}; !app && SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &m)) {
        int title = 0, y = m.y + (m.h - height) / 2;
        if (fit && SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &room) && SDL_GetWindowBordersSize(window, &title, nullptr, nullptr, nullptr)) {
            width = std::min(width, room.w), height = std::min(height, room.h - title);
            SDL_SetWindowSize(window, width, height);
            y = std::max(m.y + (m.h - height) / 2, room.y + title);
        }
        SDL_SetWindowPosition(window, m.x + (m.w - width) / 2, y);
    }
    placement = {width, height, false};
}

Window::~Window() {
    SDL_DestroyWindow(window);
    SDL_Quit();
}

std::vector<const char*> Window::vulkanExtensions() {
    Uint32 n = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&n);
    if (!names) throw sdlError("Could not list the Vulkan extensions");
    return {names, names + n};
}

VkSurfaceKHR Window::createSurface(VkInstance instance) {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface)) throw sdlError("Could not create the Vulkan surface");
    return surface;
}

void Window::pretend(WindowEvent e) {
    const bool button = e.kind == WindowEvent::ButtonDown || e.kind == WindowEvent::ButtonUp;
    if (e.kind == WindowEvent::KeyDown || e.kind == WindowEvent::ButtonDown) acting.insert(button ? -e.key : e.key);
    else if (e.kind == WindowEvent::KeyUp || button) acting.erase(button ? -e.key : e.key);
    pretended.push_back(std::move(e));
}

std::vector<WindowEvent> Window::poll() {
    std::vector<WindowEvent> out;
    out.swap(pretended);
    float lastX = mouseX, lastY = mouseY;
    for (SDL_Event e; SDL_PollEvent(&e);) {
        if (ViewWindow::any() && ViewWindow::take(e)) continue;
        switch (e.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: out.push_back({WindowEvent::Quit}); break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                WindowEvent k{e.type == SDL_EVENT_KEY_DOWN ? WindowEvent::KeyDown : WindowEvent::KeyUp};
                k.key = e.key.scancode, k.code = int(e.key.key), k.mods = e.key.mod, k.repeat = e.key.repeat;
                out.push_back(std::move(k));
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                WindowEvent b{e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? WindowEvent::ButtonDown : WindowEvent::ButtonUp};
                b.key = e.button.button, b.mods = SDL_GetModState();
                out.push_back(std::move(b));
                break;
            }
            case SDL_EVENT_MOUSE_MOTION: {
                WindowEvent m{WindowEvent::Move};
                m.x = e.motion.x, m.y = e.motion.y;
                if (focus && !skip) m.dx = grabbed ? e.motion.xrel : e.motion.x - lastX, m.dy = grabbed ? e.motion.yrel : e.motion.y - lastY;
                m.fresh = skip;
                lastX = e.motion.x, lastY = e.motion.y, skip = false;
                out.push_back(std::move(m));
                break;
            }
            case SDL_EVENT_MOUSE_WHEEL: {
                WindowEvent w{WindowEvent::Wheel};
                w.x = e.wheel.x, w.y = e.wheel.y;
                out.push_back(std::move(w));
                break;
            }
            case SDL_EVENT_TEXT_INPUT:
            case SDL_EVENT_DROP_FILE: {
                WindowEvent t{e.type == SDL_EVENT_TEXT_INPUT ? WindowEvent::Text : WindowEvent::Drop};
                const char* text = e.type == SDL_EVENT_TEXT_INPUT ? e.text.text : e.drop.data;
                if (text) t.text = text, out.push_back(std::move(t));
                break;
            }
            case SDL_EVENT_TEXT_EDITING: {
                WindowEvent c{WindowEvent::Compose};
                if (e.edit.text) c.text = e.edit.text;
                c.caret = e.edit.start, c.selected = e.edit.length;
                out.push_back(std::move(c));
                break;
            }
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_MAXIMIZED:
            case SDL_EVENT_WINDOW_RESTORED:
                if (const SDL_WindowFlags f = SDL_GetWindowFlags(window); !(f & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED))) {
                    placement.maximized = (f & SDL_WINDOW_MAXIMIZED) != 0;
                    if (!placement.maximized) std::tie(placement.width, placement.height) = points();
                }
                break;
            case SDL_EVENT_WINDOW_MOUSE_ENTER:
            case SDL_EVENT_WINDOW_MOUSE_LEAVE: skip = true; break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED: focus = true, out.push_back({WindowEvent::FocusGained}); break;
            case SDL_EVENT_WINDOW_FOCUS_LOST: focus = false, out.push_back({WindowEvent::FocusLost}); break;
            default: break;
        }
    }
    return out;
}

void Window::grabMouse(bool on) {
    if (asleep || grabbed == on) return;
    grabbed = on, skip = skip || on;
    const auto [w, h] = points();
    mouseX = float(w / 2), mouseY = float(h / 2);
    if (hidden) return;
    SDL_SetWindowRelativeMouseMode(window, on);
    SDL_WarpMouseInWindow(window, mouseX, mouseY);
}

std::pair<float, float> Window::mouse() const { return {mouseX, mouseY}; }

const bool* Window::keyboard(int& count) const {
    static const bool none[1]{};
    return asleep || (ViewWindow::any() && !focus) ? count = 1, none : SDL_GetKeyboardState(&count);
}
bool Window::pressed(int key) const {
    if (asleep) return false;
    if (acting.count(key)) return true;
    if (!focus || !key) return false;
    if (key < 0) return key >= -32 && (SDL_GetMouseState(nullptr, nullptr) & (1u << (-key - 1)));
    int count = 0;
    const bool* keys = keyboard(count);
    return key < count && keys[key];
}

void Window::textInput(bool on) {
    if (asleep || typing == on) return;
    typing = on;
    if (hidden) return;
    if (on) SDL_StartTextInput(window), SDL_ClearComposition(window);
    else SDL_StopTextInput(window);
}

void Window::textArea(int x, int y, int w, int h) {
    if (asleep) return;
    if (const std::array<int, 4> next{x, y, std::max(1, w), std::max(1, h)}; next != area) {
        area = next;
        const SDL_Rect r{area[0], area[1], area[2], area[3]};
        SDL_SetTextInputArea(window, &r, -1);
    }
}

std::pair<int, int> Window::desktop() const {
    SDL_Rect r{};
    SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r);
    return {r.w, r.h};
}

float Window::displayScale() const {
    const float s = SDL_GetWindowDisplayScale(window);
    return s > 0 ? s : 1;
}

std::string Window::refreshRate() const {
    const SDL_DisplayMode* mode = SDL_GetWindowFullscreenMode(window);
    if (!mode) mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    if (!mode) return "0";
    char label[24];
    std::snprintf(label, sizeof label, mode->refresh_rate == std::rint(mode->refresh_rate) ? "%.0f" : "%.2f", double(mode->refresh_rate));
    return label;
}

void Window::setTitle(const std::string& title) { SDL_SetWindowTitle(window, title.c_str()); }

void Window::show(bool maximized) {
    if (hidden) return;
    if (maximized) SDL_MaximizeWindow(window);
    SDL_ShowWindow(window);
}

void Window::setIcon(const std::vector<Image>& sizes) {
    SDL_Surface* first = nullptr;
    for (const Image& i : sizes) {
        SDL_Surface* s = SDL_CreateSurfaceFrom(i.width, i.height, SDL_PIXELFORMAT_RGBA32, const_cast<std::uint8_t*>(i.rgba.data()), i.width * 4);
        if (!first) first = s;
        else if (s) SDL_AddSurfaceAlternateImage(first, s), SDL_DestroySurface(s);
    }
    if (first) SDL_SetWindowIcon(window, first), SDL_DestroySurface(first);
    // 작업 표시줄은 창이 뜨자마자 아이콘을 묻고, 장치를 준비하느라 대답이 늦으면 창 종류의 아이콘을 쓴다. 그것도 같은 것으로
    const HWND h = static_cast<HWND>(handle());
    SetClassLongPtrW(h, GCLP_HICON, SendMessageW(h, WM_GETICON, ICON_BIG, 0)), SetClassLongPtrW(h, GCLP_HICONSM, SendMessageW(h, WM_GETICON, ICON_SMALL, 0));
}

std::vector<Window::Mode> Window::modes() const {
    std::vector<Mode> out;
    int n = 0;
    SDL_DisplayMode** all = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(window), &n);
    for (int i = 0; all && i < n; i++) {
        const SDL_PixelFormatDetails* f = SDL_GetPixelFormatDetails(all[i]->format);
        const Mode m{all[i]->w, all[i]->h, f ? f->Rbits : 8, f ? f->Gbits : 8, f ? f->Bbits : 8, all[i]->refresh_rate};
        if (m.red >= 8 && m.green >= 8 && m.blue >= 8) out.push_back(m);
    }
    SDL_free(all);
    return out;
}

std::string Window::Mode::id() const {
    char number[32];
    const auto end = std::to_chars(number, number + sizeof number, rate).ptr;
    std::string shown(number, end);
    if (shown.find('.') == shown.npos) shown += ".0";  // 자바의 Float.toString
    std::string out = "{";
    for (const auto& [name, value] : {std::pair{"width", width}, {"height", height}, {"red_bits", red}, {"green_bits", green}, {"blue_bits", blue}}) out += "\"" + std::string(name) + "\":" + std::to_string(value) + ",";
    return out + "\"refresh_rate\":" + shown + "}";
}

namespace {
struct Screen {
    SDL_DisplayID display;
    Monitor monitor;
};
std::vector<Screen> screens(SDL_DisplayID current) {
    std::vector<Screen> out;
    int n = 0;
    SDL_DisplayID* const all = SDL_GetDisplays(&n);
    for (int i = 0; all && i < n; i++) {
        const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(all[i]);
        const char* name = SDL_GetDisplayName(all[i]);
        if (!mode || !name) continue;
        const auto same = std::count_if(out.begin(), out.end(), [&](const Screen& s) { return s.monitor.name == name; });
        out.push_back({all[i], {name + (same ? " #" + std::to_string(same + 1) : std::string()), name, mode->w, mode->h, mode->refresh_rate, all[i] == current}});
        if (SDL_Rect r{}; SDL_GetDisplayBounds(all[i], &r)) out.back().monitor.x = r.x, out.back().monitor.y = r.y;
    }
    SDL_free(all);
    return out;
}
}  // namespace

std::vector<Monitor> Window::monitors() const {
    std::vector<Monitor> out;
    for (Screen& s : screens(SDL_GetDisplayForWindow(window))) out.push_back(std::move(s.monitor));
    return out;
}

void Window::setFullscreen(bool on, bool exclusive, const std::string& wanted, const std::string& monitor) {
    if (hidden) return;
    const SDL_DisplayID here = SDL_GetDisplayForWindow(window);
    SDL_DisplayID display = here;
    if (on && !monitor.empty()) for (const Screen& s : screens(here)) if (s.monitor.id == monitor) display = s.display;
    SDL_DisplayMode found{};
    bool alone = false;
    if (const SDL_DisplayMode* now = SDL_GetDesktopDisplayMode(display); on && exclusive && now) {
        found = *now;
        for (const Mode& m : modes()) if (m.id() == wanted) found.w = m.width, found.h = m.height, found.refresh_rate = m.rate;
        alone = SDL_GetClosestFullscreenDisplayMode(display, found.w, found.h, found.refresh_rate, true, &found);
    }
    SDL_SetWindowFullscreenMode(window, alone ? &found : nullptr);
    if (display != here) {  // 테두리 없는 전체 화면은 창이 있는 모니터에 선다. 창으로 돌아올 때는 있던 자리로
        if (int x = 0, y = 0; !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) && SDL_GetWindowPosition(window, &x, &y)) home = {x, y};
        SDL_SetWindowPosition(window, int(SDL_WINDOWPOS_CENTERED_DISPLAY(display)), int(SDL_WINDOWPOS_CENTERED_DISPLAY(display)));
    }
    SDL_SetWindowFullscreen(window, on);
    SDL_SyncWindow(window);
    if (const auto back = on ? std::nullopt : std::exchange(home, std::nullopt)) SDL_SetWindowPosition(window, back->first, back->second);
    holdMouse();
}

void Window::holdMouse() { SDL_SetWindowMouseGrab(window, (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) && (confined || SDL_GetWindowFullscreenMode(window))); }

void Window::confine(bool on) {
    if (std::exchange(confined, on) != on && !hidden) holdMouse();
}

void Window::minimizeWhenLeft(std::optional<bool> on) {
    // auto: 독차지한 화면에서만 최소화한다. 26.4 부터의 바닐라가 정하지 않고 두는 것과 같다
    SDL_SetHint("SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS", on.value_or(MC >= 260400) ? "auto" : "0");
}

bool Window::resting() const {
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    // 26.4 부터는 최소화했을 때만이다. (FramerateLimitTracker.getThrottleReason)
    return (flags & SDL_WINDOW_MINIMIZED) != 0 || (MC < 260400 && !focus && (flags & SDL_WINDOW_FULLSCREEN) != 0 && SDL_GetWindowFullscreenMode(window) != nullptr);
}

void Window::quitShortcuts(bool on) { SDL_SetHint("SDL_WINDOWS_CLOSE_ON_ALT_F4", on ? "1" : "0"); }
void* Window::handle() const { return SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr); }
void Window::flash() { if (!hidden && !focus) SDL_FlashWindow(window, SDL_FLASH_UNTIL_FOCUSED); }
void Window::raise() {
    if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(window);
    SDL_RaiseWindow(window);
}

void Window::cursor(int next) {
    if (asleep || next == shape || hidden) return;
    static SDL_Cursor* made[SDL_SYSTEM_CURSOR_COUNT]{};
    SDL_Cursor*& c = made[shape = next];
    if (!c) c = SDL_CreateSystemCursor(SDL_SystemCursor(next));
    SDL_SetCursor(c);
}

void Window::showCursor(bool on) {
    if (asleep || hidden) return;
    if (on) SDL_ShowCursor();
    else SDL_HideCursor();
}

std::string Window::clipboard() {
    char* text = SDL_GetClipboardText();
    std::string out = text ? text : "";
    SDL_free(text);
    return out;
}
void Window::copy(const std::string& text) {
    if (!text.empty()) SDL_SetClipboardText(text.c_str());
}
void Window::browse(const std::string& url) { SDL_OpenURL(url.c_str()); }

std::pair<int, int> Window::size() const {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    return {w, h};
}

std::pair<int, int> Window::points() const {
    int w = 0, h = 0;
    SDL_GetWindowSize(window, &w, &h);
    return {w, h};
}

}  // namespace mc
