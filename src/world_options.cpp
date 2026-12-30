#include "world_options.h"
#include "widgets.h"
#include "gen/packet_ids.h"
#include <algorithm>

namespace mc {
namespace {
using namespace world_options_detail;
using Action = std::function<void()>;
Component tr(const char* key) { return Component::translatable(key); }

struct LevelOptions {
    int epoch = 0, difficulty = normalDifficulty;
    bool hardcore = false, locked = false;
};
LevelOptions& level(ScreenHost& host) {
    if (!host.levelOptions) host.levelOptions = std::make_shared<LevelOptions>(LevelOptions{host.game.epoch});
    return *static_cast<LevelOptions*>(host.levelOptions.get());
}

class Area final : public ScrollArea {
public:
    using ScrollArea::ScrollArea;
    using ScrollArea::drawScrollbar;
};

class DifficultyControl final : public CycleButton {
    int shown = -1;
public:
    using CycleButton::CycleButton;
    void render(GuiGraphics& g, int x, int y, float partial) override {
        // 일반 주기 단추와 달리 두 번역 인자를 매 프레임 조립하지 않는다.
        if (index != shown) {
            message = Component::translatable("options.generic_value", {tr("options.difficulty"), values[index]});
            shown = index;
        }
        Button::render(g, x, y, partial);
    }
};

class General final : public WidgetScreen, public std::enable_shared_from_this<General> {
    Action back;
    Area content;
    TextLabel *title = nullptr, *general = nullptr;
    CycleButton* difficulty = nullptr;
    Button *lock = nullptr, *rulesButton = nullptr, *restrictions = nullptr, *apply = nullptr, *cancel = nullptr;
    int initial, wanted;
    bool locked, wantLock, allowed, bar = false;

