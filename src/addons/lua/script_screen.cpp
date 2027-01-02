#include "script.h"

#include "../../menu_screens.h"
#include "../../widgets.h"

#include <cmath>
#include <new>

namespace mc::addons::lua {
namespace {
constexpr const char *kPage = "equilient.screen", *kWidget = "equilient.widget", *kPiece = "equilient.piece";
constexpr int kWidgets = 2048, kRows = 1000000;
enum Kind { Press, Field, Toggle, Choice, Slide, List, Multi, Bind };
enum Event { Layout, Draw, Over, Click, Release, Drag, Scroll, Key, Close, Count };
struct Handle { std::uint64_t serial; unsigned layout; int index; };
struct Piece { std::uint64_t page, widget; };  // 게임의 위젯. 주소가 아니라 번호로 가리켜, 화면이 위젯을 새로 만들어도 낡은 곳을 읽지 않는다

std::string words(lua_State* l, const char* name, std::size_t limit = 1024) {
    if (!option(l, 2, name)) return {};
    luaL_checktype(l, -1, LUA_TSTRING);
    auto text = str(l, -1, limit);
    lua_pop(l, 1);
    return text;
}
Component caption(lua_State* l, const char* name, std::size_t& bytes, int limit = 1024) {
    if (!option(l, 2, name)) return {};
    std::size_t n;
    auto out = styled(l, -1, limit, &n);
    bytes += n;
    lua_pop(l, 1);
    return out;
}
bool flag(lua_State* l, const char* name, bool value) {
    if (!option(l, 2, name)) return value;
    luaL_checktype(l, -1, LUA_TBOOLEAN);
    value = lua_toboolean(l, -1) != 0;
    lua_pop(l, 1);
    return value;
}
int number(lua_State* l, const char* name, int lo, int hi, int value) {
    if (!option(l, 2, name)) return value;
    const int n = integer(l, -1, lo, hi);
    return lua_pop(l, 1), n;
}
double real(lua_State* l, const char* name, double lo, double hi, double value) {
    if (!option(l, 2, name)) return value;
    const auto n = range(l, -1, lo, hi);
    return lua_pop(l, 1), n;
}
int callback(lua_State* l, int table, const char* name) {
    if (!option(l, table, name)) return LUA_NOREF;
    luaL_checktype(l, -1, LUA_TFUNCTION);
    return luaL_ref(l, LUA_REGISTRYINDEX);
}
void handle(lua_State* l, const char* type, std::uint64_t serial, unsigned layout = 0, int index = -1) {
    new (lua_newuserdatauv(l, sizeof(Handle), 0)) Handle{serial, layout, index};
    luaL_setmetatable(l, type);
}
struct Rows final : SelectionList {
    using SelectionList::SelectionList;
    bool pressed(const MousePress& e) override {
        if (e.button == 1) return SelectionList::pressed(e);
        const int i = rowAt(e.x, e.y);
        if (!enabled() || i < 0) return false;
        if (!onClick || onClick(i, e)) select(i);
        return true;
    }
};
struct Steps final : Slider {
    using Slider::Slider;
    double low = 0, high = 1, step = 1, current = 0;
    Component label, unit;
    std::vector<Component> names;  // 있으면 수 대신 이 글을 보인다
    void set(double v) {
        current = std::clamp(low + std::round((v - low) / step) * step, low, high);
        value = (current - low) / (high - low);
        char digits[48];
        std::snprintf(digits, sizeof digits, "%.8g", current);
        message = label;
        if (!names.empty()) {
            if (!label.text.empty() || !label.extra.empty()) message.extra.push_back(Component::literal(": "));
            return message.extra.push_back(names[std::size_t(current) - 1]);
        }
        message.extra.push_back(Component::literal((label.text.empty() && label.extra.empty() ? std::string{} : ": ") + digits));
        message.extra.push_back(unit);
    }
    bool key(const KeyPress& e) override {
        if (!adjusting || (e.key != 79 && e.key != 80)) return Slider::key(e);
        onChange(std::clamp(value + (e.key == 79 ? step : -step) / (high - low), 0., 1.));
        return true;
    }
};
struct IconButton final : Button {  // 아이템의 그림이 있는 단추. 자리는 바닐라의 SpriteIconButton 처럼: 글이 있으면 오른쪽, 없으면 가운데
    using Button::Button;
    std::optional<ItemStack> icon;
    void render(GuiGraphics& g, int x, int y, float partial) override {
        if (!icon) return Button::render(g, x, y, partial);
        Component label = std::exchange(message, {});
        Button::render(g, x, y, partial);
        message = std::move(label);
        const bool alone = message.text.empty() && message.extra.empty();
        if (!alone && box.w > 24) widgets::scrollingText(g, message, {box.x, box.y, box.w - 18, box.h}, active ? 0xffffffff : 0xffa0a0a0, now());
        const bool small = box.w < 18 || box.h < 16;
        if (small) g.enableScissor(box.x, box.y, box.right(), box.bottom());
        g.item(*icon, alone ? box.x + box.w / 2 - 8 : box.right() - 18, box.y + box.h / 2 - 8);
        if (small) g.disableScissor();
    }
};
struct Binding final : Button {
    int index, callback = LUA_NOREF;
    bool selecting = false;
    unsigned revision = 0;
    std::optional<Component> hint;
    Binding(ScreenHost& h, GuiRect box, int i) : Button(h, box, {}), index(i) {}
    void refresh(bool waiting) {
        selecting = waiting;
        revision = host.options.keys.revision;
        if (host.language) showKey(index, waiting);
        if (!tooltip) tooltip = hint;
    }
    void render(GuiGraphics& g, int x, int y, float partial) override {
        if (revision != host.options.keys.revision) refresh(selecting);
        Button::render(g, x, y, partial);
    }
};

struct Child {
    Kind kind;
    Widget* widget = nullptr;
    int on = LUA_NOREF, draw = LUA_NOREF;
    std::size_t length = 0, tip = 0;
    std::uint64_t anchor = 0;  // 따라다닐 게임의 위젯. offset 은 그 왼쪽 위에서 잰 자리다
    GuiRect offset{};
};
}  // namespace

class Page final : public WidgetScreen {
public:
    Script* owner;
    bool background = true, keys = false, asked = false, quit = false, redo = false, building = false, mute = false, clicking = false;
    bool attached = false, keying = false;
    Screen* under = nullptr;     // 붙어 있는 게임 화면
    bool locked = false;         // 그 화면이 나가거나 이어 있는 데 필요하다. 게임의 위젯을 고칠 수 없다
    Binding* waiting = nullptr;
    std::vector<int> draws;
    Component title;
    int self = LUA_NOREF;
    std::array<int, Count> events;
    std::vector<Child> controls;
    std::set<int> used;
    DrawingBudget budget;
    Drawing commands;
    std::size_t bytes = 0, area = 0;
    int rows = 0;
    Page(ScreenHost& h, Script& s) : WidgetScreen(h), owner(&s) { events.fill(LUA_NOREF); }
    ~Page() override { if (owner) detach(false); }

