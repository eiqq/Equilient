#include "screen_stack.h"

namespace mc {

ScreenStack::ScreenStack(Window& w, Game& game, Interaction& play, Options& options) : host{game, play, options}, window(w) {
    host.open = [this](std::unique_ptr<Screen> next) { open(std::move(next)); };
    host.now = [this] { return screen.get(); };
    host.playerDown = [this](int key) { return playable && !overlay && !screen && window.pressed(key); };
    host.clipboard = [] { return Window::clipboard(); };
    host.copy = [](const std::string& text) { Window::copy(text); };
    host.browse = [](const std::string& url) { Window::browse(url); };
}

ScreenStack::~ScreenStack() = default;

std::pair<double, double> ScreenStack::scaled(double x, double y) const {
    const auto [w, h] = window.points();
    return {x * width / std::max(1, w), y * height / std::max(1, h)};
}

std::pair<double, double> ScreenStack::mouse() const {
    const auto [x, y] = window.mouse();
    return scaled(double(x), double(y));
}

#if MC >= 260400
void ScreenStack::setInput(InputType type) {  // Minecraft.setLastInputType, MouseHandler.onInputTypeChanged
    const bool keys = host.byKeys();
    host.input = type;
    if (keys == host.byKeys()) return;
    window.showCursor(keys);
    if (!keys) anchor = window.mouse();
}
#endif

void ScreenStack::arrange(bool first) {
    auto* now = screen.get();
    now->layout(width, height);
    if (now != screen.get() || !addons::Controls::screen) return;
    const auto info = now->panel();
    if (info.name && !addons::Controls::screen(host, *now, info, extra) && first && !info.protectedMenu && now == screen.get()) {
        extra.reset();
        now->refused();
        if (now == screen.get()) open(nullptr);
    }
}

void ScreenStack::open(std::unique_ptr<Screen> next) {
    if (auto old = std::exchange(extra, {})) old->closed();
    if (host.spare) host.spare(0, false);
#if MC >= 260400
    if (!screen && !lifted) {  // Gui.setScreen
        setInput(InputType::Mouse);
        if (next && playable && host.send) host.play.stopDestroy(host.send);
    }
    lifted = false;
#else
    if (!screen && !std::exchange(lifted, false)) host.input = InputType::Mouse;  // Gui.setScreen
#endif
    if (screen) {
        window.textInput(false);
        Screen* old = screen.get();
        leaving.push_back(std::move(screen));
        old->closed();
    }
    if (!next && fallback) next = fallback();
    screen = std::move(next);
    if (screen) {
#if MC >= 260400
        const bool held = window.mouseGrabbed();
        window.grabMouse(false);
        if (held) anchor = window.mouse();
        host.options.keys.releaseAll();
        arrange(true);
        if (!screen) return;
        if (host.byKeys()) screen->initialFocus();
#else
        window.grabMouse(false);
        host.options.keys.releaseAll();
        arrange(true);
        if (!screen) return;
        // ponytail: 되돌아온 화면은 새로 만든 것이라도 초점이 없다. Esc 만 안다. "완료"를 Enter 로 누른 것까지 가리려면 부르는 쪽이 알려야 한다
        if (host.input != InputType::Mouse && !escaping) screen->initialFocus();
#endif
    } else if (playable) {
        host.options.keys.restoreToggleStatesOnScreenClosed();
        grab();
    }
}

std::unique_ptr<Screen> ScreenStack::take() {
    taken = screen ? screen->serial : 0;
    lifted = screen != nullptr;
    return std::move(screen);
}

void ScreenStack::adopt(std::unique_ptr<Screen> next) {
    if ((next ? next->serial : 0) == taken) screen = std::move(next), lifted = false;
    else open(std::move(next));
}

void ScreenStack::settle() {
    leaving.clear();
    const auto area = extra && extra->inputCaptured() ? extra->textArea() : screen ? screen->textArea() : std::nullopt;
    window.textInput(area.has_value());
    if (area) {
        const auto [w, h] = window.points();
        const double kx = double(w) / std::max(1, width), ky = double(h) / std::max(1, height);
        window.textArea(int(std::lround(area->x * kx)), int(std::lround(area->y * ky)), int(std::lround(area->w * kx)), int(std::lround(area->h * ky)));
    }
}

void ScreenStack::layout(int w, int h) {
    if (w == width && h == height) return;
    width = w, height = h;
    if (screen) arrange(false);
#if MC >= 260400
    if (screen && host.byKeys()) screen->initialFocus();
#endif
}

void ScreenStack::draw(GuiGraphics& g, float partial, bool pointer) {
    if (!screen) return;
    const auto [x, y] = pointer ? mouse() : std::pair{-1.0, -1.0};
    auto* before = screen.get();
    screen->draw(g, int(x), int(y), partial);
    if (extra && screen.get() == before) extra->draw(g, int(x), int(y), partial);
    g.extractDeferredElements();
}

void ScreenStack::grab() {
    if (!window.focused() || window.mouseGrabbed()) return;
    int count = 0;
    const bool* keyboard = window.keyboard(count);
    host.options.keys.setAll(keyboard, count);
    window.grabMouse(true);
}

void ScreenStack::button(const WindowEvent& e, bool down) {
#if MC >= 260400
    if (screen) setInput(InputType::Mouse);
#else
    if (screen) host.input = InputType::Mouse;
#endif
    active = down ? e.key : 0;
    auto& keys = host.options.keys;
    if ((addons::Controls::press || keys.filtering()) && keys.intercept(-e.key, down, false, playable && !screen && !overlay)) return;
    if (overlay) return;
    InputMods mods{e.mods};
    if (down && global && !(extra && extra->choosingKey()) && !(host.spare && screen && screen->guestScreen() && screen->choosingKey()) && global(-e.key, mods.control())) return;
    if (!screen) {
        if (playable && down) grab();
    } else {
        const auto [x, y] = mouse();
        const MousePress press{x, y, e.key, mods, false};
        Screen* s = screen.get();
        if (auto layer = extra; layer && !s->choosingKey() && (down ? layer->pressed(press) : layer->released(press))) return;
        if (down) {
            const std::int64_t now = host.millis();
            MousePress first = press;
            const std::uint64_t serial = s->serial;
            first.twice = lastScreen == serial && lastButton == e.key && now - lastClick < 250;
            if (s->pressed(first)) {
                lastScreen = serial, lastButton = e.key, lastClick = now;
                return;
            }
        } else if (s->released(press)) {
            return;
        }
    }
    if (screen || overlay) return;
    host.options.keys.set(-e.key, down);
    if (down) host.options.keys.click(-e.key);
}

void ScreenStack::key(const WindowEvent& e, bool down) {
    KeyBinds& keys = host.options.keys;
    if ((addons::Controls::press || keys.filtering()) && keys.intercept(e.key, down, e.repeat, playable && !screen && !overlay)) return;
    if (auto layer = extra; layer && screen && !screen->choosingKey() && (e.key != 41 || layer->choosingKey()) && layer->inputCaptured()) {
        const KeyPress press{e.key, e.code, {e.mods}, e.repeat};
        if (down) layer->key(press);
        else layer->keyUp(press);
        return;
    }
    if (screen && e.key == 41 && down && !screen->choosingKey() && (screen->guestScreen() || screen->slotItem(0) || !host.clientCommands.empty())) host.escaped = true;
    if (host.escaped && !screen && down && !e.repeat && e.key != 41) host.escaped = false;
    static const int kModifier = keys.find("key.debug.modifier");
    const InputMods mods{e.mods};
    keys.shiftDown = mods.shift();
    const bool modifier = keys.isDown(kModifier);
#if MC >= 260400
    if (screen) if (const auto type = inputType({e.key, e.code, mods, e.repeat}, screen->inputCaptured())) setInput(*type);
#else
    escaping = e.key == 41;
    if (screen && e.code == 9) host.input = InputType::Tab;  // KeyboardHandler.keyPress: 뗄 때도 본다
    if (screen && e.code >= 1073741903 && e.code <= 1073741906) host.input = InputType::Arrow;
#endif
    if (down && !e.repeat && !modifier && global && (!screen || screen->allowGlobalShortcut()) && global(e.key, mods.control())) return;
    if (screen) {
        const KeyPress press{e.key, e.code, mods, e.repeat};
        Screen* before = screen.get();
        const std::uint64_t serial = before->serial;
        const bool notify = host.spare && !e.repeat && e.key && e.key != 41 && before->slotItem(0) && !before->textArea();
        const bool handled = down ? screen->key(press) : screen->keyUp(press);
        if (notify && screen && screen->serial == serial && !screen->textArea()) host.spare(e.key, down);
        if (handled) {
            if (down && !screen) keys.set(e.key, false);
            return;
        }
    }
    const bool plays = !screen;
    const bool did = debugKey && debugKey(KeyPress{e.key, e.code, mods, e.repeat}, down);
    if (!down) return keys.set(e.key, false);
    if (!plays) return;
    if (e.key == 41 && !modifier) {  // Esc
        if (escape) escape();
        return;
    }
    if (did) return keys.set(e.key, false);
    keys.set(e.key, true);
    keys.click(e.key);
}

void ScreenStack::input(const std::vector<WindowEvent>& events) {
    turnX = turnY = 0;
    std::vector<std::string> dropped;
    for (const WindowEvent& e : events) {
        switch (e.kind) {
            case WindowEvent::KeyDown: key(e, true); break;
            case WindowEvent::KeyUp: key(e, false); break;
            case WindowEvent::ButtonDown: button(e, true); break;
            case WindowEvent::ButtonUp: button(e, false); break;
            case WindowEvent::Move:
                window.moved(e), movedX += double(e.dx), movedY += double(e.dy);
#if MC >= 260400
                if (e.fresh) anchor = {e.x, e.y};
                else if (screen && host.byKeys() && !window.mouseGrabbed()) {
                    const auto [dx, dy] = scaled(double(e.x - anchor.first), double(e.y - anchor.second));
                    if (dx * dx + dy * dy > 49) setInput(InputType::Mouse);
                }
#endif
                break;
            case WindowEvent::Wheel: {
#if MC >= 260400
                setInput(InputType::Mouse);
#endif
                if (overlay) break;
                const Options& o = host.options;
                auto amount = [&](float v) { return double(o.discreteMouseScroll ? float((v > 0) - (v < 0)) : v) * o.mouseWheelSensitivity; };
                if (screen) {
                    const auto [x, y] = mouse();
                    if (auto layer = extra; !layer || !layer->scrolled(x, y, amount(e.x), amount(e.y))) screen->scrolled(x, y, amount(e.x), amount(e.y));
                } else if (wheel) {
                    wheel(float(amount(e.x)), float(amount(e.y)));
                }
                break;
            }
            case WindowEvent::Text:
                host.lastPreedit.reset();
                if (overlay) break;
                if (auto layer = extra; layer && layer->inputCaptured()) {
                    layer->preedit(std::nullopt);
                    for (const char32_t c : utf32(e.text)) if (layer == extra) layer->typed(std::uint32_t(c));
                    break;
                }
                if (screen) screen->preedit(std::nullopt);
                for (const char32_t c : utf32(e.text))
                    if (screen) screen->typed(std::uint32_t(c));
                break;
            case WindowEvent::Compose: {
                if (e.text.empty()) host.lastPreedit.reset();
                else {
                    const int total = int(utf32(e.text).size()), caret = e.caret < 0 ? total : std::min(e.caret, total);
                    host.lastPreedit = Preedit{e.text, caret, std::clamp(e.selected, 0, total - caret)};
                }
                if (extra && !overlay && extra->inputCaptured()) extra->preedit(host.lastPreedit);
                else if (screen && !overlay) screen->preedit(host.lastPreedit);
                break;
            }
            case WindowEvent::Drop: dropped.push_back(e.text); break;
            case WindowEvent::FocusLost: host.options.keys.shiftDown = false, host.options.keys.releaseHeld(); if (host.spare) host.spare(0, false); break;
            default: break;
        }
    }
    if (!dropped.empty() && screen && !overlay) screen->filesDropped(dropped);
    if (movedX != 0 || movedY != 0) {  // MouseHandler.handleAccumulatedMovement
        if (screen && !overlay) {
            const auto [x, y] = mouse();
            screen->moved(x, y);
            if (active && screen) {
                const auto [dx, dy] = scaled(movedX, movedY);
                const MousePress press{x, y, active, {}, false};
                if (auto layer = extra; !layer || !layer->dragged(press, dx, dy)) screen->dragged(press, dx, dy);
            }
        } else if (window.mouseGrabbed()) {
            turnX = movedX, turnY = movedY;
        }
    }
    movedX = movedY = 0;
    settle();
}

}  // namespace mc
