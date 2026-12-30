#include "edit_screens.h"
#include "widgets.h"
#include "commands.h"
#include "gen/packet_ids.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>

namespace mc::edit {
namespace {

namespace out = packets::play_out;
using Choices = std::vector<Component>;
Component tr(std::string key) { return Component::translatable(std::move(key)); }
Component number(int value) { return Component::literal(std::to_string(value)); }
Choices onOff() { return {tr("options.off"), tr("options.on")}; }
bool identifier(const std::string& name) {
    auto id = splitId(name);
    return validNamespace(id.first) && validPath(id.second);
}

template<class T = int> T decimal(std::string_view s, T fallback = 0) {
    if (s.empty()) return fallback;
    if (s.front() == '+') {
        s.remove_prefix(1);
        if (s.empty() || s.front() == '-') return fallback;
    }
    T value{};
    auto r = std::from_chars(s.data(), s.data() + s.size(), value);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size() ? value : fallback;
}
std::string integrityText(float value) {
    char buf[64];
    auto end = std::to_chars(buf, buf + sizeof buf, value, std::chars_format::fixed, 4).ptr;
    while (end - buf >= 3 && end[-1] == '0' && end[-2] != '.') --end;
    return {buf, end};
}
float integrityValue(const std::string& value) {
    char* end = nullptr;
    const float result = std::strtof(value.c_str(), &end);
    if (end == value.c_str()) return 1;
    if (*end == 'f' || *end == 'F' || *end == 'd' || *end == 'D') ++end;
    while (*end && std::uint8_t(*end) <= 32) ++end;
    return *end ? 1.f : result;
}
int rotationId(const std::string& name) {
    if (name == "clockwise_90" || name == "CLOCKWISE_90") return 1;
    if (name == "180" || name == "CLOCKWISE_180") return 2;
    return name == "counterclockwise_90" || name == "COUNTERCLOCKWISE_90" ? 3 : 0;
}

class Form : public WidgetScreen {
    addons::Panel panel() const override { return {"block"}; }
    bool inGameUi() const override { return true; }
    struct Label {
        int x, y, mask;
        std::uint32_t color;
        StyledText text;
        EditBox* box;
        int align = 0;
    };
    std::vector<Label> labels;
    std::vector<std::pair<Widget*, int>> masks;
    std::vector<Widget*> controls;
    bool ordered = false;

protected:
    BlockPos pos;
    int mode = 0;
    std::array<EditBox*, 10> inputs{};
    std::array<std::string, 10> values;
    Button* done = nullptr;
    bool enterToSave = true;
    explicit Form(ScreenHost& h, BlockPos p) : WidgetScreen(h), pos(p) {}
    virtual void build() = 0;
    virtual void submit() = 0;
    void send(int packet, const Writer& body) {
        if (host.send) host.send(packet, body);
        close();
    }
    void visible(Widget& control, int mask) {
        if (mask != 15) masks.emplace_back(&control, mask);
    }
    void show(int value) {
        mode = value;
        for (const auto& item : masks) item.first->visible = (item.second & (1 << mode)) != 0;
    }
    EditBox& field(int index, int x, int y, int w, int limit, int mask = 15) {
        auto& box = add<EditBox>({width / 2 + x, y, w, 20});
        inputs[index] = &box;
        box.setMaxLength(limit);
        box.setValue(values[index]);
        visible(box, mask);
        return box;
    }
    const auto& value(int i) const { return inputs[i]->value(); }
    void label(const std::string& key, int x, int y, int mask = 15, int align = 0) {
        auto text = visualOrder(flatten(tr(key), *host.language));
        labels.push_back({width / 2 + x, y, mask, align == 1 ? 0xffffffffu : 0xffa0a0a0u, std::move(text), nullptr, align});
    }
    void paint(int index, int mask = 15) {
        ordered = true;
        labels.push_back({0, 0, mask, 0, {}, inputs[index]});
    }
    Button& button(int x, int y, int w, Component text, std::function<void()> action, int mask = 15) {
        auto& b = add<Button>({width / 2 + x, y, w, 20}, std::move(text), std::move(action));
        visible(b, mask);
        return b;
    }
    void standardButtons(int y = 210) {
        done = &button(-154, y, 150, tr("gui.done"), [this] { submit(); });
        button(4, y, 150, tr("gui.cancel"), [this] { close(); });
    }
    CycleButton& cycle(int x, int y, int w, Choices choices, int index, std::function<void(int)> set, int mask = 15) {
        auto& b = add<CycleButton>({width / 2 + x, y, w, 20}, Component{}, std::move(choices), index, std::move(set));
        b.valueOnly = true;
        visible(b, mask);
        return b;
    }
    CycleButton& toggle(int x, int y, int w, bool& value, int mask = 15) {
        return cycle(x, y, w, onOff(), int(value), [&value](int i) { value = i != 0; }, mask);
    }

public:
    void layout(int w, int h) override {
        for (int i = 0; i < int(inputs.size()); ++i) if (inputs[i]) values[i] = value(i);
        inputs.fill(nullptr);
        Screen::layout(w, h);
        clearWidgets();
        labels.clear();
        masks.clear();
        controls.clear();
        build();
        // 서식에 따라 글칸은 단추 뒤에 설명과 번갈아 그린다.
        for (const auto& child : children) if (!ordered || !dynamic_cast<EditBox*>(child.get())) controls.push_back(child.get());
        show(mode);
        if (inputs[0] && inputs[0]->visible) setFocus(inputs[0]);
    }
    bool key(const KeyPress& e) override {
        if (WidgetScreen::key(e)) return true;
        if (enterToSave && (e.code == 13 || e.code == 1073741912) && done && done->enabled()) {
            submit();
            return true;
        }
        return false;
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        g.nextStratum();
        host.transparentBackground(g);
        g.nextStratum();
        for (auto* child : controls) child->draw(g, x, y, partial);
        for (auto& line : labels) if (line.mask & (1 << mode)) {
            // 숨은 서식의 글자를 먼저 구우면 아틀라스에서 보이는 글자의 자리가 달라진다.
            if (line.align) {
                line.x -= g.font.width(line.text) / (line.align == 1 ? 2 : 1);
                line.align = 0;
            }
            if (line.box) line.box->draw(g, x, y, partial);
            else g.text(line.text, line.x, line.y, line.color);
        }
        if (auto* currentInput = focused()) currentInput->drawPreedit(g);
    }
};

class TestForm final : public Form {
    void build() override {
        field(0, -152, 80, 240, 128, 14);
        Choices list;
        for (const auto* name : options) list.push_back(tr(std::string("test_block.mode.") + name));
        cycle(-154, 185, 50, std::move(list), mode, [this](int i) { show(i); });
        standardButtons();
        label("block.minecraft.test_block", 0, 10, 15, 1);
        label("test_block.message", -153, 70, 14);
        for (int i = 0; i < 4; ++i) label(std::string("test_block.mode_info.") + options[i], -153, 174, 1 << i);
    }
    void submit() override { send(out::SET_TEST_BLOCK, Writer().i64(World::packed(pos)).varint(mode).utf(value(0))); }
    static constexpr const char* options[] = {"start", "log", "fail", "accept"};
public:
    TestForm(ScreenHost& h, BlockPos p, const Nbt& n) : Form(h, p) {
        enterToSave = false;
        mode = 2;
        const auto name = n.string("mode");
        for (int i = 0; i < 4; ++i) if (name == options[i]) mode = i;
        values[0] = n.string("message");
    }
};

class JigsawForm final : public Form {
    bool vertical, aligned, keep = true;
    int levels = 0;
    Slider* slider = nullptr;
    Button* generate = nullptr;

