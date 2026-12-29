// 장면에 붙은 동안 (View) 과 hud 에 넘기는 g. g 가 부른 것은 적어 두었다가 (Canvas) 다음 틱까지 그대로 다시 그린다. 그래서 달라진 것이 없는 프레임에는 Lua 가 돌지 않는다
#include "script.h"

#include "../../hud_feed.h"
#include "../../image.h"
#include "../../item_codec.h"
#include "../../screen.h"

#include <algorithm>
#include <cmath>

namespace mc::addons::lua {

struct Canvas {  // hud 를 다루는 동안에만 있다
    View& view;
    GuiGraphics& g;
    std::vector<std::function<void(GuiGraphics&)>>& out;
    int pushes = 0, clips = 0;  // 닫지 않은 것
    std::uint64_t letters = 0, tiled = 0;  // 이 장면에 적은 글자와 sprite 의 넓이. 그리는 일은 Lua 의 시간 한도 밖에서 프레임마다 되풀이된다
    bool smooth = false;
    void close() {  // 짝이 맞지 않는 push 와 clip 을 되돌린다. 맨 처음에 넣어 둔 push 까지
        for (; clips; clips--) out.push_back([](GuiGraphics& to) { to.disableScissor(); });
        for (pushes++; pushes; pushes--) out.push_back([](GuiGraphics& to) { to.pop(); });
    }
};

namespace {

constexpr const char* kPen = "equilient.g";

Canvas& canvas(lua_State* l) {
    luaL_checkudata(l, 1, kPen);
    if (!script(l).canvas) luaL_error(l, "g works only inside a hud handler");
    return *script(l).canvas;
}
int add(lua_State* l, Canvas& c, std::function<void(GuiGraphics&)> draw) {
    if (c.out.size() >= kDraws) return luaL_error(l, "too many drawing calls in one frame");
    return c.out.push_back(std::move(draw)), 0;
}
GuiGraphics::Color color(lua_State* l, int index, GuiGraphics::Color otherwise = 0xffffffff) { return tint(l, index, otherwise); }
int views = 0;  // 지금까지 만든 화면의 수
float real(lua_State* l, int index, double otherwise, double most = 1e6) {
    const double v = luaL_optnumber(l, index, otherwise);
    if (!(v >= -most && v <= most)) luaL_argerror(l, index, "number out of range");
    return float(v);
}
std::string resource(lua_State* l, int index) {  // 그림과 소리의 이름에 올 수 있는 글자만
    const std::string name = str(l, index, 256);
    for (const char c : name) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == ':' || c == '/' || c == '-')) luaL_argerror(l, index, "not a resource name");
    return name;
}
int measure(GuiGraphics& g, const Component& text) { return g.font.width(visualOrder(flatten(text, g.language))); }

