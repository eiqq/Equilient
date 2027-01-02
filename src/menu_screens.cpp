#include "menu_screens.h"
#include "dialog_screen.h"
#include "chat_screen.h"
#include "gen/packet_ids.h"
#include "random.h"
#include "server_ping.h"
#include "widgets.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace mc::menus {
namespace {
Component tr(const char* key) { return Component::translatable(key); }
constexpr unsigned white = 0xffffffff;

struct Constants {
    std::string bugs, feedback, buy;
    std::vector<std::string> dots;
    int interval = 0;
    Constants() {
        std::ifstream file("data/menu_constants.tsv");
        for (std::string key, value; std::getline(file, key, '\t') && std::getline(file, value);) {
            if (key == "bugs") bugs = value;
            if (key == "feedback") feedback = value;
            if (key == "buy") buy = value;
            if (key == "dots") dots.push_back(value);
            if (key == "interval") interval = std::stoi(value);
        }
        if (dots.empty() || interval <= 0) throw std::runtime_error("data/menu_constants.tsv");
    }
};
const Constants& constants() { static const Constants c; return c; }

void backdrop(ScreenHost& host, GuiGraphics& g, bool world, bool panorama, bool blur = true) {
    g.nextStratum();
    if (panorama && host.panorama) host.panorama(g);
    if (panorama) g.blit("textures/gui/title/background/panorama_overlay.png", 0, 0, g.width(), g.height(), 0, 1, 0, 1);
    if (blur && host.options.menuBackgroundBlurriness > 0) g.blurBeforeThisStratum();
    g.blit(world ? "textures/gui/inworld_menu_background.png" : "textures/gui/menu_background.png",
           0, 0, g.width(), g.height(), 0, g.width() / 32.f, 0, g.height() / 32.f);
    g.nextStratum();
}
void red(GuiGraphics& g) {
    g.nextStratum();
    g.fillGradient(0, 0, g.width(), g.height(), 1615855616, std::uint32_t(-1602211792));
    g.nextStratum();
}

// 줄마다 별개로 가운데 정렬한다. 폭이 홀수이면 바깥 레이아웃과 안쪽에서 각각 나눈다.
struct Lines {
    std::vector<StyledText> rows;
    int w = 0;
    int h() const { return int(rows.size()) * 9; }
    void wrap(ScreenHost& host, const Component& text, int limit, bool clip = false) {
        auto& font = *host.font;
        rows = font.split(flatten(text, *host.language), limit);
        if (clip && rows.size() > 15) {
            rows.resize(15);
            auto& line = rows.back();
            StyledText dots{{text.style, U"..."}};
            int space = font.width(line) - font.width(StyledText{{{}, U"..."}});
            while (!line.empty() && font.width(line) > space) {
                if (!line.back().text.empty()) line.back().text.pop_back();
                if (line.back().text.empty()) line.pop_back();
            }
            line.push_back(std::move(dots[0]));
        }
        w = 0;
        for (auto& line : rows) w = std::max(w, font.width(line));
        w = std::min(w, limit);
    }
    void draw(GuiGraphics& g, int cx, int top) const {
        for (auto& line : rows) { g.centeredText(line, cx, top, white); top += 9; }
    }
};

class Question final : public WidgetScreen {
    addons::Panel panel() const override { return {"confirm", true}; }
public:
    using WidgetScreen::WidgetScreen;
    Component title, body, yes, no;
    const Component* screenTitle() const override { return &title; }
    std::optional<Component> warning;
    std::optional<std::string> url;
    Answer answer;
    bool world = true, deathStyle = false;
    int delay = 0;
    Lines lines;
    int titleX = 0, top = 0, bodyX = 0, warnX = 0;
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        const int tw = widgets::width(host, title), ww = warning ? widgets::width(host, *warning) : 0;
        lines.wrap(host, body, w - 50, true);
        const int bw = url ? 308 : 304;
        const int span = std::max({tw, lines.w, ww, bw});
        auto left = [=](int n) { return (w - span) / 2 + (span - n) / 2; };
        titleX = left(tw), bodyX = left(lines.w) + lines.w / 2, warnX = left(ww);
        top = (h - 61 - lines.h() - (warning ? 17 : 0)) / 2;
        int x = left(bw), y = top + 41 + lines.h() + (warning ? 17 : 0);
        int b = url ? 100 : 150;
        add<Button>({x, y, b, 20}, yes, [this] { answer(true); });
        if (url) add<Button>({x + 104, y, b, 20}, tr("chat.copy"), [this] {
            if (host.copy) host.copy(*url);
            answer(false);
        });
        add<Button>({x + bw - b, y, b, 20}, no, [this] { close(); });
        enable();
    }
    void enable() {
        escapeCloses = delay <= 0;
        for (auto& child : children) child->active = escapeCloses;
    }
    void tick() override { if (delay > 0 && --delay == 0) enable(); }
    void close() override { answer(false); }
#if MC >= 260400
    Action escape;  // DeathScreen.TitleConfirmScreen: Esc 는 답이 아니라 앞 화면으로 돌아간다
    bool key(const KeyPress& e) override {
        if (e.key == 41 && escapeCloses && escape) { escape(); return true; }
        return WidgetScreen::key(e);
    }
#endif
    void draw(GuiGraphics& g, int x, int y, float a) override {
        if (deathStyle) red(g);
        else background(host, g, world);
        g.text(title, titleX, top, white);
        lines.draw(g, bodyX, top + 17);
        if (warning) g.text(*warning, warnX, top + 25 + lines.h(), white);
        drawWidgets(g, x, y, a);
    }
};

