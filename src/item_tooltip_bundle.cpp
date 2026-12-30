#include "item_tooltip.h"
#include "addons/addon_api.h"

#include <algorithm>
#include <numeric>

namespace mc {
namespace {

const std::string contentsKey = "minecraft:bundle_contents";
const std::string beesKey = "minecraft:bees";
const std::string sizeKey = "minecraft:max_stack_size";

int visibleCount(int size) {
    // 넘친 수를 표시하는 칸과 마지막 줄의 빈칸을 함께 남긴다.
    return size <= 12 ? size : 11-(4-size%4)%4;
}

struct Fraction {
    std::int64_t n = 0, d = 1;
    bool add(Fraction part, int count = 1) {
        if (count <= 0) return true;
        auto common = std::gcd(part.d,std::int64_t(count));
        part.d /= common;
        part.n *= count/common;
        if (part.n > INT32_MAX) return false;
        n = n*part.d + part.n*d;
        d *= part.d;
        common = std::gcd(n,d);
        n /= common;
        d /= common;
        return n <= INT32_MAX && d <= INT32_MAX;
    }
};

struct BundleImage {
    const Nbt& contents;
    int selected, shown;
    std::array<ItemStack,12> slots;
    std::vector<StyledText> description;
    std::uint32_t surplus = 0;
    int gridHeight = 0;

    BundleImage(const Nbt& data, int selection, GuiGraphics& g)
        : contents(data), selected(selection), shown(visibleCount(int(data.list.size()))) {
        if (contents.list.empty()) {
            auto hint = Component::translatable("item.minecraft.bundle.empty.description");
            description = g.font.split(flatten(hint,g.language),96);
            gridHeight = int(description.size())*Font::kLineHeight;
        } else gridHeight = (std::min(12,int(data.list.size()))+3)/4*24;
    }

    bool weight(const Nbt& contentsList, Fraction& sum) {
        int index = 0;
        for (const Nbt& tag : contentsList.list) {
            // 안쪽 꾸러미나 가려진 칸은 무게에 필요한 세 값만 읽는다.
            const auto* id = tag.type == Nbt::String ? &tag : tag.find("id");
            if (!id) return false;
            const auto& data = (id->text.find(':') == std::string::npos ? itemInfo(fullId(id->text)) : itemInfo(id->text)).components;
            auto value = [&](const std::string& key) -> const Nbt* {
                auto found = data.find(key);
                return found == data.end() ? nullptr : &found->second;
            };
            auto* nested = value(contentsKey);
            auto* bees = value(beesKey);
            auto* size = value(sizeKey);
            if (const auto* patch = tag.find("components")) for (const auto& [key,v] : patch->fields) {
                std::string_view name = key;
                bool erase = !name.empty() && name.front() == '!';
                if (erase) name.remove_prefix(1);
                if (name.substr(0,10) == "minecraft:") name.remove_prefix(10);
                auto* item = erase ? nullptr : &v;
                if (name == "bundle_contents") nested = item;
                else if (name == "bees") bees = item;
                else if (name == "max_stack_size") size = item;
            }
            int count = tag.i32("count",1);
            Fraction unit;
            if (nested) {
                if (!weight(*nested,unit) || !unit.add({1,16})) return false;
            } else unit = {1,bees && !bees->list.empty() ? 1 : size ? std::max(1,size->i32()) : 1};
            if (!sum.add(unit,count)) return false;
            if (&contentsList == &contents) {
                if (index<shown) slots[index] = itemFromNbt(tag);
                else surplus += std::uint32_t(count);
                ++index;
            }
        }
        return true;
    }

