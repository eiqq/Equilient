#include "widgets.h"
#include "chat_link.h"

#include <algorithm>

namespace mc {
namespace {

bool sameLabel(const Component& a, const Component& b) {
    return a.type == b.type && a.text == b.text && a.fallback == b.fallback && a.object == b.object &&
           a.style == b.style && std::equal(a.with.begin(), a.with.end(), b.with.begin(), b.with.end(), sameLabel) &&
           std::equal(a.extra.begin(), a.extra.end(), b.extra.begin(), b.extra.end(), sameLabel);
}

void ellipsis(Font& font, StyledText& line, int width, const Style& style) {
    width -= font.width({{{}, U"..."}});
    StyledText prefix;
    for (const auto& run : line) {
        prefix.push_back(run);
        if (font.width(prefix) <= width) continue;
        auto& text = prefix.back().text;
        std::size_t low = 0, high = text.size();
        while (high - low > 1) {
            auto middle = (low + high) / 2;
            text.assign(run.text, 0, middle);
            if (font.width(prefix) <= width) low = middle;
            else high = middle;
        }
        text.resize(low);
        if (!low) prefix.pop_back();
        break;
    }
    prefix.push_back({style, U"..."});
    line.swap(prefix);
}


int barHeight(const ScrollArea& area) {
    int h = area.box.h;
    int scaled = int(float(h * h) / float(std::max(1, area.contentHeight)));
    return std::min(std::max(scaled, 32), MC >= 260400 ? std::max(h - 8, 32) : h - 8);
}

int barX(const ScrollArea& area) {
    if (area.scrollbarX >= 0) return area.scrollbarX;
    if (const auto* list = dynamic_cast<const SelectionList*>(&area)) return list->rowBox(list->columns - 1).right() + 8;
    return area.box.right();
}

void separator(GuiGraphics& g, bool inWorld, bool top, int x, int y, int width) {
    auto path = inWorld ? (top ? "minecraft:textures/gui/inworld_header_separator.png" : "minecraft:textures/gui/inworld_footer_separator.png")
                        : (top ? "minecraft:textures/gui/header_separator.png" : "minecraft:textures/gui/footer_separator.png");
    g.blit(path, x, y, x + width, y + 2, 0, float(width) / 32, 0, 1);
}

}  // namespace

TextLabel::TextLabel(ScreenHost& h, GuiRect b, Component text, bool wrap, bool canFocus)
    : Widget(h, b, std::move(text)), wrapped(wrap || canFocus) {
    focusable = active = fillBackground = showBorder = canFocus;
    padding = canFocus ? 4 : 0;
    alignment = canFocus ? .5f : 0.f;
    if (box.w <= 0) box.w = widgets::width(h, message) + 2 * padding;
    if (h.font && h.language) refresh(*h.font, *h.language);
    if (box.h <= 0) box.h = int(lines.size()) * lineHeight + 2 * padding;
}

void TextLabel::refresh(Font& font, const Language& language) {
    const int w = std::max(0, box.w - padding * 2);
    if (face == &font && lang == &language && wrapWidth == w && wasWrapped == wrapped &&
        cachedMaxRows == maxRows && sameLabel(message, cached)) return;
    face = &font;
    lang = &language;
    cached = message;
    wrapWidth = w;
    wasWrapped = wrapped;
    cachedMaxRows = maxRows;
    auto parts = flatten(message, language);
    if (wrapped) {
        lines = font.split(std::move(parts), w);
        if (maxRows > 0 && int(lines.size()) > maxRows) {
            lines.resize(maxRows);
            ellipsis(font, lines.back(), font.width(lines.back()), message.style);
        }
    } else {
        lines.resize(1);
        lines.front() = visualOrder(parts);
        if (font.width(lines.front()) > w) ellipsis(font, lines.front(), w, {});
    }
    widths.clear();
    for (const auto& line : lines) widths.push_back(font.width(line));
}

int TextLabel::lineX(int i) const {
    return box.x + padding + int(float(wrapWidth) * alignment) - int(float(widths[i]) * alignment);
}

bool TextLabel::pressed(const MousePress& e) {
    if (!enabled() || e.button != 1 || !contains(e.x, e.y)) return false;
    if (onClick && host.font && host.language) {
        refresh(*host.font, *host.language);
        if (const auto* s = styleAt(*host.font, int(e.x), int(e.y), clickable)) return onClick(*s, e.mods.shift());
    }
    return true;
}

const Style* TextLabel::styleAt(Font& font, int x, int y, bool (*wanted)(const Style&)) const {
    const Style* out = nullptr;
    int top = box.y + (wrapped ? padding : (box.h - 9) / 2);
    for (int i = 0; i < int(lines.size()); ++i, top += lineHeight)
        if (const auto* s = font.under(lines[i], lineX(i), top, {float(x), float(y)}, wanted)) out = s;
    return out;
}

bool TextLabel::key(const KeyPress& e) {
    if (!enabled() || !onClick || !host.language || (e.key != 40 && e.key != 44 && e.key != 88)) return false;
    for (const auto& part : flatten(message, *host.language))
        if (part.style.clickEvent) return onClick(part.style, e.mods.shift());
    return false;
}

void TextLabel::render(GuiGraphics& g, int x, int y, float) {
    refresh(g.font, g.language);
    auto opacity = std::uint32_t(alpha * 255) << 24;
    if (fillBackground) g.fill(box.x + 1, box.y, box.right(), box.bottom(), opacity);
    if ((focused && focusable) || showBorder) g.outline(box.x, box.y, box.w, box.h, opacity | (focused ? 0xffffff : 0xa0a0a0));
    int top = box.y + (wrapped ? padding : (box.h - 9) / 2);
    for (int i = 0; i < int(lines.size()); ++i, top += lineHeight) {
        int left = lineX(i);
        g.text(lines[i], left, top, (std::uint32_t(float(color >> 24) * alpha) << 24) | (color & 0xffffff), shadow);
    }
    if (!hovered) return;
    if (const auto* s = styleAt(g.font, x, y, hoverable)) chatHover(g, *s, x, y);
    if (onClick && styleAt(g.font, x, y, clickable)) g.cursor = 11;
}

ScrollArea::ScrollArea(ScreenHost& h, GuiRect b, int height) : Widget(h, b), contentHeight(height) {}
double ScrollArea::maxScroll() const { return std::max(0, contentHeight - box.h); }
void ScrollArea::setScroll(double amount) { scroll = std::clamp(amount, 0., maxScroll()); }

bool ScrollArea::hitTest(double x, double y) const {
    return contains(x, y) || (y >= box.y && y < box.bottom() && x >= barX(*this) && x < barX(*this) + 6);
}

bool ScrollArea::pressed(const MousePress& e) {
    if (!enabled() || e.button != 1 || !hitTest(e.x, e.y)) return false;
    int left = barX(*this);
    scrolling = maxScroll() > 0 && e.x >= left && e.x <= left + 6;
    return true;
}

bool ScrollArea::dragged(const MousePress& e, double dx, double dy) {
    if (!scrolling) return Widget::dragged(e, dx, dy);
    if (e.y < box.y) setScroll(0);
    else if (e.y > box.bottom()) setScroll(maxScroll());
    else setScroll(scroll + dy * (MC >= 260400 ? std::max(1., maxScroll()) / std::max(1, box.h - barHeight(*this)) : std::max(1., maxScroll() / (box.h - barHeight(*this)))));
    return true;
}

bool ScrollArea::released(const MousePress& e) {
    if (e.button == 1) scrolling = false;
    return Widget::released(e);
}

bool ScrollArea::scrolled(double, double, double, double dy) {
    if (!visible || (MC >= 260400 && maxScroll() <= 0)) return false;
    setScroll(scroll - dy * scrollRate);
    return true;
}

bool ScrollArea::key(const KeyPress& e) {
    if (e.key != 81 && e.key != 82) return false;
    double old = scroll;
    setScroll(scroll + (e.key == 81 ? scrollRate : -scrollRate));
    return old != scroll;
}

void ScrollArea::drawScrollbar(GuiGraphics& g, int mx, int my) {
    int limit = int(maxScroll());
    if (!limit) return;
    int x = barX(*this), h = barHeight(*this);
    int y = box.y + int(scroll) * (box.h - h) / limit;
    if (mx >= x && mx < x + 6 && my >= box.y && my < box.bottom()) g.cursor = scrolling ? 8 : 11;
    g.sprite("widget/scroller_background", x, box.y, 6, box.h);
    g.sprite("widget/scroller", x, y, 6, h);
}

void ScrollArea::render(GuiGraphics& g, int x, int y, float t) {
    setScroll(scroll);
    if (border) g.sprite((MC >= 260400 ? highlighted() : focused) ? "widget/text_field_highlighted" : "widget/text_field", box.x, box.y, box.w, box.h);
    g.enableScissor(box.x + 1, box.y + 1, box.right() - 1, box.bottom() - 1);
    g.push();
    g.translate(0, -float(scroll));
    if (drawContents) drawContents(g, x, y, t);
    g.pop();
    g.disableScissor();
    drawScrollbar(g, x, y);
}

SelectionList::SelectionList(ScreenHost& h, GuiRect b, int n, int height, int w)
    : ScrollArea(h, b), count(0), rowHeight(std::max(1, height)), rowWidth(w) {
    scrollRate = rowHeight / 2;
    setCount(n);
}

void SelectionList::setCount(int n) {
    count = std::max(0, n);
    focusable = count > 0;
    contentHeight = fullHeight();
    setScroll(scroll);
    if (selected >= count) select(-1);
}

GuiRect SelectionList::rowBox(int i) const {
    const int across = columns * rowWidth + (columns - 1) * kGap;
    return {box.x + box.w / 2 - across / 2 + i % columns * (rowWidth + kGap), box.y + 2 + headerHeight - int(scroll) + i / columns * rowHeight, rowWidth, rowHeight};
}

int SelectionList::rowAt(double x, double y) const {
    const auto first = rowBox(0);
    const int across = int(x) - first.x, column = across / (rowWidth + kGap);
    if (!contains(x, y) || across < 0 || column >= columns || across % (rowWidth + kGap) >= rowWidth || int(y) < first.y) return -1;
    int i = (int(y) - first.y) / rowHeight * columns + column;
    return i < count ? i : -1;
}

void SelectionList::ensureVisible(int i) {
    if (i < 0 || i >= count) return;
    int top = rowBox(i).y - box.y - 2;
    if (top < 0) setScroll(scroll + top);
    int bottom = rowBox(i).bottom() + 2 - box.bottom();
    if (bottom > 0) setScroll(scroll + bottom);
}

void SelectionList::select(int i) {
    if (i < 0 || i >= count) i = -1;
    int old = selected;
    selected = i;
    if (i >= 0 && (byKeys() || rowBox(i).y + 2 < box.y || rowBox(i).bottom() - 2 > box.bottom())) ensureVisible(i);
    if (old != i && onSelect) onSelect(i);
}

void SelectionList::setFocused(bool state) {
    Widget::setFocused(state);
    if (state && keyboardFocus && count) select(selected < 0 ? 0 : selected);
}

bool SelectionList::pressed(const MousePress& e) {
    if (!enabled() || !hitTest(e.x, e.y)) return false;
    keyboardFocus = false;
    if (ScrollArea::pressed(e) && scrolling) return true;
#if MC >= 260400
    if (e.button != 1) return false;
#endif
    const int i = rowAt(e.x, e.y);
    if (i < 0) return false;
    if (!onClick || onClick(i, e)) select(i);
    return true;
}

bool SelectionList::key(const KeyPress& e) {
    if (!enabled() || !count || e.key < 79 || e.key > 82) return false;
    int next = -1;
    if (e.key == 81) next = selected + 1;
    if (e.key == 82) next = selected < 0 ? count - 1 : selected - 1;
    if (columns > 1 && selected >= 0) {
        next = selected + (e.key == 79 ? 1 : e.key == 80 ? -1 : e.key == 81 ? columns : -columns);
        if (e.key == 81 && next >= count && selected / columns < (count - 1) / columns) next = count - 1;  // 마지막 줄이 덜 찼다
    }
    keyboardFocus = true;
    select(next);
    return next >= 0 && next < count;
}

void SelectionList::render(GuiGraphics& g, int x, int y, float t) {
    contentHeight = fullHeight();
    setScroll(scroll);
    hoveredRow = enabled() && (MC < 260400 || !host.byKeys()) ? rowAt(x, y) : -1;
    if (background) {
        int u = box.right(), v = box.bottom() + int(scroll);
        g.blit(inWorld ? "minecraft:textures/gui/inworld_menu_list_background.png" : "minecraft:textures/gui/menu_list_background.png",
               box.x, box.y, box.right(), box.bottom(), float(u) / 32, float(u + box.w) / 32, float(v) / 32, float(v + box.h) / 32);
    }
    g.enableScissor(std::clamp(box.x, 0, g.width()), std::clamp(box.y, 0, g.height()),
                    std::clamp(box.right(), 0, g.width()), std::clamp(box.bottom(), 0, g.height()));
    // 경계에 걸친 행까지 바닐라의 순서대로 낸다.
    int first = std::max(0, (box.y - rowBox(0).y - 1) / rowHeight) * columns;
    for (int i = first; i < count; ++i) {
        auto r = rowBox(i);
        if (r.y > box.bottom()) break;
        if (showSelection && (selected == i || (MC >= 260400 && hoveredRow == i))) {  // 26.4: 마우스가 가리킨 줄도 테를 두른다
            g.fill(r.x, r.y, r.right(), r.bottom(), focused && selected == i ? 0xffffffff : 0xff808080);
            g.fill(r.x + 1, r.y + 1, r.right() - 1, r.bottom() - 1, 0xff000000);
        }
        if (drawRow) drawRow(g, i, r, x, y, t);
    }
    g.disableScissor();
    if (separators) {
        separator(g, inWorld, true, box.x, box.y - 2, box.w);
        separator(g, inWorld, false, box.x, box.bottom(), box.w);
    }
    drawScrollbar(g, x, y);
}

TabBar::TabBar(ScreenHost& h, GuiRect b, std::vector<Component> labels, int initial, std::function<void(int)> change)
    : Widget(h, b), tabs(std::move(labels)), selected(initial), onChange(std::move(change)) {
    if (box.h <= 0) box.h = 24;
    focusable = !tabs.empty();
}

GuiRect TabBar::tabBox(int index) const {
    int span = std::max(0, std::min(400, box.w) - 28);
    int w = (span / std::max(1, int(tabs.size())) + 1) & ~1;
    int left = ((box.w - span) / 2 + 1) & ~1;
    return {box.x + left + w * index, box.y, w, box.h};
}

bool TabBar::hitTest(double x, double y) const {
    return !tabs.empty() && y >= box.y && y < box.bottom() && x >= tabBox(0).x && x < tabBox(int(tabs.size()) - 1).right();
}

void TabBar::choose(int i) {
    if (i == selected || i < 0 || i >= int(tabs.size())) return;
    selected = i;
    clickSound();
    if (onChange) onChange(i);
}

bool TabBar::pressed(const MousePress& e) {
    if (!enabled() || e.button != 1 || !hitTest(e.x, e.y)) return false;
    auto first = tabBox(0);
    choose((int(e.x) - first.x) / first.w);
    return true;
}

bool TabBar::key(const KeyPress& e) {
    int n = int(tabs.size());
    if (!enabled() || !n) return false;
    if (e.mods.control()) {
        if (e.code >= '0' && e.code <= '9') choose(std::min((e.code - '0' + 9) % 10, n - 1));
        else if (e.key >= 89 && e.key <= 98) choose(std::min(e.key - 89, n - 1));
        else if (e.key == 43 && selected >= 0) choose((selected + (e.mods.shift() ? n - 1 : 1)) % n);
        else return false;
        return true;
    }
    if (!focused || (e.key != 79 && e.key != 80)) return false;
    int next = selected + (e.key == 79 ? 1 : -1);
    if (next < 0 || next >= n) return false;
    choose(next);
    return true;
}

void TabBar::render(GuiGraphics& g, int x, int y, float) {
    if (tabs.empty()) return;
    separator(g, false, true, box.x, box.bottom() - 2, tabBox(0).x - box.x);
    separator(g, false, true, tabBox(int(tabs.size()) - 1).right(), box.bottom() - 2, box.w);
    for (int i = 0; i < int(tabs.size()); ++i) {
        auto r = tabBox(i);
        bool current = i == selected;
        bool hot = (focused && current && (MC < 260400 || host.byKeys())) || (hovered && x >= r.x && x < r.right() && y >= r.y && y < r.bottom());
        if (hovered && x >= r.x && x < r.right()) g.cursor = active ? 11 : 10;
        g.sprite(current ? (hot ? "widget/tab_selected_highlighted" : "widget/tab_selected")
                         : (hot ? "widget/tab_highlighted" : "widget/tab"), r.x, r.y, r.w, r.h);
        if (current) {
            g.blit("minecraft:textures/gui/menu_background.png", r.x + 2, r.y + 2, r.right() - 2, r.bottom(),
                   0, float(r.w - 4) / 32, 0, float(r.h - 2) / 32);
            int w = std::min(widgets::width(host, tabs[i]), r.w - 4);
            int left = r.x + (r.w - w) / 2;
            g.fill(left, r.bottom() - 2, left + w, r.bottom() - 1, active ? 0xffffffff : 0xffa0a0a0);
        } else r.y += 3, r.h -= 3;
        widgets::scrollingText(g, tabs[i], r, active ? 0xffffffff : 0xffa0a0a0, now(), 1);
    }
}

}  // namespace mc