class Death final : public WidgetScreen {
    addons::Panel panel() const override { return {"death", true}; }
public:
    Portal inPortal() const override { return Portal::Keep; }
    using WidgetScreen::WidgetScreen;
    int ticks = 0;
    bool hardcore = false;
    Component title, score;
    const Component* screenTitle() const override { return &title; }
    std::optional<Component> cause;
    StyledText heading, reason, scoreLine;
    int left = 0, titleX = 0, scoreX = 0;
    bool measured = false;
    void measure() {
        if (measured) return;
        titleX = width / 4 - host.font->width(heading) / 2;
        left = width / 2 - host.font->width(reason) / 2;
        scoreX = width / 2 - host.font->width(scoreLine) / 2;
        measured = true;
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        ticks = 0;
        escapeCloses = false;
        add<Button>({w / 2 - 100, h / 4 + 72, 200, 20}, tr(hardcore ? "deathScreen.spectate" : "deathScreen.respawn"), [this] {
            host.send(packets::play_out::CLIENT_COMMAND, Writer().varint(0));
            children[0]->active = false;
        }).active = false;
        add<Button>({w / 2 - 100, h / 4 + 96, 200, 20}, tr("deathScreen.titleScreen"), [this] {
            if (hardcore) return host.disconnect();
            auto q = std::make_unique<Question>(host);
            q->deathStyle = true;
            q->delay = 20;
            q->title = tr("deathScreen.quit.confirm");
            q->yes = tr("deathScreen.titleScreen"), q->no = tr("deathScreen.respawn");
            q->answer = [&s = host](bool quit) {
                if (quit) return s.disconnect();
                s.send(packets::play_out::CLIENT_COMMAND, Writer().varint(0));
                s.open(nullptr);
            };
#if MC >= 260400
            q->escape = [&s = host, t = title, points = score, why = cause] {
                auto again = std::make_unique<Death>(s);
                again->title = t, again->score = points, again->cause = why;
                s.open(std::move(again));
            };
#endif
            host.open(std::move(q));
        }).active = false;
        heading = visualOrder(flatten(title, *host.language));
        if (cause) reason = visualOrder(flatten(*cause, *host.language));
        scoreLine = visualOrder(flatten(score, *host.language));
        measured = false;
    }
    void tick() override {
        if (ticks < 20 && ++ticks == 20) for (auto& child : children) child->active = true;
    }
    const Style* style(int x, int y, bool (*wanted)(const Style&)) {
        const Style* out = nullptr;
        const float mx = float(x), my = float(y);
        if (const auto* s = host.font->under(heading, titleX, 30, {mx, my, 2}, wanted)) out = s;
        if (const auto* s = cause ? host.font->under(reason, left, 85, {mx, my}, wanted) : nullptr) out = s;
        if (const auto* s = host.font->under(scoreLine, scoreX, 100, {mx, my}, wanted)) out = s;
        return out;
    }
    bool pressed(const MousePress& e) override {
        measure();
        auto s = MC >= 260400 && e.button != 1 ? nullptr : style(int(e.x), int(e.y), clickable);
        if (s && s->clickEvent->string("action") == "open_url") return chatClick(host, *s) >= 0;
        return WidgetScreen::pressed(e);
    }
    void draw(GuiGraphics& g, int x, int y, float a) override {
        red(g);
        drawWidgets(g, x, y, a);
        measure();
        g.push();
        g.scale(2, 2);
        g.text(heading, titleX, 30, white);
        g.pop();
        if (cause) g.text(reason, left, 85, white);
        g.text(scoreLine, scoreX, 100, white);
        if (style(x, y, clickable)) g.cursor = 11;
        if (const auto* s = style(x, y, hoverable)) chatHover(g, *s, x, y, host);
    }
};

