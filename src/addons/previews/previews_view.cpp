// 채팅에 올라온 링크의 썸네일 (바닐라에는 없다): 가리킬 때, 채팅 안에, 팝업으로.
// 모양과 조작은 Modrinth 의 Imgur Preview 모드를 따른다: 머리줄에 그 말과 Close, 그림, 남은 시간 막대. 머리줄을 잡아 끌어 옮긴다
#include "previews.h"
#include "picture_screen.h"
#include "../../app_name.h"
#include "../../hud.h"
#include "../../options.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace mc::addons {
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
void border(GuiGraphics& g, const GuiRect& r, float opacity) {
    g.fill(r.x, r.y, r.right(), r.bottom(), shade(opacity, 221, kDark));
    g.outline(r.x, r.y, r.w, r.h, shade(opacity, 102, 0x555555));
}
int startOf(const std::string& url) {  // ?t=43, &start=43, t=43s
    for (const char* name : {"?t=", "&t=", "?start=", "&start="}) if (const auto at = url.find(name); at != url.npos) return std::clamp(std::atoi(url.c_str() + at + std::strlen(name)), 0, 1 << 20);
    return 0;
}
}  // namespace

Previews::Previews(ChatPlace p) : at(std::move(p)) { pictures.folder = at.home / "link-pictures"; }

Previews::Found& Previews::find(const Said& m) {
    if (!m.note) {
        auto found = std::make_shared<Found>();
        found->link = LinkPreviews::find(m.text, m.language), m.note = std::move(found);
    }
    return static_cast<Found&>(*m.note);
}

bool Previews::keys(Options& options, Hud& hud) {
    KeyBinds& all = options.keys;
    static const int turn = all.find("key.equilient.previews"), shut = all.find("key.equilient.closePopup");
    while (all.consumeClick(shut)) close();
    bool changed = false;
    for (; all.consumeClick(turn); changed = true) {
        int& mode = options.extras["linkPreviews"];
        if (mode) previewed = std::exchange(mode, 0);
        else mode = previewed;
        hud.setOverlayMessage(Component::translatable("options.generic_value", {Component::translatable("options.equilient.linkPreviews"), Component::translatable(mode ? "options.equilient.linkPreviews." + std::to_string(mode) : "options.off")}));
    }
    return changed;
}

bool Previews::settings(const Values& of) {
    return show({of("linkPreviews"), of("previewLines"), of("popupSize"), of("popupX"), of("popupY"), of("popupTime"), of("previewSound") != 0, of("videoAutoplay") != 0, of("videoVolume")});
}

bool Previews::show(const Shown& o) {
    if (o.mode != 3) popups.clear();
    const Shown old = std::exchange(shown, o);
    return old.mode != o.mode || old.lines != o.lines;
}

bool Previews::frame(int scale, bool seen) {
    bool changed = pictures.busy() && pictures.poll(at.texture);
    const auto wanted = video();
    if (!wanted) return player.reset(), playingId.clear(), changed;
    if (!player) player = std::make_unique<VideoPlayer>(at.window, "dev/natives/WebView2Loader.dll", std::filesystem::temp_directory_path() / APP_NAME / "webview2");
    if (playingId != wanted->id) player->play(playingId = wanted->id, wanted->start, wanted->volume);
    player->setVolume(wanted->volume);
    if (const std::string url = player->takeLink(); !url.empty() && at.ui.link) at.ui.link(url);
    player->place(wanted->box.x * scale, wanted->box.y * scale, wanted->box.w * scale, wanted->box.h * scale, seen);
    using State = VideoPlayer::State;
    if (const State s = player->state(); s == State::Ended || s == State::Failed) videoOver(s == State::Failed), player.reset(), playingId.clear(), changed = true;
    return changed;
}

// 새 말에 링크가 있으면: 소리를 내고, 채팅 안에 자리를 두거나 팝업을 띄운다
ChatGuest::Tail Previews::said(const Said& m, bool fresh, int width, std::int64_t now) {
    clock = now;
    if (shown.mode < 2) return {};
    Found& found = find(m);
    if (found.link.key.empty()) return {};
    pictures.get(found.link.key);  // 받기 시작한다
    Tail tail;
    if (shown.mode == 2) {  // 빈 줄로 자리를 둔다. 누를 수 있는 글처럼 보이게. 누르는 것은 pressed 가 먼저 본다
        Nbt click, value;
        click.type = Nbt::Compound, value.type = Nbt::String;
        value.text = "open_url", click.fields.emplace_back("action", value);
        value.text = found.link.url, click.fields.emplace_back("url", value);
        tail.style.clickEvent = std::make_shared<const Nbt>(std::move(click));
        tail.rows = shown.lines, tail.width = std::min(width, 300), found.arrived = clock;
    }
    if (!fresh) return tail;
    if (shown.sound && at.ui.sound) at.ui.sound("minecraft:entity.item.pickup", 1, 1.5f);
    if (shown.mode != 3) return tail;
    const bool busy = playing() != nullptr;
    if (popups.size() >= 20) popups.erase(popups.begin() + (busy && popups.front().video));
    add(found.link);
    if (shown.autoplay && !busy) play(found.link);
    return tail;
}

