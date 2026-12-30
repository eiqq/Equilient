// Lua 의 tabs: 한 창에서 서버 여럿 (docs/ADDONS.md 의 Tabs). 접속과 화면은 본체(src/tabs.cpp)가 맡고 여기서는 시키고 듣기만 한다
#include "script.h"

namespace mc::addons::lua {
namespace {

void push(lua_State* l, const Tab& t) {
    const auto text = [&](const char* key, const std::string& value) { lua_pushlstring(l, value.data(), value.size()), lua_setfield(l, -2, key); };
    lua_createtable(l, 0, 8);
    lua_pushinteger(l, t.id), lua_setfield(l, -2, "id");
    text("name", t.name), text("address", t.address), text("state", t.state);
    lua_pushboolean(l, t.front), lua_setfield(l, -2, "front");
    lua_pushinteger(l, t.unread), lua_setfield(l, -2, "unread");
    if (!t.reason.empty()) text("reason", t.reason);
}

int open(lua_State* l) {
    Script& s = script(l);
    const std::string address = lua_isnoneornil(l, 1) ? std::string() : str(l, 1, 255);
    if (!lua_isnoneornil(l, 1) && address.find_first_not_of(" \t") == address.npos) return luaL_argerror(l, 1, "an address is expected");
    if (!s.inKey && !s.inClick) return luaL_error(l, "tabs.open requires a key or click");
    const int id = TabHost::now ? TabHost::now->open(address) : 0;
    return id ? lua_pushinteger(l, id) : lua_pushnil(l), 1;
}

int list(lua_State* l) {
    lua_newtable(l);
    if (!TabHost::now) return 1;
    int n = 0;
    for (const Tab& t : TabHost::now->list()) push(l, t), lua_rawseti(l, -2, ++n);
    return 1;
}

template <bool (TabHost::*act)(int)> int act_(lua_State* l) {
    const int id = whole(l, 1, 0);
    return lua_pushboolean(l, TabHost::now && (TabHost::now->*act)(id)), 1;
}

template <class Push> void tell(Script::Event what, Push&& push) {
    for (Running* r = runningHead; r; r = r->next)
        if (Script* s = r->script.get(); s && !r->stale && r->view() && s->wants(what)) s->fire(what, push);
}

}  // namespace

void tabEvent(const char* kind, const Tab& tab) {
    tell(Script::Tab, [&](lua_State* l) { return push(l, tab), lua_pushstring(l, kind), lua_setfield(l, -2, "kind"), 1; });
}

void tabChat(int id, const Component& text, const ChatInfo& info, const std::string& sender, const Language* language) {
    tell(Script::TabChat, [&](lua_State* l) { return lua_pushinteger(l, id), pushChat(l, text, info, sender, language), 3; });
}

void openTabs(lua_State* l) {
    library(l, "tabs", {{"open", safe<open>}, {"list", safe<list>}, {"show", safe<act_<&TabHost::show>>}, {"close", safe<act_<&TabHost::close>>}});
}

}  // namespace mc::addons::lua