    void check() {
        done->active = generate->active = identifier(value(0)) && identifier(value(1)) && identifier(value(2));
    }
    Component levelsText() const { return Component::translatable("jigsaw_block.levels", {number(levels)}); }
    void build() override {
        for (int i = 0; i < 4; ++i) {
            auto& box = field(i, -153, 20 + 35 * i, 300, i == 3 ? 256 : 128);
            if (i < 3) box.responder = [this](const std::string&) { check(); };
        }
        field(4, -153, 160, 98, 3).tooltip = tr("jigsaw_block.selection_priority.tooltip");
        field(5, -50, 160, 98, 3).tooltip = tr("jigsaw_block.placement_priority.tooltip");
        if (vertical) cycle(54, 160, 100, {tr("jigsaw_block.joint.rollable"), tr("jigsaw_block.joint.aligned")}, int(aligned),
                            [this](int i) { aligned = i != 0; });
        slider = &add<Slider>({width / 2 - 154, 185, 100, 20}, levelsText(), 0., [this](double v) {
            levels = int(v * 20.);
            slider->message = levelsText();
        });
        auto& toggleKeep = toggle(-50, 185, 100, keep);
        toggleKeep.message = tr("jigsaw_block.keep_jigsaws");
        toggleKeep.valueOnly = false;
        generate = &button(54, 185, 100, tr("jigsaw_block.generate"), [this] {
            submit();
            if (host.send) host.send(out::JIGSAW_GENERATE, Writer().i64(World::packed(pos)).varint(levels).boolean(keep));
        });
        standardButtons();
        check();
        int row = 0;
        for (const auto* key : {"pool", "name", "target", "final_state"}) {
            label(std::string("jigsaw_block.") + key, -153, 10 + 35 * row);
            paint(row++);
        }
        label("jigsaw_block.selection_priority", -153, 150);
        paint(5);
        label("jigsaw_block.placement_priority", -50, 150);
        paint(4);
        if (vertical) label("jigsaw_block.joint_label", 53, 150);
    }
    void submit() override {
        Writer body;
        body.i64(World::packed(pos)).utf(fullId(value(1))).utf(fullId(value(2))).utf(fullId(value(0))).utf(value(3));
        send(out::SET_JIGSAW_BLOCK, body.utf(aligned ? "aligned" : "rollable").varint(decimal(value(4))).varint(decimal(value(5))));
    }
public:
    JigsawForm(ScreenHost& h, BlockPos p, const Nbt& data, bool up) : Form(h, p), vertical(up) {
        aligned = data.string("joint", up ? "rollable" : "aligned") == "aligned";
        int i = 0;
        for (const auto* key : {"pool", "name", "target"}) values[i++] = fullId(data.string(key, "minecraft:empty"));
        values[3] = data.string("final_state", "minecraft:air");
        values[4] = std::to_string(data.i32("selection_priority"));
        values[5] = std::to_string(data.i32("placement_priority"));
    }
};

class StructureModes final : public CycleButton {
public:
    using CycleButton::CycleButton;
    void activate(InputMods mods) override {
        // Alt를 누른 경우에만 데이터 모드도 순회한다.
        const int count = mods.alt() ? 4 : 3;
        index = (index + (mods.shift() ? count - 1 : 1)) % count;
        if (onChange) onChange(index);
    }
};

class StructureForm final : public Form {
    int mirror = 0, rotation = 0;
    bool include, strict, air, bounds;
    std::array<Button*, 4> rotationButtons{};
    void rotate(int value) {
        rotation = value;
        for (int i = 0; i < 4; ++i) rotationButtons[i]->active = i != value;
    }
    void build() override {
        standardButtons();
        button(104, 185, 50, tr("structure_block.button.save"), [this] { save(1); }, 1);
        button(104, 185, 50, tr("structure_block.button.load"), [this] { save(2); }, 2);
        Choices names;
        for (auto* name : {"save", "load", "corner", "data"}) names.push_back(tr(std::string("structure_block.mode.") + name));
        add<StructureModes>({width / 2 - 154, 185, 50, 20}, Component{}, std::move(names), mode,
                            [this](int i) { show(i); }).valueOnly = true;
        button(104, 120, 50, tr("structure_block.button.detect_size"), [this] { save(3); }, 1);
        toggle(104, 160, 50, include, 3);
        toggle(104, 120, 50, strict, 2);
        cycle(-20, 185, 40, {tr("mirror.none"), tr("mirror.left_right"), tr("mirror.front_back")}, mirror,
              [this](int i) { mirror = i; }, 2);
        toggle(104, 80, 50, air, 1);
        toggle(104, 80, 50, bounds, 2);
        const int dx[] = {-102, -61, 21, 62};
        for (int i = 0; i < 4; ++i) rotationButtons[i] = &button(dx[i], 185, 40, number(i * 90), [this, i] { rotate(i); }, 2);
        rotate(rotation);
        field(0, -152, 40, 300, 128, 7);
        for (int i = 0; i < 6; ++i) field(1 + i, -152 + i % 3 * 80, 80 + i / 3 * 40, 80, 15, i < 3 ? 3 : 1);
        field(7, -152, 120, 80, 15, 2);
        field(8, -72, 120, 80, 31, 2);
        field(9, -152, 120, 240, 128, 8);
        label("block.minecraft.structure_block", 0, 10, 15, 1);
        label("structure_block.structure_name", -153, 30, 7);
        paint(0, 7);
        label("structure_block.position", -153, 70, 3);
        for (int i = 1; i < 4; ++i) paint(i, 3);
        label("structure_block.include_entities", 154, 150, 3, 2);
        label("structure_block.size", -153, 110, 1);
        for (int i = 4; i < 7; ++i) paint(i, 1);
        label("structure_block.detect_size", 154, 110, 1, 2);
        label("structure_block.show_air", 154, 70, 1, 2);
        label("structure_block.integrity", -153, 110, 2);
        paint(7, 2);
        paint(8, 2);
        label("structure_block.strict", 154, 110, 2, 2);
        label("structure_block.show_boundingbox", 154, 70, 2, 2);
        label("structure_block.custom_data", -153, 110, 8);
        paint(9, 8);
        int mask = 1;
        for (const auto* name : {"save", "load", "corner", "data"}) {
            label(std::string("structure_block.mode_info.") + name, -153, 174, mask);
            mask <<= 1;
        }
    }
    void submit() override { save(0); }
    void save(int action) {
        Writer body;
        body.i64(World::packed(pos)).varint(action).varint(mode).utf(value(0));
        for (int i = 1; i < 7; ++i) body.u8(decimal(value(i)));
        body.varint(mirror).varint(rotation).utf(value(9)).f32(integrityValue(value(7)));
        auto seed = std::uint64_t(decimal<std::int64_t>(value(8)));
        while (seed >= 128) {
            body.u8(int(seed & 127) | 128);
            seed >>= 7;
        }
        body.u8(int(seed)).u8((include ? 0 : 1) | (air ? 2 : 0) | (bounds ? 4 : 0) | (strict ? 8 : 0));
        send(out::SET_STRUCTURE_BLOCK, body);
    }
public:
    StructureForm(ScreenHost& h, BlockPos p, const Nbt& n) : Form(h, p) {
        auto name = n.string("name");
        values[0] = name.empty() || !identifier(name) ? "" : fullId(name);
        int i = 1;
        for (auto* key : {"posX", "posY", "posZ", "sizeX", "sizeY", "sizeZ"}) {
            values[i] = std::to_string(std::clamp(n.i32(key, i == 2 ? 1 : 0), i < 4 ? -48 : 0, 48));
            ++i;
        }
        values[7] = integrityText(float(n.number("integrity", 1)));
        const auto* seed = n.find("seed");
        values[8] = std::to_string(seed ? seed->integer : 0);
        values[9] = n.string("metadata");
        const auto m = n.string("mode");
        mode = m == "SAVE" ? 0 : m == "LOAD" ? 1 : m == "CORNER" ? 2 : 3;
        const auto flip = n.string("mirror");
        mirror = flip == "LEFT_RIGHT" ? 1 : flip == "FRONT_BACK" ? 2 : 0;
        rotation = rotationId(n.string("rotation"));
        include = !n.i32("ignoreEntities", 1);
        strict = n.i32("strict") != 0;
        air = n.i32("showair") != 0;
        bounds = n.i32("showboundingbox", 1) != 0;
    }
    bool typed(std::uint32_t cp) override {
        if (focused() == inputs[0]) {
            const auto name = utf16(value(0));
            const auto colon = name.find(u':'), slash = name.find(u'/');
            const auto cursor = std::size_t(inputs[0]->cursor());
            if (cp == ':') {
                if (cursor > slash || colon != name.npos) return false;
            } else if (cp == '/') {
                if (colon != name.npos && cursor <= colon) return false;
            } else if (cp > 127 || !validNamespace(std::string(1, char(cp)))) return false;
        }
        return Form::typed(cp);
    }
};

class Description final : public ScrollArea {
    std::vector<StyledText> lines;
public:
    Description(ScreenHost& h, GuiRect area) : ScrollArea(h, area) {
        drawContents = [this](GuiGraphics& g, int, int, float) {
            int y = box.y + 4;
            for (const auto& line : lines) {
                g.text(line, box.x + 4, y, 0xffffffff);
                y += 9;
            }
        };
    }
    void set(const Component& text) {
        lines = host.font->split(flatten(text, *host.language), box.w - 8);
        contentHeight = int(lines.size()) * 9 + 8;
        setScroll(scroll);
    }
};

class InstanceForm final : public Form {
    int rotation;
    bool include;
    std::optional<Component> error;
    Button* saveButton = nullptr;
    Description* description = nullptr;