    void clearRefs() {
        waiting = nullptr;
        for (const auto& c : controls) owner->forget(c.on), owner->forget(c.draw);
        controls.clear();
        area = bytes = 0, rows = 0;
    }
    void detach(bool notify) {
        Script& s = *owner;
        if (s.page == this) s.page = nullptr;
        if (s.layer == this) s.layer = nullptr;
        for (int ref : draws) s.forget(ref);
        clearRefs();
        owner = nullptr;
        if (notify) {
            host.lastPreedit.reset();
            s.closing = true;
            const bool key = std::exchange(s.inKey, false), click = std::exchange(s.inClick, false);
            if (events[Close] >= 0) s.call([&](lua_State* l) { lua_rawgeti(l, LUA_REGISTRYINDEX, events[Close]), lua_call(l, 0, 0); });
            s.inKey = key, s.inClick = click, s.closing = false;
        }
        s.forget(self);
        for (const int ref : events) s.forget(ref);
        if (notify && s.off && !s.processing && !s.stopping) s.stop(true);
    }
    void closed() override { if (owner) detach(true); }
    void close() override { quit = true; }
    bool guestScreen() const override { return true; }
    bool allowGlobalShortcut() const override { return false; }
    void tick() override { if (!owner || host.game.dead()) WidgetScreen::close(); }

    // 위젯을 다 쓴 뒤에만 화면을 바꾼다
    template<class F> bool dispatch(F&& body) {
        if (!owner || quit) return true;
        Script& s = *owner;
        const bool prior = std::exchange(s.processing, true);
        body();
        s.processing = prior;
        if (!prior) s.settle(), s.finish();
        return true;
    }
    Widget* piece(std::uint64_t which) const {
        if (under && owner) for (Widget* w : under->widgets()) if (w->serial == which) return w;
        return nullptr;
    }
    std::optional<GuiRect> follow(Child& c) {  // 게임의 위젯을 따라 자리를 옮기고, 보이는 테두리를 준다
        if (!c.anchor) return {};
        const Widget* to = piece(c.anchor);
        Widget& w = *c.widget;
        std::optional<GuiRect> clip;
        if (to) {
            w.box = {to->box.x + c.offset.x, to->box.y + c.offset.y, c.offset.w, c.offset.h};
            if (c.kind == List) static_cast<Rows&>(w).scrollbarX = w.box.right() - 6;
            clip = under->clip(*to);
        }
        w.hidden = !to || !to->visible || (clip && (w.box.right() <= clip->x || w.box.x >= clip->right() || w.box.bottom() <= clip->y || w.box.y >= clip->bottom()));
        if (w.hidden && w.focused) setFocus(nullptr);  // 굴려서 보이지 않는 칸에 글이나 키가 들어가지 않게
        if (w.hidden && waiting == &w) std::exchange(waiting, nullptr)->refresh(false);
        return clip;
    }
    using Push = std::function<int(lua_State*)>;
    void invoke(int ref, const Push& push = {}) {
        if (ref < 0 || !owner || quit || mute) return;
        Script& s = *owner;
        s.inClick = !attached && clicking;
        s.gesture = clicking || keying;
        s.fromPause = attached && clicking && under && under->opensGuests();
        if (!s.call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, ref);
            lua_call(l, push ? push(l) : 0, 0);
        })) quit = !attached;
        s.inClick = s.gesture = s.fromPause = false;
    }
    void paint(GuiGraphics& g, int ref, const Push& push) {
        if (ref < 0 || !owner || quit) return;
        auto* v = owner->owner.view();
        commands.clear();
        bool smooth = false;
        if (!v || !v->paint(g, ref, push, budget, commands, smooth)) quit = !attached;
        else v->replay(g, commands);
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        dispatch([&] {
            redo = false, building = true;
            clearWidgets(), clearRefs();
            invoke(events[Layout], [&](lua_State* l) {
                lua_rawgeti(l, LUA_REGISTRYINDEX, self), lua_pushinteger(l, w), lua_pushinteger(l, h);
                return 3;
            });
            building = false;
        });
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        dispatch([&] {
            if (!host.game.environment) {  // 타이틀에서 연 것이다. 뒤에 세계가 없다
                if (background) menus::background(host, g, false);
                else if (host.panorama) host.panorama(g);
            } else if (background) {
                g.nextStratum();
                if (host.options.menuBackgroundBlurriness >= 1) g.blurBeforeThisStratum();
                g.blit("minecraft:textures/gui/inworld_menu_background.png", 0, 0, width, height, 0, float(width) / 32, 0, float(height) / 32);
            }
            g.nextStratum();
            budget = {};
            const auto mouse = [&](lua_State* l) { return lua_pushinteger(l, x), lua_pushinteger(l, y), 2; };
            paint(g, events[Draw], mouse);
            if (quit) return;
            if (!title.text.empty() || !title.extra.empty()) g.centeredText(title, width / 2, 12, 0xffffffff);
            WidgetScreen::draw(g, x, y, partial);
            if (events[Over] >= 0) g.nextStratum(), paint(g, events[Over], mouse);
        });
    }
    bool choosingKey() const override { return owner && waiting && waiting->enabled(); }
    bool inputCaptured() const override { return choosingKey() || WidgetScreen::inputCaptured(); }
    bool hearsKeys() const override { return keys && !choosingKey(); }
    void choose(int code) {
        auto& b = *std::exchange(waiting, nullptr);
        owner->owner.view()->rebind(b.index, code);
        b.refresh(false);
        invoke(b.callback, [&](lua_State* l) {
            return lua_pushstring(l, keyName(code).c_str()), 1;
        });
    }
    void mouse(Event event, const MousePress& e, double dx = 0, double dy = 0) {
        invoke(events[event], [&](lua_State* l) {
            lua_pushnumber(l, e.x), lua_pushnumber(l, e.y), lua_pushinteger(l, e.button);
            if (event == Drag) return lua_pushnumber(l, dx), lua_pushnumber(l, dy), 5;
            return 3;
        });
    }
    bool pressed(const MousePress& e) override {
        return dispatch([&] {
            Controls::Action action;
            clicking = true;
            if (choosingKey()) choose(-e.button);
            else if (!WidgetScreen::pressed(e)) mouse(Click, e);
            if (focused() && !focused()->enabled()) setFocus(nullptr);
            clicking = false;
        });
    }
    bool released(const MousePress& e) override {
        return dispatch([&] {
            if (!WidgetScreen::released(e)) mouse(Release, e);
            if (keys && focused() && !inputCaptured()) setFocus(nullptr);  // 방금 누른 단추가 다음 스페이스에 또 눌리지 않게
        });
    }
    bool dragged(const MousePress& e, double dx, double dy) override {
        return dispatch([&] { if (!WidgetScreen::dragged(e, dx, dy)) mouse(Drag, e, dx, dy); });
    }
    bool scrolled(double x, double y, double dx, double dy) override {
        return dispatch([&] {
            if (!WidgetScreen::scrolled(x, y, dx, dy)) invoke(events[Scroll], [&](lua_State* l) {
                return lua_pushnumber(l, x), lua_pushnumber(l, y), lua_pushnumber(l, dy), 3;
            });
        });
    }
    void button(const KeyPress& e, bool down) {
        invoke(events[Key], [&](lua_State* l) {
            return lua_pushstring(l, keyName(e.key).c_str()), lua_pushboolean(l, down), 2;
        });
    }
    bool key(const KeyPress& e) override {
        return dispatch([&] {
            Controls::Action action;
            keying = true;
            if (choosingKey()) {
                if (!e.repeat && e.key) choose(e.key == 41 || e.code == 27 ? 0 : e.key);
                used.insert(e.key);
            } else if (attached && e.mods.control() && e.code == 'v' && !dynamic_cast<MultiLineEditBox*>(focused())) {
                used.insert(e.key);
            } else {
                Widget* before = focused();
                if (WidgetScreen::key(e) || focused() != before || e.key == 43 || inputCaptured()) used.insert(e.key);
                else button(e, true);
            }
            keying = false;
        });
    }
    bool keyUp(const KeyPress& e) override {
        return dispatch([&] {
            keying = true;
            if (!WidgetScreen::keyUp(e) && !used.erase(e.key) && !inputCaptured()) button(e, false);
            keying = false;
        });
    }
    bool typed(std::uint32_t ch) override { return dispatch([&] { WidgetScreen::typed(ch); }); }
};

