#pragma once
#include "gui.h"
#include "item_codec.h"
#include "item_enchantments.h"

namespace mc {
Component itemName(const ItemStack&);
Component styledItemName(const ItemStack&);
struct ItemTooltipContext {
    double attackDamage = 1, attackSpeed = 4;
    float tickRate = 20;
    bool peaceful = false, gameMaster = false;
    std::function<std::optional<std::pair<int,bool>>(int)> mapInfo;
    std::vector<std::string> enchantmentOrder;
};
ItemTooltipContext& itemTooltipContext(const Registries&);
int bundleShown(const ItemStack&);
bool hasBundleTooltip(const ItemStack&);
std::vector<Component> itemTooltip(const ItemStack&, bool advanced = false, const Registries* reg = nullptr, bool creative = false);
void drawItemTooltip(GuiGraphics&, const ItemStack&, int x, int y, bool advanced = false, const Registries* reg = nullptr, int selected = -1);

} // namespace mc