    void check() { saveButton->active = !rotation && identifier(value(0)); }
    void apply(int action) {
        const bool valid = identifier(value(0));
        Writer body;
        body.i64(World::packed(pos)).varint(action).boolean(valid);
        if (valid) body.utf(fullId(value(0)));
        for (int i = 1; i < 4; ++i) body.varint(std::clamp(decimal(value(i)), 1, 48));
        body.varint(rotation).boolean(!include).varint(0).boolean(false);
        if (host.send) host.send(out::TEST_INSTANCE_BLOCK_ACTION, body);
        if (action >= 2) return close();
        if (!valid) {
            Component message = tr("test_instance.description.invalid_id");
            message.style.color = 0xff5555;
            description->set(message);
        }
        check();
    }
    void submit() override { apply(2); }
    void build() override {
        field(0, -158, 40, 316, 128).responder = [this](const std::string&) { apply(1); };
        description = &add<Description>({width / 2 - 158, 70, 316, 72});
        auto x = [this](int i) { return int(float(width / 2 - 158) + float(i) * 64.8f) - width / 2; };
        for (int i = 0; i < 3; ++i) field(i + 1, x(i), 160, 56, 15);
        cycle(x(3), 160, 56, {number(0), number(90), number(180), number(270)}, rotation, [this](int i) { rotation = i; check(); });
        toggle(x(4), 160, 56, include);
        button(-158, 185, 154, tr("test_instance.action.reset"), [this] { apply(3); });
        saveButton = &button(4, 185, 154, tr("test_instance.action.save"), [this] { apply(4); });
        button(-158, 210, 100, tr("test_instance.action.run"), [this] { apply(6); });
        done = &button(-50, 210, 100, tr("gui.done"), [this] { submit(); });
        button(58, 210, 100, tr("gui.cancel"), [this] { close(); });
        label("block.minecraft.test_instance_block", 0, 10, 15, 1);
        label("test_instance_block.test_id", -158, 30);
        label("test_instance_block.size", -158, 150);
        label("test_instance_block.rotation", x(3), 150);
        label("test_instance_block.entities", x(4), 150);
        apply(0);
    }
public:
    InstanceForm(ScreenHost& h, BlockPos p, const Nbt& n) : Form(h, p) {
        enterToSave = false;
        const auto* data = n.find("data");
        const auto& d = data ? *data : n;
        if (d.find("test")) values[0] = fullId(d.string("test"));
        const auto* size = d.find("size");
        for (int i = 0; i < 3; ++i) {
            int v = 0;
            if (size && size->list.size() == 3) v = size->list[i].i32();
            if (size && size->numbers.size() == 3) v = int(size->numbers[i]);
            values[i + 1] = std::to_string(v);
        }
        rotation = rotationId(d.string("rotation"));
        if (!values[0].empty()) {
            const auto& regs = h.game.registries;
            const int id = regs.id("minecraft:test_instance", values[0]);
            if (const auto* info = regs.value("minecraft:test_instance", id))
                rotation = (rotation + rotationId(info->string("rotation"))) & 3;
        }
        include = !d.i32("ignore_entities");
        if (const auto* tag = d.find("error_message")) {
            auto text = Component::literal("");
            text.style.color = 0xff5555;
            text.extra.push_back(Component::fromNbt(*tag));
            error = Component::translatable("test_instance.description.failed", {text});
        }
    }
    void layout(int w, int h) override {
        Form::layout(w, h);
        setFocus(nullptr);
    }
    void status(Reader r) {
        auto status = Component::fromNbt(Nbt::read(r));
        if (error) {
            auto msg = *error;
            msg.extra.push_back(Component::literal("\n\n"));
            msg.extra.push_back(std::move(status));
            description->set(msg);
        } else description->set(status);
        if (r.boolean()) for (int i = 1; i < 4; ++i) inputs[i]->setValue(std::to_string(r.varint()));
    }
};

class CommandForm final : public Form {
    int entity, modeId;
    bool conditional, automatic = false, track = true, bound = false, waiting = false;
    std::string last;
    CycleButton *output = nullptr, *trigger = nullptr, *blockMode = nullptr, *condition = nullptr;
    Commands* commands;
    Commands::Result shown;  // 지금 뜬 목록. 서버가 명령 표를 새로 보내면 commands 의 것은 비워지므로 제 것으로 쥔다
    unsigned revision = 0;
    bool cycling = false, applying = false;
    int offset = 0, current = 0, lastX = 0, lastY = 0, usageX = 0, usageWidth = 0;
    GuiRect popup{};
    std::u16string original;
    std::vector<StyledText> usage;