void Previews::row(GuiGraphics& g, const HudInput& in, Note& note, const GuiRect& area, int from, int to, float opacity) {
    Found& m = static_cast<Found&>(note);
    const Preview& p = pictures.get(m.link.key);
    const int top = area.y;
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

void Previews::hover(GuiGraphics& g, const Said& m, int x, int y) {
    if (shown.mode != 1) return;
    const Link& link = find(m).link;
    const Preview* p = link.key.empty() ? nullptr : &pictures.get(link.key);
    if (!p || p->state == Preview::Failed) return;
    const bool ready = p->state == Preview::Ready;
    const auto [w, h] = ready ? fit(*p, shown.size, shown.size) : std::pair(shown.size * 2 / 3, shown.size / 2);
    const GuiRect r{std::clamp(x + 8, 0, std::max(0, g.width() - w - 2 * kPad)), std::max(0, y - h - 2 * kPad - 14), w + 2 * kPad, h + 2 * kPad};  // 링크의 설명은 커서 옆에 뜨니 그 위에
    g.nextStratum();
    if (ready) border(g, r, 1), g.blit(p->texture, r.x + kPad, r.y + kPad, r.right() - kPad, r.bottom() - kPad, 0, 1, 0, 1);
    else waiting(g, r, 1, shade(1, 187, kDark), clock), g.centeredText(say(U"Loading..."), r.x + r.w / 2, r.y + r.h / 2 - 4, 0xffcccccc);
}

void Previews::add(const Link& link) {  // 다 닫혔으면 처음 자리부터 다시 쌓는다
    if (popups.empty()) slots = 0;
    popups.push_back({link, slots++, clock});
}

Previews::Popup* Previews::playing() {
    const auto p = std::find_if(popups.begin(), popups.end(), [](const Popup& q) { return q.video; });
    return p == popups.end() ? nullptr : &*p;
}

void Previews::draw(GuiGraphics& g, const HudInput& in) {
    clock = in.millis;
    popups.erase(std::remove_if(popups.begin(), popups.end(), [&](const Popup& p) { return !p.video && p.until && clock >= p.until; }), popups.end());
    if (popups.empty()) return;
    g.nextStratum();
    const std::int64_t life = shown.seconds * 1000ll;
    GuiRect taken{};  // 재생 중인 영상의 틀. 영상은 늘 맨 위에 뜨는 창이라, 끌어 옮기지 않은 다른 팝업은 옆으로 비킨다
    int beside = 0;
    const auto paint = [&](Popup& p) {
        const Preview& picture = pictures.get(p.link.key);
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
        border(g, p.frame, alpha);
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
    if (Popup* p = playing()) paint(*p), taken = p->frame;
    for (Popup& p : popups) if (!p.video) paint(p);  // 새 것이 위
}

void Previews::dismiss(Popup& p) { p.video = false, p.until = p.until ? std::min(p.until, clock + kFade) : clock; }

void Previews::close() {  // 가장 새 것부터
    for (auto p = popups.rbegin(); p != popups.rend(); ++p) if (!p->until || p->until > clock + kFade) return dismiss(*p);
}

bool Previews::click(double x, double y, Link& open) {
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

bool Previews::pressed(const MousePress& e, Note* on) {
    Link open;
    bool taken = click(e.x, e.y, open);
    if (!taken && on) open = static_cast<Found*>(on)->link, taken = true;
    if (!open.key.empty() && !play(open)) at.ui.open(pictureScreen(at.ui, pictures, open));
    return taken;
}

bool Previews::dragged(double x, double y) {
    for (Popup& p : popups) if (grabbed == p.slot) return p.moved = std::pair(int(x) + grip.first, int(y) + grip.second), true;
    return false;
}

bool Previews::play(const Link& link) {
    if (link.key.compare(0, 8, "youtube/") != 0 || unplayable.count(link.key)) return false;
    auto p = std::find_if(popups.begin(), popups.end(), [&](const Popup& q) { return q.link.key == link.key; });
    if (p == popups.end()) add(link), p = popups.end() - 1;
    for (Popup& q : popups) q.video = &q == &*p;
    return true;
}

std::optional<Previews::Video> Previews::video() {
    const Popup* p = playing();
    if (!p || !p->picture.w || clock - p->appeared < kFade) return std::nullopt;  // 다 커진 다음에
    return Video{p->link.key.substr(8), startOf(p->link.url), shown.volume, p->picture};
}

void Previews::videoOver(bool failed) {
    if (Popup* p = playing()) {
        p->video = false, p->until = clock + shown.seconds * 1000ll;
        if (failed) unplayable.insert(p->link.key);
    }
}

}  // namespace mc::addons
