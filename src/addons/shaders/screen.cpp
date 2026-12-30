// 쉐이더팩 화면. 왼쪽의 판 하나로 고르고 조절한다. 바꾸면 곧바로 적용돼 오른쪽에 그대로 보이는 월드에서 볼 수 있다
#include "pack.h"
#include "../../log.h"
#include "../addon_api.h"
#include "../../option_screens.h"
#include "../../widgets.h"
#include <algorithm>
#include <cmath>
#include <optional>
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

namespace mc::addons::shaders {
namespace {

Component literal(const std::string& s) { return Component::literal(s); }
Component tr(const char* key) { return Component::translatable(key); }

struct Entry : Menu {
    std::string id, name, about, icon, error;  // id: 폴더나 파일의 이름. "*" 기본, 비어 있으면 끈 것
};

struct Packs final : SelectionList {
    using SelectionList::SelectionList;
    std::function<bool(int)> usable;
    bool key(const KeyPress& e) override {  // 쓸 수 없는 팩은 건너뛴다
        if (e.key != 81 && e.key != 82) return false;
        keyboardFocus = true;
        for (int i = selected + (e.key == 81 ? 1 : -1); i >= 0 && i < count; i += e.key == 81 ? 1 : -1) if (usable(i)) return select(i), true;
        return false;
    }
};

struct Fields final : SelectionList {  // 줄마다 위젯 하나. 위젯이 없는 줄은 묶음의 이름이다
    struct Row { std::unique_ptr<Widget> widget; std::string heading; };
    std::vector<Row> rows;
    int held = -1;  // 누르고 있는 줄

    Fields(ScreenHost& h, GuiRect area) : SelectionList(h, area, 0, 24, area.w - 14) {
        showSelection = false;
        drawRow = [this](GuiGraphics& g, int i, GuiRect b, int x, int y, float t) {
            Widget* w = at(i);
            if (!w) return g.centeredText(rows[i].heading, b.x + b.w / 2, b.y + 11, 0xffffffff);
            const bool inside = contains(x, y);
            place(i), w->draw(g, inside ? x : -1, inside ? y : -1, t);
        };
    }
    Widget* at(int i) const { return i >= 0 && i < int(rows.size()) ? rows[i].widget.get() : nullptr; }
    void place(int i) { const GuiRect b = rowBox(i); rows[i].widget->box = {b.x, b.y + 2, b.w, 20}; }
    void go(int i) {
        if (Widget* w = at(selected)) w->setFocused(false);
        selected = i, ensureVisible(i);
        if (Widget* w = at(i)) w->keyboardFocus = keyboardFocus, w->tabFocus = tabFocus, w->setFocused(focused);
    }
    bool step(int by) {
        for (int i = selected + by; i >= 0 && i < int(rows.size()); i += by) if (at(i)) return go(i), true;
        return false;
    }
    void setFocused(bool on) override {
        SelectionList::setFocused(on);
        if (on && !at(selected)) selected = -1, step(1);
        if (Widget* w = at(selected)) w->keyboardFocus = keyboardFocus, w->tabFocus = tabFocus, w->setFocused(on);
        if (!on) held = -1;
    }
    bool pressed(const MousePress& e) override {
        keyboardFocus = false;
        if (ScrollArea::pressed(e) && scrolling) return true;
        const int i = contains(e.x, e.y) ? rowAt(e.x, e.y) : -1;
        if (!at(i)) return false;
        go(i), place(i);
        const bool taken = rows[i].widget->pressed(e);
        if (taken) held = i;
        return taken;
    }
    bool dragged(const MousePress& e, double dx, double dy) override { return held >= 0 ? rows[held].widget->dragged(e, dx, dy) : ScrollArea::dragged(e, dx, dy); }
    bool released(const MousePress& e) override {
        if (held >= 0) rows[std::exchange(held, -1)].widget->released(e);
        return ScrollArea::released(e);
    }
    bool key(const KeyPress& e) override {
        if (Widget* w = at(selected); w && w->key(e)) return true;
        if (e.key != 81 && e.key != 82) return false;
        keyboardFocus = true;
        return step(e.key == 81 ? 1 : -1);
    }
};

class PackScreen final : public WidgetScreen {
    OptionHooks hooks;
    std::function<void()> back;
    std::vector<Entry> entries;
    bool on, adjusting = false, stale = false;  // adjusting: 고른 팩의 설정을 보는 중. stale: 위젯이 부른 자리에서는 위젯을 없앨 수 없어 다음에 다시 짠다
    std::int64_t due = 0, until = 0, checked = 0;  // due: 이때 적용한다. 잇달아 바꾸는 동안 컴파일하지 않게 조금 기다린다
    std::string message;
    fs::file_time_type stamp{};
    Button* more = nullptr;
    SelectionList* list = nullptr;
    Fields* rows = nullptr;   // 설정을 보는 중일 때의 목록