    void read(const Nbt& n) {
        values[0] = n.string("Command");
        automatic = n.i32("auto") != 0;
        track = n.i32("TrackOutput", 1) != 0;
        last.clear();
        if (const auto* tag = n.find("LastOutput")) if (track)
            for (const auto& part : flatten(Component::fromNbt(*tag), *host.language)) last += widgets::utf8(part.text);
        values[1] = track ? last : "-";
        mode = int(!values[1].empty());
    }
    void enabled() {
        output->active = done->active = !waiting;
        if (entity < 0) trigger->active = condition->active = blockMode->active = !waiting;
    }
    void build() override {
        const int previous = entity < 0 ? 135 : 150;
        auto& command = field(0, -150, 50, 300, 32500);
        field(1, -150, previous, 276, 32500).editable = false;
        output = &cycle(130, previous, 20, {Component::literal("X"), Component::literal("O")}, int(track), [this](int i) {
            track = i != 0;
            inputs[1]->setValue(track ? last : "-");
            show(int(!value(1).empty()));
        });
        if (entity < 0) {
            blockMode = &cycle(-154, 165, 100, {tr("advMode.mode.sequence"), tr("advMode.mode.auto"), tr("advMode.mode.redstone")},
                               modeId, [this](int i) { modeId = i; });
            condition = &cycle(-50, 165, 100, {tr("advMode.mode.unconditional"), tr("advMode.mode.conditional")},
                               int(conditional), [this](int i) { conditional = i != 0; });
            trigger = &cycle(54, 165, 100, {tr("advMode.mode.redstoneTriggered"), tr("advMode.mode.autoexec.bat")},
                             int(automatic), [this](int i) { automatic = i != 0; });
        }
        standardButtons(height / 4 + 132);
        enabled();
        label("advMode.setCommand", 0, 20, 15, 1);
        label("advMode.command", -149, 40);
        paint(0);
        label("advMode.previousOutput", -149, previous - 10, 2);
        paint(1, 2);
        if (commands) {
            command.formatter = [this](const std::string& s, int start) { return commands->format(s, start); };
            command.responder = [this](const std::string&) { if (!applying) suggest(); };
            suggest();
        }
    }
    void submit() override {
        if (entity >= 0) send(out::SET_COMMAND_MINECART, Writer().varint(entity).utf(value(0)).boolean(track));
        else send(out::SET_COMMAND_BLOCK, Writer().i64(World::packed(pos)).utf(value(0)).varint(modeId)
                                          .u8((track ? 1 : 0) | (conditional ? 2 : 0) | (automatic ? 4 : 0)));
    }
    int count() const { return int(shown.suggestions.size()); }
    void select(int i) {
        current = (i + count()) % count();
        const auto& data = shown;
        const auto& text = data.suggestions[current].text;
        auto result = original;
        result.replace(data.start, data.end - data.start, utf16(text));
        auto expanded = widgets::utf8(result);
        inputs[0]->suggestion.reset();
        if (!expanded.compare(0, value(0).size(), value(0))) inputs[0]->suggestion = expanded.substr(value(0).size());
    }
    void use() {
        auto& box = *inputs[0];
        const auto& r = shown;
        const auto replace = utf16(r.suggestions[current].text);
        auto next = original;
        next.replace(r.start, r.end - r.start, replace);
        applying = true;
        box.setValue(widgets::utf8(next));
        box.moveCursorTo(r.start + int(replace.size()));
        select(current);
        applying = false;
        cycling = true;
    }
    void refresh() {
        revision = commands->revision;
        auto& box = *inputs[0];
        box.suggestion.reset();
        popup = {};
        cycling = false;
        offset = current = lastX = lastY = 0;
        usage.clear();
        const auto& r = shown = commands->result;
        if (r.pending) return;
        auto left = [&](int start, int w) {
            return std::max(0, std::min(box.screenX(start), box.screenX(0) + box.innerWidth() - w));
        };
        usageWidth = 0;
        for (const auto& line : r.usage) {
            usage.push_back(visualOrder(flatten(line, *host.language)));
            usageWidth = std::max(usageWidth, host.font->width(usage.back()));
        }
        usageX = left(r.usageStart, usageWidth);
        if (r.suggestions.empty() || !host.options.autoSuggestions) return;
        original = utf16(value(0));
        if (r.start < 0 || r.end < r.start || r.end > int(original.size())) return;
        int w = 0;
        for (const auto& item : r.suggestions) w = std::max(w, host.font->width(visualOrder({{{}, utf16(item.text)}})));
        popup = {left(r.start, w), 71, w + 1, std::min(7, count()) * 12};
        select(0);
    }
    void suggest() {
        commands->update(host, value(0), inputs[0]->cursor(), true);
        refresh();
    }
    bool inside(double x, double y) const { return x >= popup.x && x < popup.right() && y >= popup.y && y < popup.bottom(); }
public:
    CommandForm(ScreenHost& h, BlockPos p, const Nbt& n, int id, int commandMode, bool cond, Commands* cmd)
        : Form(h, p), entity(id), modeId(std::clamp(commandMode, 0, 2)), conditional(cond), commands(cmd) {
        read(n);
        bound = entity < 0 ? h.game.world.blockEntity(pos) != nullptr : h.game.entities.find(entity) != nullptr;
        waiting = entity < 0 && bound && !n;
    }
    bool update(Reader r) {
        if (entity >= 0 || r.i64() != World::packed(pos)) return false;
        r.varint();
        read(Nbt::read(r));
        waiting = false;
        if (!inputs[0]) return true;
        inputs[0]->setValue(values[0]);
        inputs[1]->setValue(values[1]);
        output->index = int(track);
        trigger->index = int(automatic);
        blockMode->index = modeId;
        condition->index = int(conditional);
        enabled();
        return true;
    }
    void tick() override {
        if (bound && (entity < 0 ? !host.game.world.blockEntity(pos) : !host.game.entities.find(entity))) return close();
        if (commands && commands->revision != revision) refresh();
    }
    bool key(const KeyPress& e) override {
        if (popup.h) {
            if (e.code == 27) {
                popup = {};
                inputs[0]->suggestion.reset();
                return true;
            }
            if (e.code == 9 || e.code == 1073741905 || e.code == 1073741906) {
                if (e.code != 9 || cycling) {
                    select(current + ((e.code == 9 ? e.mods.shift() : e.code == 1073741906) ? -1 : 1));
                    if (current < offset || current >= offset + 7)
                        offset = std::clamp(current < offset ? current : current - 7, 0, std::max(0, count() - 7));
                }
                if (e.code == 9) use();
                else cycling = false;
                return true;
            }
        }
        const int old = inputs[0]->cursor(), length = inputs[0]->length();
        bool result = Form::key(e);
        if (commands && old != inputs[0]->cursor() && length == inputs[0]->length() && !cycling) suggest();
        return result;
    }
    bool pressed(const MousePress& e) override {
        if ((MC < 260400 || e.button == 1) && inside(e.x, e.y)) {
            select(offset + (int(e.y) - popup.y) / 12);
            use();
            return true;
        }
        const int old = inputs[0]->cursor();
        const bool result = Form::pressed(e);
        if (commands && old != inputs[0]->cursor()) suggest();
        return result;
    }
    bool scrolled(double x, double y, double dx, double dy) override {
        if (!inside(x, y)) return Form::scrolled(x, y, dx, dy);
        offset = std::clamp(int(offset - std::clamp(dy, -1., 1.)), 0, std::max(0, count() - 7));
        return true;
    }
    void draw(GuiGraphics& g, int x, int y, float t) override {
        Form::draw(g, x, y, t);
        if (!commands) return;
        if (commands->revision != revision) refresh();
        constexpr unsigned shade = 0x80000000;
        if (!popup.h) {
            int top = 72;
            for (const auto& line : usage) {
                g.fill(usageX - 1, top, usageX + usageWidth + 1, top + 12, shade);
                g.text(line, usageX, top + 2, 0xffffffff);
                top += 12;
            }
            return;
        }
        const int l = popup.x, r = popup.right(), rows = popup.h / 12;
        if (rows < count()) {
            g.fill(l, 70, r, 71, shade);
            g.fill(l, popup.bottom(), r, popup.bottom() + 1, shade);
            if (offset) for (int i = l; i < r; i += 2) g.fill(i, 70, i + 1, 71, 0xffffffff);
            if (offset + rows < count()) for (int i = l; i < r; i += 2) g.fill(i, popup.bottom(), i + 1, popup.bottom() + 1, 0xffffffff);
        }
        bool hover = false;
        const auto& list = shown.suggestions;
        for (int i = 0; i < rows; ++i) {
            const int top = 71 + i * 12, index = i + offset;
            g.fill(l, top, r, top + 12, shade);
            if (x > l && x < r && y > top && y < top + 12) {
                if (x != lastX || y != lastY) select(index);
                hover = true;
            }
            g.text(list[index].text, l + 1, top + 2, index == current ? 0xffffff00 : 0xffaaaaaa);
        }
        if (hover && list[current].tooltip) g.deferTooltip({visualOrder(flatten(*list[current].tooltip, g.language))}, x, y);
        lastX = x;
        lastY = y;
    }
};

}  // namespace

std::unique_ptr<Screen> commandBlock(ScreenHost& h, BlockPos p, const Nbt& n, int mode, bool conditional, Commands* cmd) {
    return std::make_unique<CommandForm>(h, p, n, -1, mode, conditional, cmd);
}
std::unique_ptr<Screen> commandMinecart(ScreenHost& h, int entity, const Nbt& n, Commands* cmd) {
    return std::make_unique<CommandForm>(h, BlockPos{}, n, entity, 2, false, cmd);
}
std::unique_ptr<Screen> structureBlock(ScreenHost& h, BlockPos p, const Nbt& n) { return std::make_unique<StructureForm>(h, p, n); }
std::unique_ptr<Screen> jigsawBlock(ScreenHost& h, BlockPos p, const Nbt& n, bool vertical) {
    return std::make_unique<JigsawForm>(h, p, n, vertical);
}
std::unique_ptr<Screen> testBlock(ScreenHost& h, BlockPos p, const Nbt& n) { return std::make_unique<TestForm>(h, p, n); }
std::unique_ptr<Screen> testInstanceBlock(ScreenHost& h, BlockPos p, const Nbt& n) { return std::make_unique<InstanceForm>(h, p, n); }

void openEditor(ScreenHost& h, const InteractionEvent& e, Commands& commands) {
    if (!h.open) return;
    if (e.kind == InteractionEvent::EditMinecart) {
        const auto* cart = h.game.entities.find(e.entity);
        if (!cart) return;
        Nbt data;
        data.type = Nbt::Compound;
        if (const auto* command = cart->get<std::string>(entityField("MinecartCommandBlock.DATA_ID_COMMAND_NAME"))) {
            Nbt tag;
            tag.type = Nbt::String;
            tag.text = *command;
            data.fields.emplace_back("Command", std::move(tag));
        }
        if (const auto* output = cart->get<Nbt>(entityField("MinecartCommandBlock.DATA_ID_LAST_OUTPUT")))
            data.fields.emplace_back("LastOutput", *output);
        return h.open(commandMinecart(h, e.entity, data, &commands));
    }
    const auto* block = h.game.world.blockEntity(e.pos);
    if (!block) return;
    const auto& name = h.game.blocks.type(e.state).name;
    const auto props = h.play.blockProperties(e.state);
    if (name == "minecraft:structure_block") h.open(structureBlock(h, e.pos, block->data));
    else if (name == "minecraft:test_block") h.open(testBlock(h, e.pos, block->data));
    else if (name == "minecraft:test_instance_block") h.open(testInstanceBlock(h, e.pos, block->data));
    else if (name == "minecraft:jigsaw") {
        const bool vertical = props.find("orientation=up_") != props.npos || props.find("orientation=down_") != props.npos;
        h.open(jigsawBlock(h, e.pos, block->data, vertical));
    } else {
        // 명령 블록은 서버에서 편집용 내용을 다시 보내야 입력할 수 있다.
        const int mode = name == "minecraft:chain_command_block" ? 0 : name == "minecraft:repeating_command_block" ? 1 : 2;
        h.open(commandBlock(h, e.pos, {}, mode, props.find("conditional=true") != props.npos, &commands));
    }
}

bool updateLectern(Screen&, const Packet&);
bool handle(Screen& screen, const Packet& packet) {
    using namespace packets::play_in;
    if (packet.id == TEST_INSTANCE_BLOCK_STATUS) {
        if (auto* block = dynamic_cast<InstanceForm*>(&screen)) {
            block->status(Reader(packet.body));
            return true;
        }
    } else if (packet.id == BLOCK_ENTITY_DATA) {
        if (auto* command = dynamic_cast<CommandForm*>(&screen)) return command->update(Reader(packet.body));
    } else return updateLectern(screen, packet);
    return false;
}

}  // namespace mc::edit
