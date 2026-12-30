#include "script.h"

#include "../../gen/packet_ids.h"
#include "../../hud_feed.h"
#include "../../option_screens.h"
#include "../../widgets.h"

#include <cmath>

namespace mc::addons::lua {
namespace {

std::uint64_t order = 0;

Controls::Lens lens(double now) {
    Controls::Lens result;
    bool active = false;
    for (auto* r = runningHead; r; r = r->next) if (r->joined) {
        auto& c = r->changes;
        const double zoom = c.zoom.at(now);
        active |= c.zoom.to != 1 || c.fov.to != 1 || now < c.zoom.start + c.zoom.duration || now < c.fov.start + c.fov.duration;
        result.magnification = std::clamp(result.magnification * zoom / c.fov.at(now), 0.05, 1000.);
        result.mouse = std::clamp(result.mouse * (c.automatic ? 1 / zoom : c.mouse.at(now)), 0.001, 10.);
    }
    if (!active) Controls::lens = nullptr;
    return result;
}

bool wheel(double amount) {
    if (!std::isfinite(amount) || !amount) return false;
    bool used = false;
    for (auto* r = runningHead; r; r = r->next) {
        auto* s = r->script.get();
        if (!r->joined || !s || !s->wants(Script::Wheel) || !r->view()) continue;
        const auto& now = r->view()->at.ui.now;
        if (now ? now() != nullptr : r->screen) continue;
        const auto since = Clock::now();
        const auto& list = s->handlers[Script::Wheel];
        for (std::size_t i = 0; i < list.size() && !s->off; i++) s->call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, list[i]), lua_pushnumber(l, amount), lua_call(l, 1, 1);
            if (lua_isboolean(l, -1) && lua_toboolean(l, -1)) used = true;
        }, Script::left(since));
    }
    return used;
}

template<bool zoom> int camera(lua_State* l) {
    auto& r = script(l).owner;
    auto& c = r.changes;
    auto& t = zoom ? c.zoom : c.fov;
    const double now = seconds();
    if (!lua_gettop(l)) return lua_pushnumber(l, t.at(now)), 1;
    const double value = range(l, 1, zoom ? 1 : .1, zoom ? 100 : 2);
    double time = zoom ? .25 : 0, mouse = 1;
    bool smooth = true, automatic = true;
    if (!lua_isnoneornil(l, 2)) {
        luaL_checktype(l, 2, LUA_TTABLE);
        if (option(l, 2, "time")) time = range(l, -1, 0, 60), lua_pop(l, 1);
        if (option(l, 2, "ease")) {
            const auto ease = str(l, -1, 12);
            if (ease != "smooth" && ease != "linear") return luaL_argerror(l, 2, "expected smooth or linear");
            smooth = ease == "smooth", lua_pop(l, 1);
        }
        if (option(l, 2, "sensitivity")) {
            if (!zoom) return luaL_argerror(l, 2, "sensitivity applies to zoom only");
            if (lua_isboolean(l, -1)) automatic = lua_toboolean(l, -1) != 0;
            else mouse = range(l, -1, .001, 10), automatic = false;
            lua_pop(l, 1);
        }
    }
    if (!r.joined) return 0;
    if (zoom) {
        c.mouse = {c.automatic ? 1 / c.zoom.at(now) : c.mouse.at(now), value == 1 ? 1 : mouse, now, time, smooth};
        c.automatic = automatic;
    }
    t = {t.at(now), value, now, time, smooth};
    if (time || value != 1) Controls::lens = lens;
    else lens(now);
    return 0;
}

template<bool sent> int history(lua_State* l) {
    luaL_checkany(l, 1);
    auto& r = script(l).owner;
    (sent ? r.changes.sent : r.changes.history) = lua_isnil(l, 1) ? 100 : integer(l, 1, 100, sent ? 1000 : 16384);
    return r.refresh(false), 0;
}

int sign(lua_State* l) {
    luaL_checkany(l, 1);
    if (!lua_isnil(l, 1)) luaL_checktype(l, 1, LUA_TBOOLEAN);
    auto& r = script(l).owner;
    r.changes.unsignedChat = lua_isboolean(l, 1) && !lua_toboolean(l, 1);
    return r.refresh(false), 0;
}

