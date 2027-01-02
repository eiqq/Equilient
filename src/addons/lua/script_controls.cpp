#include "../addons.h"
#include "script.h"

#include "../../gen/packet_ids.h"
#include "../../hud_feed.h"
#include "../../option_screens.h"
#include "../../widgets.h"

#include <cmath>

namespace mc::addons::lua {
namespace {

std::uint64_t order = 0;

bool wheel(double amount) {
    if (!std::isfinite(amount) || !amount) return false;
    bool used = false;
    for (auto* r = runningHead; r; r = r->next) {
        auto* s = r->script.get();
        if (!r->joined || !s || !s->wants(Script::Wheel) || !r->view()) continue;
        const auto& now = r->view()->at.ui.now;
        if (now ? now() != nullptr : r->screen) continue;
        const auto since = Script::now();
        const auto& list = s->handlers[Script::Wheel];
        for (std::size_t i = 0; i < list.size() && !s->off; i++) s->call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, list[i]), lua_pushnumber(l, amount), lua_call(l, 1, 1);
            if (lua_isboolean(l, -1) && lua_toboolean(l, -1)) used = true;
        }, Script::left(since));
    }
    return used;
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

enum Operation { Move, Scale, Show, Opacity, Box, Replace, Before, After };  // Replace 부터는 Adjustments::Part::drawers 의 차례
template<Operation op> int part(lua_State* l) {
    static const char* const names[] = {"hotbar", "offhand", "health", "armor", "food", "air", "mount", "experience", "level", "jump", "locator",
        "held_item", "crosshair", "effects", "bosses", "scoreboard", "chat", "title", "actionbar", "tab_list", "subtitles", "vignette", "scope",
        "equipment", "frozen", "portal", "nausea", "sleep", "attack", "spectator", "spectator_label", "hud", nullptr};
    static_assert(std::size(names) == HudParts::Count + 1);
    luaL_checktype(l, 1, LUA_TSTRING);
    const int i = luaL_checkoption(l, 1, nullptr, names);
    if (str(l, 1, 32) != names[i]) return luaL_argerror(l, 1, "unknown HUD part");
    if constexpr (op == Move || op == Scale) if (i == HudParts::Everything) return luaL_argerror(l, 1, "move and scale the parts one by one");
    auto& r = script(l).owner;
    auto& a = r.changes.parts[i];
    if constexpr (op == Move) {
        const int x = integer(l, 2, -100000, 100000), y = integer(l, 3, -100000, 100000);
        a.dx = x, a.dy = y;
    }
    if constexpr (op == Scale) a.scale = float(range(l, 2, .05, 16));
    if constexpr (op == Opacity) a.opacity = float(range(l, 2, 0, 1));
    if constexpr (op == Show) {
        if (!lua_isnil(l, 2)) luaL_checktype(l, 2, LUA_TBOOLEAN);
        a.visibility = lua_isnil(l, 2) ? 0 : lua_toboolean(l, 2) ? 1 : -1;
    }
    if constexpr (op >= Replace) {
        if (!lua_isnil(l, 2)) luaL_checktype(l, 2, LUA_TFUNCTION);
        lua_pushvalue(l, 2);
        int next = luaL_ref(l, LUA_REGISTRYINDEX);
        auto& d = a.drawers[op - Replace];
        luaL_unref(l, LUA_REGISTRYINDEX, d.fn);
        d = {next, ++order};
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
    if (hud.drawing) return void(hud.outdated = true);  // 다음 프레임에 (View::frame)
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
            for (auto& rows : hud.custom->rows) rows.clear();
            active = true;
        }
        for (int i = 0; i < HudParts::Count; ++i) {
            auto& e = hud.custom->entries[i];
            const auto& a = r->changes.parts[i];
            e.dx += a.dx, e.dy += a.dy, e.hidden |= a.visibility < 0, e.show |= a.visibility > 0;
            e.scale *= a.scale, e.opacity *= a.opacity;
            if (a.drawers[0].fn >= 0 && a.drawers[0].order > latest[i]) e.replacement = v, latest[i] = a.drawers[0].order;
            if (a.drawers[1].fn >= 0) e.before.push_back(v);
            if (a.drawers[2].fn >= 0) e.after.push_back(v);
        }
        for (const auto& [id, bar] : r->changes.bars) if (bar.shown) hud.custom->rows[bar.side].push_back({v, id, bar.height});
    }
    if (!active) return hud.custom.reset();
    for (auto& e : hud.custom->entries) e.scale = std::clamp(e.scale, .05f, 16.f);
    for (auto& rows : hud.custom->rows) std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.id < b.id; });  // 먼저 만든 것이 아래에
}

