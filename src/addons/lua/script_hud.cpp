// 장면에 붙은 동안 (View) 과 hud 에 넘기는 g. g 가 부른 것은 적어 두었다가 (Canvas) 다음 틱까지 그대로 다시 그린다. 그래서 달라진 것이 없는 프레임에는 Lua 가 돌지 않는다
#include "script.h"

#include "../../hud_feed.h"
#include "../../image.h"
#include "../../item_codec.h"
#include "../../screen.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace mc::addons::lua {

struct Canvas {  // hud 를 다루는 동안에만 있다
    View& view;
    GuiGraphics& g;
    Drawing& out;
    DrawingBudget& budget;
    int pushes = 0, clips = 0;  // 닫지 않은 것
    unsigned inverts = 0;       // g:invert. 맨 아래 비트가 지금 것이고 g:push 가 한 칸씩 민다
    bool inverted() const { return inverts & 1; }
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
    if (!script(l).canvas) luaL_error(l, "g works only inside a drawing callback");
    return *script(l).canvas;
}
int add(lua_State* l, Canvas& c, std::function<void(GuiGraphics&)> draw) {
    if (c.budget.calls >= c.budget.maxCalls || c.out.size() >= kDraws) return luaL_error(l, "too many drawing calls in one frame");
    ++c.budget.calls;
    return c.out.push_back(std::move(draw)), 0;
}
GuiGraphics::Color color(lua_State* l, int index, GuiGraphics::Color otherwise = 0xffffffff) { return tint(l, index, otherwise); }
GuiGraphics::Color ink(lua_State* l, int index, bool inverted) {  // 뒤집는 파이프라인은 투명도를 보지 않고 색만 섞는다. 그래서 비치는 만큼 색을 줄인다
    const auto v = color(l, index);
    if (!inverted) return v;
    GuiGraphics::Color out = 0xff000000;
    for (int i : {0, 8, 16}) out |= (v >> i & 255) * (v >> 24) / 255 << i;
    return out;
}
const char* flat(bool inverted) { return inverted ? "gui_invert" : "gui"; }
const char* textured(bool inverted) { return inverted ? "crosshair" : "gui_textured"; }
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
std::size_t retained(const Component& c) {
    std::size_t n = sizeof c + c.text.size();
    for (const auto& part : c.extra) n += retained(part);
    for (const auto& part : c.with) n += retained(part);
    return n;
}
void retain(lua_State* l, Canvas& c, std::size_t size) {
    auto& b = c.budget;
    if ((b.retained += size) > (script(l).drawingItem ? 256u << 10 : 16u << 20)) luaL_error(l, "drawing too large");
}
int text(lua_State* l) {
    Canvas& c = canvas(l);
    std::size_t size = 0;
    const Component line = styled(l, 2, 1024, &size);
    if (c.budget.letters + size > c.budget.maxLetters) return luaL_error(l, "too much text in one frame");
    c.budget.letters += size;
    retain(l, c, retained(line) + size);
    const int x = whole(l, 3), y = whole(l, 4);
    const GuiGraphics::Color tint = color(l, 5);
    const bool shadow = lua_isnoneornil(l, 6) || lua_toboolean(l, 6);
    lua_pushinteger(l, measure(c.g, line));
    return add(l, c, [=](GuiGraphics& g) { g.text(line, x, y, tint, shadow); }), 1;
}
int width(lua_State* l) { return lua_pushinteger(l, measure(canvas(l).g, styled(l, 2, 1024))), 1; }
int fill(lua_State* l) {
    Canvas& c = canvas(l);
    const int x = whole(l, 2), y = whole(l, 3), w = whole(l, 4), h = whole(l, 5);
    return add(l, c, [=, on = c.inverted(), tint = ink(l, 6, c.inverted())](GuiGraphics& g) { g.fill(x, y, x + w, y + h, tint, flat(on)); });
}
int gradient(lua_State* l) {
    Canvas& c = canvas(l);
    const int x = whole(l, 2), y = whole(l, 3), w = whole(l, 4), h = whole(l, 5);
    return add(l, c, [=, on = c.inverted(), top = ink(l, 6, c.inverted()), bottom = ink(l, 7, c.inverted())](GuiGraphics& g) { g.fillGradient(x, y, x + w, y + h, top, bottom, flat(on)); });
}
int outline(lua_State* l) {
    Canvas& c = canvas(l);
    const int x = whole(l, 2), y = whole(l, 3), w = whole(l, 4), h = whole(l, 5);
    return add(l, c, [=, on = c.inverted(), tint = ink(l, 6, c.inverted())](GuiGraphics& g) { g.outline(x, y, w, h, tint, flat(on)); });
}
int image(lua_State* l) {
    Canvas& c = canvas(l);
    const std::string id = drawable(l, 2);
    if (id.empty()) return 0;
    const int x = whole(l, 3), y = whole(l, 4), w = whole(l, 5), h = whole(l, 6);
    const float u0 = real(l, 7, 0, 64), v0 = real(l, 8, 0, 64), u1 = real(l, 9, 1, 64), v1 = real(l, 10, 1, 64);
    return add(l, c, [=, on = c.inverted()](GuiGraphics& g) { g.blit(id, x, y, x + w, y + h, u0, u1, v0, v1, 0xffffffff, textured(on)); });
}
int sprite(lua_State* l) {
    Canvas& c = canvas(l);
    const std::string id = resource(l, 2);
    const int x = whole(l, 3), y = whole(l, 4), w = whole(l, 5), h = whole(l, 6);
    // 이어 붙이는 sprite 는 조각마다 네모를 만든다 (gui.cpp). 백만 x 백만이면 끝나지 않는다
    const std::uint64_t area = std::uint64_t(std::abs(w)) * std::uint64_t(std::abs(h));
    if (c.budget.tiled + area > (32u << 20)) return luaL_error(l, "too much sprite area in one frame");
    c.budget.tiled += area;
    return add(l, c, [=, on = c.inverted()](GuiGraphics& g) { g.sprite(id, x, y, w, h, 0xffffffff, textured(on)); });
}
int item(lua_State* l) {
    Canvas& c = canvas(l);
    auto stack = lua_istable(l, 2) ? stackAt(l, 2) : newItemStack(resource(l, 2));
    retain(l, c, stackBytes(stack));
    const int x = whole(l, 3), y = whole(l, 4);
    const bool more = lua_toboolean(l, 5);
    return add(l, c, [=](GuiGraphics& g) {
        g.item(stack, x, y);
        if (more) g.itemDecorations(stack, x, y);
    });
}
int face(lua_State* l) {
    Canvas& c = canvas(l);
    luaL_checktype(l, 2, LUA_TSTRING);
    const auto who = str(l, 2, 64);
    if (who.empty()) return luaL_argerror(l, 2, "expected a name or uuid");
    const int x = integer(l, 3, -1000000, 1000000), y = integer(l, 4, -1000000, 1000000), side = integer(l, 5, 1, 4096);
    auto* feed = c.view.at.feed;
    if (!feed || !c.view.on.joined) return 0;
    HudInput::Player p;
    const auto* one = listed(c.view.at.ui.game, who);
    if (one) p.uuid = one->first;
    return add(l, c, [=, known = one != nullptr](GuiGraphics& g) {
        if (known && feed->head) feed->head(g, p, x, y, side, 0xffffffff);
        else for (float u : {.125f, .625f}) g.blit("minecraft:textures/entity/player/wide/steve.png", x, y, x+side, y+side, u, u+.125f, .125f, .25f);
    });
}
int push(lua_State* l) {
    Canvas& c = canvas(l);
    if (c.pushes >= 8) return luaL_error(l, "g:push too deep");  // GuiGraphics 는 15 겹까지다. HUD 가 이미 쓴 것과 우리가 넣은 하나를 빼고
    c.inverts = c.inverts << 1 | (c.inverts & 1);
    return add(l, c, [](GuiGraphics& g) { g.push(); }), ++c.pushes, 0;
}
int pop(lua_State* l) {
    Canvas& c = canvas(l);
    if (!c.pushes) return luaL_error(l, "g:pop without g:push");
    c.inverts >>= 1;
    return add(l, c, [](GuiGraphics& g) { g.pop(); }), --c.pushes, 0;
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
    return add(l, c, [=](GuiGraphics& g) { g.enableScissor(x, y, x + w, y + h); }), ++c.clips, 0;
}
int unclip(lua_State* l) {
    Canvas& c = canvas(l);
    if (!c.clips) return luaL_error(l, "g:unclip without g:clip");
    return add(l, c, [](GuiGraphics& g) { g.disableScissor(); }), --c.clips, 0;
}
int opacity(lua_State* l) {
    Canvas& c = canvas(l);
    return add(l, c, [amount = float(range(l, 2, 0, 1))](GuiGraphics& g) { g.opacity(amount); });
}
int invert(lua_State* l) {
    Canvas& c = canvas(l);
    luaL_checktype(l, 2, LUA_TBOOLEAN);
    return c.inverts = (c.inverts & ~1u) | unsigned(lua_toboolean(l, 2)), 0;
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
                                     {"scale", safe<scale>}, {"rotate", safe<rotate>}, {"opacity", safe<opacity>}, {"invert", safe<invert>}, {"clip", safe<clip>}, {"unclip", safe<unclip>}, {"smooth", safe<smooth>}, {"face", safe<face>}};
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
    on.refresh(false), on.commands();
}
View::~View() {
    if (on.views.size() == 1 && on.script && !on.joined) on.script->stop(false);
    on.views.erase(std::remove(on.views.begin(), on.views.end(), this), on.views.end());
    if (!at.ui.extraCommands.empty()) clearCommands(at.ui);
    on.hooks(), on.commands();
    if (at.feed && at.feed->hud.custom) on.updateHud(at.feed->hud);
    KeyBinds* next = on.view() ? &on.view()->at.ui.options.keys : nullptr;
    if (on.keys != next) on.release(), on.keys = next;
}