namespace {
Page& resolve(lua_State* l, const Handle& h) {
    Script& s = script(l);
    auto* page = s.page;
    if (s.layer && s.layer->serial == h.serial) page = s.layer;
    if (s.pending && s.pending->serial == h.serial) page = static_cast<Page*>(s.pending.get());
    if (!page || page->serial != h.serial || page->quit || !page->owner) luaL_error(l, "closed screen");
    return *page;
}
Page& page(lua_State* l) { return resolve(l, *static_cast<Handle*>(luaL_checkudata(l, 1, kPage))); }

void change(lua_State* l, Page& p, Child& child) {
    auto& w = *child.widget;
    const bool active = flag(l, "active", w.active), visible = flag(l, "visible", w.visible);
    if (option(l, 2, "tooltip")) {
        std::size_t size;
        auto text = styled(l, -1, 1024, &size);
        lua_pop(l, 1);
        if (p.bytes - child.tip + size > 65536) luaL_error(l, "too much widget text");
        p.bytes = p.bytes - child.tip + size, child.tip = size;
        if (!size) w.tooltip.reset();
        else w.tooltip = std::move(text);
        if (child.kind == Bind) {
            auto& b = static_cast<Binding&>(w);
            b.hint = w.tooltip, b.refresh(b.selecting);
        }
    }
    if (option(l, 2, "text")) {
        if (child.kind == Bind) luaL_error(l, "a key button shows the binding");
        std::size_t size;
        auto text = styled(l, -1, child.kind == Multi ? 65536 : child.kind == Field ? 16384 : 1024, &size);
        lua_pop(l, 1);
        if (p.bytes - child.length + size > 65536) luaL_error(l, "too much widget text");
        p.bytes = p.bytes - child.length + size, child.length = size;
        if (child.kind == Field || child.kind == Multi) {
            p.mute = true;
            static_cast<EditBox&>(w).setValue(plain(text, p.owner->owner.view()->at.ui.language));
            p.mute = false;
        } else if (child.kind == Slide) {
            auto& bar = static_cast<Steps&>(w);
            bar.label = std::move(text), bar.set(bar.current);
        } else {
            if (child.kind == Choice || child.kind == Toggle) static_cast<CycleButton&>(w).valueOnly = !size;
            w.message = std::move(text);
        }
    }
    if (child.kind == Press && option(l, 2, "icon")) {
        auto& icon = static_cast<IconButton&>(w).icon;
        if (lua_isboolean(l, -1) && !lua_toboolean(l, -1)) icon.reset();
        else icon = stackAt(l, -1);
        lua_pop(l, 1);
    }
    if (child.kind == List) {
        auto& rows = static_cast<Rows&>(w);
        const int n = number(l, "count", 0, kRows, rows.count);
        const int selected = number(l, "selected", 0, n, rows.selected >= n ? 0 : rows.selected + 1);
        const auto scroll = real(l, "scroll", 0, 2e9, rows.scroll);
        rows.setCount(n), rows.selected = selected - 1, rows.setScroll(scroll);
    } else if (child.kind == Toggle) {
        auto& b = static_cast<CycleButton&>(w);
        b.index = flag(l, "value", b.index != 0) ? 1 : 0;
    } else if (child.kind == Choice) {
        auto& b = static_cast<CycleButton&>(w);
        b.index = number(l, "value", 1, int(b.values.size()), b.index + 1) - 1;
    } else if (child.kind == Slide) {
        auto& bar = static_cast<Steps&>(w);
        bar.set(real(l, "value", bar.low, bar.high, bar.current));
    }
    w.active = active, w.visible = visible;
    if (!w.enabled() && w.focused) p.setFocus(nullptr);
    if (!w.enabled() && p.waiting == &w) std::exchange(p.waiting, nullptr)->refresh(false);
}
Child& own(lua_State* l, Page*& p) {
    auto& h = *static_cast<Handle*>(luaL_checkudata(l, 1, kWidget));
    p = &resolve(l, h);
    if (unsigned(h.index) >= p->controls.size() || unsigned(p->controls[h.index].widget->serial) != h.layout) luaL_error(l, "old widget");
    return p->controls[h.index];
}
GuiRect rectangle(lua_State* l, const GuiRect& now, int w = 1, int h = 1) {
    return {number(l, "x", -32768, 32768, now.x), number(l, "y", -32768, 32768, now.y), number(l, "w", w, 8192, now.w), number(l, "h", h, 8192, now.h)};
}
int update(lua_State* l) {
    Page* p;
    Child& c = own(l, p);
    luaL_checktype(l, 2, LUA_TTABLE);
    const bool wide = c.kind == List || c.kind == Multi;
    const GuiRect was = c.anchor ? c.offset : c.widget->box, box = rectangle(l, was, wide ? 16 : 9, c.kind == Multi ? 17 : c.kind == List ? 16 : 1);
    const auto area = p->area - std::size_t(was.w * was.h) + std::size_t(box.w * box.h);
    if (area > (32u << 20)) return luaL_error(l, "too much widget area");
    auto* const list = c.kind == List ? static_cast<Rows*>(c.widget) : nullptr;
    const int more = list ? box.h / list->rowHeight - was.h / list->rowHeight : 0;
    if (p->rows + more > 4096) return luaL_error(l, "too many visible rows");
    change(l, *p, c);
    p->area = area, p->rows += more, (c.anchor ? c.offset : c.widget->box) = box;
    if (list) list->rowWidth = box.w - 12, list->scrollbarX = box.right() - 6;
    return 0;
}
void describe(lua_State* l, Page& p, const Widget& w, const char* kind) {  // widget:get 의 표. 글자 칸의 글은 애드온의 것만 준다
    lua_createtable(l, 0, 10);
    const auto text = [&](const char* key, const std::string& value) { lua_pushlstring(l, value.data(), value.size()), lua_setfield(l, -2, key); };
    const auto whole = [&](const char* key, int value) { lua_pushinteger(l, value), lua_setfield(l, -2, key); };
    text("kind", kind), text("text", plain(w.caption(), p.owner->owner.view()->at.ui.language));
    whole("x", w.box.x), whole("y", w.box.y), whole("w", w.box.w), whole("h", w.box.h);
    lua_pushboolean(l, w.active && !w.barred), lua_setfield(l, -2, "active");
    lua_pushboolean(l, w.visible && !w.hidden), lua_setfield(l, -2, "visible");
}
int read(lua_State* l) {
    static const char* const kinds[] = {"button", "field", "toggle", "choice", "slider", "list", "textarea", "keybind"};
    Page* p;
    Child& c = own(l, p);
    p->follow(c);
    describe(l, *p, *c.widget, kinds[c.kind]);
    if (c.anchor) lua_pushinteger(l, c.offset.x), lua_setfield(l, -2, "x"), lua_pushinteger(l, c.offset.y), lua_setfield(l, -2, "y");  // set 이 받는 것과 같이
    if (c.kind == Toggle) lua_pushboolean(l, static_cast<CycleButton*>(c.widget)->index);
    else if (c.kind == Choice) lua_pushinteger(l, static_cast<CycleButton*>(c.widget)->index + 1);
    else if (c.kind == Slide) lua_pushnumber(l, static_cast<Steps*>(c.widget)->current);
    else if (c.kind == Field || c.kind == Multi) {
        const std::string& written = static_cast<EditBox*>(c.widget)->value();
        lua_pushlstring(l, written.data(), written.size()), lua_setfield(l, -2, "text");
        return 1;
    } else if (c.kind == List) {
        auto& rows = static_cast<Rows&>(*c.widget);
        lua_pushinteger(l, rows.count), lua_setfield(l, -2, "count");
        lua_pushnumber(l, rows.scroll), lua_setfield(l, -2, "scroll");
        lua_pushinteger(l, rows.selected + 1), lua_setfield(l, -2, "selected");
        return 1;
    } else return 1;
    return lua_setfield(l, -2, "value"), 1;
}

// ---- 게임의 위젯 (Screens.getWidgets) ----
std::string nameOf(const Widget& w) { return !w.scriptName.empty() ? w.scriptName : w.message.type == Component::Translate ? w.message.text : std::string(); }
const char* kindOf(const Widget& w) {
    if (dynamic_cast<const EditBox*>(&w)) return "field";
    if (dynamic_cast<const Slider*>(&w)) return "slider";
    if (dynamic_cast<const Checkbox*>(&w)) return "toggle";
    if (dynamic_cast<const CycleButton*>(&w)) return "choice";
    if (dynamic_cast<const Button*>(&w)) return "button";
    if (dynamic_cast<const TextLabel*>(&w)) return "label";
    if (dynamic_cast<const TabBar*>(&w)) return "tabs";
    return dynamic_cast<const ScrollArea*>(&w) ? "list" : "other";
}
Page& game(lua_State* l) {
    Page& p = page(l);
    if (!p.attached || !p.under) luaL_error(l, "only for a game screen");
    return p;
}
void piece(lua_State* l, const Page& p, const Widget& w) {
    new (lua_newuserdatauv(l, sizeof(Piece), 0)) Piece{p.serial, w.serial};
    luaL_setmetatable(l, kPiece);
}
int pieces(lua_State* l) {
    const Page& p = game(l);
    const auto all = p.under->widgets();
    lua_createtable(l, int(all.size()), 0);
    for (std::size_t i = 0; i < all.size(); i++) piece(l, p, *all[i]), lua_rawseti(l, -2, lua_Integer(i + 1));
    return 1;
}
int find(lua_State* l) {
    const Page& p = game(l);
    const std::string id = str(l, 2, 256);
    for (const Widget* w : p.under->widgets()) if (nameOf(*w) == id) return piece(l, p, *w), 1;
    return lua_pushnil(l), 1;
}
Widget& theirs(lua_State* l, Page*& p, int index = 1) {
    const auto& h = *static_cast<Piece*>(luaL_checkudata(l, index, kPiece));
    p = &resolve(l, {h.page, 0, 0});
    Widget* w = p->piece(h.widget);
    if (!w) luaL_error(l, "old widget");
    return *w;
}
int look(lua_State* l) {
    Page* p;
    const Widget& w = theirs(l, p);
    describe(l, *p, w, kindOf(w));
    const std::string id = nameOf(w);
    lua_pushlstring(l, id.data(), id.size()), lua_setfield(l, -2, "id");
    if (dynamic_cast<const EditBox*>(&w)) lua_pushnil(l), lua_setfield(l, -2, "text");
    return 1;
}
void changeable(lua_State* l, const Page& p) { if (p.locked) luaL_error(l, "the game's widgets on this screen cannot be changed"); }
int adjust(lua_State* l) {
    Page* p;
    Widget& w = theirs(l, p);
    luaL_checktype(l, 2, LUA_TTABLE);
    changeable(l, *p);
    const bool visible = flag(l, "visible", !w.hidden), active = flag(l, "active", !w.barred);
    const GuiRect box = rectangle(l, w.box);
    if (option(l, 2, "text")) {
        if (dynamic_cast<EditBox*>(&w)) luaL_error(l, "the game's fields are private");
        w.message = styled(l, -1, 1024), lua_pop(l, 1);
    }
    if (option(l, 2, "tooltip")) {
        std::size_t size;
        auto text = styled(l, -1, 1024, &size);
        lua_pop(l, 1);
        if (size) w.tooltip = std::move(text);
        else w.tooltip.reset();
    }
    w.hidden = !visible, w.barred = !active;
    if (!(box == w.box)) p->under->place(w, box);
    if (auto* screen = dynamic_cast<WidgetScreen*>(p->under); screen && screen->focused() == &w && !w.enabled()) screen->setFocus(nullptr);
    return 0;
}
int room(lua_State* l) {
    Page* p;
    Widget& w = theirs(l, p);
    const int pixels = integer(l, 2, 1, 4096);
    changeable(l, *p);
    return lua_pushboolean(l, p->under->room(w, pixels)), 1;
}
int push(lua_State* l) {  // 누르는 것은 부른 함수가 끝난 다음이다. 화면이 바뀔 수 있다
    Page* p;
    Widget& w = theirs(l, p);
    Script& s = script(l);
    if (p->locked || p->building || ScreenLock::depth || s.borrowed || s.stopping || s.closing || s.canvas || !w.enabled() || !dynamic_cast<Button*>(&w) ||
        s.owner.actions >= 16 || (w.byHand && !s.inKey && !s.gesture && !s.runningCommand)) return lua_pushboolean(l, 0), 1;
    ++s.owner.actions;
    s.later.push_back([&s, page = p->serial, widget = w.serial] {
        Widget* target = s.layer && s.layer->serial == page ? s.layer->piece(widget) : nullptr;
        if (!target || !target->enabled()) return;
        const bool acting = std::exchange(Controls::acting, false);  // 이렇게 연 화면에도 위젯을 붙일 수 있다
        static_cast<Button*>(target)->activate({});
        Controls::acting = acting;
    });
    return lua_pushboolean(l, 1), 1;
}

std::vector<Component> choices(lua_State* l, std::size_t& bytes) {  // 맨 위의 목록. 치운다
    std::vector<Component> items;
    luaL_checktype(l, -1, LUA_TTABLE);
    const auto count = lua_rawlen(l, -1);
    if (count < 2 || count > 128) luaL_error(l, "expected 2 to 128 choices");
    for (std::size_t i = 1; i <= count; ++i) {
        lua_rawgeti(l, -1, lua_Integer(i));
        std::size_t n;
        items.push_back(styled(l, -1, 256, &n));
        bytes += n;
        lua_pop(l, 1);
    }
    return lua_pop(l, 1), items;
}
template<Kind kind> int widget(lua_State* l) {
    Page& p = page(l);
    luaL_checktype(l, 2, LUA_TTABLE);
    if (!p.building) return luaL_error(l, "make widgets during layout");
    script(l).check(l);
    if (p.controls.size() >= kWidgets) return luaL_error(l, "too many widgets");
    if (option(l, 2, "on")) luaL_checktype(l, -1, LUA_TFUNCTION), lua_pop(l, 1);
    if constexpr (kind == List) if (option(l, 2, "draw")) luaL_checktype(l, -1, LUA_TFUNCTION), lua_pop(l, 1);
    std::uint64_t anchor = 0;
    GuiRect usual{0, 0, 100, kind == Multi ? 60 : 20};
    if (option(l, 2, "at")) {
        Page* of;
        const Widget& to = theirs(l, of, lua_gettop(l));
        if (of != &p) return luaL_error(l, "at: a widget of another screen");
        anchor = to.serial, usual.w = std::max(16, to.box.w), usual.h = std::max(kind == Multi ? 17 : 16, to.box.h), lua_pop(l, 1);
    }
    const GuiRect box = rectangle(l, usual, kind == List || kind == Multi ? 16 : 9, kind == Multi ? 17 : kind == List ? 16 : 1);
    const auto size = std::size_t(box.w * box.h);
    if (p.area + size > (32u << 20)) return luaL_error(l, "too much widget area");
    auto& host = p.owner->owner.view()->at.ui;
    auto make = [&]() -> std::unique_ptr<Widget> {
        if constexpr (kind == Press) return std::make_unique<IconButton>(host, box, Component{});
        if constexpr (kind == Bind) {
            const int i = p.owner->owner.view()->binding(words(l, "key", 32));
            if (i < 0) luaL_error(l, "expected one of this add-on's keys");
            return std::make_unique<Binding>(host, box, i);
        }
        if constexpr (kind == Multi) {
            const auto hint = caption(l, "hint", p.bytes);
            auto w = std::make_unique<MultiLineEditBox>(host, box, hint);
            w->setMaxLength(number(l, "max", 1, 16384, 4096));
            w->maxLines = number(l, "lines", 1, 1024, 0);
            w->showLimit = false;
            return w;
        }
        if constexpr (kind == Field) {
            auto w = std::make_unique<EditBox>(host, box);
            w->setMaxLength(number(l, "max", 1, 4096, 256));
            auto hint = caption(l, "hint", p.bytes);
            if (!hint.text.empty() || !hint.extra.empty()) w->hint = std::move(hint);
            return w;
        }
        if constexpr (kind == Toggle || kind == Choice) {
            std::vector<Component> items;
            if constexpr (kind == Toggle) items = {Component::translatable("options.off"), Component::translatable("options.on")};
            else {
                if (!option(l, 2, "options")) luaL_error(l, "missing options");
                items = choices(l, p.bytes);
            }
            auto w = std::make_unique<CycleButton>(host, box, Component{}, std::move(items));
            w->valueOnly = true;
            return w;
        }
        if constexpr (kind == Slide) {
            auto w = std::make_unique<Steps>(host, box, Component{});
            bool numbers = false;  // 이것이 있으면 전처럼 수다. 여러 위젯이 표 하나를 함께 쓰기도 한다
            for (const char* name : {"min", "max", "step"}) if (option(l, 2, name)) numbers = true, lua_pop(l, 1);
            if (!numbers && option(l, 2, "options")) {
                w->names = choices(l, p.bytes);
                w->low = w->current = 1, w->high = double(w->names.size());
                return w;
            }
            w->low = real(l, "min", -1e6, 1e6, 0), w->high = real(l, "max", -1e6, 1e6, 100);
            if (w->high - w->low < 1e-6) luaL_error(l, "max must exceed min");
            w->step = real(l, "step", 1e-6, w->high - w->low, std::min(1., w->high - w->low));
            w->unit = caption(l, "unit", p.bytes, 32), w->current = w->low;
            return w;
        }
        if constexpr (kind == List) {
            const int row = number(l, "row", 4, 1024, 24);
            if ((p.rows += box.h / row + 2) > 4096) luaL_error(l, "too many visible rows");
            auto w = std::make_unique<Rows>(host, box, 0, row, box.w - 12);
            w->scrollbarX = box.right() - 6;
            return w;
        }
    };
    auto w = make();
    if (p.bytes > 65536) return luaL_error(l, "too much widget text");
    Child child{kind, w.get()};
    child.anchor = anchor, child.offset = box;
    change(l, p, child);
    const int i = int(p.controls.size());
    auto& c = p.controls.emplace_back(child);
    p.area += size;
    p.addWidget(std::move(w));
    c.on = callback(l, 2, "on");
    if constexpr (kind == Press) static_cast<Button*>(c.widget)->onPress = [&p, fn = c.on] { p.invoke(fn); };
    if constexpr (kind == Bind) {
        auto* b = static_cast<Binding*>(c.widget);
        b->callback = c.on;
        b->refresh(false);
        b->onPress = [&p, b] { p.waiting = b; b->refresh(true); };
    }
    if constexpr (kind == Field || kind == Multi) static_cast<EditBox*>(c.widget)->responder = [&p, fn = c.on](const std::string& text) {
        p.invoke(fn, [&](lua_State* state) { return lua_pushlstring(state, text.data(), text.size()), 1; });
    };
    if constexpr (kind == Toggle || kind == Choice) static_cast<CycleButton*>(c.widget)->onChange = [&p, fn = c.on](int index) {
        p.invoke(fn, [=](lua_State* state) {
            if constexpr (kind == Toggle) lua_pushboolean(state, index);
            else lua_pushinteger(state, index + 1);
            return 1;
        });
    };
    if constexpr (kind == Slide) {
        auto* bar = static_cast<Steps*>(c.widget);
        bar->onChange = [&p, bar, fn = c.on](double value) {
            const auto old = bar->current;
            bar->set(bar->low + value * (bar->high - bar->low));
            if (old != bar->current) p.invoke(fn, [bar](lua_State* state) { return lua_pushnumber(state, bar->current), 1; });
        };
    }
    if constexpr (kind == List) {
        auto* list = static_cast<Rows*>(c.widget);
        c.draw = callback(l, 2, "draw");
        list->drawRow = [&p, list, fn = c.draw](GuiGraphics& g, int index, GuiRect b, int, int, float) {
            p.paint(g, fn, [&](lua_State* state) {
                for (int n : {index + 1, b.x, b.y, b.w, b.h}) lua_pushinteger(state, n);
                return lua_pushboolean(state, index == list->hoveredRow), 6;
            });
        };
        list->onClick = [&p, fn = c.on](int index, const MousePress& e) {
            p.invoke(fn, [&](lua_State* state) { return lua_pushinteger(state, index + 1), lua_pushinteger(state, e.button), 2; });
            return true;
        };
    }
    return handle(l, kWidget, p.serial, unsigned(c.widget->serial), i), 1;
}

bool room(Script& s, ScreenHost& ui) {
    if (!ui.now || !ui.open || s.borrowed || ui.game.dead()) return false;
    auto* current = ui.now();
    if (!current && ui.escaped) return false;
    if (s.runningCommand && !Controls::acting && current && !s.page) {
        const auto info = current->panel();
        return info.name && std::string_view(info.name) == "chat" && !info.protectedMenu;
    }
    // 거기 붙인 제 단추를 눌렀다. 닫으면 게임이나 타이틀이다
    if (current && !s.page && current->opensGuests()) return s.pending ? static_cast<Page*>(s.pending.get())->asked : s.fromPause;
    return current == s.page;
}
int open(lua_State* l) {
    Script& s = script(l);
    luaL_checktype(l, 1, LUA_TTABLE);
    auto* v = s.owner.view();
    if ((!s.owner.joined && !s.fromPause && !s.page) || !v || s.stopping || s.closing || s.owner.stale || s.pending || (s.page && s.page->building)) return lua_pushnil(l), 1;
    auto& ui = v->at.ui;
    if (!room(s, ui)) return lua_pushnil(l), 1;
    auto next = std::make_unique<Page>(ui, s);
    lua_settop(l, 1), lua_pushvalue(l, 1);
    next->title = caption(l, "title", next->bytes, 256), next->background = flag(l, "background", true), next->keys = flag(l, "keys", false), next->asked = s.fromPause;
    static const char* const names[] = {"layout", "draw", "over", "click", "release", "drag", "scroll", "key", "close"};
    for (int i = 0; i < Count; ++i) next->events[i] = callback(l, 1, names[i]);
    handle(l, kPage, next->serial);
    lua_pushvalue(l, -1), next->self = luaL_ref(l, LUA_REGISTRYINDEX);
    s.pending = std::move(next);
    return 1;
}
int overlayDraw(lua_State* l) {
    auto& p = page(l);
    if (!p.attached || !p.building || p.draws.size() >= kHandlers) return luaL_error(l, "use draw during a screen event (up to 64)");
    luaL_checktype(l, 2, LUA_TFUNCTION);
    lua_settop(l, 2);
    p.draws.push_back(luaL_ref(l, LUA_REGISTRYINDEX));
    return 0;
}
int close(lua_State* l) {
    auto& p = page(l);
    if (p.attached) return luaL_error(l, "cannot close a game screen");
    return p.quit = true, 0;
}
int layout(lua_State* l) {
    auto& p = page(l);
    if (p.attached) return luaL_error(l, "cannot lay out a game screen");
    if (p.building) return luaL_error(l, "already laying out this screen");
    return p.redo = true, 0;
}
void methods(lua_State* l, const char* name, std::initializer_list<Entry> entries) {
    luaL_newmetatable(l, name);
    lua_createtable(l, 0, int(entries.size()));
    for (const auto& e : entries) lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
    lua_pop(l, 1);
}
}  // namespace

