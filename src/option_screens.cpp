#include "option_screens.h"
#include "addons/addons.h"
#include "app_name.h"
#include "widgets.h"
#include "gen/packet_ids.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <map>
#include <numeric>
#include <tuple>

namespace mc {

Writer optionClientInformation(const Options& o, bool textFiltering) {
    Writer w;
    w.utf(addons::Controls::language ? *addons::Controls::language : o.lang).u8(o.renderDistance).varint(o.chatVisibility).boolean(o.chatColors).u8(o.modelParts);
    w.varint(o.get("mainHand") == "\"left\"" ? 0 : 1).boolean(textFiltering).boolean(o.allowServerListing).varint(o.particles);
    return w;
}

namespace {
using Page = OptionPage;
using Names = std::vector<std::string>;
constexpr int kLeft = 80, kRight = 79, kDown = 81, kUp = 82;
Component tr(const std::string& name) { return Component::translatable(name); }
Component literal(std::string s) { return Component::literal(std::move(s)); }
Component heading(const std::string& name) {
    auto result = tr(name);
    result.style.underlined = result.style.bold = true;
    return result;
}
Component label(const Component& title, const Component& value) {
    return Component::translatable("options.generic_value", {title, value});
}
Names split(const std::string& text, char separator) {
    Names parts;
    size_t pos = 0;
    while (true) {
        size_t end = text.find(separator, pos);
        parts.emplace_back(text.substr(pos, end - pos));
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    return parts;
}
std::string decimal(double n) {
    char b[64];
    return {b, std::to_chars(b, b + sizeof b, n, std::chars_format::general).ptr};
}
std::string quoteName(const std::string& text) {
    std::string s = "\"";
    for (char c : text) {
        if (c == '\\' || c == '"') s += '\\';
        s += c;
    }
    return s + '"';
}
std::u16string lower(std::string_view value) {
    auto text = utf16(value);
    for (auto& c : text) {
        if ((c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7) ||
            (c >= 0x391 && c <= 0x3ab) || (c >= 0x410 && c <= 0x42f)) c += 32;
    }
    return text;
}
std::string plain(const Component& name, const Language& language) {
    std::u16string result;
    for (auto& part : flatten(name, language)) result += part.text;
    return widgets::utf8(result);
}

struct OptionSpec {
    std::string name, caption, kind;
    Names values;
    std::vector<Component> labels;
    std::vector<std::optional<Component>> tips;
    bool delayed = false, steps = false, square = false;

    int index(const std::string& raw) const {
        int best = 0;
        double gap = 1e100;
        for (int i = 0; i < int(values.size()); ++i) {
            if (values[i] == raw) return i;
            if (kind != "slider" || values[i].empty() || values[i][0] == '"') continue;
            double d = std::abs(std::atof(values[i].c_str()) - std::atof(raw.c_str()));
            if (d < gap) best = i, gap = d;
        }
        return best;
    }
    double position(int i) const {
        int n = int(values.size());
        if (i <= 0) return 0;
        if (i >= n - 1) return 1;
        return name == "graphicsPreset" ? double(i) / (n - 1) : (i + .5) / n;
    }
    int valueIndex(double v) const { return std::min(int(values.size()) - 1, int(v * double(values.size()))); }
    Component unitCaption(double value) const {
        auto title = tr(caption);
        if (name == "mouseSensitivity") {
            if (value == 0 || value == 1) return label(title, tr(value == 0 ? "options.sensitivity.min" : "options.sensitivity.max"));
            value *= 2;
        } else if (name == "gamma") {
            int v = int(value * 100);
            if (v == 0 || v == 50 || v == 100)
                return label(title, tr(v == 0 ? "options.gamma.min" : v == 50 ? "options.gamma.default" : "options.gamma.max"));
            return label(title, literal(std::to_string(v)));
        } else if (name == "chatOpacity") value = value * .9 + .1;
        else if (name == "chatWidth" || name == "chatHeightFocused" || name == "chatHeightUnfocused") {
            int pixels = name == "chatWidth" ? int(value * 280 + 40) : int(value * 160 + 20);
            return Component::translatable("options.pixel_value", {title, literal(std::to_string(pixels))});
        } else if (value == 0 && name == "chatScale") return Component::translatable("options.off.composed", {title});
        else if (value == 0 && name != "textBackgroundOpacity" && name != "chatLineSpacing" && name != "panoramaScrollSpeed")
            return label(title, tr("options.off"));
        return Component::translatable("options.percent_value", {title, literal(std::to_string(int(value * 100)))});
    }
};

// 표는 한 번만 읽고 화면은 필요한 옵션만 가리킨다.
struct LanguageRow { std::string code, name, region; };
struct MenuTable {
    std::map<std::string, OptionSpec> specs;
    std::map<std::string, Names> layouts;
    std::vector<std::pair<int, std::string>> parts;
    std::vector<LanguageRow> languages;
    Names sound;
    MenuTable() {
        std::ifstream controls("data/lobby_controls.tsv"), pages("data/lobby_menus.tsv");
        if (!controls || !pages) throw std::runtime_error("설정 표 없음 (oracle.sh Lobby --options data)");
        std::string row;
        while (std::getline(controls, row)) {
            auto t = split(row, '\t');
            auto& spec = specs[t.at(0)];
            spec.name = t[0];
            spec.caption = t.at(1);
            spec.kind = t.at(2);
            if (!t.at(3).empty()) spec.values = split(t[3], '|');
        }
        while (std::getline(pages, row)) {
            auto t = split(row, '\t');
            auto& id = t.at(1);
            if (t[0] == "mode") {
                auto& spec = specs.at(id);
                spec.delayed = t.at(2) == "true";
                spec.steps = t.at(3) == "true";
                spec.square = t.at(4) == "true";
            } else if (t[0] == "choice") {
                auto& spec = specs.at(id);
                spec.labels.push_back(t.at(3).empty() ? tr("options.narrator.notavailable") : Component::fromJson(Json::parse(t[3])));
                // JSON 컴포넌트 변환에서 1.0의 소수점이 사라져서 바닐라가 쓴 표시값을 보존한다.
                if (id == "notificationDisplayTime")
                    spec.labels.back().with.at(1).with.at(0) = literal(spec.values.at(spec.labels.size() - 1));
                std::optional<Component> tip;
                if (t.at(4) == "=") { if (!spec.tips.empty()) tip = spec.tips.back(); }
                else if (!t[4].empty()) tip = Component::fromJson(Json::parse(t[4]));
                spec.tips.push_back(std::move(tip));
            } else if (t[0] == "page") layouts[id] = split(t.at(2), '|');
            else if (t[0] == "sound") sound.push_back(id);
            else if (t[0] == "part") parts.emplace_back(std::stoi(id), t.at(2));
            else if (t[0] == "lang") languages.push_back({id, t.at(2), t.at(3)});
        }
    }
};
const MenuTable& table() {
    static const MenuTable data;
    return data;
}

struct ChoiceSlider : Slider {
    using Slider::Slider;
    const OptionSpec* spec = nullptr;
    std::int64_t applyAt = -1;
    bool key(const KeyPress& e) override {
        if (!adjusting || !spec->steps || (e.key != kLeft && e.key != kRight)) return Slider::key(e);
        auto next = spec->position(spec->valueIndex(value) + (e.key == kRight ? 1 : -1));
        if (next != value) value = next, onChange(next);
        return true;
    }
    bool released(const MousePress& e) override {
        if (!Slider::released(e)) return false;
        if (!spec->delayed && spec->kind == "slider") value = spec->position(spec->valueIndex(value));
        return true;
    }
};

struct OptionCycle : CycleButton {
    using CycleButton::CycleButton;
    int displayed = -1;
    Component name;
    void refresh() {
        if (displayed == index) return;
        if (displayed == -1) name = message;
        message = label(name, values.at(index));
        displayed = index;
    }
    void render(GuiGraphics& g, int x, int y, float partial) override { refresh(), Button::render(g, x, y, partial); }
    Component caption() const override { return displayed == index ? message : label(displayed == -1 ? message : name, values.at(index)); }
};

struct MenuScreen : WidgetScreen {
    addons::Panel panel() const override { return {"options"}; }
    OptionHooks hooks;
    Options& opts;
    bool removed = false;
    MenuScreen(ScreenHost& owner, OptionHooks args) : WidgetScreen(owner), hooks(std::move(args)), opts(owner.options) {
        hooks.textFiltering |= owner.game.textFiltering;
        hooks.minecartImprovements |= hooks.inGame && owner.game.entities.context.newMinecarts;
        if (hooks.startupBackend.empty()) hooks.startupBackend = opts.get("preferredGraphicsBackend");
    }
    void save() {
        if (hooks.save) hooks.save();
        else opts.save();
        if (hooks.inGame && host.send) {
            auto now = optionClientInformation(opts, hooks.textFiltering);
            if (host.sentInformation != now.data) {  // 접속하고 처음 저장할 때는 그대로여도 한 번 보낸다
                host.send(packets::play_out::CLIENT_INFORMATION, now);
                host.sentInformation = std::move(now.data);
            }
        }
    }
    void closed() override {
        if (!removed) {
            removed = true;
            save();
        }
    }
    void close() override {
        closed();
        if (hooks.back) hooks.back();
        else WidgetScreen::close();
    }
    void open(Page page, Page from) {
        if (!host.open) return;
        closed();
        auto next = hooks;
        next.back = [owner = &host, from, previous = hooks] { owner->open(optionScreen(*owner, from, previous)); };
        host.open(optionScreen(host, page, std::move(next)));
    }
    void background(GuiGraphics& g, float partial) {
        g.nextStratum();
        if (!hooks.inGame && hooks.panorama) hooks.panorama(g, partial);
        if (opts.menuBackgroundBlurriness >= 1) g.blurBeforeThisStratum();
        g.blit(hooks.inGame ? "minecraft:textures/gui/inworld_menu_background.png" : "minecraft:textures/gui/menu_background.png",
               0, 0, width, height, 0, float(width) / 32, 0, float(height) / 32);
        g.nextStratum();
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        background(g, partial);
        WidgetScreen::draw(g, x, y, partial);
    }
    TextLabel& center(Component message, int y) {
        int w = widgets::width(host, message);
        return add<TextLabel>({(width - w) / 2, y, w, 9}, std::move(message));
    }
    Button& button(GuiRect box, const std::string& name, std::function<void()> click) {
        return add<Button>(box, tr(name), std::move(click));
    }
    Button& link(GuiRect box, const std::string& name, Page to, Page from) {
        return button(box, name, [this, to, from] { open(to, from); });
    }
    GuiRect footer(int column, int y = -26) const {
        return {width / 2 + (column == 0 ? -154 : 4), height + y, 150, 20};
    }
    EditBox& searchBox(int y, const std::string& name) {
        auto& search = add<EditBox>({width / 2 - 100, y, 200, 15});
        search.hint = tr(name);
        search.hint->style.color = 0xaaaaaa;
        search.hint->style.italic = true;
        setFocus(&search);
        return search;
    }
};

class SettingsPanel final : public MenuScreen {
    struct KeyRow {
        int index;
        Button* change;
        Button* reset;
        StyledText name;
    };
    struct Row { Widget* widget; int y; TextLabel* text; };
    struct Cycle { CycleButton* widget; const OptionSpec* spec; };
    Page page;
    std::vector<Row> rows;
    std::vector<KeyRow> keyRows;
    std::vector<ChoiceSlider*> sliders;
    std::vector<Cycle> cycles;
    OptionSpec resolution, device, scale, viewDistance, simulation;
    std::deque<OptionSpec> ours;             // 단추가 가리키는 동안 자리가 옮겨지지 않아야 한다
    std::map<Widget*, StyledText> captions;  // 왼쪽에 이름을 적고 오른쪽에 조절하는 것을 두는 줄
    bool regroup = false;                    // 보일 줄이 달라졌다
    std::unique_ptr<SelectionList> area;
    int offset = 0, selectedKey = -1, lastScroll = -1;
    bool choosingKey() const override { return selectedKey >= 0; }
    std::int64_t lastKeySelection = -20;
    bool bar = false, control = false, canReset = false;
    Button* reset = nullptr;
    TextLabel *title = nullptr, *warning = nullptr;
    const Component* screenTitle() const override { static const auto main = tr("options.title"); return title ? &title->message : &main; }
    Widget* anisotropy = nullptr;
    int oldMips, oldFilter, oldBit;
    size_t first = 0, after = 0;

    std::int64_t now() const { return host.millis ? host.millis() : 0; }
    void notify(const std::string& key) {
        if (hooks.changed) hooks.changed(key);
    }
    void present(ChoiceSlider& slider) {
        auto& spec = *slider.spec;
        int i = spec.kind == "unit" ? 0 : spec.valueIndex(slider.value);
        double d = spec.square ? slider.value * slider.value : slider.value;
        slider.message = spec.kind == "unit" ? spec.unitCaption(d) : spec.labels.at(i);
        if (i < int(spec.tips.size())) slider.tooltip = spec.tips[i];
    }
    void sync(ChoiceSlider& slider) {
        auto& spec = *slider.spec;
        auto raw = opts.get(spec.name);
        if (spec.kind == "unit") {
            double d = std::clamp(std::atof(raw.c_str()), 0., 1.);
            slider.value = spec.square && spec.name != "darknessEffectScale" ? std::sqrt(d) : d;
        } else slider.value = spec.position(spec.index(raw));
        slider.applyAt = -1;
        present(slider);
    }
    void syncCycle(CycleButton& widget, const OptionSpec& spec) {
        widget.index = spec.index(opts.get(spec.name));
        if (widget.index < int(spec.tips.size())) widget.tooltip = spec.tips[widget.index];
    }
    void refreshPreset() {
        for (auto* slider : sliders) if (slider->spec->name == "graphicsPreset") sync(*slider);
    }
    void apply(ChoiceSlider& slider) {
        slider.applyAt = -1;
        auto& spec = *slider.spec;
        double d = spec.square ? slider.value * slider.value : slider.value;
        auto raw = spec.kind == "unit" ? decimal(spec.name == "darknessEffectScale" ? slider.value : d)
                                       : spec.values.at(spec.valueIndex(slider.value));
        if (raw != opts.get(spec.name)) {
            if (spec.name == "graphicsPreset") {
                opts.applyPreset(Json::parse(raw).string(), false, hooks.changed);
                for (auto* child : sliders) if (child != &slider) sync(*child);
                for (auto& cycle : cycles) syncCycle(*cycle.widget, *cycle.spec);
            } else {
                opts.set(spec.name, raw);
                if (page == Page::Video) refreshPreset();
            }
            notify(spec.name);
        }
        if (spec.delayed) sync(slider);
    }
    void cycle(CycleButton& widget, const OptionSpec& spec, int i) {
        // 기본 장치만 있을 때는 장치 전환이나 그에 따른 두 번째 클릭음이 없다.
        if (opts.get(spec.name) == spec.values.at(i)) { save(); return; }
        opts.set(spec.name, spec.values.at(i));
        if (i < int(spec.tips.size())) widget.tooltip = spec.tips[i];
        if (page == Page::Video) refreshPreset();
        if (spec.name == "highContrast") {
            auto& packs = opts.resourcePacks;
            packs.erase(std::remove(packs.begin(), packs.end(), "high_contrast"), packs.end());
            if (std::find(packs.begin(), packs.end(), "vanilla") == packs.end()) packs.insert(packs.begin(), "vanilla");
            if (spec.values[i] == "true") packs.push_back("high_contrast");
            if (hooks.reload) hooks.reload();
        }
        if (spec.name == "soundDevice" && host.sound) host.sound("minecraft:ui.button.click", .25f, 1);
        if (page == Page::Sound && host.soundSetting) host.soundSetting(spec.name);
        notify(spec.name);
        save();
    }
    Widget& option(GuiRect box, const OptionSpec& spec) {
        if (spec.name == "preferredGraphicsBackend" && hooks.vulkanOnly) {
            auto& locked = add<Button>(box, literal(phrase("OpenGL: Not Supported", "OpenGL: 지원하지 않음")), std::function<void()>());
            locked.active = false;
            locked.tooltip = literal(phrase(APP_NAME " always renders with Vulkan.", APP_NAME "는 언제나 Vulkan으로 그립니다."));
            return locked;
        }
#if MC >= 260400
        if (spec.name == "preferDXGIPresent" && hooks.vulkanOnly) {
            auto& locked = add<Button>(box, literal(phrase("DXGI Present: Not Supported", "DXGI Present: 지원하지 않음")), std::function<void()>());
            locked.active = false;
            locked.tooltip = literal(phrase(APP_NAME " presents directly with Vulkan.", APP_NAME "는 Vulkan으로 바로 화면에 내보냅니다."));
            return locked;
        }
#endif
        if (spec.kind == "unit" || spec.kind == "slider") {
            auto& slider = add<ChoiceSlider>(box, Component{});
            slider.scriptName = spec.name;
            sliders.push_back(&slider);
            slider.spec = &spec;
            sync(slider);
            slider.onChange = [this, &slider](double) {
                present(slider);
                if (slider.spec->delayed) slider.applyAt = now() + 600;
                else apply(slider);
            };
            if (spec.name == "maxAnisotropyBit") anisotropy = &slider;
            return slider;
        }
        auto& widget = add<OptionCycle>(box, tr(spec.caption), spec.labels);
        widget.scriptName = spec.name, widget.byHand = spec.name == "fullscreen" || spec.name == "exclusiveFullscreen";
        syncCycle(widget, spec), widget.refresh();
        widget.onChange = [this, &widget, &spec](int i) { cycle(widget, spec, i); };
        cycles.push_back({&widget, &spec});
        if (spec.name == "narrator" || (spec.name == "rotateWithMinecart" && !hooks.minecartImprovements)) widget.active = false;
        if (spec.name == "highContrast" && (!host.resources ||
            (!host.resources->read("minecraft:resourcepacks/high_contrast.zip") && !host.resources->read("minecraft:resourcepacks/high_contrast/pack.mcmeta")))) {
            widget.active = false;
            widget.tooltip = tr("options.accessibility.high_contrast.error.tooltip");
        }
        return widget;
    }
    GuiRect slot(int side = 0) const { return {width / 2 - 155 + 160 * side, 37 + offset, 150, 20}; }
    GuiRect big() {
        auto box = slot();
        box.w = 310;
        offset += 25;
        return box;
    }
    void small(const Names& names, int start = 0) {
        auto find = [this](const std::string& name) -> const OptionSpec& {
            if (name == "guiScale") return scale;
            if (name == "renderDistance" && hooks.maxDistance == 16) return viewDistance;
            if (name == "simulationDistance" && hooks.maxDistance == 16) return simulation;
            return table().specs.at(name);
        };
        for (int i = start; i < int(names.size()); i += 2) {
            option(slot(), find(names[i]));
            if (i + 1 < int(names.size())) option(slot(1), find(names[i + 1]));
            offset += 25;
        }
    }
    void header(const std::string& name) {
        if (offset) offset += 18;
        headerLabel(name, 37 + offset);
        offset += 18;
    }
    void headerLabel(const std::string& name, int y) {
        auto& text = add<TextLabel>({0, y, 0, 17}, heading(name), true, true);
        text.showBorder = text.fillBackground = false;
        text.box.x = width / 2 - text.box.w / 2;
    }
    void mainMenu();
    void video();
    void keys();
    void keyRow(int i);
    void updateKeys();
    void bind(int value);
    void content();
    void arrange();
    void restartNotice();
    void drawRows(GuiGraphics&, int, int, float);
public:
    SettingsPanel(ScreenHost& h, Page p, OptionHooks args) : MenuScreen(h, std::move(args)), page(p),
        oldMips(opts.mipmapLevels), oldFilter(opts.textureFiltering), oldBit(opts.maxAnisotropyBit) {}
    void layout(int w, int h) override;
    void draw(GuiGraphics&, int, int, float) override;
    void tick() override;
    void closed() override;
    void close() override;
    bool allowGlobalShortcut() const override { return !host.millis || host.millis() - lastKeySelection >= 20; }
    addons::Panel panel() const override {
        static constexpr const char* names[] = {"main", "video", "sound", "controls", "mouse", "keys", "chat", "skin", "language", "accessibility", "online", "packs", "font", "equilient"};
        return {"options", false, names[int(page)]};
    }
    std::vector<Row>::iterator rowOf(const Widget& w) { return std::find_if(rows.begin(), rows.end(), [&](const Row& r) { return r.widget == &w; }); }
    void place(Widget& w, const GuiRect& to) override {
        if (const auto row = rowOf(w); row != rows.end()) row->y += to.y - w.box.y;
        w.box = to;
    }
    std::optional<GuiRect> clip(const Widget& w) const override { return const_cast<SettingsPanel*>(this)->rowOf(w) == rows.end() ? std::nullopt : std::optional(area->box); }
    bool room(Widget& w, int pixels) override {
        const auto row = rowOf(w);
        if (row == rows.end()) return false;
        const int from = row->y;
        for (auto& r : rows) if (r.y >= from) r.y += pixels, r.widget->box.y += pixels;
        area->rowHeight += pixels, area->setCount(1);
        return true;
    }
    bool key(const KeyPress&) override;
    bool keyUp(const KeyPress&) override;
    bool pressed(const MousePress&) override;
    bool released(const MousePress&) override;
    bool dragged(const MousePress&, double, double) override;
    bool scrolled(double, double, double, double) override;
};

void SettingsPanel::mainMenu() {
    center(tr("options.title"), 12);
    option({width / 2 - 154, 29, 150, 20}, table().specs.at("fov"));
    link({width / 2 + 4, 29, 150, 20}, "options.online", Page::Online, page);
    auto cell = [this](int i) {
        return GuiRect{width / 2 - 154 + (i % 2) * 158, std::min(91, height - 153) + (i / 2) * 24, 150, 20};
    };
    link(cell(0), "options.skinCustomisation", Page::Skin, page);
    link(cell(1), "options.sounds", Page::Sound, page);
    link(cell(2), "options.video", Page::Video, page);
    link(cell(3), "options.controls", Page::Controls, page);
    link(cell(4), "options.language", Page::Language, page);
    link(cell(5), "options.chat", Page::Chat, page);
    link(cell(6), "options.resourcepack", Page::Packs, page);
    link(cell(7), "options.accessibility", Page::Accessibility, page);
    if (hooks.extras) link(cell(8), "options.equilient", Page::Equilient, page);  // 우리는 모장에 기록을 보내지 않는다. 늘 꺼져 있을 단추의 자리에 둔다
    else {
        auto& telemetry = button(cell(8), "options.telemetry", {});
        telemetry.active = false;
        telemetry.tooltip = tr("options.telemetry.disabled");
    }
    button(cell(9), "options.credits_and_attribution", hooks.credits);
}

void SettingsPanel::video() {
    auto& data = table();
    if (hooks.maxDistance == 16) {
        viewDistance = data.specs.at("renderDistance");
        simulation = data.specs.at("simulationDistance");
        for (auto* spec : {&viewDistance, &simulation}) spec->values.resize(size_t(spec->index("16")) + 1);
    }
    scale = data.specs.at("guiScale");
    int limit = hooks.maxScale > 0 ? hooks.maxScale : std::max(1, std::min(width / 320, height / 240)) * std::clamp(opts.guiScale, 1, 32);
    for (int i = 0; i <= limit; ++i) {
        scale.values.push_back(std::to_string(i));
        scale.labels.push_back(i ? literal(std::to_string(i)) : tr("options.guiScale.auto"));
    }
    header("options.video.display.header");
    resolution = {};
    resolution.name = "fullscreenResolution";
    resolution.kind = "slider";
    resolution.steps = true;
    auto caption = tr("options.fullscreen.exclusive.mode");
    resolution.values.emplace_back();
    resolution.labels.push_back(hooks.videoModes.empty() ? tr("options.fullscreen.unavailable") : label(caption, tr("options.fullscreen.current")));
    for (auto& mode : hooks.videoModes) {
        resolution.values.push_back(mode.id);
        resolution.labels.push_back(label(caption, Component::translatable("options.fullscreen.entry", {
            literal(std::to_string(mode.width)), literal(std::to_string(mode.height)), literal(mode.refreshRate), literal(std::to_string(mode.bits))})));
    }
    resolution.tips.resize(resolution.values.size(), tr("options.fullscreen.exclusive.mode.tooltip"));
    option(big(), resolution);
    small(data.layouts.at("VideoSettingsScreen.displayOptions"));
    header("options.video.quality.header");
    option(big(), data.specs.at("graphicsPreset"));
    small(data.layouts.at("VideoSettingsScreen.qualityOptions"));
    header("options.video.preferences.header");
    small(data.layouts.at("VideoSettingsScreen.preferenceOptions"));
}

void SettingsPanel::content() {
    const auto& data = table();
    switch (page) {
    case Page::Video: video(); break;
    case Page::Sound:
        option(big(), data.specs.at(data.sound.front()));
        small(data.sound, 1);
        device = data.specs.at("soundDevice");
        device.values.emplace_back("\"\"");
        device.labels.push_back(tr("options.audioDevice.default"));
        for (auto& name : hooks.audioDevices) {
            device.values.push_back(quoteName(name));
            device.labels.push_back(literal(name.compare(0, 15, "OpenAL Soft on ") == 0 ? name.substr(15) : name));
        }
        option(big(), device);
        small({"showSubtitles", "directionalAudio", "musicFrequency", "musicToast"});
        break;
    case Page::Controls:
        link(slot(), "options.mouse_settings", Page::Mouse, page);
        link(slot(1), "controls.keybinds", Page::KeyBinds, page);
        offset += 25;
        small(data.layouts.at("controls.ControlsScreen.options"));
        break;
    case Page::Mouse: small(data.layouts.at("MouseSettingsScreen.options")); break;
    case Page::Chat: small(data.layouts.at("ChatOptionsScreen.options")); break;
    case Page::Font: small(data.layouts.at("FontOptionsScreen.options")); break;
    case Page::Equilient: {  // 한 줄에 하나씩: 왼쪽에 이름, 오른쪽에 같은 크기의 단추. 지금 쓰지 않는 줄은 보이지 않는다
        ours.clear();
        const auto text = [](const std::string& name) { return tr("options.equilient." + name); };
        const auto place = [&] { return GuiRect{width / 2 + 25, 37 + offset, 130, 20}; };
        const auto row = [&](const std::string& name, Widget& control) -> Widget& {
            captions.emplace(&control, visualOrder(flatten(text(name), *host.language)));
            control.scriptName = "equilient." + name;
            offset += 25;
            return control;
        };
        const auto choose = [&](const std::string& name, std::vector<Component> choices, int now, std::function<void(int)> change) -> Widget& {
            auto& b = add<CycleButton>(place(), text(name), std::move(choices), now, std::move(change));
            b.valueOnly = true;
            return row(name, b);
        };
        const auto toggle = [&](const std::string& name, bool Options::*value) -> Widget& {
            return choose(name, {tr("options.off"), tr("options.on")}, opts.*value, [this, value](int i) { opts.*value = i == 1; });
        };
        const auto slide = [&](const std::string& name, int from, int to, int step, const char* unit) -> Widget& {
            OptionSpec& spec = ours.emplace_back();
            spec.name = "equilient." + name, spec.kind = "slider";
            for (int i = from; i <= to; i += step) spec.values.push_back(std::to_string(i)), spec.labels.push_back(literal(std::to_string(i) + unit));
            return row(name, option(place(), spec));
        };
        const auto key = [&](const std::string& name, const char* id) {
            const int i = opts.keys.find(id);
            auto& change = button(place(), "", [this, i] { selectedKey = i; updateKeys(); });
            keyRows.push_back({i, &change, nullptr, {}});
            row(name, change);
        };
        header("options.equilient.chat");
        toggle("chatHistory", &Options::moreChatHistory).tooltip = text("chatHistory.tooltip");
        header("options.equilient.zooming");
        key("zoomKey", "key.equilient.zoom");
        slide("zoom", 2, 10, 1, "x").tooltip = text("zoom.tooltip");
        const auto known = [&](const std::string& name) { return host.language->entries.count("options.equilient." + name) != 0; };
        for (const addons::Addon* a : addons::active()) for (const addons::Setting& s : a->settings) {  // 애드온이 적어 둔 줄들
            using S = addons::Setting;
            const std::string id = s.id;
            if (s.shown && !s.shown([this](const char* other) { return opts.extra(other); })) continue;
            if (s.kind == S::Header) { header("options.equilient." + id); continue; }
            if (s.kind == S::KeyRow) { key(id, s.key); continue; }
            if (s.kind == S::TextRow) {
                auto& field = add<EditBox>(place(), text(id));
                field.masked = s.secret != nullptr;
                field.setMaxLength(2 * s.most);  // 보충 문자는 UTF-16 두 칸을 쓴다.
                field.filter = [limit = s.most](const std::string& value) { return Options::validText(value, limit); };
                field.setValue(opts.extraText.at(id));
                field.responder = [this, id](const std::string& value) { opts.extraText[id] = value; };
                if (known(id + ".tooltip")) field.tooltip = text(id + ".tooltip");
                row(id, field);
                continue;
            }
            if (s.kind == S::ButtonRow) {
                const auto enter = [this, action = s.open] {
                    action(host, hooks.directory.parent_path(), [owner = &host, previous = hooks] {
                        owner->open(optionScreen(*owner, Page::Equilient, previous));
                    }, &hooks);
                };
                if (s.caption) {
                    auto& b = button(place(), "", enter);
                    b.message = literal(s.caption()), row(id, b);
                } else add<Button>(GuiRect{width / 2 - 155, 37 + offset, 310, 20}, text(id), enter), offset += 25;
                continue;
            }
            std::vector<Component> choices;
            if (s.kind != S::Slider) for (int i = s.least; i <= s.most; i++) choices.push_back(known(id + "." + std::to_string(i)) ? text(id + "." + std::to_string(i)) : tr(i ? "options.on" : "options.off"));
            Widget& w = s.kind == S::Slider ? slide(id, s.least, s.most, s.step, s.unit.now()) : choose(id, std::move(choices), opts.extra(id) - s.least, [this, &s](int i) { opts.extras[s.id] = i + s.least, regroup = true; });
            if (known(id + ".tooltip")) w.tooltip = text(id + ".tooltip");
        }
        break;
    }
    case Page::Skin: {
        int column = 0;
        for (const auto& part : data.parts) {
            int bit = part.first;
            add<OptionCycle>(slot(column), tr(part.second), std::vector<Component>{tr("options.on"), tr("options.off")},
                (opts.modelParts & bit) ? 0 : 1, [this, bit](int i) {
                    if (i) opts.modelParts &= ~bit;
                    else opts.modelParts |= bit;
                }).scriptName = part.second;  // 켜고 끄면 글의 번역 키가 바뀐다
            if (column) offset += 25;
            column ^= 1;
        }
        option(slot(column), data.specs.at("mainHand"));
        offset += 25;
        break;
    }
    case Page::Accessibility:
        option(slot(), data.specs.at("narrator"));
        link(slot(1), "options.controls", Page::Controls, page);
        offset += 25;
        small(data.layouts.at("AccessibilityOptionsScreen.options"), 1);
        break;
    case Page::Online:
        header("options.online.friends.header");
        add<Button>(slot(), label(tr("options.friendsList"), tr("options.off"))).active = false;
        add<Button>(slot(1), label(tr("options.allowFriendRequests"), tr("options.off"))).active = false;
        offset += 25;
        option(slot(), data.specs.at("inGameNotification")).active = false;
#if MC >= 260400  // 접속 상태 알리기는 친구 목록 화면으로 갔다
        button(slot(1), "options.online.xboxSettings", [this] { if (host.link) host.link("https://aka.ms/MinecraftJavaXboxPrivacyAndSafety"); });
        offset += 25;
#else
        option(slot(1), data.specs.at("sharePresence")).active = false;
        offset += 25;
        button(big(), "options.online.xboxSettings", [this] { if (host.link) host.link("https://aka.ms/MinecraftJavaXboxPrivacyAndSafety"); });
#endif
        header("options.online.servers.header");
        option(big(), data.specs.at("allowServerListing"));
        header("options.online.realms.header");
        option(big(), data.specs.at("realmsNotifications"));
        break;
    case Page::KeyBinds: keys(); break;
    default: break;
    }
}

void SettingsPanel::keys() {
    auto& bindings = opts.keys;
    std::vector<int> order(bindings.size());
    std::iota(order.begin(), order.end(), 0);
    std::vector<std::u16string> names;
    for (int i : order) names.push_back(utf16(plain(tr(bindings[i].name), *host.language)));
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return std::tie(bindings[a].categoryOrder, bindings[a].order, names[a]) < std::tie(bindings[b].categoryOrder, bindings[b].order, names[b]);
    });
    std::string category;
    for (int i : order) {
        if (!hooks.extras && bindings[i].category == "key.category.equilient") continue;
        if (category != bindings[i].category) {
            category = bindings[i].category;
            headerLabel(category, 36 + offset);
            offset += 20;
        }
        keyRow(i);
    }
}

void SettingsPanel::keyRow(int i) {
    auto name = visualOrder(flatten(tr(opts.keys[i].name), *host.language));
    // 목록 밖의 키 이름도 이때 측정해야 글리프의 아틀라스 자리가 같다.
    host.font->width(name);
    int right = width / 2 + 178;
    auto& change = button({right - 140, 35 + offset, 75, 20}, "", [this, i] { selectedKey = i; updateKeys(); });
    auto& restore = button({right - 60, 35 + offset, 50, 20}, "controls.reset", [this, i] {
        opts.keys.bind(i, opts.keys[i].defaultKey);
        updateKeys();
    });
    change.scriptName = opts.keys[i].name, restore.scriptName = change.scriptName + ".reset";
    keyRows.push_back({i, &change, &restore, std::move(name)});
    offset += 20;
}

void SettingsPanel::updateKeys() {
    auto& bindings = opts.keys;
    canReset = false;
    for (auto& row : keyRows) {
        int i = row.index;
        if (row.reset) row.reset->active = bindings[i].key != bindings[i].defaultKey, canReset |= row.reset->active;
        row.change->showKey(i, i == selectedKey);
    }
#if MC >= 260400
    if (reset) reset->active = canReset;  // updateResetAllButton
#endif
}

void SettingsPanel::bind(int value) {
    opts.keys.bind(selectedKey, value);
    selectedKey = -1;
    updateKeys();
}

void SettingsPanel::layout(int w, int h) {
    double scroll = area ? area->scroll : 0;
    Screen::layout(w, h);
    clearWidgets();
    area.reset();
    rows.clear();
    sliders.clear();
    cycles.clear();
    keyRows.clear();
    captions.clear();
    title = warning = nullptr;
    anisotropy = nullptr;
    reset = nullptr;
    lastScroll = -1;
    bar = false;
    offset = 0;
    if (page == Page::Main) mainMenu();
    else {
        static constexpr const char* captions[] = {"", "options.videoTitle", "options.sounds.title", "controls.title",
            "options.mouse_settings.title", "controls.keybinds.title", "options.chat.title", "options.skinCustomisation.title",
            "options.language.title", "options.accessibility.title", "options.online.title", "resourcePack.title", "options.font.title", "key.category.equilient"};
        title = &center(tr(captions[int(page)]), 12);
        if (page == Page::Video) {
            warning = &add<TextLabel>({0, 18, 0, 9}, Component{});
            warning->color = 0xffdf5050;
            restartNotice();
        }
        first = children.size();
        content();
        after = children.size();
        for (size_t i = first; i < after; ++i) {
            auto* widget = children[i].get();
            rows.push_back({widget, widget->box.y, dynamic_cast<TextLabel*>(widget)});
        }
        // 제목 행과 일반 행의 높이가 달라서 하나의 가변 길이 목록으로 그린다.
        int rowWidth = page == Page::KeyBinds ? 340 : 310;
        area = std::make_unique<SelectionList>(host, GuiRect{0, 33, width, height - 66}, 1, offset, rowWidth);
        area->scrollRate = page == Page::KeyBinds ? 10 : 12;
        area->scrollbarX = width / 2 + rowWidth / 2 + 8;
        area->showSelection = false;
        area->inWorld = hooks.inGame;
        area->setScroll(scroll);
        area->drawRow = [this](GuiGraphics& g, int, GuiRect, int x, int y, float t) { drawRows(g, x, y, t); };
        arrange();
    }
    if (page == Page::Accessibility) {
        button(footer(0), "options.accessibility.link", [this] { if (host.link) host.link("https://aka.ms/MinecraftJavaAccessibility"); });
    } else if (page == Page::KeyBinds) {
        reset = &button(footer(0), "controls.resetAll", [this] { opts.keys.reset(); updateKeys(); });
    }
    if (!keyRows.empty()) updateKeys();
    bool pair = page == Page::Accessibility || page == Page::KeyBinds;
    button(pair ? footer(1) : GuiRect{width / 2 - 100, height - 26, 200, 20}, "gui.done", [this] { close(); });
    restartNotice();
}

void SettingsPanel::arrange() {
#if MC < 260400
    for (auto& c : cycles) if (c.spec->name == "fullscreen") syncCycle(*c.widget, *c.spec);  // 이 화면에서 F11 을 눌러도 줄이 따라간다 (updateFullscreenButton)
#endif
    if (!area || lastScroll == int(area->scroll)) return;
    lastScroll = int(area->scroll);
    for (auto& row : rows) row.widget->box.y = row.y - lastScroll;
}

void SettingsPanel::drawRows(GuiGraphics& g, int x, int y, float partial) {
    size_t keyRow = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        auto* widget = rows[i].widget;
        auto box = widget->box;
        bool visible = box.bottom() + 3 >= area->box.y && box.y - 2 <= area->box.bottom();
        if (keyRow < keyRows.size() && widget == keyRows[keyRow].change) {
            auto& key = keyRows[keyRow++];
            if (key.reset) ++i;
            if (!visible) continue;
            if (key.reset) key.reset->draw(g, x, y, partial);
            if (key.change->hidden) continue;  // 애드온이 감춘 줄. 이름과 겹침 표시도 그리지 않는다
            if (key.reset) g.text(key.name, width / 2 - 168, box.y + 6, 0xffffffff);
            key.change->draw(g, x, y, partial);
            if (key.change->tooltip) g.fill(box.x - 6, box.y + 1, box.x - 3, box.y + 18, 0xffffff00);
        } else if (visible) {
            if (auto* text = rows[i].text) text->fillBackground = text->focused;
            widget->draw(g, x, y, partial);
        }
        if (const auto caption = captions.find(widget); visible && !widget->hidden && caption != captions.end()) g.text(caption->second, width / 2 - 155, box.y + 6, 0xffffffff);
    }
}
void SettingsPanel::draw(GuiGraphics& g, int x, int y, float partial) {
    if (!area) return MenuScreen::draw(g, x, y, partial);
    background(g, partial);
    arrange();
    for (size_t i = 0; i < first; ++i) children[i]->draw(g, x, y, partial);
    area->draw(g, x, y, partial);
    for (size_t i = after; i < children.size(); ++i) children[i]->draw(g, x, y, partial);
    if (reset) reset->active = canReset;
    if (page == Page::Equilient && focused()) focused()->drawPreedit(g);
    for (auto* slider : sliders) if (slider->applyAt >= 0 && slider->applyAt <= now()) apply(*slider);
}
void SettingsPanel::tick() {
    if (std::exchange(regroup, false)) {  // 누르는 도중에 줄을 바꾸면 초점이 엉뚱한 것으로 간다
        std::size_t at = 0;
        while (at < children.size() && children[at].get() != focused()) ++at;
        layout(width, height);
        if (at < children.size()) setFocus(children[at].get());
    }
    if (anisotropy) anisotropy->active = opts.textureFiltering == 2;
#if MC >= 260400
    for (auto& c : cycles) if (c.spec->name == "fullscreen" || c.spec->name == "exclusiveFullscreen") syncCycle(*c.widget, *c.spec);  // updateFullscreenButton: F11
#endif
    restartNotice();
}
void SettingsPanel::restartNotice() {
    if (warning) {
        warning->visible = hooks.startupBackend != opts.get("preferredGraphicsBackend");
        if (warning->visible && !warning->box.w) {
            warning->message = tr("options.restartRequired");
            warning->box.w = widgets::width(host, warning->message);
            warning->box.x = (width - warning->box.w) / 2;
        }
        title->box.y = warning->visible ? 7 : 12;
    }
}
void SettingsPanel::closed() {
    if (!removed && page == Page::Video && hooks.reload &&
        (oldMips != opts.mipmapLevels || oldFilter != opts.textureFiltering || oldBit != opts.maxAnisotropyBit)) hooks.reload();
    MenuScreen::closed();
}
void SettingsPanel::close() {
    for (auto* slider : sliders) if (slider->applyAt >= 0) apply(*slider);
    MenuScreen::close();
}
bool SettingsPanel::key(const KeyPress& e) {
    control = e.mods.control() || e.key == 224 || e.key == 228;
    if (selectedKey >= 0) {
#if MC >= 260400
        if (!e.key) return true;  // 모르는 키는 받지 않고 기다린다
#endif
        bind(e.code == 27 || e.key == 41 ? 0 : e.key);
        if (host.millis) lastKeySelection = host.millis();
        return true;
    }
    auto* previous = focused();
    bool handled = WidgetScreen::key(e);
    if (area && focused() && focused() != previous) {
        for (auto& row : rows) if (row.widget == focused()) {
            auto box = row.widget->box;
            if (box.y < 37) area->setScroll(area->scroll + box.y - 37);
            else if (box.bottom() + 4 > area->box.bottom()) area->setScroll(area->scroll + box.bottom() + 4 - area->box.bottom());
            arrange();
            break;
        }
    }
    return handled;
}
bool SettingsPanel::keyUp(const KeyPress& e) {
    control = e.mods.control() && e.key != 224 && e.key != 228;
    return WidgetScreen::keyUp(e);
}
bool SettingsPanel::pressed(const MousePress& e) {
    if (selectedKey >= 0) {
        bind(-e.button);
        return true;
    }
    if (!area) return WidgetScreen::pressed(e);
    if (!area->contains(e.x, e.y)) {
        for (auto& row : rows) row.widget->visible = false;
        bool result = WidgetScreen::pressed(e);
        for (auto& row : rows) row.widget->visible = true;
        return result;
    }
    if (e.x >= area->scrollbarX && e.x <= area->scrollbarX + 6 && area->maxScroll() > 0) {
        bar = area->ScrollArea::pressed(e);
        return bar;
    }
    return WidgetScreen::pressed(e);
}
bool SettingsPanel::released(const MousePress& e) {
    if (!bar) return WidgetScreen::released(e);
    bar = false;
    return area->released(e);
}
bool SettingsPanel::dragged(const MousePress& e, double dx, double dy) {
    if (!bar) return WidgetScreen::dragged(e, dx, dy);
    bool result = area->dragged(e, dx, dy);
    arrange();
    return result;
}
bool SettingsPanel::scrolled(double x, double y, double dx, double dy) {
    if (area && page == Page::Video && control) {
        int maximum = int(scale.values.size()) - 1;
        int next = (opts.guiScale == 0 ? maximum + 1 : opts.guiScale) + (dy > 0 ? 1 : dy < 0 ? -1 : 0);
        if (next <= 0 || next > maximum) return false;
        opts.guiScale = next;
        for (auto& c : cycles) if (c.spec == &scale) c.widget->index = next;
        area->setScroll(0);
        arrange();
        notify("guiScale");
        return true;
    }
    if (!area) return WidgetScreen::scrolled(x, y, dx, dy);
    if (!area->contains(x, y)) return false;
    bool handled = area->scrolled(x, y, dx, dy);
    arrange();
    return handled;
}