class Pause final : public WidgetScreen {
    int bottom = 0;
    addons::Panel panel() const override { addons::Panel p{"pause", true}; return p.below = bottom, p; }
public:
    using WidgetScreen::WidgetScreen;
    bool pauseMenu() const override { return true; }
    PauseOptions opts;
    Component title;
    const Component* screenTitle() const override { return &title; }
    int titleX = 0;
    Action back() { return [&s = host, o = opts] { s.open(pause(s, o)); }; }
    void link(const std::string& url) {
        host.open(confirmLink(host, url, true, [&s = host, restore = back(), url](bool ok) {
            if (ok && s.browse) s.browse(url);
            restore();
        }));
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        title = tr(opts.showMenu ? "menu.game" : "menu.paused");
        titleX = w / 2 - widgets::width(host, title) / 2;
        bottom = 0;
        if (!opts.showMenu) return;
        const auto extra = pauseDialog(host.game.registries, opts.dialogs ? *opts.dialogs : DialogOptions{});
        const int x = (w - 212) / 2 + 4;
        int y = (h - 166 - (extra ? 24 : 0)) / 4 + 50;
        add<Button>({x, y, 204, 20}, tr("menu.returnToGame"), [this] { close(); });
        y += 24;
        add<Button>({x, y, 98, 20}, tr("gui.advancements"), [this] { host.open(advancements(host, opts.session, back())); });
        add<Button>({x + 106, y, 98, 20}, tr("gui.stats"), [this] { host.open(statistics(host, opts.session, back())); });
        y += 24;
        auto icon = [&](int i, const char* id, const char* label, Action action) {
            auto& b = add<Button>({x + 56 + 24 * i, y, 20, 20}, tr(label), action);
            b.kind = Button::Icon, b.sprite = id, b.iconOnly = true, b.iconWidth = b.iconHeight = 15;
            b.active = bool(action);
            if (i != (MC >= 260400 ? 0 : 2)) b.tooltip = b.message;
            return &b;
        };
#if MC >= 260400  // 친구, 다른 플레이어, 버그, 의견
        auto size = [](Button* b, int n) { b->iconWidth = b->iconHeight = n; };
        size(icon(0, "friends/friends", "gui.friends.open", {}), 16);
        size(icon(1, "pause_menu/other_players", "menu.other_players", [this] {
            auto behind = opts;
            behind.topmost = false;
            auto o = opts.social;
            o.below = pause(host, std::move(behind));
            host.open(social(host, opts.session, back(), std::move(o)));
        }), 16);
        size(icon(2, "pause_menu/bug", "menu.reportBugs", constants().bugs.empty() ? Action{} : Action([this] { link(constants().bugs); })), 13);
        size(icon(3, "pause_menu/feedback", "menu.sendFeedback", [this] { link(constants().feedback); }), 20);
#else
        icon(0, "pause_menu/bug", "menu.reportBugs", constants().bugs.empty() ? Action{} : Action([this] { link(constants().bugs); }));
        icon(1, "pause_menu/social_interactions", "menu.sendFeedback", [this] { link(constants().feedback); });
        icon(2, "friends/friends", "gui.friends.open", {});
        icon(3, "pause_menu/player_reporting", "menu.playerReporting", [this] { host.open(social(host, opts.session, back(), opts.social)); });
#endif
        y += 24;
        if (extra) {
            auto& b = add<Button>({x, y, 204, 20}, extra->first, [this, id = extra->second] {
                if (opts.dialogs) host.open(dialogScreen(host, id, *opts.dialogs, pause(host, opts)));
                else if (host.dialog) host.dialog(id);
            });
            b.tooltip = tr("menu.custom_options.tooltip");
            y += 24;
        }
        add<Button>({x, y, 98, 20}, tr("menu.options"), opts.options).active = bool(opts.options);
        add<Button>({x + 106, y, 98, 20}, tr("options.worldOptions.button"), opts.worldOptions).active = bool(opts.worldOptions);
        bottom = y + 48;
        add<Button>({x, y + 24, 204, 20}, tr("menu.disconnect"), [this] {
            if (addons::Controls::confirmLeave)  // 애드온이 물어 달라고 했다. 글과 단추는 본체의 것이다
                return host.open(confirm(host, Component::literal(phrase("Disconnect from this server?", "이 서버에서 나갈까요?")), {}, [&h = host, o = opts](bool yes) {
                    if (yes) h.disconnect();
                    else h.open(pause(h, o));
                }, tr("menu.disconnect"), tr("gui.cancel")));
            children.back()->active = false;
            host.disconnect();
        });
    }
    void draw(GuiGraphics& g, int x, int y, float a) override {
        if (opts.showMenu) backdrop(host, g, true, false, opts.topmost);
        else { g.nextStratum(); g.nextStratum(); }
        drawWidgets(g, x, y, a);
        g.text(title, titleX, opts.showMenu ? 40 : 10, white);
        if (opts.showMenu && opts.nowPlaying) opts.nowPlaying(g);
    }
};
}  // namespace

void background(ScreenHost& host, GuiGraphics& g, bool world) { backdrop(host, g, world, !world); }
const std::string& loadingDots(std::int64_t millis) {
    const auto& c = constants();
    return c.dots[std::size_t(millis / c.interval) % c.dots.size()];
}

ScreenPtr pause(ScreenHost& host, PauseOptions options) {
    auto screen = std::make_unique<Pause>(host);
    if (!options.session) options.session = makeSession();
    screen->opts = std::move(options);
    return screen;
}
ScreenPtr death(ScreenHost& host, std::optional<Component> cause, int score, bool hardcore) {
    auto screen = std::make_unique<Death>(host);
    screen->title = tr(hardcore ? "deathScreen.title.hardcore" : "deathScreen.title");
    auto value = Component::literal(std::to_string(score));
    value.style.color = 0xffff55;
    screen->score = Component::translatable("deathScreen.score.value", {value});
    screen->cause = std::move(cause);
    screen->hardcore = hardcore;
    return screen;
}
ScreenPtr confirm(ScreenHost& host, Component title, Component message, Answer answer, Component yes, Component no, int delay, bool world) {
    auto screen = std::make_unique<Question>(host);
    screen->title = std::move(title), screen->body = std::move(message);
    screen->yes = std::move(yes), screen->no = std::move(no);
    screen->answer = std::move(answer), screen->delay = delay, screen->world = world;
    return screen;
}
ScreenPtr confirmLink(ScreenHost& host, std::string url, bool trusted, Answer answer, bool world) {
    auto screen = std::make_unique<Question>(host);
    screen->title = tr(trusted ? "chat.link.confirmTrusted" : "chat.link.confirm");
    screen->body = Component::literal(url);
    screen->yes = tr(trusted ? "chat.link.open" : "gui.yes"), screen->no = tr(trusted ? "gui.cancel" : "gui.no");
    if (!trusted) {
        screen->warning = tr("chat.link.warning");
        screen->warning->style.color = 0xffcccc;
    }
    screen->url = url, screen->world = world;
    if (!answer) answer = [&host, url](bool ok) {
        if (ok && host.browse) host.browse(url);
        host.open(nullptr);
    };
    screen->answer = std::move(answer);
    return screen;
}