std::string View::texture(Picture& p) {
    if (p.shown != serial) p.shown = -serial;  // 이번 hud 에서 마저 고친 뒤 올린다
    return "equilient:addon/" + std::string(on.package.addon.id) + "/picture/" + std::to_string(p.number);
}
std::string drawable(lua_State* l, int index) {
    View& v = *script(l).owner.view();
    if (std::string name; scene(l, index, name)) return name;
    Picture* const made = picture(l, index);
    return made ? v.texture(*made) : v.texture(script(l), resource(l, index));
}
void View::uploads(Script& s) {
    for (Picture* p : s.pictures) if (p->shown == -serial || (p->shown == serial && p->dirty && p->tick != on.ticks)) upload(*p);
}
void View::upload(Picture& p) {
    Image image;
    image.width = p.width, image.height = p.height, image.rgba.assign(p.pixels(), p.pixels() + std::size_t(p.width) * std::size_t(p.height) * 4);
    if (at.texture) at.texture("equilient:addon/" + std::string(on.package.addon.id) + "/picture/" + std::to_string(p.number), image);
    p.shown = serial, p.tick = on.ticks, p.dirty = false;
}

std::string View::texture(const Script& s, const std::string& file) {
    if (file.rfind("textures/", 0) != 0 && file.rfind("pictures/", 0) != 0) return file;  // 게임과 자원 팩의 것은 이름 그대로 ("minecraft:textures/...")
    if (const auto had = uploaded.find(file); had != uploaded.end()) return had->second;
    const std::string png = s.file(file, kAssetBytes);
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
void View::idle() {
    on.ticks++, on.actions = 0;  // 고친 그림은 틱마다 한 번 올린다
    on.watchSettings();
    if (on.script) on.script->pollShots(), on.script->unsaved && flush(*on.script, false);
}
bool View::keys(Options& options, Hud&) {  // 틱마다, 화면이 떠 있지 않을 때. 누름과 뗌을 차례대로 알린다. 한 틱 안에 눌렀다 뗀 것도
    while (!on.taps.empty()) {  // Play::tick 이 움직임을 읽은 뒤다
        const int i = *on.taps.begin();
        if (on.holds.count(i)) on.taps.erase(i);
        else on.lift(i);
    }
    if (at.ui.now && at.ui.now()) return false;
    for (const bool lifts : {false, true}) for (std::size_t i = 0; i < bound.size(); i++) {  // 뗌은 모두의 누름 다음에. M 을 누른 채 L 을 치고 한 틱 안에 다 떼어도 L 이 M 과 함께 눌린 것으로 간다
        const auto tell = [&](bool down) { held[i] = down, key(on.script.get(), on.package.keys[i].first, down); };  // 톡 눌렀다 뗀 것도 부르는 동안의 key.down 이 사건과 같다
        for (int taps = 0; !lifts && options.keys.consumeClick(bound[i]); taps++) {
            if (taps >= 4) continue;  // 남은 것은 비우기만 한다
            if (held[i]) tell(false);
            tell(true);
        }
        if (const bool down = options.keys.isPressed(bound[i]); held[i] != down && down != lifts) tell(down);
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
    if (pressed && (!screen || !screen->hearsKeys() || screen->textArea() || (screen->ownKeys() && !mine(on.script.get(), screen)))) return;  // 제 화면을 연 애드온만 듣는다
    const KeyBinds& all = at.ui.options.keys;
    for (std::size_t i = 0; i < bound.size(); i++)
        if (bound[i] >= 0 && all[bound[i]].key == scancode && held[i] != pressed) {
            held[i] = pressed;
            key(on.script.get(), on.package.keys[i].first, pressed);
        }
}
int View::binding(const std::string& id) const {
    for (const auto& entry : on.package.keys)
        if (entry.first == id) return at.ui.options.keys.find(entry.second);
    return -1;
}
void View::rebind(int index, int value) {
    auto& keys = at.ui.options.keys;
    if (keys[index].key == value) return;
    keys.bind(index, value);
    for (std::size_t i = 0; i < bound.size(); ++i) if (bound[i] == index) held[i] = false;
    if (at.ui.saveControls) at.ui.saveControls();
}
bool View::down(const std::string& id, bool& known) const {
    for (std::size_t i = 0; i < bound.size(); i++)
        if (on.package.keys[i].first == id) {
            known = true;
            if (const auto* screen = at.ui.now ? at.ui.now() : nullptr) return screen->hearsKeys() && !screen->textArea() && held[i];
            return (at.ui.now || !on.screen) && (held[i] || at.ui.options.keys.isPressed(bound[i]));
        }
    return known = false;
}

bool View::frame(int scale, bool seen) {
    if (at.feed && std::exchange(at.feed->hud.outdated, false)) on.updateHud(at.feed->hud);
    const bool played = on.film && film(scale, seen);
    bool changed = std::exchange(invalidated, false) || played;
    if (partsBudget) partsBudget.reset();
    if (changed && !replacements.empty()) {
        auto* parts = at.feed ? at.feed->hud.custom.get() : nullptr;
        for (auto i = replacements.begin(); i != replacements.end();) {
            const auto* e = parts && i->first < HudParts::Rows ? &parts->entries[std::size_t(i->first % HudParts::Count)] : nullptr;
            if (!parts || !on.changes.drawer(i->first) || (e && e->hidden) || (i->first < HudParts::Count && e->replacement != this)) i = replacements.erase(i);
            else ++i;
        }
    }
    if (const auto now = Clock::now(); ++frames && now - counted >= std::chrono::seconds(1)) fps = int(frames / std::chrono::duration<double>(now - counted).count() + 0.5), frames = 0, counted = now;
    if (!on.shows.empty() && at.feed) {  // Lua 가 시킨 채팅, 제목, 액션바
        Controls::Action internal;
        for (auto& show : std::exchange(on.shows, {})) {
            if (auto* line = std::get_if<Hud::ChatLine>(&show)) {
                ChatInfo info{"local"};
                info.serial = line->serial;
                at.feed->hud.addChat(std::move(line->text), {}, 0, Hud::ChatSource::Client, &info);
                for (const auto& [who, opacity] : line->shades) at.feed->hud.shadeChat(line->serial, who, opacity);
            } else std::get<1>(show)(at.feed->hud);
        }
        changed = true;
    }
    Script* s = on.script.get();
    if (s && s->unsaved) flush(*s, false);  // 미뤄 둔 save
    if (s && (s->wants(Script::Draw) || !replacements.empty()) && std::exchange(on.due, false)) redo = changed = true;
    return changed;
}

std::string uuidText(const Uuid& id) {
    static constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out += '-';
        out += hex[id[i] >> 4], out += hex[id[i] & 15];
    }
    return out;
}
std::optional<Uuid> uuidFrom(const std::string& text) {
    Uuid id{};
    if (text.size() != 36) return {};
    const char* hex = text.data();
    for (int i = 0; i < 16; ++i, hex += 2) {
        if ((i == 4 || i == 6 || i == 8 || i == 10) && *hex++ != '-') return {};
        if (std::from_chars(hex, hex + 2, id[i], 16).ptr != hex + 2) return {};
    }
    return id;
}
const std::pair<const Uuid, packet::PlayerInfo>* listed(const Game& game, const std::string& who) {
    if (const auto id = uuidFrom(who)) {
        const auto it = game.players.find(*id);
        return it == game.players.end() ? nullptr : &*it;
    }
    for (const auto& one : game.players) if (who == one.second.profile.string("name")) return &one;
    return nullptr;
}
ChatGuest::Tail View::said(const Said&, bool, int, std::int64_t) { return {}; }

void pushChat(lua_State* l, const Component& what, const ChatInfo& info, const std::string& sender, const Language* language, bool line) {
    static const Language none;
    const auto text = plain(what, language ? language : &none);
    lua_pushlstring(l, text.data(), text.size()), lua_createtable(l, 0, 5);
    lua_pushstring(l, info.kind), lua_setfield(l, -2, "kind");
    if (!sender.empty()) lua_pushlstring(l, sender.data(), sender.size()), lua_setfield(l, -2, "sender");
    if (info.uuid) lua_pushstring(l, uuidText(*info.uuid).c_str()), lua_setfield(l, -2, "uuid");
    if (!line) {
        if (info.trust) lua_pushstring(l, info.trust), lua_setfield(l, -2, "trust");
        lua_pushboolean(l, info.overlay), lua_setfield(l, -2, "overlay");
        if (info.serial && !info.overlay) pushLine(l, info.serial), lua_setfield(l, -2, "line");
    }
    parts(l, what, language), lua_setfield(l, -2, "parts");
}

void View::filter(const Component& line, const ChatInfo& info, ChatEdit& edit) {
    Script* s = on.script.get();
    if (!s || !s->wants(Script::Chat)) return;
    const auto since = Script::now();
    const auto& list = s->handlers[Script::Chat];
    std::string sender;
    if (info.uuid) {
        const auto it = at.ui.game.players.find(*info.uuid);
        if (it != at.ui.game.players.end()) sender = it->second.profile.string("name");
    }
    if (sender.empty() && info.sender) sender = plain(*info.sender, at.ui.language);
    for (std::size_t i = 0, n = list.size(); i < n && !s->off; ++i) {
        std::optional<Component> prefix, suffix, replacement, piece;
        std::optional<float> opacity;
        std::size_t place = 0;
        std::size_t bytes = edit.bytes;
        bool hide = false;
        const auto display = edit.display;
        const auto shades = edit.shades;
        const bool removed = edit.removed;
        Script::Incoming incoming{line, info, sender, edit};
        s->incoming = &incoming;
        const bool ok = s->call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, list[i]);
            pushChat(l, edit.replacement ? *edit.replacement : line, info, sender, at.ui.language);
            lua_call(l, 2, 1);
            if (lua_isboolean(l, -1) && !lua_toboolean(l, -1)) hide = true;
            if (!lua_istable(l, -1)) return;
            auto field = [&](const char* name, std::size_t limit) -> std::optional<Component> {
                if (!option(l, -1, name)) return {};
                std::size_t size = 0;
                auto value = styled(l, -1, limit, &size);
                bytes += size;
                lua_pop(l, 1);
                return value;
            };
            prefix = field("before", 1024), suffix = field("after", 1024), replacement = field("text", 4096);
            if (option(l, -1, "insert")) {
                luaL_checktype(l, -1, LUA_TTABLE);
                if (replacement) luaL_error(l, "insert: not together with text");
                if (!option(l, -1, "at")) luaL_error(l, "insert: missing at");
                const std::string heard = plain(edit.replacement ? *edit.replacement : line, at.ui.language);
                place = std::size_t(integer(l, -1, 1, int(heard.size()) + 1)) - 1, lua_pop(l, 1);
                if (place < heard.size() && (heard[place] & 0xc0) == 0x80) luaL_error(l, "insert: at is inside a character");
                if (!(piece = field("text", 1024))) luaL_error(l, "insert: missing text");
                lua_pop(l, 1);
            }
            if (option(l, -1, "opacity")) opacity = float(range(l, -1, 0, 1)), lua_pop(l, 1);
            if (bytes > 8192) luaL_error(l, "chat decoration too long");
        }, Script::left(since));
        s->incoming = nullptr;
        if (!ok) { edit.display = display, edit.removed = removed, edit.shades = shades; continue; }
        edit.hide |= hide;
        if (prefix) edit.before.push_back(std::move(*prefix));
        if (suffix) edit.after.push_back(std::move(*suffix));
        if (replacement) edit.replacement = std::move(*replacement), edit.inserts.clear();
        if (piece) edit.inserts.emplace_back(place, std::move(*piece)), edit.words = at.ui.language;
        if (opacity) shade(edit.shades, &on, opacity);
        edit.bytes = bytes;
    }
}