static std::vector<LanguageRow> languageRows(const std::shared_ptr<Pack>& basePack, const std::vector<std::shared_ptr<Pack>>& enabledPacks, const Resources* resources) {
    std::map<std::string, LanguageRow> all;
    for (auto& row : table().languages) all.emplace(row.code, row);
    auto read = [&](const std::shared_ptr<Pack>& pack) {
        if (!pack) return;
        try {
            auto data = pack->read("assets/pack.mcmeta");
            if (!data) data = pack->read("pack.mcmeta");
            if (!data) return;
            auto section = Json::first(*data);
            if (auto* language = section.find("language")) for (auto& p : language->fields()) {
                const auto& f = p.second;
                all.emplace(p.first, LanguageRow{p.first, f.at("name").string(), f.at("region").string()});
            }
        } catch (const std::exception&) {}
    };
    read(basePack);
    for (auto& pack : enabledPacks) read(pack);
    // 시험용 리소스처럼 팩 루트가 없는 경우 실제 번역 목록을 쓴다.
    if (all.empty() && resources) for (const auto& file : resources->list("lang", ".json")) {
        if (file.compare(0, 15, "minecraft:lang/") != 0) continue;
        auto code = file.substr(15, file.size() - 20);
        // 최상위 팩이 몇 줄만 덮어써도 하위 팩의 언어 이름은 남는다.
        LanguageRow row{code, {}, {}};
        for (const auto& data : resources->readStack(file)) try {
            auto json = Json::parse(data, true);
            if (auto* name = json.find("language.name")) row.name = name->string();
            if (auto* region = json.find("language.region")) row.region = region->string();
        } catch (const std::exception&) {}
        if (!row.name.empty() && !row.region.empty()) all.emplace(code, std::move(row));
    }
    all.emplace("en_us", LanguageRow{"en_us", "English", "US"});
    std::vector<LanguageRow> out;
    for (auto& row : all) out.push_back(std::move(row.second));
    return out;
}
struct LanguagePanel final : MenuScreen {
    addons::Panel panel() const override { return {"options", false, "language"}; }
    const Component* screenTitle() const override { static const auto label = tr("options.language.title"); return &label; }
    using MenuScreen::MenuScreen;
    std::vector<LanguageRow> languages;
    std::vector<StyledText> labels;
    std::vector<int> matches;
    EditBox* search = nullptr;
    SelectionList* list = nullptr;
    void readLanguages() {
        languages = languageRows(hooks.basePack, hooks.enabledPacks, host.resources);
        for (const auto& row : languages) labels.push_back(visualOrder({{{}, utf16(row.name + " (" + row.region + ")")}}));
    }
    void filter(const std::string& query) {
#if MC >= 260400
        const int chosen = list->selected >= 0 && list->selected < int(matches.size()) ? matches[list->selected] : -1;
#endif
        matches.clear();
        auto q = lower(query);
        for (int i = 0; i < int(languages.size()); ++i) {
            auto& row = languages[i];
            if (q.empty() || lower(row.name).find(q) != std::u16string::npos || lower(row.region).find(q) != std::u16string::npos)
                matches.push_back(i);
        }
        list->select(-1);
        list->setCount(int(matches.size()));
#if MC >= 260400  // 거른 뒤에도 남아 있으면 고른 것이 이어진다
        if (const auto it = std::find(matches.begin(), matches.end(), chosen); it != matches.end()) list->select(int(it - matches.begin()));
#endif
    }
    void done() {
        if (list->selected >= 0) {
            auto& row = languages[matches[list->selected]];
            if (row.code != opts.lang) {
                opts.lang = row.code;
                if (hooks.reload) hooks.reload();
            }
        }
        close();
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        if (languages.empty()) readLanguages();
        std::string query = search ? search->value() : "";
        clearWidgets();
        center(tr("options.language.title"), 4);
        search = &searchBox(17, "gui.language.search");
        list = &add<SelectionList>({0, 36, w, h - 89}, 0, 18, 270);
        list->inWorld = hooks.inGame;
        list->scrollbarX = w / 2 + 143;
        list->drawRow = [this](GuiGraphics& g, int i, GuiRect box, int, int, float) {
            g.centeredText(labels[matches[i]], width / 2, box.y + 5, 0xffffffff);
        };
        list->onClick = [this](int i, const MousePress& e) {
            list->select(i);
            if (e.twice) done();
            return false;
        };
        search->responder = [this](const std::string& q) { filter(q); };
        if (!query.empty()) search->setValue(query);
        else filter("");
        for (int i = 0; i < int(matches.size()); ++i) if (languages[matches[i]].code == opts.lang) {
            list->select(i);
            list->setScroll(i * 18 + 9 - (height - 86) * .5);
        }
        auto& warning = center(tr("options.languageAccuracyWarning"), h - 45);
        warning.color = 0xffbababa;
        // 세로 레이아웃과 안쪽 가로 레이아웃이 따로 내림한다.
        int span = std::max(308, warning.box.w);
        int left = (w - span) / 2;
        warning.box.x = left + (span - warning.box.w) / 2;
        int first = left + (span - 308) / 2;
        link({first, h - 28, 150, 20}, "options.font", Page::Font, Page::Language);
        button({first + 158, h - 28, 150, 20}, "gui.done", [this] { done(); });
    }
    bool key(const KeyPress& e) override {
        if (focused() == list && (e.key == 40 || e.key == 44 || e.key == 88) && list->selected >= 0) {
            done();
            return true;
        }
        return WidgetScreen::key(e);
    }
};

