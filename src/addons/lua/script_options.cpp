// Lua 의 options: 게임의 설정 (docs/ADDONS.md 의 Game settings). 이름과 값은 options.txt 의 것이고, 바꾸면 설정 화면에서 바꾼 것처럼 저장된다
#include "script.h"

#include "../../options.h"
#include "../../screen.h"

namespace mc::addons::lua {
namespace {

bool open(const std::string& name) {  // 플레이어가 설정 화면에서 고르는 것만. 키, 팩, 언어, 전체 화면은 다른 함수가 맡고, 나머지는 설정이 아니거나 플레이어가 직접 정할 일이다
    static const std::set<std::string> kClosed{"version", "resourcePacks", "incompatibleResourcePacks", "lastServer", "lang", "fullscreen", "exclusiveFullscreen", "macFullscreenMenuVisibility",
        "soundDevice", "preferredGraphicsBackend", "narrator", "narratorHotkey", "realmsNotifications", "useNativeTransport", "overrideWidth", "overrideHeight", "glDebugVerbosity",
        "skipMultiplayerWarning", "joinedFirstServer", "syncChunkWrites", "showAutosaveIndicator", "allowServerListing", "sharePresence", "inGameNotification", "onlyShowSecureChat",
        "hideServerAddress", "telemetryOptInExtra", "onboardAccessibility", "startedCleanly", "quitShortcuts", "ctrlClickEmulatesRightClick", "darkMojangStudiosBackground"};
    return name.rfind("key_", 0) != 0 && name.rfind("equilient.", 0) != 0 && !kClosed.count(name);
}
const Options& options(lua_State* l) {
    const View* v = script(l).owner.view();
    if (!v) throw std::runtime_error("not available now");
    return v->at.ui.options;
}
std::string named(lua_State* l) { return optionName(l, 1, 1); }

int get(lua_State* l) {
    const std::string value = options(l).get(named(l));
    char* end = nullptr;
    const double number = std::strtod(value.c_str(), &end);
    if (value == "true" || value == "false") lua_pushboolean(l, value == "true");
    else if (!value.empty() && !*end) value.find('.') == value.npos ? lua_pushinteger(l, lua_Integer(number)) : lua_pushnumber(l, number);
    else if (value.size() >= 2 && value.front() == '"') lua_pushlstring(l, value.data() + 1, value.size() - 2);
    else lua_pushlstring(l, value.data(), value.size());
    return 1;
}
int set(lua_State* l) {
    const std::string name = named(l), value = optionValue(l, 2, name, 2);
    if (WindowHost::now && options(l).get(name) != value) WindowHost::now->option(name, value);
    return 0;
}
int range(lua_State* l) {
    const auto r = Options::range(named(l));
    if (!r) return lua_pushnil(l), 1;
    const auto limit = [l](double d) { d == std::floor(d) ? lua_pushinteger(l, lua_Integer(d)) : lua_pushnumber(l, d); };
    if (r->choices.empty()) return limit(r->least), limit(r->most), 2;
    lua_createtable(l, int(r->choices.size()), 0);
    lua_Integer i = 0;
    for (const auto& c : r->choices) lua_pushlstring(l, c.data() + 1, c.size() - 2), lua_rawseti(l, -2, ++i);  // 따옴표를 벗긴다
    return 1;
}
int names(lua_State* l) {
    auto all = Options::names();
    all.erase(std::remove_if(all.begin(), all.end(), [](const std::string& n) { return !open(n); }), all.end());
    std::sort(all.begin(), all.end());
    lua_createtable(l, int(all.size()), 0);
    lua_Integer i = 0;
    for (const auto& n : all) lua_pushlstring(l, n.data(), n.size()), lua_rawseti(l, -2, ++i);
    return 1;
}

}  // namespace

std::string optionName(lua_State* l, int index, int argument) {
    luaL_argcheck(l, lua_type(l, index) == LUA_TSTRING, argument, "the name of a setting is expected");
    const std::string name = str(l, index, 64);
    const auto all = Options::names();
    if (!open(name) || std::find(all.begin(), all.end(), name) == all.end()) luaL_argerror(l, argument, ("no setting named '" + name + "'").c_str());
    return name;
}
std::string optionValue(lua_State* l, int index, const std::string& name, int argument) {
    std::string value;
    if (lua_isboolean(l, index)) value = lua_toboolean(l, index) ? "true" : "false";
    else if (lua_type(l, index) == LUA_TNUMBER) lua_pushvalue(l, index), value = lua_tostring(l, -1), lua_pop(l, 1);
    else luaL_argcheck(l, lua_type(l, index) == LUA_TSTRING, argument, "a boolean, a number or a string is expected"), value = '"' + str(l, index, 64) + '"';
    const auto fine = Options::valid(name, value);
    if (!fine) luaL_argerror(l, argument, ("the game does not accept this value for '" + name + "'").c_str());
    return *fine;
}

void openOptions(lua_State* l) { library(l, "options", {{"get", safe<get>}, {"set", safe<set>}, {"range", safe<range>}, {"names", safe<names>}}); }

}  // namespace mc::addons::lua
