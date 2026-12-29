// 채팅에 올라온 링크의 썸네일 (바닐라에는 없다): 가리킬 때, 채팅 안에, 팝업으로.
// 모양과 조작은 Modrinth 의 Imgur Preview 모드를 따른다: 머리줄에 그 말과 Close, 그림, 남은 시간 막대. 머리줄을 잡아 끌어 옮긴다
#include "addons.h"
#include "hud.h"
#include "options.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace mc {
namespace {
using Preview = LinkPreviews::Preview;
using Color = GuiGraphics::Color;
constexpr int kFade = 300, kPad = 5, kHeader = 12, kGap = 3, kTimer = 3, kStep = 20;  // 밀리초, 픽셀
constexpr Color kDark = 0x181818, kGray = 0xaaaaaa, kRed = 0xff5555;

Color shade(float opacity, int most, Color color) { return Color(std::clamp(opacity, 0.f, 1.f) * float(most)) << 24 | color; }
StyledText say(std::u32string text) { return {StyledRun{{}, std::move(text)}}; }
std::pair<int, int> fit(const Preview& p, int width, int height) {  // 작은 그림은 키우지 않는다
    const float k = std::min({float(width) / float(p.width), float(height) / float(p.height), 1.f});
    return {std::max(1, int(float(p.width) * k)), std::max(1, int(float(p.height) * k))};
}

void dashes(GuiGraphics& g, const GuiRect& r, Color color, std::int64_t ms) {  // 테두리를 시계 방향으로 도는 점선. 다섯 칸 긋고 다섯 칸 쉰다
    const int turn = int(ms / 30 % 10);
    const auto run = [&](int length, int phase, const auto& draw) {
        for (int i = 0; i < length;) {
            const int p = (i + phase) % 10, n = std::min((p < 5 ? 5 : 10) - p, length - i);
            if (p < 5) draw(i, n);
            i += n;
        }
    };
    run(r.w, 10 - turn, [&](int i, int n) { g.fill(r.x + i, r.y, r.x + i + n, r.y + 1, color); });
    run(r.h, 10 - turn, [&](int i, int n) { g.fill(r.right() - 1, r.y + i, r.right(), r.y + i + n, color); });
    run(r.w, turn, [&](int i, int n) { g.fill(r.x + i, r.bottom() - 1, r.x + i + n, r.bottom(), color); });
    run(r.h, turn, [&](int i, int n) { g.fill(r.x, r.y + i, r.x + 1, r.y + i + n, color); });
}
void waiting(GuiGraphics& g, const GuiRect& r, float opacity, Color background, std::int64_t ms) {
    g.fill(r.x, r.y, r.right(), r.bottom(), background);
    dashes(g, r, shade(opacity, 200, 0xffffff), ms);
}
void frame(GuiGraphics& g, const GuiRect& r, float opacity) {
    g.fill(r.x, r.y, r.right(), r.bottom(), shade(opacity, 221, kDark));
    g.outline(r.x, r.y, r.w, r.h, shade(opacity, 102, 0x555555));
}
int startOf(const std::string& url) {  // ?t=43, &start=43, t=43s
    for (const char* name : {"?t=", "&t=", "?start=", "&start="}) if (const auto at = url.find(name); at != url.npos) return std::clamp(std::atoi(url.c_str() + at + std::strlen(name)), 0, 1 << 20);
    return 0;
}
}  // namespace

const Preview* Hud::preview(Message& m) {
    if (!m.link) m.link = LinkPreviews::find(m.text, *chatLanguage);
    return m.link->key.empty() ? nullptr : &previews.get(m.link->key);
}

bool Hud::previewKeys(Options& options) {
    KeyBinds& keys = options.keys;
    static const int turn = keys.find("key.equilient.previews"), close = keys.find("key.equilient.closePopup");
    while (keys.consumeClick(close)) closePopup();
    bool changed = false;
    for (; keys.consumeClick(turn); changed = true) {
        int& mode = options.extras["linkPreviews"];
        if (mode) previewed = std::exchange(mode, 0);
        else mode = previewed;
        setOverlayMessage(Component::translatable("options.generic_value", {Component::translatable("options.equilient.linkPreviews"), Component::translatable(mode ? "options.equilient.linkPreviews." + std::to_string(mode) : "options.off")}));
    }
    return changed;
}