    std::int64_t time() const { return host.millis ? host.millis() : 0; }
    int wide() const { return std::clamp(width * 2 / 5, 160, 230); }
    int chosen() const {
        for (int i = 0; i < int(entries.size()); i++) if (on ? entries[i].id == settings.selected : entries[i].id.empty()) return i;
        return -1;
    }
    std::string problem(const Entry& e) const {
        const auto it = settings.failures.find(e.id);
        return !e.error.empty() || it == settings.failures.end() ? e.error : it->second;
    }

    void scan() {
        entries.clear();
        entries.push_back({{}, {}, phrase("Off", "끄기"), phrase("The game as it is.", "게임의 원래 모습입니다."), {}, {}});
        std::vector<fs::path> paths{{}};
        std::error_code ec;
        for (const auto& f : fs::directory_iterator(settings.folder, ec)) if (paths.size() <= 256 && (f.is_directory(ec) || !_wcsicmp(f.path().extension().c_str(), L".zip"))) paths.push_back(f.path());
        std::sort(paths.begin() + 1, paths.end());
        for (const auto& path : paths) {
            Entry e;
            e.id = path.empty() ? "*" : path.filename().u8string(), e.name = e.id;
            try {
                Spec s = load(path, {}, "minecraft:overworld");
                e.name = s.name.get(), e.about = s.description.get();
                if (!s.icon.empty() && hooks.packIcon) e.icon = hooks.packIcon("shaders/" + e.id, png(s.files, s.icon, 256));
                static_cast<Menu&>(e) = std::move(s);
            } catch (const std::exception& ex) {
                e.error = ex.what();
                logWarn("shaders/%s: %s", e.id.c_str(), ex.what());
            }
            entries.push_back(std::move(e));
        }
        stamp = fs::last_write_time(settings.folder, ec);
    }
    void later() { due = time() + 250; }
    void commit() {
        if (!std::exchange(due, 0)) return;
        host.options.extras["shaders"] = on;
        if (hooks.save) hooks.save();
        settings.save();  // 뒤에서 다시 컴파일한다. 다 될 때까지는 앞의 모습이 남는다
    }