using PackVersion = std::pair<int, int>;
PackVersion readVersion(const Json& j, int minor) {
    if (j.is(Json::Type::Number)) return {j.integer(), minor};
    auto& a = j.items();
    if (a.empty() || a.size() > 256) throw JsonError("팩 버전");
    for (auto& n : a) if (n.integer() < 0) throw JsonError("음수 팩 버전");
    return {a[0].integer(), a.size() > 1 ? a[1].integer() : minor};
}
}  // namespace

std::string packCompatibility(const Json& pack) {
    // 이전 단일 번호 형식과 주·부 버전 범위를 동시에 선언하면 양쪽이 일치해야 한다.
    constexpr int legacy = 64, any = 0x7fffffff;
    try {
        auto* min = pack.find("min_format");
        auto* max = pack.find("max_format");
        auto* supported = pack.find("supported_formats");
        auto* main = pack.find("pack_format");
        if (bool(min) != bool(max)) return "unknown";
        int major = main ? main->integer() : -1;
        int oldMin = major, oldMax = major;
        if (supported) {
            if (supported->is(Json::Type::Number)) oldMin = oldMax = supported->integer();
            else if (supported->is(Json::Type::Object)) {
                oldMin = supported->at("min_inclusive").integer();
                oldMax = supported->at("max_inclusive").integer();
            } else {
                auto& range = supported->items();
                if (range.size() != 2) return "unknown";
                oldMin = range.front().integer();
                oldMax = range.back().integer();
            }
        }
        if (!min) {
            if (!main || oldMax > legacy || major < oldMin || major > oldMax || (supported && major < 15)) return "unknown";
            return "old";
        }
        auto lo = readVersion(*min, 0), hi = readVersion(*max, any);
        if (lo.first < 0 || lo > hi || lo.first == any) return "unknown";
        if (lo.first <= legacy) {
            if (!main || !supported || oldMin != lo.first || (oldMax != hi.first && oldMax != legacy)) return "unknown";
        } else if (supported) return "unknown";
        if (main && (major < 15 || major < lo.first || major > hi.first)) return "unknown";
        constexpr PackVersion current{kPackFormatMajor, kPackFormatMinor};
        if (hi < current) return "old";
        if (lo > current) return "new";
        return {};
    } catch (const JsonError&) { return "unknown"; }
}