ScreenPtr codeOfConduct(ScreenHost& host, ScreenPtr parent, const std::string& text, std::function<void(bool, bool)> answer) {
    struct Conduct final : WidgetScreen {
    addons::Panel panel() const override { return {"conduct", true}; }
        using WidgetScreen::WidgetScreen;
        ScreenPtr below;
        Component body;
        Lines lines;
        bool remember = false;
        std::function<void(bool, bool)> result;
        void layout(int w, int h) override {
            Screen::layout(w, h);
            clearWidgets();
            escapeCloses = false;
            auto title = tr("multiplayer.codeOfConduct.title"), label = tr("multiplayer.codeOfConduct.check");
            title.style.bold = true, label.style.color = 0xe0e0e0;
            const int tw = widgets::width(host, title), cw = widgets::width(host, label) + 21;
            const int span = std::max(9, w - 100);
            lines.wrap(host, body, span - 8);
            const int size = std::min(lines.h() + 8, std::max(9, h - 100));
            const int x = w / 2, y = (h - 94 - size) / 2;
            add<TextLabel>({(w - tw) / 2, y, tw, 9}, std::move(title));
            auto& area = add<ScrollArea>({(w - span) / 2, y + 29, span, size}, lines.h() + 8);
            area.drawContents = [this, left = area.box.x + 4, top = area.box.y + 4](GuiGraphics& g, int, int, float) {
                int yy = top;
                for (const auto& line : lines.rows) { g.text(line, left, yy, white); yy += 9; }
            };
            add<Checkbox>({(w - cw) / 2, y + 49 + size, cw, 17}, std::move(label), remember, [this](bool v) { remember = v; });
            add<Button>({x - 154, y + 74 + size, 150, 20}, tr("gui.acknowledge"), [this] {
                result(true, remember);
                host.open(std::move(below));
            });
            add<Button>({x + 4, y + 74 + size, 150, 20}, tr("menu.disconnect"), [this] { result(false, false); });
        }
        void tick() override { if (below) below->tick(); }
        void draw(GuiGraphics& g, int x, int y, float a) override {
            background(host, g, false);
            drawWidgets(g, x, y, a);
        }
    };
    auto screen = std::make_unique<Conduct>(host);
    screen->below = std::move(parent), screen->body = Component::literal(text), screen->result = std::move(answer);
    return screen;
}

PackRequest readPack(Reader r) {
    PackRequest req;
    req.pack = {r.uuid(), r.utf(), r.utf(40), r.boolean()};
    if (r.boolean()) req.prompt = Component::fromNbt(Nbt::read(r));
    return req;
}
ScreenPtr resourcePacks(ScreenHost& host, std::vector<PackRequest> pending, PackAnswer reply, Action back, bool world) {
    if (pending.empty()) throw std::invalid_argument("빈 팩 요청");
    // 여러 요청이 겹치면 마지막 요청의 문구와 필수 여부를 쓴다.
    const auto& last = pending.back();
    bool required = last.pack.required;
    auto title = tr(required ? "multiplayer.requiredTexturePrompt.line1" : "multiplayer.texturePrompt.line1");
    auto text = tr(required ? "multiplayer.requiredTexturePrompt.line2" : "multiplayer.texturePrompt.line2");
    if (required) text.style.color = 0xffff55, text.style.bold = true;
    if (last.prompt) text = Component::translatable("multiplayer.texturePrompt.serverPrompt", {text, *last.prompt});
    return confirm(host, std::move(title), std::move(text), [&host, required, list = std::move(pending), reply, back](bool ok) {
        if (back) back(); else host.open(nullptr);
        if (required && !ok && !reply && host.disconnect) host.disconnect();
        auto status = ok ? Session::Accepted : Session::Declined;
        for (const auto& req : list) {
            if (reply) reply(req.pack, status);
            else host.send(packets::play_out::RESOURCE_PACK, Writer().uuid(req.pack.id).varint(status));
        }
    }, tr(required ? "gui.proceed" : "gui.yes"), tr(required ? "menu.disconnect" : "gui.no"), 0, world);
}

}  // namespace mc::menus

namespace mc::menus {
namespace {
class Disconnection final : public WidgetScreen {
    addons::Panel panel() const override { return {"disconnect", true}; }
public:
    using WidgetScreen::WidgetScreen;
    Action back, report;
    addons::Reconnect retry;
    std::int64_t since = 0;
    int seconds = 0, timerY = 0, heading = 0;
    Button *again = nullptr, *cancel = nullptr;
    Component counter;

