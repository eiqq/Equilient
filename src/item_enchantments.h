#pragma once
#include "item_stack.h"
#include "registries.h"

namespace mc {
float levelValue(const Nbt& formula, int level, int depth = 0);
float enchantmentValue(const Registries& reg, const ItemStack& stack, const char* effect, float value = 0);
int crossbowChargeDuration(const Registries& reg, const ItemStack& stack);
} // namespace mc
