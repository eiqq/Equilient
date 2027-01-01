#include "hud.h"
#include "chat_log.h"
#include "log.h"
#include "widgets.h"

#include <algorithm>
#include <cmath>

namespace mc {
namespace {
using Position = HudInput::Position;
double dot(const Position& a, const Position& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
Position delta(const Position& a, const Position& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
std::uint32_t alpha(float value) { return std::uint32_t(mth::floor(value * 255)) << 24; }
int measure(GuiGraphics& g, const Component& text) { return g.font.width(visualOrder(flatten(text, g.language))); }
int width(const HudInput::ChatOptions& c) { return mth::floor(c.width * 280 + 40); }
int rowHeight(const HudInput::ChatOptions& c) { return int(9 * (1 + c.spacing)); }
int pageSize(const HudInput::ChatOptions& c) {
    return mth::floor((c.focused ? c.focusedHeight : c.height) * 160 + 20) / rowHeight(c);
}
std::u16string stripCodes(const std::u16string& text) {
    std::u16string result;
    constexpr std::u16string_view codes = u"0123456789abcdefklmnorABCDEFKLMNOR";
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == u'\u00a7' && i + 1 < text.size() && codes.find(text[i + 1]) != codes.npos) ++i;
        else result.push_back(text[i]);
    }
    return result;
}
StyledText restrictedPrompt(GuiGraphics& g, int limit) {
    auto c = Component::translatable("chat_screen.restricted");
    c.style.applyLegacy(u'c');
    c.style.underlined = true;
    auto text = visualOrder(flatten(c, g.language));
    if (g.font.width(text) <= limit) return text;
    const StyledRun dots{{}, U"..."};
    limit -= g.font.width({dots});
    while (!text.empty() && g.font.width(text) > limit) {
        if (!text.back().text.empty()) text.back().text.pop_back();
        if (text.back().text.empty()) text.pop_back();
    }
    text.push_back(dots);
    return text;
}
}  // namespace

static void markModified(std::optional<HudInput::Tag>& tag, Component original) {
    auto& mark = tag.emplace();
    mark.modified = true, mark.color = 0x606060;
    original.style.color = 0xaaaaaa;
    mark.tooltip.emplace().extra = {Component::translatable("chat.tag.modified"), Component::literal("\n"), std::move(original)};
}
// 글(plainText. § 도 센다)의 at 번째 바이트 앞에 끼운다. 나머지의 꾸밈과 동작은 그대로다
static Component inserted(const Component& text, const Language& language, std::size_t at, Component what) {
    Component out;
    const auto put = [&](const Style& style, std::u16string_view s) {
        if (s.empty()) return;
        out.extra.push_back(Component::literal(widgets::utf8(s)));
        out.extra.back().style = style;
    };
    std::size_t bytes = 0;
    bool done = false;
    for (const TextPart& part : flatten(text, language)) {
        std::u16string codes;  // 지금까지 걸린 § 코드. 나뉜 뒤쪽에 글로 다시 적는다: 채팅의 색을 끄면 그것도 지워지게
        bool code = false;
        std::size_t from = 0;
        const std::u16string_view s = part.text;
        for (std::size_t i = 0; i < s.size() && !done; i++) {
            if (!code && bytes >= at) {  // § 와 그 글자의 사이는 아니다
                put(part.style, s.substr(0, i)), out.extra.push_back(std::move(what)), from = i, done = true;
                continue;
            }
            const bool pair = s[i] >= 0xd800 && s[i] < 0xdc00 && i + 1 < s.size() && s[i + 1] >= 0xdc00 && s[i + 1] < 0xe000;
            bytes += widgets::utf8(s.substr(i, pair ? 2 : 1)).size();
            if (std::exchange(code, s[i] == 0xa7 && !code)) {
                if (std::u16string_view(u"rR0123456789abcdefABCDEF").find(s[i]) != std::u16string_view::npos) codes.clear();  // 색은 꾸밈을 지운다
                if (s[i] != u'r' && s[i] != u'R') codes += u'\u00a7', codes += s[i];
            }
            i += pair;
        }
        put(part.style, from ? codes + std::u16string(s.substr(from)) : std::u16string(s));
    }
    if (!done) out.extra.push_back(std::move(what));
    return out;
}
void shade(ChatShade& all, const void* who, std::optional<float> opacity) {
    all.erase(std::remove_if(all.begin(), all.end(), [who](const auto& s) { return s.first == who; }), all.end());
    if (opacity && *opacity != 1) all.emplace_back(who, *opacity);
}
bool Hud::filter(Component& text, const ChatInfo& info, ChatEdit& edit, std::optional<HudInput::Tag>* tag) {
    for (const auto& guest : guests) guest->filter(text, info, edit);
    if (edit.hide) return false;
    if (edit.before.empty() && edit.after.empty() && edit.inserts.empty() && !edit.replacement) return true;
    if (tag && info.trust && std::string_view(info.trust) == "secure") markModified(*tag, text);
    if (edit.replacement) text = std::move(*edit.replacement);
    std::stable_sort(edit.inserts.begin(), edit.inserts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto it = edit.inserts.rbegin(); it != edit.inserts.rend(); ++it) text = inserted(text, *edit.words, it->first, std::move(it->second));  // 뒤에서부터라 앞의 자리가 밀리지 않는다
    if (!edit.before.empty() || !edit.after.empty()) {
        Component line;
        for (auto it = edit.before.rbegin(); it != edit.before.rend(); ++it) line.extra.push_back(std::move(*it));
        line.extra.push_back(std::move(text));
        for (auto& c : edit.after) line.extra.push_back(std::move(c));
        text = std::move(line);
    }
    return true;
}
void Hud::overlayChat(Component text) {
    for (const auto& guest : guests) guest->overlay(text, *this);
    ChatEdit edit;
    if (!addons::Controls::filters || filter(text, {"system", nullptr, nullptr, nullptr, true}, edit)) setOverlayMessage(std::move(text));
}
std::uint64_t Hud::chatSerial() {
    static std::uint64_t next = 0;
    return ++next;
}
void Hud::addChat(Component text, std::optional<HudInput::Tag> tag, std::uint64_t id, ChatSource source, const ChatInfo* info) {
    ChatInfo data = info ? *info : ChatInfo{source == ChatSource::Player ? "player" : "system"};
    if (!data.serial) data.serial = chatSerial();
    ChatEdit edit;
    if (addons::Controls::filters && source != ChatSource::Client && !filter(text, data, edit, &tag)) return;
    // ChatComponent.addClientSystemMessage 와 addServerSystemMessage. 링크 미리보기가 그림 자리로 넣는 빈 말만 막대가 없다
    if (source == ChatSource::Server || (source == ChatSource::Client && !(text.text.empty() && text.extra.empty()))) tag.emplace().tooltip = Component::translatable("chat.tag.system_single_player");
    static const Language none;
    if (logged && logOpened()) for (const std::string& line : chatLog(text, tag, language ? *language : none)) logFile("%s", line.c_str());
    // line으로 바꾼 것은 기존 필터와 로그가 끝난 뒤 화면에만 반영한다.
    if (edit.removed) return;
    const bool secure = data.trust && std::string_view(data.trust) == "secure";
    if (edit.display) {
        if (secure && (!tag || !tag->modified)) markModified(tag, std::move(text));
        text = std::move(*edit.display);
    }
    ChatLine line{std::move(text), data.serial, data.kind, data.sender ? plainText(*data.sender, language ? *language : none) : ""};
    if (data.uuid) line.uuid = *data.uuid;
    line.shades = std::move(edit.shades);
    messages.push_back({std::move(line), std::move(tag), ticks, {}, id, source, secure});
    while (messages.size() > std::size_t(chatLimit)) {
        if (chatReady) --chatReady, chatLines -= int(messages.front().lines.size());
        messages.pop_front();
    }
}
const Hud::ChatLine* Hud::chatLine(std::uint64_t serial) const {
    const auto it = std::find_if(messages.rbegin(), messages.rend(), [&](const Message& m) { return m.serial == serial && !m.dead; });
    return it == messages.rend() ? nullptr : &*it;
}
std::uint64_t Hud::serialAt(int row) {
    auto* m = messageAt(row);
    return m && !m->dead ? m->serial : 0;
}
bool Hud::editChat(std::uint64_t serial, std::optional<Component> text) {
    auto* m = const_cast<ChatLine*>(chatLine(serial));
    if (!m) return false;
    auto& at = static_cast<Message&>(*m);
    chatEdited = true;
    if (!text) return at.dead = true;
    if (at.secure && (!at.tag || !at.tag->modified)) markModified(at.tag, at.text);
    at.text = std::move(*text);
    return at.stale = true;
}
bool Hud::shadeChat(std::uint64_t serial, const void* who, std::optional<float> opacity) {
    auto* m = const_cast<ChatLine*>(chatLine(serial));
    return m && (shade(m->shades, who, opacity), true);
}
void Hud::chatVisibility(int value) {
    if (visibility == value) return;
    visibility = value;
    resetChatScroll();
    relayChat();
}
void Hud::relayChat() {
    chatReady = 0, chatLines = 0, chatCount = 0;
    for (Message& m : messages) m.lines.clear();
}
void Hud::replaceChat(std::uint64_t id, Component text, std::optional<HudInput::Tag> tag) {
    for (Message& m : messages) if (id && m.id == id) m.text = std::move(text), m.tag = std::move(tag), m.secure = false, m.lines.clear(), m.notes.clear(), chatReady = 0, chatLines = 0, id = 0;
}
void Hud::scrollChat(int lines) {
    chatScroll = std::clamp(chatScroll + std::clamp(lines, -chatLimit, chatLimit), 0, chatLimit);
    chatSlide = 0;
    if (!chatScroll) chatChanged = false;
}
void Hud::resetChatScroll() {
    chatScroll = 0;
    chatSlide = 0;
    chatChanged = false;
}
void Hud::placeChat(double rows, int page) {
    rows = std::clamp(rows, 0., double(std::max(0, chatCount - page)));
    chatScroll = int(rows), chatSlide = float(rows - chatScroll);
    if (rows == 0) chatChanged = false;
}
bool Hud::revealChat(std::uint64_t serial, int page) {
    int below = 0;
    for (auto m = messages.rbegin(); m != messages.rend(); ++m) {
        const int n = int(m->lines.size());
        if (m->serial != serial || m->dead) { below += n; continue; }
        if (!n || below + n > chatCount) return false;  // 보이는 줄의 수에도 한도가 있다 (chatLimit)
        const double at = chatPlace(page).first;
        if (n > page || below + n > at + page) placeChat(below + n - page, page);  // 한 쪽보다 길면 늘 첫 줄부터
        else if (below < at) placeChat(below, page);
        return true;
    }
    return false;
}
std::vector<Hud::ChatRow> Hud::chatRows(int most) const {
    std::vector<ChatRow> out;
    int left = chatScroll;
    for (auto m = messages.rbegin(); m != messages.rend() && int(out.size()) < most; ++m) {
        const int n = int(m->lines.size());
        for (; left < n && int(out.size()) < most; ++left) out.push_back({m->dead ? 0 : m->serial, n - 1 - left, left < m->tail ? nullptr : &m->lines[std::size_t(n - 1 - left)]});
        left -= n;
    }
    return out;
}
const StyledText* Hud::chatPart(std::uint64_t serial, int part) const {
    const auto* m = static_cast<const Message*>(chatLine(serial));
    return m && part >= 0 && part < int(m->lines.size()) - m->tail ? &m->lines[std::size_t(part)] : nullptr;
}
const StyledText* Hud::visibleChatLine(int row) const {
    int left = chatScroll + row;
    for (auto m = messages.rbegin(); m != messages.rend(); ++m) {
        if (left < int(m->lines.size())) return &m->lines[m->lines.size() - 1 - std::size_t(left)];
        left -= int(m->lines.size());
    }
    return nullptr;
}
Hud::Message* Hud::messageAt(int row, bool* tail) {
    int left = chatScroll + row;
    for (auto m = messages.rbegin(); row >= 0 && m != messages.rend(); left -= int(m->lines.size()), ++m)
        if (left < int(m->lines.size())) return tail ? void(*tail = left < m->tail) : void(), &*m;
    return nullptr;
}
void Hud::hoverChat(GuiGraphics& g, int row, int x, int y) {
    Message* m = guests.empty() ? nullptr : messageAt(row);
    if (m) m->notes.resize(guests.size());
    const auto* line = m ? visibleChatLine(row) : nullptr;
    for (std::size_t i = 0; m && i < guests.size(); i++) guests[i]->hover(g, {m->text, *chatLanguage, m->notes[i], m->source == ChatSource::Client, line}, x, y);
}
bool Hud::pressChat(const MousePress& e, int row) {
    bool tail = false;
    const Message* m = guests.empty() ? nullptr : messageAt(row, &tail);
    for (std::size_t i = 0; i < guests.size(); i++)
        if (auto* note = tail && m->host == int(i) && i < m->notes.size() ? m->notes[i].get() : nullptr; guests[i]->pressed(e, note)) return true;
    return false;
}
void Hud::clearChat() {
    messages.clear();
    for (const auto& guest : guests) guest->cleared();
    relayChat();
    resetChatScroll();
}
void Hud::prepareChat(GuiGraphics& g, const HudInput& in) {
    const auto& opts = in.chat;
    if (opts.scale <= 0) return;
    const int limit = mth::floor(width(opts) / opts.scale);
    if (limit != chatWidth || chatFont != &g.font || chatLanguage != &g.language || opts.colors != chatColors) {
        if (chatCount) resetChatScroll();
        chatWidth = limit;
        chatFont = &g.font;
        chatLanguage = &g.language;
        chatColors = opts.colors;
        relayChat();
    }
    if (std::exchange(chatEdited, false)) {  // 고친 줄만 다시 나눈다
        messages.erase(std::remove_if(messages.begin(), messages.end(), [](const Message& m) { return m.dead; }), messages.end());
        for (Message& m : messages) if (std::exchange(m.stale, false)) m.lines.clear(), m.notes.clear();
        chatReady = 0, chatLines = 0, chatCount = 0;
    }
    for (; chatReady < messages.size(); ++chatReady) {
        Message& m = messages[chatReady];
        if (visibility && (m.source == ChatSource::Player || (visibility == 2 && m.source == ChatSource::Server))) continue;
        if (m.lines.empty()) {
            auto parts = flatten(m.text, g.language);
            if (!opts.colors) for (auto& p : parts) p.text = stripCodes(p.text);
            for (auto& line : g.font.splitLines(std::move(parts), limit - (m.tag && m.tag->modified ? 15 : 0))) {
                auto text = visualOrder(line.parts);
                if (line.wrapped) text.insert(text.begin(), StyledRun{{}, U" "});
                m.lines.push_back(std::move(text));
            }
            if (m.lines.empty()) m.lines.emplace_back();
            m.tail = 0;
            if (const bool fresh = !std::exchange(m.laid, true); !guests.empty()) {
                m.notes.resize(guests.size());
                for (std::size_t i = 0; i < guests.size(); i++) {
                    const ChatGuest::Tail t = guests[i]->said({m.text, *chatLanguage, m.notes[i], m.source == ChatSource::Client}, fresh, chatWidth, in.millis);
                    if (!t.rows || m.tail) continue;
                    if (m.lines.size() == 1 && m.lines.front().empty()) m.lines.clear();
                    m.tail = t.rows, m.host = int(i), m.lines.insert(m.lines.end(), std::size_t(t.rows), StyledText{StyledRun{t.style, std::u32string(std::size_t(t.width) / 4, U' ')}});
                }
            }
            if (chatCount && opts.focused && (chatScroll > 0 || chatSlide > 0)) {
                chatChanged = true;
                const float slide = chatSlide;
                scrollChat(int(m.lines.size()));
                chatSlide = slide;
            }
        }
        chatLines += int(m.lines.size());
    }
    chatCount = std::min(chatLimit, chatLines);
    const int most = std::max(0, chatCount - pageSize(opts));
    chatScroll = std::clamp(chatScroll, 0, most), chatDots = float(g.guiScale());
    if (chatScroll == most) chatSlide = 0;
    if (!chatScroll && !chatSlide) chatChanged = false;
}

bool Hud::chatPoint(float& x, float& y) const {
    if (!custom) return true;
    const auto& p = custom->entries[HudParts::Chat];
    if (custom->taken(HudParts::Chat) || !p.drawn) return false;
    x = (x - float(p.box.x)) / p.scale + float(p.box.x - p.dx);
    y = (y - float(p.box.y)) / p.scale + float(p.box.y - p.dy);
    return true;
}

bool Hud::chatSpot(float& x, float& y, float& scale) const {
    if (!custom) return true;
    const auto& p = custom->entries[HudParts::Chat];
    if (custom->taken(HudParts::Chat) || !p.drawn) return false;
    x = (x - float(p.box.x - p.dx)) * p.scale + float(p.box.x);
    y = (y - float(p.box.y - p.dy)) * p.scale + float(p.box.y);
    scale *= p.scale;
    return true;
}

void Hud::chat(GuiGraphics& g, const HudInput& in) {
    g.nextStratum();
    const auto& opts = in.chat;
    if (opts.scale <= 0 || (messages.empty() && !opts.restricted)) return;
    prepareChat(g, in);
    if (!chatCount && !opts.restricted) return;
    struct Line {
        Message* parent;
        const StyledText* text;
        bool last;
        int bottom;
        float opacity;
        int slice;  // 비워 둔 줄 가운데 몇째인가. 글이면 음수
    };
    const float scale = float(opts.scale), textAlpha = opts.opacity * 0.9f + 0.1f;
    const int maxWidth = int(std::ceil(float(width(opts)) / scale)), bottom = mth::floor(float(g.height() - 40) / scale);
    const int height = rowHeight(opts), offset = int(std::round(8 * (1 + opts.spacing) - 4 * opts.spacing));
    std::vector<Line> lines;
    const float slide = opts.focused ? chatShift(height, scale) : 0;  // 애드온이 소수로 올려 두었으면 그만큼 내려 그린다
    const int end = std::min(chatCount, chatScroll + pageSize(opts) + (slide > 0));
    int index = 0;
    for (auto m = messages.rbegin(); m != messages.rend() && index < end; ++m) {
        if (const int n = int(m->lines.size()); index + n <= chatScroll) { index += n; continue; }  // 아래로 지나간 말
        const double a = opts.focused ? 1 : std::clamp((1 - (ticks - m->tick) / 200.0) * 10, 0.0, 1.0);
        for (auto l = m->lines.rbegin(); l != m->lines.rend() && index < end; ++l, ++index) {
            if (index < chatScroll || float(a * a) <= 1e-5f) continue;
            const int below = int(l - m->lines.rbegin());
            lines.push_back({&*m, &*l, below == m->tail, bottom - (index - chatScroll) * height, float(a * a), m->tail - 1 - below});
        }
    }
    std::reverse(lines.begin(), lines.end());
    const int rows = std::min(int(lines.size()), pageSize(opts));
    const auto roll = [&](auto&& body) {  // 글줄만 내려가고 나머지는 제자리다
        if (!(slide > 0)) return body();
        g.enableScissor(-10000, bottom - pageSize(opts) * height, 10000, bottom);
        g.push(), g.translate(0, slide);
        body();
        g.pop(), g.disableScissor();
    };
    if (custom && lines.empty() && !opts.restricted && !opts.queued) return;
    auto part = custom ? layer(g, in, HudParts::Chat, [&] {
        const int top = bottom - (rows + int(opts.restricted)) * height;
        return GuiRect{0, mth::floor(float(top) * scale), int(std::ceil(float(maxWidth + 12) * scale)),
                       int(std::ceil(float(bottom - top + (opts.queued ? 9 : 0)) * scale))};
    }()) : Layer{};
    if (!part) return;
    g.push();
    g.scale(scale, scale);
    g.translate(4, 0);
    const auto pose = g.pose();
    const float det = pose.m[0] * pose.m[5] - pose.m[4] * pose.m[1];
    const float x = float(opts.mouseX) - pose.m[12], y = float(opts.mouseY) - pose.m[13];
    const float mx = (x * pose.m[5] - y * pose.m[4]) / det, my = (y * pose.m[0] - x * pose.m[1]) / det - slide;
    const bool inside = !(slide > 0) || (my + slide >= float(bottom - pageSize(opts) * height) && my + slide < float(bottom));
    auto over = [&](int l, int t, int r, int b) { return opts.focused && inside && mx >= float(l) && mx < float(r) && my >= float(t) && my < float(b); };
    const int above = bottom - (rows + 1) * height;
    // 배경을 먼저 모아야 텍스트 겹침 층이 바닐라와 같다.
    roll([&] { for (const auto& l : lines) g.fill(-4, l.bottom - height, maxWidth + 8, l.bottom, alpha(l.opacity * in.backgroundOpacity)); });
    if (opts.queued > 0) g.fill(-2, bottom, maxWidth + 4, bottom + 9, alpha(in.backgroundOpacity));
    if (opts.restricted) g.fill(-2, above, maxWidth + 8, above + height, alpha(in.backgroundOpacity));
    bool hovered = false;
    roll([&] { for (const auto& l : lines) {
        const int top = l.bottom - offset;
        float visible = l.opacity * textAlpha;
        for (const auto& s : l.parent->shades) visible *= s.second;  // 배경은 그대로 둔다
        const auto opacity = alpha(visible);
        if (l.slice >= 0) {  // 비워 둔 줄. 이 말의 보이는 줄들 가운데 맨 위에서 한 번에 그린다
            if (l.parent->tag) g.fill(-4, l.bottom - height, -2, l.bottom, opacity | (l.parent->tag->color & 0xffffff));
            if (&l != lines.data() && (&l)[-1].parent == l.parent && (&l)[-1].slice >= 0) continue;
            const int from = l.bottom - height, top0 = from - l.slice * height;
            const int tall = l.parent->tail * height;
            const std::size_t host = std::size_t(l.parent->host);
            if (host < guests.size() && host < l.parent->notes.size() && l.parent->notes[host]) guests[host]->row(g, in, *l.parent->notes[host], {0, top0, std::min(chatWidth, 300), tall}, from, std::min(bottom, top0 + tall), visible);
            continue;
        }
        if (opacity) g.text(*l.text, 0, top, opacity | 0xffffff);
        if (opts.focused) hovered |= over(0, top, g.font.width(*l.text), top + 9);
        const bool show = l.last && hovered;
        if (l.last) hovered = false;
        const auto& tag = l.parent->tag;
        if (!tag) continue;
        g.fill(-4, l.bottom - height, -2, l.bottom, opacity | (tag->color & 0xffffff));
        if (!opts.focused) continue;
        bool tooltip = over(-4, l.bottom - height, -2, l.bottom);
        if (tag->modified) {
            const int left = g.font.width(*l.text) + 4;
            const bool onIcon = over(left, top - 1, left + 9, top + 9);
            if (show || onIcon) g.sprite("icon/chat_modified", left, top - 1, 9, 9);
            tooltip |= onIcon;
        }
        if (tooltip && tag->tooltip) g.deferTooltip(g.font.split(flatten(*tag->tooltip, g.language), 210), opts.mouseX, opts.mouseY);
    } });
    if (opts.queued > 0) {
        auto queue = Component::translatable("chat.queue", {Component::literal(std::to_string(opts.queued))});
        g.text(queue, 0, bottom + 1, alpha(textAlpha * 0.5f) | 0xffffff);
    }
    if (opts.restricted) g.text(restrictedPrompt(g, maxWidth), 0, above + height - offset - 1, alpha(textAlpha) | 0xffffff);
    if (opts.focused && chatCount && rows != chatCount) {
        const int h = rows * height, scroll = (slide > 0 ? int((float(chatScroll) + chatSlide) * float(h) / float(chatCount)) : chatScroll * h / chatCount) - bottom, bar = h * h / (chatCount * height);
        const std::uint32_t a = scroll > 0 ? 0xaa000000 : 0x60000000;
        g.fill(maxWidth + 4, -scroll, maxWidth + 6, -scroll - bar, a | (chatChanged ? 13382451 : 3355562));
        g.fill(maxWidth + 6, -scroll, maxWidth + 5, -scroll - bar, a | 13421772);
    }
    g.pop();
}

void Hud::onSound(Component text, Position position, float range, bool looping, std::int64_t millis) {
    for (auto& sound : sounds) if (same(sound.text, text)) {
        auto& list = sound.positions;
        list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& p) { return p.position == position; }), list.end());
        list.push_back({position, millis});
        return;
    }
    sounds.push_back({std::move(text), range, looping, {{position, millis}}});
}

