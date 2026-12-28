// 채팅에 올라온 링크의 썸네일 (바닐라에는 없다): 가리킬 때, 채팅 안에, 팝업으로
#include "hud.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace mc {
namespace {
using Preview = LinkPreviews::Preview;
std::pair<int, int> fit(const Preview& p, int width, int height) {
    const float k = std::min(float(width) / float(p.width), float(height) / float(p.height));
    return {std::max(1, int(float(p.width) * k)), std::max(1, int(float(p.height) * k))};
}
constexpr int kFade = 6, kPopups = 3, kBar = 11;
int startOf(const std::string& url) {  // ?t=43, &start=43, t=43s
    for (const char* name : {"?t=", "&t=", "?start=", "&start="}) if (const auto at = url.find(name); at != url.npos) return std::clamp(std::atoi(url.c_str() + at + std::strlen(name)), 0, 1 << 20);
    return 0;
}
}  // namespace

const Preview* Hud::preview(Message& m) {
    if (!m.link) m.link = LinkPreviews::find(m.text, *chatLanguage);
    return m.link->key.empty() ? nullptr : &previews.get(m.link->key);
}

std::pair<int, int> Hud::thumbnail(const Preview& p, int row) const { return fit(p, std::min(chatWidth, shown.lines * row * 2), shown.lines * row - 2); }

// 그림이 다 왔으면 말 아래에 빈 줄로 자리를 두고, 늘어난 줄의 수를 돌려준다
int Hud::makeRoom(Message& m, int row, const Preview* p) {
    if (!p || p->state != Preview::Ready || m.picture || m.lines.empty()) return 0;
    const auto [w, h] = thumbnail(*p, row);
    m.picture = (h + 2 + row - 1) / row;
    Nbt click, value;  // 누를 수 있는 글처럼 보이게. 누르는 것은 채팅창이 pictureOn 으로 먼저 본다
    click.type = Nbt::Compound, value.type = Nbt::String;
    value.text = "open_url", click.fields.emplace_back("action", value);
    value.text = m.link->url, click.fields.emplace_back("url", value);
    Style style;
    style.clickEvent = std::make_shared<const Nbt>(std::move(click));
    m.lines.insert(m.lines.end(), std::size_t(m.picture), StyledText{StyledRun{style, std::u32string(std::size_t(w + 3) / 4, U' ')}});
    return m.picture;
}

void Hud::popUp(Message& m) {
    if (!shown.mode || (shown.mode != 3 && !shown.autoplay) || std::exchange(m.popped, true) || !preview(m)) return;
    const bool busy = !popups.empty() && popups.front().video;
    if (shown.autoplay && !busy && playVideo(*m.link)) return;
    if (shown.mode != 3) return;
    popups.insert(popups.begin() + busy, Popup{*m.link});
    if (popups.size() > kPopups) popups.pop_back();
}

void Hud::previewOptions(const PreviewOptions& o) {
    if (shown.mode != o.mode || shown.lines != o.lines) {
        chatCount = 0;
        relayChat();
        for (auto& m : messages) m.lines.clear(), m.popped = true;  // 지난 말은 팝업으로 띄우지 않는다
    }
    if (!o.mode || (shown.mode == 3 && o.mode != 3)) popups.clear();
    shown = o;
}

bool Hud::playVideo(const LinkPreviews::Link& link) {
    if (link.key.compare(0, 8, "youtube/") != 0 || unplayable.count(link.key)) return false;
    popups.erase(std::remove_if(popups.begin(), popups.end(), [&](const Popup& p) { return p.video || p.link.key == link.key; }), popups.end());
    popups.push_front({link, {}, {}, true});
    if (popups.size() > kPopups) popups.pop_back();
    return true;
}
std::optional<Hud::Video> Hud::video() const {
    if (popups.empty() || !popups.front().video || !popups.front().box.w) return std::nullopt;
    const GuiRect& b = popups.front().box;
    return Video{popups.front().link.key.substr(8), startOf(popups.front().link.url), {b.x, b.y + kBar, b.w, b.h - kBar}};
}
void Hud::videoOver(bool failed) {
    if (popups.empty()) return;
    popups.front().video = false, popups.front().from.reset();
    if (failed) unplayable.insert(popups.front().link.key);
}

Hud::Message* Hud::messageOn(int row) {
    int left = chatScroll + row;
    for (auto m = messages.rbegin(); m != messages.rend(); ++m)
        if ((left -= int(m->lines.size())) < 0) return &*m;
    return nullptr;
}