template<bool brand> int identity(lua_State* l) {
    luaL_checkany(l, 1);
    auto& r = script(l).owner;
    std::string text;
    if (!lua_isnil(l, 1)) {
        luaL_checktype(l, 1, LUA_TSTRING);
        text = str(l, 1, brand ? 256 : 16);
        if (text.empty()) return luaL_argerror(l, 1, "empty text");
        if (brand) {
            const auto codes = utf32(text);
            if (codes.empty() || codes.size() > 64 || widgets::utf8(utf16(text)) != text) return luaL_argerror(l, 1, "expected 1 to 64 printable characters");
            for (char32_t cp : codes)
                if (cp < 32 || (cp >= 127 && cp <= 159) || cp == 0xad || (cp >= 0x200b && cp <= 0x200f) ||
                    (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2060 && cp <= 0x206f) || cp == 0xfeff)
                    return luaL_argerror(l, 1, "expected printable characters");
        } else {
            if (text.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != text.npos ||
                text.find_first_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != 0 || text.back() == '-' || text.back() == '_')
                return luaL_argerror(l, 1, "invalid language code");
        }
    }
    auto& c = r.changes;
    if constexpr (!brand) if (r.joined) {
        if (Clock::now() - r.informed >= std::chrono::seconds(1)) r.informed = Clock::now(), r.changesSent = 0;
        if (r.changesSent++ >= 16) return luaL_error(l, "too many language changes");
    }
    (brand ? c.brand : c.language) = std::move(text);
    (brand ? c.brandOrder : c.languageOrder) = ++order;
    return r.refresh(!brand), 0;
}

int binding(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING);
    auto id = str(l, 1, 128);
    auto& r = script(l).owner;
    if (!r.view() || !r.keys || !r.view()->at.ui.language) return lua_pushnil(l), 1;
    if (id.rfind("key.addon.", 0) == 0) return luaL_argerror(l, 1, "use a local key id");
    for (const auto& k : r.package.keys) if (k.first == id) { id = k.second; break; }
    const int index = r.keys->find(id);
    if (index < 0) return luaL_argerror(l, 1, "unknown key");
    const auto* lang = r.view()->at.ui.language;
    const auto name = plain(r.keys->display(index, *lang), lang);
    return lua_pushlstring(l, name.data(), name.size()), 1;
}
int translate(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING);
    const auto key = str(l, 1, 256);
    if (key.empty() || lua_gettop(l) > 33) return luaL_error(l, "expected a key and up to 32 arguments");
    std::vector<Component> args;
    for (int i = 2; i <= lua_gettop(l); ++i) {
        if (lua_istable(l, i)) args.push_back(styled(l, i, 1024));
        else if (lua_isboolean(l, i)) args.push_back(Component::literal(lua_toboolean(l, i) ? "true" : "false"));
        else {
            if (lua_type(l, i) == LUA_TNUMBER && !std::isfinite(lua_tonumber(l, i))) return luaL_argerror(l, i, "not finite");
            args.push_back(Component::literal(str(l, i, 1024)));
        }
    }
    const auto* v = script(l).owner.view();
    if (!v || !v->at.ui.language) return lua_pushnil(l), 1;
    const auto& lang = *v->at.ui.language;
    if (auto it = lang.entries.find(key); it != lang.entries.end() && it->second.size() > 16384) return luaL_error(l, "translation too long");
    const auto out = plain(Component::translatable(key, std::move(args)), &lang);
    return lua_pushlstring(l, out.data(), out.size()), 1;
}

enum Operation { Move, Scale, Show, Box, Replace };
template<Operation op> int part(lua_State* l) {
    static const char* const names[] = {"hotbar", "offhand", "health", "armor", "food", "air", "mount", "experience", "level", "jump", "locator",
        "held_item", "crosshair", "effects", "bosses", "scoreboard", "chat", "title", "actionbar", "tab_list", "subtitles", "vignette", "scope",
        "equipment", "frozen", "portal", "nausea", "sleep", "attack", "spectator", "spectator_label", nullptr};
    static_assert(std::size(names) == HudParts::Count + 1);
    luaL_checktype(l, 1, LUA_TSTRING);
    const int i = luaL_checkoption(l, 1, nullptr, names);
    if (str(l, 1, 32) != names[i]) return luaL_argerror(l, 1, "unknown HUD part");
    auto& r = script(l).owner;
    auto& a = r.changes.parts[i];
    if constexpr (op == Move) {
        const int x = integer(l, 2, -100000, 100000), y = integer(l, 3, -100000, 100000);
        a.dx = x, a.dy = y;
    }
    if constexpr (op == Scale) a.scale = float(range(l, 2, .05, 16));
    if constexpr (op == Show) {
        luaL_checktype(l, 2, LUA_TBOOLEAN);
        a.visibility = lua_toboolean(l, 2) ? 1 : -1;
    }
    if constexpr (op == Replace) {
        if (!lua_isnil(l, 2)) luaL_checktype(l, 2, LUA_TFUNCTION);
        lua_pushvalue(l, 2);
        int next = luaL_ref(l, LUA_REGISTRYINDEX);
        luaL_unref(l, LUA_REGISTRYINDEX, a.fn);
        a.fn = next, a.order = ++order;
    }
    const auto* v = r.view();
    auto* feed = v ? v->at.feed : nullptr;
    if (!r.changes.hud || op != Box) {
        r.changes.hud = true;
        if (feed) r.updateHud(feed->hud);
    }
    if constexpr (op == Box) {
        if (!r.joined || !feed || !feed->hud.custom) return lua_pushnil(l), 1;
        const auto& p = feed->hud.custom->entries[i];
        if (!p.drawn || p.hidden) return lua_pushnil(l), 1;
        lua_pushinteger(l, p.box.x), lua_pushinteger(l, p.box.y), lua_pushinteger(l, p.box.w), lua_pushinteger(l, p.box.h);
        return 4;
    }
    return 0;
}

}  // namespace

