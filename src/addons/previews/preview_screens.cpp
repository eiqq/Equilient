#include "picture_screen.h"
#include "../../widgets.h"

#include <algorithm>
#include <cmath>
#include <ctime>

namespace mc {
namespace {
using C = PreviewConfig;
using Library = std::shared_ptr<LinkPreviews::Library>;
using History = LinkPreviews::History;
using Text = Component;

GuiRect inner(GuiRect r) { return {r.x + 2, r.y + 2, r.w - 4, r.h - 4}; }  // AbstractSelectionList.Entry 의 getContent...

struct ListScreen : WidgetScreen {
    ListScreen(ScreenHost& h, const char* name, Back b = {}) : WidgetScreen(h), title(previewText(name)), back(std::move(b)) {}
    Component title;
    Back back;
    SelectionList* list = nullptr;
    const Component* screenTitle() const override { return &title; }
    bool inGameUi() const override { return true; }
    void close() override { if (back) back(); else WidgetScreen::close(); }
    void begin(int w, int h, int y, int bottom, int row, int span, int count) {
        Screen::layout(w, h);
        clearWidgets();
        list = &add<SelectionList>({0, y, w, std::max(1, h - bottom - y)}, count, row, span);
        list->inWorld = bool(host.send);
        list->scrollbarX = std::min(w - 6, w / 2 + span / 2 + 8);
        list->showSelection = false;
    }
    void background(GuiGraphics& g) {
        g.nextStratum();
        if (!host.send && host.panorama) host.panorama(g);
        if (host.options.menuBackgroundBlurriness >= 1) g.blurBeforeThisStratum();
        g.blit(host.send ? "minecraft:textures/gui/inworld_menu_background.png" : "minecraft:textures/gui/menu_background.png",
               0, 0, width, height, 0, float(width) / 32, 0, float(height) / 32);
        g.nextStratum();
        g.centeredText(title, width / 2, 13, 0xffffffff);
    }
    void draw(GuiGraphics& g, int x, int y, float t) override {
        background(g);
        WidgetScreen::draw(g, x, y, t);
    }
};

struct BlockedUsersScreen : ListScreen {
    Library book;
    EditBox* name = nullptr;
    std::unique_ptr<Button> remove;
    BlockedUsersScreen(ScreenHost& h, Library lib, Back b) : ListScreen(h, "screen.blocklist", std::move(b)), book(std::move(lib)) {}
    void layout(int w, int h) override {
        begin(w, h, 60, 40, 22, 260, int(book->config.blockedUsers.size()));
        name = &add<EditBox>({w / 2 - 110, 32, 180, 20}, previewText("field.nickname"));
        name->setMaxLength(32);
        name->hint = previewText("field.nickname_placeholder");
        add<Button>({w / 2 + 75, 32, 40, 20}, previewText("button.add"), [this] {
            name->commit();  // 한글은 마지막 글자가 아직 조합 중일 수 있다
            auto value = name->value();
            const auto a = value.find_first_not_of(" \r\n\t");
            if (a == value.npos) return;
            value = value.substr(a, value.find_last_not_of(" \r\n\t") - a + 1);
            auto& users = book->config.blockedUsers;
            if (std::find(users.begin(), users.end(), value) == users.end()) {
                users.push_back(value), book->config.save(), list->setCount(int(users.size()));
            }
            name->setValue("");
        });
        auto red = Component::literal("X");
        red.style.color = 0xff5555;
        remove = std::make_unique<Button>(host, GuiRect{}, red);
        list->drawRow = [this](GuiGraphics& g, int i, GuiRect whole, int x, int y, float t) {
            const GuiRect r = inner(whole);
            g.text(book->config.blockedUsers[i], r.x + 4, r.y + (r.h - 8) / 2, 0xffaaaaaa);
            remove->box = {r.right() - 22, r.y, 20, 20};
            remove->draw(g, x, y, t);
        };
        list->onClick = [this](int i, const MousePress& e) {
            const auto r = inner(list->rowBox(i));
            remove->box = {r.right() - 22, r.y, 20, 20};
            if (remove->pressed(e)) {
                auto& users = book->config.blockedUsers;
                users.erase(users.begin() + i), book->config.save(), list->setCount(int(users.size()));
            }
            return false;
        };
        add<Button>({w / 2 - 75, h - 28, 150, 20}, previewText("button.done"), [this] { close(); });
    }
};

struct ConfigScreen : ListScreen {
    struct Row { Component label; Widget* control = nullptr; bool hex = false; };
    Library book;
    std::vector<Row> rows;
    Button* done = nullptr;
    double scroll = 0;
    bool rebuild = false;
    ConfigScreen(ScreenHost& h, Library lib, Back b, double pos = 0)
        : ListScreen(h, "screen.config", std::move(b)), book(std::move(lib)), scroll(pos) {}
    void category(std::string label) { rows.push_back({label.empty() ? Text{} : previewText("category." + label)}); }
    void button(const char* key, Back run) {
        auto& btn = add<Button>({width / 2 - 140, 0, 280, 20}, previewText(std::string("button.") + key), std::move(run));
        rows.push_back({{}, &btn});
    }
    void cycle(const char* key, Component value, Back change) {
        auto& btn = add<Button>({width / 2 + 18, 0, 120, 20}, std::move(value), [this, change] {
            change(), book->config.save(), rebuild = true;
        });
        rows.push_back({previewText(std::string("config.") + key), &btn});
    }
    void toggle(const char* key, bool& flag, const char* yes = nullptr, const char* no = nullptr) {
        cycle(key, yes ? previewText(flag ? yes : no) : Text::literal(flag ? "ON" : "OFF"), [&flag] { flag = !flag; });
    }
    void slide(const char* key, int C::*field, std::string suffix) {
        const auto& r = C::range(field);
        const int n = book->config.*field;
        auto& knob = add<Slider>({width / 2 + 18, 0, 120, 20}, Text::literal(std::to_string(n) + suffix), double(n - r.low) / (r.high - r.low));
        knob.onChange = [this, &knob, &r, suffix](double value) {
            const int v = r.snap(r.low + value * (r.high - r.low));
            knob.message = Text::literal(std::to_string(v) + suffix);
            knob.value = double(v - r.low) / (r.high - r.low);
            if (std::exchange(book->config.*r.field, v) != v) book->config.save();
        };
        rows.push_back({previewText(std::string("config.") + key), &knob});
    }
    void input(const char* key, std::string& field, bool hex) {
        const int w = hex ? 80 : 160;
        auto& box = add<EditBox>({width / 2 + 138 - w, 0, w, 18});
        box.setMaxLength(hex ? 6 : 100);
        box.setValue(field);
        box.responder = [this, &field, hex](std::string value) {
            if (value.empty() || (hex && !C::hex(value))) return;
            if (hex) for (char& ch : value) if (ch >= 'a' && ch <= 'f') ch -= 32;
            field = std::move(value), book->config.save();
        };
        rows.push_back({previewText(std::string("config.") + key), &box, hex});
    }
    void entries() {
        auto& c = book->config;
        const auto unit = [&](const char* id) {
            if (!host.language) return std::string(id);
            auto it = host.language->entries.find(std::string("imgurpreview.unit.") + id);
            return it == host.language->entries.end() ? std::string(id) : it->second;
        };
        category("general");
        cycle("display_mode", previewText(c.displayMode == C::POPUP ? "mode.popup" : c.displayMode == C::CHAT_EMBED ? "mode.chat_embed" : "mode.hover"),
              [&c] { c.displayMode = C::Mode((c.displayMode + 1) % 3); });
        slide("max_images", &C::maxImages, ""), slide("fade_duration", &C::fadeDuration, "ms");
        toggle("youtube", c.youtubePreview), toggle("twitter", c.twitterPreview), toggle("gif_static", c.gifAsStatic), toggle("cache", c.cacheEnabled);
        button("clear_cache", [this] { book->clearCache(), rebuild = true; });
        button("manage_blocklist", [this] {
            host.open(std::make_unique<BlockedUsersScreen>(host, book, [owner = &host, lib = book, parent = back, pos = list->scroll] {
                owner->open(std::make_unique<ConfigScreen>(*owner, lib, parent, pos));
            }));
        });
        slide("load_timeout", &C::loadTimeoutSeconds, unit("seconds"));
        cycle("timeout_behavior", previewText(c.timeoutBehavior == C::RETRY_ONCE ? "timeout.retry_once" : "timeout.fail_immediately"),
              [&c] { c.timeoutBehavior = c.timeoutBehavior == C::RETRY_ONCE ? C::FAIL_IMMEDIATELY : C::RETRY_ONCE; });
        if (c.displayMode == C::POPUP) {
            category("popup");
            if (c.youtubePreview) {
                cycle("youtube_play", previewText(c.youtubePlayMode == C::AUTO ? "youtube_play.auto" : "youtube_play.click"),
                      [&c] { c.youtubePlayMode = c.youtubePlayMode == C::CLICK ? C::AUTO : C::CLICK; });
                slide("video_volume", &C::videoVolume, "%");
            }
            slide("popup_size", &C::popupSize, "px"), slide("pos_x", &C::popupPosX, "%"), slide("pos_y", &C::popupPosY, "%");
            slide("duration", &C::popupDuration, unit("seconds"));
            toggle("spread_mode", c.spreadMode);
            if (c.spreadMode) toggle("spread_direction", c.spreadFromRight, "spread.right", "spread.left");
            else {
                constexpr const char* directions[] = {"n", "ne", "e", "se", "s", "sw", "w", "nw"};
                cycle("stack_direction", previewText(std::string("direction.") + directions[c.stackDirection]),
                      [&c] { c.stackDirection = C::Direction((c.stackDirection + 1) % 8); });
            }
            toggle("stack_order", c.stackNewestFirst, "order.newest_first", "order.oldest_first");
        } else if (c.displayMode == C::CHAT_EMBED) {
            category("chat_embed");
            slide("image_height", &C::chatLines, unit("lines"));
        } else {
            category("popup");
            slide("popup_size", &C::popupSize, "px");
        }
        category("sound");
        toggle("sound_enabled", c.soundEnabled);
        cycle("sound_timing", previewText(c.soundTiming == C::ON_DETECT ? "timing.on_detect" : "timing.on_load"),
              [&c] { c.soundTiming = c.soundTiming == C::ON_DETECT ? C::ON_LOAD : C::ON_DETECT; });
        input("sound_id", c.soundId, false), slide("sound_pitch", &C::soundPitch, "%");
        category("dash");
        toggle("dash_direction", c.dashClockwise, "direction.cw", "direction.ccw");
        slide("dash_speed", &C::dashSpeed, "ms"), slide("dash_thickness", &C::dashThickness, "px"), slide("dash_alpha", &C::dashAlpha, "");
        input("dash_color", c.dashColor, true), slide("dash_length", &C::dashLength, "px"), slide("dash_gap", &C::dashGap, "px");
        category("");
        button("reset", [this] { book->config.reset(), rebuild = true; });
    }
    void arrange() {
        for (int i = 0; i < int(rows.size()); ++i) if (auto* control = rows[i].control) {
            const auto r = inner(list->rowBox(i));
            control->box.y = r.y + (control->box.h == 18);
            control->visible = control->box.bottom() >= list->box.y && control->box.y < list->box.bottom();
        }
    }
    void layout(int w, int h) override {
        if (list) scroll = list->scroll;
        rows.clear();
        begin(w, h, 32, 32, 25, 280, 0);
        entries();
        list->setCount(int(rows.size()));
        list->setScroll(scroll);
        list->drawRow = [this](GuiGraphics& g, int i, GuiRect whole, int x, int y, float t) {
            const Row& row = rows[i];
            const GuiRect r = inner(whole);
            const int ty = r.y + (r.h - 8) / 2;
            if (!row.control) {
                const int mid = width / 2, line = r.y + r.h / 2, half = widgets::width(host, row.label) / 2 + 6;
                g.fill(mid - 134, line, mid - half, line + 1, 0x66ffffff);
                g.fill(mid + half, line, mid + 134, line + 1, 0x66ffffff);
                g.centeredText(row.label, mid, ty, 0xff55ffff);
                return;
            }
            if (row.control->box.w < 280) g.text(row.label, r.x, ty, 0xffaaaaaa);
            row.control->draw(g, x, y, t);
            if (row.hex) {
                const int left = row.control->box.x;
                const auto& value = static_cast<EditBox*>(row.control)->value();
                g.text("#", left - 10, ty, 0xffaaaaaa);
                if (!value.empty() && value.find_first_not_of("0123456789abcdefABCDEF") == value.npos) {
                    g.fill(left - 30, r.y + 3, left - 14, r.y + 19, 0xff000000 | std::strtoul(value.c_str(), nullptr, 16));
                    g.outline(left - 31, r.y + 2, 18, 18, 0xff555555);
                }
            }
        };
        done = &add<Button>({w / 2 - 75, h - 28, 150, 20}, previewText("button.done"), [this] { close(); });
        std::rotate(children.begin(), children.begin() + 1, children.end());
        arrange();
    }
    void tick() override { if (std::exchange(rebuild, false)) layout(width, height); }
    void draw(GuiGraphics& g, int x, int y, float t) override {
        tick(), arrange(), background(g);
        list->draw(g, x, y, t);
        if (focused()) focused()->drawPreedit(g);
        done->draw(g, x, y, t);
    }
    bool pressed(const MousePress& e) override {
        arrange();
        if (e.y < list->box.y || e.y >= list->box.bottom()) return done->pressed(e);
        return WidgetScreen::pressed(e);
    }
    bool scrolled(double x, double y, double dx, double dy) override {
        const bool used = list->scrolled(x, y, dx, dy);
        arrange();
        return used;
    }
    bool key(const KeyPress& e) override {
        auto* prior = focused();
        const bool used = WidgetScreen::key(e);
        if (prior != focused() && focused()) {
            for (int i = 0; i < int(rows.size()); ++i) if (rows[i].control == focused()) list->ensureVisible(i);
            arrange();
        }
        return used;
    }
};

struct HistoryScreen : ListScreen {
    Pictures pictures;
    std::vector<History> rows;
    std::string query;
    double scroll;
    HistoryScreen(ScreenHost& h, Pictures p, std::string filter, double pos)
        : ListScreen(h, "screen.history"), pictures(std::move(p)), query(std::move(filter)), scroll(pos) {}
    void layout(int w, int h) override {
        const int span = std::max(1, std::min(w - 20, 420));
        if (list) scroll = list->scroll;
        begin(w, h, 48, 32, 62, span, 0);
        auto& edit = add<EditBox>({w / 2 - span / 2, 28, span, 16});
        edit.hint = previewText("history.search_placeholder");
        edit.setValue(query);
        edit.responder = [this](const std::string& value) {
            query = value, rows = pictures->book->search(query);
            list->setCount(int(rows.size()));
        };
        edit.responder(query), list->setScroll(scroll);
        add<Button>({w / 2 - 50, h - 28, 100, 20}, previewText("button.close"), [this] { close(); });
        list->drawRow = [this](GuiGraphics& g, int i, GuiRect r, int, int, float) { row(g, rows[i], inner(r), i == list->hoveredRow); };
        list->onClick = [this](int i, const MousePress&) {
            host.open(pictureScreen(host, pictures, rows[i].link, [owner = &host, p = pictures, filter = query, pos = list->scroll] {
                owner->open(historyScreen(*owner, p, filter, pos));
            }));
            return false;
        };
    }
    void draw(GuiGraphics& g, int x, int y, float t) override {
        ListScreen::draw(g, x, y, t);
        if (pictures->book->history.empty()) g.centeredText(previewText("history.empty"), width / 2, height / 2, 0xff888888);
    }
    void row(GuiGraphics& g, const History& entry, GuiRect r, bool hot) {
        g.fill(r.x, r.y, r.right(), r.bottom(), hot ? 0x44ffffff : 0x22ffffff);
        g.fill(r.x, r.bottom() - 1, r.right(), r.bottom(), 0x11ffffff);
        const int x = r.x + 4, y = r.y + 4, size = r.h - 8;
        g.fill(x, y, x + size, y + size, 0x44000000);
        const auto& link = entry.link;
        const auto time = host.millis ? host.millis() : 0;
        const auto* pic = pictures->book->config.cacheEnabled && pictures->book->cache.count(link.thumbnail) ?
            &pictures->visible(link, time, false, true) : nullptr;
        if (pic && pic->picture) {
            const float scale = std::min({1.f, float(size) / float(pic->width), float(size) / float(pic->height)});
            const int w = std::max(1, int(float(pic->width) * scale)), h = std::max(1, int(float(pic->height) * scale));
            const int l = x + (size - w) / 2, top = y + (size - h) / 2;
            g.blit(pic->texture, l, top, l + w, top + h, 0, 1, 0, 1);
        } else g.centeredText("?", x + size / 2, y + size / 2 - 4, 0xff666666);
        const int tx = x + size + 8, space = r.right() - tx - 4;
        const std::time_t stamp = entry.timestamp / 1000;
        std::tm local{};
        localtime_s(&local, &stamp);
        char label[12]{};
        std::strftime(label, sizeof label, "[%H:%M]", &local);
        g.text(label, tx, y + 4, 0xff888888);
        const int tw = g.font.width(StyledText{{{}, utf32(std::string(label) + " ")}});
        const auto line = [&](const std::u32string& text, int at, std::uint32_t color, int indent = 0) {
            g.text(StyledText{{{}, text}}, tx + indent, at, color);
        };
        line(previewTrim(g.font, utf32(entry.server), space - tw), y + 4, 0xff55ffff, tw);
        const auto chat = utf32(link.text), first = previewTrim(g.font, chat, space);
        line(first, y + 16, 0xffcccccc);
        if (first.size() < chat.size()) line(previewTrim(g.font, chat.substr(first.size()), space, U".."), y + 27, 0xffaaaaaa);
        line(previewTrim(g.font, utf32(link.original), space, U".."), y + size - 8, 0xff6688aa);
    }
};
}  // namespace

void openPreviewConfig(ScreenHost& host, const std::filesystem::path& home, Back back, const OptionHooks*) {
    if (host.open) host.open(std::make_unique<ConfigScreen>(host, LinkPreviews::library(home, host.options), std::move(back)));
}
std::unique_ptr<Screen> historyScreen(ScreenHost& host, Pictures p, std::string query, double scroll) {
    return std::make_unique<HistoryScreen>(host, std::move(p), std::move(query), scroll);
}
}  // namespace mc
