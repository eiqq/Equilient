#include "previews.h"
#include "picture_screen.h"
#include "../../app_name.h"
#include "../../hud_feed.h"
#include "../../widgets.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace mc::addons {
namespace {
using C = PreviewConfig;
using Preview = LinkPreviews::Preview;
using Color = GuiGraphics::Color;

Color shade(float opacity, int most, Color color) { return Color(std::clamp(opacity, 0.f, 1.f) * float(most)) << 24 | color; }
bool on(const GuiRect& r, double x, double y) { return r.w > 0 && r.h > 0 && x >= r.x && x <= r.right() && y >= r.y && y <= r.bottom(); }
std::pair<int, int> fit(int w, int h, int width, int height, float grow = 1.f) {
    if (w <= 0 || h <= 0) return {1, 1};
    const float k = std::min({float(width) / float(w), float(height) / float(h), 1.f}) * grow;
    return {std::max(1, int(float(w) * k)), std::max(1, int(float(h) * k))};
}
void loadingFrame(GuiGraphics& g, const C& c, const GuiRect& r, float opacity, std::int64_t ms, bool embed, const char* status) {
    g.fill(r.x, r.y, r.right(), r.bottom(), embed ? shade(opacity, 170, 0) : shade(opacity, 187, 0x181818));
    const int period = c.dashLength + c.dashGap, thickness = c.dashThickness;
    const int turn = int(ms / c.dashSpeed % period), forward = c.dashClockwise ? period - turn : turn;
    const auto color = shade(opacity, c.dashAlpha, Color(std::strtoul(c.dashColor.c_str(), nullptr, 16)) & 0xffffff);
    const auto run = [&](int length, int offset, const auto& draw) {
        for (int i = 0; i < length && (color >> 24);) {
            const int phase = (i + offset) % period;
            const int n = std::min(length - i, (phase < c.dashLength ? c.dashLength : period) - phase);
            if (phase < c.dashLength) draw(i, n);
            i += n;
        }
    };
    run(r.w, forward, [&](int i, int n) { g.fill(r.x + i, r.y, r.x + i + n, r.y + thickness, color); });
    run(r.h, forward, [&](int i, int n) { g.fill(r.right() - thickness, r.y + i, r.right(), r.y + i + n, color); });
    run(r.w, period - forward, [&](int i, int n) { g.fill(r.x + i, r.bottom() - thickness, r.x + i + n, r.bottom(), color); });
    run(r.h, period - forward, [&](int i, int n) { g.fill(r.x, r.y + i, r.x + thickness, r.y + i + n, color); });
    if (!status) return;
    auto lines = g.font.split(flatten(previewText(status), g.language), std::max(1, r.w - 8));
    int y = embed ? r.y + (r.h - int(lines.size()) * 9) / 2 : r.y + r.h / 2 - int(lines.size()) * 9 / 2;
    for (const auto& line : lines) {
        if (embed) g.text(line, r.x + 4, y, shade(opacity, 255, 0xaaaaaa));
        else g.centeredText(line, r.x + r.w / 2, y, shade(opacity, 255, 0xcccccc));
        y += 9;
    }
}
void border(GuiGraphics& g, const GuiRect& r, float opacity) {
    g.fill(r.x, r.y, r.right(), r.bottom(), shade(opacity, 221, 0x181818));
    g.outline(r.x, r.y, r.w, r.h, shade(opacity, 102, 0x555555));
}
bool onLink(Font& font, const StyledText& line, double x, const LinkPreviews::Link& link) {
    if (x < 0 || link.token.empty()) return false;
    StyledText prefix;
    std::u32string text;
    std::size_t at = text.npos;
    for (const auto& run : line) {
        if (at == text.npos) {
            prefix.push_back(run);
            if (x < font.width(prefix)) {
                if (run.style.clickEvent) for (const auto& f : run.style.clickEvent->fields)
                    if (f.second.type == Nbt::String && f.second.text.find(link.token) != std::string::npos) return true;
                std::size_t lo = 0, hi = run.text.size();
                while (lo + 1 < hi) {
                    const auto mid = (lo + hi) / 2;
                    prefix.back().text = run.text.substr(0, mid);
                    if (x < font.width(prefix)) hi = mid;
                    else lo = mid;
                }
                at = text.size() + lo;
            }
        }
        text += run.text;
    }
    if (at >= text.size() || text[at] <= U' ') return false;
    const auto token = utf32(link.token);
    if (const auto pos = text.find(token); pos != text.npos) return pos <= at && at < pos + token.size();
    // 주소가 다음 줄로 이어진 경우
    const auto start = text.rfind(U' ', at) + 1, end = text.find(U' ', at);
    if (end == text.npos && token.find(text.substr(start)) == 0) return true;
    return start <= 1 && token.find(text.substr(start, end - start)) != token.npos;
}
}  // namespace