void Hud::previewOptions(const Options& options) {
    const auto at = [&](const char* id) { return options.extra(id); };
    videoVolume = at("videoVolume");
    previewOptions(PreviewOptions{at("linkPreviews"), at("previewLines"), at("popupSize"), at("popupX"), at("popupY"), at("popupTime"), at("previewSound") != 0, at("videoAutoplay") != 0});
}

void Hud::previewOptions(const PreviewOptions& o) {
    if (shown.mode != o.mode || shown.lines != o.lines) {
        chatCount = 0;
        relayChat();
        for (auto& m : messages) m.lines.clear(), m.popped = true;  // 지난 말은 팝업으로 띄우지 않는다
    }
    if (o.mode != 3) popups.clear();
    shown = o;
}

// 새 말에 링크가 있으면: 소리를 내고, 채팅 안에 자리를 두거나 팝업을 띄운다
void Hud::announce(Message& m) {
    if (shown.mode < 2 || !preview(m)) return;
    if (shown.mode == 2) {  // 빈 줄로 자리를 둔다. 누를 수 있는 글처럼 보이게. 누르는 것은 채팅창이 pictureOn 으로 먼저 본다
        Nbt click, value;
        click.type = Nbt::Compound, value.type = Nbt::String;
        value.text = "open_url", click.fields.emplace_back("action", value);
        value.text = m.link->url, click.fields.emplace_back("url", value);
        Style style;
        style.clickEvent = std::make_shared<const Nbt>(std::move(click));
        m.picture = shown.lines, m.arrived = clock;
        m.lines.insert(m.lines.end(), std::size_t(m.picture), StyledText{StyledRun{style, std::u32string(std::size_t(std::min(chatWidth, 300)) / 4, U' ')}});
    }
    if (std::exchange(m.popped, true)) return;
    if (shown.sound && chime) chime();
    if (shown.mode != 3) return;
    const bool busy = playing() != nullptr;
    if (popups.size() >= 20) popups.erase(popups.begin() + (busy && popups.front().video));
    add(*m.link);
    if (shown.autoplay && !busy) playVideo(*m.link);
}

void Hud::embed(GuiGraphics& g, const HudInput& in, Message& m, int row, int top, int from, int to, float opacity) {  // 채팅 안의 그림. from, to: 보이는 줄들
    const Preview& p = previews.get(m.link->key);
    const GuiRect area{0, top, std::min(chatWidth, 300), m.picture * row};
    g.enableScissor(area.x, from, area.right(), to);
    if (p.state == Preview::Failed) g.text(say(U"Could not load the picture"), 4, top + area.h / 2 - 4, shade(opacity, 255, kRed));
    else if (p.state == Preview::Loading) {
        const float o = opacity * std::min(1.f, float(clock - m.arrived) / 500);
        waiting(g, area, o, shade(o, 170, 0), clock);
        g.text(say(U"Loading..."), 4, top + (area.h - 9) / 2, shade(o, 255, kGray));
        in.moving();
    } else {
        if (!m.pictured) m.pictured = clock;
        const float here = std::min(1.f, float(clock - m.pictured) / kFade), gone = opacity * (1 - here);
        if (gone > .01f) waiting(g, area, gone, shade(gone, 170, 0), clock), in.moving();
        const auto [w, h] = fit(p, area.w, area.h);
        const int y = top + (area.h - h) / 2;
        g.blit(p.texture, 0, y, w, y + h, 0, 1, 0, 1, shade(opacity * here, 255, 0xffffff));
    }
    g.disableScissor();
}

const LinkPreviews::Link* Hud::pictureOn(int row) {
    int left = chatScroll + row;
    for (auto m = messages.rbegin(); m != messages.rend(); left -= int(m->lines.size()), ++m)
        if (left < int(m->lines.size())) return left < m->picture ? &*m->link : nullptr;
    return nullptr;
}

