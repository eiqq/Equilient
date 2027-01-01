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
    if (!playing(on) || !on.keys || (i == 12 && host(on).escaped)) return result(l, false);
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
int swapSlots(lua_State* l) {  // 가방에서 칸을 가리키고 숫자 키를 누른 것과 같은 클릭. 가방(0번 창)은 화면 없이도 서버에 늘 열려 있다
    const int slot = integer(l, 1, 1, 36);
    static const char* const names[] = {"offhand", nullptr};
    const int to = lua_type(l, 2) == LUA_TNUMBER ? integer(l, 2, 1, 9) - 1 : 40 + luaL_checkoption(l, 2, nullptr, names);
    Running& on = script(l).owner;
    const auto* screen = current(on);
    if (!on.joined || (screen && screen->slotItem(0))) return result(l, false);  // 칸이 있는 화면은 끌던 것과 커서를 따로 쥐고 있다
    auto& ui = host(on);
    auto& bag = ui.play.inventory;
    if (!ui.send || ui.game.gameMode == 3 || bag.containerId() || !bag.carried().empty() || slot - 1 == to ||
        (bag.item(slot - 1).empty() && bag.item(to).empty()) || !action(on)) return result(l, false);
    script(l).check(l);
    bag.click(ui.send, slot < 10 ? slot + 35 : slot - 1, to, Inventory::Swap, ui.game.gameMode);
    return result(l, true);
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

int closeMenu(lua_State* l) {
    if (lua_gettop(l)) return luaL_error(l, "screen.close takes no arguments");
    auto& s = script(l);
    if (ScreenLock::depth || s.borrowed || s.stopping || s.closing || s.canvas) return result(l, false);
    auto* menu = current(s.owner);
    if (!menu || menu->guestScreen() || menu->choosingKey()) return result(l, false);
    const auto info = menu->panel();
    if (!info.name || info.protectedMenu) return result(l, false);
    auto& ui = host(s.owner);
    const auto serial = menu->serial;
    ScreenLock lock;
    menu->key({41, 27});
    const auto* next = ui.now();
    return result(l, !next || next->serial != serial);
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
int hovered(lua_State* l) {
    if (lua_gettop(l)) return luaL_error(l, "hovered takes no arguments");
    Screen* menu = current(script(l).owner);
    const int i = menu ? menu->hoveredSlot() : -1;
    if (i < 0 || !menu->slotItem(i)) return lua_pushnil(l), 1;
    return lua_pushinteger(l, i + 1), 1;
}
int cursor(lua_State* l) {
    if (lua_gettop(l)) return luaL_error(l, "cursor takes no arguments");
    Running& r = script(l).owner;
    Screen* menu = current(r);
    if (menu && menu->slotItem(0) && pushItem(l, host(r).play.inventory.carried(), host(r).language)) return 1;
    return lua_pushnil(l), 1;
}
int position(lua_State* l) {
    const int i = integer(l, 1, 1, 1024) - 1;
    Screen* menu = current(script(l).owner);
    if (!menu || !menu->slotItem(i)) return lua_pushnil(l), 1;
    const auto box = menu->slotBox(i);
    if (!box) return lua_pushnil(l), 1;
    lua_pushinteger(l, box->x), lua_pushinteger(l, box->y);
    const int own = menu->playerSlot(i);
    if (own < 0) lua_pushnil(l);
    else lua_pushinteger(l, own + 1);
    return 3;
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
    Controls::Action acting;
    return result(l, screen->slot(int(i) - 1, b, lua_toboolean(l, 3) != 0));
}

int serverColumns(lua_State* l) {
    auto& r = script(l).owner;
    r.changes.serverColumns = integer(l, 1, 1, 8);
    return r.refresh(false), 0;
}
int serverSort(lua_State* l) {  // 여럿이 부르면 마지막 것. "saved" 는 제 부탁을 거둔다
    static const char* const names[] = {"saved", "recent", "name", "players", "ping", nullptr};
    static std::uint64_t order = 0;
    auto& r = script(l).owner;
    r.changes.serverSort = luaL_checkoption(l, 1, nullptr, names), r.changes.sortOrder = ++order;
    return r.refresh(false), 0;
}
int serverRecent(lua_State* l) {
    auto& r = script(l).owner;
    r.changes.serverRecent = integer(l, 1, 0, 20);
    return r.refresh(false), 0;
}
template <bool Adjustments::*What> int flag(lua_State* l) {
    luaL_checktype(l, 1, LUA_TBOOLEAN);
    auto& r = script(l).owner;
    const bool on = lua_toboolean(l, 1) != 0;
    if (std::exchange(r.changes.*What, on) != on) r.refresh(false);
    return 0;
}

}  // namespace

void openAct(lua_State* l) {
    library(l, "input", {{"hold", safe<hold>}, {"press", safe<press>}});
    library(l, "player", {{"look", safe<look>}, {"select", safe<selectSlot>}, {"swap", safe<swapSlots>}});
    library(l, "chat", {{"send", safe<chat>}});
    library(l, "screen", {{"close", safe<closeMenu>}, {"title", safe<title>}, {"slots", safe<slots>}, {"click", safe<click>}, {"cursor", safe<cursor>}, {"hovered", safe<hovered>}, {"position", safe<position>},
                          {"server_columns", safe<serverColumns>}, {"server_sort", safe<serverSort>}, {"server_recent", safe<serverRecent>}, {"server_address", safe<flag<&Adjustments::serverAddress>>}, {"server_preview", safe<flag<&Adjustments::serverPreview>>}, {"confirm_leave", safe<flag<&Adjustments::confirmLeave>>}});
    openContainer(l);
}

}  // namespace mc::addons::lua
