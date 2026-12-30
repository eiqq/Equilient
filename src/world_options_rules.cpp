#include "world_options.h"
#include "menu_screens.h"
#include "widgets.h"
#include "gen/packet_ids.h"
#include <algorithm>
#include <charconv>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace mc::world_options_detail {
std::optional<int> parseRule(const Rule& rule, std::string_view text) {
    if (!rule.integer) {
        if (text.size() >= 2 && (text.front() == '"' || text.front() == '\'') && text.front() == text.back())
            text = text.substr(1, text.size() - 2);
        if (text == "true") return 1;
        if (text == "false") return 0;
    } else {
        // Brigadier는 공백, + 기호, 뒤에 남은 글자를 허용하지 않는다.
        int value = 0;
        const char* end = text.data() + text.size();
        auto result = std::from_chars(text.data(), end, value);
        if (result.ec == std::errc{} && result.ptr == end && value >= rule.minimum && value <= rule.maximum) return value;
    }
    return {};
}

namespace {
using Action = std::function<void()>;
Component tr(std::string key) { return Component::translatable(std::move(key)); }

std::string serialize(const Rule& rule, int value) {
    return rule.integer ? std::to_string(value) : value ? "true" : "false";
}

std::wstring lower(std::u16string_view s) {
    if (s.empty()) return {};
    std::wstring source(s.begin(),s.end()), result(s.size(), L'\0');
    int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, source.data(), int(source.size()),
                          result.data(), int(result.size()), nullptr, nullptr, 0);
    if (!n) return source;
    result.resize(n);
    return result;
}

class Pending final : public TextLabel {
public:
    using TextLabel::TextLabel;
    void render(GuiGraphics& g, int x, int y, float t) override {
        TextLabel::render(g,x,y,t);
        g.centeredText(menus::loadingDots(now()), box.x + box.w/2, box.y + 15, 0xff808080);
    }
};

class RuleList final : public SelectionList {
    struct Row {
        const Rule* rule = nullptr;
        std::optional<int> initial;
        int value = 0;
        bool invalid = false;
        std::wstring keywords;
        std::vector<StyledText> label;
        std::vector<GuiGraphics::TooltipLine> tip;
        std::unique_ptr<Widget> widget;
        bool changed() const { return initial && value != *initial; }
    };
    Button& done;
    int invalid = 0;
    bool draggingEditor = false;
    std::vector<Row> rows;
    std::vector<int> shown;

    Row& row(int i) { return rows[shown[i]]; }
    Widget* editor() const { return selected < 0 ? nullptr : rows[shown[selected]].widget.get(); }

    void category(const Rule& rule) {
        auto label = tr(rule.category);
        label.style.bold = label.style.underlined = true;
        label.style.color = 0xffff55;
        auto title = std::make_unique<TextLabel>(host, GuiRect{}, std::move(label), true, true);
        title->showBorder = title->fillBackground = false;
        rows.emplace_back().widget = std::move(title);
    }

    void integerBox(int i) {
        Row& r = rows[i];
        auto boxEdit = std::make_unique<EditBox>(host, GuiRect{10,5,44,20});
        boxEdit->setValue(std::to_string(r.value));
        boxEdit->responder = [this,i](const std::string& s) {
            auto& item = rows[i];
            auto value = parseRule(*item.rule, s);
            static_cast<EditBox&>(*item.widget).color = value ? 0xffe0e0e0 : 0xffff0000;
            invalid += int(!value) - int(item.invalid);
            item.invalid = !value;
            done.active = invalid == 0;
            if (value) item.value = *value;
        };
        r.widget = std::move(boxEdit);
    }

    void addRule(const Rule& rule, std::string_view raw) {
        int i = int(rows.size());
        Row& r = rows.emplace_back();
        r.rule = &rule;
        r.initial = parseRule(rule, raw);
        r.value = r.initial.value_or(rule.initial);
        auto& lang = *host.language;
        auto name = tr(std::string("gamerule.minecraft.") + rule.id);
        auto description = tr(name.text + ".description");
        auto id = Component::literal(rule.id);
        id.style.color = 0xffff55;
        auto standard = Component::translatable("editGamerule.default", {Component::literal(serialize(rule, rule.initial))});
        standard.style.color = 0xaaaaaa;
        auto index = [&](const Component& part) {
            for (const auto& run : flatten(part, lang)) r.keywords += lower(run.text);
            r.keywords += L'\0';
        };
        index(id);
        index(name);
        index(tr(rule.category));
        r.tip.push_back({visualOrder(flatten(id, lang))});
        if (lang.entries.count(description.text)) {
            index(description);
            for (auto& line : host.font->split(flatten(description, lang), 150)) r.tip.push_back({std::move(line)});
        }
        r.tip.push_back({visualOrder(flatten(standard, lang))});
        r.label = host.font->split(flatten(name, lang), 170);
        if (rule.integer) integerBox(i);
        else {
            auto toggle = std::make_unique<CycleButton>(host, GuiRect{10,5,44,20}, std::move(name),
                std::vector<Component>{tr("options.off"),tr("options.on")}, r.value, [this,i](int v) { rows[i].value = v; });
            toggle->valueOnly = true;
            r.widget = std::move(toggle);
        }
    }

