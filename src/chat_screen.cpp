#include "chat_screen.h"
#include "gen/packet_ids.h"

#include <algorithm>
#include <cmath>

namespace mc {
namespace {
constexpr unsigned usageBackground = 0xd0000000;
constexpr int limit = 10;
StyledText literal(const std::string& text) { return {{{},utf32(text)}}; }
bool commandCursorMoved(const ScreenHost& host, const EditBox& input, int from) {
    if (host.extraCommands.empty() || input.cursor() == from) return false;
    const std::string_view text = input.value();
    return !text.empty() && text.front() == '/' && host.extraCommands.count(text.substr(1, text.find(' ') - 1));
}
bool commandHint(const ScreenHost& host, EditBox& input) {
    if (host.extraCommands.empty() || input.cursor() != input.length() || input.value().empty() || input.value()[0] != '/') return false;
    const auto it = host.extraCommands.find(std::string_view(input.value()).substr(1));
    if (it == host.extraCommands.end() || !it->second.usage || !it->second.usage->extra.empty()) return false;
    input.suggestion = " " + it->second.usage->text;
    return true;
}
int lineHeight(const HudInput::ChatOptions& c) { return std::max(1,int(9*(1+c.spacing))); }
}
ChatScreen::ChatScreen(ScreenHost& h, ChatSession& s, Hud& log, std::string text, bool inBed)
    : WidgetScreen(h), session(s), hud(log), initialText(std::move(text)), sleeping(inBed) {
    if (!s.draft.empty() && (initialText.empty() || (initialText == "/" && s.draft.front() == '/'))) {
        initialText = s.draft;
        draft = true;
    }
    chat.focused = true;
    readOptions();
}
void ChatScreen::readOptions() {
    const auto& o = host.options;
    autoSuggestions = o.autoSuggestions;
    saveDrafts = o.saveChatDrafts;
    advancedTooltips = o.advancedItemTooltips;
    chat.width = o.chatWidth;
    chat.focusedHeight = o.chatHeightFocused;
    chat.height = o.chatHeightUnfocused;
    chat.scale = o.chatScale;
    chat.spacing = o.chatLineSpacing;
    chat.opacity = float(o.chatOpacity);
    chat.colors = o.chatColors;
    backgroundOpacity = float(o.textBackgroundOpacity);
    setRestrictions(o.chatVisibility == 0 && host.game.chatAllowed,o.chatVisibility != 2);
}
void ChatScreen::layout(int w, int h) {
    if (input) initialText = input->value();
    clearWidgets();
    Screen::layout(w,h);
    historyPos = int(session.history.size());
    input = &add<EditBox>({4,h-12,w-4,12},Component::translatable("chat.editBox"));
    input->setMaxLength(256);
    input->bordered = input->canLoseFocus = false;
    input->setValue(initialText);
    input->formatter = [this](const std::string& s,int at) {
        if (!draft) return session.commands.format(s,at);
        Style style;
        style.color = 0xaaaaaa;
        style.italic = true;
        return StyledText{{style,utf32(s)}};
    };
    input->responder = [this](const std::string&){
        allowSuggestions = true;
        draft = false;
        refresh();
    };
    allowSuggestions = false;
    refresh();
    if (sleeping) add<Button>({w/2-100,h-40,200,20},Component::translatable("multiplayer.stopSleeping"),[this]{ close(); });
    setFocus(input);
}
void ChatScreen::setRestrictions(bool messages, bool commands) {
    messagesAllowed = messages;
    commandsAllowed = commands;
    chat.restricted = !messages || !commands;
    if (input) sync();
}
void ChatScreen::close() {
    if (sleeping) {
        if (host.send) host.send(packets::play_out::PLAYER_COMMAND,Writer().varint(host.game.playerId).varint(0).varint(0));
        return;
    }
    exitReason = Exit::Closed;
    WidgetScreen::close();
}
void ChatScreen::wokeUp() {
    if (!sleeping || !host.open || !input) return;
    if (draft || !input->length()) { host.open(nullptr); return; }
    exitReason = Exit::Done;
    auto next = std::make_unique<ChatScreen>(host,session,hud);
    next->initialText = input->value();
    next->draft = false;
    next->chat = chat;
    next->setRestrictions(messagesAllowed,commandsAllowed);
    next->backgroundOpacity = backgroundOpacity;
    next->autoSuggestions = autoSuggestions;
    next->saveDrafts = saveDrafts;
    next->advancedTooltips = advancedTooltips;
    next->visibleLine = visibleLine;
    next->itemTooltip = itemTooltip;
    next->openRestrictions = openRestrictions;
    next->acceptQueued = acceptQueued;
    host.open(std::move(next));
}
void ChatScreen::closed() {
    hud.resetChatScroll();
    if (!input) return;
    initialText = input->value();
    if (exitReason == Exit::Done || (exitReason == Exit::Closed && !saveDrafts) || ChatSession::normalize(initialText).empty())
        session.draft.clear();
    else if (!draft) session.draft = initialText;
}
void ChatScreen::moveInHistory(int dir) {
    int count = int(session.history.size()), next = std::clamp(historyPos+dir,0,count);
    if (next == historyPos) return;
    if (next == count) input->setValue(historyBuffer);
    else {
        if (historyPos == count) historyBuffer = input->value();
        input->setValue(session.history[next]);
        allowSuggestions = false;
        choices.clear();
    }
    historyPos = next;
}
void ChatScreen::insertText(const std::string& text, bool replace) {
    if (replace) input->setValue(text);
    else input->insertText(text);
}
bool ChatScreen::tellsKey(const KeyPress& e) const {  // 치는 글을 드러내지 않는 것만: Tab, PageUp, PageDown, F1~F12. 로그인 명령어를 치는 동안에는 그것도 안 된다
    if (!textArea()) return true;
    const bool quiet = e.key == 43 || e.key == 75 || e.key == 78 || (e.key >= 58 && e.key <= 69);
    if (!quiet || e.mods.control() || !input) return false;
    const auto typed = ChatSession::normalize(input->value());
    return typed.empty() || typed[0] != '/' || !ChatSession::signIn(typed);
}
bool ChatScreen::completes() const {  // 빈칸에서도 이름의 목록은 뜨지만 치던 것을 완성하는 것은 아니다
    const auto& r = session.commands.result;
    return !choices.empty() || (input && !input->value().empty() && input->value()[0] == '/') || (!r.pending && !r.suggestions.empty() && r.end > r.start);
}
int ChatScreen::page() const { return int(std::floor(chat.focusedHeight*160+20))/lineHeight(chat); }
void ChatScreen::tick() {
    if (input && revision != session.commands.revision) sync();
}
void ChatScreen::refresh() {
    if (!keepSuggestions) {
        choices.clear();
        input->suggestion.reset();
    }
    session.commands.update(host,input->value(),input->cursor(),false,!keepSuggestions);
    sync();
}
void ChatScreen::sync() {
    revision = session.commands.revision;
    usage.clear();
    usageX = usageWidth = 0;
    const auto& result = session.commands.result;
    if (result.pending || keepSuggestions || !host.font || !host.language) return;
    auto addUsage = [&](const Component& c) {
        usage.push_back(visualOrder(flatten(c,*host.language)));
        usageWidth = std::max(usageWidth,host.font->width(usage.back()));
    };
    for (const auto& c : result.usage) addUsage(c);
    auto denied = [&](const char* keyName) {
        auto c = Component::translatable(keyName);
        c.style.applyLegacy(u'c');
        addUsage(c);
    };
    if (result.command && !commandsAllowed) denied("chat_screen.commands_not_allowed");
    if (result.message && !messagesAllowed) denied("chat_screen.messages_not_allowed");
    if (!usage.empty() && result.command) usageX = std::min(input->screenX(result.usageStart),MC >= 260400 ? std::max(width-usageWidth,0) : width-usageWidth);
    if (result.command && autoSuggestions && allowSuggestions) show();
    if (commandHint(host, *input)) usage.clear();
}
void ChatScreen::show() {
    const auto& r = session.commands.result;
    if (r.pending || !host.font || (r.suggestions.empty() && !addons::Controls::suggest)) return;
    original = utf16(input->value());
    start = std::clamp(r.start,0,int(original.size()));
    end = std::clamp(r.end,start,int(original.size()));
    choices = r.suggestions;
    if (addons::Controls::suggest) addSuggestions();
    if (choices.empty()) return;
    int w = 0, h = std::min(limit,int(choices.size()))*12;
    for (const auto& entry : choices) w = std::max(w,host.font->width(literal(entry.text)));
    popup = {std::min(input->screenX(start),MC >= 260400 ? std::max(width-w,0) : width-w)-1,height-15-h,w+1,h};
    offset = lastX = lastY = 0;
    cycling = false;
    select(0);
}
void ChatScreen::addSuggestions() {
    const auto part = [&](int a, int b) { return widgets::utf8(std::u16string_view(original).substr(std::size_t(a), std::size_t(b - a))); };
    const int cursor = std::clamp(input->cursor(), 0, int(original.size()));
    const auto typed = part(0, cursor);
    if (typed.empty() || typed[0] != '/' || ChatSession::signIn(ChatSession::normalize(typed))) return;
    auto more = addons::Controls::suggest(typed);
    const auto at = [&](std::size_t bytes) { return int(utf16(typed.substr(0, bytes)).size()); };
    more.erase(std::remove_if(more.begin(), more.end(), [&](const auto& m) {  // 게임의 것처럼 친 글로 시작하는 것만
        const std::size_t n = typed.size() - m.from;
        return m.text.size() < n || !std::equal(m.text.begin(), m.text.begin() + n, typed.begin() + m.from, [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
    }), more.end());
    if (more.empty()) return;
    // Suggestions.create: 바꾸는 자리가 서로 다르면 모두를 덮는 자리로 넓히고 모자란 글을 채운다
    int from = choices.empty() ? cursor : start, to = choices.empty() ? cursor : std::max(end, cursor);
    for (const auto& m : more) from = std::min(from, at(m.from));
    for (auto& c : choices) c.text = part(from, start) + c.text + part(end, to);
    std::size_t ahead = 0;  // 앞에 놓기로 한 것의 수
    for (auto& m : more) {
        auto text = part(from, at(m.from)) + m.text + part(cursor, to);
        auto it = std::find_if(choices.begin(), choices.end(), [&](const auto& c) { return c.text == text; });
        if (it == choices.end()) it = choices.insert(choices.end(), {std::move(text), m.tooltip ? std::optional<Component>(*m.tooltip) : std::nullopt});
        if (!m.first || std::size_t(it - choices.begin()) < ahead) continue;
        std::rotate(choices.begin() + std::ptrdiff_t(ahead), it, it + 1), ahead++;
    }
    start = from, end = to;
}
std::string ChatScreen::applied() const {
    return widgets::utf8(std::u16string_view(original).substr(0,start)) + choices[current].text +
           widgets::utf8(std::u16string_view(original).substr(end));
}
void ChatScreen::select(int index) {
    int n = int(choices.size());
    current = (index+n)%n;
    auto full = applied();
    const auto& text = input->value();
    if (full.compare(0,text.size(),text) == 0) input->suggestion = full.substr(text.size());
    else input->suggestion.reset();
}
void ChatScreen::cycle(int step) {
    select(current+step);
    if (current < offset || current >= offset+limit)
        offset = std::clamp(current < offset ? current : current+1-limit,0,std::max(0,int(choices.size())-limit));
}
void ChatScreen::complete() {
    // Tab으로 여러 번 바꿀 때마다 첫 입력의 같은 범위를 교체한다.
    keepSuggestions = true;
    input->setValue(applied());
    input->moveCursorTo(start+int(utf16(choices[current].text).size()));
    select(current);
    commandHint(host, *input);
    keepSuggestions = false;
    cycling = true;
}
bool ChatScreen::key(const KeyPress& e) {
    shift = e.mods.shift();
    tick();
    if (!choices.empty()) {
        if (e.key == 82 || e.key == 81) { cycle(e.key == 82 ? -1 : 1); cycling = false; return true; }
        if (e.key == 43) { if (cycling) cycle(shift ? -1 : 1); complete(); return true; }
        if (e.key == 41) { choices.clear(); input->suggestion.reset(); return true; }
    }
    if (focused() == input && e.key == 43) { show(); return true; }
    if (draft && e.code == 8) { input->setValue(""); return true; }
    const int from = input->cursor();
    if (WidgetScreen::key(e)) {
        if (commandCursorMoved(host, *input, from)) refresh();
        return true;
    }
    if (e.key == 40 || e.key == 88) {
        const auto& r = session.commands.result;
        if ((r.command && !commandsAllowed) || (r.message && !messagesAllowed)) return true;
        const bool local = !host.clientCommands.empty() || !host.extraCommands.empty();
        if (local && !sleeping) exitReason = Exit::Done;
        session.submit(input->value());
        if (local && host.now && host.now() != this) return true;
        if (sleeping) { input->setValue(""); hud.resetChatScroll(); }
        else { exitReason = Exit::Done; WidgetScreen::close(); }
        return true;
    }
    switch (e.code) {
    case 1073741899: hud.scrollChat(page()-1); break;
    case 1073741902: hud.scrollChat(1-page()); break;
    case 1073741905: moveInHistory(1); break;
    case 1073741906: moveInHistory(-1); break;
    default: return false;
    }
    return true;
}
bool ChatScreen::keyUp(const KeyPress& e) {
    shift = e.mods.shift();
    return WidgetScreen::keyUp(e);
}
bool ChatScreen::overPopup(int x, int y) const {
    return !choices.empty() && x >= popup.x && x < popup.right() && y >= popup.y && y < popup.bottom();
}
bool ChatScreen::scrolled(double x, double y, double, double dy) {
    for (const auto& guest : hud.guests) if (guest->scrolled(x,y,dy)) return true;
    dy = std::clamp(dy,-1.,1.);
    if (overPopup(int(x),int(y))) offset = std::clamp(int(offset-dy),0,std::max(0,int(choices.size())-limit));
    else hud.scrollChat(int(dy*(shift ? 1 : 7)));
    return true;
}
std::vector<ChatScreen::Row> ChatScreen::rows() const {  // hit 과 같은 자리
    std::vector<Row> out;
    if (!host.font || chat.scale <= 0) return out;
    const float scale = float(chat.scale);
    const int bottom = int(std::floor(float(height-40)/scale)), step = lineHeight(chat);
    const float slide = hud.chatShift(step,scale);
    int i = 0;
    for (const auto& row : hud.chatRows(page()+(slide > 0))) {
        Row r{row.serial, row.part, row.text, 4*scale, (float(bottom-++i*step)+slide)*scale, 0, 0, scale};
        if (!row.serial || !row.text || r.y >= float(bottom)*scale) continue;  // 다 내려가 잘린 줄은 보이지 않는다
        if (!hud.chatSpot(r.x,r.y,r.scale)) break;
        r.w = float(host.font->width(*row.text))*r.scale, r.h = float(step)*r.scale;
        out.push_back(r);
    }
    std::reverse(out.begin(),out.end());
    return out;
}
ChatScreen::Hit ChatScreen::hit(int x, int y) const {
    if (!host.font || !host.language || chat.scale <= 0) return {};
    float mx = float(x), my = float(y);
    if (hud.custom && !hud.chatPoint(mx, my)) return {};
    float scale = float(chat.scale);
    int bottom = int(std::floor(float(height-40)/scale)), step = lineHeight(chat);
    const float slide = hud.chatShift(step,scale);  // 애드온이 소수로 올려 둔 만큼 글줄이 내려가 있다
    const Font::Cursor at{mx,my-slide*scale,scale,4};
    mx = mx/scale-4, my /= scale;
    int baseline = int(std::round(8*(1+chat.spacing)-4*chat.spacing));
    Hit out;
    auto over = [&](int top, float down = 0) { return mx >= 0 && my-down >= float(top) && my-down < float(top+9); };
    if (chat.queued > 0 && over(bottom+1)) {
        auto text = Component::translatable("chat.queue",{Component::literal(std::to_string(chat.queued))});
        out.queue = mx < float(widgets::width(host,text));
        return out;
    }
    int count = 0;
    const bool inside = !(slide > 0) || (my >= float(bottom-page()*step) && my < float(bottom));  // 잘린 곳은 누를 수 없다
    if (visibleLine) for (; count < page()+(slide > 0); ++count) {
        auto row = visibleLine(count);
        if (!row) break;
        if (!inside) continue;
        const int top = bottom-count*step-baseline;
        if (over(top,slide) && mx < float(host.font->width(*row))) out.row = count;
        // 바닐라는 위에서부터 보고 마지막 것을 고른다. 여기는 아래부터라 먼저 나온 것
        if (!out.click) out.click = host.font->under(*row,0,top,at,shift ? insertable : clickable);
        if (!out.hover) out.hover = host.font->under(*row,0,top,at,hoverable);
    }
    count = std::min(count,page());
    if (chat.restricted && over(bottom-count*step-baseline-1)) {
        int w = widgets::width(host,Component::translatable("chat_screen.restricted"));
        int maxWidth = int(std::ceil(float(int(std::floor(chat.width*280+40)))/scale));
        out.restriction = mx < float(std::min(w,maxWidth)), out.clipped = w > maxWidth;
    }
    return out;
}
bool ChatScreen::pressed(const MousePress& e) {
    shift = e.mods.shift();
    tick();
    if (!hud.guests.empty() && hud.pressChat(e,hit(int(e.x),int(e.y)).row)) return true;
    if ((MC < 260400 || e.button == 1) && overPopup(int(e.x),int(e.y))) {
        select(offset+(int(e.y)-popup.y)/12);
        complete();
        return true;
    }
    if (e.button == 1) {
        auto target = hit(int(e.x),int(e.y));
        if (!shift && target.queue) { if (acceptQueued) acceptQueued(); return true; }
        if (!shift && target.restriction) { if (openRestrictions) openRestrictions(); return true; }
        if (target.click && chatClick(host,*target.click,shift,[this](const std::string& text,bool replace){
            insertText(text,replace);
        },&session) >= 0) {
            initialText = input->value();
            return true;
        }
    }
    const int from = input->cursor();
    const bool handled = WidgetScreen::pressed(e);
    if (commandCursorMoved(host, *input, from)) refresh();
    return handled;
}
bool ChatScreen::dragged(const MousePress& e, double dx, double dy) {
    for (const auto& guest : hud.guests) if (guest->dragged(e.x,e.y)) return true;
    const int from = input->cursor();
    const bool handled = WidgetScreen::dragged(e,dx,dy);
    if (commandCursorMoved(host, *input, from)) refresh();
    return handled;
}
bool ChatScreen::released(const MousePress& e) {
    for (const auto& guest : hud.guests) guest->released();
    return WidgetScreen::released(e);
}
void ChatScreen::drawSuggestions(GuiGraphics& g, int x, int y) {
    if (choices.empty()) {
        int top = height-27;
        for (const auto& text : usage) {
            g.fill(usageX-1,top,usageX+usageWidth+1,top+12,usageBackground);
            g.text(text,usageX,top+2,0xffffffff);
            top -= 12;
        }
        return;
    }
    bool motion = x != lastX || y != lastY;
    lastX = x; lastY = y;
    int n = int(choices.size()), rows = std::min(n,limit);
    if (n > rows) {
        for (int py : {popup.y-1,popup.bottom()}) g.fill(popup.x,py,popup.right(),py+1,usageBackground);
        auto dots = [&](int py) { for (int px=popup.x; px<popup.right(); px+=2) g.fill(px,py,px+1,py+1,0xffffffff); };
        if (offset) dots(popup.y-1);
        if (offset+rows < n) dots(popup.bottom());
    }
    bool hover = false;
    for (int i=0; i<rows; ++i) {
        int top = popup.y+i*12, index = i+offset;
        g.fill(popup.x,top,popup.right(),top+12,usageBackground);
        if (x > popup.x && x < popup.right() && y > top && y < top+12) {
            if (motion) select(index);
            hover = true;
        }
        g.text(choices[index].text,popup.x+1,top+2,index == current ? 0xffffff00 : 0xffaaaaaa);
    }
    if (x >= popup.x && x < popup.right() && y >= popup.y && y < popup.bottom()) g.cursor = 11;
    if (hover && choices[current].tooltip) g.deferTooltip({visualOrder(flatten(*choices[current].tooltip,g.language))},x,y);
}
void ChatScreen::drawEditor(GuiGraphics& g, int x, int y, float partial) {
    tick();
    drawWidgets(g,x,y,partial);
    drawSuggestions(g,x,y);
    input->drawPreedit(g);
}
void ChatScreen::draw(GuiGraphics& g, int x, int y, float partial) {
    auto opacity = std::uint32_t(std::floor(std::clamp(backgroundOpacity,0.f,1.f)*255)) << 24;
    g.fill(2,height-14,width-2,height-2,host.options.backgroundForChatOnly ? 0x80000000u : opacity);
    chat.focused = true;
    chat.mouseX = x; chat.mouseY = y;
    view.chat = chat;
    view.millis = host.millis ? host.millis() : 0;
    view.backgroundOpacity = backgroundOpacity;
    hud.draw(g,view,Hud::Chat);
    auto target = hit(x,y);
    if (target.hover) chatHover(g,*target.hover,x,y,itemTooltip,advancedTooltips);
    hud.hoverChat(g,target.row,x,y);
    if (target.queue || target.restriction || target.click) g.cursor = 11;
    if (target.queue || (target.restriction && target.clipped)) {
        auto text = Component::translatable(target.queue ? "chat.queue.tooltip" : "chat_screen.restricted");
        g.deferTooltip(g.font.split(flatten(text,g.language),std::max(200,width/2)),x,y);
    }
    drawEditor(g,x,y,partial);
    for (const auto& guest : hud.guests) guest->chatOverlay(g,x,y,page());
}
}  // namespace mc