bool View::paint(GuiGraphics& g, int fn, const std::function<int(lua_State*)>& push, DrawingBudget& budget, Drawing& out, bool& animate) {
    ScreenLock lock;
    auto& s = *on.script;
    const auto from = out.size();
    const auto since = Script::now();
    Canvas page{*this, g, out, budget};
    out.push_back([](GuiGraphics& to) { to.push(); });
    const bool ok = s.call([&](lua_State* l) {
        struct Reset { Script& s; ~Reset() { s.canvas = nullptr; } } reset{s};
        s.canvas = &page;
        lua_rawgeti(l, LUA_REGISTRYINDEX, fn), lua_rawgeti(l, LUA_REGISTRYINDEX, s.pen);
        lua_call(l, 1 + (push ? push(l) : 0), 0);
    }, Script::left(since - budget.spent));
    budget.spent += Script::now() - since;
    if (ok) page.close(), animate |= page.smooth;
    else out.resize(from);
    return ok;
}

void View::record(Script& s, GuiGraphics& g) {
    drawn.clear(), width = g.width(), height = g.height();
    DrawingBudget budget;
    smooth = false;
    const auto& handlers = s.handlers[Script::Draw];
    for (std::size_t i = 0; i < handlers.size() && !s.off; i++) paint(g, handlers[i], {}, budget, drawn, smooth);
}