    void icon() {
        lock->sprite = wantLock ? "widget/locked_button" : "widget/unlocked_button";
        lock->spriteHighlighted = lock->sprite + "_highlighted";
        lock->spriteDisabled = lock->sprite + "_disabled";
    }
    void changed() { apply->active = wanted != initial || wantLock != locked; }
    void enableRules() {
        // 하드코어로 규칙을 막는 조건은 통합 서버에만 있다.
        rulesButton->active = allowed;
        if (allowed) rulesButton->tooltip.reset();
        else rulesButton->tooltip = tr("editGamerule.inGame.disabled.tooltip");
    }
    void arrange() {
        const int x = content.box.x + 18, y = 41 - int(content.scroll);
        const int grid = content.box.w - 36;
        general->box.x = x + (grid - general->box.w) / 2;
        general->box.y = y;
        int column = (grid - 8) / 2;
        int left = x + (column - 150) / 2, top = general->box.bottom() + 4;
        difficulty->box = {left, top, 130, 20};
        lock->box = {left + 130, top, 20, 20};
        rulesButton->box = {x + column + 8 + (grid - column - 158) / 2, top, 150, 20};
        restrictions->box = {left, top + 24, 150, 20};
    }
    void openRules();
    void submit();
public:
    General(ScreenHost& h, Action leave) : WidgetScreen(h), back(std::move(leave)), content(h, {}),
        initial(level(h).difficulty), wanted(initial), locked(level(h).hardcore || level(h).locked),
        wantLock(locked), allowed(h.game.permission >= gamemaster) {
        content.scrollRate = 10;
        title = &add<TextLabel>({}, tr("options.worldOptions.title"));
        auto label = tr("options.worldOptions.general.title");
        label.style.bold = label.style.underlined = true;
        general = &add<TextLabel>({}, label, true, true);
        general->showBorder = false;
        std::vector<Component> choices;
        for (auto key : difficultyKeys) choices.push_back(tr(key));
        difficulty = &add<DifficultyControl>({}, Component{}, std::move(choices), initial, [this](int index) {
            wanted = index;
            changed();
        });
        lock = &add<Button>({}, Component{}, [this] { wantLock = !wantLock; icon(); changed(); });
        lock->kind = Button::Image;
        icon();
        // 개인·기본 게임 모드는 통합 서버 소유자에게만 생긴다.
        rulesButton = &add<Button>({}, tr("editGamerule.inGame.button"), [this] { openRules(); });
        restrictions = &add<Button>({}, tr("restrictions_screen.button"));
        restrictions->active = false;
        apply = &add<Button>({}, tr("menu.multiplayerOptions.applyChanges"), [this] { submit(); });
        cancel = &add<Button>({}, tr("gui.cancel"), [this] { close(); });
        changed();
        enableRules();
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        title->box = {0, 12, widgets::width(host, title->message), 9};
        title->box.x = std::max(0, (w - title->box.w) / 2);
        general->box.w = widgets::width(host, general->message) + 8;
        general->box.h = host.font && host.language
            ? 8 + 9 * int(host.font->split(flatten(general->message, *host.language), general->box.w).size()) : 17;
        int span = std::max(308, general->box.w) + 36;
        content.box = {w / 2 - span / 2, 33, span, std::max(0, h - 66)};
        content.contentHeight = general->box.h + 64;
        content.scrollbarX = content.box.right() - 6;
        content.setScroll(content.scroll);
        arrange();
        int x = std::max(0, (w - 308) / 2);
        apply->box = {x, h - 26, 150, 20};
        cancel->box = {x + 158, h - 26, 150, 20};
    }
    std::optional<GuiRect> clip(const Widget& w) const override {
        for (int i = 1; i <= 5; ++i) if (children[i].get() == &w) return content.box;
        return std::nullopt;
    }
    void refresh(bool fromServer) {
        const auto& data = level(host);
        // 팝업 뒤에 있는 동안에는 권한 알림이 오지 않고, 복귀 시 난이도만 다시 본다.
        if (!fromServer) allowed = host.game.permission >= gamemaster;
        // 서버 통지는 표시값만 바꾼다. 적용과 복귀에는 여전히 직접 고른 값을 쓴다.
        difficulty->index = fromServer ? data.difficulty : wanted;
        auto reason = !allowed ? "options.worldOptions.difficulty.disabled.operator.tooltip" :
            data.locked ? "options.worldOptions.difficulty.disabled.locked.tooltip" :
            data.hardcore ? "options.worldOptions.difficulty.disabled.hardcore.tooltip" : nullptr;
        difficulty->active = lock->active = !reason;
        if (reason) difficulty->tooltip = tr(reason);
        else difficulty->tooltip.reset();
    }
    void tick() override {
        if (allowed == (host.game.permission >= gamemaster)) return;
        refresh(false);
        enableRules();
        if (!allowed) close();
    }
    void close() override {
        if (back) back();
        else WidgetScreen::close();
    }
    void commit() {
        if (host.send) {
            if (wanted != initial) host.send(packets::play_out::CHANGE_DIFFICULTY, Writer().varint(wanted));
            if (wantLock != locked) host.send(packets::play_out::LOCK_DIFFICULTY, Writer().boolean(true));
        }
        close();
    }
    int choice() const { return wanted; }
    int focusId() const {
        if (!focused()) return 0;
        for (int i = 1; i < int(children.size()); ++i) if (children[i].get() == focused()) return i;
        return -1;
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        g.nextStratum();
        if (host.options.menuBackgroundBlurriness > 0) g.blurBeforeThisStratum();
        g.blit("textures/gui/inworld_menu_background.png", 0, 0, width, height, 0, width / 32.f, 0, height / 32.f);
        int v = height - 33 + int(content.scroll);
        g.blit("textures/gui/inworld_menu_list_background.png", 0, 33, width, height - 33,
            width / 32.f, width / 16.f, v / 32.f, (v + height - 66) / 32.f);
        g.nextStratum();
        title->draw(g, x, y, partial);
        general->fillBackground = general->focused;
        auto b = content.box;
        g.enableScissor(b.x, b.y, b.right(), b.bottom());
        for (int i = 1; i <= 5; ++i) children[i]->draw(g, x, y, partial);
        g.disableScissor();
        content.drawScrollbar(g);
        apply->draw(g, x, y, partial);
        cancel->draw(g, x, y, partial);
        g.blit("textures/gui/inworld_header_separator.png", 0, 31, width, 33, 0, width / 32.f, 0, 1);
        g.blit("textures/gui/inworld_footer_separator.png", 0, height - 33, width, height - 31, 0, width / 32.f, 0, 1);
    }
    bool pressed(const MousePress& e) override {
        const bool inside = content.contains(e.x, e.y);
        if (inside && content.maxScroll() > 0 && e.x >= content.scrollbarX)
            return bar = content.pressed(e);
        if (!inside) for (int i = 1; i <= 5; ++i) children[i]->visible = false;
        bool hit = WidgetScreen::pressed(e);
        if (!inside) for (int i = 1; i <= 5; ++i) children[i]->visible = true;
        return inside || hit;
    }
    bool dragged(const MousePress& e, double dx, double dy) override {
        if (!bar) return WidgetScreen::dragged(e, dx, dy);
        content.dragged(e, dx, dy);
        arrange();
        return true;
    }
    bool released(const MousePress& e) override {
        if (!bar) return WidgetScreen::released(e);
        bar = false;
        return content.released(e);
    }
    bool scrolled(double x, double y, double dx, double dy) override {
        if (!content.contains(x, y)) return false;
        content.scrolled(x, y, dx, dy);
        arrange();
        return true;
    }
    bool key(const KeyPress& e) override {
        auto* before = focused();
        // 방향키는 먼저 본문 안에서 다음 칸을 찾는다.
        if (before && before != apply && before != cancel && e.code >= 1073741903 && e.code <= 1073741906) {
            apply->visible = cancel->visible = false;
            WidgetScreen::key(e);
            apply->visible = cancel->visible = true;
        }
        if (before == focused() && WidgetScreen::key(e)) return true;
        auto* target = focused();
        if (target && target != before && target != apply && target != cancel && content.maxScroll() > 0) {
            int top = target->box.y - content.box.y, bottom = target->box.bottom() - content.box.bottom();
            if (top < 0) content.setScroll(content.scroll + top - 10);
            else if (bottom > 0) content.setScroll(content.scroll + bottom + 10);
            arrange();
        }
        return false;
    }
};

// 확인 창과 규칙 목록에서 돌아올 때 선택, 스크롤, 포커스를 그대로 이어 간다.
class OptionsPage final : public Screen {
    addons::Panel panel() const override { return {"options", false, "world"}; }
public:
    std::shared_ptr<General> content;
    std::vector<Widget*> widgets() override { return content->widgets(); }
    std::optional<GuiRect> clip(const Widget& w) const override { return content->clip(w); }
    OptionsPage(ScreenHost& h, std::shared_ptr<General> body) : Screen(h), content(std::move(body)) { content->refresh(false); }
    void layout(int w, int h) override { Screen::layout(w, h); content->layout(w, h); }
    void initialFocus() override { content->initialFocus(); }
    void tick() override { content->tick(); }
    void draw(GuiGraphics& g, int x, int y, float t) override { content->draw(g, x, y, t); }
    void moved(double x, double y) override { content->moved(x, y); }
    bool pressed(const MousePress& e) override { return content->pressed(e); }
    bool released(const MousePress& e) override { return content->released(e); }
    bool dragged(const MousePress& e, double dx, double dy) override { return content->dragged(e, dx, dy); }
    bool scrolled(double x, double y, double dx, double dy) override { return content->scrolled(x, y, dx, dy); }
    bool key(const KeyPress& e) override { return content->key(e); }
};

class LockQuestion final : public WidgetScreen {
    addons::Panel panel() const override { return {"confirm", true}; }
    std::shared_ptr<General> parent;
    bool keyboard;
    int left = 0, top = 0, span = 0;
    struct Block {
        std::vector<StyledText> rows;
        int indent = 0;
        int wrap(ScreenHost& h, const Component& text) {
            rows = h.font->split(flatten(text, *h.language), 214);
            int w = 0;
            for (auto& line : rows) w = std::max(w, h.font->width(line));
            indent = (214 - std::min(w, 214)) / 2 + std::min(w, 214) / 2;
            return 9 * int(rows.size());
        }
        int draw(GuiGraphics& g, int x, int y) const {
            for (auto& line : rows) { g.centeredText(line, x + indent, y, 0xffffffff); y += 9; }
            return y + 12;
        }
    } title, question;
public:
    LockQuestion(ScreenHost& h, std::shared_ptr<General> panel, bool keys) : WidgetScreen(h), parent(std::move(panel)), keyboard(keys) {}
    void layout(int w, int h) override {
        Screen::layout(w, h);
        parent->layout(w, h);
        auto label = tr("difficulty.lock.title");
        label.style.bold = true;
        auto body = Component::translatable("difficulty.lock.question", {tr(difficultyKeys[parent->choice()])});
        // 폭을 재는 순서대로 글꼴 페이지에 들어간다.
        span = title.wrap(host, label);
        span += question.wrap(host, body) + 44;
        left = (w - 214) / 2;
        top = (h - span) / 2;
        if (children.empty()) {
            auto& yes = add<Button>({}, tr("gui.yes"), [this] { parent->commit(); });
            add<Button>({}, tr("gui.no"), [this] { close(); });
            if (keyboard) setFocus(&yes, true, true);
        }
        children[0]->box = {left, top + span - 20, 104, 20};
        children[1]->box = {left + 110, top + span - 20, 104, 20};
    }
    void draw(GuiGraphics& g, int x, int y, float a) override {
        parent->draw(g, -1, -1, a);
        g.nextStratum();
        g.fillGradient(0, 0, width, height, 0xc0101010, 0xd0101010);
        g.sprite("popup/background", left - 18, top - 18, 250, span + 36);
        g.nextStratum();
        question.draw(g, left, title.draw(g, left, top));
        drawWidgets(g, x, y, a);
    }
    void close() override { host.open(std::make_unique<OptionsPage>(host, parent)); }
};

void General::submit() {
    if (wantLock == locked) return commit();
    bool keys = focused() && focused()->keyboardFocus;
    setFocus(nullptr);
    host.open(std::make_unique<LockQuestion>(host, shared_from_this(), keys));
}
void General::openRules() {
    bool keys = focused() && focused()->keyboardFocus;
    setFocus(nullptr);
    auto previous = shared_from_this();
    auto restore = [previous, &h = host] { h.open(std::make_unique<OptionsPage>(h, previous)); };
    host.open(gameRules(host, std::move(restore), [previous] { previous->close(); }, keys));
}
}  // namespace

std::unique_ptr<Screen> worldOptions(ScreenHost& host, std::function<void()> back) {
    return std::make_unique<OptionsPage>(host, std::make_shared<General>(host, std::move(back)));
}

bool worldOptionsPacket(ScreenHost& host, Screen* open, const Packet& packet) {
    namespace in = packets::play_in;
    switch (packet.id) {
        case in::LOGIN: {
            Reader r(packet.body);
            r.i32();
            level(host) = {host.game.epoch, normalDifficulty, r.boolean(), false};
            break;
        }
        case in::RESPAWN: {
            auto& data = level(host);
            if (data.epoch != host.game.epoch) data.epoch = host.game.epoch, data.locked = false;
            break;
        }
        case in::CHANGE_DIFFICULTY: {
            Reader r(packet.body);
            int difficulty = r.varint() & 3;
            bool locked = r.boolean();
            auto& data = level(host);
            data.difficulty = difficulty;
            data.locked = locked;
            if (auto* page = dynamic_cast<OptionsPage*>(open)) page->content->refresh(true);
            return true;
        }
        case in::ENTITY_EVENT:
            if (auto* page = dynamic_cast<OptionsPage*>(open)) page->tick();
            else if (open) world_options_detail::gameRulesPacket(open, packet);
            break;
        case in::GAME_RULE_VALUES:
            return world_options_detail::gameRulesPacket(open, packet);
        default: break;
    }
    return false;
}

int worldDifficulty(ScreenHost& host) { return level(host).difficulty; }

int world_options_detail::screenFocus(Screen* open) {
    if (auto* page = dynamic_cast<OptionsPage*>(open)) return page->content->focusId();
    int focus = gameRulesFocus(open);
    if (focus >= 0) return focus;
    if (auto* screen = dynamic_cast<WidgetScreen*>(open)) {
        auto* button = screen->focused();
        if (!button) return 0;
        if (button->message.text == "gui.yes") return 1;
        if (button->message.text == "gui.no") return 2;
    }
    return -1;
}
}  // namespace mc