void Hud::hoverPreview(GuiGraphics& g, int row, int x, int y) {
    if (shown.mode != 1) return;
    int left = chatScroll + row;
    auto m = messages.rbegin();
    while (m != messages.rend() && (left -= int(m->lines.size())) >= 0) ++m;
    const Preview* p = m == messages.rend() ? nullptr : preview(*m);
    if (!p || p->state == Preview::Failed) return;
    const bool ready = p->state == Preview::Ready;
    const auto [w, h] = ready ? fit(*p, shown.size, shown.size) : std::pair(shown.size * 2 / 3, shown.size / 2);
    const GuiRect r{std::clamp(x + 8, 0, std::max(0, g.width() - w - 2 * kPad)), std::max(0, y - h - 2 * kPad - 14), w + 2 * kPad, h + 2 * kPad};  // 링크의 설명은 커서 옆에 뜨니 그 위에
    g.nextStratum();
    if (ready) frame(g, r, 1), g.blit(p->texture, r.x + kPad, r.y + kPad, r.right() - kPad, r.bottom() - kPad, 0, 1, 0, 1);
    else waiting(g, r, 1, shade(1, 187, kDark), clock), g.centeredText(say(U"Loading..."), r.x + r.w / 2, r.y + r.h / 2 - 4, 0xffcccccc);
}

void Hud::add(const LinkPreviews::Link& link) {  // 다 닫혔으면 처음 자리부터 다시 쌓는다
    if (popups.empty()) slots = 0;
    popups.push_back({link, slots++, clock});
}

Hud::Popup* Hud::playing() {
    const auto p = std::find_if(popups.begin(), popups.end(), [](const Popup& q) { return q.video; });
    return p == popups.end() ? nullptr : &*p;
}

void Hud::drawPopups(GuiGraphics& g, const HudInput& in) {
    clock = in.millis;
    popups.erase(std::remove_if(popups.begin(), popups.end(), [&](const Popup& p) { return !p.video && p.until && clock >= p.until; }), popups.end());
    if (popups.empty()) return;
    g.nextStratum();
    const std::int64_t life = shown.seconds * 1000ll;
    GuiRect taken{};  // 재생 중인 영상의 틀. 영상은 늘 맨 위에 뜨는 창이라, 끌어 옮기지 않은 다른 팝업은 옆으로 비킨다
    int beside = 0;
    const auto draw = [&](Popup& p) {
        const Preview& picture = previews.get(p.link.key);
        p.x = p.moved ? p.moved->first : g.width() * shown.x / 100 + p.slot * kStep, p.y = p.moved ? p.moved->second : g.height() * shown.y / 100 + p.slot * kStep;
        p.frame = p.picture = p.close = {};
        const bool failed = picture.state == Preview::Failed && !p.video;
        const auto [fw, fh] = p.video ? std::pair(std::max(shown.size, (480 + g.guiScale() - 1) / g.guiScale()), 0)  // 유튜브가 바라는 크기(480x270)보다 작게 두지 않는다
                            : picture.state == Preview::Ready ? fit(picture, shown.size, shown.size) : std::pair(shown.size * 2 / 3 - 2 * kPad, shown.size / 2);
        if (taken.w && !p.video && !p.moved) {
            const int half = fw / 2 + kPad;
            p.x = taken.x - 8 - half - beside * kStep;
            if (p.x < half) p.x = taken.right() + 8 + half + beside * kStep;
            p.y = g.height() * shown.y / 100 + beside++ * kStep;
        }
        if (failed) {
            if (!p.until) p.until = clock + 3000;
            g.centeredText(say(U"Could not load the picture"), p.x, p.y, 0xffff5555);
            return in.lasts(p.until);
        }
        if (picture.state == Preview::Loading && !p.video) {
            const GuiRect r{p.x - fw / 2 - kPad, p.y - fh / 2, fw + 2 * kPad, fh};
            const float o = float(clock - p.born) / kFade;
            waiting(g, r, o, shade(o, 187, kDark), clock);
            g.centeredText(say(U"Loading..."), p.x, p.y - 4, shade(o, 255, 0xcccccc));
            return in.moving();
        }
        if (!p.appeared) p.appeared = clock, p.until = clock + life;
        if (p.video) p.until = std::max(p.until, clock + life);  // 재생하는 동안은 남는다
        const float in0 = std::min(1.f, float(clock - p.appeared) / kFade), alpha = std::min(in0, float(p.until - clock) / kFade), grow = 1 - .15f * (1 - in0) * (1 - in0);
        const int w = std::max(1, int(float(fw) * grow)), h = p.video ? w * 9 / 16 : std::max(1, int(float(fh) * grow));
        p.frame = {0, 0, w + 2 * kPad, kHeader + kGap + h + kGap + kTimer + 2 * kPad};
        p.frame.x = p.x - p.frame.w / 2, p.frame.y = p.y - p.frame.h / 2;
        frame(g, p.frame, alpha);
        const int left = p.frame.x + kPad, top = p.frame.y + kPad;
        const StyledText close = say(U"Close");
        const int closing = g.font.width(close), room = w - closing - 10;
        if (std::exchange(p.room, room) != room) {  // 말이 길면 줄인다
            p.title = utf32(p.link.text);
            if (g.font.width(say(p.title)) > room) {
                while (p.title.size() > 1 && g.font.width(say(p.title + U"...")) > room) p.title.pop_back();
                p.title += U"...";
            }
        }
        g.text(say(p.title), left, top + 2, shade(alpha, 255, kGray));
        g.text(close, left + w - closing, top + 2, shade(alpha, 255, kRed));
        p.close = {left + w - closing - 3, top - 1, closing + 6, kHeader};
        p.picture = {left, top + kHeader + kGap, w, h};
        if (p.video) g.fill(left, p.picture.y, left + w, p.picture.bottom(), shade(alpha, 255, 0));
        if (picture.state == Preview::Ready) g.blit(picture.texture, left, p.picture.y, left + w, p.picture.bottom(), 0, 1, 0, 1, shade(alpha, 255, 0xffffff));
        const int bar = p.picture.bottom() + kGap;
        g.fill(left, bar, left + w, bar + kTimer, shade(alpha, 51, 0xffffff));
        g.fill(left, bar, left + int(float(w) * std::clamp(float(p.until - clock) / float(life), 0.f, 1.f)), bar + kTimer, shade(alpha, 200, 0x3399ff));
        if (alpha < 1) in.moving();
        else in.lasts(std::min(p.until - kFade, clock + std::max<std::int64_t>(1, life / w)));  // 막대가 한 칸 줄 때까지는 그대로다
    };
    if (Popup* p = playing()) draw(*p), taken = p->frame;
    for (Popup& p : popups) if (!p.video) draw(p);  // 새 것이 위
}

