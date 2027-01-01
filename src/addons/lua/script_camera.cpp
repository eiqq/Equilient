// Lua 의 camera: 줌, 빛, 안개, 보이는 시각과 날씨, 손, 카메라 놓기 (docs/ADDONS.md 의 Camera). 애드온마다 적어 둔 것(Adjustments::Camera)을 lens 가 프레임마다 하나로 모은다
#include "script.h"

#include "../../hud_feed.h"
#include "../../screen.h"

#include <climits>
#include <cmath>

namespace mc::addons::lua {
namespace {

using Camera = Adjustments::Camera;
std::uint64_t order = 0;

// ---- 서서히 바뀌는 값들 ----
struct Dial {
    Transition Camera::*value;
    double least, most, time;  // time: 적지 않았을 때 걸리는 초
};
constexpr Dial kZoom{&Camera::zoom, 1, 100, .25}, kFov{&Camera::fov, .1, 2, 0}, kLight{&Camera::light, 0, 1, 0}, kFog{&Camera::fog, .01, 1000, 0};

struct Easing {
    double time;
    bool smooth = true;
};
Easing easing(lua_State* l, double time) {  // 둘째 인자의 time 과 ease
    Easing out{time};
    if (lua_isnoneornil(l, 2)) return out;
    luaL_checktype(l, 2, LUA_TTABLE);
    if (option(l, 2, "time")) out.time = range(l, -1, 0, 60), lua_pop(l, 1);
    if (option(l, 2, "ease")) {
        const auto ease = str(l, -1, 12);
        if (ease != "smooth" && ease != "linear") luaL_argerror(l, 2, "expected smooth or linear");
        out.smooth = ease == "smooth", lua_pop(l, 1);
    }
    return out;
}
void look(double now) { Controls::lens = lens, lens(now); }  // 모두 처음 값이면 lens 가 스스로 물러난다

template <const Dial& dial> int adjust(lua_State* l) {  // 인자가 없으면 지금 값, 있으면 그 값으로 옮기기 시작한다
    auto& r = script(l).owner;
    auto& t = r.changes.camera.*dial.value;
    const double now = seconds();
    if (!lua_gettop(l)) return lua_pushnumber(l, t.at(now)), 1;
    const double value = range(l, 1, dial.least, dial.most);
    const Easing e = easing(l, dial.time);
    if (&dial != &kZoom && lua_istable(l, 2) && option(l, 2, "sensitivity")) return luaL_argerror(l, 2, "sensitivity applies to zoom only");
    if (r.joined) t = {t.at(now), value, now, e.time, e.smooth}, look(now);
    return 0;
}
int zoom(lua_State* l) {  // 줌은 마우스도 함께 늦춘다
    if (!lua_gettop(l)) return adjust<kZoom>(l);
    auto& r = script(l).owner;
    auto& c = r.changes.camera;
    const double now = seconds(), mouse = c.automatic ? 1 / c.zoom.at(now) : c.mouse.at(now);
    double wanted = 1;
    bool automatic = true;
    if (lua_istable(l, 2) && option(l, 2, "sensitivity")) {
        if (lua_isboolean(l, -1)) automatic = lua_toboolean(l, -1) != 0;
        else wanted = range(l, -1, .001, 10), automatic = false;
        lua_pop(l, 1);
    }
    adjust<kZoom>(l);
    if (r.joined) c.mouse = {mouse, c.zoom.to == 1 ? 1 : wanted, c.zoom.start, c.zoom.duration, c.zoom.smooth}, c.automatic = automatic;
    return 0;
}
int fog(lua_State* l) {  // 안개는 색도 정한다
    if (!lua_gettop(l)) return adjust<kFog>(l);
    std::optional<Float3> color;
    if (lua_istable(l, 2) && option(l, 2, "color")) {
        const std::uint32_t argb = tint(l, -1);
        color = Float3{float(argb >> 16 & 255) / 255, float(argb >> 8 & 255) / 255, float(argb & 255) / 255}, lua_pop(l, 1);
    }
    adjust<kFog>(l);
    if (auto& r = script(l).owner; r.joined) r.changes.camera.view.fogColor = color, look(seconds());
    return 0;
}

// ---- 보이는 시각과 날씨. 서버의 것은 그대로라 world.time 과 world.weather 는 진짜를 준다 ----
int time(lua_State* l) {
    auto& r = script(l).owner;
    auto& c = r.changes.camera;
    if (!lua_gettop(l)) return c.view.time ? lua_pushinteger(l, *c.view.time) : lua_pushnil(l), 1;
    std::optional<std::int64_t> ticks;
    if (!lua_isnil(l, 1)) ticks = whole(l, 1, 0, 1000000000);
    if (r.joined) c.view.time = ticks, c.timeOrder = ++order;
    return look(seconds()), 0;
}
int weather(lua_State* l) {
    static const char* const kSkies[] = {"clear", "rain", "thunder", nullptr};
    auto& r = script(l).owner;
    auto& c = r.changes.camera;
    if (!lua_gettop(l)) return c.view.weather < 0 ? lua_pushnil(l) : (void)lua_pushstring(l, kSkies[c.view.weather]), 1;
    const int sky = lua_isnil(l, 1) ? -1 : luaL_checkoption(l, 1, nullptr, kSkies);
    if (r.joined) c.view.weather = sky, c.weatherOrder = ++order;
    return look(seconds()), 0;
}

// ---- 손 ----
void grip(lua_State* l, int table, ViewTweaks::Grip& g) {  // 적은 칸만 바꾼다
    const struct { const char* name; float& to; double least, most; } fields[] = {
        {"x", g.move[0], -8, 8}, {"y", g.move[1], -8, 8}, {"z", g.move[2], -8, 8}, {"pitch", g.turn[0], -360, 360}, {"yaw", g.turn[1], -360, 360}, {"roll", g.turn[2], -360, 360},
        {"scale", g.scale, 0.01, 16}, {"swing", g.swing, 0, 4}, {"dip", g.dip, 0, 1}};
    for (const auto& f : fields) f.to = float(numberField(l, table, f.name, f.least, f.most, double(f.to)));
}
int hand(lua_State* l) {
    luaL_checkany(l, 1);
    std::optional<std::array<ViewTweaks::Grip, 2>> hands;
    if (!lua_isnil(l, 1)) {
        luaL_checktype(l, 1, LUA_TTABLE);
        auto& [main, off] = hands.emplace();
        grip(l, 1, main), off = main;  // 바깥에 적은 것은 두 손 모두의 것
        for (std::size_t i = 0; i < 2; i++) {
            const char* const which = i ? "off" : "main";
            if (!option(l, 1, which)) continue;
            if (!lua_istable(l, -1)) return luaL_error(l, "%s: a table is expected", which);
            grip(l, lua_gettop(l), i ? off : main), lua_pop(l, 1);
        }
    }
    auto& r = script(l).owner;
    if (r.joined) r.changes.camera.view.hands = hands;
    return look(seconds()), 0;
}

// ---- 카메라의 자리 ----
const Game& game(lua_State* l) {
    const View* v = script(l).owner.view();
    if (!v) throw std::runtime_error("not available now");
    return v->at.ui.game;
}
mc::Camera seen(lua_State* l) {  // 지금 화면의 카메라. 방금 놓은 것까지
    const float partial = script(l).partial;
    const auto placed = Controls::lens ? Controls::lens(seconds()).view.place : std::nullopt;
    return placed ? placed->at(partial) : game(l).camera(partial);
}
int place(lua_State* l) {
    luaL_checkany(l, 1);
    Script& s = script(l);
    auto& c = s.owner.changes.camera;
    if (lua_isnil(l, 1)) return c.view.attach(), look(seconds()), 0;
    ViewTweaks::Pose p;
    for (int i = 0; i < 3; i++) p.position[std::size_t(i)] = range(l, i + 1, -3e7, 3e7);
    const bool aimed = !lua_isnoneornil(l, 4);
    if (aimed) p.yaw = mth::wrapDegrees(float(range(l, 4, -1e6, 1e6))), p.pitch = float(range(l, 5, -90, 90));
    if (!lua_isnoneornil(l, 6)) p.roll = float(range(l, 6, -180, 180));
    if (!s.owner.joined || game(l).dead()) return 0;
    if (!aimed) {  // 보던 쪽 그대로
        if (c.view.place) p.yaw = c.view.place->to.yaw, p.pitch = c.view.place->to.pitch;
        else { const mc::Camera now = seen(l); p.yaw = now.yaw, p.pitch = now.pitch; }
    }
    const bool still = c.view.place && !s.canvas && !s.sketch && !s.shooting;  // 프레임마다 도는 hud 와 world, 영상의 frame 에서는 바로 그 자리로
    c.view.place = {still ? c.view.place->from : p, p}, c.view.follow = ViewTweaks::kNobody, c.order = ++order;
    return look(seconds()), 0;
}
int spin(lua_State* l) {  // 바닐라가 마우스로 몸을 돌릴 때처럼 지난 틱의 것까지 함께 돌려, 다음 틱을 기다리지 않는다
    const float yaw = float(range(l, 1, -1e6, 1e6)), pitch = float(range(l, 2, -1e6, 1e6));
    auto& place = script(l).owner.changes.camera.view.place;
    if (!place) return 0;
    for (auto* p : {&place->from, &place->to}) p->yaw = mth::wrapDegrees(p->yaw + yaw), p->pitch = std::clamp(p->pitch + pitch, -90.f, 90.f);
    return 0;
}
int follow(lua_State* l) {
    luaL_checkany(l, 1);
    auto& r = script(l).owner;
    auto& c = r.changes.camera;
    if (lua_isnil(l, 1)) return c.view.attach(), look(seconds()), lua_pushboolean(l, true), 1;
    const int id = whole(l, 1, INT_MIN + 1, INT_MAX);
    const bool found = r.joined && !game(l).dead() && id != game(l).playerId && game(l).entities.find(id);
    if (found) c.view.attach(), c.view.follow = id, c.order = ++order;
    return look(seconds()), lua_pushboolean(l, found), 1;
}
int away(lua_State* l) {  // 죽거나 차원을 옮기면, 따라가던 것이 사라지면 저절로 돌아온다. 그것을 알 수 있게
    auto& r = script(l).owner;
    const auto& v = r.changes.camera.view;
    return lua_pushboolean(l, r.joined && (v.place || (v.follow != ViewTweaks::kNobody && game(l).entities.find(v.follow)))), 1;
}
int position(lua_State* l) {
    if (!script(l).owner.joined) return 0;
    const mc::Camera c = seen(l);
    for (const double v : c.position) lua_pushnumber(l, v);
    return lua_pushnumber(l, double(mth::wrapDegrees(c.yaw))), lua_pushnumber(l, double(c.pitch)), 5;
}

// ---- 보이는 것 ----
int show(lua_State* l) {
    static const char* const kParts[] = {"hand", "outline", "clouds", "weather", "sky", "fire", "world", nullptr};
    static_assert(std::size(kParts) == ViewTweaks::Parts + 1);
    luaL_checktype(l, 1, LUA_TSTRING), luaL_checktype(l, 2, LUA_TBOOLEAN);
    auto& r = script(l).owner;
    r.changes.camera.view.hidden[std::size_t(luaL_checkoption(l, 1, nullptr, kParts))] = r.joined && !lua_toboolean(l, 2);
    return look(seconds()), 0;
}
int outline(lua_State* l) {
    luaL_checkany(l, 1);
    auto& r = script(l).owner;
    auto& v = r.changes.camera.view;
    const std::uint32_t color = lua_isnil(l, 1) ? 0 : tint(l, 1);
    const float width = lua_isnoneornil(l, 2) ? 1 : float(range(l, 2, .1, 16));
    if (r.joined) v.outline = color, v.outlineWidth = width;
    return look(seconds()), 0;
}

int view(lua_State* l) {
    auto& r = script(l).owner;
    if (lua_isnoneornil(l, 1)) return lua_pushinteger(l, r.camera + 1), 1;
    return r.look = whole(l, 1, 1, 3) - 1, 0;
}

}  // namespace

bool turned(double yaw, double pitch) {
    bool kept = false;
    for (auto* r = runningHead; r; r = r->next) {
        Script* s = r->script.get();
        if (!active(*r) || !s->wants(Script::Turn)) continue;
        const auto since = Script::now();
        const auto& list = s->handlers[Script::Turn];
        for (std::size_t i = 0; i < list.size() && !s->off; i++) s->call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, list[i]), lua_pushnumber(l, yaw), lua_pushnumber(l, pitch), lua_call(l, 2, 1);
            kept |= lua_isboolean(l, -1) && !lua_toboolean(l, -1);
        }, Script::left(since));
    }
    return kept;
}

