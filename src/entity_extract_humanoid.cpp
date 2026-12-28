#include "entity_extract.h"
#include "item_enchantments.h"
#include "entity_motion.h"
#include "model_drawer.h"
#include "world.h"

#include <algorithm>

namespace mc::motion {
bool brushTarget(const Entity&, const MotionContext&);
float standingEyeHeight(const Entity&);
int bedDirection(const Blocks*, int);
}

namespace mc::entity {
namespace {
const Int3* sleepingPos(const Entity& e) {
    static const int key = entityField("LivingEntity.SLEEPING_POS_ID");
    return e.get<Int3>(key);
}

void illusions(EntityView& v, const Entity& e) {
    if (!v.tickCount) v.visualRandom = e.random;
    if (e.age == v.tickCount) return;
    auto& random = v.visualRandom;
    // 소리 확률과 구름도 같은 난수열을 쓴다.
    if (v.f("DATA_HEALTH_ID") > 0) random.nextInt(1000);
    if (!(v.i("DATA_SHARED_FLAGS_ID") & 32)) return;
    const bool spread = v.hurtTime == 2 || e.age % 1200 == 0;
    if (!spread && v.hurtTime != 10) {
        if (const int t = v.i("illusionTicks"); t > 0) v.data.set("illusionTicks", t - 1);
        return;
    }
    v.data.set("illusionTicks", 3);
    Nbt old = std::move(v.data["illusionOffsets"]);
    v.data["prevIllusionOffsets"] = std::move(old);
    auto& offsets = v.data["illusionOffsets"];
    offsets.type = Nbt::List;
    offsets.list.resize(4);
    for (auto& row : offsets.list) {
        row.type = Nbt::List;
        row.list.resize(3);
        for (auto& n : row.list) n.type = Nbt::Double;
        if (spread) {
            row.list[0].real = (random.nextInt(13) - 6) * .5;
            row.list[1].real = std::max(0, random.nextInt(6) - 4);
            row.list[2].real = (random.nextInt(13) - 6) * .5;
        }
    }
    if (spread) for (int i = 0; i < 32; ++i) random.nextDouble();
}

void event(EntityView& v, const Entity& e) {
    if (v.i("humanoidEvent") == e.eventSerial) return;
    v.data.set("humanoidEvent", e.eventSerial);
    const auto time = e.gameTime - (e.age != v.tickCount);
    if (e.lastEvent == 32 && v.type == "armor_stand") v.data.set("standHit", time);
    if (e.lastEvent == 2 && time - v.i("kineticHit", -11) > 10) v.data.set("kineticHit", time);
    if (v.type == "ravager") {
        if (e.lastEvent == 4) v.data.set("attackTick", 10);
        if (e.lastEvent == 39) v.data.set("stunnedTick", 40);
    }
}

void markerLight(EntityView& v, const Entity& e, const World& world) {
    // 표식의 충돌 상자는 비어 있다. 빛은 표식이 아닐 때 몸이 닿는 가장 밝은 칸에서 온다.
    const auto& type = entityType(e.type);
    const double scale = v.baby ? .5 : 1;
    const double half = type.width * scale / 2;
    const auto& p = e.pos;
    const int x0 = mth::floor(p[0] - half), x1 = mth::floor(p[0] + half);
    const int y0 = mth::floor(p[1]), y1 = mth::floor(p[1] + type.height * scale);
    const int z0 = mth::floor(p[2] - half), z1 = mth::floor(p[2] + half);
    const bool burning = (v.i("DATA_SHARED_FLAGS_ID") & 1) != 0;
    int best = -1;
    for (int z = z0; z <= z1; ++z) for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        const int sky = world.skyLight(x, y, z), block = world.blockLight(x, y, z);
        const int level = std::max(block, sky);
        if (level <= best) continue;
        v.light = (sky << 20) | ((burning ? 15 : block) << 4);
        if ((best = level) == 15) return;
    }
}

void rememberTrim(Nbt& values, const Registries& reg, const Nbt& trim, const char* key, const char* registry) {
    const Nbt* ref = trim.find(key);
    if (!ref || ref->type != Nbt::String || values.find(ref->text)) return;
    if (const auto* value = reg.value(registry, reg.id(registry, ref->text))) {
        values.type = Nbt::Compound;
        values.fields.emplace_back(ref->text, *value);
    }
}

void equipped(EntityView& v, const Registries& reg) {
    const auto& main = v.item("mainhand");
    const auto& off = v.item("offhand");
    if (const auto* tag = reg.tag("minecraft:item", "minecraft:spears")) {
        auto tagged = [&](const ItemStack& s) { return !s.empty() && tag->count(reg.id("minecraft:item", s.item)); };
        v.data.set("spearHands", int(tagged(main)) | (int(tagged(off)) << 1));
    } else v.data.erase("spearHands");
    if (v.type == "piglin") {
        if (const auto* tag = reg.tag("minecraft:item", "minecraft:piglin_loved"))
            v.data.set("lovedItem", !off.empty() && tag->count(reg.id("minecraft:item", off.item)));
        else v.data.erase("lovedItem");
    }
    const auto& use = (v.i("DATA_LIVING_ENTITY_FLAGS") & 2) ? off : main;
    const auto* enchantments = use.component("minecraft:enchantments");
    if (use.item == "minecraft:crossbow" && enchantments && !enchantments->fields.empty())
        v.data.set("maxCrossbowChargeDuration", crossbowChargeDuration(reg, use));
    else v.data.erase("maxCrossbowChargeDuration");
    if (use.item == "minecraft:goat_horn") {
        auto* instrument = use.component("minecraft:instrument");
        if (instrument && instrument->type == Nbt::String)
            instrument = reg.value("minecraft:instrument", reg.id("minecraft:instrument", instrument->text));
        v.data.set("hornDuration", instrument ? mth::floor(float(instrument->number("use_duration")) * 20) : 0);
    }
    // 장비의 원래 값은 아이템 조건 검사도 읽으므로 참조를 풀어 쓴 사본을 따로 둔다.
    Nbt patterns, materials;
    for (const auto& [slot, stack] : v.equipment) {
        if (const auto* trim = stack.component("minecraft:trim")) {
            rememberTrim(patterns, reg, *trim, "pattern", "minecraft:trim_pattern");
            rememberTrim(materials, reg, *trim, "material", "minecraft:trim_material");
        }
    }
    if (patterns) v.data["trimPatterns"] = std::move(patterns);
    else v.data.erase("trimPatterns");
    if (materials) v.data["trimMaterials"] = std::move(materials);
    else v.data.erase("trimMaterials");
}

void headSkin(EntityView& v, const ModelDrawer& drawer) {
    const auto& head = v.item(v.type == "sulfur_cube" ? "body" : "head");
    const auto* profile = head.item == "minecraft:player_head" ? head.component("minecraft:profile") : nullptr;
    if (profile && drawer.callbacks.skin) {
        v.data.set("headSkinVersion", drawer.skins.revision);
        auto& texture = v.data["wornHeadTexture"];
        texture.type = Nbt::String;
        texture.text = drawer.callbacks.skin(*profile);
    } else {
        v.data.erase("headSkinVersion");
        v.data.erase("wornHeadTexture");
    }
}
}  // namespace

