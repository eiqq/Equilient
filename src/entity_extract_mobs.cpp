#include "entity_extract.h"
#include "entity_motion.h"
#include "world.h"

#include <algorithm>

namespace mc::entity {
namespace {
void number(EntityView& v, std::string_view key, float value) {
    auto& n = v.data[key];
    n.type = Nbt::Float;
    n.real = value;
}

void position(EntityView& v, std::string_view key, const Double3& value) {
    auto& n = v.data[key];
    n.type = Nbt::List;
    if (n.list.empty()) n.list.resize(3);
    for (int i = 0; i < 3; ++i) {
        n.list[i].type = Nbt::Double;
        n.list[i].real = value[i];
    }
}

void event(EntityView& v, int id) {
    const auto& t = v.type;
    if (t == "sheep" && id == 10) v.data.set("eatAnimationTick", 40);
    else if (t == "wolf" && (id == 8 || id == 56)) {
        v.data.set("isShaking", id == 8);
        v.data.set("shakeAnim", 0);
        v.data.set("shakeAnimO", 0);
    } else if (t == "goat" && (id == 58 || id == 59)) v.data.set("isLoweringHead", id == 58);
    else if (t == "rabbit" && id == 1) v.data.set("jumpTicks", 0);
    else if (t == "armadillo" && id == 64) v.data.set("peekReceivedClient", 1);
    else if (t == "iron_golem") {
        if (id == 4) v.data.set("attackAnimationTick", 10);
        if (id == 11 || id == 34) v.data.set("offerFlowerTick", id == 11 ? 400 : 0);
    } else if ((t == "hoglin" || t == "zoglin") && id == 4) v.data.set("attackAnimationRemainingTicks", 10);
    else if (t == "creaking") {
        if (id == 4) v.data.set("attackAnimationRemainingTicks", 15);
        if (id == 66) v.data.set("invulnerabilityAnimationRemainingTicks", 8);
    } else if (t == "warden") {
        if (id == 4) {
            v.animations.erase("roarAnimationState");
            v.animations["attackAnimationState"] = v.tickCount;
        }
        if (id == 61) v.data.set("tendrilTicks", 10);
        if (id == 62) v.animations["sonicBoomAnimationState"] = v.tickCount;
    } else if ((t == "squid" || t == "glow_squid") && id == 19) v.data.set("tentacleMovement", 0);
}

bool hasVariant(const std::string& t) {
    return t == "wolf" || t == "cat" || t == "frog" || t == "chicken" || t == "cow" || t == "pig" || t == "zombie_nautilus";
}

bool luminous(const std::string& t) {
    return t == "allay" || t == "blaze" || t == "magma_cube" || t == "vex" || t == "wither";
}

bool canConvert(const std::string& t) { return t == "hoglin" || t == "piglin" || t == "piglin_brute"; }

void variant(EntityView& v, const Registries& reg) {
    const auto& t = v.type;
    const std::string key = "minecraft:" + t + "_variant";
    const auto* data = reg.value(key, reg.id(key, v.str("DATA_VARIANT_ID")));
    v.data.erase("texture");
    v.variant.clear();
    if (!data) return;
    std::string asset;
    if (t == "wolf") {
        if (auto set = data->find(v.baby ? "baby_assets" : "assets"))
            asset = set->string((v.i("DATA_FLAGS_ID") & 4) ? "tame" : v.i("isAngry") ? "angry" : "wild");
    } else {
        asset = data->string(v.baby ? "baby_asset_id" : "asset_id");
        if (t != "cat" && t != "frog") {
            v.variant = data->string("model", "normal");
            if (v.variant == "normal") v.variant = "temperate";
        }
    }
    if (!asset.empty()) {
        const auto [ns, path] = splitId(asset);
        Nbt& texture = v.data["texture"];
        texture.type = Nbt::String;
        texture.text = (ns == "minecraft" ? "" : ns + ":") + "textures/" + path + ".png";
    }
}

int blockItem(const ItemStack& stack, const EntityExtract& c) {
    if (stack.empty() || !c.registries) return 0;
    const int id = c.registries->id("minecraft:block", stack.item);
    const auto& types = c.blocks->types;
    return id >= 0 && id < int(types.size()) ? types[std::size_t(id)].defaultState : 0;
}

void guardianTarget(EntityView& v, const EntityExtract& c) {
    const int id = v.i("DATA_ID_ATTACK_TARGET");
    const Entity* target = c.entities ? c.entities->find(id ? id : c.cameraId) : nullptr;
    if (!id || !target) v.data.erase("attackTargetPosition");
    if (target) {
        const auto size = motion::size(*target);
        auto at = target->at(v.partialTick);
        const double y = at[1];
        at[1] = y + size.eyeHeight;
        position(v, "lookAtPosition", at);
        if (id) {
            at[1] = y + size.height * .5;
            position(v, "attackTargetPosition", at);
        }
    } else v.data.erase("lookAtPosition");
}

bool striderCold(const Entity& e, const EntityExtract& c) {
    static const int cold = entityField("Strider.DATA_SUFFOCATING"), flags = entityField("Mob.DATA_MOB_FLAGS_ID");
    if (motion::value<int>(e, flags) & 1) return motion::value<bool>(e, cold);
    if (e.lavaDepth > 0) return false;
    if (e.vehicle >= 0 && c.entities) {
        const auto* lower = c.entities->find(e.vehicle);
        if (lower && lower->type == e.type && !motion::value<bool>(*lower, cold)) return false;
    }
    if (!c.registries || !c.world || !c.blocks) return true;
    const auto* warm = c.registries->tag("minecraft:block", "minecraft:strider_warm_blocks");
    if (!warm) return true;
    const int x = mth::floor(e.pos[0]), z = mth::floor(e.pos[2]);
    for (const double dy : {0., .2}) {
        const int state = c.world->block(x, mth::floor(e.pos[1] - dy), z);
        if (warm->count((*c.blocks)[state].block)) return false;
    }
    return true;
}

void nearbySleeper(EntityView& v, const Entities& entities) {
    static const int sleep = entityField("LivingEntity.SLEEPING_POS_ID");
    bool onPlayer = false;
    if (v.i("IS_LYING")) entities.each([&](const Entity& player) {
        if (onPlayer || !player.get<Int3>(sleep) || entityType(player.type).name != "minecraft:player") return;
        const auto size = motion::size(player);
        for (int i = 0; i < 3; i++) {
            const auto d = player.pos[i] - mth::floor(v.pos[i]);
            if (d + (i == 1 ? size.height : size.width / 2) <= -2 || d - (i == 1 ? 0 : size.width / 2) >= 3) return;
        }
        onPlayer = true;
    });
    v.data.set("isLyingOnTopOfSleepingPlayer", onPlayer);
}

void attachShulker(EntityView& v, const Entity& e) {
    const int x = mth::floor(e.pos[0]), y = mth::floor(e.pos[1]), z = mth::floor(e.pos[2]);
    if (v.riding) {
        v.data.set("oldAttachUntil", 0);
        v.data.set("DATA_ATTACH_FACE_ID", 0);
    }
    if (v.data.count("attachX")) {
        const int ox = v.i("attachX"), oy = v.i("attachY"), oz = v.i("attachZ");
        if (x == ox && y == oy && z == oz) return;
        // 좌표 패킷에서 즉시 옮기되 직전 부착 위치에서 6틱 동안 미끄러져 보인다.
        if (!v.riding && v.tickCount && (v.i("oldAttachUntil") < v.tickCount ||
                x != v.i("oldAttachX") || y != v.i("oldAttachY") || z != v.i("oldAttachZ"))) {
            v.data.set("oldAttachUntil", v.tickCount + 6);
            v.data.set("oldAttachX", ox);
            v.data.set("oldAttachY", oy);
            v.data.set("oldAttachZ", oz);
            v.data.set("DATA_PEEK_ID", 0);
        }
    }
    v.data.set("attachX", x);
    v.data.set("attachY", y);
    v.data.set("attachZ", z);
}
} // namespace

void syncMobs(EntityView& v, const Entity& e, bool changed) {
    const auto& t = v.type;
    if (e.eventSerial && t != "ravager" && e.eventSerial != v.i("mobEvent")) {
        v.data.set("mobEvent", e.eventSerial);
        event(v, e.lastEvent);
    }
    if (t == "shulker") attachShulker(v, e);
    if (t == "wither") {
        number(v, "xHeadRots0", e.witherHeads[0]);
        number(v, "xHeadRots1", e.witherHeads[1]);
        number(v, "yHeadRots0", e.witherHeads[2]);
        number(v, "yHeadRots1", e.witherHeads[3]);
    }
    const bool guardian = t == "guardian" || t == "elder_guardian";
    if (guardian) {
        number(v, "guardianSpikes", e.guardianSpikes);
        number(v, "clientSideAttackTime", float(e.guardianTime));
    }
    if (!changed) return;
    v.extractMobs = hasVariant(t) || luminous(t) || guardian || canConvert(t) || t == "glow_squid" || t == "strider" ||
                    t == "snow_golem" || t == "iron_golem" || t == "mooshroom" || t == "copper_golem" || t == "sulfur_cube" || t == "bee";
    if (t == "bee" || t == "parrot" || t == "sulfur_cube") v.data.set("walkUseY", t != "sulfur_cube" || !v.item("body").empty());
    if (t == "happy_ghast") v.data.set("isLeashHolder", v.i("IS_LEASH_HOLDER"));
    if (t == "wolf" && !v.data.count("maxHealth")) v.data.set("maxHealth", 8);
    if (!v.tickCount && t != "illusioner") {
        v.visualRandom = e.random;
        auto initial = e.random;
        if (guardian) {
            const float tail = e.age ? e.guardianTail : initial.nextFloat();
            number(v, "tailAnimation", tail);
            number(v, "tailAnimationO", tail);
        } else if (t == "squid" || t == "glow_squid") number(v, "tentacleSpeed", 1 / (initial.nextFloat() + 1) * .2f);
    }
}

void extractMobs(EntityView& v, const Entity& e, const EntityExtract& c) {
    const auto& t = v.type;
    if (luminous(t)) {
        v.light |= 240;
        return;
    }
    if (t == "glow_squid") {
        const int glow = int(std::clamp(1 - v.f("DATA_DARK_TICKS_REMAINING") / 10, 0.f, 1.f) * 15);
        v.light = (v.light & ~240) | std::max(v.light & 240, glow << 4);
        return;
    }
    if (t == "guardian" || t == "elder_guardian") return guardianTarget(v, c);
    bool changed = v.revision != v.extractedRevision || v.extractedEpoch != c.registryEpoch;
    if (t == "strider") {
        if (changed || v.i("warmCheck", -1) != v.tickCount) {
            v.data.set("isSuffocating", striderCold(e, c));
            v.data.set("warmCheck", v.tickCount);
        }
        return;
    }
    if (t == "wolf" || t == "bee") {
        static const int kWolf = entityField("Wolf.DATA_ANGER_END_TIME"), kBee = entityField("Bee.DATA_ANGER_END_TIME");
        const auto end = motion::value<std::int64_t>(e, t == "wolf" ? kWolf : kBee);
        const bool angry = end > 0 && end > e.gameTime;
        if (changed || angry != (v.i("isAngry") != 0)) v.data.set("isAngry", angry), changed = true;
    }
    if (t == "cat" && c.entities && (changed || v.i("IS_LYING")) && v.i("sleepCheck", -1) != v.tickCount) {
        nearbySleeper(v, *c.entities);
        v.data.set("sleepCheck", v.tickCount);
    }
    if (!changed && v.looks == v.extractedLooks) return;
    if (hasVariant(t) && changed && c.registries) variant(v, *c.registries);
    else if (canConvert(t)) {
        bool converts = !v.i("DATA_IMMUNE_TO_ZOMBIFICATION") && !(v.i("DATA_MOB_FLAGS_ID") & 1);
        if (converts && c.world && c.registries) {
            const auto* dim = c.registries->value("minecraft:dimension_type", c.world->dimension().type);
            const auto* attributes = dim ? dim->find("attributes") : nullptr;
            if (attributes) converts = attributes->i32("minecraft:gameplay/piglins_zombify", 1) != 0;
        }
        v.data.set("isConverting", converts);
    } else if (c.blocks) {
        if (t == "snow_golem") v.data.set("headBlock", (v.i("DATA_PUMPKIN_ID") & 16) ? c.blocks->defaultState("minecraft:carved_pumpkin") : 0);
        else if (t == "mooshroom") v.data.set("mushroomBlock", c.blocks->defaultState(v.i("DATA_TYPE") == 1 ? "minecraft:brown_mushroom" : "minecraft:red_mushroom"));
        else if (t == "iron_golem") v.data.set("flowerBlock", c.blocks->defaultState("minecraft:poppy"));
        else if (t == "copper_golem") v.data.set("blockOnAntenna", blockItem(v.item("saddle"), c));
        else if (t == "sulfur_cube") v.data.set("containedBlock", blockItem(v.item("body"), c));
    }
}
} // namespace mc::entity