    void choices(GuiRect area) {
        auto& l = add<Packs>(area, int(entries.size()), 36, area.w - 14);
        list = &l, l.inWorld = hooks.inGame, l.selected = chosen();
        if (l.selected >= 0) l.ensureVisible(l.selected);
        l.usable = [this](int i) { return entries[i].error.empty(); };
        l.onSelect = [this, &l](int i) {
            if (i < 0 || !entries[i].error.empty()) { l.selected = chosen(); return; }
            if (on = !entries[i].id.empty(); on) settings.selected = entries[i].id;
            more->active = !entries[i].options.empty(), later();
        };
        l.drawRow = [this](GuiGraphics& g, int i, GuiRect b, int, int, float) {
            const Entry& e = entries[i];
            const std::string why = problem(e);
            int x = b.x + 4;
            if (!e.icon.empty()) g.blit(e.icon, b.x + 2, b.y + 2, b.x + 34, b.y + 34, 0, 1, 0, 1), x = b.x + 38;
            const auto text = [&](const std::string& s, int y, int most, std::uint32_t color) {
                const auto lines = g.font.split(flatten(literal(s), g.language), b.right() - 4 - x);
                for (int n = 0; n < std::min(most, int(lines.size())); n++) g.text(lines[n], x, y + n * 10, color);
            };
            text(e.name, b.y + 4, 1, e.error.empty() ? 0xffffffff : 0xffa0a0a0);
            text(why.empty() ? e.about : why, b.y + 15, 2, why.empty() ? 0xff909090 : 0xffff7070);
        };
    }
    void fields(GuiRect area) {
        auto& l = add<Fields>(area);
        list = rows = &l, l.inWorld = hooks.inGame;
        Entry& pack = entries[chosen()];
        Values& now = settings.values[pack.id];
        CycleButton* preset = nullptr;
        if (!pack.profiles.empty()) {
            auto button = std::make_unique<CycleButton>(host, GuiRect{}, literal(phrase("Preset", "프리셋")), std::vector<Component>{}, 0,
                [this, &pack, &now](int n) { if (n < int(pack.profiles.size())) pack.use(now, n), later(), stale = true; });
            for (const Profile& p : pack.profiles) button->values.push_back(literal(p.name.get()));
            preset = button.get(), l.rows.push_back({std::move(button), {}});
        }
        const auto sync = [&pack, &now, preset] {  // 어느 프리셋과도 다르면 그렇게 보인다. 거기서 누르면 첫 프리셋이 된다
            if (!preset) return;
            const int n = int(pack.profiles.size()), i = pack.profile(now);
            preset->values.resize(std::size_t(n) + (i < 0)), preset->index = i < 0 ? n : i;
            if (i < 0) preset->values[n] = literal(phrase("Custom", "사용자 지정"));
        };
        const auto changed = [this, sync] { sync(), later(); };
        sync();
        std::vector<std::string> groups;  // 처음 나온 차례
        for (const Option& o : pack.options) if (std::find(groups.begin(), groups.end(), o.group.en) == groups.end()) groups.push_back(o.group.en);
        std::stable_partition(groups.begin(), groups.end(), [](const std::string& s) { return s.empty(); });
        for (const std::string& group : groups) for (const Option& o : pack.options) if (o.group.en == group) {
            if (!group.empty() && std::none_of(l.rows.begin(), l.rows.end(), [&](auto& r) { return !r.widget && r.heading == o.group.get(); })) l.rows.push_back({nullptr, o.group.get()});
            const int n = int(o.values.size()), i = o.index(now);
            std::unique_ptr<Widget> w;
            if (o.kind == Option::Slider) {
                const auto text = [&o](int v) { return Component::translatable("options.generic_value", {literal(o.label.get()), literal(o.display(v))}); };
                auto slider = std::make_unique<Slider>(host, GuiRect{}, text(i), double(i) / (n - 1));
                slider->onChange = [&pack, &now, &o, n, text, changed, s = slider.get()](double v) {
                    const int to = int(std::lround(v * (n - 1)));
                    s->message = text(to);
                    if (to != o.index(now)) pack.set(now, o, to), changed();
                };
                w = std::move(slider);
            } else {
                std::vector<Component> names;
                for (int v = 0; v < n; v++) names.push_back(o.kind == Option::Toggle ? tr(v ? "options.on" : "options.off") : literal(o.display(v)));
                w = std::make_unique<CycleButton>(host, GuiRect{}, literal(o.label.get()), std::move(names), i, [&pack, &now, &o, changed](int v) { pack.set(now, o, v), changed(); });
            }
            if (!o.tip.en.empty()) w->tooltip = literal(o.tip.get());
            l.rows.push_back({std::move(w), {}});
        }
        l.setCount(int(l.rows.size()));
    }

public:
    PackScreen(ScreenHost& h, const OptionHooks& args, std::function<void()> to) : WidgetScreen(h), hooks(args), back(std::move(to)), on(h.options.extra("shaders") && !settings.selected.empty()) { scan(); }
    void layout(int w, int h) override {
        const std::optional<double> scroll = list ? std::optional(list->scroll) : std::nullopt;  // 쪽을 옮긴 것이 아니면 보던 자리 그대로
        const int row = rows && list ? rows->selected : -1;
        const bool had = list && focused() == list, keys = had && list->keyboardFocus;
        Screen::layout(w, h), clearWidgets(), list = rows = nullptr, stale = false;
        const int pick = chosen(), left = 8, across = wide() - 16, half = (across - 4) / 2;
        if (adjusting && (pick < 0 || entries[pick].options.empty())) adjusting = false;
        if (adjusting) {
            fields({0, 34, wide(), h - 34 - 32});
            add<Button>({left, h - 26, half, 20}, tr("controls.reset"), [this] { settings.values[settings.selected].clear(), later(), stale = true; });
            add<Button>({left + across - half, h - 26, half, 20}, tr("gui.back"), [this] { close(); });
        } else {
            choices({0, 34, wide(), h - 34 - 56});
            more = &add<Button>({left, h - 50, half, 20}, tr("menu.options"), [this] { adjusting = stale = true, list = nullptr; });
            more->active = pick >= 0 && !entries[pick].options.empty();
            add<Button>({left + across - half, h - 50, half, 20}, literal(phrase("Open Folder", "폴더 열기")), [] { ShellExecuteW(nullptr, L"open", fs::absolute(settings.folder).c_str(), nullptr, nullptr, SW_SHOWNORMAL); });
            add<Button>({left, h - 26, across, 20}, tr("gui.done"), [this] { close(); });
        }
        if (scroll) list->setScroll(*scroll);
        if (rows && row >= 0) rows->selected = row;
        if (had) setFocus(list, keys);
    }
    void refresh() { if (stale && !(rows && rows->held >= 0)) layout(width, height); }  // 누르고 있는 것을 없애지 않는다
    void tick() override {
        refresh();
        if (due && time() >= due) commit();
        std::error_code ec;
        if (time() - checked < 1000) return;
        checked = time();
        if (const auto now = fs::last_write_time(settings.folder, ec); !ec && now != stamp) scan(), layout(width, height);  // 폴더에 넣거나 뺀 것
    }
    void close() override {
        if (adjusting) { adjusting = false, stale = true, list = nullptr; return; }
        commit(), back();
    }
    void filesDropped(const std::vector<std::string>& files) override {
        message.clear();
        for (const std::string& file : files) try {
            const fs::path from = fs::u8path(file), to = settings.folder / from.filename();
            safePath(from.filename().u8string());
            load(from, {}, "minecraft:overworld");  // 쓸 수 없는 것은 받지 않는다
            require(!fs::exists(to), phrase("Already here: ", "이미 있습니다: ") + from.filename().u8string());
            if (fs::is_directory(from)) {
                const auto inside = fs::weakly_canonical(to).lexically_relative(fs::canonical(from));
                require(inside.empty() || *inside.begin() == "..", "Cannot copy a folder into itself");
                fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::skip_symlinks);
            } else fs::copy_file(from, to);
            message += phrase("Added ", "넣음: ") + from.filename().u8string() + "  ";
        } catch (const std::exception& e) {
            message += std::string(e.what()) + "  ";
            logWarn("shaders: %s", e.what());
        }
        until = time() + 6000, scan(), layout(width, height);
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        refresh();
        g.nextStratum();
        if (!hooks.inGame && hooks.panorama) hooks.panorama(g, partial), g.nextStratum();
        const int w = wide();
        g.fill(0, 0, w, height, 0xc0101010), g.fill(w, 0, w + 1, height, 0xff000000);
        const int pick = chosen();
        g.centeredText(adjusting && pick >= 0 ? entries[pick].name : phrase("Shader Packs", "쉐이더팩"), w / 2, 8, 0xffffffff);
        const std::string note = until > time() ? message : settings.compiling ? phrase("Compiling...", "컴파일하는 중...") : !hooks.inGame && on ? phrase("Shaders start in a world.", "월드에 들어가면 켜집니다.") : "";
        widgets::scrollingText(g, literal(note), {4, 19, w - 8, 12}, 0xffa0a0a0, time());
        WidgetScreen::draw(g, x, y, partial);
    }
};

}  // namespace

void open(ScreenHost& host, const fs::path&, std::function<void()> back, const OptionHooks* args) {
    if (args) host.open(std::make_unique<PackScreen>(host, *args, std::move(back)));
}

}  // namespace mc::addons::shaders