    void stop() {
        retry = {};
        if (again) again->visible = cancel->visible = false;
    }
    void closed() override { stop(); }
    void reconnect() {
        if (!retry.connect || !retry.delay() || (host.now && host.now() != this)) return stop();
        auto now = std::move(retry.connect);
        stop();
        now();
    }
    void tick() override {
        if (!retry.connect) return;
        const auto wait = retry.delay();
        if (!wait || !host.millis || (host.now && host.now() != this)) return stop();
        const int left = int(std::ceil(std::max(3., *wait) - double(host.millis() - since) / 1000));  // 바로 이을 것(0)이었으면 여기에 오지 않는다
        if (left <= 0) return reconnect();
        const int way = retry.home() ? 2 : retry.back();
        if (seconds == left && heading == way) return;
        seconds = left, heading = way;
        std::string where = way == 2 ? (retry.first.empty() ? phrase("the first server", "처음 서버") : retry.first) : way ? (retry.last.empty() ? phrase("the last server", "이전 서버") : retry.last) : std::string();
        if (where.size() > 40) {  // 남은 시간이 화면 밖으로 밀리지 않게
            std::size_t cut = 37;
            while (cut && (where[cut] & 0xc0) == 0x80) cut--;
            where = where.substr(0, cut) + "...";
        }
        counter = Component::literal(korean ? std::to_string(left) + "초 후 " + (where.empty() ? "" : where + "에 ") + "다시 연결" : "Reconnecting " + (where.empty() ? "" : "to " + where + " ") + "in " + std::to_string(left) + "s");
    }
    bool key(const KeyPress& e) override {
        if (e.key == 41 && retry.connect) {
            stop();
            if (back) back(); else close();
            return true;
        }
        return WidgetScreen::key(e);
    }
    std::string url;
    Component title, reason, label;
    const Component* screenTitle() const override { return &title; }
    Lines lines;
    int top = 0, titleX = 0, bodyX = 0;
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        escapeCloses = false;
        const int tw = widgets::width(host, title);
        lines.wrap(host, reason, w - 50);
        int span = std::max({tw + 20, lines.w + 20, 204});
        auto left = [=](int n) { return (w - span) / 2 + (span - n) / 2; };
        titleX = left(tw), bodyX = left(lines.w) + lines.w / 2;
        again = cancel = nullptr;
        const bool countdown = retry.connect && retry.delay() && host.millis;
        top = (h - 49 - lines.h() - 24 * (1 + int(!url.empty()) + int(bool(report))) - (countdown ? 40 : 0)) / 2;
        int x = left(200), y = top + 51 + lines.h();
        if (countdown) {
            y = std::max(0, std::min(y, h - 64 - 24 * (int(!url.empty()) + int(bool(report)))));
            timerY = y;
            again = &add<Button>({x, y+14, 118, 20}, Component::literal(phrase("Reconnect now", "지금 다시 연결")), [this] { reconnect(); });
            cancel = &add<Button>({x+122, y+14, 78, 20}, Component::literal(phrase("Cancel", "취소")), [this] { stop(); });
            y += 38;
        }
        if (!url.empty()) {
            add<Button>({x, y, 200, 20}, tr("gui.report_to_server"), [this] {
                stop();
                auto restore = std::make_shared<ScreenPtr>(disconnected(host, title, reason, back, url, report, label));
                host.open(confirmLink(host, url, false, [&s = host, restore, link = url](bool ok) {
                    if (ok && s.browse) s.browse(link);
                    s.open(std::move(*restore));
                }, false));
            });
            y += 24;
        }
        if (report) { add<Button>({x, y, 200, 20}, tr("gui.open_report_dir"), [this] { stop(); report(); }); y += 24; }
        add<Button>({x, y, 200, 20}, label, [this] { stop(); if (back) back(); else close(); });
    }
    void draw(GuiGraphics& g, int x, int y, float a) override {
        background(host, g, false);
        g.text(title, titleX, top + 10, white);
        lines.draw(g, bodyX, top + 39);
        if (retry.connect && seconds) g.centeredText(counter, width / 2, timerY, white);
        drawWidgets(g, x, y, a);
    }
};
class Transferring final : public WidgetScreen, public addons::TransferAsk {
    addons::Panel panel() const override { return {"transfer", true}; }
    std::shared_ptr<ServerList> asked = std::make_shared<ServerList>();
    ServerPing pinger;
    std::int64_t since = 0;
    Status last;
    Component title = Component::literal(phrase("The server wants to send you to another server", "서버가 다른 서버로 보내려고 합니다")), where;
public:
    std::function<void(int)> done;
    Transferring(ScreenHost& h, std::string to) : WidgetScreen(h) {
        target = std::move(to);
        where = host.options.hideServerAddress ? tr("selectServer.hiddenAddress") : Component::literal(target);
        asked->visible.emplace_back(target, target);
    }
    const Component* screenTitle() const override { return &title; }
    bool choose(int what) override {  // 그 자리에서 전한다. 미루면 그사이에 온 패킷이 답을 지운다
        const auto answer = std::exchange(done, nullptr);
        if (answer) over = what == 3;
        return answer ? answer(what), true : false;
    }
    bool over = false;  // 여기 남기로 했다. 이 화면을 그리는 도중에도 고르므로 다음 틱에 닫는다. 그사이 다른 물음이 위에 떴으면 그것이 닫힌 다음에
    bool stays = false;  // Esc 는 이 서버에 남는 것이다. 애드온이 부탁했을 때만
    void close() override { choose(stays ? 3 : 2); }
    void closed() override { pinger.cancel(); if (asked->visible[0].state == ServerData::State::Pinging) asked->visible[0].state = ServerData::State::Initial; }
    Status status() override {
        ServerData& s = asked->visible[0];
        const std::int64_t time = host.millis ? host.millis() : 0;
        if (s.state != ServerData::State::Pinging && (!since || time - since >= 1000)) s.state = ServerData::State::Initial, pinger.start(s);
        return last;
    }
    void tick() override {
        if (over) return host.open(nullptr);
        pinger.poll(*asked, [this](int, bool) {
            const ServerData& s = asked->visible[0];
            if (s.state == ServerData::State::Initial || s.state == ServerData::State::Pinging) return;
            static const Language none;
            const Language& words = host.language ? *host.language : none;
            since = std::max<std::int64_t>(1, host.millis ? host.millis() : 0), last.known = true, last.online = s.state != ServerData::State::Unreachable;
            last.players = last.online ? s.online : -1, last.most = last.online ? s.maximum : -1, last.ping = last.online ? int(s.ping) : -1;
            last.version = last.online ? plainText(s.version, words) : "", last.text = last.online ? plainText(s.motd, words) : "";
        });
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        const int x = w / 2 - 100, y = h / 2 - 10;
        add<Button>({x, y, 200, 20}, Component::literal(phrase("Go there", "이동")), [this] { choose(0); });
        add<Button>({x, y + 24, 200, 20}, Component::literal(phrase("Go without telling it was a transfer", "넘어온 것을 알리지 않고 이동")), [this] { choose(1); });
        add<Button>({x, y + 48, 200, 20}, tr("gui.toMenu"), [this] { choose(2); });
    }
    void draw(GuiGraphics& g, int x, int y, float a) override {
        background(host, g, false);
        g.centeredText(title, width / 2, height / 2 - 50, white);
        g.centeredText(where, width / 2, height / 2 - 34, 0xffa0a0a0);
        drawWidgets(g, x, y, a);
    }
};
class Reconfiguring final : public WidgetScreen {
    addons::Panel panel() const override { return {"loading", true}; }
public:
    using WidgetScreen::WidgetScreen;
    Action disconnect;
    int delay = 600;
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        escapeCloses = false;
        add<Button>({(w - 150) / 2, (h + 9) / 2, 150, 20}, tr("menu.disconnect"), disconnect).active = !delay;
    }
    void tick() override { if (delay && !--delay) children.front()->active = true; }
    void draw(GuiGraphics& g, int x, int y, float a) override {
        background(host, g, false);
        g.centeredText(tr("connect.reconfiguring"), width / 2, (height - 49) / 2, white);
        drawWidgets(g, x, y, a);
    }
};
class Message final : public WidgetScreen {
    addons::Panel panel() const override { return {"message", true}; }
public:
    using WidgetScreen::WidgetScreen;
    Component title, body, label;
    const Component* screenTitle() const override { return &title; }
    bool generic = false, world = true, completed = false;
    Lines lines;
    Action callback;
    int delay = 0;
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        escapeCloses = false;
        if (generic) {
            int tw = widgets::width(host, title);
            lines.wrap(host, title, tw);
            auto& text = add<TextLabel>({w / 2 - (tw + 24) / 2, h / 2 - 4, tw + 24, lines.h() + 24}, title, true, true);
            text.padding = 12;
        } else {
            lines.wrap(host, body, 360);
            if (callback) {
                int y = std::min(120 + std::max(int(lines.rows.size()) + 1, 5) * 9, h - 40);
                add<Button>({(w - 150) / 2, y, 150, 20}, label, callback);
                escapeCloses = completed;
            }
        }
    }
    void tick() override {
        if (delay > 0) --delay;
        if (callback) children[0]->active = delay == 0, escapeCloses = completed && !delay;
    }
    void close() override { if (callback) callback(); }
    void draw(GuiGraphics& g, int x, int y, float a) override {
        backdrop(host, g, world, generic || !world);
        drawWidgets(g, x, y, a);
        if (generic) return;
        g.centeredText(title, width / 2, 80, white);
        if (!completed) {
            const auto t = host.millis ? host.millis() : 0;
            g.centeredText(loadingDots(t), width / 2, 120, 0xffa0a0a0);
        }
        lines.draw(g, width / 2, completed ? 120 : 132);
    }
};
class Win final : public Screen {
    addons::Panel panel() const override { return {"credits", true}; }
public:
    Portal inPortal() const override { return Portal::Keep; }
    using Screen::Screen;
    std::string player;
    std::function<void(GuiGraphics&)> portal;
    Action removed;
    struct Row { StyledText text; bool centered = false; };
    std::vector<Row> rows;
    float scroll = 0;
    bool space = false, up = false, left = false, right = false, done = false, loaded = false, egg = false;