bool Adjustments::Camera::resting(double now) const {
    return zoom.resting(1, now) && fov.resting(1, now) && light.resting(0, now) && fog.resting(1, now) && !view.detached() && !view.fogColor &&
           view.hidden == ViewTweaks{}.hidden && !view.outline && view.outlineWidth == 1 && !view.time && view.weather < 0 && !view.hands && tints.empty();
}

Controls::Lens lens(double now) {
    Controls::Lens out;
    auto& v = out.view;
    std::uint64_t latest = 0, timed = 0, clouded = 0;
    bool active = false, tinted = false;
    for (auto* r = runningHead; r; r = r->next) {
        const auto& c = r->changes.camera;
        if (!r->joined || c.resting(now)) continue;
        active = true;
        const double zoom = c.zoom.at(now);
        out.magnification = std::clamp(out.magnification * zoom / c.fov.at(now), 0.05, 1000.);
        out.mouse = std::clamp(out.mouse * (c.automatic ? 1 / zoom : c.mouse.at(now)), 0.001, 10.);
        v.light = std::max(v.light, float(c.light.at(now))), v.fog *= float(c.fog.at(now));
        if (c.view.fogColor) v.fogColor = c.view.fogColor;
        if (c.view.outline) v.outline = c.view.outline;
        v.outlineWidth *= c.view.outlineWidth;
        for (std::size_t i = 0; i < v.hidden.size(); i++) v.hidden[i] |= c.view.hidden[i];
        if (c.view.time && c.timeOrder > timed) v.time = c.view.time, timed = c.timeOrder;
        if (c.view.weather >= 0 && c.weatherOrder > clouded) v.weather = c.view.weather, clouded = c.weatherOrder;
        for (std::size_t i = 0; c.view.hands && i < 2; i++) {
            auto& to = v.hands ? (*v.hands)[i] : v.hands.emplace()[i];
            const auto& g = (*c.view.hands)[i];
            for (std::size_t k = 0; k < 3; k++) to.move[k] += g.move[k], to.turn[k] += g.turn[k];
            to.scale *= g.scale, to.swing *= g.swing, to.dip *= g.dip;
        }
        tinted |= !c.tints.empty();
        // 카메라의 자리는 마지막에 부른 것 하나다. 따라가던 것이 사라졌으면 내 눈으로 돌아온다
        const bool there = c.view.place || (c.view.follow != ViewTweaks::kNobody && r->view() && r->view()->at.ui.game.entities.find(c.view.follow));
        if (there && c.order > latest) v.place = c.view.place, v.follow = c.view.follow, latest = c.order;
    }
    if (tinted) v.dyes = dyes();
    if (!active) Controls::lens = nullptr;
    return out;
}

void Running::carryCamera() {
    auto& v = changes.camera.view;
    if (!v.detached() || !view()) return;
    if (view()->at.ui.game.dead()) v.attach();
    else if (v.place) v.place->from = v.place->to;
}

void openCamera(lua_State* l) {
    library(l, "camera", {{"view", safe<view>}, {"zoom", safe<zoom>}, {"fov", safe<adjust<kFov>>}, {"light", safe<adjust<kLight>>}, {"fog", safe<fog>},
                          {"place", safe<place>}, {"turn", safe<spin>}, {"follow", safe<follow>}, {"placed", safe<away>}, {"pos", safe<position>}, {"show", safe<show>}, {"outline", safe<outline>},
                          {"time", safe<time>}, {"weather", safe<weather>}, {"hand", safe<hand>}});
}

}  // namespace mc::addons::lua