void Running::refresh(bool send) {
    hooks();
    Controls::wheel = nullptr, Controls::lens = nullptr;
    Controls::filters = 0, Controls::chatLimit = Controls::sentLimit = 100, Controls::serverColumns = 1, Controls::serverSort = Controls::Saved, Controls::serverRecent = 0;
    Controls::serverAddress = Controls::serverPreview = Controls::confirmLeave = false, Controls::packScreen = true, Controls::backgroundFps = 0;
    Controls::brand = Controls::language = nullptr, Controls::unsignedChat = Controls::record = Controls::again = false;
    std::uint64_t brand = 0, lang = 0, sort = 0;
    WindowHost::Habits window;
    bool bar = true;
    for (auto* r = runningHead; r; r = r->next) {
        const auto& c = r->changes;
        if (!c.brand.empty() && c.brandOrder > brand) Controls::brand = &c.brand, brand = c.brandOrder;
        if (!c.language.empty() && c.languageOrder > lang) Controls::language = &c.language, lang = c.languageOrder;
        Controls::chatLimit = std::max(Controls::chatLimit, c.history);
        Controls::sentLimit = std::max(Controls::sentLimit, c.sent);
        Controls::serverColumns = std::max(Controls::serverColumns, c.serverColumns), Controls::serverRecent = std::max(Controls::serverRecent, c.serverRecent);
        if (c.serverSort && c.sortOrder > sort) Controls::serverSort = c.serverSort, sort = c.sortOrder;
        Controls::serverAddress |= c.serverAddress, Controls::serverPreview |= c.serverPreview, Controls::confirmLeave |= c.confirmLeave, Controls::packScreen &= !c.barePacks;
        if (c.backgroundFps) Controls::backgroundFps = Controls::backgroundFps ? std::min(Controls::backgroundFps, c.backgroundFps) : c.backgroundFps;
        Controls::filters += c.filter, Controls::unsignedChat |= c.unsignedChat, Controls::record |= c.record, Controls::again |= c.again;
        window.grab |= c.window.grab, bar &= c.bar;
        if (c.window.minimize) window.minimize = window.minimize.value_or(false) || *c.window.minimize;
        if (!c.window.title.empty()) window.title = c.window.title;
        if (!r->joined) continue;
        if (c.wheel) Controls::wheel = wheel;
        if (!c.camera.resting(seconds())) Controls::lens = lens;
    }
    if (WindowHost::now) WindowHost::now->habits(window);
    if (TabHost::now) TabHost::now->bar(bar);
    auto* v = view();
    if (!v) return;
    auto& ui = v->at.ui;
    if (auto* f = v->at.feed) {
        f->hud.chatLimit = addons::on("chat-history") ? 16384 : Controls::chatLimit;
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
    library(l, "client", {{"translate", safe<translate>}});
    library(l, "server", {{"language", safe<identity<false>>}, {"brand", safe<identity<true>>}});
    library(l, "chat", {{"limit", safe<history<false>>}, {"sent_limit", safe<history<true>>}, {"sign", safe<sign>}});
    library(l, "hud", {{"move", safe<part<Move>>}, {"show", safe<part<Show>>}, {"scale", safe<part<Scale>>}, {"opacity", safe<part<Opacity>>}, {"box", safe<part<Box>>},
                       {"replace", safe<part<Replace>>}, {"before", safe<part<Before>>}, {"after", safe<part<After>>}});
}

}  // namespace mc::addons::lua