Previews::Previews(ChatPlace place) : at(std::move(place)) {
    // 자원만 다시 읽으면 화면과 말에 붙인 것은 그대로 살아 있다.
    if (at.feed) for (auto& guest : at.feed->hud.guests) if (auto* old = dynamic_cast<Previews*>(guest.get())) {
        pictures = old->pictures, popups = std::move(old->popups), waiting = std::move(old->waiting), reserved = std::move(old->reserved);
        slots = old->slots, marker = old->marker, spread = old->spread, lastUrl = old->lastUrl, lastTime = old->lastTime;
        guideChecked = old->guideChecked, player = std::move(old->player), videoSince = old->videoSince, errorText = old->errorText;
    }
    if (!pictures) pictures = std::make_shared<LinkPreviews>(LinkPreviews::library(at.home, at.ui.options));
    pictures->folder = at.home / "imgur-downloads";
    pictures->reload(at.texture);
    for (auto& p : popups) p.title.clear();
    if (!config().firstRun) guideChecked = true;
    mode = config().displayMode;
}
void Previews::cleared() {
    popups.clear(), waiting.clear(), reserved.clear(), grabbed = -1, lastUrl.clear(), player.reset(), errorText.clear();
}
void Previews::guide(Hud& hud) {
    if (guideChecked || !config().firstRun || at.ui.game.replaying) return;  // 다시 보기에는 보일 수 없다. 다음 서버에서
    guideChecked = true, config().firstRun = false, config().save();
    auto link = LinkPreviews::parse("https://i.imgur.com/bC1CARn.png");
    link.thumbnail = link.original, link.text = "Imgur Preview Guide";
    if (receive(link, true) && config().displayMode == C::CHAT_EMBED) reserve(hud, link);
}
bool Previews::keys(Options& options, Hud& hud) {
    if (at.ui.millis) clock = at.ui.millis();
    guide(hud);
    auto& keys = options.keys;
    static const int newest = keys.find("key.imgurpreview.dismiss"), oldest = keys.find("key.imgurpreview.dismiss_oldest");
    static const int stop = keys.find("key.imgurpreview.close_video"), toggle = keys.find("key.imgurpreview.toggle");
    while (keys.consumeClick(newest)) close();
    while (keys.consumeClick(oldest)) close(true);
    while (keys.consumeClick(stop)) videoOver();
    while (keys.consumeClick(toggle)) {
        config().previewEnabled = !config().previewEnabled;
        config().save();
        hud.setOverlayMessage(Component::translatable("imgurpreview.toggle.message", {Component::literal(config().previewEnabled ? "ON" : "OFF")}));
    }
    return false;
}
bool Previews::settings(const Values&) {
    const auto& c = config();
    const bool relay = mode != c.displayMode || lines != c.chatLines;
    if (mode != c.displayMode) cleared();
    mode = c.displayMode, lines = c.chatLines;
    if (!c.youtubePreview && playing()) videoOver();
    limit(c.maxImages);
    return relay;
}
void Previews::sound(C::Timing when) {
    const auto& c = config();
    if (!c.soundEnabled || c.soundTiming != when || !at.ui.sound) return;
    if (c.soundId.empty() || c.soundId.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_./-:") != std::string::npos) return;
    at.ui.sound(c.soundId, 1.f, float(c.soundPitch) / 100.f);
}
void Previews::limit(int count) {
    while (int(popups.size()) > count) {
        if (popups.front().video) videoOver();
        if (grabbed == popups.front().slot) released();
        popups.erase(popups.begin());
    }
}
bool Previews::receive(const Link& link, bool guideImage) {
    const auto& c = config();
    if (link.key.empty() || at.ui.game.replaying) return false;  // 다시 보기는 아무것도 받지 않는다
    if (lastUrl == link.thumbnail && clock - lastTime < 2000) return c.displayMode == C::HOVER;
    lastUrl = link.thumbnail, lastTime = clock;
    auto& entries = pictures->book->history;
    const auto& server = at.ui.serverName.empty() ? at.ui.address : at.ui.serverName;
    using namespace std::chrono;
    entries.push_back({link, server.empty() ? "Unknown" : server, duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count()});
    if (entries.size() > 16384) entries.pop_front();
    if (c.displayMode == C::HOVER && !guideImage) return true;
    sound(C::ON_DETECT);
    pictures->get(link, clock, false, true);
    if (c.displayMode != C::CHAT_EMBED) {
        limit(c.maxImages - 1);
        if (popups.empty()) slots = 0;
        popups.push_back({link, slots++, clock});
        if (link.youtube() && c.youtubePlayMode == C::AUTO) play(popups.back());
    }
    return true;
}
void Previews::reserve(Hud& hud, const Link& link) {
    auto note = std::make_shared<Found>();
    note->link = link, note->arrived = clock, note->embed = true;
    const auto name = "previews/" + std::to_string(++marker);
    if (reserved.size() >= std::size_t(hud.chatLimit)) reserved.erase(reserved.begin());
    reserved[name] = note, waiting.push_back(note);
    Component space = Component::literal("");
    space.style.insertion = name;
    hud.addChat(std::move(space));
}
void Previews::overlay(const Component& message, Hud& hud) {
    if (!at.ui.language) return;
    if (at.ui.millis) clock = at.ui.millis();
    auto link = LinkPreviews::find(message, *at.ui.language, config());
    if (receive(link) && config().displayMode == C::CHAT_EMBED) reserve(hud, link);
}
ChatGuest::Tail Previews::said(const Said& m, bool fresh, int, std::int64_t now) {
    clock = now;
    if (!m.note && m.local && m.text.style.insertion) {
        auto it = reserved.find(*m.text.style.insertion);
        if (it != reserved.end()) m.note = it->second, reserved.erase(it);
    }
    if (!m.note && fresh && config().previewEnabled) {
        auto note = std::make_shared<Found>();
        note->link = LinkPreviews::find(m.text, m.language, config());
        if (!receive(note->link)) return {};
        note->arrived = now, note->embed = config().displayMode == C::CHAT_EMBED;
        if (note->embed) waiting.push_back(note);
        m.note = note;
    }
    if (!m.note || config().displayMode != C::CHAT_EMBED || !static_cast<Found&>(*m.note).embed) return {};
    Tail result;
    result.rows = config().chatLines, result.width = 300;
    return result;
}
void Previews::row(GuiGraphics& g, const HudInput& in, Note& note, const GuiRect& area, int from, int to, float) {
    auto& m = static_cast<Found&>(note);
    const auto& c = config();
    m.visible = {};
    if (c.displayMode != C::CHAT_EMBED || c.blocks(m.link.text) || to <= from) return;
    const float fade = in.chat.focused ? 1.f : std::clamp(float(10000 - (clock - m.arrived)) / 1000.f, 0.f, 1.f);
    if (!fade) return;
    const float opacity = fade * fade;
    const int w = std::max(1, std::min(300, g.width() / 2));
    const GuiRect frame{area.x, area.y, w, area.h};
    const auto& p = pictures->get(m.link, clock);
    g.enableScissor(frame.x, from, frame.right(), to);
    if (p.failed()) g.text(previewText(p.status()), 4, frame.y + frame.h / 2 - 4, shade(opacity, 255, 0xff5555));
    else if (p.state == Preview::Loading) {
        loadingFrame(g, c, frame, opacity * std::min(1.f, float(clock - m.arrived) / 500), clock, true, p.status());
        in.moving();
    } else {
        const float here = std::clamp(float(clock - p.completed) / float(c.fadeDuration), 0.f, 1.f);
        if (here < 1) loadingFrame(g, c, frame, opacity * (1 - here), clock, true, nullptr), in.moving();
        const auto [dw, dh] = fit(p.width, p.height, frame.w, frame.h);
        const int y = frame.y + (frame.h - dh) / 2;
        if (here > 0 && y < to && y + dh > from) {
            pictures->visible(m.link, clock, false, false, !visible);  // 메뉴를 열어 둔 동안 온 그림도 올려 두어야 그릴 수 있다
            g.blit(p.texture, frame.x, y, frame.x + dw, y + dh, 0, 1, 0, 1, shade(opacity * here, 255, 0xffffff));
        }
        const auto pose = g.pose();  // 애드온이 채팅을 옮기거나 소수로 올려 두었어도 그린 그 자리
        m.visible = {int(pose.m[12]), int(pose.m[13] + float(from) * pose.m[5]), int(float(w) * pose.m[0]), int(float(to - from) * pose.m[5])};
        if (p.picture->frames.size() > 1) in.moving();
    }
    g.disableScissor();
}
void Previews::hover(GuiGraphics& g, const Said& m, int x, int y) {
    const auto& c = config();
    if (!c.previewEnabled || c.displayMode != C::HOVER || !m.note) return;
    auto& link = static_cast<Found&>(*m.note).link;
    if (link.token.empty()) link = LinkPreviews::find(m.text, m.language, c);
    if (link.key.empty() || c.blocks(link.text) || !m.hovered || at.ui.options.chatScale <= 0 ||
        !onLink(g.font, *m.hovered, x / at.ui.options.chatScale - 4, link)) return;
    const auto& p = pictures->visible(link, clock);
    const bool ready = p.state == Preview::Ready;
    const auto [w, h] = ready ? fit(p.width, p.height, c.popupSize, c.popupSize) : std::pair(c.popupSize * 2 / 3, c.popupSize / 2);
    const GuiRect r{std::clamp(x + 8, 0, std::max(0, g.width() - w - 10)), std::max(0, y - h - 24), w + 10, h + 10};
    g.nextStratum();
    if (ready) border(g, r, 1), g.blit(p.texture, r.x + 5, r.y + 5, r.right() - 5, r.bottom() - 5, 0, 1, 0, 1);
    else if (!p.failed()) loadingFrame(g, c, r, 1, clock, false, p.status());
    else g.centeredText(previewText(p.status()), r.x + r.w / 2, r.y + r.h / 2, 0xffff5555);
}

void Previews::arrange(int width, int height) {
    const auto& c = config();
    const auto size = [&](const Popup& p, float scale) {
        if (!p.width) return std::pair(std::max(1, int(float(c.popupSize * 2 / 3) * scale)), std::max(1, int(float(c.popupSize / 2) * scale)));
        int limit = std::max(1, int(float(c.popupSize) * scale));
        auto [w, h] = fit(p.width, p.height, limit, limit);
        return std::pair(w + 10, (p.video ? std::max(1, w * 9 / 16) : h) + 31);
    };
    if (!c.spreadMode) {
        constexpr int dx[]{0, 1, 1, 1, 0, -1, -1, -1}, dy[]{-1, -1, 0, 1, 1, 1, 0, -1};
        for (auto& p : popups) if (!p.moved) {
            p.x = width * c.popupPosX / 100 + p.slot * 20 * dx[c.stackDirection];
            p.y = height * c.popupPosY / 100 + p.slot * 20 * dy[c.stackDirection];
        }
        return;
    }
    const auto place = [&](float scale, bool draw) {
        int x = 5, y = 5, tallest = 0;
        for (auto& p : popups) if (!p.moved) {
            const auto [w, h] = size(p, scale);
            if (x + w > width - 5) x = 5, y += tallest + 8, tallest = 0;
            if (!draw && y + h > height - 5) return false;
            if (draw) {
                float tx = float(c.spreadFromRight ? width - x - w / 2 : x + w / 2);
                float ty = float(std::min(y + h / 2, height - h / 2));
                float dx = tx - p.animX, dy = ty - p.animY;
                if (!p.positioned || (std::abs(dx) < .5f && std::abs(dy) < .5f)) p.animX = tx, p.animY = ty;
                else p.animX += dx * .15f, p.animY += dy * .15f;
                p.positioned = true, p.x = int(std::floor(p.animX + .5f)), p.y = int(std::floor(p.animY + .5f));
            }
            x += w + 8, tallest = std::max(tallest, h);
        }
        return true;
    };
    float lo = .15f, hi = 1.f;
    if (place(1, false)) lo = 1;
    else for (int i = 0; i < 12; ++i) {
        const float mid = (lo + hi) / 2;
        if (place(mid, false)) lo = mid;
        else hi = mid;
    }
    spread = std::abs(lo - spread) < .002f ? lo : spread + (lo - spread) * .12f;
    place(spread, true);
}

void Previews::beforeChat(GuiGraphics& g, const HudInput& in) {
    clock = in.millis;
    history = {};
    const auto& c = config();
    if (!in.chat.focused) released();
    if (c.displayMode == C::CHAT_EMBED || popups.empty()) return;
    popups.erase(std::remove_if(popups.begin(), popups.end(), [&](Popup& p) {
        if (p.video && p.appeared >= 0 && !p.closing) p.until = std::max(p.until, clock + c.popupDuration * 1000LL);
        if (c.blocks(p.link.text)) { if (p.video) videoOver(); return true; }
        return p.until && clock > p.until + (p.failed ? 0 : c.fadeDuration + 100);
    }), popups.end());
    for (auto& p : popups) {
        const auto& pic = pictures->get(p.link, clock);
        p.width = pic.width, p.height = pic.height;
        if (pic.state == Preview::Loading) continue;
        if (p.appeared < 0) {
            p.failed = pic.failed(), p.appeared = std::max(p.born, pic.completed);
            p.until = p.appeared + (p.failed ? 3000 : c.popupDuration * 1000LL);
            if (p.failed && p.video) videoOver();
            if (!p.failed) sound(C::ON_LOAD);
        }
        if (p.until - clock < c.fadeDuration) p.closing = true;
    }
    arrange(g.width(), g.height());
    g.nextStratum();
    for (std::size_t i = 0; i < popups.size(); ++i) paint(g, in, popups[c.stackNewestFirst ? i : popups.size() - 1 - i]);
}
void Previews::paint(GuiGraphics& g, const HudInput& in, Popup& p) {
    const auto& c = config();
    p.header = p.picture = p.close = {};
    const auto& pic = pictures->get(p.link, clock);
    const float scale = c.spreadMode ? spread : 1.f, fade = float(c.fadeDuration);
    if (pic.state == Preview::Loading) {
        int w = int(float(c.popupSize * 2 / 3) * scale), h = int(float(c.popupSize / 2) * scale);
        loadingFrame(g, c, {p.x - w / 2, p.y - h / 2, w, h}, std::min(1.f, float(clock - p.born) / fade), clock, false, pic.status());
        return in.moving();
    }
    if (pic.failed()) {
        if (clock < p.until) g.centeredText(previewText(pic.status()), p.x, p.y, 0xffff5555);
        return in.moving();
    }
    const auto remaining = p.until - clock;
    if (remaining <= 0) return in.lasts(p.until + c.fadeDuration + 101);
    const float start = std::clamp(float(clock - p.appeared) / fade, 0.f, 1.f);
    const float alpha = start < 1 ? start : std::min(1.f, float(remaining) / fade);
    const int size = std::max(1, int(float(c.popupSize) * scale));
    auto [w, h] = fit(pic.width, pic.height, size, size, .85f + .15f * (1 - (1 - start) * (1 - start)));
    if (p.video) h = std::max(1, w * 9 / 16);
    const GuiRect r{p.x - (w + 10) / 2, p.y - (h + 31) / 2, w + 10, h + 31};
    in.moving();
    if (r.right() <= 0 || r.bottom() <= 0 || r.x >= g.width() || r.y >= g.height() || alpha <= 0) return;
    border(g, r, alpha);
    const int x = r.x + 5, y = r.y + 5;
    p.header = {r.x, r.y, r.w, 20};
    const auto label = previewText("popup.close");
    const int closeWidth = g.font.width(visualOrder(flatten(label, g.language)));
    if (p.title.empty() || p.titleWidth != w - closeWidth - 10) {
        p.titleWidth = w - closeWidth - 10;
        p.title = {{{}, previewTrim(g.font, utf32(p.link.text), p.titleWidth, U"...")}};
    }
    g.text(p.title, x, y + 2, shade(alpha, 255, 0xaaaaaa));
    g.text(label, x + w - closeWidth, y + 2, shade(alpha, 255, 0xff5555));
    p.close = {x + w - closeWidth - 3, y - 1, closeWidth + 6, 12};
    p.picture = {x, y + 15, w, h};
    if (in.chat.focused && (on(p.close, in.chat.mouseX, in.chat.mouseY) || on(p.picture, in.chat.mouseX, in.chat.mouseY))) g.cursor = 11;
    if (p.video) {
        g.fill(x, p.picture.y, x + w, p.picture.bottom(), 0xff000000);
        if (!errorText.empty() || !player || player->state() == VideoPlayer::State::Opening) {
            auto status = previewText(!errorText.empty() ? errorText.substr(0, errorText.find(' ')) : player && player->ready() ? "status.loading" : "video.preparing");
            if (auto space = errorText.find(' '); space != errorText.npos) status.extra.push_back(Component::literal(errorText.substr(space)));
            auto rows = g.font.split(flatten(status, g.language), std::max(1, w - 8));
            int sy = p.picture.y + (h - int(rows.size()) * 9) / 2;
            for (const auto& line : rows) g.centeredText(line, p.x, sy, errorText.empty() ? 0xffaaaaaa : 0xffff5555), sy += 9;
        }
    } else {
        const bool outside = p.picture.right() <= 0 || p.picture.x >= g.width() || p.picture.bottom() <= 0 || p.picture.y >= g.height();
        pictures->visible(p.link, clock, false, false, !visible || outside);
        g.blit(pic.texture, x, p.picture.y, x + w, p.picture.bottom(), 0, 1, 0, 1, shade(alpha, 255, 0xffffff));
    }
    const int bar = p.picture.bottom() + 3;
    const float target = std::clamp(float(remaining) / (float(c.popupDuration) * 1000), 0.f, 1.f);
    p.bar += (target - p.bar) * .08f;
    if (std::abs(p.bar - target) < .001f) p.bar = target;
    g.fill(x, bar, x + w, bar + 3, shade(alpha, 51, 0xffffff));
    g.fill(x, bar, x + int(float(w) * p.bar), bar + 3, shade(alpha, 200, 0x3399ff));
}
GuiRect Previews::historyButton(int h, int rows, int labelWidth) { return {4, h - 40 - rows * 9 - 16, labelWidth + 8, 14}; }
void Previews::chatOverlay(GuiGraphics& g, int x, int y, int rows) {
    const auto label = previewText("button.history");
    history = historyButton(g.height(), rows, g.font.width(visualOrder(flatten(label, g.language))));
    const bool hot = on(history, x, y);
    if (hot) g.cursor = 11;
    g.nextStratum();
    g.fill(history.x, history.y, history.right(), history.bottom(), hot ? 0xbb000000 : 0x88000000);
    g.centeredText(label, history.x + history.w / 2, history.y + 3, hot ? 0xffffffff : 0xffbbbbbb);
}

void Previews::dismiss(Popup& p) {
    if (p.closing) return;
    if (p.video) videoOver();
    p.closing = true, p.until = clock + config().fadeDuration;
}
void Previews::close(bool oldest) {
    for (std::size_t i = 0; i < popups.size(); ++i) {
        auto& p = popups[oldest ? i : popups.size() - 1 - i];
        if (p.width && !p.closing && clock < p.until) return dismiss(p);
    }
}
bool Previews::pressed(const MousePress& e, Note* note) {
    if (scrolled(e.x, e.y, 0)) return true;
    if (on(history, e.x, e.y)) {
        if (at.ui.open) at.ui.open(historyScreen(at.ui, pictures));
        return true;
    }
    if (config().displayMode == C::CHAT_EMBED && note) {
        auto& m = static_cast<Found&>(*note);
        if (!on(m.visible, e.x, e.y) || config().blocks(m.link.text)) return false;
        if (at.ui.open) at.ui.open(pictureScreen(at.ui, pictures, m.link));
        return true;
    }
    for (auto it = popups.rbegin(); it != popups.rend(); ++it) if (on(it->close, e.x, e.y)) return dismiss(*it), true;
    for (auto it = popups.rbegin(); it != popups.rend(); ++it) if (on(it->header, e.x, e.y)) {
        grabbed = it->slot, grip = {it->x - int(e.x), it->y - int(e.y)};
        return true;
    }
    for (auto it = popups.rbegin(); it != popups.rend(); ++it) if (on(it->picture, e.x, e.y)) {
        if (it->link.youtube() && config().youtubePreview) play(*it);
        else if (at.ui.open) at.ui.open(pictureScreen(at.ui, pictures, it->link));
        return true;
    }
    return false;
}
bool Previews::dragged(double x, double y) {
    for (auto& p : popups) if (p.slot == grabbed) return p.x = int(x) + grip.first, p.y = int(y) + grip.second, p.moved = true;
    return false;
}
bool Previews::scrolled(double x, double y, double) {
    const auto* p = playing();
    return p && on(p->picture, x, y);
}
Previews::Popup* Previews::playing() {
    for (auto& p : popups) if (p.video) return &p;
    return nullptr;
}
void Previews::play(Popup& p) {
    videoOver();
    p.video = true, videoSince = clock;
}
std::optional<Previews::Video> Previews::video() {
    const auto* p = playing();
    if (!p || !p->picture.w) return {};
    const auto volume = int(std::round(config().videoVolume * std::clamp(at.ui.options.soundVolumes[0], 0., 1.)));
    return Video{p->link.key.substr(8), p->link.start, volume, p->picture};
}
void Previews::videoOver(const std::string& error) {
    player.reset(), errorText = error, videoSince = clock;
    if (auto* p = playing(); p && error.empty()) p->video = false;
}
bool Previews::frame(int scale, bool seen) {
    if (at.ui.millis) clock = at.ui.millis();
    visible = seen;
    if (!guideChecked && at.feed && at.ui.game.entities.find(at.ui.game.playerId)) guide(at.feed->hud);
    bool changed = pictures->poll(clock);
    waiting.erase(std::remove_if(waiting.begin(), waiting.end(), [&](auto& weak) {
        const auto m = weak.lock();
        if (!m) return true;
        const auto* p = pictures->lookup(m->link);
        if (!p || p->failed()) return true;
        if (p->state != Preview::Ready) return false;
        m->pictured = p->completed, sound(C::ON_LOAD);
        return true;
    }), waiting.end());
    auto* owner = playing();
    if (!owner) return changed;
    if (!errorText.empty()) {
        if (clock - videoSince > 5000) videoOver();
        return true;
    }
    auto wanted = video();
    if (!wanted) {
        if (player) player->place(0, 0, 1, 1, false);
        if (!player && clock - videoSince > 20000) videoOver();
        return changed;
    }
    if (!player) {
        if (!at.window || !seen) return changed;
        try {
            player = std::make_unique<VideoPlayer>(at.window, "dev/natives/WebView2Loader.dll", std::filesystem::temp_directory_path() / APP_NAME / "webview2");
            player->play(wanted->id, wanted->start, wanted->volume), videoSince = clock;
        } catch (const std::exception&) { videoOver("video.engine_failed"); return true; }
    }
    player->setVolume(wanted->volume);
    // 플레이어 제목을 누르면 같은 영상의 번호로 만든 주소만 연다.
    if (const auto url = player->takeLink(); !url.empty() && seen && at.ui.link && LinkPreviews::keyOf(url) == owner->link.key)
        at.ui.link(owner->link.url);
    using State = VideoPlayer::State;
    const auto state = player->state();
    const auto& r = wanted->box;
    player->place(r.x * scale, r.y * scale, r.w * scale, r.h * scale, seen && (state == State::Playing || (player->ready() && clock - videoSince > 400)));
    if (state == State::Ended) videoOver();
    else if (state == State::Failed) {
        const int error = player->error();
        videoOver(error == -1 ? "video.engine_failed" : error == -2 ? "video.error (crash)" : error > 0 ? "video.error (" + std::to_string(error) + ")" : "video.error");
    } else if (state == State::Opening && clock - videoSince > 20000) videoOver("video.timeout");
    return true;
}

}  // namespace mc::addons