    Widget& place(int i, GuiRect bounds) {
        auto& r = row(i);
        auto& b = r.widget->box;
        if (r.rule) b = {bounds.right() - 47, bounds.y + 2, 44, 20};
        else {
            b.x = bounds.x + bounds.w / 2 - b.w / 2;
            b.y = bounds.y + bounds.h / 2 - b.h / 2;
            static_cast<TextLabel&>(*r.widget).fillBackground = r.widget->focused;
        }
        return *r.widget;
    }

    void focusRow(int i) {
        if (auto* old = editor()) old->setFocused(false);
        select(i);
        if (auto* w = editor()) {
            if constexpr (MC >= 260400) w->keyboardFocus = keyboardFocus, w->tabFocus = tabFocus;  // 화살표로 온 글자 칸은 아직 쓰지 않는다
            w->setFocused(true);
        }
    }

public:
    RuleList(ScreenHost& h, GuiRect area, Button& apply, Reader packet) : SelectionList(h, area, 0, 24), done(apply) {
        showSelection = false;
        std::vector<std::optional<std::string>> input(ruleCount);
        int n = packet.varint();
        if (n < 0) throw ProtocolError("게임 규칙 개수가 음수");
        for (int i = 0; i < n; ++i) {
            auto key = packet.utf(), value = packet.utf();
            std::string_view id = key;
            if (id.substr(0,10) == "minecraft:") id.remove_prefix(10);
            else if (!id.empty() && id.front() == ':') id.remove_prefix(1);
            for (int j = 0; j < ruleCount; ++j) if (id == rules[j].id) {
                input[j] = std::move(value);
                break;
            }
        }
        std::string_view previous;
        rows.reserve(std::min(n,ruleCount));
        for (int i = 0; i < ruleCount; ++i) if (input[i]) {
            if (previous != rules[i].category) category(rules[i]), previous = rules[i].category;
            addRule(rules[i], *input[i]);
        }
        drawRow = [this](GuiGraphics& g, int i, GuiRect b, int x, int y, float t) {
            const auto& lines = row(i).label;
            if (!lines.empty()) g.text(lines[0], b.x + 2, b.y + (lines.size() == 1 ? 7 : 2), 0xffffffff);
            if (lines.size() > 1) g.text(lines[1], b.x + 2, b.y + 12, 0xffffffff);
            place(i, b).draw(g, x, y, t);
        };
        shown.reserve(rows.size());
        filter("");
    }

    void filter(const std::string& text) {
        const auto query = lower(utf16(text));
        focusRow(-1);
        shown.clear();
        int group = -1;
        for (int i = 0; i < int(rows.size()); ++i) {
            auto& r = rows[i];
            if (!r.rule) { group = i; continue; }
            if (r.keywords.find(query) == std::wstring::npos) continue;
            if (group >= 0) {
                rows[group].widget->box.x = rows[group].widget->box.y = 0;
                shown.push_back(group);
                group = -1;
            }
            shown.push_back(i);
            r.widget->box = {10,5,44,20};
            // 검색하면 편집 칸은 마지막 유효한 값으로 돌아가지만 이전 오류 표시 집합은 남는다.
            if (r.rule->integer) {
                auto& input = static_cast<EditBox&>(*r.widget);
                if (r.invalid || input.value() != std::to_string(r.value) || input.cursor() != input.length() || input.anchor() != input.length())
                    r.invalid = false, integerBox(i);
            }
        }
        setCount(int(shown.size()));
        setScroll(0);
    }

    int changes() const {
        return int(std::count_if(rows.begin(), rows.end(), [](const Row& r) { return r.changed(); }));
    }

    void apply() const {
        const int n = changes();
        if (!n || !host.send) return;
        Writer w;
        w.varint(n);
        for (const auto& r : rows) if (r.changed()) {
#if MC >= 260401  // ServerboundSetGameRulePacket.Entry: 이름이 아니라 등록부의 번호
            w.varint(host.game.registries.id("minecraft:game_rule", r.rule->id));
#else
            w.utf(std::string("minecraft:") + r.rule->id);
#endif
            w.utf(serialize(*r.rule, r.value));
        }
        host.send(packets::play_out::SET_GAME_RULE, w);
    }