void View::draw(GuiGraphics& g, const HudInput& in) {
    Script* s = on.script.get();
    if (!s || !s->wants(Script::Draw)) return drawn.clear();
    if (std::exchange(redo, false) || smooth || g.width() != width || g.height() != height) record(*s, g);
    replay(g, drawn);
    if (smooth) in.moving();
}

void View::part(int id, GuiGraphics& g, const HudInput& in, const GuiRect& box) {
    if (!on.script || on.script->off) return;
    auto& cache = replacements[id];
    const auto* wanted = on.changes.drawer(id);
    if (!wanted) return replay(g, cache.drawn);  // 이번 프레임을 그리는 동안 물렸다. 다음 프레임부터 없다
    const auto [fn, order] = *wanted;
    if (!partsBudget) partsBudget.emplace();
    auto& budget = *partsBudget;
    if (cache.tick != on.ticks || cache.smooth || cache.order != order || cache.generation != on.generation ||
        cache.width != g.width() || cache.height != g.height() || !(cache.box == box)) {
        cache.tick = on.ticks, cache.order = order, cache.generation = on.generation;
        cache.width = g.width(), cache.height = g.height(), cache.box = box;
        cache.smooth = false, cache.drawn.clear();
        const auto before = budget;
        paint(g, fn, [&](lua_State* l) {
            for (int n : {box.x, box.y, box.w, box.h}) lua_pushinteger(l, n);
            return 4;
        }, budget, cache.drawn, cache.smooth);
        cache.calls = budget.calls - before.calls;
        cache.letters = budget.letters - before.letters, cache.tiled = budget.tiled - before.tiled, cache.retained = budget.retained - before.retained;
    } else {
        if (budget.calls + cache.calls > kDraws || budget.letters + cache.letters > 65536 || budget.tiled + cache.tiled > (32u << 20) || budget.retained + cache.retained > (16u << 20)) return;
        budget.calls += cache.calls, budget.letters += cache.letters, budget.tiled += cache.tiled, budget.retained += cache.retained;
    }
    replay(g, cache.drawn);
    if (cache.smooth) in.moving();
}

void View::replay(GuiGraphics& g, Drawing& commands) {
    auto* s = on.script.get();
    if (!s || s->off) return;
    uploads(*s);
    for (auto& one : commands) {
        try {
            one(g);
        } catch (const std::exception& e) {  // 없는 그림이나 아이템. 이번 틱에는 그것만 빼고 그린다
            on.log(e.what()), one = [](GuiGraphics&) {};
        }
    }
}

}  // namespace mc::addons::lua
