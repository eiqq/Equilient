// Lua 의 window: 전체 화면과 모니터 (docs/ADDONS.md 의 The game window). 창은 본체(src/display.cpp)가 다루고 여기서는 시키기만 한다
#include "script.h"
#include "../../screen.h"

namespace mc::addons::lua {
namespace {

WindowHost::Mode named(lua_State* l, int index) {
    luaL_checktype(l, index, LUA_TSTRING);
    return WindowHost::Mode(luaL_checkoption(l, index, nullptr, WindowHost::kModes));
}
std::optional<bool> toggle(lua_State* l, int index) {  // 참, 거짓, nil
    luaL_checkany(l, index);
    if (lua_isnil(l, index)) return std::nullopt;
    luaL_checktype(l, index, LUA_TBOOLEAN);
    return lua_toboolean(l, index) != 0;
}
void asked(lua_State* l, const char* what) {  // 창이 갑자기 바뀌지 않게, 플레이어가 방금 시킨 일일 때만
    const Script& s = script(l);
    if (!s.inKey && !s.gesture && !s.runningCommand) luaL_error(l, "%s requires a key, a click or a command", what);
}

int mode(lua_State* l) {
    auto* const host = WindowHost::now;
    if (!lua_gettop(l)) return lua_pushstring(l, WindowHost::kModes[host ? host->mode() : WindowHost::Windowed]), 1;
    const auto next = named(l, 1);
    asked(l, "window.mode");
    if (host) host->mode(next);
    return 0;
}
int start(lua_State* l) {
    luaL_checkany(l, 1);
    const auto next = lua_isnil(l, 1) ? std::nullopt : std::optional(named(l, 1));
    bool join = false;
    if (!lua_isnoneornil(l, 2)) {
        luaL_checktype(l, 2, LUA_TTABLE);
        if (option(l, 2, "join")) luaL_argcheck(l, lua_isboolean(l, -1), 2, "join must be a boolean"), join = lua_toboolean(l, -1), lua_pop(l, 1);
    }
    if (WindowHost::now) WindowHost::now->start(script(l).owner.package.addon.id, join ? WindowHost::Entering : WindowHost::Opening, next);
    return 0;
}

int monitors(lua_State* l) {
    lua_newtable(l);
    if (!WindowHost::now) return 1;
    const auto text = [&](const char* key, const std::string& value) { lua_pushlstring(l, value.data(), value.size()), lua_setfield(l, -2, key); };
    int n = 0;
    for (const Monitor& m : WindowHost::now->monitors()) {
        lua_createtable(l, 0, 8);
        lua_pushinteger(l, m.x), lua_setfield(l, -2, "x"), lua_pushinteger(l, m.y), lua_setfield(l, -2, "y");
        text("id", m.id), text("name", m.name);
        lua_pushinteger(l, m.width), lua_setfield(l, -2, "width"), lua_pushinteger(l, m.height), lua_setfield(l, -2, "height");
        lua_pushnumber(l, double(m.rate)), lua_setfield(l, -2, "rate");
        lua_pushboolean(l, m.current), lua_setfield(l, -2, "current");
        lua_rawseti(l, -2, ++n);
    }
    return 1;
}
int monitor(lua_State* l) {
    auto* const host = WindowHost::now;
    if (!lua_gettop(l)) {
        const std::string id = host ? host->monitor() : "";
        return id.empty() ? lua_pushnil(l) : (void)lua_pushlstring(l, id.data(), id.size()), 1;
    }
    const std::string id = lua_isnil(l, 1) ? "" : str(l, 1, 256);
    asked(l, "window.monitor");
    return lua_pushboolean(l, host && host->monitor(id)), 1;
}

int grab(lua_State* l) {
    auto& r = script(l).owner;
    r.changes.window.grab = toggle(l, 1).value_or(false);
    return r.refresh(false), 0;
}
int minimize(lua_State* l) {
    auto& r = script(l).owner;
    r.changes.window.minimize = toggle(l, 1);
    return r.refresh(false), 0;
}
int title(lua_State* l) {
    luaL_checkany(l, 1);
    auto& r = script(l).owner;
    r.changes.window.title = lua_isnil(l, 1) ? "" : str(l, 1, 256);
    return r.refresh(false), 0;
}

int backgroundFps(lua_State* l) {
    luaL_checkany(l, 1);
    auto& r = script(l).owner;
    const int n = lua_isnil(l, 1) ? 0 : integer(l, 1, 5, 260);  // 더 낮으면 한 장을 기다리는 동안 통신과 입력도 멈춘다
    if (std::exchange(r.changes.backgroundFps, n) != n) r.refresh(false);
    return 0;
}

int size(lua_State* l) {
    const auto [w, h] = WindowHost::now ? WindowHost::now->size() : std::pair(0, 0);
    return lua_pushinteger(l, w), lua_pushinteger(l, h), 2;
}
int reload(lua_State* l) {
    asked(l, "client.reload");
    if (PackHost::now) PackHost::now->reload();
    return 0;
}
int language(lua_State* l) {
    if (lua_isnoneornil(l, 1)) {
        const auto* v = script(l).owner.view();
        return lua_pushstring(l, v ? v->at.ui.options.lang.c_str() : "en_us"), 1;
    }
    const std::string code = str(l, 1, 32);
    asked(l, "client.language");
    const auto all = PackHost::now ? PackHost::now->languages() : std::vector<PackHost::Language>();
    const bool known = std::any_of(all.begin(), all.end(), [&](const auto& one) { return one[0] == code; });
    if (known) PackHost::now->language(code);
    return lua_pushboolean(l, known), 1;
}
int packScreen(lua_State* l) {
    luaL_checktype(l, 1, LUA_TBOOLEAN);
    auto& r = script(l).owner;
    const bool bare = !lua_toboolean(l, 1);
    if (std::exchange(r.changes.barePacks, bare) != bare) r.refresh(false);
    return 0;
}
int languages(lua_State* l) {
    lua_newtable(l);
    int n = 0;
    if (PackHost::now) for (const auto& one : PackHost::now->languages()) {
        lua_createtable(l, 0, 3);
        static const char* const names[] = {"code", "name", "region"};
        for (std::size_t i = 0; i < 3; i++) lua_pushlstring(l, one[i].data(), one[i].size()), lua_setfield(l, -2, names[i]);
        lua_rawseti(l, -2, ++n);
    }
    return 1;
}
int flash(lua_State*) {
    if (WindowHost::now) WindowHost::now->flash();
    return 0;
}

}  // namespace

void openWindow(lua_State* l) {
    library(l, "window", {{"mode", safe<mode>}, {"start", safe<start>}, {"monitors", safe<monitors>}, {"monitor", safe<monitor>}, {"grab", safe<grab>}, {"minimize", safe<minimize>},
                          {"title", safe<title>}, {"size", safe<size>}, {"flash", safe<flash>}, {"background_fps", safe<backgroundFps>}});
    library(l, "client", {{"reload", safe<reload>}, {"language", safe<language>}, {"languages", safe<languages>}, {"pack_screen", safe<packScreen>}});
}

}  // namespace mc::addons::lua