    void tooltipAt(GuiGraphics& g, int x, int y) {
        if (hoveredRow < 0 || row(hoveredRow).tip.empty()) return;
        g.nextStratum();
        g.tooltip(row(hoveredRow).tip, x, y);
    }
    void setFocused(bool value) override {
        Widget::setFocused(value);
        if (!value) focusRow(-1);
        else if (keyboardFocus && count) focusRow(selected < 0 ? 0 : selected);
    }
    bool pressed(const MousePress& e) override {
        keyboardFocus = draggingEditor = false;
        if (ScrollArea::pressed(e) && scrolling) return true;
        int i = rowAt(e.x,e.y);
        if (i < 0) return false;
        if (row(i).widget->pressed(e)) focusRow(i), draggingEditor = true;
        return true;
    }
    bool dragged(const MousePress& e, double dx, double dy) override {
        if (scrolling) { ScrollArea::dragged(e,dx,dy); return false; }
        return draggingEditor && editor() && editor()->dragged(e,dx,dy);
    }
    bool released(const MousePress& e) override {
        if (scrolling) { ScrollArea::released(e); return false; }
        if (!draggingEditor) return false;
        draggingEditor = false;
        return editor() && editor()->released(e);
    }
    bool advance(const KeyPress& e) {
        int step = e.code == 9 ? (e.mods.shift() ? -1 : 1) : e.code == 1073741905 ? 1 : e.code == 1073741906 ? -1 : 0;
        int next = selected < 0 && step < 0 ? count - 1 : selected + step;
        if (!step || next < 0 || next >= count) return false;
        keyboardFocus = true;
        tabFocus = e.code == 9;
        focusRow(next);
        return true;
    }
    GuiRect focusBounds() const { return editor() ? editor()->box : box; }
    bool key(const KeyPress& e) override { return editor() && editor()->key(e); }
    bool typed(std::uint32_t c) override { return editor() && editor()->typed(c); }
    void preedit(const std::optional<Preedit>& e) override { if (editor()) editor()->preedit(e); }
    void drawPreedit(GuiGraphics& g) override {
        if (!editor()) return;
        const auto b = rowBox(selected);
        if (b.bottom() >= box.y && b.y <= box.bottom()) editor()->drawPreedit(g);
    }
    std::optional<GuiRect> textArea() const override { return editor() ? editor()->textArea() : std::nullopt; }
};

class RulesScreen final : public WidgetScreen {
    addons::Panel panel() const override { return {"options", false, "rules"}; }
    struct Controls {
        TextLabel* title = nullptr;
        EditBox* search = nullptr;
        Button* done = nullptr;
        Button* cancel = nullptr;
        TextLabel* loading = nullptr;
        RuleList* list = nullptr;
    } ui;
    Action back, lost;
    bool keyboard, cancelPressed = false, allowed;

    void bind() {
        ui.done->onPress = [this] {
            if (ui.list) ui.list->apply();
            back();
        };
        ui.cancel->onPress = [this] { cancelPressed = true; };
    }

    void discard(bool mouse) {
        if (!ui.list || !ui.list->changes()) { back(); return; }
        // 확인 창을 닫아도 검색어, 선택 범위와 아직 적용하지 않은 값이 보존된다.
        setFocus(nullptr);
        auto saved = std::make_shared<std::unique_ptr<RulesScreen>>(std::make_unique<RulesScreen>(host, back, lost, keyboard));
        auto& next = **saved;
        next.children.swap(children);
        next.ui = ui;
        next.bind();
        if (mouse) next.setFocus(ui.cancel);
        auto question = menus::confirm(host, tr("editGamerule.inGame.discardChanges.title"),
            tr("editGamerule.inGame.discardChanges.message"), [saved](bool yes) {
                auto& resume = **saved;
                if (yes) resume.back();
                else {
                    // 확인 창이 열린 동안에는 권한 변경 알림이 규칙 화면에 오지 않는다.
                    resume.allowed = resume.host.game.permission >= gamemaster;
                    resume.host.open(std::move(*saved));
                }
            });
        auto* confirm = question.get();
        host.open(std::move(question));
        if (keyboard) confirm->key({43,9});
    }
public:
    RulesScreen(ScreenHost& h, Action parent, Action pause, bool keys)
        : WidgetScreen(h), back(std::move(parent)), lost(std::move(pause)), keyboard(keys), allowed(h.game.permission >= gamemaster) {}