int size(lua_State* l) {
    const Canvas& c = canvas(l);
    return lua_pushinteger(l, c.g.width()), lua_pushinteger(l, c.g.height()), 2;
}
int text(lua_State* l) {
    Canvas& c = canvas(l);
    const std::string words = str(l, 2, 1024);
    if (c.letters + words.size() > 65536) return luaL_error(l, "too much text in one frame");
    c.letters += words.size();
    const Component line = Component::literal(words);
    const int x = whole(l, 3), y = whole(l, 4);
    const GuiGraphics::Color tint = color(l, 5);
    const bool shadow = lua_isnoneornil(l, 6) || lua_toboolean(l, 6);
    lua_pushinteger(l, measure(c.g, line));
    return add(l, c, [=](GuiGraphics& g) { g.text(line, x, y, tint, shadow); }), 1;
}
int width(lua_State* l) { return lua_pushinteger(l, measure(canvas(l).g, Component::literal(str(l, 2, 1024)))), 1; }
int fill(lua_State* l) {
    Canvas& c = canvas(l);
    const int x = whole(l, 2), y = whole(l, 3), w = whole(l, 4), h = whole(l, 5);
    return add(l, c, [=, tint = color(l, 6)](GuiGraphics& g) { g.fill(x, y, x + w, y + h, tint); });
}
int gradient(lua_State* l) {
    Canvas& c = canvas(l);
    const int x = whole(l, 2), y = whole(l, 3), w = whole(l, 4), h = whole(l, 5);
    return add(l, c, [=, top = color(l, 6), bottom = color(l, 7)](GuiGraphics& g) { g.fillGradient(x, y, x + w, y + h, top, bottom); });
}
int outline(lua_State* l) {
    Canvas& c = canvas(l);
    const int x = whole(l, 2), y = whole(l, 3), w = whole(l, 4), h = whole(l, 5);
    return add(l, c, [=, tint = color(l, 6)](GuiGraphics& g) { g.outline(x, y, w, h, tint); });
}
int image(lua_State* l) {
    Canvas& c = canvas(l);
    Picture* const made = picture(l, 2);
    const std::string id = made ? c.view.texture(*made) : c.view.texture(resource(l, 2));
    const int x = whole(l, 3), y = whole(l, 4), w = whole(l, 5), h = whole(l, 6);
    const float u0 = real(l, 7, 0, 64), v0 = real(l, 8, 0, 64), u1 = real(l, 9, 1, 64), v1 = real(l, 10, 1, 64);
    return add(l, c, [=](GuiGraphics& g) { g.blit(id, x, y, x + w, y + h, u0, u1, v0, v1); });
}
int sprite(lua_State* l) {
    Canvas& c = canvas(l);
    const std::string id = resource(l, 2);
    const int x = whole(l, 3), y = whole(l, 4), w = whole(l, 5), h = whole(l, 6);
    // 이어 붙이는 sprite 는 조각마다 네모를 만든다 (gui.cpp). 백만 x 백만이면 끝나지 않는다
    const std::uint64_t area = std::uint64_t(std::abs(w)) * std::uint64_t(std::abs(h));
    if (c.tiled + area > (32u << 20)) return luaL_error(l, "too much sprite area in one frame");
    c.tiled += area;
    return add(l, c, [=](GuiGraphics& g) { g.sprite(id, x, y, w, h); });
}
int item(lua_State* l) {  // player.item 이 준 표나 아이템의 이름. 개수와 닳은 정도만 옮긴다
    Canvas& c = canvas(l);
    ItemStack stack;
    if (lua_istable(l, 2)) {
        lua_getfield(l, 2, "id"), lua_getfield(l, 2, "count"), lua_getfield(l, 2, "damage");
        stack = newItemStack(resource(l, -3), lua_isnil(l, -2) ? 1 : whole(l, -2, 1, 99));
        if (!lua_isnil(l, -1)) {
            Nbt worn;
            worn.type = Nbt::Int, worn.integer = whole(l, -1, 0);
            stack.components["minecraft:damage"] = worn;
        }
        lua_pop(l, 3);
    } else stack = newItemStack(resource(l, 2));
    const int x = whole(l, 3), y = whole(l, 4);
    const bool more = lua_toboolean(l, 5);
    return add(l, c, [=](GuiGraphics& g) {
        g.item(stack, x, y);
        if (more) g.itemDecorations(stack, x, y);
    });
}
int push(lua_State* l) {
    Canvas& c = canvas(l);
    if (c.pushes >= 8) return luaL_error(l, "g:push too deep");  // GuiGraphics 는 15 겹까지다. HUD 가 이미 쓴 것과 우리가 넣은 하나를 빼고
    return c.pushes++, add(l, c, [](GuiGraphics& g) { g.push(); });
}
int pop(lua_State* l) {
    Canvas& c = canvas(l);
    if (!c.pushes) return luaL_error(l, "g:pop without g:push");
    return c.pushes--, add(l, c, [](GuiGraphics& g) { g.pop(); });
}
int move(lua_State* l) {
    Canvas& c = canvas(l);
    return add(l, c, [x = real(l, 2, 0), y = real(l, 3, 0)](GuiGraphics& g) { g.translate(x, y); });
}
int scale(lua_State* l) {
    Canvas& c = canvas(l);
    const float x = real(l, 2, 1, 1e4);
    return add(l, c, [x, y = real(l, 3, x, 1e4)](GuiGraphics& g) { g.scale(x, y); });
}
int rotate(lua_State* l) {
    Canvas& c = canvas(l);
    return add(l, c, [turn = real(l, 2, 0) * 3.14159265f / 180](GuiGraphics& g) { g.rotate(turn); });
}
int clip(lua_State* l) {
    Canvas& c = canvas(l);
    const int x = whole(l, 2), y = whole(l, 3), w = whole(l, 4, 0), h = whole(l, 5, 0);
    if (c.clips >= 32) return luaL_error(l, "g:clip too deep");
    return c.clips++, add(l, c, [=](GuiGraphics& g) { g.enableScissor(x, y, x + w, y + h); });
}
int unclip(lua_State* l) {
    Canvas& c = canvas(l);
    if (!c.clips) return luaL_error(l, "g:unclip without g:clip");
    return c.clips--, add(l, c, [](GuiGraphics& g) { g.disableScissor(); });
}
int smooth(lua_State* l) { return canvas(l).smooth = true, 0; }

}  // namespace