    void poem(const std::string& file) {
        std::istringstream input(file);
        LegacyRandom rng(8124371);
        const std::string token = "§f§k§a§b";
        for (std::string line; std::getline(input, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            for (auto i = line.find("PLAYERNAME"); i != std::string::npos; i = line.find("PLAYERNAME", i + player.size()))
                line.replace(i, 10, player);
            for (auto i = line.find(token); i != std::string::npos; i = line.find(token, i))
                line.replace(i, token.size(), "§f§k" + std::string(3 + rng.nextInt(4), 'X'));
            for (auto& row : host.font->split({{{}, utf16(line)}}, 256)) rows.push_back({std::move(row)});
            rows.emplace_back();
        }
        rows.resize(rows.size() + 8);
    }
    void credits(const Json& list) {
        auto add = [this](const std::string& s, unsigned color, bool center) {
            Style style;
            style.color = color;
            rows.push_back({visualOrder({{style, utf16(s)}}), center});
        };
        for (const auto& section : list.items()) {
            add("============", 0xffffff, true);
            add(section.at("section").string(), 0xffff55, true);
            add("============", 0xffffff, true);
            rows.resize(rows.size() + 2);
            for (const auto& d : section.at("disciplines").items()) {
                const auto& name = d.at("discipline").string();
                if (!name.empty()) add(name, 0xffff55, true), rows.resize(rows.size() + 2);
                for (const auto& t : d.at("titles").items()) {
                    add(t.at("title").string(), 0xaaaaaa, false);
                    for (const auto& n : t.at("names").items()) add("           " + n.string(), 0xffffff, false);
                    rows.resize(rows.size() + 2);
                }
            }
        }
    }
    void load() {
        if (loaded || !host.resources || !host.font) return;
        loaded = true;
        egg = host.millis && LegacyRandom(host.millis()).nextFloat() < 1.e-4f;
        for (const std::string_view path : {"texts/end.txt", "texts/credits.json", "texts/postcredits.txt"}) {
            try {
                if (auto file = host.resources->read(path)) {
                    if (path == "texts/credits.json") credits(Json::first(*file));
                    else poem(*file);
                }
            } catch (const std::exception&) {}  // 팩의 한 파일이 깨져도 다음 부분은 보인다.
        }
    }
    void finish() {
        if (done) return;
        done = true;
        host.send(packets::play_out::CLIENT_COMMAND, Writer().varint(0));
        host.open(nullptr);
    }
    void closed() override { if (removed) removed(); }
    void tick() override {
        if (scroll > int(rows.size()) * 12 + height * 2 + 24) finish();
    }
    bool press(int k, bool down) {
        if (k == 41 && down) finish();
        else if (k == 82) up = down;
        else if (k == 44) space = down;
        else if (k == 224) left = down;
        else if (k == 228) right = down;
        else return false;
        return true;
    }
    bool key(const KeyPress& e) override { return press(e.key, true); }
    bool keyUp(const KeyPress& e) override { return press(e.key, false); }
    void draw(GuiGraphics& g, int, int, float delta) override {
        load();
        g.nextStratum();
        if (portal) portal(g);
        g.nextStratum();
        g.blit("minecraft:textures/misc/credits_vignette.png", 0, 0, width, height, 0, 1, 0, 1, white, "vignette");
        const float speed = (up ? -.5f : .5f) * (space ? 5.f + (int(left) + int(right)) * 15.f : 1.f);
        scroll = std::max(0.f, scroll + delta * speed);
        const int x = width / 2, logo = height + 50;
        g.push();
        g.translate(0, -scroll);
        g.nextStratum();
        if (logo < scroll + height && logo + 51 > scroll) {
            g.blit(egg ? "minecraft:textures/gui/title/minceraft.png" : "minecraft:textures/gui/title/minecraft.png",
                   x - 128, logo, x + 128, logo + 44, 0, 1, 0, 44.f / 64);
            g.blit("minecraft:textures/gui/title/edition.png", x - 64, logo + 37, x + 64, logo + 51, 0, 1, 0, 14.f / 16);
        }
        const int first = std::max(0, (int(scroll) - logo - 120) / 12);
        for (int i = first; i < int(rows.size()); ++i) {
            const int y = logo + 100 + i * 12;
            if (y - scroll >= height) break;
            if (y - scroll + 20 <= 0) continue;
            if (i == int(rows.size()) - 1) g.translate(0, std::max(0.f, (height / 2 - 6) - (y - scroll)));
            if (rows[i].centered) g.centeredText(rows[i].text, x, y, white);
            else g.text(rows[i].text, x - 128, y, white);
        }
        g.pop();
    }
};

class Loading final : public Screen {
    addons::Panel panel() const override { return {"loading", true}; }
public:
    using Screen::Screen;
    std::shared_ptr<Terrain> info;
    std::int64_t start = 0, ready = -1;
    float progress = 0;
    Component title = tr("multiplayer.downloadingTerrain");
    const Component* screenTitle() const override { return &title; }
    void tick() override {
        progress += (info->progress.value_or(0) - progress) * .2f;
        if (!info->packetsReceived) return;
        auto now = host.millis ? host.millis() : 0;
        if (ready < 0 && (info->sectionReady || info->outsideHeight || host.game.ghost() || host.game.health <= 0 || now - start > 30000))
            ready = now;
        if (ready >= 0 && now - ready >= info->closeDelayMs) host.open(nullptr);
    }
    void draw(GuiGraphics& g, int, int, float) override {
        if (info->reason == LoadReason::Other) backdrop(host, g, true, true);
        else {
            g.nextStratum();
            if (const auto* sprite = info->reason == LoadReason::Nether && info->nether ? info->nether() : nullptr)
                g.atlasSprite(*sprite, 0, 0, width, height, white, "gui_opaque_textured_background");
            else if (info->portal) info->portal(g);
            else g.fill(0, 0, width, height, 0xff000000);
            g.nextStratum();
        }
        int x = width / 2, y = height / 2 - 50;
        g.centeredText(title, x, y, white);
        if (info->progress) {
            g.fill(x - 100, y + 12, x + 100, y + 14, 0xff000000);
            g.fill(x - 100, y + 12, x - 100 + int(progress * 200 + .5f), y + 14, 0xff00ff00);
        }
    }
};

}  // namespace

