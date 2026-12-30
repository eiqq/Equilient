#include "script.h"

#include "../../widgets.h"

#include <cmath>
#include <new>

namespace mc::addons::lua {
namespace {
constexpr const char *kPage = "equilient.screen", *kWidget = "equilient.widget";
constexpr int kWidgets = 2048, kRows = 1000000;
enum Kind { Press, Field, Toggle, Choice, Slide, List, Multi, Bind };
enum Event { Layout, Draw, Over, Click, Release, Drag, Scroll, Key, Close, Count };
struct Handle { std::uint64_t serial; unsigned layout; int index; };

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
    void set(double v) {
        current = std::clamp(low + std::round((v - low) / step) * step, low, high);
        value = (current - low) / (high - low);
        char digits[48];
        std::snprintf(digits, sizeof digits, "%.8g", current);
        message = label;
        message.extra.push_back(Component::literal((label.text.empty() && label.extra.empty() ? std::string{} : ": ") + digits));
        message.extra.push_back(unit);
    }
    bool key(const KeyPress& e) override {
        if (!adjusting || (e.key != 79 && e.key != 80)) return Slider::key(e);
        onChange(std::clamp(value + (e.key == 79 ? step : -step) / (high - low), 0., 1.));
        return true;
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
};
}  // namespace

class Page final : public WidgetScreen {
public:
    Script* owner;
    bool background = true, quit = false, redo = false, building = false, mute = false, clicking = false;
    bool attached = false, keying = false;
    Binding* waiting = nullptr;
    std::vector<int> draws;
    Component title;
    int self = LUA_NOREF;
    std::array<int, Count> events;
    unsigned generation = 0;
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
    void tick() override { if (!owner || host.game.health <= 0) WidgetScreen::close(); }

