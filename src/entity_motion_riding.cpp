#include "entity_motion.h"

#include <algorithm>

namespace mc {
namespace {

using motion::value;
enum RiderFlag { Pickable = 1, Living = 2, Animal = 4, Horse = 8, Cube = 16, Pathfinder = 32, Boat = 64, FreeTurn = 128, IgnoresFlow = 256 };
struct RiderFacts {
    int flags, headLimit;
    float ageScale = 0;
    EntitySize baby{};
    Double3 hip{}, seats[4]{};
    EntitySize sitting{};
};

// dev/tools/oracle.sh EntityMotion 이 뽑은 build/entity_motion/riders.cpp
constexpr RiderFacts riders[] = {
    {65, -1}, // acacia_boat
    {65, -1}, // acacia_chest_boat
    {35, 75}, // allay
    {0, -1}, // area_effect_cloud
    {39, 32, 0.6f, {0.42000002f,0.39000002f,0.21875f}, {0.0,0.0,0.0}, {{0.0,0.3900000011920923,0.0}}}, // armadillo
    {3, -1, 0.5f, {0.25f,0.9875f,0.9875f}, {0.0,0.0,0.0}, {{0.0,0.987500011920929,0.0}}}, // armor_stand
    {0, -1}, // arrow
    {295, 1, 0.5f, {0.375f,0.21f,0.09375f}, {0.0,0.0,0.0}, {{0.0,0.1875,0.0}}}, // axolotl
    {65, -1}, // bamboo_chest_raft
    {65, -1}, // bamboo_raft
    {3, 75}, // bat
    {39, 75, 0.5f, {0.275f,0.25f,0.15f}, {0.0,0.0,0.0}, {{0.0,0.25,0.0}}}, // bee
    {65, -1}, // birch_boat
    {65, -1}, // birch_chest_boat
    {35, 75}, // blaze
    {0, -1}, // block_display
    {35, 75}, // bogged
    {163, 30}, // breeze
    {1, -1}, // breeze_wind_charge
    {47, 30, 0.6f, {0.95f,1.4f,1.38f}, {0.0,0.0,0.0}, {{0.0,1.399999976158142,0.0}}, {0.95f,0.425f,0.41f}}, // camel
    {47, 30}, // camel_husk
    {39, 75, 0.5f, {0.3f,0.35f,0.34375f}, {0.0,0.0,0.0}, {{0.0,0.3125,0.0}}}, // cat
    {35, 75}, // cave_spider
    {65, -1}, // cherry_boat
    {65, -1}, // cherry_chest_boat
    {1, -1}, // chest_minecart
    {39, 75, 0.5f, {0.3f,0.4f,0.28125f}, {0.0,0.0,0.0}, {{0.0,0.375,0.0}}}, // chicken
    {291, 75}, // cod
    {35, 75}, // copper_golem
    {1, -1}, // command_block_minecart
    {39, 75, 0.5f, {0.45f,0.7f,0.69f}, {0.0,0.0,0.0}, {{0.0,0.75,0.0}}}, // cow
    {35, 75}, // creaking
    {35, 75}, // creeper
    {1, -1}, // cushion
    {65, -1}, // dark_oak_boat
    {65, -1}, // dark_oak_chest_boat
    {291, 1, 0.65f, {0.585f,0.39000002f,0.09375f}, {0.0,0.0,0.0}, {{0.0,0.3125,0.0}}}, // dolphin
    {47, 75, 0.5f, {0.6982422f,0.75f,0.7125f}, {0.0,0.0,0.0}, {{0.0,0.765625,-0.15625}}}, // donkey
    {0, -1}, // dragon_fireball
    {35, 75, 0.5f, {0.49f,0.98f,0.775f}, {0.0,0.1875,0.0}, {{0.0,0.9800000190734863,0.0}}}, // drowned
    {0, -1}, // egg
    {35, 75}, // elder_guardian
    {35, 75}, // enderman
    {35, 75}, // endermite
    {2, 75}, // ender_dragon
    {0, -1}, // ender_pearl
    {1, -1}, // end_crystal
    {35, 75}, // evoker
    {0, -1}, // evoker_fangs
    {0, -1}, // experience_bottle
    {0, -1}, // experience_orb
    {0, -1}, // eye_of_ender
    {1, -1}, // falling_block
    {1, -1}, // fireball
    {0, -1}, // firework_rocket
    {39, 75, 0.5f, {0.36f,0.42000002f,0.34375f}, {0.0,0.0,0.0}, {{0.0,0.375,0.0}}}, // fox
    {295, 5}, // frog
#if MC >= 260400  // 좀비의 크기를 그대로 물려받는다
    {35, 75, 0.5f, {0.49f,0.98f,0.775f}, {0.0,0.1875,0.0}, {{0.0,0.9800000190734863,0.0}}}, // frostbite
#endif
    {1, -1}, // furnace_minecart
    {3, 75}, // ghast
    {39, 75, 0.2375f, {0.95f,0.95f,0.46875f}, {0.0,-0.11874999850988388,0.0}, {{0.0,0.949999988079071,0.4037499949336052},{-0.4037499949336052,0.949999988079071,0.0},{0.0,0.949999988079071,-0.4037499949336052},{0.4037499949336052,0.949999988079071,0.0}}}, // happy_ghast
    {35, 75}, // giant
    {1, -1}, // glow_item_frame
    {291, 75, 0.5f, {0.5f,0.5f,0.37f}, {0.0,0.0,0.0}, {{0.0,0.5,0.0}}}, // glow_squid
    {39, 15, 0.55f, {0.45f,0.65f,0.59375f}, {0.0,0.0,0.0}, {{0.0,0.53125,0.0}}}, // goat
    {35, 75}, // guardian
    {39, 75, 0.5f, {0.75f,0.85f,0.625f}, {0.0,0.0,0.0}, {{0.0,0.875,0.0}}}, // hoglin
    {1, -1}, // hopper_minecart
    {47, 75, 0.5f, {0.97753906f,1.12f,1.064f}, {0.0,0.0,0.0}, {{0.0,1.03249999910593,0.0}}}, // horse
    {35, 75, 0.5f, {0.49f,0.98f,0.825f}, {0.0,0.1875,0.0}, {{0.0,0.9800000190734863,0.0}}}, // husk
#if MC >= 260400
    {0, -1}, // ice_ball
#endif
    {35, 75}, // illusioner
    {1, -1}, // interaction
    {35, 75}, // iron_golem
    {0, -1}, // item
    {0, -1}, // item_display
    {1, -1}, // item_frame
    {65, -1}, // jungle_boat
    {65, -1}, // jungle_chest_boat
    {1, -1}, // leash_knot
    {0, -1}, // lightning_bolt
    {47, 75, 0.5f, {0.45f,0.935f,0.88825f}, {0.0,0.0,0.0}, {{0.0,0.8100000023841858,-0.15000000596046448}}}, // llama
    {0, -1}, // llama_spit
    {51, 75}, // magma_cube
    {65, -1}, // mangrove_boat
    {65, -1}, // mangrove_chest_boat
    {3, -1}, // mannequin
    {0, -1}, // marker
    {1, -1}, // minecart
    {39, 75, 0.5f, {0.45f,0.7f,0.69f}, {0.0,0.0,0.0}, {{0.0,0.75,0.0}}}, // mooshroom
    {47, 75, 0.5f, {0.6982422f,0.8f,0.76f}, {0.0,0.0,0.0}, {{0.0,0.815625011920929,-0.15625}}}, // mule
    {295, 75, 0.5f, {0.4375f,0.475f,0.13755f}, {0.0,0.0,0.0}, {{0.0,0.5,0.0}}}, // nautilus
    {65, -1}, // oak_boat
    {65, -1}, // oak_chest_boat
    {39, 75, 0.5f, {0.3f,0.35f,0.34375f}, {0.0,0.0,0.0}, {{0.0,0.3125,0.0}}}, // ocelot
    {0, -1}, // ominous_item_spawner
    {1, -1}, // painting
    {65, -1}, // pale_oak_boat
    {65, -1}, // pale_oak_chest_boat
    {39, 75, 0.5f, {0.65f,0.625f,0.28125f}, {0.0,0.0,0.0}, {{0.0,0.5625,0.0}}}, // panda
    {35, 75}, // parched
    {39, 75}, // parrot
    {3, 75}, // phantom
    {39, 75, 0.5f, {0.45f,0.45f,0.40625f}, {0.0,0.0,0.0}, {{0.0,0.5,0.0}}}, // pig
    {35, 75, 0.5f, {0.49f,0.98f,0.78f}, {0.0,0.1875,0.0}, {{0.0,0.9800000190734863,0.0}}}, // piglin
    {35, 75}, // piglin_brute
    {35, 75}, // pillager
    {39, 75, 0.5f, {0.7f,0.7f,0.34375f}, {0.0,0.0,0.0}, {{0.0,0.625,0.0}}}, // polar_bear
    {65, -1}, // poplar_boat
    {65, -1}, // poplar_chest_boat
    {0, -1}, // splash_potion
    {0, -1}, // lingering_potion
    {291, 75}, // pufferfish
    {39, 75, 0.5f, {0.24f,0.4f,0.39f}, {0.0,0.0,0.0}, {{0.0,0.4000000059604645,0.0}}}, // rabbit
    {35, 45}, // ravager
    {291, 75}, // salmon
    {39, 75, 0.5f, {0.45f,0.65f,0.65625f}, {0.0,0.0,0.0}, {{0.0,0.5625,0.0}}}, // sheep
    {35, 180}, // shulker
    {1, -1}, // shulker_bullet
    {35, 75}, // silverfish
    {35, 75}, // skeleton
    {47, 75, 0.5f, {0.97753906f,1.12f,1.064f}, {0.0,0.0,0.0}, {{0.0,0.9450000005960462,0.0}}}, // skeleton_horse
    {51, 75}, // slime
    {0, -1}, // small_fireball
    {39, 50, 0.5f, {0.95f,0.875f,0.525f}, {0.0,0.0,0.0}, {{0.0,1.046875,0.0}}}, // sniffer
    {0, -1}, // snowball
    {35, 75}, // snow_golem
    {1, -1}, // spawner_minecart
    {0, -1}, // spectral_arrow
    {35, 75}, // spider
    {65, -1}, // spruce_boat
    {65, -1}, // spruce_chest_boat
    {291, 75, 0.5f, {0.5f,0.5f,0.37f}, {0.0,0.0,0.0}, {{0.0,0.5,0.0}}}, // squid
    {35, 75}, // stray
    {39, 75, 0.5f, {0.45f,0.85f,0.4375f}, {0.0,0.0,0.0}, {{0.0,0.65625,0.0}}}, // strider
    {51, 75, 0.5f, {0.49f,0.49f,0.175f}, {0.0,0.0,0.0}, {{0.0,0.49000000953674316,0.0}}}, // sulfur_cube
    {291, 75}, // tadpole
    {0, -1}, // text_display
    {1, -1}, // tnt
    {1, -1}, // tnt_minecart
    {47, 75, 0.5f, {0.45f,0.935f,0.88825f}, {0.0,0.0,0.0}, {{0.0,0.8100000023841858,-0.15000000596046448}}}, // trader_llama
    {0, -1}, // trident
    {291, 75}, // tropical_fish
    {295, 75, 0.3f, {0.36f,0.120000005f,0.102000006f}, {0.0,0.0,0.0}, {{0.0,0.120000006556511,-0.07500000298023224}}}, // turtle
    {35, 75}, // vex
    {35, 75, 0.5f, {0.49f,0.98f,0.63f}, {0.0,0.0,0.0}, {{0.0,0.9800000190734863,0.0}}}, // villager
    {35, 75}, // vindicator
    {35, 75, 0.5f, {0.3f,0.975f,0.81f}, {0.0,0.0,0.0}, {{0.0,0.9750000238418579,0.0}}}, // wandering_trader
    {35, 75}, // warden
    {1, -1}, // wind_charge
    {35, 75}, // witch
    {35, 75}, // wither
    {35, 75}, // wither_skeleton
    {0, -1}, // wither_skull
    {39, 75, 0.5f, {0.3f,0.425f,0.34375f}, {0.0,0.0,0.0}, {{0.0,0.4375,0.0}}}, // wolf
    {35, 75, 0.5f, {0.75f,0.85f,0.625f}, {0.0,0.0,0.0}, {{0.0,0.875,0.0}}}, // zoglin
    {35, 75, 0.5f, {0.49f,0.98f,0.775f}, {0.0,0.1875,0.0}, {{0.0,0.9800000190734863,0.0}}}, // zombie
    {47, 75, 0.5f, {0.97753906f,1.12f,1.064f}, {0.0,0.0,0.0}, {{0.0,0.9450000005960462,0.0}}}, // zombie_horse
    {295, 75}, // zombie_nautilus
    {35, 75, 0.5f, {0.49f,0.98f,0.67f}, {0.0,0.125,0.0}, {{0.0,0.9800000190734863,0.0}}}, // zombie_villager
    {35, 75, 0.5f, {0.49f,0.98f,0.78f}, {0.0,0.1875,0.0}, {{0.0,0.9800000190734863,0.0}}}, // zombified_piglin
    {3, -1}, // player
    {0, -1}, // fishing_bobber
};

const RiderFacts& facts(const Entity& e) {
    if (std::size_t(e.type) >= std::size(riders)) throw ProtocolError("잘못된 탑승 엔티티 종류");
    return riders[e.type];
}

bool named(const Entity& e, std::string_view name) { return entityType(e.type).name == name; }

int armorFlags(const Entity& e) {
    static const int field = entityField("ArmorStand.DATA_CLIENT_FLAGS");
    return named(e, "minecraft:armor_stand") ? value<int>(e, field) : 0;
}

bool baby(const Entity& e) {
    if (facts(e).ageScale == 0) return false;
    if (named(e, "minecraft:armor_stand")) return (armorFlags(e) & 1) != 0;
    static const int age = entityField("AgeableMob.DATA_BABY_ID"), piglin = entityField("Piglin.DATA_BABY_ID");
    return value<bool>(e, named(e, "minecraft:piglin") ? piglin : age);
}

int cubeSize(const Entity& e) {
    static const int field = entityField("AbstractCubeMob.ID_SIZE");
    return value<int>(e, field, 1);
}

Double3 rotate(const Double3& p, float yaw) {
    const double c = mth::cos(-yaw * kDegToRad), s = mth::sin(-yaw * kDegToRad);
    return {p[0] * c + p[2] * s, p[1], p[2] * c - p[0] * s};
}

// 자세와 나이에 따른 모양을 먼저 고른다. 배율은 그 뒤에 한 번 더 곱한다.
struct Body {
    EntitySize size;
    Double3 hip, seat;

