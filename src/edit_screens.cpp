#include "edit_screens.h"
#include "widgets.h"
#include "gen/packet_ids.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>

namespace mc::edit {
namespace {

std::uint32_t signColor(const Nbt& side) {
    // 블록 엔티티 렌더러와 같은 염료 표를 쓴다.
    static const auto dyes = [] {
        std::vector<std::pair<std::string, std::uint32_t>> table;
        std::ifstream in("data/block_entity_render.tsv");
        std::string tag, id;
        int index, argb;
        while (in >> tag && tag == "dye" && in >> id >> index >> argb) table.emplace_back(id, std::uint32_t(argb));
        return table;
    }();
    const std::string dye = side.string("color", "black");
    for (const auto& entry : dyes) if (entry.first == dye) {
        if (side.i32("has_glowing_text")) return entry.second;
        std::uint32_t rgb = 0xff000000;
        for (int shift : {0, 8, 16}) rgb |= std::uint32_t(float(entry.second >> shift & 255) * 0.4f) << shift;
        return rgb;
    }
    return 0xff000000;
}

bool tooFar(const Entity& player, BlockPos at) {  // SignBlockEntity.playerIsTooFarAwayToEdit
    const auto eye = eyePosition(player);
    const double reach = std::clamp(player.attribute("minecraft:block_interaction_range", 4.5), 0.0, 64.0) + 4;
    const int p[] = {at.x, at.y, at.z};
    double distance = 0;
    for (int i = 0; i < 3; ++i) {
        const double d = eye[i] - std::clamp(eye[i], double(p[i]), double(p[i]) + 1);
        distance += d * d;
    }
    return distance >= reach * reach;
}

#if MC >= 260400
class SignLine final : public EditBox {  // AbstractSignEditScreen.SignLineEditBox
public:
    using EditBox::EditBox;
    void setFocused(bool on) override {
        EditBox::setFocused(on);
        if (on) edit();
        else moveCursorTo(length());
    }
    void insertText(const std::string& text) override {  // ChatFormatting.stripFormatting
        std::u16string from = utf16(text), out;
        for (std::size_t i = 0; i < from.size(); ++i) {
            const auto code = i + 1 < from.size() ? from[i + 1] | 32 : 0;
            if (from[i] == 167 && ((code >= '0' && code <= '9') || (code >= 'a' && code <= 'f') || (code >= 'k' && code <= 'o') || code == 'r')) ++i;
            else out.push_back(from[i]);
        }
        EditBox::insertText(widgets::utf8(out));
    }
};

class SignEditor final : public WidgetScreen {
    addons::Panel panel() const override { return {"sign"}; }
    bool inGameUi() const override { return true; }
    bool inputCaptured() const override { return true; }
    Sign data;
    std::array<SignLine*, 4> lines{};
    Component title;
    bool sent = false;
    int originalType = -1;
public:
    SignEditor(ScreenHost& h, Sign initial) : WidgetScreen(h), data(std::move(initial)), title(Component::translatable(data.hanging ? "hanging_sign.edit" : "sign.edit")) {
        if (const auto* be = host.game.world.blockEntity(data.pos)) originalType = be->type;
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        const int step = data.hanging ? 9 : 10, most = data.hanging ? 60 : 90;  // SignBlockEntity.getMaxTextLineWidth
        if (children.empty()) {
            for (int i = 0; i < 4; ++i) {
                auto& line = add<SignLine>(GuiRect{});
                lines[i] = &line;
                line.bordered = line.textShadow = false;
                line.centered = true;
                line.color = line.disabledColor = data.color;
                line.setMaxLength(384);
                line.setValue(data.lines[i]);
                line.maxPixels = most;
                line.responder = [this, i](const std::string& value) {
                    data.lines[i] = value;
                    if (data.changed) data.changed(i, value);
                };
            }
            add<Button>(GuiRect{}, Component::translatable("gui.done"), [this] { close(); });
        }
        std::array<int, 4> wide{};
        for (int i = 0; i < 4; ++i) wide[i] = std::min(std::max(host.font->width(visualOrder({{{}, utf16(data.lines[i])}})), most), std::max(most, w));
        const int content = *std::max_element(wide.begin(), wide.end()), top = h / 2 - 2 * step - (data.hanging ? 22 : 26);
        for (int i = 0; i < 4; ++i) lines[i]->box = {(w - content) / 2 + (content - wide[i]) / 2, top + i * step, wide[i], step};
        children.back()->box = {(w - 150) / 2, h - 26, 150, 20};
        if (!focused()) setFocus(lines[0]);
    }
    void tick() override {
        const auto* player = host.game.entities.find(host.game.playerId);
        const auto* be = host.game.world.blockEntity(data.pos);
        if (!player || (originalType >= 0 && (!be || be->type != originalType)) || tooFar(*player, data.pos)) close();
    }
    void closed() override {
        if (sent || !host.send) return;
        sent = true;
        Writer out;
        out.i64(World::packed(data.pos));
        for (const auto& s : data.lines) out.utf(s);
        host.send(packets::play_out::SIGN_UPDATE, out.varint(data.front ? 1 : 0));
    }
    bool key(const KeyPress& e) override {
        if (e.key == 40 || e.key == 88) for (int i = 0; i < 4; ++i) if (lines[i]->focused) {
            auto* next = lines[(i + 1) % 4];
            setFocus(next);
            next->moveCursorTo(next->length());
            return true;
        }
        return WidgetScreen::key(e);
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        g.nextStratum();
        host.transparentBackground(g);
        g.push();
        g.translate(float(width) / 2, float(height) / 2);
        const float scale = data.hanging ? 4.5f : 3.9f;
        const int wood = data.wall ? 12 : 26;
        g.scale(scale, scale);
        if (data.hanging) g.blit("minecraft:textures/gui/hanging_signs/" + data.wood + ".png", -8, -16, 8, 0, 0, 1, 0, 1);
        else g.blit("minecraft:textures/gui/signs/" + data.wood + ".png", -12, -13, 12, wood - 13, 0, 1, 0, float(wood) / 26);
        g.pop();
        g.nextStratum();
        g.text(title, (width - widgets::width(host, title)) / 2, 12, 0xffffffff);
        WidgetScreen::draw(g, x, y, partial);
    }
};
#else
class SignLine : public EditBox {
    void reveal(int) override {}  // 표지판은 글칸을 가로로 움직이지 않는다.
public:
    explicit SignLine(ScreenHost& h) : EditBox(h, {}) {
        setMaxLength(384);
        setFocused(true);
    }
    void setCaret(GuiRect area) { caret = area; }
    bool key(const KeyPress& e) override {
        if (e.code == 'v' && e.mods.control() && !e.mods.alt() && !e.mods.shift()) {
            if (!host.clipboard) return true;
            auto paste = utf16(host.clipboard());
            paste.erase(std::remove(paste.begin(), paste.end(), u'\r'), paste.end());
            std::size_t count = 0;
            for (std::size_t i = 0; i < paste.size(); ++i) {
                if (paste[i] == 167 && i + 1 < paste.size()) {
                    const auto code = paste[i + 1] | 32;
                    if ((code >= '0' && code <= '9') || (code >= 'a' && code <= 'f') ||
                        (code >= 'k' && code <= 'o') || code == 'r') { ++i; continue; }
                }
                paste[count++] = paste[i];
            }
            const int start = std::min(pos, mark);
            auto next = chars;
            next.replace(start, std::size_t(std::abs(pos - mark)), paste, 0, count);
            moveCursorTo(start);
            if (int(next.size()) <= limit && (!filter || filter(widgets::utf8(next)))) {
                setValue(widgets::utf8(next));
                moveCursorTo(start + int(count));
            }
            return true;
        }
        return EditBox::key(e) && e.code != 127;
    }
};

class SignEditor final : public WidgetScreen {
    addons::Panel panel() const override { return {"sign"}; }
    bool inGameUi() const override { return true; }
    Sign data;
    SignLine input;
    std::array<StyledText, 4> rendered;
    std::array<int, 4> widths{};
    Component title;
    std::string texture;
    int line = 0;
    int cursor = -1, anchor = -1, cursorX = 0, anchorX = 0;
    std::int64_t blinkStart = 0;
    bool sent = false;
    int originalType = -1;