    void layout(int w, int h) override {
        Screen::layout(w,h);
        const bool first = !ui.title;
        if (first) {
            ui.title = &add<TextLabel>({}, tr("editGamerule.title"));
            ui.search = &add<EditBox>({0,17,200,15});
            auto hint = tr("gui.game_rule.search");
            hint.style.color = 0xaaaaaa;
            hint.style.italic = true;
            ui.search->hint = std::move(hint);
            ui.loading = &add<Pending>({}, tr("editGamerule.inGame.downloadingGamerules"));
            ui.done = &add<Button>({}, tr("gui.done"));
            ui.cancel = &add<Button>({}, tr("gui.cancel"));
            bind();
            setFocus(ui.search, keyboard, true);  // setInitialFocus: 화살표로 온 것이 아니라 바로 쓴다
        }
        int hw = std::max(200, ui.title->box.w);
        int left = std::max(0, w - hw) / 2;
        ui.title->box.x = left + (hw - ui.title->box.w) / 2;
        ui.title->box.y = 4;
        ui.search->box.x = left + (hw - 200) / 2;
        int x = std::max(0, w - 308) / 2;
        ui.done->box = {x, h - 26, 150, 20};
        ui.cancel->box = {x + 158, h - 26, 150, 20};
        if (ui.loading) {
            auto& b = ui.loading->box;
            b.x = std::max(0,w - b.w) / 2;
            b.y = std::min(66,h - 61) + 2;
        }
        if (ui.list) {
            ui.list->box = {0,36,w,h-69};
            ui.list->ensureVisible(ui.list->selected);
            ui.list->setScroll(ui.list->scroll);
        }
        if (first && host.send) host.send(packets::play_out::CLIENT_COMMAND, Writer().varint(requestRules));
    }
    void receive(Reader r) {
        if (ui.list) return;
        removeWidget(ui.loading);
        ui.loading = nullptr;
        ui.list = &add<RuleList>({0,36,width,height-69}, *ui.done, r);
        ++rebuilt;
        // 응답을 받기 전 입력한 검색어는 그 다음 수정 때부터 적용한다.
        ui.search->responder = [list = ui.list](const std::string& s) { list->filter(s); };
    }
    int focusIndex() const {
        auto* w = focused();
        if (!w) return 0;
        if (w == ui.search) return 1;
        if (w == ui.done) return 2;
        if (w == ui.cancel) return 3;
        return ui.list && ui.list->selected >= 0 ? 4 + ui.list->selected : 0;
    }
    void tick() override {
        if (cancelPressed) return discard(true);  // 애드온이 눌렀다
        if (allowed == (host.game.permission >= gamemaster)) return;
        allowed = !allowed;
        if (!allowed) lost();
    }
    void draw(GuiGraphics& g, int x, int y, float t) override {
        menus::background(host,g);
        WidgetScreen::draw(g,x,y,t);
        if (ui.list) ui.list->tooltipAt(g,x,y);
    }
    void close() override { discard(false); }
    bool pressed(const MousePress& e) override {
        keyboard = false;
        bool result = WidgetScreen::pressed(e);
        if (cancelPressed) discard(true);
        return result;
    }
    bool key(const KeyPress& e) override {
        if (e.code == 9 || (e.code >= 1073741903 && e.code <= 1073741906)) {
            keyboard = true;
            if (ui.list && focused() == ui.list) {
                if (ui.list->advance(e)) return false;
                // 목록 밖으로 이동할 때는 현재 칸의 위치가 기준이다.
                auto old = ui.list->box;
                ui.list->box = ui.list->focusBounds();
                bool result = WidgetScreen::key(e);
                ui.list->box = old;
                return result;
            }
        }
        bool result = WidgetScreen::key(e);
        if (cancelPressed) discard(false);
        return result;
    }
};
}  // namespace

std::unique_ptr<Screen> gameRules(ScreenHost& host, Action back, Action lost, bool keyboard) {
    return std::make_unique<RulesScreen>(host, std::move(back), std::move(lost), keyboard);
}
bool gameRulesPacket(Screen* open, const Packet& packet) {
    auto* screen = dynamic_cast<RulesScreen*>(open);
    if (!screen) return false;
    if (packet.id == packets::play_in::ENTITY_EVENT) screen->tick();
    if (packet.id != packets::play_in::GAME_RULE_VALUES) return false;
    screen->receive(Reader(packet.body));
    return true;
}
int gameRulesFocus(Screen* open) {
    auto* screen = dynamic_cast<RulesScreen*>(open);
    return screen ? screen->focusIndex() : -1;
}
}  // namespace mc::world_options_detail