    void draw(GuiGraphics& g, int x, int y, int width) {
        Fraction total;
        if (!weight(contents,total)) return;
        const int left = x+(width-96)/2;
        for (int i=0; i<int(description.size()); ++i) g.text(description[i],left,y+i*Font::kLineHeight,0xffaaaaaa);
        const bool overflow = contents.list.size()>12;
        if (overflow) g.centeredText("+"+std::to_string(int(surplus)),left+84,y+gridHeight-14,0xffffffff);
        ItemContext ctx;
        for (int i=0; i<shown; ++i) {
            const int cell = i+int(overflow), index = shown-1-i;
            const int px = left+72-cell%4*24, py = y+gridHeight-24-cell/4*24;
            g.sprite(index == selected ? "container/bundle/slot_highlight_back" : "container/bundle/slot_background",px,py,24,24);
            ctx.seed = i+1;
            g.item(slots[index],px+4,py+4,ctx);
            g.itemDecorations(slots[index],px+4,py+4);
            if (auto draw=addons::Controls::item) draw(g,slots[index],px+4,py+4,"slot");
            if (index == selected) g.sprite("container/bundle/slot_highlight_front",px,py,24,24);
        }
        if (selected>=0 && selected<int(contents.list.size())) {
            const auto& stack = selected<shown ? slots[selected] : (slots[11] = itemFromNbt(contents.list[selected]));
            auto name = visualOrder(flatten(styledItemName(stack),g.language));
            int anchor = x+width/2-12-g.font.width(name)/2;
            auto* style = stack.component("minecraft:tooltip_style");
            if (auto edit=addons::Controls::tooltip) {
                ItemLines tip{{{std::move(name)}},-1,false,true};
                edit(g,stack,tip);
                if (!tip.rows.empty()) g.tooltip(tip.rows,anchor,y-15,style ? style->text : "");
            } else g.tooltip({{std::move(name)}},anchor,y-15,style ? style->text : "");
        }
        const int barY = y+gridHeight+4;
        bool full = total.n >= total.d;
        // 자바는 분자의 곱셈까지 32비트 정수로 한다.
        int pixels = std::clamp(int(std::uint32_t(total.n)*94u)/int(total.d),0,94);
        g.sprite(full ? "container/bundle/bundle_progressbar_full" : "container/bundle/bundle_progressbar_fill",left+1,barY,pixels,13);
        g.sprite("container/bundle/bundle_progressbar_border",left,barY,96,13);
        if (!total.n || full) {
            auto text = Component::translatable(full ? "item.minecraft.bundle.full" : "item.minecraft.bundle.empty");
            g.centeredText(text,left+48,barY+3,0xffffffff);
        }
    }
};

} // namespace

int bundleShown(const ItemStack& stack) {
    const auto* contents = stack.component(contentsKey);
    return contents ? visibleCount(int(contents->list.size())) : 0;
}

bool hasBundleTooltip(const ItemStack& stack) {
    if (stack.empty() || !stack.component(contentsKey) || !itemInfo(stack.item).components.count(contentsKey)) return false;
    if (auto* display = stack.component("minecraft:tooltip_display")) {
        if (display->i32("hide_tooltip")) return false;
        if (auto* hidden = display->find("hidden_components"))
            for (const auto& key : hidden->list) if (key.text == contentsKey || key.text == "bundle_contents") return false;
    }
    return true;
}

void showItemLines(GuiGraphics& g, const ItemStack& stack, const std::vector<StyledText>& lines, int x, int y, int gap,
                   const std::optional<GuiRect>& around, int selected, int slot, bool advanced) {
    ItemLines tip{{}, slot, advanced};
    for (const auto& text : lines) tip.rows.push_back({text});
    if (auto edit = addons::Controls::tooltip) edit(g, stack, tip);
    if (tip.rows.empty()) return;
    std::optional<BundleImage> bundle;
    if (hasBundleTooltip(stack)) {
        bundle.emplace(*stack.component(contentsKey),selected,g);
        GuiGraphics::TooltipLine image;
        image.width = 96;
        image.height = bundle->gridHeight+21;
        image.image = [&](GuiGraphics& graphics, int px, int py, int w, int) { bundle->draw(graphics,px,py,w); };
        tip.rows.insert(tip.rows.begin()+std::min(std::max(gap,1),int(tip.rows.size())),std::move(image));
    }
    const auto* style = stack.component("minecraft:tooltip_style");
    g.nextStratum();
    g.tooltip(tip.rows,x,y,style ? style->text : "",std::min(gap,int(tip.rows.size())),around);
}

void drawItemTooltip(GuiGraphics& g, const ItemStack& stack, int x, int y, bool advanced, const Registries* reg, int selected, int slot) {
    if (stack.empty()) return;
    auto lines = itemTooltip(stack,advanced,reg);
    if (addons::Controls::tooltip) {
        std::vector<StyledText> text;
        for (const auto& line : lines) text.push_back(visualOrder(flatten(line,g.language)));
        return showItemLines(g, stack, text, x, y, 1, {}, selected, slot, advanced);
    }
    auto* style = stack.component("minecraft:tooltip_style");
    if (!hasBundleTooltip(stack)) {
        std::vector<StyledText> text;
        text.reserve(lines.size());
        for (const auto& line : lines) text.push_back(visualOrder(flatten(line,g.language)));
        g.deferTooltip(std::move(text),x,y,style ? style->text : "",true);
        return;
    }
    // 빈 꾸러미의 설명을 줄바꿈하기 전에 이름부터 구워야 글꼴 아틀라스 좌표가 맞는다.
    std::vector<GuiGraphics::TooltipLine> parts;
    parts.reserve(lines.size()+1);
    if (!lines.empty()) {
        parts.push_back({visualOrder(flatten(lines.front(),g.language))});
        parts.front().width = g.font.width(parts.front().text);
    }
    BundleImage bundle(*stack.component(contentsKey),selected,g);
    GuiGraphics::TooltipLine image;
    image.width = 96;
    image.height = bundle.gridHeight+21;
    image.image = [&bundle](GuiGraphics& graphics, int px, int py, int w, int) { bundle.draw(graphics,px,py,w); };
    parts.push_back(std::move(image));
    for (size_t i=1; i<lines.size(); ++i) parts.push_back({visualOrder(flatten(lines[i],g.language))});
    // GUI의 지연 목록은 글줄만 받는다. 그림이 든 툴팁은 호출자가 맨 마지막에 그린다.
    g.nextStratum();
    g.tooltip(parts,x,y,style ? style->text : "",true);
}

#if MC >= 260400
ItemTip itemTip(GuiGraphics& g, const ItemStack& stack, const std::vector<Component>& lines) {
    ItemTip out;
    if (lines.empty()) return out;
    const auto* display = stack.component("minecraft:tooltip_display");
    if (display && !display->i32("split_lines",1)) {
        for (const auto& line : lines) out.lines.push_back(visualOrder(flatten(line,g.language)));
        out.title = 1;
        return out;
    }
    out.lines = g.font.split(flatten(lines.front(),g.language),170);
    out.title = int(out.lines.size());
    Component rest;  // CommonComponents.joinLines
    for (size_t i=1; i<lines.size(); ++i) {
        if (i>1) rest.extra.push_back(Component::literal("\n"));
        rest.extra.push_back(lines[i]);
    }
    for (auto& line : g.font.split(flatten(rest,g.language),170)) out.lines.push_back(std::move(line));
    return out;
}

void drawItemTip(GuiGraphics& g, const ItemStack& stack, const ItemTip& tip, int x, int y, const std::optional<GuiRect>& around, int selected, int slot) {
    if (addons::Controls::tooltip) return showItemLines(g, stack, tip.lines, x, y, tip.title, around, selected, slot);
    const auto* style = stack.component("minecraft:tooltip_style");
    if (!hasBundleTooltip(stack)) return g.deferTooltip(tip.lines,x,y,style ? style->text : "",tip.title,around.has_value(),around);
    std::vector<GuiGraphics::TooltipLine> parts;
    for (const auto& line : tip.lines) parts.push_back({line});
    BundleImage bundle(*stack.component(contentsKey),selected,g);
    GuiGraphics::TooltipLine image;
    image.width = 96;
    image.height = bundle.gridHeight+21;
    image.image = [&bundle](GuiGraphics& graphics, int px, int py, int w, int) { bundle.draw(graphics,px,py,w); };
    parts.insert(parts.begin() + std::min(std::max(tip.title,1),int(parts.size())),std::move(image));
    g.nextStratum();
    g.tooltip(parts,x,y,style ? style->text : "",tip.title,around);
}
#endif

} // namespace mc
