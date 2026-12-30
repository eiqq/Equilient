#pragma once
#include "gui.h"
#include "item_codec.h"
#include "item_enchantments.h"

namespace mc {
struct ItemLines {
    std::vector<GuiGraphics::TooltipLine> rows;
    int slot = -1;
    bool advanced = false, nested = false;
};
void showItemLines(GuiGraphics&, const ItemStack&, const std::vector<StyledText>&, int x, int y, int gap,
                   const std::optional<GuiRect>& around = {}, int selected = -1, int slot = -1, bool advanced = false);
std::optional<Component> givenItemName(const ItemStack&);  // ItemStack.getCustomName: 붙인 이름이나 쓰인 책의 제목. 없으면 비었다
Component plainItemName(const ItemStack&);                 // getItemName: 아이템 본래의 이름
Component itemName(const ItemStack&);                      // getHoverName: 앞의 것, 없으면 뒤의 것
Component styledItemName(const ItemStack&);
struct ItemTooltipContext {
    double attackDamage = 1, attackSpeed = 4;
    float tickRate = 20;
    bool peaceful = false, gameMaster = false;
    std::function<std::optional<std::pair<int,bool>>(int)> mapInfo;
    std::vector<std::string> enchantmentOrder;
};
ItemTooltipContext& itemTooltipContext(const Registries&);
void forgetItemTooltips(const Registries&);  // 그 접속이 끝났다
int bundleShown(const ItemStack&);
bool hasBundleTooltip(const ItemStack&);
std::vector<Component> itemTooltip(const ItemStack&, bool advanced = false, const Registries* reg = nullptr, bool creative = false);
void drawItemTooltip(GuiGraphics&, const ItemStack&, int x, int y, bool advanced = false, const Registries* reg = nullptr, int selected = -1, int slot = -1);
#if MC >= 260400
// 칸과 단추에 걸린 아이템의 설명 (Tooltip.createForItem): 이름과 나머지를 170 에서 줄바꿈한다 (tooltip_display 의 split_lines 가 꺼져 있으면 그대로)
struct ItemTip { std::vector<StyledText> lines; int title = 0; };  // title: 이름이 차지한 앞의 줄 수
ItemTip itemTip(GuiGraphics&, const ItemStack&, const std::vector<Component>& lines);
void drawItemTip(GuiGraphics&, const ItemStack&, const ItemTip&, int x, int y, const std::optional<GuiRect>& around = {}, int selected = -1, int slot = -1);  // around: 키보드로 고른 위젯의 곁에
#endif

} // namespace mc
