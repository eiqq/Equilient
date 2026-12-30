#include "script.h"

#include "../../blocks.h"
#include "../../gizmos.h"
#include "../../model_drawer.h"
#include "../../screen.h"

#include <cstring>
#include <new>

namespace mc::addons::lua {
namespace {

constexpr const char *kBrush = "equilient.w", *kImage = "equilient.picture";
constexpr std::size_t kMarks = 1024, kLetters = 8192;

void methods(lua_State* l, const char* type, std::initializer_list<Entry> entries) {
    luaL_newmetatable(l, type);
    lua_createtable(l, 0, int(entries.size()));
    for (const auto& e : entries) lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
}

// ---- 그림 ----
int pixel(lua_State* l, int index, int high, int low = 0) {
    const auto v = luaL_checkinteger(l, index);
    if (v < low || v > high) luaL_argerror(l, index, "pixel out of range");
    return int(v);
}
int make(lua_State* l) {
    Script& s = script(l);
    if (s.pictures.size() >= kPictures) return luaL_error(l, "too many pictures");
    const int w = pixel(l, 1, kPicture, 1), h = pixel(l, 2, kPicture, 1);
    const auto bytes = std::size_t(w * h) * 4;
    auto* p = new (lua_newuserdatauv(l, sizeof(Picture) + bytes, 0)) Picture{w, h, int(s.pictures.size()), 0, 0, true};
    std::memset(p->pixels(), 0, bytes);
    luaL_setmetatable(l, kImage);
    lua_pushvalue(l, -1), luaL_ref(l, LUA_REGISTRYINDEX);
    s.pictures.push_back(p);
    return 1;
}
Picture& need(lua_State* l) { return *static_cast<Picture*>(luaL_checkudata(l, 1, kImage)); }
std::uint8_t* at(lua_State* l, Picture& p) {
    const int x = pixel(l, 2, p.width - 1), y = pixel(l, 3, p.height - 1);
    return p.pixels() + (y * p.width + x) * 4;
}
std::uint32_t swapRB(std::uint32_t v) { return (v & 0xff00ff00u) | (v & 255) << 16 | (v >> 16 & 255); }
bool put(std::uint8_t* to, std::uint32_t rgba) {
    if (!std::memcmp(to, &rgba, 4)) return false;
    return std::memcpy(to, &rgba, 4), true;
}
int set(lua_State* l) {
    auto& p = need(l);
    auto* to = at(l, p);
    p.dirty |= put(to, swapRB(tint(l, 4)));
    return 0;
}
int get(lua_State* l) {
    std::uint32_t rgba;
    std::memcpy(&rgba, at(l, need(l)), 4);
    return lua_pushinteger(l, swapRB(rgba)), 1;
}
int fill(lua_State* l) {
    auto& p = need(l);
    const int x = pixel(l, 2, p.width - 1), y = pixel(l, 3, p.height - 1);
    const int w = pixel(l, 4, p.width - x), h = pixel(l, 5, p.height - y);
    const auto rgba = swapRB(tint(l, 6));
    for (int j = 0; j < h; j++) {
        if (!(j & 63)) script(l).check(l);
        auto* to = p.pixels() + ((y + j) * p.width + x) * 4;
        for (int i = 0; i < w; i++) p.dirty |= put(to + i * 4, rgba);
    }
    return 0;
}

// ---- 세계의 도형 ----
Script& painting(lua_State* l) {
    luaL_checkudata(l, 1, kBrush);
    Script& s = script(l);
    if (!s.sketch) luaL_error(l, "w works only inside a world handler");
    return s;
}
void position(lua_State* l, int first, double* p) {
    for (int i = 0; i < 3; i++) {
        p[i] = luaL_checknumber(l, first + i);
        if (!(p[i] >= -32000000 && p[i] <= 32000000)) luaL_argerror(l, first + i, "coordinate out of range");
    }
}
float size(lua_State* l, int index, float fallback) {
    const double v = luaL_optnumber(l, index, fallback);
    if (!(v >= 0.01 && v <= 32)) luaL_argerror(l, index, "size out of range");
    return float(v);
}
template <Mark::Kind kind> int mark(lua_State* l) {
    Script& s = painting(l);
    if (s.sketch->size() >= kMarks) return luaL_error(l, "too many world drawings");
    Mark m{};
    m.kind = kind, m.top = s.through;
    if constexpr (kind == Mark::Text) {
        std::size_t length;
        auto value = styled(l, 2, 1024, &length);
        auto* language = s.owner.view()->at.ui.language;
        static const Language empty;
        m.text = visualOrder(flatten(value, language ? *language : empty));
        if (s.letters + length > kLetters) return luaL_error(l, "too much world text");
        position(l, 3, m.a), m.color = tint(l, 6), m.size = size(l, 7, 1);
        s.letters += length;
    } else {
        position(l, 2, m.a), position(l, 5, m.b), m.color = tint(l, 8);
        if constexpr (kind == Mark::Line) m.size = size(l, 9, 3);
        else {
            m.fill = tint(l, 9, 0);
            for (int i = 0; i < 3; i++) if (m.a[i] > m.b[i]) std::swap(m.a[i], m.b[i]);
        }
    }
    return s.sketch->push_back(std::move(m)), 0;
}
int image(lua_State* l) {
    static const char* const kSides[] = {"down", "up", "north", "south", "west", "east", nullptr};  // Direction 의 차례
    Script& s = painting(l);
    if (s.sketch->size() >= kMarks) return luaL_error(l, "too many world drawings");
    Mark m{};
    m.kind = Mark::Image, m.top = s.through, m.color = 0xffffffff;
    position(l, 3, m.a);
    m.facing = lua_isnoneornil(l, 6) ? -1 : luaL_checkoption(l, 6, nullptr, kSides);
    m.size = float(range(l, 7, 0.01, 256)), m.height = float(range(l, 8, 0.01, 256));
    for (int i = 0; i < 4; i++) m.uv[i] = lua_isnoneornil(l, 9 + i) ? float(i / 2) : float(range(l, 9 + i, -64, 64));
    m.image = drawable(l, 2);
    if (!m.image.empty()) s.sketch->push_back(std::move(m));
    return 0;
}
int through(lua_State* l) {
    luaL_checktype(l, 2, LUA_TBOOLEAN);
    return painting(l).through = lua_toboolean(l, 2) != 0, 0;
}
int smooth(lua_State* l) { return painting(l).smooth = true, 0; }

}  // namespace

Picture* picture(lua_State* l, int index) { return static_cast<Picture*>(luaL_testudata(l, index, kImage)); }

void openShapes(lua_State* l) {
    methods(l, kImage, {{"set", safe<set>}, {"get", safe<get>}, {"fill", safe<fill>}});
    lua_pop(l, 1);
    library(l, "client", {{"picture", safe<make>}});
    lua_newuserdatauv(l, 0, 0);
    methods(l, kBrush, {{"line", safe<mark<Mark::Line>>}, {"box", safe<mark<Mark::Box>>}, {"text", safe<mark<Mark::Text>>}, {"image", safe<image>}, {"through", safe<through>}, {"smooth", safe<smooth>}});
    lua_setmetatable(l, -2);
    script(l).brush = luaL_ref(l, LUA_REGISTRYINDEX);
}

const std::vector<Mark>& View::sketch(float partial) {
    Script* s = on.script.get();
    if (!s || !on.joined || !s->wants(Script::World)) return marks.clear(), marks;
    if (marked == on.ticks && !smoothWorld) return marks;
    marks.clear(), marked = on.ticks;
    s->sketch = &marks, s->smooth = false, s->letters = 0, s->partial = partial;
    const auto& handlers = s->handlers[Script::World];
    const auto since = Clock::now();
    for (std::size_t i = 0; i < handlers.size() && !s->off; i++) {
        const auto start = marks.size();
        s->through = false;
        if (!s->call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, handlers[i]), lua_rawgeti(l, LUA_REGISTRYINDEX, s->brush), lua_call(l, 1, 0);
        }, Script::left(since))) marks.resize(start);
    }
    s->sketch = nullptr, s->partial = 1, smoothWorld = s->smooth;
    if (s->off) marks.clear();
    return marks;
}

void View::world(Gizmos& shapes, ModelDrawer& drawer, float partial) {
    sketch(partial);
    if (on.script) uploads(*on.script);
    for (const auto& m : marks) {
        shapes.onTop = m.top;
        const Double3 a{m.a[0], m.a[1], m.a[2]};
        if (m.kind == Mark::Text) {
            auto& font = *drawer.callbacks.font;
            shapes.label(drawer, a, font.prepare(m.text, -float(font.width(m.text))/2, 0, m.color, false), m.color, m.size * 0.32f, m.top);
        }
        else if (m.kind == Mark::Image) shapes.image(drawer, a, m.facing, m.size, m.height, m.uv, m.image);
        else if (m.kind == Mark::Line) shapes.line(a, {m.b[0], m.b[1], m.b[2]}, m.color, m.size);
        else {
            const Box box{{m.a[0], m.a[1], m.a[2]}, {m.b[0], m.b[1], m.b[2]}};
            if (m.fill) shapes.cuboid(box, m.fill, true);
            shapes.cuboid(box, m.color);
        }
    }
    shapes.onTop = false;
}

}  // namespace mc::addons::lua