ScreenPtr reconfiguring(ScreenHost& host, Action disconnect) {
    auto screen = std::make_unique<Reconfiguring>(host);
    screen->disconnect = std::move(disconnect);
    return screen;
}

ScreenPtr disconnected(ScreenHost& host, Component title, Component reason, Action back, std::string url, Action report, Component button, addons::Reconnect retry) {
    auto screen = std::make_unique<Disconnection>(host);
    if (retry.connect && retry.delay() && host.millis) screen->since = host.millis(), screen->retry = std::move(retry);
    screen->title = std::move(title), screen->reason = std::move(reason), screen->label = std::move(button);
    screen->back = std::move(back), screen->report = std::move(report), screen->url = std::move(url);
    return screen;
}
ScreenPtr transfer(ScreenHost& host, std::string target, std::function<void(int)> choose, bool escapeStays) {
    auto screen = std::make_unique<Transferring>(host, std::move(target));
    screen->done = std::move(choose), screen->stays = escapeStays;
    return screen;
}
ScreenPtr message(ScreenHost& host, Component title, bool world) {
    auto screen = std::make_unique<Message>(host);
    screen->generic = true, screen->world = world, screen->title = std::move(title);
    return screen;
}
ScreenPtr waiting(ScreenHost& host, Component title, Component message, Component label, Action button, bool completed, bool world) {
    auto screen = std::make_unique<Message>(host);
    screen->title = std::move(title), screen->body = std::move(message), screen->label = std::move(label);
    screen->callback = std::move(button), screen->completed = completed, screen->world = world;
    screen->delay = completed ? 20 : 0;
    return screen;
}
void demoEvent(ScreenHost& host, Hud& hud, float value) {
    const auto& keys = host.options.keys;
    static const Language none;
    auto key = [&](const char* id) { return keys.display(keys.find(id), host.language ? *host.language : none); };
    auto hint = [&](const char* id, const char* binding) { return Component::translatable(id, {key(binding)}); };
    auto movement = [&](const char* id) { return Component::translatable(id, {key("key.forward"), key("key.left"), key("key.back"), key("key.right")}); };
    if (value == 0) {
        struct Demo final : WidgetScreen {
    addons::Panel panel() const override { return {"demo", true}; }
            using WidgetScreen::WidgetScreen;
            Component controls;
            Lines title, help, full;
            int top = 0, span = 0;
            void layout(int w, int h) override {
                Screen::layout(w, h);
                clearWidgets();
                if (!host.font || !host.language) return;
                Component heading = tr("demo.help.title");
                heading.style.bold = true;
                title.wrap(host, heading, 214);
                help.wrap(host, controls, 214);
                full.wrap(host, tr("demo.help.fullWrapped"), 214);
                span = title.h() + help.h() + full.h() + 56;
                top = (h - span) / 2;
                const int x = (w - 214) / 2, y = top + span - 20;
                add<Button>({x, y, 104, 20}, tr("demo.help.buy"), [this] {
                    host.open(confirmLink(host, constants().buy, true));
                }).active = !constants().buy.empty();
                add<Button>({x + 110, y, 104, 20}, tr("demo.help.later"), [this] { close(); });
            }
            void draw(GuiGraphics& g, int mx, int my, float a) override {
                if (children.empty()) layout(width, height);
                background(host, g);
                g.sprite("popup/background", (width - 214) / 2 - 18, top - 18, 250, span + 36);
                g.nextStratum();
                title.draw(g, width / 2, top);
                help.draw(g, width / 2, top + title.h() + 12);
                full.draw(g, width / 2, top + title.h() + help.h() + 24);
                drawWidgets(g, mx, my, a);
            }
        };
        auto screen = std::make_unique<Demo>(host);
        screen->controls = movement("demo.help.movementShort");
        for (auto& line : {tr("demo.help.movementMouse"), hint("demo.help.jump", "key.jump"), hint("demo.help.inventory", "key.inventory")}) {
            screen->controls.extra.push_back(Component::literal("\n"));
            screen->controls.extra.push_back(line);
        }
        return host.open(std::move(screen));
    }
    Component message;
    if (value == 101) message = movement("demo.help.movement");
    else if (value == 102) message = hint("demo.help.jump", "key.jump");
    else if (value == 103) message = hint("demo.help.inventory", "key.inventory");
    else if (value == 104) message = hint("demo.day.6", "key.screenshot");
    else return;
    hud.addChat(std::move(message));
}

