#include "item_enchantments.h"
#include "matrix.h"

namespace mc {
namespace {
const Nbt& field(const Nbt& n, std::string_view key) {
    static const Nbt missing;
    const auto* p = n.find(key);
    return p ? *p : missing;
}
} // namespace

float levelValue(const Nbt& formula,int level,int depth) {
    if (formula.isNumber()) return float(formula.number());
    if (depth>=64) return 0;
    auto sub=[&](const char* name){return levelValue(field(formula,name),level,depth+1);};
    const auto type=splitId(formula.string("type")).second;
    if (type=="linear") return sub("base")+sub("per_level_above_first")*float(level-1);
    if (type=="levels_squared") return float(level)*float(level)+sub("added");
    if (type=="clamped") return std::min(sub("max"),std::max(sub("min"),sub("value")));
    if (type=="fraction") {
        float d=sub("denominator");
        return d==0 ? 0.f : sub("numerator")/d;
    }
    if (type=="exponent") return float(std::pow(double(sub("base")),double(sub("power"))));
    if (type=="lookup") {
        const auto& values=field(formula,"values").list;
        return level>0 && level<=int(values.size()) ? float(values[level-1].number()) : sub("fallback");
    }
    return 0;
}

float enchantmentValue(const Registries& reg, const ItemStack& stack, const char* effect, float value) {
    const auto* all=stack.component("minecraft:enchantments");
    if (!all) return value;
    for (const auto& [name,level]:all->fields) {
        const Nbt* info=reg.value("minecraft:enchantment",reg.id("minecraft:enchantment",name));
        const Nbt* effects=info?info->find("effects"):nullptr;
        const Nbt* list=effects?effects->find(effect):nullptr;
        if (!list) continue;
        const std::size_t count=list->type==Nbt::Compound?1:list->list.size();  // 효과 하나를 그대로 적은 것도 있다
        for (std::size_t i=0;i<count;i++) {
            const Nbt& what=list->type==Nbt::Compound?*list:field(list->list[i],"effect");
            const float by=levelValue(field(what,what.find("factor")?"factor":"value"),level.i32());
            const auto type=splitId(what.string("type")).second;
            if (type=="add") value+=by;
            else if (type=="multiply") value*=by;
            else if (type=="set") value=by;
        }
    }
    return value;
}

int crossbowChargeDuration(const Registries& reg, const ItemStack& stack) {
    const float seconds = enchantmentValue(reg, stack, "minecraft:crossbow_charge_time", 1.25f);
    return mth::floor(std::max(0.0f, seconds) * 20);
}
} // namespace mc