    void update(int i) {
        rendered[i] = visualOrder({{{}, utf16(data.lines[i])}});
        widths[i] = host.font->width(rendered[i]);
        if (i == line) cursor = anchor = -1;
    }
    void selectLine(int i) {
        line = i & 3;
        cursor = anchor = -1;
        input.responder = {};
        input.filter = {};
        input.setValue(data.lines[line]);
        input.moveCursorTo(input.length());
        input.filter = [this](const std::string& value) {
            return host.font->width(visualOrder({{{}, utf16(value)}})) <= (data.hanging ? 60 : 90);
        };
        input.responder = [this](const std::string& value) {
            if (value == data.lines[line]) return;
            data.lines[line] = value;
            update(line);
            if (data.changed) data.changed(line, value);
        };
    }
    void board(GuiGraphics& g) {
        if (data.picture) data.picture(g);
        else if (data.hanging) {
            g.translate(0, -13);
            g.scale(4.5f, 4.5f);
            g.blit(texture, -8, -8, 8, 8, 0, 1, 0, 1);
        } else {
            g.translate(0, 27);
            g.scale(3.9f, 3.9f);
            const int h = data.wall ? 12 : 26;
            g.blit(texture, -12, -13, 12, h - 13, 0, 1, 0, float(h) / 26);
        }
    }

public:
    SignEditor(ScreenHost& h, Sign initial) : WidgetScreen(h), data(std::move(initial)), input(h),
        title(Component::translatable(data.hanging ? "hanging_sign.edit" : "sign.edit")),
        texture(std::string(data.hanging ? "minecraft:textures/gui/hanging_signs/" : "minecraft:textures/gui/signs/") + data.wood + ".png") {
        if (const auto* be = host.game.world.blockEntity(data.pos)) originalType = be->type;
        selectLine(0);
    }

    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        blinkStart = host.millis ? host.millis() : 0;
        add<Button>({w / 2 - 100, h / 4 + 144, 200, 20}, Component::translatable("gui.done"), [this] { close(); });
        for (int i = 0; i < 4; ++i) update(i);
    }
    void tick() override {
        const auto* player = host.game.entities.find(host.game.playerId);
        const auto* be = host.game.world.blockEntity(data.pos);
        if (!player || (originalType >= 0 && (!be || be->type != originalType)) || tooFar(*player, data.pos)) close();
    }
    void closed() override {
        if (!sent && host.send) {
            sent = true;
            Writer out;
            out.i64(World::packed(data.pos));
            for (const auto& s : data.lines) out.utf(s);
            host.send(packets::play_out::SIGN_UPDATE, out.varint(data.front ? 1 : 0));
        }
    }
    bool key(const KeyPress& e) override {
        if (e.key == 82 || e.key == 81 || e.key == 40 || e.key == 88) {
            selectLine(line + (e.key == 82 ? -1 : 1));
            return true;
        }
        return input.key(e) || WidgetScreen::key(e);
    }
    bool typed(std::uint32_t cp) override { input.typed(cp); return true; }
    void preedit(const std::optional<Preedit>& e) override { input.preedit(e); }
    std::optional<GuiRect> textArea() const override { return input.textArea(); }

