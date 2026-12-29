#include "script.h"

#include "../../screen.h"

#include <cmath>

namespace mc::addons::lua {
namespace {

ScreenHost& host(Running& on) {
    if (!on.view()) throw std::runtime_error("not available now");
    return on.view()->at.ui;
}
Screen* current(Running& on) {
    if (!on.joined) return nullptr;
    const auto& now = host(on).now;
    return now ? now() : nullptr;
}
bool playing(Running& on) { return on.joined && (host(on).now ? !current(on) : !on.screen); }
int result(lua_State* l, bool ok) { return lua_pushboolean(l, ok), 1; }
bool action(Running& on) {
    if (on.actions >= 16) return false;
    return ++on.actions, true;
}

int look(lua_State* l) {
    Running& on = script(l).owner;
    const double yaw = luaL_checknumber(l, 1), pitch = luaL_checknumber(l, 2);
    if (!(yaw >= -1e6 && yaw <= 1e6)) return luaL_argerror(l, 1, "yaw out of range");
    if (!(pitch >= -90 && pitch <= 90)) return luaL_argerror(l, 2, "pitch out of range");
    if (!playing(on)) return result(l, false);
    const auto& ui = host(on);
    const Entity* me = ui.game.entities.find(ui.game.playerId);
    if (!me || !ui.turn) return result(l, false);
    ui.turn(std::remainder(yaw - me->yRot, 360.) / 0.15f, (pitch - me->xRot) / 0.15f);
    return result(l, true);
}

int key(lua_State* l, bool hold) {
    static const char* const names[] = {"forward", "back", "left", "right", "jump", "sneak", "sprint", "attack", "use", "drop", "swap", "pick", "inventory",
                                        "1", "2", "3", "4", "5", "6", "7", "8", "9", nullptr};
    static const char* const actions[] = {"forward", "back", "left", "right", "jump", "sneak", "sprint", "attack", "use", "drop", "swapOffhand", "pickItem", "inventory"};
    const int i = luaL_checkoption(l, 1, nullptr, names);
    if (hold && i > 8) return luaL_argerror(l, 1, "not a hold key");
    if (hold) luaL_checktype(l, 2, LUA_TBOOLEAN);
    Running& on = script(l).owner;
    if (!playing(on) || !on.keys) return result(l, false);
    const int which = on.keys->find(i < 13 ? std::string("key.") + actions[i] : std::string("key.hotbar.") + names[i]);
    if (which < 0) return result(l, false);
    if (hold && !lua_toboolean(l, 2)) return on.lift(which), result(l, true);
    if (hold && on.holds.count(which)) return result(l, true);
    if (!action(on) || (i >= 7 && !on.keys->tap(which, &on, i >= 13))) return result(l, false);
    if (hold || i < 7) {
        if (const auto& watch = on.view()->at.watch; watch && on.holds.empty() && on.taps.empty()) watch(false);
        (hold ? on.holds : on.taps).insert(which);
        on.keys->hold(which, true);
    }
    return result(l, true);
}
int hold(lua_State* l) { return key(l, true); }
int press(lua_State* l) { return key(l, false); }
int selectSlot(lua_State* l) {
    const auto i = luaL_checkinteger(l, 1);
    if (i < 1 || i > 9) return luaL_argerror(l, 1, "expected 1 to 9");
    lua_pushinteger(l, i), lua_replace(l, 1);
    return key(l, false);
}
int chat(lua_State* l) {
    Running& on = script(l).owner;
    auto message = str(l, 1, 4096);
    if (!on.joined || !host(on).say || message.empty() || on.says.size() >= kSaid) return result(l, false);
    if (const auto now = Clock::now(); now - on.saidAt >= std::chrono::seconds(1)) on.saidAt = now, on.said = 0;
    if (on.said >= kSaid) return result(l, false);
    on.said++, on.says.push_back(std::move(message));
    return result(l, true);
}

int title(lua_State* l) {
    Running& on = script(l).owner;
    Screen* screen = current(on);
    const Component* label = screen ? screen->screenTitle() : nullptr;
    if (!label) return lua_pushnil(l), 1;
    const auto text = plain(*label, host(on).language);
    return lua_pushlstring(l, text.data(), text.size()), 1;
}
int slots(lua_State* l) {
    Running& on = script(l).owner;
    Screen* screen = current(on);
    if (!screen || !screen->slotItem(0)) return lua_pushnil(l), 1;
    const auto* language = host(on).language;
    lua_newtable(l);
    for (int i = 0; i < 1024; i++) {
        const auto* stack = screen->slotItem(i);
        if (!stack) break;
        if (!(i & 15)) script(l).check(l);
        if (!pushItem(l, *stack, language)) lua_pushboolean(l, 0);
        lua_rawseti(l, -2, i + 1);
    }
    return 1;
}
int click(lua_State* l) {
    Running& on = script(l).owner;
    const auto i = luaL_checkinteger(l, 1);
    if (i < 1 || i > 1024) return luaL_argerror(l, 1, "slot out of range");
    static const char* const buttons[] = {"left", "right", "1", "3", nullptr};
    const int b = luaL_checkoption(l, 2, "left", buttons) % 2 ? 3 : 1;
    if (!lua_isnoneornil(l, 3)) luaL_checktype(l, 3, LUA_TBOOLEAN);
    Screen* screen = current(on);
    if (!screen || !screen->slotItem(int(i) - 1) || !action(on)) return result(l, false);
    script(l).check(l);
    return result(l, screen->slot(int(i) - 1, b, lua_toboolean(l, 3) != 0));
}

}  // namespace

void openAct(lua_State* l) {
    library(l, "input", {{"hold", safe<hold>}, {"press", safe<press>}});
    library(l, "player", {{"look", safe<look>}, {"select", safe<selectSlot>}});
    library(l, "client", {{"chat", safe<chat>}});
    library(l, "screen", {{"title", safe<title>}, {"slots", safe<slots>}, {"click", safe<click>}});
}

}  // namespace mc::addons::lua
