#include "gui.h"
#include "item_codec.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace mc {

void GuiGraphics::fill(int x0, int y0, int x1, int y1, Color color, std::string pipeline) {
    // 채우기와 그라데이션의 첫 꼭짓점이 다르다.
    if (x0 < x1) std::swap(x0, x1);
    if (y0 < y1) std::swap(y0, y1);
    rect({x0, y0, x1 - x0, y1 - y0}, color, color, std::move(pipeline));
}
void GuiGraphics::fillGradient(int x0, int y0, int x1, int y1, Color top, Color bottom, std::string pipeline) {
    rect({x0, y0, x1 - x0, y1 - y0}, top, bottom, std::move(pipeline));
}
void GuiGraphics::outline(int x, int y, int w, int h, Color color, const std::string& pipeline) {
    fill(x, y, x + w, y + 1, color, pipeline);
    fill(x, y + h - 1, x + w, y + h, color, pipeline);
    fill(x, y + 1, x + 1, y + h - 1, color, pipeline);
    fill(x + w - 1, y + 1, x + w, y + h - 1, color, pipeline);
}
void GuiGraphics::horizontalLine(int x0, int x1, int y, Color color) {
    fill(std::min(x0, x1), y, std::max(x0, x1) + 1, y + 1, color);
}
void GuiGraphics::verticalLine(int x, int y0, int y1, Color color) {
    fill(x, std::min(y0, y1) + 1, x + 1, std::max(y0, y1), color);
}
void GuiGraphics::blit(std::string texture, int x0, int y0, int x1, int y1, float u0, float u1, float v0, float v1, Color color, std::string pipeline) {
    rect({x0, y0, x1 - x0, y1 - y0}, color, color, std::move(pipeline), fullId(texture), u0, u1, v0, v1);
}
void GuiGraphics::atlasSprite(const Sprite& s, int x, int y, int w, int h, Color color, std::string pipeline) {
    if (w && h) blit(s.atlas, x, y, x + w, y + h, s.u0, s.u1, s.v0, s.v1, color, std::move(pipeline));
}

void GuiGraphics::text(const Component& value, int x, int y, Color color, bool shadow) {
    text(visualOrder(flatten(value, language)), x, y, color, shadow);
}
void GuiGraphics::text(const std::string& value, int x, int y, Color color, bool shadow) {
    text(visualOrder({{{}, utf16(value)}}, true), x, y, color, shadow);
}
void GuiGraphics::centeredText(const StyledText& value, int x, int y, Color color, bool shadow) {
    text(value, x - font.width(value) / 2, y, color, shadow);
}
void GuiGraphics::centeredText(const Component& value, int x, int y, Color color, bool shadow) {
    centeredText(visualOrder(flatten(value, language)), x, y, color, shadow);
}
void GuiGraphics::centeredText(const std::string& value, int x, int y, Color color, bool shadow) {
    centeredText(visualOrder({{{}, utf16(value)}}, true), x, y, color, shadow);
}
int GuiGraphics::wrappedText(const Component& value, int x, int y, int w, Color color, bool shadow) {
    for (const auto& line : font.split(flatten(value, language), w)) {
        text(line, x, y, color, shadow);
        y += Font::kLineHeight;
    }
    return y;
}