    void draw(GuiGraphics& g, int x, int y, float partial) override {
        g.nextStratum();
        host.transparentBackground(g);
        g.nextStratum();
        drawWidgets(g, x, y, partial);
        g.centeredText(title, width / 2, 40, 0xffffffff);
        const int step = data.hanging ? 9 : 10;
        const float center = float(width) * .5f, top = data.hanging ? 125.f : 90.f, scale = data.hanging ? 1.f : .9765628f;
        g.push();
        g.translate(center, top);
        g.push();
        board(g);
        g.pop();
        g.scale(scale, scale);
        const bool blink = !host.millis || (host.millis() - blinkStart) / 300 % 2 == 0;
        const auto caretX = [&](int index) {
            if (index >= input.length()) return widths[line] - widths[line] / 2;
            return host.font->width(visualOrder({{{}, utf16(input.value()).substr(0, index)}})) - widths[line] / 2;
        };
        if (cursor != input.cursor()) cursorX = caretX(cursor = input.cursor());
        if (anchor != input.anchor()) {
            anchor = input.anchor();
            anchorX = anchor == cursor ? cursorX : caretX(anchor);
        }
        const int cx = cursorX, cy = (line - 2) * step;
        for (int i = 0; i < 4; ++i) {
            g.text(rendered[i], -widths[i] / 2, (i - 2) * step, data.color, false);
            if (i == line && blink && input.cursor() == input.length()) g.text("_", cx, cy, data.color, false);
        }
        if (blink && input.cursor() < input.length()) g.fill(cx, cy - 1, cx + 1, cy + step, data.color | 0xff000000);
        if (input.cursor() != input.anchor()) {
            widgets::highlight(g, std::min(cx, anchorX), cy, std::max(cx, anchorX), cy + step);
        }
        g.pop();
        input.setCaret({int(float(cx) * scale + center), int(float(cy) * scale + top), 1, step});
        input.drawPreedit(g);
    }
};
#endif

}  // namespace

std::unique_ptr<Screen> sign(ScreenHost& h, Sign data) { return std::make_unique<SignEditor>(h, std::move(data)); }

std::unique_ptr<Screen> sign(ScreenHost& h, BlockPos pos, bool front, bool filtered) {
    Sign data;
    data.pos = pos;
    data.front = front;
    const auto& world = h.game.world;
    const auto& name = h.game.blocks.type(world.block(pos.x, pos.y, pos.z)).name;
    const auto suffix = name.rfind("_sign");
    const auto* be = world.blockEntity(pos);
    if (!be || suffix == std::string::npos || suffix + 5 != name.size()) return {};
    data.wood = name.substr(name.find(':') + 1, suffix - name.find(':') - 1);
    const auto removeSuffix = [&](const std::string& end) {
        if (data.wood.size() < end.size() || data.wood.compare(data.wood.size() - end.size(), end.size(), end)) return false;
        data.wood.resize(data.wood.size() - end.size());
        return true;
    };
    data.hanging = removeSuffix("_hanging");
    data.wall = removeSuffix("_wall");
    if (const auto* side = be->data.find(front ? "front_text" : "back_text")) {
        data.color = signColor(*side);
        const auto* lines = filtered ? side->find("filtered_messages") : nullptr;
        if (!lines || lines->list.size() != 4) lines = side->find("messages");
        if (lines && lines->list.size() == 4) for (int i = 0; i < 4; ++i) {
            const auto& raw = lines->list[i];
            const auto& tag = raw.fields.size() == 1 && raw.fields[0].first.empty() ? raw.fields[0].second : raw;
            for (const auto& part : flatten(Component::fromNbt(tag), *h.language)) data.lines[i] += widgets::utf8(part.text);
        }
    }
    return sign(h, std::move(data));
}

}  // namespace mc::edit