void Script::detachLayer() { if (layer) layer->detach(false); }

namespace {
struct Layers final : Screen, std::enable_shared_from_this<Layers> {
    Panel info;
    std::string title;
    std::vector<std::unique_ptr<Page>> pages;
    Page *focus = nullptr, *pressedOn = nullptr;
    int mouse = 0;
    bool gone = false;

    Screen& under;
    Layers(ScreenHost& ui, Screen& screen, const Panel& p) : Screen(ui), info(p), under(screen) {
        layout(screen.width, screen.height);
        if (auto* t = screen.screenTitle()) title = plain(*t, ui.language);
    }
    bool build() {
        ScreenLock lock;
        bool allow = true;
        for (auto* r = runningHead; r; r = r->next) {
            if (!hears(*r) || !r->script->wants(Script::ScreenEvent)) continue;
            auto& s = *r->script;
            if (titled(info)) s.stopped = false;  // 타이틀에서도 무언가를 바꿀 수 있으니 여기서 나갈 때 "stop" 을 한 번 더 알린다
            s.detachLayer();
            auto& p = *pages.emplace_back(std::make_unique<Page>(host, s));
            p.Screen::layout(width, height);
            p.background = false, p.attached = p.building = true, s.layer = &p, p.under = &under, p.locked = info.protectedMenu;
            const auto start = Script::now();
            const auto& list = s.handlers[Script::ScreenEvent];
            for (std::size_t i = 0, n = list.size(); i < n && !s.off; ++i) {
                bool veto = false;
                const auto controls = p.controls.size(), draws = p.draws.size();
                if (s.call([&](lua_State* l) {
                    lua_rawgeti(l, LUA_REGISTRYINDEX, list[i]);
                    pushPanel(l, info, title), handle(l, kPage, p.serial);
                    lua_call(l, 2, 1);
                    veto = lua_isboolean(l, -1) && !lua_toboolean(l, -1);
                }, Script::left(start))) allow &= !veto;
                else if (p.owner) {
                    while (p.controls.size() > controls) {
                        auto& child = p.controls.back();
                        s.forget(child.on), s.forget(child.draw);
                        p.removeWidget(child.widget), p.controls.pop_back();
                    }
                    while (p.draws.size() > draws) s.forget(p.draws.back()), p.draws.pop_back();
                }
            }
            p.building = false;
        }
        return allow || info.protectedMenu;
    }
    void closed() override {
        if (std::exchange(gone, true)) return;
        focus = pressedOn = nullptr;
        for (auto& p : pages) if (p->owner) p->detach(false);
        for (auto* r = runningHead; r; r = r->next) {
            if (!hears(*r) || !r->script->wants(Script::Closed)) continue;
            auto& s = *r->script;
            if (titled(info)) s.stopped = false;
            auto notify = [layer = shared_from_this(), &s] {
                ScreenLock lock;
                s.fire(Script::Closed, [&](lua_State* l) { return pushPanel(l, layer->info, layer->title), 1; });
            };
            if (s.busy) s.afterClose = std::move(notify);
            else notify();
        }
    }
    bool hears(const Running& r) const { return (titled(info) ? lua::attached(r) : active(r)) && &r.view()->at.ui == &host; }
    // 필수 화면의 가운데에는 손대지 않는다. 타이틀에서는 아래의 새 판 알림과 판 번호도 가리지 않는다
    int edge() const { return info.protectedMenu ? std::max(0, width / 2 - 110) : width; }
    int floor() const { return titled(info) ? std::max(0, height - 24) : height; }
    bool low(const Widget& w) const { return info.below && w.box.y >= info.below; }  // 게임의 마지막 단추 밑에 있다
    bool open(double x, double y) const { return y < floor() && (x < edge() || (info.below && y >= info.below)); }  // 애드온의 위젯이 있을 수 있는 자리
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        if (pages.empty() || (!edge() && !info.below)) return;
        const auto keep = [&](bool low) { if (info.protectedMenu) low ? g.enableScissor(0, info.below, width, floor()) : g.enableScissor(0, 0, edge(), floor()); };
        const auto free = [&] { if (info.protectedMenu) g.disableScissor(); };
        keep(false);
        for (const auto& p : pages) if (p->owner) {
            p->budget = {};
            if (!p->draws.empty()) p->dispatch([&] {
                g.nextStratum();
                for (int ref : p->draws) p->paint(g, ref, [&](lua_State* l) {
                    return lua_pushinteger(l, x), lua_pushinteger(l, y), 2;
                });
            });
        }
        free();
        for (const auto& p : pages) if (p->owner && !p->controls.empty()) p->dispatch([&] {
            g.nextStratum();
            for (auto& c : p->controls) {
                const auto clip = p->follow(c);
                keep(low(*c.widget));
                if (clip) g.enableScissor(clip->x, clip->y, clip->right(), clip->bottom());
                c.widget->draw(g, x, y, partial);
                if (clip) g.disableScissor();
                free();
                if (!p->owner) return;
            }
            if (const Widget* w = p->focused()) keep(low(*w)), p->focused()->drawPreedit(g), free();
        });
    }
    Page* hit(double x, double y, bool wheel = false) const {
        if (!open(x, y)) return nullptr;
        for (auto it = pages.rbegin(); it != pages.rend(); ++it) if ((*it)->owner) {
            bool found = false;
            for (auto& child : (*it)->controls) {
                const auto clip = (*it)->follow(child);
                if (clip && (wheel || x < clip->x || y < clip->y || x >= clip->right() || y >= clip->bottom())) child.widget->hidden = true;  // 다음에 그릴 때 돌아온다. 휠은 두루마리의 것이다
                found |= child.widget->enabled() && child.widget->hitTest(x,y) && (x < edge() || low(*child.widget));
            }
            if (found) return it->get();
        }
        return nullptr;
    }
    bool pressed(const MousePress& e) override {
        auto* p = choosingKey() && open(e.x, e.y) ? focus : hit(e.x, e.y);
        if (focus != p) host.lastPreedit.reset();
        if (focus && focus != p) {
            if (focus->waiting) std::exchange(focus->waiting, nullptr)->refresh(false);
            focus->setFocus(nullptr);
        }
        focus = pressedOn = p;
        if (!p) return false;
        mouse = e.button;
        p->pressed(e);
        return true;
    }
    bool released(const MousePress& e) override {
        if (!pressedOn || mouse != e.button) return false;
        auto* p = std::exchange(pressedOn, nullptr);
        if (p->owner) p->released(e);
        return true;
    }
    bool dragged(const MousePress& e, double dx, double dy) override {
        return pressedOn && mouse == e.button && pressedOn->dragged(e, dx, dy);
    }
    bool scrolled(double x, double y, double dx, double dy) override {
        auto* p = hit(x, y, true);
        return p && p->scrolled(x, y, dx, dy);
    }
    bool inputCaptured() const override { return focus && focus->owner && focus->inputCaptured(); }
    bool choosingKey() const override { return focus && focus->choosingKey(); }
    bool key(const KeyPress& e) override { return (e.key != 41 || choosingKey()) && inputCaptured() && focus->key(e); }
    bool keyUp(const KeyPress& e) override { return e.key != 41 && inputCaptured() && focus->keyUp(e); }
    bool typed(std::uint32_t ch) override { return inputCaptured() && focus->typed(ch); }
    void preedit(const std::optional<Preedit>& ime) override { if (inputCaptured()) focus->preedit(ime); }
    std::optional<GuiRect> textArea() const override { return inputCaptured() ? focus->textArea() : std::nullopt; }
};
}