void GuiGraphics::tooltip(const std::vector<TooltipLine>& lines, int x, int y, const std::string& style, int gap, const std::optional<GuiRect>& around) {
    if (lines.empty()) return;
    int w = 0, h = gap > 0 && gap < int(lines.size()) ? 0 : -2;
    for (const auto& line : lines) {
        w = std::max({w, line.width, font.width(line.text)});
        h += line.height;
    }
    if (around) {
        x = around->x + 3, y = around->bottom() + 4;
        if (y + h + 3 > height()) y = around->y - h - 4;
        if (x + w > width()) x = std::max(around->right() - w - 3, 4);
    } else {
        x += 12;
        if (x + w > width()) x = std::max(x - 24 - w, 4);
        y = std::min(y - 12, height() - h - 3);
    }
    std::string prefix = "tooltip/";
    if (!style.empty()) {
        const auto id = splitId(style);
        prefix = id.first + ":tooltip/" + id.second + "_";
    }
    push();
    for (auto suffix : {"background", "frame"}) sprite(prefix + suffix, x - 12, y - 12, w + 24, h + 24);
    for (bool images : {false, true}) {
        int top = y;
        for (const auto& line : lines) {
            if (images) {
                if (line.image) line.image(*this, x, top, w, h);
            } else text(line.text, x, top, 0xffffffff);
            top += line.height + (gap && &line == &lines[std::size_t(gap) - 1] ? 2 : 0);
        }
    }
    pop();
}

namespace {

struct Weight {
    std::int64_t n = 0, d = 1;
    bool add(Weight w, int count) {
        if (count <= 0) return true;
        if (w.n > INT32_MAX / count) return false;
        n = n * w.d + w.n * count * d;
        d *= w.d;
        const auto g = std::gcd(n, d);
        n /= g, d /= g;
        return n <= INT32_MAX && d <= INT32_MAX;
    }
};

Weight weight(const Nbt& contents) {
    Weight sum;
    for (const auto& tag : contents.list) {
        const auto item = itemFromNbt(tag);
        Weight unit{1, 1};
        const auto* bees = item.component("minecraft:bees");
        if (const auto* nested = item.component("minecraft:bundle_contents")) {
            unit = weight(*nested);
            if (!unit.add({1, 16}, 1)) return {1, 1};
        } else if (!bees || bees->list.empty()) {
            if (const auto* size = item.component("minecraft:max_stack_size")) unit.d = std::max(1, size->i32());
        }
        if (!sum.add(unit, item.count)) return {1, 1};
    }
    return sum;
}

}  // namespace

void GuiGraphics::itemDecorations(const ItemStack& stack, int x, int y, float cooldown, std::optional<std::string> count) {
    if (stack.empty()) return;
    auto bar = [&](int w, Color color) {
        fill(x + 2, y + 13, x + 15, y + 15, 0xff000000);
        fill(x + 2, y + 13, x + 2 + w, y + 14, color);
    };
    const auto* maximum = stack.component("minecraft:max_damage");
    const auto* damage = stack.component("minecraft:damage");
    const auto* bundle = stack.component("minecraft:bundle_contents");
    if (bundle && stack.item.size() >= 6 && stack.item.compare(stack.item.size() - 6, 6, "bundle") == 0) {
        const auto f = weight(*bundle);
        if (f.n > 0) bar(std::min(1 + int(f.n * 12 / f.d), 13), f.n >= f.d ? 0xffff5454 : 0xff7087ff);
    } else if (damage && maximum && damage->i32() > 0 && maximum->i32() > 0 && !stack.component("minecraft:unbreakable")) {
        const float max = float(maximum->i32()), lost = std::min(max, float(damage->i32()));
        const float hue = (max - lost) / max / 3 * 6;
        const Color red = hue < 1 ? 255 : Color((1 - (hue - 1)) * 255);
        const Color green = hue < 1 ? Color((1 - (1 - hue)) * 255) : 255;
        bar(std::clamp(int(std::round(13 - lost * 13 / max)), 0, 13), 0xff000000 | (red << 16) | (green << 8));
    }
    if (cooldown > 0) {
        const int top = y + int(std::floor(16 * (1 - cooldown)));
        fill(x, top, x + 16, top + int(std::ceil(16 * cooldown)), 0x7fffffff);
    }
    if (stack.count != 1 || count) {
        const auto value = visualOrder({{{}, utf16(count.value_or(std::to_string(stack.count)))}});
        text(value, x + 17 - font.width(value), y + 9, 0xffffffff);
    }
}

}  // namespace mc