ScreenPtr win(ScreenHost& host, std::string player, std::function<void(GuiGraphics&)> portal, Action removed) {
    auto screen = std::make_unique<Win>(host);
    screen->player = std::move(player), screen->portal = std::move(portal), screen->removed = std::move(removed);
    return screen;
}
bool isLoading(const Screen* screen) {
    return screen && dynamic_cast<const Loading*>(screen);
}
ScreenPtr loading(ScreenHost& host, std::shared_ptr<Terrain> info) {
    auto screen = std::make_unique<Loading>(host);
    screen->info = info ? std::move(info) : std::make_shared<Terrain>();
    screen->start = host.millis ? host.millis() : 0;
    return screen;
}
ScreenPtr restrictions(ScreenHost& host, Action back, Action settings) {
    struct Restrictions final : WidgetScreen {
    addons::Panel panel() const override { return {"restrictions", true}; }
        using WidgetScreen::WidgetScreen;
        Action previous, options;
        TextLabel *reason = nullptr, *permissions = nullptr;
        void close() override { previous(); }
        void layout(int w, int h) override {
            Screen::layout(w, h);
            clearWidgets();
            const int x = w / 2;
            const bool allowed = host.game.chatAllowed, messages = host.options.chatVisibility == 0 && allowed, commands = host.options.chatVisibility != 2;
            add<TextLabel>({0, 12, w, 9}, tr("restrictions_screen.title")).alignment = .5f;
            auto label = tr(!allowed && host.options.chatVisibility == 0 ? "chat_restriction.disabled_by_profile" : commands ? "chat_restriction.chat_disabled_by_options" : "chat_restriction.chat_and_commands_disabled_by_options");
            label.style.bold = true, label.style.color = 0xff5555;
            reason = &add<TextLabel>({x - 129, 33, 258, 0}, std::move(label), true, true);
            const int y = reason->box.bottom();
            if (!allowed && host.options.chatVisibility == 0) add<Button>({x - 100, y, 200, 20}, tr("chat_restriction.disabled_by_profile.action"), [this] { host.browse("https://aka.ms/JavaAccountSettings"); });
            else add<Button>({x - 100, y, 200, 20}, tr("chat_restriction.chat_disabled_by_options.action"), options);
            Component list;
            auto line = [&](const char* key, bool allowed) {
                if (!list.extra.empty()) list.extra.push_back(Component::literal("\n"));
                Component text = Component::translatable(std::string("restrictions_screen.permission.") + key + (allowed ? ".allowed" : ".denied"));
                text.style.color = allowed ? 0x55ff55 : 0xff5555;
                list.extra.push_back(std::move(text));
            };
            line("send_messages", messages);
            line("send_commands", commands);
            line("receive_system_messages", commands);
            line("receive_player_messages", messages);
            permissions = &add<TextLabel>({x - 129, y + 30, 258, 0}, std::move(list), true, true);
            reason->showBorder = permissions->showBorder = false;
#if MC >= 260400
            add<Button>({x - 154, h - 26, 150, 20}, tr("options.online.xboxSettings"), [this] { if (host.link) host.link("https://aka.ms/MinecraftJavaXboxPrivacyAndSafety"); });
            add<Button>({x + 4, h - 26, 150, 20}, tr("gui.done"), previous);
#else
            add<Button>({x - 100, h - 26, 200, 20}, tr("gui.done"), previous);
#endif
        }
        void draw(GuiGraphics& g, int x, int y, float a) override {
            background(host, g);
            reason->fillBackground = reason->focused, permissions->fillBackground = permissions->focused;
            drawWidgets(g, x, y, a);
        }
    };
    auto screen = std::make_unique<Restrictions>(host);
    screen->previous = std::move(back), screen->options = std::move(settings);
    return screen;
}
ScreenPtr sleeping(ScreenHost& host, ChatSession& chat, Hud& hud, std::string initial) {
    struct Sleeping final : ChatScreen {
        Hud& log;
        HudInput view;
        Sleeping(ScreenHost& h, ChatSession& session, Hud& history, std::string text)
            : ChatScreen(h, session, history, std::move(text), true), log(history) {}
        void draw(GuiGraphics& g, int x, int y, float a) override {
            g.nextStratum();
            // Hud::chat이 다음 층을 연다. 입력 배경과 퇴장 버튼도 그 층에 그린다.
            if (visibleLine || chat.restricted || chat.queued) {
                ChatScreen::draw(g, x, y, a);
                return;
            }
            chat.mouseX = x, chat.mouseY = y;
            view.chat = chat;
            view.backgroundOpacity = backgroundOpacity;
            log.draw(g, view, Hud::Chat);
            auto alpha = std::uint32_t(std::clamp(backgroundOpacity, 0.f, 1.f) * 255) << 24;
            g.fill(2, height - 14, width - 2, height - 2, host.options.backgroundForChatOnly ? 0x80000000u : alpha);
            drawEditor(g, x, y, a);
        }
    };
    return std::make_unique<Sleeping>(host, chat, hud, std::move(initial));
}
}  // namespace mc::menus