std::uint32_t tint(lua_State* l, int index, std::uint32_t otherwise) {
    if (lua_isnoneornil(l, index)) return otherwise;
    const auto v = static_cast<std::uint32_t>(static_cast<lua_Unsigned>(luaL_checkinteger(l, index)));
    return v <= 0xffffff ? v | 0xff000000 : v;
}

void openHud(lua_State* l) {
    static const Entry kMethods[] = {{"size", safe<size>}, {"text", safe<text>}, {"width", safe<width>}, {"fill", safe<fill>}, {"gradient", safe<gradient>}, {"outline", safe<outline>},
                                     {"image", safe<image>}, {"sprite", safe<sprite>}, {"item", safe<item>}, {"push", safe<push>}, {"pop", safe<pop>}, {"move", safe<move>},
                                     {"scale", safe<scale>}, {"rotate", safe<rotate>}, {"clip", safe<clip>}, {"unclip", safe<unclip>}, {"smooth", safe<smooth>}};
    lua_newuserdatauv(l, 0, 0);  // 속이 빈 표식. 본체의 것은 Script::canvas 로만 닿는다
    luaL_newmetatable(l, kPen);
    lua_createtable(l, 0, int(std::size(kMethods)));
    for (const Entry& e : kMethods) lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
    lua_setmetatable(l, -2);
    script(l).pen = luaL_ref(l, LUA_REGISTRYINDEX);
}

// ---- 화면 ----
View::View(Running& r, const ChatPlace& place) : on(r), at(place), serial(++views) {
    if (on.keys && on.keys != &at.ui.options.keys) on.release();
    on.views.push_back(this), on.keys = &at.ui.options.keys;
    if (!on.script || on.stale) on.start();  // 첫 장면이거나 다시 읽기(F3+T) 뒤의 첫 장면
    else if (at.watch && on.script->wants(Script::World)) at.watch(true);
    for (const auto& [id, name] : on.package.keys) bound.push_back(at.ui.options.keys.find(name)), held.push_back(false);
    if (at.watch && (!bound.empty() || !on.holds.empty() || !on.taps.empty())) at.watch(false);
}
View::~View() {
    on.views.erase(std::remove(on.views.begin(), on.views.end(), this), on.views.end());
    KeyBinds* next = on.view() ? &on.view()->at.ui.options.keys : nullptr;
    if (on.keys != next) on.release(), on.keys = next;
}