void syncHumanoid(EntityView& v, const Entity& e, bool changed) {
    if (e.eventSerial && (e.lastEvent == 2 || v.type == "armor_stand" || v.type == "ravager")) event(v, e);
    if (v.type == "illusioner") illusions(v, e);
    if (v.type == "ravager" && e.age != v.tickCount && v.f("DATA_HEALTH_ID") > 0) {
        for (auto key : {"roarTick", "attackTick", "stunnedTick"})
            if (const int t = v.i(key); t > 0) {
                v.data.set(key, t - 1);
                if (t == 1 && std::string_view(key) == "stunnedTick") v.data.set("roarTick", 20);
            }
    }
    if (!changed) return;
    // 거인의 렌더러는 좀비의 공격 플래그와 무기 자세를 읽지 않는다.
    if (v.type == "giant") v.data.set("isAggressive", 0);
    if (!e.local && (v.type == "player" || v.type == "mannequin")) {
        const int flags = v.i("DATA_LIVING_ENTITY_FLAGS");
        if ((flags & 1) && v.item(flags & 2 ? "offhand" : "mainhand").item == "minecraft:brush") {
            if (v.animations.try_emplace("brushTick", -1).second) v.data.set("brushing", 1);
        } else if (v.animations.erase("brushTick")) v.data.erase("brushing");
    }
    const auto* bed = sleepingPos(e);
    if (!bed) v.data.erase("bedOrientation");
    v.extractHumanoid = bed || e.local || !e.equipment.empty() || (v.type == "armor_stand" && (v.i("DATA_CLIENT_FLAGS") & 16));
}

void extractHumanoid(EntityView& v, const Entity& e, const EntityExtract& c) {
    v.drawer = c.drawer;
    if (const auto* bed = sleepingPos(e)) {
        const int x = (*bed)[0], y = (*bed)[1], z = (*bed)[2];
        const int state = c.world ? c.world->block(x, y, z) : c.entities ? c.entities->context.block(x, y, z) : 0;
        const int dir = motion::bedDirection(c.blocks, state);
        v.data.set("bedOrientation", dir ? dir : -1);
        // 누운 몸의 작은 충돌 상자와 달리 침대에서 머리까지의 거리는 선 자세가 기준이다.
        v.eyeHeight = dir ? motion::standingEyeHeight(e) : motion::size(e).eyeHeight;
    }
    if (c.world && v.type == "armor_stand" && (v.i("DATA_CLIENT_FLAGS") & 16)) markerLight(v, e, *c.world);
    if (!v.animations.empty() && c.entities) {
        auto it = v.animations.find("brushTick");
        if (it != v.animations.end() && it->second != e.age && e.age && v.i("brushing")) {
            it->second = e.age;
            if (v.type != "player" || !motion::brushTarget(e, c.entities->context)) v.data.set("brushing", 0);
        }
    }
    if (!c.registries || v.equipment.empty()) return;
    if (c.drawer && (v.extractedLooks != v.looks || v.i("headSkinVersion", c.drawer->skins.revision) != c.drawer->skins.revision))
        headSkin(v, *c.drawer);
    if (v.extractedLooks == v.looks && v.extractedRevision == v.revision && v.extractedEpoch == c.registryEpoch && v.handTags == c.registries->tagRevision) return;
    v.handTags = c.registries->tagRevision;
    equipped(v, *c.registries);
}
}  // namespace mc::entity