void Hud::dismiss(Popup& p) { p.video = false, p.until = p.until ? std::min(p.until, clock + kFade) : clock; }

void Hud::closePopup() {  // 가장 새 것부터
    for (auto p = popups.rbegin(); p != popups.rend(); ++p) if (!p->until || p->until > clock + kFade) return dismiss(*p);
}

bool Hud::clickPopup(double x, double y, LinkPreviews::Link& open) {
    const auto on = [&](const GuiRect& r) { return x >= r.x && x < r.right() && y >= r.y && y < r.bottom(); };
    for (auto p = popups.rbegin(); p != popups.rend(); ++p) {
        if (!on(p->frame)) continue;
        if (on(p->close)) dismiss(*p);
        else if (!on(p->picture)) grabbed = p->slot, grip = {p->x - int(x), p->y - int(y)};  // 머리줄이나 테두리를 잡았다
        else if (!p->video) open = p->link;
        return true;
    }
    return false;
}

bool Hud::dragPopup(double x, double y) {
    for (Popup& p : popups) if (grabbed == p.slot) return p.moved = std::pair(int(x) + grip.first, int(y) + grip.second), true;
    return false;
}

bool Hud::playVideo(const LinkPreviews::Link& link) {
    if (link.key.compare(0, 8, "youtube/") != 0 || unplayable.count(link.key)) return false;
    auto p = std::find_if(popups.begin(), popups.end(), [&](const Popup& q) { return q.link.key == link.key; });
    if (p == popups.end()) add(link), p = popups.end() - 1;
    for (Popup& q : popups) q.video = &q == &*p;
    return true;
}

std::optional<Hud::Video> Hud::video() {
    const Popup* p = playing();
    if (!p || !p->picture.w || clock - p->appeared < kFade) return std::nullopt;  // 다 커진 다음에
    return Video{p->link.key.substr(8), startOf(p->link.url), videoVolume, p->picture};
}

void Hud::videoOver(bool failed) {
    if (Popup* p = playing()) {
        p->video = false, p->until = clock + shown.seconds * 1000ll;
        if (failed) unplayable.insert(p->link.key);
    }
}

}  // namespace mc