std::string View::texture(Picture& p) {
    if (p.shown != serial) p.shown = -serial;  // 이번 hud 에서 마저 고친 뒤 올린다
    return "equilient:addon/" + std::string(on.package.addon.id) + "/picture/" + std::to_string(p.number);
}
void View::upload(Picture& p) {
    Image image;
    image.width = p.width, image.height = p.height, image.rgba.assign(p.pixels(), p.pixels() + std::size_t(p.width) * std::size_t(p.height) * 4);
    if (at.texture) at.texture("equilient:addon/" + std::string(on.package.addon.id) + "/picture/" + std::to_string(p.number), image);
    p.shown = serial, p.tick = on.ticks, p.dirty = false;
}

std::string View::texture(const std::string& file) {
    if (file.rfind("textures/", 0) != 0) return file;  // 게임과 자원 팩의 것은 이름 그대로 ("minecraft:textures/...")
    if (const auto had = uploaded.find(file); had != uploaded.end()) return had->second;
    const std::string png = on.script->file(file, kAssetBytes);
    const auto big = [&](std::size_t i) { return std::uint64_t(std::uint8_t(png[i])) << 24 | std::uint64_t(std::uint8_t(png[i + 1])) << 16 | std::uint64_t(std::uint8_t(png[i + 2])) << 8 | std::uint8_t(png[i + 3]); };
    const bool head = png.size() >= 24 && png.compare(12, 4, "IHDR") == 0;  // 아이폰의 PNG 는 IHDR 앞에 다른 조각(CgBI)을 둔다. 그러면 아래에서 읽는 크기는 진짜가 아니다
    const std::uint64_t w = head ? big(16) : 0, h = head ? big(20) : 0;  // 풀기 전에 머리(IHDR)에서 크기를 본다
    if (!w || !h || w > 2048 || h > 2048 || pixels + w * h > (16u << 20)) throw std::runtime_error("the picture '" + file + "' is too large (2048 x 2048 at most, 16 million pixels for all pictures) or not a PNG");
    const auto decoded = Image::decode(png.data(), png.size());
    if (!decoded) throw std::runtime_error("the picture '" + file + "' is not a PNG");
    const std::string id = "equilient:addon/" + std::string(on.package.addon.id) + "/" + std::to_string(on.generation) + "/" + file;
    if (at.texture) at.texture(id, *decoded);
    pixels += w * h;
    return uploaded.emplace(file, id).first->second;
}

void View::key(Script* s, const std::string& id, bool pressed) {
    if (!s || !s->wants(Script::Key)) return;
    s->inKey = true;
    s->fire(Script::Key, [&](lua_State* l) { return lua_pushlstring(l, id.data(), id.size()), lua_pushboolean(l, pressed), 2; });
    s->inKey = false;
}
bool View::keys(Options& options, Hud&) {  // 틱마다, 화면이 떠 있지 않을 때. 누름과 뗌을 차례대로 알린다. 한 틱 안에 눌렀다 뗀 것도
    while (!on.taps.empty()) {  // Play::tick 이 움직임을 읽은 뒤다
        const int i = *on.taps.begin();
        if (on.holds.count(i)) on.taps.erase(i);
        else on.lift(i);
    }
    if (at.ui.now && at.ui.now()) return false;
    for (std::size_t i = 0; i < bound.size(); i++) {
        const std::string& id = on.package.keys[i].first;
        bool now = held[i];
        for (int taps = 0; options.keys.consumeClick(bound[i]); taps++) {
            if (taps >= 4) continue;  // 남은 것은 비우기만 한다
            if (now) key(on.script.get(), id, false);
            key(on.script.get(), id, now = true);
        }
        if (now != options.keys.isDown(bound[i])) key(on.script.get(), id, now = !now);
        held[i] = now;
    }
    return false;
}
void View::spare(int scancode, bool pressed) {
    if (!scancode) {
        on.release();
        std::fill(held.begin(), held.end(), false);
        return;
    }
    const auto* screen = at.ui.now ? at.ui.now() : nullptr;
    if (!screen || !screen->slotItem(0) || screen->textArea()) return;
    const KeyBinds& all = at.ui.options.keys;
    for (std::size_t i = 0; i < bound.size(); i++)
        if (bound[i] >= 0 && all[bound[i]].key == scancode && held[i] != pressed) {
            held[i] = pressed;
            key(on.script.get(), on.package.keys[i].first, pressed);
        }
}
bool View::down(const std::string& id, bool& known) const {
    for (std::size_t i = 0; i < bound.size(); i++)
        if (on.package.keys[i].first == id) {
            known = true;
            if (const auto* screen = at.ui.now ? at.ui.now() : nullptr) return screen->slotItem(0) && !screen->textArea() && held[i];
            return (at.ui.now || !on.screen) && (held[i] || at.ui.options.keys.isDown(bound[i]));
        }
    return known = false;
}