void Running::updateHud(Hud& hud) {
    std::array<std::uint64_t, HudParts::Count> latest{};
    bool active = false;
    for (auto* r = runningHead; r; r = r->next) {
        auto* v = r->view();
        if (!v || !v->at.feed || &v->at.feed->hud != &hud) continue;
        v->invalidated = true;
        if (!r->changes.hud) continue;
        if (!active) {
            if (!hud.custom) hud.custom = std::make_unique<HudParts>();
            else for (auto& e : hud.custom->entries) {
                const auto box = e.box;
                const bool drawn = e.drawn;
                e = {}, e.drawn = drawn, e.box = box;
            }
            active = true;
        }
        for (int i = 0; i < HudParts::Count; ++i) {
            auto& e = hud.custom->entries[i];
            const auto& a = r->changes.parts[i];
            e.dx += a.dx, e.dy += a.dy, e.hidden |= a.visibility < 0, e.show |= a.visibility > 0;
            e.scale = std::clamp(e.scale * a.scale, .05f, 16.f);
            if (a.fn >= 0 && a.order > latest[i]) e.replacement = v, latest[i] = a.order;
        }
    }
    if (!active) hud.custom.reset();
}

void Running::refresh(bool send) {
    hooks();
    Controls::wheel = nullptr, Controls::lens = nullptr;
    Controls::filters = 0, Controls::chatLimit = Controls::sentLimit = 100;
    Controls::brand = Controls::language = nullptr, Controls::unsignedChat = false;
    std::uint64_t brand = 0, lang = 0;
    for (auto* r = runningHead; r; r = r->next) {
        const auto& c = r->changes;
        if (!c.brand.empty() && c.brandOrder > brand) Controls::brand = &c.brand, brand = c.brandOrder;
        if (!c.language.empty() && c.languageOrder > lang) Controls::language = &c.language, lang = c.languageOrder;
        Controls::chatLimit = std::max(Controls::chatLimit, c.history);
        Controls::sentLimit = std::max(Controls::sentLimit, c.sent);
        Controls::filters += c.filter, Controls::unsignedChat |= c.unsignedChat;
        if (!r->joined) continue;
        if (c.wheel) Controls::wheel = wheel;
        if (c.zoom.to != 1 || c.fov.to != 1 || (c.zoom.duration && seconds() < c.zoom.start + c.zoom.duration) ||
            (c.fov.duration && seconds() < c.fov.start + c.fov.duration)) Controls::lens = lens;
    }
    auto* v = view();
    if (!v) return;
    auto& ui = v->at.ui;
    if (auto* f = v->at.feed) {
        f->hud.chatLimit = ui.options.moreChatHistory ? 16384 : Controls::chatLimit;
        if (changes.hud || f->hud.custom) updateHud(f->hud);
    }
    if (send && joined && ui.send) {
        auto body = optionClientInformation(ui.options, ui.game.textFiltering);
        if (ui.sentInformation != body.data) {
            ui.send(packets::play_out::CLIENT_INFORMATION, body);
            ui.sentInformation = std::move(body.data);
        }
    }
}

void openControls(lua_State* l) {
    library(l, "key", {{"name", safe<binding>}});
    library(l, "client", {{"text", safe<translate>}});
    library(l, "camera", {{"zoom", safe<camera<true>>}, {"fov", safe<camera<false>>}});
    library(l, "server", {{"language", safe<identity<false>>}, {"brand", safe<identity<true>>}});
    library(l, "chat", {{"limit", safe<history<false>>}, {"sent_limit", safe<history<true>>}, {"sign", safe<sign>}});
    library(l, "hud", {{"move", safe<part<Move>>}, {"show", safe<part<Show>>}, {"scale", safe<part<Scale>>}, {"box", safe<part<Box>>}, {"replace", safe<part<Replace>>}});
}

}  // namespace mc::addons::lua