const LinkPreviews::Link* Hud::pictureOn(int row) {
    int left = chatScroll + row;
    for (auto m = messages.rbegin(); m != messages.rend(); left -= int(m->lines.size()), ++m)
        if (left < int(m->lines.size())) return left < m->picture ? &*m->link : nullptr;
    return nullptr;
}

void Hud::hoverPreview(GuiGraphics& g, int row, int x, int y) {
    Message* m = shown.mode == 1 ? messageOn(row) : nullptr;
    const Preview* p = m ? preview(*m) : nullptr;
    if (!p || p->state == Preview::Failed) return;
    if (p->state == Preview::Loading) return g.deferTooltip({StyledText{StyledRun{{}, U"Loading..."}}}, x, y);
    const auto [w, h] = fit(*p, std::min(p->width, 160), std::min(p->height, 120));
    const int l = std::clamp(x + 8, 3, std::max(3, g.width() - w - 3)), t = std::max(3, y - h - 14);  // 링크의 설명은 커서 옆에 뜨니 그 위에
    g.nextStratum();
    g.fill(l - 2, t - 2, l + w + 2, t + h + 2, 0xff000000);
    g.outline(l - 1, t - 1, w + 2, h + 2, 0xff808080);
    g.blit(p->texture, l, t, l + w, t + h, 0, 1, 0, 1);
}

void Hud::drawPopups(GuiGraphics& g, const HudInput& in) {
    if (popups.empty()) return;
    g.nextStratum();
    const int life = shown.seconds * 20;
    int top = -1;
    for (auto p = popups.begin(); p != popups.end();) {  // 새 것이 위
        const Preview& picture = previews.get(p->link.key);
        if (!p->video && (picture.state == Preview::Failed || (p->from && ticks - *p->from >= life))) { p = popups.erase(p); continue; }
        p->box = {};
        if (p->video) {  // 플레이어는 이 자리 위에 뜨는 창이다. 유튜브가 바라는 크기(480x270)보다 작게 두지 않는다
            const int w = std::min(g.width(), std::max(g.width() * shown.size / 100, (480 + g.guiScale() - 1) / g.guiScale())), h = w * 9 / 16;
            const int x = (g.width() - w) * shown.x / 100;
            top = std::max(0, g.height() - h - kBar) * shown.y / 100;
            p->box = {x, top, w, h + kBar};
            g.fill(x, top, x + w, top + h + kBar, 0xff000000);
            if (picture.state == Preview::Ready) g.blit(picture.texture, x, top + kBar, x + w, top + kBar + h, 0, 1, 0, 1);
            g.text(StyledText{StyledRun{{}, U"YouTube"}}, x + 3, top + 2, 0xffa0a0a0);
            g.text(StyledText{StyledRun{{}, U"x"}}, x + w - 8, top + 1, 0xffffffff);
            top += h + kBar + 4;
        } else if (picture.state == Preview::Ready) {
            if (!p->from) p->from = ticks;
            const auto [w, h] = fit(picture, std::max(40, g.width() * shown.size / 100), g.height() * 6 / 10);
            const int x = (g.width() - w) * shown.x / 100;
            if (top < 0) top = (g.height() - h) * shown.y / 100;
            if (top + h > g.height()) break;
            p->box = {x, top, w, h};
            const bool over = in.chat.focused && in.chat.mouseX >= x && in.chat.mouseX < x + w && in.chat.mouseY >= top && in.chat.mouseY < top + h;
            if (over) p->from = ticks - kFade;  // 가리키는 동안은 사라지지 않는다
            const int age = ticks - *p->from;
            const auto a = std::uint32_t(255 * std::clamp(std::min(age + 1, life - age), 0, kFade) / kFade) << 24;
            g.fill(x - 1, top - 1, x + w + 1, top + h + 1, a);
            g.blit(picture.texture, x, top, x + w, top + h, 0, 1, 0, 1, a | 0xffffff);
            if (over) {
                g.fill(x + w - 11, top, x + w, top + 11, 0xc0000000);
                g.text(StyledText{StyledRun{{}, U"x"}}, x + w - 8, top + 1, 0xffffffff);
            }
            top += h + 4;
        }
        ++p;
    }
}

bool Hud::clickPopup(double x, double y, LinkPreviews::Link& open) {
    for (auto p = popups.begin(); p != popups.end(); ++p) {
        if (!p->box.w || x < p->box.x || x >= p->box.right() || y < p->box.y || y >= p->box.bottom()) continue;
        if (x >= p->box.right() - 11 && y < p->box.y + kBar) popups.erase(p);
        else if (!p->video) open = p->link;
        return true;
    }
    return false;
}

}  // namespace mc