void pushPanel(lua_State* l, const Panel& info, const std::string& title) {
    lua_createtable(l, 0, 7);
    lua_pushstring(l, info.name), lua_setfield(l, -2, "name");
    lua_pushstring(l, info.type.c_str()), lua_setfield(l, -2, "type");
    lua_pushlstring(l, title.data(), title.size()), lua_setfield(l, -2, "title");
    if (info.w) {
        lua_pushinteger(l, info.x), lua_setfield(l, -2, "x");
        lua_pushinteger(l, info.y), lua_setfield(l, -2, "y");
        lua_pushinteger(l, info.w), lua_setfield(l, -2, "w");
        lua_pushinteger(l, info.h), lua_setfield(l, -2, "h");
    }
}
std::string keyName(int code) {
    std::string name = KeyBinds::name(code);
    if (name.rfind("key.keyboard.", 0) == 0) name.erase(0, 13);
    else if (name.rfind("key.mouse.", 0) == 0) name.erase(0, 4);
    return name;
}

bool decorate(ScreenHost& host, Screen& screen, const Panel& info, std::shared_ptr<Screen>& layer) {
    layer.reset();
    if (!info.name || Controls::acting) return true;
    auto next = std::make_shared<Layers>(host, screen, info);
    const bool allowed = next->build();
    layer = std::move(next);
    return allowed;
}

