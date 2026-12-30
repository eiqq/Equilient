// Lua 의 hud 가운데 게임의 화면에 새로 더하는 것: 하트 위의 줄, F3 의 줄, 알림 (docs/ADDONS.md 의 Parts of the HUD). 있는 요소를 옮기고 바꾸는 것은 script_controls.cpp
#include "script.h"

#include "../../hud_feed.h"
#include "../../screen.h"
#include "../../toasts.h"

#include <cstring>

namespace mc::addons::lua {
namespace {

constexpr const char* kBar = "equilient.bar";
constexpr std::size_t kBars = 16, kDebugLines = 32;

// ---- 하트와 허기 위의 줄 ----
void rearrange(Running& r) {
    r.changes.hud = true;
    if (const View* v = r.view(); v && v->at.feed) r.updateHud(v->at.feed->hud);
}
Adjustments::Bar& bar(lua_State* l) {
    auto& all = script(l).owner.changes.bars;
    const auto it = all.find(*static_cast<const int*>(luaL_checkudata(l, 1, kBar)));
    if (it == all.end()) luaL_error(l, "this bar was removed");
    return it->second;
}
int height(lua_State* l, int index) { return integer(l, index, 1, 64); }
int add(lua_State* l) {
    static const char* const sides[] = {"left", "right", nullptr};
    static int made = HudParts::Rows;
    luaL_checktype(l, 1, LUA_TSTRING);
    Adjustments::Bar b;
    b.side = luaL_checkoption(l, 1, nullptr, sides), b.height = height(l, 2);
    luaL_checktype(l, 3, LUA_TFUNCTION);
    auto& r = script(l).owner;
    if (r.changes.bars.size() >= kBars) return luaL_error(l, "too many bars");
    const int id = made++;
    *static_cast<int*>(lua_newuserdatauv(l, sizeof id, 0)) = id;
    luaL_setmetatable(l, kBar);
    lua_pushvalue(l, 3), b.drawer.fn = luaL_ref(l, LUA_REGISTRYINDEX);
    r.changes.bars.emplace(id, b);
    return rearrange(r), 1;
}
int show(lua_State* l) {
    auto& b = bar(l);
    luaL_checktype(l, 2, LUA_TBOOLEAN);
    if (const bool on = lua_toboolean(l, 2) != 0; std::exchange(b.shown, on) != on) rearrange(script(l).owner);
    return 0;
}
int resize(lua_State* l) {
    auto& b = bar(l);
    if (const int h = height(l, 2); std::exchange(b.height, h) != h) rearrange(script(l).owner);
    return 0;
}
int remove(lua_State* l) {
    Script& s = script(l);
    s.forget(bar(l).drawer.fn), s.owner.changes.bars.erase(*static_cast<const int*>(lua_touserdata(l, 1)));
    return rearrange(s.owner), 0;
}

// ---- F3 ----
int debug(lua_State* l) {
    static std::uint64_t order = 0;
    if (!lua_isnil(l, 1)) luaL_checktype(l, 1, LUA_TFUNCTION);
    lua_settop(l, 1);
    Script& s = script(l);
    s.forget(std::exchange(s.owner.changes.debug, {luaL_ref(l, LUA_REGISTRYINDEX), ++order}).fn);
    return s.owner.hooks(), 0;
}
void readLines(lua_State* l, int index, std::vector<std::string>& out) {
    if (lua_isnil(l, index)) return;
    const auto n = lua_istable(l, index) ? lua_rawlen(l, index) : kDebugLines + 1;
    if (n > kDebugLines) luaL_error(l, "hud.debug: expected up to two lists of up to %d lines", int(kDebugLines));
    for (std::size_t i = 1; i <= n; ++i, lua_pop(l, 1)) {
        std::size_t size = 0;
        const char* line = lua_rawgeti(l, index, lua_Integer(i)) == LUA_TSTRING ? lua_tolstring(l, -1, &size) : nullptr;
        if (!line || size > 256) luaL_error(l, "hud.debug: line %d is not a text of up to 256 bytes", int(i));
        auto& kept = out.emplace_back(line, size);
        std::replace_if(kept.begin(), kept.end(), [](unsigned char c) { return c < 32; }, ' ');  // F3 는 줄 안에 제 표시를 넣는다 (factText)
    }
}

// ---- 알림 ----
std::optional<Component> words(lua_State* l, const char* name, std::size_t most) {
    if (!option(l, 1, name)) return std::nullopt;
    Component text = styled(l, -1, most);
    return lua_pop(l, 1), std::move(text);
}
int toast(lua_State* l) {
    luaL_checktype(l, 1, LUA_TTABLE);
    Script& s = script(l);
    View* const v = s.owner.view();
    if (!v) return lua_pushboolean(l, false), 1;
    if (!s.alive) s.alive = std::make_shared<char>();
    ToastManager::Guest t;
    t.owner = s.alive, t.title = words(l, "title", 256), t.text = words(l, "text", 1024);
    if (!t.title && !t.text) return luaL_error(l, "hud.toast needs a title or a text");
    if (option(l, 1, "time")) {
        const double seconds = lua_type(l, -1) == LUA_TNUMBER ? lua_tonumber(l, -1) : 0;
        if (!(seconds >= 1 && seconds <= 60)) return luaL_error(l, "hud.toast: time must be 1 to 60 seconds");
        t.millis = int(seconds * 1000), lua_pop(l, 1);
    }
    const bool room = v->at.toasts && v->at.toasts->room(t.owner);
    if (option(l, 1, "icon")) {  // 그림은 이름에 / 나 . 이 있다. 아이템에는 없다
        const char* const name = lua_type(l, -1) == LUA_TSTRING ? lua_tostring(l, -1) : nullptr;
        if (picture(l, -1) || (name && std::strpbrk(name, "/."))) {
            if (!room) return lua_pushboolean(l, false), 1;  // 띄우지 못할 그림은 올리지 않는다
            t.picture = drawable(l, -1), v->uploads(s);
        } else if (name || lua_istable(l, -1)) t.item = stackAt(l, -1);
        else return luaL_error(l, "hud.toast: icon must be an item or a picture");
        lua_pop(l, 1);
    }
    return lua_pushboolean(l, room && v->at.toasts->guest(std::move(t))), 1;
}

template <bool f3> int is(lua_State* l) {
    const View* v = script(l).owner.view();
    const HudFeed* feed = v ? v->at.feed : nullptr;
    return lua_pushboolean(l, feed && (f3 ? feed->debugOpen && feed->debugOpen() : feed->hidden)), 1;
}

}  // namespace

const DebugLines& View::debug() {
    const auto [fn, order] = on.changes.debug;
    if (told.tick == on.ticks && told.order == order) return told.lines;
    told = {on.ticks, order, {}};
    ScreenLock lock;
    DebugLines lines{on.package.addon.name.now(), {}, {}};
    if (on.script->call([&, fn = fn](lua_State* l) {
        lua_rawgeti(l, LUA_REGISTRYINDEX, fn), lua_call(l, 0, 2);
        const int right = lua_gettop(l);
        readLines(l, right - 1, lines.left), readLines(l, right, lines.right);
    })) told.lines = std::move(lines);
    return told.lines;
}
void debugLines(const std::function<void(const DebugLines&)>& show) {
    for (auto* r = runningHead; r; r = r->next) if (active(*r) && r->changes.debug.fn >= 0) show(r->view()->debug());
}

void openOverlay(lua_State* l) {
    library(l, "hud", {{"bar", safe<add>}, {"debug", safe<debug>}, {"toast", safe<toast>}, {"is_hidden", safe<is<false>>}, {"is_debug_open", safe<is<true>>}});
    luaL_newmetatable(l, kBar);
    lua_createtable(l, 0, 3);
    for (const Entry& e : std::initializer_list<Entry>{{"show", safe<show>}, {"height", safe<resize>}, {"remove", safe<remove>}}) lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
    lua_pop(l, 1);
}

}  // namespace mc::addons::lua
