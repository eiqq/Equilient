// dev/tools/oracle.sh Hud src/hud_data.cpp
#include "hud.h"
namespace mc {
HudInput::Effect HudInput::effect(const std::string& id, int duration, bool ambient, bool showIcon) {
    if (id == "minecraft:speed") return {id, duration, 3402751, true, ambient, showIcon};
    if (id == "minecraft:slowness") return {id, duration, 9154528, false, ambient, showIcon};
    if (id == "minecraft:haste") return {id, duration, 14270531, true, ambient, showIcon};
    if (id == "minecraft:mining_fatigue") return {id, duration, 4866583, false, ambient, showIcon};
    if (id == "minecraft:strength") return {id, duration, 16762624, true, ambient, showIcon};
    if (id == "minecraft:instant_health") return {id, duration, 16262179, true, ambient, showIcon};
    if (id == "minecraft:instant_damage") return {id, duration, 11101546, false, ambient, showIcon};
    if (id == "minecraft:jump_boost") return {id, duration, 16646020, true, ambient, showIcon};
    if (id == "minecraft:nausea") return {id, duration, 5578058, false, ambient, showIcon};
    if (id == "minecraft:regeneration") return {id, duration, 13458603, true, ambient, showIcon};
    if (id == "minecraft:resistance") return {id, duration, 9520880, true, ambient, showIcon};
    if (id == "minecraft:fire_resistance") return {id, duration, 16750848, true, ambient, showIcon};
    if (id == "minecraft:water_breathing") return {id, duration, 10017472, true, ambient, showIcon};
    if (id == "minecraft:invisibility") return {id, duration, 16185078, true, ambient, showIcon};
    if (id == "minecraft:blindness") return {id, duration, 2039587, false, ambient, showIcon};
    if (id == "minecraft:night_vision") return {id, duration, 12779366, true, ambient, showIcon};
    if (id == "minecraft:hunger") return {id, duration, 5797459, false, ambient, showIcon};
    if (id == "minecraft:weakness") return {id, duration, 4738376, false, ambient, showIcon};
    if (id == "minecraft:poison") return {id, duration, 8889187, false, ambient, showIcon};
    if (id == "minecraft:wither") return {id, duration, 7561558, false, ambient, showIcon};
    if (id == "minecraft:health_boost") return {id, duration, 16284963, true, ambient, showIcon};
    if (id == "minecraft:absorption") return {id, duration, 2445989, true, ambient, showIcon};
    if (id == "minecraft:saturation") return {id, duration, 16262179, true, ambient, showIcon};
    if (id == "minecraft:glowing") return {id, duration, 9740385, false, ambient, showIcon};
    if (id == "minecraft:levitation") return {id, duration, 13565951, false, ambient, showIcon};
    if (id == "minecraft:luck") return {id, duration, 5882118, true, ambient, showIcon};
    if (id == "minecraft:unluck") return {id, duration, 12624973, false, ambient, showIcon};
    if (id == "minecraft:slow_falling") return {id, duration, 15978425, true, ambient, showIcon};
    if (id == "minecraft:conduit_power") return {id, duration, 1950417, true, ambient, showIcon};
    if (id == "minecraft:dolphins_grace") return {id, duration, 8954814, true, ambient, showIcon};
    if (id == "minecraft:bad_omen") return {id, duration, 745784, false, ambient, showIcon};
    if (id == "minecraft:hero_of_the_village") return {id, duration, 4521796, true, ambient, showIcon};
    if (id == "minecraft:darkness") return {id, duration, 2696993, false, ambient, showIcon};
    if (id == "minecraft:trial_omen") return {id, duration, 1484454, false, ambient, showIcon};
    if (id == "minecraft:raid_omen") return {id, duration, 14565464, false, ambient, showIcon};
    if (id == "minecraft:wind_charged") return {id, duration, 12438015, false, ambient, showIcon};
    if (id == "minecraft:weaving") return {id, duration, 7891290, false, ambient, showIcon};
    if (id == "minecraft:oozing") return {id, duration, 10092451, false, ambient, showIcon};
    if (id == "minecraft:infested") return {id, duration, 9214860, false, ambient, showIcon};
    if (id == "minecraft:breath_of_the_nautilus") return {id, duration, 65518, true, ambient, showIcon};
#if MC >= 260400
    if (id == "minecraft:freezing") return {id, duration, 10415854, false, ambient, showIcon};
#endif
    return {id, duration, 0, false, ambient, showIcon};
}
}  // namespace mc