void Script::closeScreen() {
    pending.reset();
    if (!page) return;
    Page* old = page;
    old->quit = true;
    if (processing) return;
    auto* v = owner.view();
    if (v && v->at.ui.now && v->at.ui.now() == old && v->at.ui.open) v->at.ui.open(nullptr);
    if (page == old) old->closed();
}
bool mine(const Script* s, const Screen* screen) { return s && s->page == screen; }

void Script::settle() {
    if (processing || stopping || closing) return;
    if (off) return stop(true);
    if (pending && static_cast<Page*>(pending.get())->quit) pending.reset();
    if (!pending && (!page || (!page->quit && !page->redo))) return;
    processing = true;
    const bool key = std::exchange(inKey, false), click = std::exchange(inClick, false);
    if (pending) {
        auto* v = owner.view();
        if (v && (owner.joined || page || static_cast<Page*>(pending.get())->asked) && room(*this, v->at.ui)) {
            auto& ui = v->at.ui;
            auto* next = static_cast<Page*>(pending.get());
            if (page) page->closed();
            if (!off && pending) {
                owner.release(), ui.lastPreedit.reset();
                page = next;
                ui.open(std::move(pending));
            }
        }
        pending.reset();
    } else if (!page->quit) page->layout(page->width, page->height);
    processing = false;
    if (off) stop(true);
    else if (page && page->quit) closeScreen();
    inKey = key, inClick = click;
}

void openScreens(lua_State* l) {
    library(l, "screen", {{"open", safe<open>}});
    methods(l, kPage, {{"draw", safe<overlayDraw>}, {"close", safe<close>}, {"layout", safe<layout>}, {"button", safe<widget<Press>>}, {"field", safe<widget<Field>>},
                       {"textarea", safe<widget<Multi>>}, {"keybind", safe<widget<Bind>>},
                       {"toggle", safe<widget<Toggle>>}, {"choice", safe<widget<Choice>>}, {"slider", safe<widget<Slide>>}, {"list", safe<widget<List>>}, {"widgets", safe<pieces>}, {"find", safe<find>}});
    methods(l, kWidget, {{"set", safe<update>}, {"get", safe<read>}});
    methods(l, kPiece, {{"set", safe<adjust>}, {"get", safe<look>}, {"press", safe<push>}, {"room", safe<room>}});
}

}  // namespace mc::addons::lua