namespace {

struct PackPanel final : MenuScreen {
    addons::Panel panel() const override { return {"options", false, "packs"}; }
    std::vector<Widget*> widgets() override {  // 묻는 말과 그 답은 애드온에 보이지 않는다
        auto all = MenuScreen::widgets();
        return all.resize(std::min(all.size(), regular)), all;
    }
    const Component* screenTitle() const override { static const auto label = tr("resourcePack.title"); return &label; }
    using MenuScreen::MenuScreen;
    struct Info {
        std::string id, reason, texture;
        std::u16string search;
        std::unique_ptr<TextLabel> name, description, problem, warning;
        bool fixed() const { return id.compare(0, 7, "server/") == 0; }  // 서버가 준 팩. 옮기거나 뺄 수 없다
        bool required() const { return id == "vanilla" || fixed(); }
    };
    struct Column {
        SelectionList* list = nullptr;
        std::vector<int> order, filtered;
        Component title;
    };
    std::vector<Info> packs;
    Column columns[2];
    EditBox* search = nullptr;
    int focusAfter = -1;
    std::function<void(bool)> answer;  // 떠 있는 물음의 답을 받는다
    Component question[2];
    size_t regular = 0;
    std::filesystem::file_time_type folderStamp{};
    int refreshTicks = 0;
    void addPack(std::string id, Component name, Component description, std::string reason, const std::optional<std::string>& icon) {
        Info info;
        info.id = id;
        info.reason = std::move(reason);
        info.search = lower(id + "\n" + plain(name, *host.language) + "\n" + plain(description, *host.language));
        info.texture = "minecraft:textures/misc/unknown_pack.png";
        if (hooks.packIcon && icon) try {
            if (auto image = Image::decode(icon->data(), icon->size()))
                if (auto texture = hooks.packIcon(id, *image); !texture.empty()) info.texture = std::move(texture);
        } catch (const std::exception&) {}  // 그림이 잘못돼도 팩은 보인다 (PackSelectionScreen.loadPackIcon)
        if (id.compare(0, 5, "file/") != 0) {
            description = Component::translatable("pack.nameAndSource", {description, tr(info.fixed() ? "pack.source.server" : "pack.source.builtin")});
            description.style.color = 0xaaaaaa;
        }
        if (!description.style.color) description.style.color = 0x808080;
        auto text = [&](Component value, bool wrap) {
            auto widget = std::make_unique<TextLabel>(host, GuiRect{0, 0, 157, wrap ? 18 : 9}, Component{}, wrap);
            widget->message = std::move(value);
            if (wrap) widget->maxRows = 2;
            return widget;
        };
        info.name = text(std::move(name), false);
        info.description = text(std::move(description), true);
        if (!info.reason.empty()) {
            info.problem = text(tr("pack.incompatible"), false);
            auto why = tr("pack.incompatible." + info.reason);
            why.style.color = 0xaaaaaa;
            info.warning = text(std::move(why), true);
        }
        packs.push_back(std::move(info));
    }
    void metadata(const std::string& id, Component name, const std::optional<std::string>& raw, const std::optional<std::string>& icon) {
        if (!raw) return;
        auto root = Json::first(*raw);
        auto& meta = root.at("pack");
        addPack(id, std::move(name), Component::fromJson(meta.at("description")), packCompatibility(meta), icon);
    }
    void scan() {
        namespace fs = std::filesystem;
        Names previous;
        bool initial = packs.empty();
        if (initial) previous.assign(opts.resourcePacks.rbegin(), opts.resourcePacks.rend());
        else for (int i : columns[1].order) previous.push_back(packs[i].id);
        packs.clear();
        std::optional<std::string> icon;
        if (hooks.basePack) {
            icon = hooks.basePack->read("assets/pack.png");
            if (!icon) icon = hooks.basePack->read("pack.png");
        }
        addPack("vanilla", tr("resourcePack.vanilla.name"), tr("resourcePack.vanilla.description"), {}, icon);
        if (host.resources) for (std::string id : {"programmer_art", "high_contrast"}) {
            try {
                auto prefix = "minecraft:resourcepacks/" + id;
                auto name = tr("resourcePack." + id + ".name");
                if (auto zip = host.resources->read(prefix + ".zip")) {
                    auto pack = Pack::fromZip(Bytes(zip->begin(), zip->end()));
                    metadata(id, name, pack->read("pack.mcmeta"), pack->read("pack.png"));
                } else metadata(id, name, host.resources->read(prefix + "/pack.mcmeta"), host.resources->read(prefix + "/pack.png"));
            } catch (const std::exception&) {}
        }
        const auto sent = hooks.serverPacks ? hooks.serverPacks() : std::vector<std::shared_ptr<Pack>>{};
        for (size_t i = 0; i < sent.size(); ++i) try {  // 나중에 받은 것이 위다 (DownloadedPackSource.loadRequestedPacks)
            char id[24];
            std::snprintf(id, sizeof id, "server/%08zX", i);
            const Pack& pack = *sent[sent.size() - 1 - i];
            metadata(id, tr("resourcePack.server.name"), pack.read("pack.mcmeta"), pack.read("pack.png"));
        } catch (const std::exception&) {}
        std::error_code error;
        folderStamp = fs::last_write_time(hooks.directory, error);
        for (fs::directory_iterator it(hooks.directory, error), end; !error && it != end; it.increment(error)) {
            try {
                auto path = it->path();
                if (it->is_symlink() || (!it->is_directory() && path.extension() != ".zip")) continue;
                auto name = path.filename().u8string();
                if (it->is_directory()) {
                    auto read = [&](const char* file) -> std::optional<std::string> {
                        auto entry = path / file;
                        if (fs::is_symlink(entry)) return {};
                        std::ifstream in(entry, std::ios::binary);
                        if (!in) return {};
                        return std::string(std::istreambuf_iterator<char>(in), {});
                    };
                    metadata("file/" + name, literal(name), read("pack.mcmeta"), read("pack.png"));
                } else {
                    auto pack = Pack::open(path);
                    metadata("file/" + name, literal(name), pack->read("pack.mcmeta"), pack->read("pack.png"));
                }
            } catch (const std::exception&) {}
        }
        std::sort(packs.begin(), packs.end(), [](const auto& a, const auto& b) { return utf16(a.id) < utf16(b.id); });
        auto& active = columns[1].order;
        auto& available = columns[0].order;
        active.clear();
        available.clear();
        for (auto& id : previous) {
            for (int i = 0; i < int(packs.size()); ++i) {
                if (packs[i].id != id && packs[i].id != "file/" + id) continue;
                auto& bad = opts.incompatibleResourcePacks;
                if (initial && !packs[i].reason.empty() && std::find(bad.begin(), bad.end(), id) == bad.end()) continue;
                if (std::find(active.begin(), active.end(), i) == active.end()) active.push_back(i);
                break;
            }
        }
        for (int i = 0; i < int(packs.size()); ++i) if (std::find(active.begin(), active.end(), i) == active.end()) {
            if (!packs[i].required()) available.push_back(i);
            else active.insert(packs[i].fixed() ? belowFixed(active) : active.end(), i);
        }
        // 이름은 선택 목록부터 미리 재고, 설명은 실제로 표시할 때 줄을 나눈다.
        for (auto* order : {&active, &available}) for (int i : *order) widgets::width(host, packs[i].name->message);
    }
    std::vector<int>::iterator belowFixed(std::vector<int>& order) { return std::find_if_not(order.begin(), order.end(), [&](int i) { return packs[i].fixed(); }); }
    void filter(int moved = -1) {
        auto query = lower(search->value());
        if (query.find_first_not_of(u" \t\r\n") == std::u16string::npos) query.clear();
        for (int side = 0; side < 2; ++side) {
            auto& col = columns[side];
            auto& list = *col.list;
            col.filtered.clear();
            for (int i : col.order) if (query.empty() || packs[i].search.find(query) != std::u16string::npos) col.filtered.push_back(i);
            list.select(-1);
            bool empty = col.filtered.empty();
            list.headerHeight = empty ? 0 : 13;
            list.rowHeight = empty ? 13 : 36;
            list.setCount(empty ? 1 : int(col.filtered.size()));
            list.focusable = !empty;
            auto index = std::find(col.filtered.begin(), col.filtered.end(), moved);
            if (index != col.filtered.end()) {
                focusAfter = side;
                list.select(int(index - col.filtered.begin()));
            }
        }
    }
    void drawPack(int side, int i, GuiGraphics& g, GuiRect box, int mx, int my, float partial);
    bool action(int side, int index, int delta, bool accepted = false);  // 한 일이 없으면 거짓
    void ask(Component title, Component message, std::function<void(bool)> then);
    void confirm(bool accept);
    void filesDropped(const std::vector<std::string>& files) override;
    void layout(int w, int h) override;
    bool key(const KeyPress& e) override;
    bool pressed(const MousePress& e) override;
    void close() override;
    void tick() override {
        if (answer) return;
        std::error_code error;
        auto stamp = std::filesystem::last_write_time(hooks.directory, error);
        if (stamp != folderStamp) { folderStamp = stamp; refreshTicks = 20; }
        if (refreshTicks > 0 && --refreshTicks == 0) { scan(); filter(); }
    }
};

void PackPanel::drawPack(int side, int i, GuiGraphics& g, GuiRect box, int mx, int my, float partial) {
    auto& col = columns[side];
    auto& list = *col.list;
    int narrower = list.maxScroll() > 0 ? 6 : 0;
    box.w -= narrower;
#if MC >= 260400
    const auto outline = [&g](GuiRect b, bool strong) {
        g.fill(b.x, b.y, b.right(), b.bottom(), strong ? 0xffffffff : 0xff808080);
        g.fill(b.x + 1, b.y + 1, b.right() - 1, b.bottom() - 1, 0xff000000);
    };
    if (const GuiRect head{box.x, list.box.y + 2 - int(list.scroll), box.w, 13}; i == 0 && !host.byKeys() && list.contains(mx, my) && mx >= head.x && mx < head.right() && my >= head.y && my < head.bottom()) outline(head, false);  // 제목도 목록의 한 줄이다
#endif
    if (i == 0) g.centeredText(col.title, box.x + box.w / 2, list.box.y + 4 - int(list.scroll), 0xffffffff);
    if (col.filtered.empty()) return;
    int id = col.filtered[i];
    auto& pack = packs[id];
    int x = box.x + 2, y = box.y + 2;
    bool selected = list.selected == i;
    if (selected) {
        g.fill(box.x, box.y, box.right(), box.bottom(), list.focused ? 0xffffffff : 0xff808080);
        g.fill(box.x + 1, box.y + 1, box.right() - 1, box.bottom() - 1, 0xff000000);
    }
#if MC >= 260400
    else if (list.hoveredRow == i && mx < box.right()) outline(box, false);
#endif
    if (!pack.reason.empty()) g.fill(x - 1, y - 1, box.right() - 1, box.bottom() - 1, 0xff770000);
    g.blit(pack.texture, x, y, x + 32, y + 32, 0, 1, 0, 1);
    bool hover = !pack.fixed() && ((list.hoveredRow == i && mx < box.right()) || (selected && list.focused));
    if (hover) {
        g.fill(x, y, x + 32, y + 32, 0xa0909090);
        int dx = mx - x, dy = my - y;
        bool over = dx >= 0 && dx < 32 && dy >= 0 && dy < 32;
        auto icon = [&](const char* name, bool highlight) {
            if (highlight && over) g.cursor = 11;
            g.sprite(std::string("transferable_list/") + name + (highlight && over ? "_highlighted" : ""), x, y, 32, 32);
        };
        if (!side) icon("select", true);
        else {
            auto pos = std::find(col.order.begin(), col.order.end(), id);
            if (!pack.required()) icon("unselect", dx < 16);
            if (pos != col.order.begin() && !packs[pos[-1]].fixed()) icon("move_up", dx >= 16 && dy < 16);
            if (pos + 1 != col.order.end()) icon("move_down", dx >= 16 && dy >= 16);
        }
    }
    bool problem = hover && !pack.reason.empty();
    auto& name = *(problem ? pack.problem : pack.name);
    auto& detail = *(problem ? pack.warning : pack.description);
    name.box = {x + 34, y + 1, 157 - narrower, 9};
    detail.box = {x + 34, y + 12, 157 - narrower, 18};
    name.draw(g, mx, my, partial);
    detail.draw(g, mx, my, partial);
}

bool PackPanel::action(int side, int index, int delta, bool accepted) {
    auto& col = columns[side];
    if (index < 0 || index >= int(col.filtered.size())) return false;
    int id = col.filtered[index];
    auto& pack = packs[id];
    auto pos = std::find(col.order.begin(), col.order.end(), id);
    if (delta != 0) {
        if (pack.fixed() || (delta < 0 && (pos == col.order.begin() || packs[pos[-1]].fixed())) || (delta > 0 && pos + 1 == col.order.end())) return false;
        std::iter_swap(pos, pos + delta);
    } else {
        if (pack.required()) return false;
        if (!side && !pack.reason.empty() && !accepted) {
            ask(tr("pack.incompatible.confirm.title"), tr("pack.incompatible.confirm." + pack.reason), [this, index](bool yes) { if (yes) action(0, index, 0, true); });
            return true;
        }
        col.order.erase(pos);
        auto& other = columns[1 - side].order;
        other.insert(belowFixed(other), id);
        if (pack.id == "high_contrast") opts.highContrast = !side;
    }
    filter(id);
    if (focusAfter >= 0) setFocus(columns[focusAfter].list);
    return true;
}

void PackPanel::ask(Component titleText, Component messageText, std::function<void(bool)> then) {
    answer = std::move(then), question[0] = titleText, question[1] = messageText;
    auto& title = *children[regular];
    title.message = std::move(titleText);
    title.box.w = widgets::width(host, title.message);
    title.box.x = (width - title.box.w) / 2;
    auto& message = static_cast<TextLabel&>(*children[regular + 1]);
    message.message = std::move(messageText);
    int lines = int(host.font->split(flatten(message.message, *host.language), width - 50).size());
    int y = (height - 61 - 9 * std::min(15, lines)) / 2;
    children[regular]->box.y = y;
    message.box.y = y + 17;
    children[regular + 2]->box.y = children[regular + 3]->box.y = y + 41 + 9 * std::min(15, lines);
    for (size_t j = 0; j < children.size(); ++j) children[j]->visible = j >= regular;
    setFocus(nullptr);
}
void PackPanel::confirm(bool accept) {
    const auto then = std::exchange(answer, nullptr);
    for (size_t i = 0; i < children.size(); ++i) children[i]->visible = i < regular;
    setFocus(search);
    if (then) then(accept);
}
void PackPanel::filesDropped(const std::vector<std::string>& files) {  // PackSelectionScreen.onFilesDrop
    namespace fs = std::filesystem;
    if (answer) return;
    std::string names;
    for (const auto& f : files) names += (names.empty() ? "" : ", ") + fs::u8path(f).filename().u8string();
    ask(tr("pack.dropConfirm"), literal(names), [this, files](bool yes) {
        if (!yes) return;
        std::string rejected;
        bool failed = false;
        for (const auto& f : files) {
            const auto from = fs::u8path(f);
            std::error_code error;
            const bool folder = fs::is_directory(from, error);
            if (folder ? !fs::is_regular_file(from / "pack.mcmeta", error) : !fs::is_regular_file(from, error) || from.extension() != ".zip") {
                rejected += (rejected.empty() ? "" : ", ") + from.filename().u8string();
                continue;
            }
            fs::create_directories(hooks.directory, error);
            fs::copy(from, hooks.directory / from.filename(), fs::copy_options::recursive | fs::copy_options::overwrite_existing, error);
            failed |= bool(error);  // 켜 둔 팩은 읽는 중이라 새 판으로 덮이지 않는다
        }
        if (failed && hooks.copyFailed) hooks.copyFailed(hooks.directory.u8string());
        scan(), filter();
        if (!rejected.empty()) ask(tr("pack.dropRejected.title"), Component::translatable("pack.dropRejected.message", {literal(rejected)}), [](bool) {});
    });
}
void PackPanel::layout(int w, int h) {
    Screen::layout(w, h);
    std::string query = search ? search->value() : "";
    clearWidgets();
    auto& title = center(tr("resourcePack.title"), 4);
    auto& drop = center(tr("pack.dropInfo"), 17);
    drop.color = 0xffaaaaaa;
    search = &searchBox(30, "gui.packSelection.search");
    int span = std::max({title.box.w, drop.box.w, search->box.w});
    for (auto* box : {&title.box, &drop.box, &search->box})
        box->x = (w - span) / 2 + (span - box->w) / 2;
    if (packs.empty()) scan();
    for (int side = 0; side < 2; ++side) {
        auto& col = columns[side];
        col.title = heading(side ? "pack.selected.title" : "pack.available.title");
        col.list = &add<SelectionList>({w / 2 + (side ? 15 : -215), 49, 200, h - 82}, 0, 36, 196);
        col.list->inWorld = hooks.inGame;
        col.list->showSelection = false;
        col.list->scrollbarX = col.list->box.right() - 6;
        col.list->drawRow = [this, side](GuiGraphics& g, int i, GuiRect r, int x, int y, float t) { drawPack(side, i, g, r, x, y, t); };
        col.list->onClick = [this, side](int i, const MousePress& e) {
            auto& c = columns[side];
            if (i >= int(c.filtered.size())) return false;
            auto box = c.list->rowBox(i);
            int x = int(e.x) - box.x - 2, y = int(e.y) - box.y - 2;
            if (x < 0 || x >= 32 || y < 0 || y >= 32) return true;
            return !action(side, i, side && x >= 16 ? (y < 16 ? -1 : 1) : 0);
        };
    }
    search->responder = [this](const std::string&) { filter(); };
    if (!query.empty()) search->setValue(query);
    else filter();
    auto& folder = button(footer(0), "pack.openFolder", hooks.openFolder);
    folder.tooltip = tr("pack.folderInfo"), folder.byHand = true;
    button(footer(1), "gui.done", [this] { close(); });
    regular = children.size();
    add<TextLabel>({0, 0, 0, 9}, Component{});
    auto& message = add<TextLabel>({25, 0, width - 50, 0}, Component{}, true);
    message.alignment = .5f;
    message.maxRows = 15;
    button({width / 2 - 152, 0, 150, 20}, "gui.yes", [this] { confirm(true); });
    button({width / 2 + 2, 0, 150, 20}, "gui.no", [this] { confirm(false); });
    for (size_t j = regular; j < children.size(); ++j) children[j]->visible = false;
    if (answer) ask(question[0], question[1], answer);
}
bool PackPanel::key(const KeyPress& e) {
    if (!answer) for (int side = 0; side < 2; ++side) {
        auto& list = *columns[side].list;
        if (focused() != &list || list.selected < 0) continue;
        if (e.key == 40 || e.key == 88) { action(side, list.selected, 0); return true; }
        if (e.mods.shift() && (e.key == kUp || e.key == kDown)) { action(side, list.selected, e.key == kUp ? -1 : 1); return true; }
    }
    return WidgetScreen::key(e);
}
bool PackPanel::pressed(const MousePress& e) {
    focusAfter = -1;
    bool result = WidgetScreen::pressed(e);
    if (answer) setFocus(nullptr);
    else if (focusAfter >= 0) setFocus(columns[focusAfter].list);
    else if (focused() && !focused()->visible) setFocus(search);
    return result;
}
void PackPanel::close() {
    if (answer) { confirm(false); return; }
    Names enabled, incompatible;
    auto& selected = columns[1].order;
    for (auto i = selected.rbegin(); i != selected.rend(); ++i) {
        auto& pack = packs[*i];
        if (pack.fixed()) continue;
        enabled.push_back(pack.id);
        if (!pack.reason.empty()) incompatible.push_back(pack.id);
    }
    bool changed = enabled != opts.resourcePacks;
    opts.resourcePacks = std::move(enabled);
    opts.incompatibleResourcePacks = std::move(incompatible);
    closed();
    if (changed && hooks.reload) hooks.reload();
    MenuScreen::close();
}

}  // namespace

std::vector<std::array<std::string, 3>> languageList(const std::shared_ptr<Pack>& basePack, const std::vector<std::shared_ptr<Pack>>& enabledPacks) {
    std::vector<std::array<std::string, 3>> out;
    for (auto& row : languageRows(basePack, enabledPacks, nullptr)) out.push_back({row.code, row.name, row.region});
    return out;
}

std::unique_ptr<Screen> optionScreen(ScreenHost& host, OptionPage page, OptionHooks hooks) {
    if (page == Page::Language) return std::make_unique<LanguagePanel>(host, std::move(hooks));
    if (page == Page::Packs) return std::make_unique<PackPanel>(host, std::move(hooks));
    return std::make_unique<SettingsPanel>(host, page, std::move(hooks));
}

}  // namespace mc