    // 위젯을 다 쓴 뒤에만 화면을 바꾼다
    template<class F> bool dispatch(F&& body) {
        if (!owner || quit) return true;
        Script& s = *owner;
        const bool prior = std::exchange(s.processing, true);
        body();
        s.processing = prior;
        if (!prior) s.settle();
        return true;
    }
    using Push = std::function<int(lua_State*)>;
    void invoke(int ref, const Push& push = {}) {
        if (ref < 0 || !owner || quit || mute) return;
        Script& s = *owner;
        s.inClick = !attached && clicking;
        s.gesture = clicking || keying;
        if (!s.call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, ref);
            lua_call(l, push ? push(l) : 0, 0);
        })) quit = !attached;
        s.inClick = s.gesture = false;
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
            redo = false, building = true, generation++;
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
            if (background) {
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
    void choose(int code) {
        auto& b = *std::exchange(waiting, nullptr);
        owner->owner.view()->rebind(b.index, code);
        b.refresh(false);
        invoke(b.callback, [&](lua_State* l) {
            auto name = KeyBinds::name(code);
            if (name.rfind("key.keyboard.", 0) == 0) name.erase(0, 13);
            else if (name.rfind("key.mouse.", 0) == 0) name.erase(0, 4);
            return lua_pushstring(l, name.c_str()), 1;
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
        return dispatch([&] { if (!WidgetScreen::released(e)) mouse(Release, e); });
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
            auto name = KeyBinds::name(e.key);
            if (name.rfind("key.keyboard.", 0) == 0) name.erase(0, 13);
            return lua_pushstring(l, name.c_str()), lua_pushboolean(l, down), 2;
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
int update(lua_State* l) {
    auto& h = *static_cast<Handle*>(luaL_checkudata(l, 1, kWidget));
    Page& p = resolve(l, h);
    if (p.generation != h.layout || unsigned(h.index) >= p.controls.size()) return luaL_error(l, "old widget");
    luaL_checktype(l, 2, LUA_TTABLE);
    change(l, p, p.controls[h.index]);
    return 0;
}

template<Kind kind> int widget(lua_State* l) {
    Page& p = page(l);
    luaL_checktype(l, 2, LUA_TTABLE);
    if (!p.building) return luaL_error(l, "make widgets during layout");
    script(l).check(l);
    if (p.controls.size() >= kWidgets) return luaL_error(l, "too many widgets");
    if (option(l, 2, "on")) luaL_checktype(l, -1, LUA_TFUNCTION), lua_pop(l, 1);
    if constexpr (kind == List) if (option(l, 2, "draw")) luaL_checktype(l, -1, LUA_TFUNCTION), lua_pop(l, 1);
    const GuiRect box{number(l, "x", -32768, 32768, 0), number(l, "y", -32768, 32768, 0),
                      number(l, "w", kind == List || kind == Multi ? 16 : 9, 8192, 100), number(l, "h", kind == Multi ? 17 : kind == List ? 16 : 1, 8192, kind == Multi ? 60 : 20)};
    const auto size = std::size_t(box.w * box.h);
    if (p.area + size > (32u << 20)) return luaL_error(l, "too much widget area");
    auto& host = p.owner->owner.view()->at.ui;
    auto make = [&]() -> std::unique_ptr<Widget> {
        if constexpr (kind == Press) return std::make_unique<Button>(host, box, Component{});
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
                luaL_checktype(l, -1, LUA_TTABLE);
                const auto count = lua_rawlen(l, -1);
                if (count < 2 || count > 128) luaL_error(l, "expected 2 to 128 choices");
                for (std::size_t i = 1; i <= count; ++i) {
                    lua_rawgeti(l, -1, lua_Integer(i));
                    std::size_t n;
                    items.push_back(styled(l, -1, 256, &n));
                    p.bytes += n;
                    lua_pop(l, 1);
                }
                lua_pop(l, 1);
            }
            auto w = std::make_unique<CycleButton>(host, box, Component{}, std::move(items));
            w->valueOnly = true;
            return w;
        }
        if constexpr (kind == Slide) {
            auto w = std::make_unique<Steps>(host, box, Component{});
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
    return handle(l, kWidget, p.serial, p.generation, i), 1;
}

bool room(Script& s, ScreenHost& ui) {
    if (!ui.now || !ui.open || s.borrowed || ui.game.health <= 0) return false;
    auto* current = ui.now();
    if (!current && ui.escaped) return false;
    if (s.runningCommand && !Controls::acting && current && !s.page) {
        const auto info = current->panel();
        return info.name && std::string_view(info.name) == "chat" && !info.protectedMenu;
    }
    return current == s.page;
}
int open(lua_State* l) {
    Script& s = script(l);
    luaL_checktype(l, 1, LUA_TTABLE);
    auto* v = s.owner.view();
    if (!s.owner.joined || !v || s.stopping || s.closing || s.owner.stale || s.pending || (s.page && s.page->building)) return lua_pushnil(l), 1;
    auto& ui = v->at.ui;
    if (!room(s, ui)) return lua_pushnil(l), 1;
    auto next = std::make_unique<Page>(ui, s);
    lua_settop(l, 1), lua_pushvalue(l, 1);
    next->title = caption(l, "title", next->bytes, 256), next->background = flag(l, "background", true);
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

    Layers(ScreenHost& ui, Screen& screen, const Panel& p) : Screen(ui), info(p) {
        layout(screen.width, screen.height);
        if (auto* t = screen.screenTitle()) title = plain(*t, ui.language);
    }
    void describe(lua_State* l) const {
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
    bool build() {
        ScreenLock lock;
        bool allow = true;
        for (auto* r = runningHead; r; r = r->next) {
            if (!active(*r) || &r->view()->at.ui != &host || !r->script->wants(Script::ScreenEvent)) continue;
            auto& s = *r->script;
            s.detachLayer();
            auto& p = *pages.emplace_back(std::make_unique<Page>(host, s));
            p.Screen::layout(width, height);
            p.background = false, p.attached = p.building = true, s.layer = &p;
            const auto start = Clock::now();
            const auto& list = s.handlers[Script::ScreenEvent];
            for (std::size_t i = 0, n = list.size(); i < n && !s.off; ++i) {
                bool veto = false;
                const auto controls = p.controls.size(), draws = p.draws.size();
                if (s.call([&](lua_State* l) {
                    lua_rawgeti(l, LUA_REGISTRYINDEX, list[i]);
                    describe(l), handle(l, kPage, p.serial);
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
            if (!active(*r) || &r->view()->at.ui != &host || !r->script->wants(Script::Closed)) continue;
            auto& s = *r->script;
            auto notify = [layer = shared_from_this(), &s] {
                ScreenLock lock;
                s.fire(Script::Closed, [&](lua_State* l) { return layer->describe(l), 1; });
            };
            if (s.busy) s.afterClose = std::move(notify);
            else notify();
        }
    }
    // 필수 화면의 가운데에는 손대지 않는다.
    int edge() const { return info.protectedMenu ? std::max(0, width / 2 - 110) : width; }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        if (pages.empty() || !edge()) return;
        if (info.protectedMenu) g.enableScissor(0, 0, edge(), height);
        for (const auto& p : pages) if (p->owner) {
            p->budget = {};
            if (!p->draws.empty()) p->dispatch([&] {
                g.nextStratum();
                for (int ref : p->draws) p->paint(g, ref, [&](lua_State* l) {
                    return lua_pushinteger(l, x), lua_pushinteger(l, y), 2;
                });
            });
        }
        for (const auto& p : pages) if (p->owner && !p->controls.empty()) p->dispatch([&] {
            g.nextStratum();
            p->WidgetScreen::draw(g, x, y, partial);
        });
        if (info.protectedMenu) g.disableScissor();
    }
    Page* hit(double x, double y) const {
        if (x >= edge()) return nullptr;
        for (auto it = pages.rbegin(); it != pages.rend(); ++it)
            if ((*it)->owner) for (const auto& child : (*it)->controls)
                if (child.widget->enabled() && child.widget->hitTest(x,y)) return it->get();
        return nullptr;
    }
    bool pressed(const MousePress& e) override {
        auto* p = choosingKey() && e.x < edge() ? focus : hit(e.x, e.y);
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
        auto* p = hit(x,y);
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
void Script::settle() {
    if (processing || stopping || closing) return;
    if (off) return stop(true);
    if (pending && static_cast<Page*>(pending.get())->quit) pending.reset();
    if (!pending && (!page || (!page->quit && !page->redo))) return;
    processing = true;
    const bool key = std::exchange(inKey, false), click = std::exchange(inClick, false);
    if (pending) {
        auto* v = owner.view();
        if (v && owner.joined && room(*this, v->at.ui)) {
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
    library(l, "client", {{"open", safe<open>}});
    methods(l, kPage, {{"draw", safe<overlayDraw>}, {"close", safe<close>}, {"layout", safe<layout>}, {"button", safe<widget<Press>>}, {"field", safe<widget<Field>>},
                       {"text", safe<widget<Multi>>}, {"key", safe<widget<Bind>>},
                       {"toggle", safe<widget<Toggle>>}, {"choice", safe<widget<Choice>>}, {"slider", safe<widget<Slide>>}, {"list", safe<widget<List>>}});
    methods(l, kWidget, {{"set", safe<update>}});
}

}  // namespace mc::addons::lua