bool View::frame(int, bool) {
    bool changed = false;
    if (const auto now = Clock::now(); ++frames && now - counted >= std::chrono::seconds(1)) fps = int(frames / std::chrono::duration<double>(now - counted).count() + 0.5), frames = 0, counted = now;
    if (!on.shows.empty() && at.feed) {  // Lua 가 시킨 채팅, 제목, 액션바
        for (const auto& show : std::exchange(on.shows, {})) show(at.feed->hud);
        changed = true;
    }
    Script* s = on.script.get();
    if (s && s->unsaved) flush(*s, false);  // 미뤄 둔 save
    if (s && s->wants(Script::Draw) && std::exchange(on.due, false)) redo = changed = true;  // 틱이 지났다. HUD 를 다시 그리게 한다
    return changed;
}

ChatGuest::Tail View::said(const Said& m, bool fresh, int, std::int64_t) {
    Script* s = on.script.get();
    if (!fresh || m.local || !s || !s->wants(Script::Chat)) return {};  // 애드온이 적은 말은 알리지 않는다. 스스로를 부르며 돌지 않게
    const std::string text = plain(m.text, &m.language);
    s->fire(Script::Chat, [&](lua_State* l) { return lua_pushlstring(l, text.data(), text.size()), 1; });
    return {};
}

void View::record(Script& s, GuiGraphics& g) {
    drawn.clear(), width = g.width(), height = g.height();
    Canvas page{*this, g, drawn};
    s.canvas = &page;
    const auto& handlers = s.handlers[Script::Draw];
    const auto since = Clock::now();
    for (std::size_t i = 0; i < handlers.size() && !s.off; i++) {
        const std::size_t from = drawn.size();
        page.pushes = page.clips = 0;
        drawn.push_back([](GuiGraphics& to) { to.push(); });  // 옮기고 돌린 것이 다음 것에 남지 않게
        if (s.call([&](lua_State* l) { lua_rawgeti(l, LUA_REGISTRYINDEX, handlers[i]), lua_rawgeti(l, LUA_REGISTRYINDEX, s.pen), lua_call(l, 1, 0); }, Script::left(since))) page.close();
        else drawn.erase(drawn.begin() + std::ptrdiff_t(from), drawn.end());  // 그리다 만 것은 버린다
    }
    s.canvas = nullptr, smooth = page.smooth;
}

void View::draw(GuiGraphics& g, const HudInput& in) {
    Script* s = on.script.get();
    if (!s || !s->wants(Script::Draw)) return drawn.clear();
    if (std::exchange(redo, false) || smooth || g.width() != width || g.height() != height) record(*s, g);
    for (Picture* p : s->pictures) if (p->shown == -serial || (p->shown == serial && p->dirty && p->tick != on.ticks)) upload(*p);
    for (auto& one : drawn) {
        try {
            one(g);
        } catch (const std::exception& e) {  // 없는 그림이나 아이템. 이번 틱에는 그것만 빼고 그린다
            on.log(e.what()), one = [](GuiGraphics&) {};
        }
    }
    if (smooth) in.moving();
}

}  // namespace mc::addons::lua
