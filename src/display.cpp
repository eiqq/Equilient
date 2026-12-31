#include "display.h"
#include "addons/addons.h"

#include <algorithm>

namespace mc {
namespace {

using Mode = addons::WindowHost::Mode;
// options.txt 에 두는 이름
constexpr const char* kMonitor = "equilient.monitor";
std::string keyOf(addons::WindowHost::When when, const std::string& addon) { return (when == addons::WindowHost::Opening ? "windowStart." : "windowJoin.") + addon; }

void put(Options& options, Mode mode) {
    options.fullscreen = mode != Mode::Windowed;
    if (options.fullscreen) options.exclusiveFullscreen = mode == Mode::Exclusive;  // 창으로 돌아갈 때는 다음 F11 을 위해 남겨 둔다
}

}  // namespace

Display::Display(Window& w, Options& o, std::function<void()> s) : window(w), options(o), save(std::move(s)) {
    now = this;
    settle(Opening);
    if (options.fullscreen) apply();
}

bool Display::settle(When when) {
    bool any = false;
    for (const addons::Addon* a : addons::active())
        for (int i = 0; kModes[i]; i++) if (options.get(keyOf(when, a->id)) == kModes[i]) put(options, Mode(i)), any = true;
    return any;
}

void Display::entered() { moved = settle(Entering) || moved; }  // 적힌 모양과 같아도 창에 다시 옮긴다

void Display::apply() { window.setFullscreen(options.fullscreen, options.exclusiveFullscreen, options.fullscreenResolution, monitor()); }

void Display::toggle() {
    options.fullscreen = !options.fullscreen;
    apply(), save();
}

void Display::changed(const std::string& option) {
    if (option == "fullscreen" || option == "exclusiveFullscreen" || option == "fullscreenResolution") apply();
    else if (follow) follow(option);
}

void Display::frame() {
    const auto set = std::exchange(wanted, {});
    const bool full = std::exchange(moved, false);
    for (const auto& [name, value] : set) options.set(name, value), changed(name);
    if (full) apply();
    if (full || !set.empty()) save();
}

Mode Display::mode() const { return !options.fullscreen ? Windowed : options.exclusiveFullscreen ? Exclusive : Borderless; }

void Display::mode(Mode next) {
    if (next == mode()) return;
    put(options, next), moved = true;
}

void Display::start(const std::string& addon, When when, std::optional<Mode> mode) {
    const std::string name = keyOf(when, addon), value = mode ? kModes[*mode] : "";
    if (options.get(name) != value) options.set(name, value), save();
}

std::string Display::monitor() const { return options.get(kMonitor); }

bool Display::monitor(const std::string& id) {
    const auto all = window.monitors();
    if (!id.empty() && std::none_of(all.begin(), all.end(), [&](const Monitor& m) { return m.id == id; })) return false;
    if (id != monitor()) options.set(kMonitor, id), moved = true;
    return true;
}

void Display::habits(const Habits& next) {
    habit = next;
    window.confine(habit.grab), window.minimizeWhenLeft(habit.minimize);
}

}  // namespace mc
