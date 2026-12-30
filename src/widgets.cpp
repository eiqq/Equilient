#include "widgets.h"
#include <algorithm>
#include <cmath>
#include <tuple>

namespace mc {
namespace {
using Color = std::uint32_t;
Color white(float alpha) { return (Color(alpha * 255) << 24) | 0xffffff; }
Color labelColor(const Widget& w) { return white(w.alpha) & (w.active ? 0xffffffff : 0xffa0a0a0); }
bool selection(const KeyPress& e) { return e.key == 40 || e.key == 44 || e.key == 88; }

void scrolling(GuiGraphics& g, const Component& label, GuiRect area, Color color, std::int64_t time, int center) {
    auto text = visualOrder(flatten(label, g.language));
    int w = g.font.width(text), y = (area.y + area.bottom() - 9) / 2 + 1;
    if (w <= area.w) {
        g.text(text, std::clamp(center, area.x + w / 2, area.right() - w / 2) - w / 2, y, color);
    } else if (area.w > 0) {
        constexpr double pi = 3.141592653589793;
        int span = w - area.w;
        double angle = 2 * pi * (double(time) / 1000.0) / std::max(3.0, span * .5);
        int dx = int((.5 + .5 * std::sin(pi / 2 * std::cos(angle))) * span);
        g.enableScissor(area.x, area.y, area.right(), area.bottom());
        g.text(text, area.x - dx, y, color);
        g.disableScissor();
    }
}
void widgetTooltip(GuiGraphics& g, const Widget& w, int x, int y) {
    auto lines = g.font.split(flatten(*w.tooltip, g.language), 170);
    int width = 0, height = int(lines.size()) * 10 - 2;
    for (const auto& l : lines) width = std::max(width, g.font.width(l));
    GuiRect b = w.box;
    if (!w.hovered) {
        x = b.x + 3;
        y = b.bottom() + 4;
        if (y + height + 3 > g.height()) y = b.y - height - 4;
        if (x + width > g.width()) x = std::max(b.right() - width - 3, 4);
    } else {
        x = x + 12 + width > g.width() - 5 ? std::max(x - 12 - width, 9) : x + 12;
        y += 3;
        auto offset = [&](int edge) {
            float t = float(std::min(std::abs(y - edge), b.h)) / float(std::max(1, b.h));
            return int(std::floor(float(b.h - 3) + t * float(8 - b.h) + .5f));
        };
        y += b.bottom() + b.h + height + 6 <= g.height() - 5 ? offset(b.y) : -height - 6 - offset(b.bottom());
    }
    // GuiGraphics의 기본 마우스 오프셋을 미리 뺀다.
    g.deferTooltip(std::move(lines), x - 12, y + 12, {}, false, w.focused);
}
}

namespace widgets {
int width(ScreenHost& h, const Component& text) {
    return h.font && h.language ? h.font->width(visualOrder(flatten(text, *h.language))) : 0;
}
GuiRect align(GuiRect area, int w, int h, float x, float y) {
    return {area.x + int(float(area.w - w) * x), area.y + int(float(area.h - h) * y), w, h};
}
GuiRect grid(GuiRect area, int i, int n, int w, int h, int gapX, int gapY) {
    n = std::max(1, n);
    return {area.x + (area.w - n * (w + gapX) + gapX) / 2 + i % n * (w + gapX), area.y + i / n * (h + gapY), w, h};
}
void scrollingText(GuiGraphics& g, const Component& text, GuiRect b, Color color, std::int64_t time, int margin) {
    scrolling(g, text, {b.x + margin, b.y, b.w - margin * 2, b.h}, color, time, (b.x + b.right()) / 2);
}
void tooltip(GuiGraphics& g, const Widget& w, int x, int y) { widgetTooltip(g, w, x, y); }
void highlight(GuiGraphics& g, int x0, int y0, int x1, int y1, bool invert) {
    if (invert) g.fill(x0, y0, x1, y1, 0xffffffff, "gui_invert");
    g.fill(x0, y0, x1, y1, 0xff0000ff, "gui_text_highlight");
}
}

Widget::Widget(ScreenHost& h, GuiRect b, Component label) : host(h), box(b), message(std::move(label)) {}
void Widget::clickSound() { if (host.sound) host.sound("minecraft:ui.button.click", .25f, 1.f); }
bool Widget::contains(double x, double y) const { return x >= box.x && y >= box.y && x < box.right() && y < box.bottom(); }
bool Widget::pressed(const MousePress& e) {
    if (!enabled() || e.button != 1 || !contains(e.x, e.y)) return false;
    clickSound();
    return true;
}
void Widget::setFocused(bool state) { focused = state; }
void Widget::draw(GuiGraphics& g, int x, int y, float partial) {
    if (!visible || hidden) return;
    hovered = contains(x, y) && g.containsPointInScissor(x, y);
    const bool dimmed = active && barred;  // 애드온이 껐으면 꺼진 모양으로 그린다
    if (dimmed) active = false;
#if MC >= 260400
    hovered = hovered && !host.byKeys();
    render(g, x, y, partial);
    if (dimmed) active = true;
    if (!tooltip || !highlighted()) return hoverTime.reset();
    if (!hoverTime) hoverTime = now();
    if (now() - *hoverTime >= tooltipDelay) widgetTooltip(g, *this, x, y);
#else
    render(g, x, y, partial);
    if (dimmed) active = true;
    if (!tooltip || !(hovered || (focused && keyboardFocus))) hoverTime.reset();
    else if (!hoverTime) hoverTime = now();
    else if (now() - *hoverTime > tooltipDelay) widgetTooltip(g, *this, x, y);
#endif
}

Widget& WidgetScreen::addWidget(std::unique_ptr<Widget> child) {
    children.push_back(std::move(child));
    return *children.back();
}
std::vector<Widget*> WidgetScreen::widgets() {
    std::vector<Widget*> all;
    for (const auto& w : children) all.push_back(w.get());
    return all;
}
void WidgetScreen::clearWidgets() {
    ++rebuilt;
    setFocus(nullptr), pressing = nullptr;
    dragging = false;
    children.clear();
}
void WidgetScreen::removeWidget(Widget* child) {
    if (focus == child) setFocus(nullptr);
    if (pressing == child) pressing = nullptr;
    auto found = std::find_if(children.begin(), children.end(), [child](auto& p){ return p.get() == child; });
    if (found != children.end()) children.erase(found);
}
void WidgetScreen::setFocus(Widget* child, bool keyboard, bool tab) {
    if (focus && focus != child) focus->setFocused(false);
    focus = child;
    if (child) {
        child->keyboardFocus = keyboard;
        child->tabFocus = tab;
        child->setFocused(true);
    }
}
void WidgetScreen::close() { if (host.open) host.open(nullptr); }
void WidgetScreen::drawWidgets(GuiGraphics& g, int x, int y, float partial) {
    for (auto& w : children) w->draw(g, x, y, partial);
}
void WidgetScreen::draw(GuiGraphics& g, int x, int y, float partial) {
    drawWidgets(g, x, y, partial);
    if (focus) focus->drawPreedit(g);
}
void WidgetScreen::moved(double, double) { if (focus) focus->keyboardFocus = false; }
bool WidgetScreen::pressed(const MousePress& e) {
    moved(e.x, e.y);
    for (auto& w : children) {
        if (!w->enabled() || !w->hitTest(e.x, e.y)) continue;
        Widget* hit = pressing = w.get();
        // 누른 콜백 안에서 화면이 위젯을 다시 만들 수 있다. 새 위젯이 같은 주소에 놓이기도 해서 주소를 찾아보는 것으로는 모른다
        const bool took = hit->pressed(e);
        if (took && pressing == hit && hit->focusable) {
            setFocus(hit);
            if (e.button == 1) dragging = true;
        }
        return took || MC < 260400;
    }
    return false;
}
bool WidgetScreen::released(const MousePress& e) {
    if (e.button != 1 || !dragging) return false;
    dragging = false;
    return focus && focus->released(e);
}
bool WidgetScreen::dragged(const MousePress& e, double dx, double dy) {
    return focus && dragging && e.button == 1 && focus->dragged(e, dx, dy);
}
bool WidgetScreen::scrolled(double x, double y, double dx, double dy) {
    for (auto& w : children) if (w->enabled() && w->hitTest(x,y)) return w->scrolled(x,y,dx,dy);
    return false;
}

#if MC >= 260400
bool FocusNode::holds(const Widget* w) const {
    return w && (leaf ? leaf == w : std::any_of(children.begin(), children.end(), [w](const FocusNode& c) { return c.holds(w); }));
}
namespace {
// 화살표의 방향: 가로인가, 커지는 쪽인가 (ScreenDirection). 아래 셋은 ScreenRectangle 의 것
struct Way { bool across, up; };
int near(const GuiRect& r, bool across) { return across ? r.x : r.y; }
int far(const GuiRect& r, bool across) { return across ? r.right() - 1 : r.bottom() - 1; }
int side(const GuiRect& r, Way way) { return way.up ? far(r, way.across) : near(r, way.across); }      // getBoundInDirection
GuiRect edge(const GuiRect& r, Way way) {                                                             // getBorder
    const int at = side(r, way) + (way.up ? 1 : -1);
    return way.across ? GuiRect{at, r.y, 1, r.h} : GuiRect{r.x, at, r.w, 1};
}
GuiRect rectOf(const FocusNode& n) { return n.leaf ? n.leaf->box : n.box; }
GuiRect edgeOf(const FocusNode& n, const Widget* focused, Way way) {  // getBorderForArrowNavigation
    if (!n.leaf) for (const FocusNode& c : n.children) if (c.holds(focused)) return edgeOf(c, focused, way);
    GuiRect r = rectOf(n);
    if (!n.leaf && n.content) r.h = n.content;
    return edge(r, way);
}
Widget* advance(const FocusNode& n, Widget* focused, int code, bool back, const GuiRect* from);
Widget* toward(const FocusNode& n, const GuiRect& start, Way way, const FocusNode* skip, Widget* focused, int code, const GuiRect* from) {
    const Way against{way.across, !way.up};
    const auto after = [&](int a, int b) { return way.up ? a > b : b > a; };
    std::vector<const FocusNode*> found;
    for (const FocusNode& c : n.children) {  // nextFocusPathInDirection: 같은 줄에 있는 것부터
        const GuiRect r = rectOf(c);
        if (&c == skip || std::max(near(r, !way.across), near(start, !way.across)) > std::min(far(r, !way.across), far(start, !way.across))) continue;
        const int a = side(r, against), b = side(start, against);
        if (after(a, b) || (a == b && after(side(r, way), side(start, way)))) found.push_back(&c);
    }
    std::stable_sort(found.begin(), found.end(), [&](const FocusNode* a, const FocusNode* b) {
        const GuiRect x = rectOf(*a), y = rectOf(*b);
        const int p = side(x, against), q = side(y, against);
        return p != q ? after(q, p) : near(x, !way.across) < near(y, !way.across);
    });
    for (const FocusNode* c : found) if (Widget* w = advance(*c, focused, code, false, from)) return w;
    std::vector<std::pair<std::int64_t, const FocusNode*>> vague;  // nextFocusPathVaguelyInDirection: 그쪽에 있는 가까운 것
    const auto middle = [&](const GuiRect& r) { return (near(r, !way.across) + far(r, !way.across)) / 2; };
    for (const FocusNode& c : n.children) {
        const GuiRect r = rectOf(c);
        if (&c == skip || !after(side(r, against), side(start, way))) continue;
        const std::int64_t dx = side(r, against) - side(start, way), dy = middle(r) - middle(start);
        vague.push_back({dx * dx + dy * dy, &c});
    }
    std::stable_sort(vague.begin(), vague.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& c : vague) if (Widget* w = advance(*c.second, focused, code, false, from)) return w;
    return nullptr;
}
Widget* advance(const FocusNode& n, Widget* focused, int code, bool back, const GuiRect* from) {
    if (n.leaf) return n.leaf->enabled() && n.leaf->focusable && n.leaf != focused ? n.leaf : nullptr;
    if (!n.active) return nullptr;
    const auto held = std::find_if(n.children.begin(), n.children.end(), [&](const FocusNode& c) { return c.holds(focused); });
    const FocusNode* in = held == n.children.end() || (held->leaf && !held->leaf->focusable) ? nullptr : &*held;  // 막대를 쥔 두루마리는 초점이 없는 것과 같다
    if (code == 9 && !n.inside) {
        if (in) return nullptr;
        back = false;
    }
    if (!in && n.entry) return n.entry;
    if (in) if (Widget* w = advance(*in, focused, code, back, from)) return w;
    if (code == 9) {
        std::vector<const FocusNode*> sorted;
        for (const FocusNode& c : n.children) sorted.push_back(&c);
        const auto order = [](const FocusNode* c) { return c->leaf && !c->tab ? c->leaf->tabGroup : c->tab; };
        std::stable_sort(sorted.begin(), sorted.end(), [&](const FocusNode* a, const FocusNode* b) { return order(a) < order(b); });
        const int count = int(sorted.size());
        int i = in ? int(std::find(sorted.begin(), sorted.end(), in) - sorted.begin()) + (back ? -1 : 1) : back ? count - 1 : 0;
        for (; i >= 0 && i < count; i += back ? -1 : 1) if (Widget* w = advance(*sorted[i], focused, code, back, nullptr)) return w;
        return nullptr;
    }
    const Way way{code == 1073741903 || code == 1073741904, code == 1073741903 || code == 1073741905};
    if (in) {
        const GuiRect start = edgeOf(*in, focused, way);
        Widget* w = toward(n, start, way, in, focused, code, &start);
        return w || !n.trap ? w : focused;
    }
    const GuiRect start = from ? *from : edgeOf(n, nullptr, {way.across, !way.up});
    return toward(n, start, way, nullptr, focused, code, from);
}
}
Widget* nextFocus(const FocusNode& root, Widget* focused, int code, bool back) { return advance(root, focused, code, back, nullptr); }

FocusNode WidgetScreen::focusTree() {
    FocusNode root{nullptr, {0, 0, width, height}};
    for (auto& w : children) root.children.push_back({w.get()});
    return root;
}
Widget* WidgetScreen::nextFocus(int code, bool reverse) { return mc::nextFocus(focusTree(), focus, code, reverse); }
#else
Widget* WidgetScreen::nextFocus(int code, bool reverse) {
    Widget* best = nullptr;
    if (code == 9) {
        // Tab 순서가 같은 위젯은 등록 순서대로 돈다.
        auto order = [reverse](Widget* w, int i) {
            return reverse ? std::make_pair(-std::int64_t(w->tabGroup), -i) : std::make_pair(std::int64_t(w->tabGroup), i);
        };
        int current = 0;
        while (current < int(children.size()) && children[current].get() != focus) ++current;
        int index = 0;
        for (int i = 0; i < int(children.size()); ++i) {
            auto w = children[i].get();
            if (!w->enabled() || !w->focusable || (focus && order(w,i) <= order(focus,current))) continue;
            if (!best || order(w,i) < order(best,index)) best = w, index = i;
        }
        return best;
    }
    bool horizontal = code == 1073741903 || code == 1073741904;
    bool positive = code == 1073741903 || code == 1073741905;
    // 진행 축을 양의 방향으로 통일한 뒤 직선상 후보, 대각선 후보 순으로 고른다.
    auto project = [&](GuiRect r) {
        if (!horizontal) r = {r.y,r.x,r.h,r.w};
        if (!positive) r.x = 1 - r.right();
        return r;
    };
    auto from = project(focus ? focus->box : GuiRect{0,0,width,height});
    if (!focus) --from.x, from.w = 1;
    std::tuple<int,std::int64_t,int> score{};
    for (auto& child : children) {
        auto w = child.get();
        if (w == focus || !w->enabled() || !w->focusable) continue;
        auto r = project(w->box);
        decltype(score) rank;
        if (r.y < from.bottom() && from.y < r.bottom() && (r.x > from.x || (r.x == from.x && r.w > from.w))) {
            rank = {0,r.x,r.y};
        } else if (r.x >= from.right()) {
            std::int64_t dx = r.x - from.right() + 1;
            std::int64_t dy = (r.y + r.bottom() - 1) / 2 - (from.y + from.bottom() - 1) / 2;
            rank = {1,dx*dx + dy*dy,0};
        } else continue;
        if (!best || rank < score) best = w, score = rank;
    }
    return best;
}
#endif
bool WidgetScreen::key(const KeyPress& e) {
    if (e.key == 41 && escapeCloses) { close(); return true; }
    bool nav = e.code == 9 || (e.code >= 1073741903 && e.code <= 1073741906);
    if (focus && nav) focus->keyboardFocus = true;
    if (focus && focus->key(e)) return true;
    if (nav) {
        auto next = nextFocus(e.code, e.mods.shift());
        if (!next && e.code == 9) { setFocus(nullptr); next = nextFocus(e.code, e.mods.shift()); }
        if (next) {
            if (e.key == 82 || (e.key == 43 && e.mods.shift())) {
                auto list = dynamic_cast<SelectionList*>(next);
                if (list && list->selected < 0 && list->count) list->selected = list->count - 1;
            }
            setFocus(next, true, e.code == 9);
        }
    }
    return false;
}
void WidgetScreen::initialFocus() {
    if (!focus) if (Widget* first = nextFocus(9, false)) setFocus(first, true, MC >= 260400 || host.input == InputType::Tab);
}
bool WidgetScreen::keyUp(const KeyPress& e) { return focus && focus->keyUp(e); }
bool WidgetScreen::typed(std::uint32_t c) { return focus && focus->typed(c); }
void WidgetScreen::preedit(const std::optional<Preedit>& e) { if (focus) focus->preedit(e); }
std::optional<GuiRect> WidgetScreen::textArea() const { return focus ? focus->textArea() : std::nullopt; }

Button::Button(ScreenHost& h, GuiRect b, Component text, std::function<void()> press)
    : Widget(h, b, std::move(text)), onPress(std::move(press)) {}
void Button::showKey(int i, bool choosing) {
    const auto& bindings = host.options.keys;
    auto text = bindings.display(i, *host.language);
    auto surround = [&](bool selecting) {
        text.style.color = 0xffffff;
        if (selecting) text.style.underlined = true;
        auto result = Component::literal(selecting ? "> " : "[ ");
        result.style.color = 0xffff55;
        result.extra.push_back(std::move(text));
        result.extra.push_back(Component::literal(selecting ? " <" : " ]"));
        text = std::move(result);
    };
    tooltip.reset();
    auto conflicts = bindings.conflicts(i);
    if (!conflicts.empty()) {
        Component list;
        for (int other : conflicts) {
            if (!list.extra.empty()) list.extra.push_back(Component::literal(", "));
            list.extra.push_back(Component::translatable(bindings[other].name));
        }
        tooltip = Component::translatable("controls.keybinds.duplicateKeybinds", {std::move(list)});
        surround(false);
    }
    if (choosing) surround(true);
    message = std::move(text);
}
void Button::activate(InputMods mods) {
    if (onPressWithMods) onPressWithMods(mods);
    else if (onPress) onPress();
}
bool Button::pressed(const MousePress& e) {
    if (!Widget::pressed(e)) return false;
    activate(e.mods);
    return true;
}
bool Button::key(const KeyPress& e) {
    if (!enabled() || !selection(e)) return false;
    clickSound();
    activate(e.mods);
    return true;
}
void Button::render(GuiGraphics& g, int, int, float) {
    if (hovered) g.cursor = active ? 11 : 10;
    bool hot = highlight.value_or(highlighted());
    if (kind == Link) {
        auto text = message;
        if (hot && !text.style.underlined) text.style.underlined = true;
        g.text(text, box.x, box.y, white(std::ceil(alpha * 255) / 255));
        return;
    }
    const auto& id = !active && hot && !spriteDisabledHighlighted.empty() ? spriteDisabledHighlighted :
        !active && !spriteDisabled.empty() ? spriteDisabled : hot && !spriteHighlighted.empty() ? spriteHighlighted : sprite;
    if (kind == Image) {
        g.sprite(id, box.x, box.y, box.w, box.h);
        return;
    }
    g.sprite(!active ? "widget/button_disabled" : hot ? "widget/button_highlighted" : "widget/button",
             box.x, box.y, box.w, box.h, white(alpha));
    if (kind == Normal) widgets::scrollingText(g, message, box, labelColor(*this), now());
    else {
        int center = box.x + box.w / 2;
        if (!iconOnly) scrolling(g, message, {box.x+2,box.y,box.w-iconWidth-6,box.h}, labelColor(*this), now(), center);
        g.sprite(id, iconOffsetX + (iconOnly ? center - iconWidth / 2 : box.right() - iconWidth - 2), iconOffsetY + box.y + box.h / 2 - iconHeight / 2,
                 iconWidth, iconHeight, white(alpha));
    }
}

Checkbox::Checkbox(ScreenHost& h, GuiRect b, Component text, bool checked, std::function<void(bool)> change)
    : Button(h,b,std::move(text)), selected(checked), onChange(std::move(change)) {
    if (h.font && h.language) {
        box.w = std::min(b.w, 21 + widgets::width(h, message));
        lines = h.font->split(flatten(message, *h.language), box.w);
        if (lines.size() > 2) lines.resize(2);
    }
    box.h = std::max(17, int(lines.size()) * 9);
}
void Checkbox::activate(InputMods) {
    selected = !selected;
    if (onChange) onChange(selected);
}
void Checkbox::render(GuiGraphics& g, int, int, float) {
    if (hovered) g.cursor = active ? 11 : 10;
    const bool hot = MC >= 260400 ? highlighted() : focused;
    g.sprite(selected ? (hot ? "widget/checkbox_selected_highlighted" : "widget/checkbox_selected")
                      : (hot ? "widget/checkbox_highlighted" : "widget/checkbox"), box.x, box.y, 17, 17, white(alpha));
    int y = box.y + 8 - int(lines.size()) * 9 / 2;
    for (const auto& line : lines) { g.text(line, box.x + 21, y, white(alpha)); y += 9; }
}
CycleButton::CycleButton(ScreenHost& h, GuiRect b, Component text, std::vector<Component> choices, int initial, std::function<void(int)> change)
    : Button(h,b,std::move(text)), values(std::move(choices)), index(initial), onChange(std::move(change)) {}
void CycleButton::activate(InputMods mods) {
    int n = int(values.size());
    if (!n) return;
    index = (index + (mods.shift() ? n - 1 : 1)) % n;
    if (onChange) onChange(index);
}
bool CycleButton::scrolled(double, double, double, double dy) {
    if (dy) activate({dy > 0 ? 1 : 0});
    return true;
}
void CycleButton::render(GuiGraphics& g, int x, int y, float t) {
    if (index < 0 || index >= int(values.size())) return;
    Component label = std::exchange(message, caption());
    Button::render(g,x,y,t);
    message = std::move(label);
}
Component CycleButton::caption() const {
    return valueOnly ? values.at(index) : Component::translatable("options.generic_value", {message, values.at(index)});
}
void Screen::place(Widget& w, const GuiRect& to) { w.box = to; }
Slider::Slider(ScreenHost& h, GuiRect b, Component text, double initial, std::function<void(double)> change)
    : Widget(h,b,std::move(text)), value(initial), onChange(std::move(change)) {}
void Slider::setFocused(bool state) {
    Widget::setFocused(state);
#if MC >= 260400
    if (!state) adjusting = false;
    else if (host.input == InputType::Mouse || host.input == InputType::Tab) adjusting = true;
#else
    adjusting = state && (!keyboardFocus || tabFocus);
#endif
}
void Slider::update(double v) {
    v = std::clamp(v,0.,1.);
    if (v == value) return;
    value = v;
    if (onChange) onChange(value);
}
bool Slider::pressed(const MousePress& e) {
    dragging = enabled() && contains(e.x,e.y) && dragged(e,0,0);
    return dragging;
}
bool Slider::released(const MousePress& e) {
    if (e.button != 1) return false;
    dragging = false;
    clickSound();
    return true;
}
bool Slider::dragged(const MousePress& e, double, double) {
    if (e.button != 1) return false;
    update((e.x - box.x - 4) / std::max(1,box.w - 8));
    return true;
}
bool Slider::key(const KeyPress& e) {
    if (selection(e)) { adjusting = !adjusting; return true; }
    if (!adjusting || (e.key != 80 && e.key != 79)) return false;
    update(value + (e.key == 80 ? -1.f : 1.f) / float(std::max(1,box.w - 8)));
    return true;
}
void Slider::render(GuiGraphics& g, int, int, float) {
    if (hovered) g.cursor = !active ? 10 : dragging ? 7 : 11;
    const bool keys = MC < 260400 || host.byKeys();
    g.sprite(active && focused && !adjusting && keys ? "widget/slider_highlighted" : "widget/slider", box.x, box.y, box.w, box.h, white(alpha));
    g.sprite(active && (hovered || (adjusting && keys)) ? "widget/slider_handle_highlighted" : "widget/slider_handle",
             box.x + int(value * (box.w - 8)), box.y, 8, box.h, white(alpha));
    widgets::scrollingText(g, message, box, labelColor(*this), now());
}
}  // namespace mc