void Hud::subtitles(GuiGraphics& g, const HudInput& in) {
    struct Row { const Sound* sound; const Sound::Played* source; int width; };
    std::vector<Row> rows;
    int w = 0;
    if (!sounds.empty()) in.moving();
    for (auto& sound : sounds) {
        auto& list = sound.positions;
        list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& p) {
            return double(in.millis - p.time) > 3000 * in.notificationTime;
        }), list.end());
        const Sound::Played* best = nullptr;
        double bestDistance = 0;
        for (const auto& p : list) {
            const auto v = delta(p.position, in.listener);
            const double d = dot(v, v);
            if (d >= double(sound.range) * sound.range) continue;
            if (!best || p.time > best->time || (p.time == best->time && d > bestDistance)) {
                best = &p;
                bestDistance = d;
            }
        }
        if (best) {
            const int size = measure(g, sound.text);
            w = std::max(size, w);
            rows.push_back({&sound, best, size});
        }
    }
    if (!rows.empty()) {
        const int left = measure(g, Component::literal("<")), space = measure(g, Component::literal(" "));
        const int right = measure(g, Component::literal(">")), half = (w + left + right + space * 2) / 2;
        g.nextStratum();
        int y = g.height() - 35;
        const int h = 10 * int(rows.size());
        if (auto part = custom ? layer(g, in, HudParts::Subtitles, {g.width() - 2 * half - 3, y + 5 - h, 2 * half + 2, h}) : Layer{})
            for (const auto& row : rows) {
                auto v = delta(row.source->position, in.listener);
                const auto length = std::sqrt(dot(v, v));
                for (auto& a : v) a = length < 1.0e-4 ? 0 : a / length;
                const int delay = row.sound->looping ? 500 : 0;
                const float age = float(std::max<std::int64_t>(0, in.millis - row.source->time - delay));
                const float t = age / float((3000 - delay) * in.notificationTime);
                const auto color = 0xff000000u | std::uint32_t(mth::floor(mth::clampedLerp(t, 255, 75))) * 0x10101;
                g.push();
                g.translate(float(g.width() - half - 2), float(y));
                g.fill(-half - 1, -5, half + 1, 5, in.background(0.8f));
                if (dot(in.forward, v) <= 0.5) {
                    const double side = dot(in.right, v);
                    if (side > 0) g.text(">", half - right, -4, color);
                    else if (side < 0) g.text("<", -half, -4, color);
                }
                g.text(row.sound->text, -row.width / 2, -4, color);
                g.pop();
                y -= 10;
            }
    }
    sounds.erase(std::remove_if(sounds.begin(), sounds.end(), [](const auto& s) { return s.positions.empty(); }), sounds.end());
}

}  // namespace mc
