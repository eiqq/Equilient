#include "widgets.h"
#include <algorithm>
#include <cmath>
#include <climits>

namespace mc {
namespace {
using Units = std::u16string_view;
bool high(char16_t c) { return c >= 0xd800 && c <= 0xdbff; }
bool low(char16_t c) { return c >= 0xdc00 && c <= 0xdfff; }
bool pairAt(Units s, int i) { return i > 0 && i < int(s.size()) && high(s[i-1]) && low(s[i]); }
bool allowed(std::uint32_t c) { return c >= 32 && c != 127 && c != 167; }
bool space(char16_t c) {
    return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == 0x1680 || c == 0x3000 ||
           (c >= 0x2000 && c <= 0x200a && c != 0x2007) || c == 0x2028 || c == 0x2029 || c == 0x205f;
}
std::u32string points(Units s) {
    std::u32string result;
    result.reserve(s.size());
    for (int i = 0; i < int(s.size()); ++i) {
        char32_t c = s[i];
        if (pairAt(s,i+1)) c = 0x10000 + (c - 0xd800) * 1024 + s[++i] - 0xdc00;
        else if (c >= 0xd800 && c <= 0xdfff) c = 0xfffd;
        result.push_back(c);
    }
    return result;
}
StyledText plain(Units s) { return {{{},points(s)}}; }
int width(Font* f, Units s) { return f && !s.empty() ? f->width(plain(s)) : 0; }

// 폭을 재는 순서대로 글리프가 아틀라스에 붙는다. 처음 안 맞는 글자까지만 읽는다.
int fit(Font* font, Units s, int pixels, bool backwards = false) {
    if (!font || s.empty()) return int(s.size());
    int n = 0, bound = 0, size = int(s.size());
    StyledText one(1), prefix(1);
    while (n < size) {
        int units = 1 + int(pairAt(s,backwards ? size-n-1 : n+1));
        int i = backwards ? size-n-units : n;
        char32_t c = s[i];
        if (units == 2) c = 0x10000+(c-0xd800)*1024+s[i+1]-0xdc00;
        else if (low(s[i]) || high(s[i])) c = 0xfffd;
        one.front().text.assign(1,c);
        prefix.front().text.push_back(c);
        bound += font->width(one);
        // 소수 폭이 있으면 글자별 올림의 합이 실제 폭보다 크다.
        if (bound > pixels && (bound = font->width(prefix)) > pixels) break;
        n += units;
    }
    return n;
}
void border(GuiGraphics& g, GuiRect b, bool focused) {
    g.sprite(focused ? "widget/text_field_highlighted" : "widget/text_field", b.x,b.y,b.w,b.h);
}
void cursorBar(GuiGraphics& g, int x, int y, std::uint32_t color) { g.fill(x,y-1,x+1,y+10,color); }
}

std::string widgets::utf8(std::u16string_view s) {
    std::string result;
    result.reserve(s.size());
    for (char32_t c : points(s)) {
        if (c < 128) { result += char(c); continue; }
        if (c < 2048) result += char(192 | c >> 6);
        else {
            if (c < 65536) result += char(224 | c >> 12);
            else {
                result += char(240 | c >> 18);
                result += char(128 | ((c >> 12) & 63));
            }
            result += char(128 | ((c >> 6) & 63));
        }
        result += char(128 | (c & 63));
    }
    return result;
}
EditBox::EditBox(ScreenHost& h, GuiRect b, Component label) : Widget(h,b,std::move(label)) {}
int EditBox::displayedEnd() const {
    if (cachedFirst != first || cachedWidth != innerWidth()) {
        cachedFirst = first;
        cachedWidth = innerWidth();
        cachedEnd = first + fit(host.font, display().substr(first),innerWidth());
    }
    return cachedEnd;
}
int EditBox::textX() const {
    return box.x + (centered ? (box.w - width(host.font,Units(chars).substr(first,displayedEnd()-first))) / 2 : bordered ? 4 : 0);
}
int EditBox::screenX(int index) const {
    return box.x + (index >= 0 && index <= length() ? width(host.font,Units(chars).substr(0,index)) : 0);
}
std::string EditBox::selectedText() const {
    return widgets::utf8(Units(chars).substr(std::min(mark,pos),std::abs(mark-pos)));
}
void EditBox::reveal(int index) {
    first = std::min(first,length());
    int end = displayedEnd();
    if (index == first) first -= fit(host.font,display(),innerWidth(),true);
    if (index > end) first += index-end;
    else if (index <= first) first = index;
    first = std::clamp(first,0,length());
}
void EditBox::moveCursorTo(int index, bool extend) {
    pos = std::clamp(index,0,length());
    reveal(pos);
    if (!extend) setHighlightPos(pos);
}
void EditBox::setHighlightPos(int index) {
    mark = std::clamp(index,0,length());
    if (!multi) reveal(mark);
}
void EditBox::setMaxLength(int n) {
    limit = std::max(0,n);
    if (length() > limit) replace(chars.substr(0,limit),std::min(pos,limit));
}
void EditBox::changed() { if (responder) responder(content); }
bool EditBox::replace(std::u16string text, int at) {
    if (!accepts(text)) return false;
    auto encoded = widgets::utf8(text);
    if (filter && !filter(encoded)) return false;
    chars = std::move(text);
    if (masked) mask.assign(chars.size(),u'*');
    content = std::move(encoded);
    cachedFirst = -1;
    if (multi) { pos = mark = at; changed(); }
    else { moveCursorTo(at); changed(); }
    return true;
}
void EditBox::setValue(const std::string& text) {
    auto copy = utf16(text);
    if (int(copy.size()) > limit) copy.resize(limit);
    int end = int(copy.size());
    replace(std::move(copy),end);
}
void EditBox::insertText(const std::string& text) {
    int start = std::min(pos,mark), count = std::abs(pos-mark);
    int room = limit - length() + (multi ? 0 : count);
    if ((!multi && room <= 0) || (multi && text.empty() && count == 0)) return;
    auto add = utf16(text);
    add.erase(std::remove_if(add.begin(),add.end(),[this](char16_t c){ return !allowed(c) && !(multi && c == '\n'); }),add.end());
    if (int(add.size()) > room) add.resize(room - int(!multi && pairAt(add,room)));
    auto textCopy = chars;
    textCopy.replace(start,count,add);
#if MC >= 260400  // canChangeValueTo: 한도가 없어도 잰다. 재는 순서대로 글리프가 글자판에 붙는다
    if (const int w = multi ? 0 : width(host.font,textCopy); w > maxPixels && w > width(host.font,chars)) return;
#endif
    replace(std::move(textCopy),start + int(add.size()));
}
int EditBox::word(int from, int dir) const {
    auto blank = [&](int i){ return multi ? space(chars[i]) : chars[i] == ' '; };
    if (multi && length()) from = std::min(from,length()-1);
    if (dir < 0) {
        while (from && blank(from-1)) --from;
        while (from && !blank(from-1)) --from;
    } else {
        while (from < length() && !blank(from)) ++from;
        while (from < length() && blank(from)) ++from;
    }
    return from;
}
void EditBox::setFocused(bool state) {
    if (!canLoseFocus && !state) return;
#if MC >= 260400
    if (!multi && state != focused) editing = !state || !keyboardFocus || tabFocus;  // nextFocusPath: 화살표로 왔으면 아직 쓰지 않는다
    if (state && !focused && editing && host.lastPreedit) preedit(host.lastPreedit);
#else
    if (state && !focused && host.lastPreedit) preedit(host.lastPreedit);
#endif
    Widget::setFocused(state);
    if (state) focusTime = now();
    else composition.reset();
}
void EditBox::edit() {
    if (!focused || editing) return;
    editing = true;
    if (host.lastPreedit) preedit(host.lastPreedit);
}
int EditBox::clicked(double x) const {
    int at = first + fit(host.font,display().substr(first),std::min(innerWidth(),int(std::floor(x))-textX()));
    return masked && pairAt(chars,at) ? at+1 : at;
}
bool EditBox::pressed(const MousePress& e) {
    if (!enabled() || e.button != 1 || !contains(e.x,e.y)) return false;
    edit();
    int index = clicked(e.x);
    if (e.twice) {
        moveCursorTo(word(index,-1));
        moveCursorTo(word(index,1),true);
    } else moveCursorTo(index,e.mods.shift());
    return true;
}
bool EditBox::dragged(const MousePress& e, double, double) {
    if (e.button != 1) return false;
    moveCursorTo(clicked(e.x),true);
    return true;
}
bool EditBox::key(const KeyPress& e) {
    if (!enabled() || !focused) return false;
    if (!editing) {
        if (e.key != 40 && e.key != 44 && e.key != 88) return false;
        edit();
        return true;
    }
    bool ctrl = e.mods.control(), shift = e.mods.shift();
    if (ctrl && !shift && !e.mods.alt()) {
        if (e.code == 'a') { moveCursorTo(length()); setHighlightPos(0); return true; }
        if (e.code == 'c' || e.code == 'x') {
            if (masked) return true;
            if (host.copy) host.copy(selectedText());
            if (e.code == 'x' && editable) insertText("");
            return true;
        }
        if (e.code == 'v') { if (editable && host.clipboard) insertText(host.clipboard()); return true; }
    }
    if (e.code == 1073741898 || e.code == 1073741901) { moveCursorTo(e.code == 1073741898 ? 0 : length(),shift); return true; }
    bool erase = e.code == 8 || e.code == 127;
    if (!erase && e.code != 1073741903 && e.code != 1073741904) return false;
    int step = e.code == 8 || e.code == 1073741904 ? -1 : 1;
    int to = ctrl ? word(pos,step) : std::clamp(pos+step,0,length());
    if (!ctrl && !multi && pairAt(chars,to)) to += step;
    if (!erase) moveCursorTo(to,shift);
    else if (editable && (mark != pos || to != pos)) {
        int old = mark;
        if (mark == pos) mark = to;
        insertText("");
        if (mark != pos) mark = old;
    }
    return true;
}
bool EditBox::typed(std::uint32_t c) {
    if (!enabled() || !writing() || !editable || !allowed(c) || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return false;
    std::u16string s;
    if (c <= 65535) s += char16_t(c);
    else { c -= 65536; s += char16_t(0xd800 + (c >> 10)); s += char16_t(0xdc00 + (c & 1023)); }
    insertText(widgets::utf8(s));
    return true;
}
std::optional<GuiRect> EditBox::textArea() const {
    if (!enabled() || !writing() || !editable) return {};
    if (composition && imeArea.h) return imeArea;
    return caret.h ? caret : box;
}
void EditBox::preedit(const std::optional<Preedit>& e) {
    composition = e;
    if (composition && composition->text.empty()) composition.reset();
    preeditTime = now();
    imeArea = {};
}
void EditBox::drawPreedit(GuiGraphics& g) {
    if (!composition || !visible || !focused) return;
    auto s = utf32(composition->text);
    if (masked) s.assign(s.size(),U'*');
    int n = int(s.size()), at = composition->caret;
    if (at < 0 || at > n) at = n;
    int end = at + std::clamp(composition->selected,0,n-at);
    StyledText runs;
    auto part = [&](int a, int b, bool selected) {
        if (b <= a) return;
        Style style;
        style.color = 0;
        if (selected) style.underlined = true;
        runs.push_back({style,s.substr(a,b-a)});
    };
    if (at == end) part(0,n,true);
    else { part(0,at,false); part(at,end,true); part(end,n,false); }
    int w = g.font.width(runs), x = std::min(caret.x,g.width()-w), y = caret.y+14;
    if (y+9 > g.height()) y = caret.y-22;
    imeArea = {x,y,w,9};
    g.nextStratum();
    g.sprite("widget/preedit",x-5,y-5,w+10,19);
    g.text(runs,x,y,0xff000000,false);
    if ((now()-preeditTime)/300%2 == 0) cursorBar(g,x + g.font.width({{{},s.substr(0,at)}}),y,0xff000000);
}
void EditBox::render(GuiGraphics& g, int, int, float) {
    if (hovered) g.cursor = editable ? 1 : 10;
    if (bordered) border(g,box,MC >= 260400 ? writing() || highlighted() : focused);
    auto ink = editable ? color : disabledColor;
    int end = displayedEnd(), origin = textX(), x = origin, y = box.y + (bordered ? (box.h-8)/2 : 0);
    bool visibleCursor = pos >= first && pos <= end;
    auto show = [&](int start, int stop) {
        auto s = display().substr(start,stop-start);
        auto line = formatter ? formatter(widgets::utf8(s),start) : plain(s);
        g.text(line,x,y,ink,textShadow);
        return g.font.width(line);
    };
    if (end != first) x += show(first,visibleCursor ? pos : end) + 1;
    bool inserting = pos < length() || length() >= limit;
    if (!visibleCursor) x = origin + (pos > first ? box.w : 0);
    else if (inserting) --x;
    if (visibleCursor && pos < end) show(pos,end);
    if (hint && first == end && !writing()) g.text(*hint,x,y,hint->style == Style{} ? 0xff555555 : ink);
    if (!inserting && suggestion) g.text(*suggestion,x-1,y,0xff808080,textShadow);
    int selection = std::clamp(mark,first,end);
    if (selection != pos) {
        int sx = origin + width(&g.font,display().substr(first,selection-first));
        widgets::highlight(g,std::min(x,box.right()),y-1,std::min(sx-1,box.right()),y+10,invertHighlight);
    }
    if (writing() && visibleCursor && (now()-focusTime)/300%2 == 0) {
        if (inserting) cursorBar(g,x,y,ink);
        else g.text("_",x,y,ink,textShadow);
    }
    caret = {x,y,1,10};
}

MultiLineEditBox::MultiLineEditBox(ScreenHost& h, GuiRect b, Component placeholder) : EditBox(h,b,std::move(placeholder)) {
    multi = true;
    limit = INT_MAX;
    wrap();
}
bool MultiLineEditBox::accepts(const std::u16string& s) const {
    return maxLines <= 0 || !host.font || int(host.font->splitLines({{{},s}},box.w-8).size()) <= maxLines;
}
void MultiLineEditBox::wrap() {
    if (wrapWidth == box.w && !rows.empty()) return;
    rows.clear();
    wrapWidth = box.w;
    int start = 0;
    if (host.font) for (const auto& row : host.font->splitLines({{{},chars}},box.w-8)) {
        int end = start;
        for (const auto& run : row.parts) end += int(run.text.size());
        rows.emplace_back(start,end);
        start = end + (end < length() && (chars[end] == ' ' || chars[end] == '\n'));
    }
    if (rows.empty()) rows.emplace_back(0,length());
}
int MultiLineEditBox::line(int at) const {
    auto i = std::lower_bound(rows.begin(),rows.end(),at,[](const auto& r,int p){return r.second < p;});
    return std::min(int(i-rows.begin()),int(rows.size())-1);
}
void MultiLineEditBox::changed() {
    rows.clear();
    wrap();
    reveal(pos);
    EditBox::changed();
}
void MultiLineEditBox::reveal(int index) {
    wrap();
    int count = int(rows.size());
    if (index <= rows[std::clamp(int(scroll/9),0,count-1)].first) scroll = line(index)*9;
    else if (index > rows[std::clamp(int((scroll+box.h)/9)-1,0,count-1)].second) scroll = line(index)*9 - box.h + 17;
    scroll = std::clamp(scroll,0.,double(std::max(0,count*9+8-box.h)));
}
void MultiLineEditBox::seek(double x, double y, bool extend) {
    wrap();
    int i = std::clamp(int(std::floor((y-box.y-4+scroll)/9)),0,int(rows.size())-1);
    auto [a,b] = rows[i];
    moveCursorTo(a+fit(host.font,Units(chars).substr(a,b-a),int(std::floor(x))-box.x-4),extend);
}
bool MultiLineEditBox::hitTest(double x, double y) const { return x >= box.x && x < box.right()+6 && y >= box.y && y < box.bottom(); }
bool MultiLineEditBox::pressed(const MousePress& e) {
    if (e.button != 1 || !enabled() || !hitTest(e.x,e.y)) return false;
    scrolling = e.x >= box.right() && int(rows.size())*9+8 > box.h;
    if (e.twice) {
        int at = word(pos,-1);
        moveCursorTo(at);
        while (at < length() && !space(chars[at])) ++at;
        moveCursorTo(at,true);
    } else seek(e.x,e.y,e.mods.shift());
    return true;
}
bool MultiLineEditBox::dragged(const MousePress& e, double, double dy) {
    if (e.button != 1) return false;
    if (scrolling) {
        int full = int(rows.size())*9+8;
        int bar = std::min(box.h-8,std::max(32,box.h*box.h/full));
        const double drag = MC >= 260400 ? double(std::max(1,full-box.h))/std::max(1,box.h-bar) : std::max(1.,double(full-box.h)/(box.h-bar));
        scroll = e.y < box.y ? 0 : e.y > box.bottom() ? full-box.h : scroll+dy*drag;
        scrolled(0,0,0,0);
    } else seek(e.x,e.y,true);
    return true;
}
bool MultiLineEditBox::scrolled(double, double, double, double dy) {
    scroll = std::clamp(scroll-dy*4,0.,double(std::max(0,int(rows.size())*9+8-box.h)));
    return visible && (MC < 260400 || int(rows.size())*9+8 > box.h);
}
bool MultiLineEditBox::key(const KeyPress& e) {
    if (!enabled() || !focused) return false;
    wrap();
    int row = line(pos);
    bool ctrl = e.mods.control(), shift = e.mods.shift();
    switch (e.code) {
    case 13: case 1073741912: if (editable) insertText("\n"); break;
    case 1073741898: moveCursorTo(ctrl ? 0 : rows[row].first,shift); break;
    case 1073741901: moveCursorTo(ctrl ? length() : rows[row].second,shift); break;
    case 1073741899: moveCursorTo(0,shift); break;
    case 1073741902: moveCursorTo(length(),shift); break;
    case 1073741905: case 1073741906:
        if (!ctrl) {
            int start = rows[row].first;
            int pixels = width(host.font,Units(chars).substr(start,pos-start))+2;
            auto [a,b] = rows[std::clamp(row+(e.code == 1073741905 ? 1 : -1),0,int(rows.size())-1)];
            moveCursorTo(a+fit(host.font,Units(chars).substr(a,b-a),pixels),shift);
        }
        break;
    default: return EditBox::key(e);
    }
    return true;
}
void MultiLineEditBox::render(GuiGraphics& g, int, int, float) {
    if (hovered) g.cursor = 1;
    wrap();
    if (bordered) border(g,box,MC >= 260400 ? highlighted() : focused);
    g.enableScissor(box.x+1,box.y+1,box.right()-1,box.bottom()-1);
    g.push();
    g.translate(0,-float(scroll));
    int x = box.x+4, y = box.y+4;
    if (!focused && chars.empty()) g.wrappedText(message,x,y,box.w-8,0xcce0e0e0);
    else {
        bool blink = focused && (now()-focusTime)/300%2 == 0;
        Units s = chars;
        int current = line(pos), a = rows[current].first;
        caret = {x+width(&g.font,s.substr(a,pos-a)),y+9*current,1,10};
        int begin = std::max(0,int(scroll/9)-1), end = std::min(int(rows.size()),int((scroll+box.h)/9)+1);
        for (int i = begin; i < end; ++i) {
            auto [l,r] = rows[i];
            int top = y+i*9;
            if (top+9-scroll < box.y || top-scroll > box.bottom()) continue;
            if (i == current && focused && pos < length()) {
                g.text(plain(s.substr(l,pos-l)),x,top,color,textShadow);
                g.text(plain(s.substr(pos,r-pos)),caret.x,top,color,textShadow);
                if (blink) cursorBar(g,caret.x,top,0xffd0d0d0);
            } else g.text(plain(s.substr(l,r-l)),x,top,color,textShadow);
        }
        if (blink && pos == length() && caret.y+9-scroll >= box.y && caret.y-scroll <= box.bottom())
            g.text("_",caret.x,caret.y,0xffd0d0d0,textShadow);
        if (pos != mark) for (int i = begin; i < end; ++i) {
            auto [l,r] = rows[i];
            int left = std::min(pos,mark), right = std::max(pos,mark), top = y+i*9;
            if (left > r || right < l || top+9-scroll < box.y || top-scroll > box.bottom()) continue;
            int sx = x+width(&g.font,s.substr(l,std::max(0,left-l)));
            int ex = x+(right > r ? box.w-4 : width(&g.font,s.substr(l,right-l)));
            widgets::highlight(g,sx,top,ex,top+9);
        }
    }
    g.pop();
    g.disableScissor();
    int full = 9*int(rows.size())+8;
    if (full > box.h) {
        int bar = std::min(box.h-8,std::max(32,box.h*box.h/full));
        g.sprite("widget/scroller_background",box.right(),box.y,6,box.h);
        g.sprite("widget/scroller",box.right(),box.y+int(scroll)*(box.h-bar)/(full-box.h),6,bar);
    }
    if (showLimit && limit != INT_MAX) {
        auto count = Component::translatable("gui.multiLineEditBox.character_limit",
            {Component::literal(std::to_string(length())),Component::literal(std::to_string(limit))});
        g.text(count,box.right()-widgets::width(host,count),box.bottom()+4,0xffa0a0a0);
    }
}
}  // namespace mc