    void scale(float xz, float y) {
        size.width *= xz, size.height *= y, size.eyeHeight *= y;
        for (Double3* p : {&hip, &seat}) (*p)[0] *= xz, (*p)[1] *= y, (*p)[2] *= xz;
    }
    void scale(float s) { scale(s, s); }
};

template<bool Standing = false>
Body body(const Entity& e, std::size_t seat = 0) {
    const auto& type = entityType(e.type);
    const auto& name = type.name;
    const auto& info = facts(e);
    Body b{{type.width, type.height, type.eyeHeight}, type.vehiclePoint, type.passengerPoints[std::min(seat, type.passengerPoints.size() - 1)]};
    if (!(info.flags & Living)) {
        if (name == "minecraft:interaction") {
            static const int w = entityField("Interaction.DATA_WIDTH_ID"), h = entityField("Interaction.DATA_HEIGHT_ID");
            const float height = value<float>(e, h, 1);
            b = {{value<float>(e, w, 1), height, height * 0.85f}, {}, {0, height, 0}};
        } else if (name == "minecraft:area_effect_cloud") {
            static const int radius = entityField("AreaEffectCloud.DATA_RADIUS");
            b.size.width = 2 * value<float>(e, radius, 3);
        }
        return b;
    }
    static const int poseId = entityField("Entity.DATA_POSE");
    const auto* pose = Standing ? nullptr : e.get<std::string>(poseId);
    const auto is = [&](std::string_view s) { return pose && *pose == s; };
    if (is("sleeping")) return {type.size(*pose), {}, {0, type.size(*pose).height, 0}};
    if (armorFlags(e) & 16) return {};
    if (name == "minecraft:warden" && (is("digging") || is("emerging"))) return {{type.width, 1, 0.85f}, {}, {0, 1, 0}};

    const bool small = baby(e);
    if (small) {
        seat = std::min(seat, std::size(info.seats) - 1);
        while (seat && info.seats[seat] == Double3{}) --seat;
        b = {info.baby, info.hip, info.seats[seat]};
    }
    if (info.flags & Cube) {
        b.scale(float(cubeSize(e)));
    } else if (name == "minecraft:goat" && is("long_jumping")) {
        b.scale(0.7f);
    } else if (name == "minecraft:phantom") {
        static const int field = entityField("Phantom.ID_SIZE");
        b.scale(1.0f + 0.15f * float(value<int>(e, field)));
    } else if (name == "minecraft:salmon") {
        static const int field = entityField("Salmon.DATA_TYPE");
        b.scale(0.5f * float(1 + std::clamp(value<int>(e, field, 1), 0, 2)));
    } else if (name == "minecraft:pufferfish") {
        static const int field = entityField("Pufferfish.PUFF_STATE");
        const int puff = value<int>(e, field);
        b.scale(puff == 0 ? 0.5f : puff == 1 ? 0.7f : 1.0f);
    } else if (name == "minecraft:polar_bear") {
        b.scale(1, 1.0f + e.standAnim / 6.0f);
    } else if (name == "minecraft:shulker") {
        static const int face = entityField("Shulker.DATA_ATTACH_FACE_ID");
        if (value<int>(e, face) == 0) b.scale(1, 1.0f + e.standAnim);
    } else if (name == "minecraft:sniffer") {
        static const int field = entityField("Sniffer.DATA_STATE");
        const auto* state = e.get<std::string>(field);
        if (state && *state == "digging") {
            b = {{type.width, type.height - 0.4f, 0.81f}, {}, {0, type.height - 0.4f, 0}};
            if (small) b.scale(info.ageScale);
        }
    } else if (pose && type.poses.count(*pose)) {
        b.size = small && is("sitting") && info.sitting.height > 0 ? info.sitting : type.size(*pose);
        b.seat = {0, b.size.height, 0};
        if (!is("crouching")) b.hip = {};
        if (is("dying")) return b;
    }
    b.scale(e.scale());
    return b;
}

float camelHeight(const Entity& e, float h, float scale, bool front) {
    static const int field = entityField("Camel.LAST_POSE_CHANGE_TICK");
    const auto changed = value<std::int64_t>(e, field);
    const bool sit = changed < 0;
    const auto elapsed = std::int64_t(std::uint64_t(e.gameTime) - (sit ? 0 - std::uint64_t(changed) : std::uint64_t(changed)));
    const float span = scale * 1.43f, drop = span - scale * 0.2f, bottom = span - drop;
    const int length = sit ? 40 : 52;
    double y = h - (baby(e) ? 0.09375 : 0.375);
    if (elapsed < length) {
        const float t = std::max(0.0f, float(elapsed)), split = sit ? 28.0f : front ? 24.0f : 32.0f;
        const float bend = span - (sit ? (front ? 0.5f : 0.1f) : (front ? 0.6f : 0.35f)) * drop;
        if (t < split) y += mth::lerp(t / split, sit ? span : bottom - span, sit ? bend : bottom - bend);
        else y += mth::lerp((t - split) / (float(length) - split), sit ? bend : bottom - bend, sit ? bottom : 0.0f);
    } else if (sit) y += bottom;
    return float(y);
}

Double3 saddle(const Entity& v, const Entity& r, std::size_t seat, const Body& b) {
    const auto& name = entityType(v.type).name;
    const int flags = facts(v).flags;
    const float scale = v.scale() * (baby(v) ? facts(v).ageScale : 1.0f);
    const bool second = seat != 0, multi = v.passengers.size() > 1;
    const float extra = multi && (facts(r).flags & Animal) ? 0.2f : 0;
    if (flags & Boat) {
        const float y = name.find("_raft") != std::string::npos ? b.size.height * 0.8888889f : b.size.height / 3.0f;
        const float z = multi ? (second ? -0.6f : 0.2f) + extra : name.find("chest") != std::string::npos ? 0.15f : 0.0f;
        return rotate({0, y, z}, v.yRot);
    }
    if (flags & Cube) return {0, b.size.height - 0.015625 * cubeSize(v) * scale, 0};
    if (name == "minecraft:camel" || name == "minecraft:camel_husk") {
        const float z = (multi && second ? -0.7f : 0.5f) + extra;
        return rotate({0, camelHeight(v, b.size.height, scale, !second), z * scale}, v.yRot);
    }
    if (name.find("minecart") != std::string::npos && (named(r, "minecraft:villager") || named(r, "minecraft:wandering_trader"))) return {};
    auto p = rotate(b.seat, v.yRot);
    if ((flags & Horse) && name.find("llama") == std::string::npos) {
        const auto rear = rotate({0, 0.15 * v.oldStandAnim * scale, -0.7 * v.oldStandAnim * scale}, v.yRot);
        for (std::size_t i = 0; i < 3; ++i) p[i] += rear[i];
    } else if (name == "minecraft:strider") {
        const float walk = v.walkPos * (baby(v) ? 3.0f : 1.0f);
        p[1] += 0.12f * mth::cos(walk * 1.5f) * 2.0f * std::min(0.25f, v.walkSpeed) * scale;
    }
    return p;
}

}  // namespace

float Entity::scale() const {
    if (!(facts(*this).flags & Living) || named(*this, "minecraft:ender_dragon")) return 1;
    const float limit = named(*this, "minecraft:shulker") ? 3.0f : named(*this, "minecraft:happy_ghast") ? 1.0f : 16.0f;
    const double s = attribute("minecraft:scale", 1);
    return std::clamp(std::isnan(s) ? 0.0f : float(s), 0.0625f, limit);
}

Double3 riderPosition(const Entity& vehicle, const Entity& rider, std::size_t seat) {
    const Body under = body(vehicle, seat), above = body(rider);
    auto hip = rotate(above.hip, rider.yRot);
    if (under.size.width <= above.size.width) {
        if (named(rider, "minecraft:spider")) hip = {0, 0.3125 * rider.scale(), 0};
        if (named(rider, "minecraft:cave_spider")) hip = {0, 0.21875 * rider.scale(), 0};
    }
    auto p = saddle(vehicle, rider, seat, under);
    for (std::size_t i = 0; i < 3; ++i) p[i] = vehicle.pos[i] + p[i] - hip[i];
    return p;
}

namespace motion {

bool isMob(const Entity& e) { return facts(e).headLimit >= 0; }
bool pushedByFluid(const Entity& e) { return !(facts(e).flags & IgnoresFlow); }
bool pickable(const Entity& e) { return !e.removed && (facts(e).flags & Pickable) && !(armorFlags(e) & 16); }
EntitySize size(const Entity& e) { return body(e).size; }
float standingEyeHeight(const Entity& e) { return body<true>(e).size.eyeHeight; }

float maxHeadYaw(const Entity& e) {
    if (named(e, "minecraft:armadillo")) {
        static const int field = entityField("Armadillo.ARMADILLO_STATE");
        const auto* state = e.get<std::string>(field);
        if (state && *state != "idle") return 0;
    }
    return float(facts(e).headLimit);
}

namespace {

float face(float from, float to, float limit) {
    return to - std::clamp(mth::wrapDegrees(to - from), -limit, limit);
}

// Camel.refuseToMove: 앉아 있거나 앉고 일어서는 중
bool resting(const Entity& e) {
    if (!named(e, "minecraft:camel") && !named(e, "minecraft:camel_husk")) return false;
    static const int pose = entityField("Camel.LAST_POSE_CHANGE_TICK");
    const auto start = value<std::int64_t>(e, pose);
    return start < 0 || e.gameTime - start < 52;
}

void clampHead(Entity& e) {  // Mob.clampHeadRotationToBody
    const float d = mth::wrapDegrees(e.bodyYRot - e.headYRot), limit = maxHeadYaw(e);
    e.headYRot = e.headYRot + d - std::clamp(d, -limit, limit);
}

void mobTurn(Entity& e, const MotionContext& c, double distance2) {
    const auto& name = entityType(e.type).name;
    const float limit = maxHeadYaw(e);
    if (name == "minecraft:shulker") return;
    if (name == "minecraft:phantom") {
        e.headYRot = e.bodyYRot, e.bodyYRot = e.yRot;
        return;
    }
    if (resting(e)) return;
    if (name == "minecraft:creaking") {
        static const int field = entityField("Creaking.CAN_MOVE");
        if (!value<bool>(e, field, true)) return;
    }
    if (name == "minecraft:armadillo" && limit == 0) {
        e.headYRot += mth::wrapDegrees(e.bodyYRot - e.headYRot);
        return;
    }
    if (name == "minecraft:happy_ghast" && !e.passengers.empty()) e.bodyYRot = e.headYRot = e.yRot;
    if (distance2 > 2.5000003e-7f) {
        e.bodyYRot = e.yRot;
        e.headYRot = face(e.headYRot, e.bodyYRot, limit);
        e.stableHead = e.headYRot;
        e.stableTicks = 0;
        return;
    }
    // 다른 몹이 타고 있을 때는 서 있는 몸을 머리 쪽으로 돌리지 않는다.
    if (!e.passengers.empty()) {
        const Entity* first = c.entities.find(e.passengers.front());
        if (first && isMob(*first)) return;
    }
    if (std::abs(e.headYRot - e.stableHead) > 15) {
        e.stableTicks = 0;
        e.stableHead = e.headYRot;
        e.bodyYRot = face(e.bodyYRot, e.headYRot, limit);
    } else if (++e.stableTicks > 10) {
        const float fraction = std::min(float(e.stableTicks - 10) / 10.0f, 1.0f);
        e.bodyYRot = face(e.bodyYRot, e.headYRot, limit * (1.0f - fraction));
    }
}

bool blocking(Entity& e) {
    static const int field = entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS");
    const int flags = value<int>(e, field);
    if (!(flags & 1)) {
        e.useTicks = 0;
        return false;
    }
    ++e.useTicks;
    const auto hand = e.equipment.find((flags & 2) ? "offhand" : "mainhand");
    if (hand == e.equipment.end()) return false;
    const auto* block = hand->second.component("minecraft:blocks_attacks");
    return block && e.useTicks >= mth::floor(double(float(block->number("block_delay_seconds")) * 20.0f) + 0.5);
}

void wrapOld(float now, float& old) {
    // 아주 큰 각도는 float 에 한 바퀴를 더해도 달라지지 않는다.
    if (std::abs(now - old) > 1.0e6f || std::abs(old) > 1.0e9f) old = now - mth::wrapDegrees(now - old);
    else {
        while (now - old < -180.0f) old -= 360.0f;
        while (now - old >= 180.0f) old += 360.0f;
    }
}

}  // namespace

void turnBody(Entity& e, const MotionContext& c) {
    const double x = e.pos[0] - e.old[0], z = e.pos[2] - e.old[2], distance2 = x * x + z * z;
    const bool swing = e.swingTicks > 0 && e.swingTicks <= e.swing.duration;
    e.tickSwing();
    if (isMob(e)) mobTurn(e, c, distance2);
    else if (named(e, "minecraft:armor_stand")) e.oldBodyYRot = e.oldYRot, e.bodyYRot = e.yRot;
    else {
        float target = e.bodyYRot;
        if (swing) target = e.yRot;
        else if (float(distance2) > 0.0025000002f) {
            const float direction = float(atan2(z, x)) * (180.0f / kPi) - 90.0f;
            const float d = std::abs(mth::wrapDegrees(e.yRot) - direction);
            target = d > 95 && d < 265 ? direction - 180 : direction;
        }
        e.bodyYRot += mth::wrapDegrees(target - e.bodyYRot) * 0.3f;
        const float limit = named(e, "minecraft:player") && blocking(e) ? 15.0f : 50.0f;
        const float diff = mth::wrapDegrees(e.yRot - e.bodyYRot);
        if (std::abs(diff) > limit) e.bodyYRot += diff - std::copysign(limit, diff);
    }
    wrapOld(e.yRot, e.oldYRot);
    wrapOld(e.bodyYRot, e.oldBodyYRot);
    wrapOld(e.xRot, e.oldXRot);
    wrapOld(e.headYRot, e.oldHeadYRot);
    static const int sleeping = entityField("LivingEntity.SLEEPING_POS_ID");
    if (e.get<Int3>(sleeping)) e.xRot = 0;
    if (resting(e)) clampHead(e);  // Camel.tick
}

void mountRider(Entity& r, const Entity& v) {
    static const int pose = entityField("Entity.DATA_POSE"), face = entityField("Shulker.DATA_ATTACH_FACE_ID");
    if (const auto* p = r.get<std::string>(pose); p && *p != "standing") {
        r.data[std::size_t(pose)] = std::string("standing");
        ++r.revision;
    }
    if (named(r, "minecraft:shulker") && value<int>(r, face) != 0) {
        r.data[std::size_t(face)] = 0;
        ++r.revision;
    }
    if (facts(v).flags & Horse) {
        r.oldYRot = r.yRot = std::fmod(mth::rotLerp(0, v.oldHeadYRot, v.headYRot), 360.0f);
        r.oldXRot = r.xRot = std::clamp(v.pitch(0), -90.0f, 90.0f);
    }
}

void tickRiding(Entity& e) {
    if (facts(e).flags & Horse) {
        static const int field = entityField("AbstractHorse.DATA_ID_FLAGS");
        float& t = e.standAnim;
        e.oldStandAnim = t;
        if (value<int>(e, field) & 32) t = std::min(1.0f, t + ((1.0f - t) * 0.4f + 0.05f));
        else t = std::max(0.0f, t + ((0.8f * t * t * t - t) * 0.6f - 0.05f));
    } else if (named(e, "minecraft:strider")) {
        static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
        if (e.vehicle >= 0 || value<float>(e, health, 1) <= 0) e.walkPos = e.walkSpeed = 0;
        else {
            const double x = e.pos[0] - e.old[0], z = e.pos[2] - e.old[2];
            const float speed = std::min(1.0f, float(std::sqrt(x * x + z * z)) * 4.0f);
            e.walkSpeed += (speed - e.walkSpeed) * 0.4f;
            e.walkPos += e.walkSpeed;
        }
    } else if (named(e, "minecraft:polar_bear")) {
        static const int field = entityField("PolarBear.DATA_STANDING_ID");
        e.standAnim = std::clamp(e.standAnim + (value<bool>(e, field) ? 1.0f : -1.0f), 0.0f, 6.0f);
    } else if (named(e, "minecraft:shulker")) {
        static const int field = entityField("Shulker.DATA_PEEK_ID");
        e.oldStandAnim = e.standAnim;
        const float t = float(value<int>(e, field)) * 0.01f;
        if (e.standAnim > t) e.standAnim = std::max(e.standAnim - 0.05f, t);
        else if (e.standAnim < t) e.standAnim = std::min(e.standAnim + 0.05f, t);
    }
}

void placeRider(Entity& r, const Entity& v, std::size_t seat) {
    r.pos = riderPosition(v, r, seat);
    const int vf = facts(v).flags, rf = facts(r).flags;
    const auto& name = entityType(r.type).name;
    if ((vf & Boat) && !(rf & FreeTurn)) {
        if (r.local) r.yRot += v.deltaRotation, r.headYRot += v.deltaRotation;
        const std::size_t capacity = entityType(v.type).name.find("chest") == std::string::npos ? 2 : 1;
        float y = v.yRot;
        if ((rf & Animal) && v.passengers.size() == capacity) y += r.id % 2 ? 270.0f : 90.0f;

        if (name == "minecraft:armor_stand") (MC >= 260400 ? r.bodyYRot : r.oldYRot) = r.oldBodyYRot = r.oldHeadYRot = r.headYRot = y;  // 26.4: ArmorStand.snapToYRot
        else if (rf & Living) r.bodyYRot = y;
        if (isMob(r)) {
            r.yRot = y;
            clampHead(r);
            const float limit = maxHeadYaw(r);
            if (name == "minecraft:goat") r.headYRot = y + std::clamp(mth::wrapDegrees(r.headYRot - y), -limit, limit);
        } else {
            const float d = mth::wrapDegrees(r.yRot - y);
            r.yRot = r.yRot + std::clamp(d, -105.0f, 105.0f) - d;
        }
    } else if ((rf & Living) && ((vf & Horse) || named(v, "minecraft:chicken"))) {
        r.bodyYRot = v.bodyYRot;
    } else if (r.local && v.rotateWithCart && named(v, "minecraft:minecart")) {
        double delta = std::fmod(double(v.cartRotation) - v.playerRotation, 360.0);
        if (delta >= 180) delta -= 360;
        else if (delta < -180) delta += 360;
        const float next = float(v.playerRotation + 0.5 * delta);
        r.yRot -= next - v.playerRotation;
        v.playerRotation = next;
    } else if ((vf & Pathfinder) && seat == 0 && (name == "minecraft:drowned" || name == "minecraft:skeleton" || name == "minecraft:bogged" ||
               name == "minecraft:parched" || name == "minecraft:stray" || name == "minecraft:wither_skeleton")) {
        static const int field = entityField("Mob.DATA_MOB_FLAGS_ID");
        if (!(value<int>(v, field) & 1)) r.bodyYRot = v.bodyYRot;
    }
}

}  // namespace motion
}  // namespace mc
