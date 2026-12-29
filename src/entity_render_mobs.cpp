#include "entity_render.h"
#include "json.h"
#include "pack.h"

#include <algorithm>

namespace mc::entity {
bool animals(Render& r);
bool creatures(Render& r);
bool illagers(Render& r);
void customHead(const EntityModel& m, const Render& r);
namespace {

bool skeleton(const std::string& t) {
    return t == "skeleton" || t == "wither_skeleton" || t == "stray" || t == "bogged" || t == "parched";
}

bool zombie(const std::string& t) {
    return t == "zombie" || t == "zombie_villager" || t == "husk" || t == "drowned" || t == "frostbite" || t == "zombified_piglin" || t == "giant";
}

bool aggressive(const EntityView& v) {
    return v.i("isAggressive", v.i("DATA_MOB_FLAGS_ID") & 4) != 0;
}

void look(EntityModel& m, const Render& r) {
    m["head"].xRot = r.xRot * kDegToRad;
    m["head"].yRot = r.yRot * kDegToRad;
}

float rotLerp(float a, float from, float to) {
    float d = to - from;
    while (d < -kPi) d += 2 * kPi;
    while (d >= kPi) d -= 2 * kPi;
    return from + a * d;
}

std::string piglinPose(const EntityView& v) {
    auto pose = v.str("armPose");
    if (!pose.empty()) return pose;
    const auto& main = v.item("mainhand");
    const auto& off = v.item("offhand").item;
    if (v.type == "piglin") {
        if (v.i("DATA_IS_DANCING")) return "DANCING";
        bool loved = off.compare(0, 17, "minecraft:golden_") == 0;
        for (auto id : {"gold_ore", "nether_gold_ore", "deepslate_gold_ore", "gold_block", "gilded_blackstone",
                        "light_weighted_pressure_plate", "gold_ingot", "bell", "clock", "glistering_melon_slice",
                        "enchanted_golden_apple", "raw_gold", "raw_gold_block"}) {
            if (off.compare(0, 10, "minecraft:") == 0 && off.compare(10, off.npos, id) == 0) loved = true;
        }
        if (v.i("lovedItem", loved)) return "ADMIRING_ITEM";
    }
    if (aggressive(v) && main.component("minecraft:tool")) return "ATTACKING_WITH_MELEE_WEAPON";
    if (v.i("DATA_IS_CHARGING_CROSSBOW")) return "CROSSBOW_CHARGE";
    if (const auto* c = main.component("minecraft:charged_projectiles"); c && !c->list.empty()) return "CROSSBOW_HOLD";
    return {};
}

void piglin(EntityModel& m, const Render& r) {
    const auto& v = r.v;
    const float freq = r.age * .1f + r.walkPos * .5f, amp = .08f + r.walkSpeed * .4f;
    const float angle = (v.baby ? 5 : 30) * kDegToRad;
    m["left_ear"].zRot = -angle - mth::cos(freq * 1.2f) * amp;
    m["right_ear"].zRot = angle + mth::cos(freq) * amp;
    if (v.type == "zombified_piglin") return;
    const auto action = piglinPose(v);
    const bool left = v.i("leftHanded", v.i("DATA_MOB_FLAGS_ID") & 2) != 0;
    auto& main = m[left ? "left_arm" : "right_arm"];
    auto& off = m[left ? "right_arm" : "left_arm"];
    if (action == "DANCING") {
        const float time = r.age / 60, dy = mth::sin(time * 40);
        m["right_ear"].zRot = kPi / 6 + kDegToRad * mth::sin(time * 30) * 10;
        m["left_ear"].zRot = -kPi / 6 - kDegToRad * mth::cos(time * 30) * 10;
        m["head"].x += mth::sin(time * 10);
        m["head"].y += dy + .4f;
        m["right_arm"].zRot = kDegToRad * (70 + mth::cos(time * 40) * 10);
        m["left_arm"].zRot = -m["right_arm"].zRot;
        m["right_arm"].y += dy * .5f - .5f;
        m["left_arm"].y += dy * .5f + .5f;
        m["body"].y += dy * .35f;
    } else if (action == "ATTACKING_WITH_MELEE_WEAPON" && r.attack == 0) {
        main.xRot = -1.8f;
    } else if (action == "CROSSBOW_HOLD") {
        main.yRot = m["head"].yRot + (left ? .3f : -.3f);
        off.yRot = m["head"].yRot + (left ? -.6f : .6f);
        main.xRot = -kPi / 2 + m["head"].xRot + .1f;
        off.xRot = -1.5f + m["head"].xRot;
    } else if (action == "CROSSBOW_CHARGE") {
        float duration = v.f("maxCrossbowChageDuration", v.f("maxCrossbowChargeDuration", 25));
        float a = std::clamp(v.f("ticksUsingItem", r.hands().useTicks), 0.f, duration) / duration;
        main.yRot = left ? .8f : -.8f;
        main.xRot = -.97079635f;
        off.yRot = mth::lerp(a, .4f, .85f) * (left ? -1 : 1);
        off.xRot = mth::lerp(a, main.xRot, -kPi / 2);
    } else if (action == "ADMIRING_ITEM") {
        m["head"].xRot = .5f;
        m["head"].yRot = 0;
        off.yRot = left ? -.5f : .5f;
        off.xRot = -.9f;
    }
}

void villager(EntityModel& m, const Render& r) {
    look(m, r);
    if (r.v.i("isUnhappy", r.v.i("DATA_UNHAPPY_COUNTER")) > 0) {
        m["head"].zRot = .3f * mth::sin(.45f * r.age);
        m["head"].xRot = .4f;
    }
    m["right_leg"].xRot = mth::cos(r.walkPos * .6662f) * 1.4f * r.walkSpeed * .5f;
    m["left_leg"].xRot = mth::cos(r.walkPos * .6662f + kPi) * 1.4f * r.walkSpeed * .5f;
    m["right_leg"].yRot = m["left_leg"].yRot = 0;
}

void profession(const EntityModel& m, const Render& r, const std::string& layer) {
    const auto& v = r.v;
    if (v.invisible) return;
    const Nbt* data = nullptr;
    for (const auto& [key, value] : v.data) {
        if (std::string_view(key).substr(key.rfind('.') + 1) == "DATA_VILLAGER_DATA") data = &value;
    }
    auto stripNamespace = [](std::string key) {
        if (key.compare(0, 10, "minecraft:") == 0) key.erase(0, 10);
        return key;
    };
    const auto type = stripNamespace(v.variant.empty() && data ? data->string("type") : v.variant);
    if (type.empty()) return;
    const auto base = "textures/entity/" + v.type + "/";
    const auto typePath = base + (v.baby ? "baby/" : "type/") + type + ".png";
    auto headwear = [&](const std::string& path, std::string fallback) {
        try {
            if (auto section = r.cb.file(base + path + ".png", true).find("villager")) return section->string("hat", "none");
        } catch (const JsonError&) {}
        return fallback;
    };
    const auto job = stripNamespace(v.str("profession", data ? data->string("profession", "none") : "none"));
    const auto hat = headwear("profession/" + job, v.str("professionHat", "none"));
    if (hat == "none" || (hat == "partial" && headwear("type/" + type, v.str("typeHat")) != "full")) {
        r.draw(m, r.pose, typePath, "entity_cutout", v.light, r.overlay, 0xffffffff, nullptr, {}, 1);
    } else {
        auto bare = r.models.bake(layer + "_no_hat");
        if (v.type == "villager") villager(bare, r);
        else setupHumanoid(bare, r);
        r.draw(bare, r.pose, typePath, "entity_cutout", v.light, r.overlay, 0xffffffff, nullptr, {}, 1);
    }
    if (job == "none" || v.baby) return;
    r.draw(m, r.pose, base + "profession/" + job + ".png", "entity_cutout", v.light, r.overlay, 0xffffffff, nullptr, {}, 2);
    if (job == "nitwit") return;
    constexpr const char* badge[] = {"stone", "iron", "gold", "emerald", "diamond"};
    const int level = std::clamp(v.i("level", data ? data->i32("level", 1) : 1), 1, 5);
    r.draw(m, r.pose, base + "profession_level/" + badge[level - 1] + ".png", "entity_cutout", v.light, r.overlay, 0xffffffff, nullptr, {}, 3);
}

void biped(Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    const bool bones = skeleton(t), pig = t == "piglin" || t == "piglin_brute" || t == "zombified_piglin";
    const std::string suffix = !bones && v.baby && t != "piglin_brute" && t != "giant" ? "_baby" : "";
    const std::string family = bones ? "skeleton" : pig ? "piglin" : t == "zombie_villager" ? t : "zombie";
    const auto layer = t + suffix, base = "textures/entity/" + family + "/";
    auto m = r.models.bake(layer);
    r.livingStart();
    const bool converting = v.i("isConverting", v.i(t == "zombie_villager" ? "DATA_CONVERTING_ID" : "DATA_DROWNED_CONVERSION_ID")) != 0;
    // AbstractZombieRenderer: 26.4 는 얼어 프로스트바이트가 되는 동안에도 떤다. 26.3 에는 이 칸이 없다.
    const bool freezing = t != "zombie_villager" && v.i("DATA_FROSTBITE_CONVERSION_ID") != 0;
    r.rotations(90, bones ? v.i("isShaking", v.i("DATA_STRAY_CONVERSION_ID")) != 0 : converting || freezing);
    if (t == "drowned" && r.swim > 0) {
        const float pivot = v.height / 2 / v.scale;
        r.pose.translate(0, pivot, 0).rotateX(mth::lerp(r.swim, 0.f, -10.f - r.xRot) * kDegToRad).translate(0, -pivot, 0);
    }
    r.livingEnd();
    setupHumanoid(m, r);
    if (t == "bogged") m["mushrooms"].visible = !v.i("isSheared", v.i("DATA_SHEARED"));
    r.body(m, base + (t == "giant" ? "zombie" : layer) + ".png", pig ? "entity_translucent" : "entity_cutout");
    humanoidLayers(m, r, layer);
    if (t == "zombie_villager") profession(m, r, layer);
    if (!v.invisible && (t == "stray" || t == "bogged" || t == "drowned" || (t == "frostbite" && !v.baby))) {
        auto outer = r.models.bake(layer + "#outer");
        setupHumanoid(outer, r);
        r.draw(outer, r.pose, base + (bones ? t + "_overlay" : t + "_outer_layer" + suffix) + ".png", "entity_cutout", v.light, r.overlay, 0xffffffff, nullptr, {}, 1);
    }
}

void spider(Render& r) {
    auto m = r.models.bake(r.v.type);
    look(m, r);
    const float phase[] = {0, kPi, kPi / 2, kPi * 1.5f};
    static constexpr std::string_view rightLeg[] = {"right_hind_leg","right_middle_hind_leg","right_middle_front_leg","right_front_leg"};
    static constexpr std::string_view leftLeg[] = {"left_hind_leg","left_middle_hind_leg","left_middle_front_leg","left_front_leg"};
    const float a = r.walkPos * .6662f;
    for (int i = 0; i < 4; ++i) {
        auto& right = m[rightLeg[i]];
        auto& left = m[leftLeg[i]];
        const float swing = -(mth::cos(a * 2 + phase[i]) * .4f) * r.walkSpeed;
        const float step = std::abs(mth::sin(a + phase[i]) * .4f) * r.walkSpeed;
        right.yRot += swing;
        left.yRot -= swing;
        right.zRot += step;
        left.zRot -= step;
    }
    r.livingStart();
    r.rotations(180);
    r.livingEnd();
    static const std::string skins[] = {"textures/entity/spider/spider.png","textures/entity/spider/cave_spider.png"};
    static const std::string eyes = "textures/entity/spider/spider_eyes.png";
    r.body(m, skins[r.v.type=="cave_spider"]);
    r.draw(m, r.pose, eyes, "eyes", r.v.light, kNoOverlay, 0xffffffff, nullptr, {}, 1);
}

void creeper(Render& r) {
    const auto& v = r.v;
    const float a = v.f("swelling", mth::lerp(v.partialTick, v.f("oldSwell"), v.f("swell")) / (v.f("maxSwell", 30) - 2));
    const float wobble = 1 + mth::sin(a * 100) * a * .01f;
    float g = std::clamp(a, 0.f, 1.f);
    g *= g;
    g *= g;
    const float width = (1 + g * .4f) * wobble;
    r.livingStart();
    r.rotations();
    r.livingEnd(width, (1 + g * .1f) / wobble, width);
    if (int(a * 10) % 2) r.overlay |= int(std::clamp(a, .5f, 1.f) * 15);
    auto setup = [&](std::string_view layer) {
        auto m = r.models.bake(layer);
        look(m, r);
        // 크리퍼의 좌우 다리 필드는 모델 부품 이름과 반대다.
        m["left_hind_leg"].xRot = m["right_front_leg"].xRot = mth::cos(r.walkPos * .6662f) * 1.4f * r.walkSpeed;
        m["right_hind_leg"].xRot = m["left_front_leg"].xRot = mth::cos(r.walkPos * .6662f + kPi) * 1.4f * r.walkSpeed;
        return m;
    };
    r.body(setup("creeper"), "textures/entity/creeper/creeper.png");
    if (v.i("isPowered", v.i("DATA_IS_POWERED"))) {
        const float uv = std::fmod(r.age * .01f, 1.f);
        r.draw(setup("creeper#armor"), r.pose, "textures/entity/creeper/creeper_armor.png", "energy_swirl", v.light, kNoOverlay,
               0xff808080, nullptr, Mat4{}.translate(uv, uv, 0), 1);
    }
}

void cube(Render& r) {
    const auto& v = r.v;
    const bool slime = v.type == "slime";
    const float size = v.f("size", v.f("ID_SIZE", 1)), squish = mth::lerp(v.partialTick, v.f("oSquish", v.f("squish")), v.f("squish"));
    const float w = 1.f / (squish / (size * .5f + 1) + 1);
    r.livingStart();
    r.rotations();
    r.pose.scale(-1, -1, 1);
    if (slime) r.pose.scale(.999f, .999f, .999f).translate(0, .001f, 0);
    r.pose.scale(w * size, 1.f / w * size, w * size).translate(0, -1.501f, 0);
    auto m = r.models.bake(v.type);
    if (!slime) {
        static constexpr std::string_view cubes[] = {"cube0","cube1","cube2","cube3","cube4","cube5","cube6","cube7"};
        for (int i = 0; i < 8; ++i) m[cubes[i]].y = float(i - 4) * std::max(0.f, squish) * 1.7f;
        r.body(m, "textures/entity/slime/magmacube.png");
    } else {
        constexpr auto path = "textures/entity/slime/slime.png";
        r.body(m, path);
        if (!v.invisible || v.glowing)
            r.draw(r.models.bake("slime#outer"), r.pose, path, v.invisible ? "outline" : "entity_translucent", v.light, r.overlay, 0xffffffff, nullptr, {}, 1);
    }
}

float triangle(float x, float period) {
    return (std::abs(std::fmod(x, period) - period * .5f) - period * .25f) / (period * .25f);
}

void golem(Render& r) {
    const auto& v = r.v;
    auto m = r.models.bake("iron_golem");
    look(m, r);
    const float attack = v.f("attackTicksRemaining", v.f("attackAnimationTick") - v.partialTick);
    const float flower = v.f("offerFlowerTick"), wave = triangle(r.walkPos, 13);
    if (attack > 0) {
        m["right_arm"].xRot = m["left_arm"].xRot = -2 + 1.5f * triangle(attack, 10);
    } else if (flower > 0) {
        m["right_arm"].xRot = -.8f + .025f * triangle(flower, 70);
        m["left_arm"].xRot = 0;
    } else {
        m["right_arm"].xRot = (-.2f + 1.5f * wave) * r.walkSpeed;
        m["left_arm"].xRot = (-.2f - 1.5f * wave) * r.walkSpeed;
    }
    m["right_leg"].xRot = -1.5f * wave * r.walkSpeed;
    m["left_leg"].xRot = 1.5f * wave * r.walkSpeed;
    r.livingStart();
    r.rotations();
    if (r.walkSpeed >= .01) r.pose.rotateZ(6.5f * triangle(r.walkPos + 6, 13) * kDegToRad);
    r.livingEnd();
    r.body(m, "textures/entity/iron_golem/iron_golem.png");
    const float fraction = v.f("DATA_HEALTH_ID", 100) / v.f("maxHealth", 100);
    const auto cracks = v.str("crackiness", fraction < .25f ? "high" : fraction < .5f ? "medium" : fraction < .75f ? "low" : "none");
    if (!v.invisible && cracks != "none")
        r.draw(m, r.pose, "textures/entity/iron_golem/iron_golem_crackiness_" + cracks + ".png", "entity_cutout", v.light, r.overlay, 0xffffffff, nullptr, {}, 1);
    if (flower > 0 && r.cb.block && v.i("flowerBlock") > 0) {
        EntityPose p = r.pose;
        m["right_arm"].apply(p);
        p.translate(-1.1875f, 1.0625f, -.9375f).translate(.5f, .5f, .5f).scale(.5f, .5f, .5f).rotateX(-90 * kDegToRad).translate(-.5f, -.5f, -.5f);
        r.cb.block(v.i("flowerBlock"), p, v.light, kNoOverlay);
    }
}

void winged(Render& r) {
    const auto& v = r.v;
    const bool allay = v.type == "allay", charge = v.i("isCharging", v.i("DATA_FLAGS_ID") & 1) != 0;
    const bool left = v.i("leftHanded", v.i("DATA_MOB_FLAGS_ID") & 2) != 0;
    const auto& rightItem = v.item(left ? "offhand" : "mainhand");
    const auto& leftItem = v.item(left ? "mainhand" : "offhand");
    r.livingStart();
    r.rotations();
    r.livingEnd();
    auto m = r.models.bake(v.type);
    auto& rr = m["right_arm"];
    auto& ll = m["left_arm"];
    auto& right = m["right_wing"];
    auto& wing = m["left_wing"];
    if (allay) {
        // 완성된 레이어의 첫 자식도 root라는 이름이다.
        auto& root = m.parts.at(1);
        const float flap = mth::cos(r.age * 20 * kDegToRad + r.walkPos) * kPi * .15f + r.walkSpeed;
        const float idle = r.age * 9 * kDegToRad, fly = std::min(r.walkSpeed / .3f, 1.f);
        const float hold = v.f("holdingAnimationProgress", mth::lerp(v.partialTick, v.f("holdingItemAnimationTicks0"), v.f("holdingItemAnimationTicks")) / 5);
        if (v.i("isDancing", v.i("DATA_DANCING"))) {
            const float a = mth::cos(r.age * 8 * kDegToRad + r.walkSpeed);
            const float spin = v.f("spinningProgress", mth::lerp(v.partialTick, v.f("spinningAnimationTicks0"), v.f("spinningAnimationTicks")) / 15);
            if (v.i("isSpinning", std::fmod(v.f("dancingAnimationTicks"), 55.f) < 15)) root.yRot = (kPi * 4) * spin;
            root.zRot = a * 16 * kDegToRad * (1 - spin);
            m["head"].yRot = a * 30 * kDegToRad * (1 - spin);
            m["head"].zRot = a * 14 * kDegToRad * (1 - spin);
        } else look(m, r);
        wing.xRot = right.xRot = .43633232f * (1 - fly);
        right.yRot = -kPi / 4 + flap;
        wing.yRot = kPi / 4 - flap;
        m["body"].xRot = fly * (kPi / 4);
        root.y += float(std::cos(double(idle))) * .25f * (1 - fly);
        rr.xRot = ll.xRot = hold * mth::lerp(fly, -kPi / 3, -1.134464f);
        rr.zRot = .43633232f - mth::cos(idle + kPi * 1.5f) * kPi * .075f * ((1 - fly) * (1 - hold));
        ll.zRot = -rr.zRot;
        rr.yRot = .27925268f * hold;
        ll.yRot = -rr.yRot;
        r.body(m, "textures/entity/allay/allay.png", "entity_translucent");
    } else {
        look(m, r);
        const float bob = mth::cos(r.age * 5.5f * kDegToRad) * .1f;
        rr.zRot = kPi / 5 + bob;
        ll.zRot = -rr.zRot;
        m["body"].xRot = charge ? 0.f : kPi / 20;
        if (charge) {
            const bool empty = rightItem.empty() && leftItem.empty();
            if (empty || !rightItem.empty()) {
                rr.xRot = empty ? -1.2217305f : 3.6651914f;
                rr.yRot = kPi / 12;
                rr.zRot = -.47123888f - bob;
            }
            if (empty || !leftItem.empty()) {
                ll.xRot = empty ? -1.2217305f : 3.6651914f;
                ll.yRot = -kPi / 12;
                ll.zRot = .47123888f + bob;
            }
        }
        wing.yRot = 1.0995574f + mth::cos(r.age * 45.836624f * kDegToRad) * kDegToRad * 16.2f;
        right.yRot = -wing.yRot;
        wing.xRot = right.xRot = right.zRot = .47123888f;
        wing.zRot = -.47123888f;
        r.body(m, charge ? "textures/entity/illager/vex_charging.png" : "textures/entity/illager/vex.png", "entity_translucent");
    }
    if (r.cb.item) for (bool isLeft : {false, true}) {
        const auto& item = isLeft ? leftItem : rightItem;
        if (item.empty()) continue;
        EntityPose p = r.pose;
        m.apply(p, "body");
        if (allay) {
            p.translate(0, .0625f, .1875f).rotateX(rr.xRot).scale(.7f, .7f, .7f).translate(.0625f, 0, 0);
        } else {
            (isLeft ? ll : rr).apply(p);
            p.scale(.55f, .55f, .55f).translate(isLeft ? -.046875f : .046875f, -.15625f, .078125f);
        }
        p.rotateX(-90 * kDegToRad).rotateY(180 * kDegToRad).translate(isLeft ? -.0625f : .0625f, .125f, -.625f);
        r.cb.item(item, isLeft ? ItemDisplayContext::ThirdPersonLeftHand : ItemDisplayContext::ThirdPersonRightHand, p, v.light, kNoOverlay);
    }
}

void warden(Render& r) {
    const auto& v = r.v;
    const float tendril = v.f("tendrilAnimation", mth::lerp(v.partialTick, v.f("tendrilTicksO"), v.f("tendrilTicks")) / 10);
    const float heart = v.f("heartAnimation", mth::lerp(v.partialTick, v.f("heartTicksO"), v.f("heartTicks")) / 10);
    auto model = [&](const std::string& layer) {
        auto m = r.models.bake(layer);
        look(m, r);
        const float pos = r.walkPos * .8662f, speed = std::min(.5f, 3 * r.walkSpeed), slow = std::min(.35f, speed);
        const float c = mth::cos(pos), s = mth::sin(pos);
        auto& h = m["head"];
        auto& b = m["body"];
        h.zRot += .3f * s * speed;
        h.xRot += 1.2f * mth::cos(pos + kPi / 2) * slow;
        b.zRot = .1f * s * speed;
        b.xRot = c * slow;
        m["left_leg"].xRot = c * speed;
        m["right_leg"].xRot = mth::cos(pos + kPi) * speed;
        m["left_arm"].xRot = -(.8f * c * speed);
        m["right_arm"].xRot = -(.8f * s * speed);
        for (bool left : {true, false}) {
            auto& arm = m[left ? "left_arm" : "right_arm"];
            arm.yRot = arm.zRot = 0;
            arm.y = -13;
            arm.z = 1;
            arm.x = left ? 13.f : -13.f;
        }
        h.zRot += .06f * mth::cos(r.age * .1f);
        h.xRot += .06f * mth::sin(r.age * .1f);
        b.zRot += .025f * mth::sin(r.age * .1f);
        b.xRot += .025f * mth::cos(r.age * .1f);
        m["left_tendril"].xRot = tendril * float(std::cos(r.age * 2.25) * 3.141592653589793 * .1f);
        m["right_tendril"].xRot = -m["left_tendril"].xRot;
        auto apply = [&](const char* key, const char* anim) {
            auto it = v.animations.find(key);
            if (it == v.animations.end()) it = v.animations.find(anim);
            if (it != v.animations.end()) {
                const auto ms = std::int64_t((r.age - float(it->second)) * 50);
                r.models.animate(m, anim, float(ms) / 1000);
            }
        };
        apply("attackAnimationState", "WardenAnimation.WARDEN_ATTACK");
        apply("sonicBoomAnimationState", "WardenAnimation.WARDEN_SONIC_BOOM");
        apply("diggingAnimationState", "WardenAnimation.WARDEN_DIG");
        apply("emergeAnimationState", "WardenAnimation.WARDEN_EMERGE");
        apply("roarAnimationState", "WardenAnimation.WARDEN_ROAR");
        apply("sniffAnimationState", "WardenAnimation.WARDEN_SNIFF");
        return m;
    };
    r.livingStart();
    r.rotations();
    r.livingEnd();
    const std::string path = "textures/entity/warden/warden";
    r.body(model("warden"), path + ".png");
    if (v.invisible) return;
    auto glow = [&](const char* layer, const char* suffix, float alpha) {
        if (alpha > 1e-5f) r.draw(model(layer), r.pose, path + suffix + ".png", "entity_translucent_emissive", v.light, r.overlay,
                                  (std::uint32_t(mth::floor(alpha * 255)) << 24) | 0xffffff, nullptr, {}, 1);
    };
    glow("warden#bioluminescent", "_bioluminescent_layer", 1);
    glow("warden#pulsating_spots", "_pulsating_spots_1", mth::cos(r.age * .045f) * .25f);
    glow("warden#pulsating_spots", "_pulsating_spots_2", mth::cos(r.age * .045f + kPi) * .25f);
    glow("warden#tendrils", "", tendril);
    glow("warden#heart", "_heart", heart);
}

void wither(Render& r) {
    const auto& v = r.v;
    const float inv = v.f("invulnerableTicks", std::max(0.f, v.f("DATA_ID_INV") - v.partialTick));
    const float size = inv > 0 ? 2 - inv / 220 * .5f : 2;
    const int ticks = mth::floor(inv);
    const bool flash = ticks > 0 && (ticks > 80 || ticks / 5 % 2 != 1);
    auto model = [&](std::string_view layer) {
        auto m = r.models.bake(layer);
        const float wave = mth::cos(r.age * .1f), rib = (.065f + .05f * wave) * kPi;
        m["ribcage"].xRot = rib;
        auto& tail = m["tail"];
        tail.x = -2;
        tail.y = 6.9f + mth::cos(rib) * 10;
        tail.z = -.5f + mth::sin(rib) * 10;
        tail.xRot = (.265f + .1f * wave) * kPi;
        m["center_head"].xRot = r.xRot * kDegToRad;
        m["center_head"].yRot = r.yRot * kDegToRad;
        m["right_head"].xRot = v.f("xHeadRots0") * kDegToRad;
        m["left_head"].xRot = v.f("xHeadRots1") * kDegToRad;
        m["right_head"].yRot = (v.f("yHeadRots0") - r.bodyRot) * kDegToRad;
        m["left_head"].yRot = (v.f("yHeadRots1") - r.bodyRot) * kDegToRad;
        return m;
    };
    r.livingStart();
    r.rotations();
    r.livingEnd(size, size, size);
    r.body(model("wither"), flash ? "textures/entity/wither/wither_invulnerable.png" : "textures/entity/wither/wither.png");
    if (v.i("isPowered", v.f("DATA_HEALTH_ID", 300) <= v.f("maxHealth", 300) * .5f)) {
        const float x = std::fmod(mth::cos(r.age * .02f) * 3, 1.f), y = std::fmod(r.age * .01f, 1.f);
        r.draw(model("wither#armor"), r.pose, "textures/entity/wither/wither_armor.png", "energy_swirl", v.light, kNoOverlay,
               0xff808080, nullptr, Mat4{}.translate(x, y, 0), 1);
    }
}

void sulfur(Render& r) {
    const auto& v = r.v;
    const float size = v.f("size", v.f("ID_SIZE", 1)), fuse = v.f("fuseRemainingTicks", v.f("fuse") > 0 ? v.f("fuse") - v.partialTick + 1 : 0);
    const int contained = v.i("containedBlock");
    const float squish = contained ? 0.f : mth::lerp(v.partialTick, v.f("oSquish", v.f("squish")), v.f("squish"));
    const float w = 1.f / (squish / (size * .5f + 1) + 1), scale = v.baby ? 1.f : .5f;
    r.livingStart();
    r.rotations();
    r.pose.scale(-1, -1, 1).scale(.999f, .999f, .999f).translate(0, .001f, 0).scale(w * size, 1.f / w * size, w * size);
    if (fuse > 0 && fuse < 10) {
        float q = 1 - fuse / 10;
        q *= q;
        float s = 1 + q * q * .3f;
        r.pose.scale(s, s, s);
    }
    r.pose.scale(scale, scale, scale).translate(-0.f, (v.baby ? 1.24f : .98f) - (v.invisible ? 0.f : .0625f), -0.f).translate(0, -1.501f, 0);
    const std::string layer = v.baby ? "sulfur_cube_small" : "sulfur_cube", suffix = v.baby ? "_small.png" : ".png";
    auto m = r.models.bake(layer);
    r.body(m, "textures/entity/sulfur_cube/sulfur_cube_outer" + suffix, "entity_translucent");
    const auto& item = v.item("body").item;
    if (item.find("_skull") == std::string::npos && item.find("_head") == std::string::npos) {
        const int overlay = fuse > 0 && int(fuse / 5) % 2 == 0 ? kNoOverlay | 15 : r.overlay;
        if (contained && r.cb.block) {
            EntityPose p = r.pose;
            p.rotateX(180 * kDegToRad);
            if (v.baby) p.scale(.5f, .5f, .5f);
            r.cb.block(contained, p.translate(-.5f, -.518f, -.5f), v.light, overlay);
        } else if (!contained && !v.invisible) {
            r.draw(r.models.bake(layer + "#inner"), r.pose, "textures/entity/sulfur_cube/sulfur_cube_inner" + suffix,
                   "entity_translucent", v.light, overlay, 0xffffffff, nullptr, {}, -1);
        }
    }
    customHead(m, r);
}

void shulker(Render& r) {
    const auto& v = r.v;
    const int face = v.i("attachFace", v.i("DATA_ATTACH_FACE_ID"));
    if (v.revision < 0) r.pose.translate(v.f("renderOffsetX"), v.f("renderOffsetY"), v.f("renderOffsetZ"));
    else if (const int left = v.i("oldAttachUntil") - v.tickCount; left > 0 && !v.parent) {
        double a = (float(left) - v.partialTick) / 6.;
        a *= a;
        a *= v.scale;
        auto coord = [&](int i, int old) {
            return float(mth::lerp(double(v.partialTick), v.prevPos[i], v.pos[i]) - v.camera[i] + (old - mth::floor(v.pos[i])) * a);
        };
        r.pose = {};
        r.pose.translate(coord(0, v.i("oldAttachX")), coord(1, v.i("oldAttachY")), coord(2, v.i("oldAttachZ")));
    }
    r.livingStart();
    r.bodyRot += 180;
    r.rotations();
    r.bodyRot -= 180;
    if (face) {
        const float roll = face == 3 ? kPi : face == 4 ? -kPi / 2 : face == 5 ? kPi / 2 : 0;
        r.pose.translate(0, .5f, 0).rotate(Quat::axis(1, 0, 0, face == 1 ? kPi : kPi / 2) * Quat::axis(0, 0, 1, roll)).translate(0, -.5f, 0);
    }
    r.livingEnd();
    auto m = r.models.bake("shulker");
    const float peek = mth::lerp(v.partialTick, v.f("peekAmountO", v.f("peekAmount")), v.f("peekAmount"));
    const float angle = (.5f + peek) * kPi, q = -1 + mth::sin(angle);
    auto& lid = m["lid"];
    lid.x = lid.z = 0;
    lid.y = 16 + mth::sin(angle) * 8 + (angle > kPi ? mth::sin(r.age * .1f) * .7f : 0.f);
    lid.yRot = peek > .3f ? q * q * q * q * kPi * .125f : 0;
    m["head"].xRot = r.xRot * kDegToRad;
    m["head"].yRot = (v.f("yHeadRot", v.headYaw) - 180 - v.f("yBodyRot", v.bodyYaw)) * kDegToRad;
    constexpr const char* dyes[] = {"white","orange","magenta","light_blue","yellow","lime","pink","gray","light_gray","cyan","purple","blue","brown","green","red","black"};
    const int shade = v.i("color", v.i("DATA_COLOR_ID", 16));
    std::string texture = "textures/entity/shulker/shulker";
    if (shade >= 0 && shade < 16) texture += std::string("_") + dyes[shade];
    r.body(m, texture + ".png", "entity_cutout_z_offset");
}

void parrot(Render& r) {
    const auto& v = r.v;
    r.livingStart();
    r.rotations();
    r.livingEnd();
    auto m = r.models.bake("parrot");
    look(m, r);
    const float flap = mth::lerp(v.partialTick, v.f("oFlap", v.f("flap")), v.f("flap"));
    const float speed = mth::lerp(v.partialTick, v.f("oFlapSpeed", v.f("flapSpeed")), v.f("flapSpeed"));
    const float wave = v.f("flapAngle", (mth::sin(flap) + 1) * speed);
    const auto pose = v.str("parrotPose", v.i("party") ? "party" : v.i("DATA_FLAGS_ID") & 1 ? "sitting" : v.i("onGround") ? "standing" : "flying");
    const bool party = pose == "party", sit = pose == "sitting";
    const float y = party ? mth::sin(r.age) : sit ? 1.9f : wave * .3f;
    for (auto part : {"head", "body", "tail", "left_wing", "right_wing"}) {
        m[part].y += y;
        if (party) m[part].x += mth::cos(r.age);
    }
    m["right_wing"].zRot = sit ? .0873f : .0873f + wave;
    m["left_wing"].zRot = -m["right_wing"].zRot;
    if (party) {
        m["left_leg"].zRot = -.34906584f;
        m["right_leg"].zRot = .34906584f;
        m["head"].xRot = m["head"].yRot = 0;
        m["head"].zRot = y * .4f;
    } else {
        const float c = mth::cos(r.walkPos * .6662f);
        for (bool left : {false, true}) {
            auto& leg = m[left ? "left_leg" : "right_leg"];
            leg.y += y;
            if (sit) leg.xRot += kPi / 2;
            if (pose == "flying") leg.xRot += .6981317f;
            if (pose == "standing") leg.xRot += (left ? c : mth::cos(r.walkPos * .6662f + kPi)) * 1.4f * r.walkSpeed;
        }
        m["tail"].xRot += sit ? kPi / 6 : c * .3f * r.walkSpeed;
    }
    constexpr const char* variants[] = {"red_blue", "blue", "green", "yellow_blue", "grey"};
    const std::string skin = v.variant.empty() ? variants[std::clamp(v.i("DATA_VARIANT_ID"), 0, 4)] : v.variant;
    r.body(m, "textures/entity/parrot/parrot_" + (skin == "gray" ? "grey" : skin) + ".png");
}

void panda(Render& r) {
    const auto& v = r.v;
    const int flags = v.i("DATA_ID_FLAGS");
    const bool sit = v.i("isSitting", flags & 8) != 0, eat = v.i("isEating", v.i("EAT_COUNTER")) != 0, scared = v.i("isScared") != 0;
    const auto amount = [&](const char* key, const char* old) { return mth::lerp(v.partialTick, v.f(old, v.f(key)), v.f(key)); };
    const float rest = amount("sitAmount", "sitAmountO"), lie = amount("lieOnBackAmount", "lieOnBackAmountO");
    const float roll = v.baby ? 0.f : amount("rollAmount", "rollAmountO");
    const float time = v.f("rollTime", v.i("rollCounter") > 0 ? v.f("rollCounter") + v.partialTick : 0.f);
    r.livingStart();
    r.rotations();
    if (time > 0) {
        const float tick = std::floor(time), y = v.baby ? .3f : .8f;
        const int part = std::min(3, int(tick) / 8);
        const float start = float(part) * 90, step = tick - float(part) * 8;
        const float from = part ? start + 90 * (step / 7) : 90 * step / 7, to = start + 90 * (step + 1) / 7;
        const float a = step < 7 ? mth::lerp(time - tick, from, to) : from;
        const float height = part == 0 ? (y + .2f) * (a / 90) : part == 1 ? y + .2f + (y - .2f) * (a - 90) / 90 :
                             part == 2 ? y + y * (270 - a) / 90 : y * ((360 - a) / 90);
        r.pose.translate(0, height, 0).rotateX(-a * kDegToRad);
    }
    if (rest > 0) {
        r.pose.translate(0, .8f * rest, 0).rotateX(mth::lerp(rest, r.xRot, r.xRot + 90) * kDegToRad).translate(0, -rest, 0);
        if (scared) {
            r.pose.rotateY(float(std::cos(double(r.age * 1.25f)) * 3.141592653589793 * .05f) * kDegToRad);
            if (v.baby) r.pose.translate(0, .8f, .55f);
        }
    }
    if (lie > 0) r.pose.translate(0, (v.baby ? .5f : 1.3f) * lie, 0).rotateX(mth::lerp(lie, r.xRot, r.xRot + 180) * kDegToRad);
    r.livingEnd();
    auto m = r.models.bake(v.baby ? "panda_baby" : "panda");
    auto& head = m["head"];
    auto& body = m["body"];
    auto& rf = m["right_front_leg"];
    auto& lf = m["left_front_leg"];
    auto& rh = m["right_hind_leg"];
    auto& lh = m["left_hind_leg"];
    look(m, r);
    rh.xRot = lf.xRot = mth::cos(r.walkPos * .6662f) * 1.4f * r.walkSpeed;
    lh.xRot = rf.xRot = mth::cos(r.walkPos * .6662f + kPi) * 1.4f * r.walkSpeed;
    const float wave = mth::sin(.6f * r.age);
    if (v.i("isUnhappy", v.i("UNHAPPY_COUNTER"))) {
        head.yRot = head.zRot = .35f * wave;
        rf.xRot = -.75f * mth::sin(.3f * r.age);
        lf.xRot = -rf.xRot;
    } else head.zRot = 0;
    if (v.i("isSneezing", flags & 2)) {
        const int tick = v.i("sneezeTime", v.i("SNEEZE_COUNTER"));
        if (tick < 15) head.xRot = -kPi / 4 * float(tick) / 14;
        else if (tick < 20) head.xRot = -kPi / 4;
    }
    if (rest > 0) {
        body.xRot = rotLerp(rest, body.xRot, v.baby ? .17453292f : 1.7407963f);
        if (v.baby) {
            body.z = mth::lerp(rest, body.z, -1.5f);
            head.z = mth::lerp(rest, head.z, -11.5f);
            head.y = mth::lerp(rest, head.y, 17.5f);
            for (auto leg : {&rf, &lf}) leg->z = mth::lerp(rest, leg->z, -5.f);
            for (auto leg : {&rh, &lh}) leg->z = mth::lerp(rest, leg->z, 3.f);
        } else head.xRot = rotLerp(rest, head.xRot, kPi / 2);
        rf.zRot = -.27079642f;
        lf.zRot = .27079642f;
        rh.zRot = .5707964f;
        lh.zRot = -.5707964f;
        if (eat || scared) {
            head.xRot = scared ? 2.1707964f : kPi / 2 + .2f * wave;
            rf.xRot = lf.xRot = scared ? -.9f : -.4f - .2f * wave;
        }
    } else rf.zRot = lf.zRot = rh.zRot = lh.zRot = 0;
    if (lie > 0) {
        rh.xRot = -.6f * mth::sin(r.age * .15f);
        lh.xRot = -rh.xRot;
        rf.xRot = .3f * mth::sin(r.age * .25f);
        lf.xRot = -rf.xRot;
        head.xRot = rotLerp(lie, head.xRot, kPi / 2);
    }
    if (roll > 0) {
        head.xRot = rotLerp(roll, head.xRot, 2.0561945f);
        rh.xRot = lf.xRot = -.5f * mth::sin(r.age * .5f);
        lh.xRot = rf.xRot = -rh.xRot;
    }
    constexpr const char* genes[] = {"normal", "lazy", "worried", "playful", "brown", "weak", "aggressive"};
    int id = std::clamp(v.i("MAIN_GENE_ID"), 0, 6);
    if ((id == 4 || id == 5) && id != v.i("HIDDEN_GENE_ID")) id = 0;
    const auto gene = v.variant.empty() ? genes[id] : v.variant;
    std::string skin = v.baby ? "panda_baby" : "panda";
    if (gene != "normal") skin = v.baby ? gene + "_" + skin : skin + "_" + gene;
    r.body(m, "textures/entity/panda/" + skin + ".png");
    if (r.cb.item && sit && !scared && !v.item("mainhand").empty()) {
        auto p = r.pose;
        p.translate(.1f, eat ? 1.4f - .09f * wave : 1.4f, eat ? -.6f - (.2f * wave + .2f) : -.6f);
        r.cb.item(v.item("mainhand"), ItemDisplayContext::Ground, p, v.light, kNoOverlay);
    }
}

void fox(Render& r) {
    const auto& v = r.v;
    const int flags = v.i("DATA_FLAGS_ID");
    const bool crouch = v.i("isCrouching", (flags & 4) || v.crouching) != 0, sleep = v.i("isSleeping", flags & 32) != 0;
    const bool jump = v.i("isPouncing", flags & 16) != 0, face = v.i("isFaceplanted", flags & 64) != 0;
    const float s = v.f("ageScale", v.baby ? .5f : 1.f);
    const float h = mth::lerp(v.partialTick, v.f("crouchAmountO", v.f("crouchAmount")), v.f("crouchAmount"));
    const float tilt = v.f("headRollAngle", mth::lerp(v.partialTick, v.f("interestedAngleO"), v.f("interestedAngle")) * .11f * kPi);
    r.livingStart();
    r.rotations();
    if (jump || face) r.pose.rotateX(-r.xRot * kDegToRad);
    r.livingEnd();
    auto m = r.models.bake(v.baby ? "fox_baby" : "fox");
    auto& head = m["head"];
    auto& body = m["body"];
    auto& tail = m["tail"];
    auto& rf = m["right_front_leg"];
    auto& lf = m["left_front_leg"];
    auto& rh = m["right_hind_leg"];
    auto& lh = m["left_hind_leg"];
    head.zRot = tilt;
    if (v.baby) r.models.animate(m, "FoxBabyAnimation.FOX_BABY_WALK", float(std::int64_t(r.walkPos * 50)) / 1000, std::min(1.f, r.walkSpeed * 2.5f));
    else {
        rh.xRot = lf.xRot = mth::cos(r.walkPos * .6662f) * 1.4f * r.walkSpeed;
        lh.xRot = rf.xRot = mth::cos(r.walkPos * .6662f + kPi) * 1.4f * r.walkSpeed;
    }
    if (crouch) {
        body.xRot += .10471976f;
        head.y += h * s;
        body.yRot = rh.zRot = lh.zRot = mth::cos(r.age) * .05f;
        rf.zRot = lf.zRot = body.yRot / 2;
        body.y += v.baby ? h / 6 : h;
    } else if (sleep) {
        rf.visible = lf.visible = rh.visible = lh.visible = false;
        body.zRot = -kPi / 2;
        if (v.baby) {
            body.xRot = -.17453292f;
            body.y += 1.5f;
            body.z -= 1.5f;
            body.x -= 1.5f;
            tail.xRot = -2.1816616f;
            tail.x -= .7f;
            tail.z += .6f;
            tail.y += .9f;
            head.x -= 2;
            head.y += 2.8f;
            head.z -= 4;
        } else {
            body.y += 5;
            tail.xRot = -2.6179938f;
            head.x += 2;
            head.y += 2.99f;
        }
    } else if (v.i("isSitting", flags & 1)) {
        head.xRot = head.yRot = 0;
        rf.xRot = lf.xRot = -kPi / 12;
        if (v.baby) {
            body.xRot = -.959931f;
            body.z -= 4.5f * s;
            body.y += 3 * s;
            tail.y -= .6f;
            tail.z -= 2 * s;
            tail.xRot = .95993114f;
            head.y -= .75f;
            rf.z -= 1.5f;
            lf.z -= 1.5f;
            rh.z -= 3.75f;
            lh.z -= 3.75f;
            rf.x += .01f;
            rh.x += .01f;
            lf.x -= .01f;
            lh.x -= .01f;
        } else {
            body.xRot = kPi / 6;
            body.y -= 7;
            body.z += 3;
            tail.xRot = kPi / 4;
            tail.z--;
            head.y -= 6.5f;
            head.z += 2.75f;
            for (auto leg : {&rh, &lh}) {
                leg->xRot = -1.3089969f;
                leg->y += 4;
                leg->z -= .25f;
            }
        }
    }
    if (jump && !v.baby) {
        body.y -= h / 2;
        head.y -= h / 2;
    }
    if (!sleep && !face && !crouch) look(m, r);
    if (sleep) {
        head.xRot = 0;
        head.yRot = -2.0943952f;
        head.zRot = mth::cos(r.age * .027f) / 22;
    }
    if (face) {
        // FoxModel은 본체와 입에 문 물건 레이어 준비 때 같은 모델을 한 번씩 움직인다.
        static thread_local float phase[2]{};
        float leg = v.f("legMotionPos", .67f);
        if (v.revision >= 0) {
            if (!v.invisible || v.seeInvisible || v.glowing) phase[v.baby] += .67f;
            leg = phase[v.baby];
            phase[v.baby] += .67f;
        }
        const float move = leg * .4662f;
        rh.xRot = lf.xRot = mth::cos(move) * .1f;
        lh.xRot = rf.xRot = mth::cos(move + kPi) * .1f;
    }
    std::string skin = "textures/entity/fox/fox";
    if (v.variant == "snow" || v.i("DATA_TYPE_ID") == 1) skin += "_snow";
    if (sleep) skin += "_sleep";
    r.body(m, skin + (v.baby ? "_baby.png" : ".png"));
    if (r.cb.item && !v.item("mainhand").empty()) {
        auto p = r.pose;
        p.translate(head.x / 16, head.y / 16, head.z / 16);
        if (v.baby) p.scale(.75f, .75f, .75f);
        p.rotateZ(tilt).rotateY(r.yRot * kDegToRad).rotateX(r.xRot * kDegToRad);
        if (sleep) p.translate(v.baby ? .4f : .46f, .26f, v.baby ? .15f : .22f);
        else p.translate(.06f, v.baby ? .26f : .27f, -.5f);
        p.rotateX(90 * kDegToRad);
        if (sleep) p.rotateZ(90 * kDegToRad);
        r.cb.item(v.item("mainhand"), ItemDisplayContext::Ground, p, v.light, kNoOverlay);
    }
}

} // namespace

// 공격 자세를 덮어쓴 뒤 상체 흔들림과 수영을 적용한다.
void setupUndeadArms(EntityModel& m, const Render& r) {
    const auto& v = r.v;
    if ((v.type == "piglin" || v.type == "piglin_brute") && r.attack > 0 && piglinPose(v) == "ATTACKING_WITH_MELEE_WEAPON") {
        // 이 자세는 보통 공격의 몸통 회전과 팔 위치 이동을 건너뛴다.
        m["body"].yRot = 0;
        const bool left = v.i("leftHanded", v.i("DATA_MOB_FLAGS_ID") & 2) != 0;
        const float a = mth::sin(r.attack * kPi), b = mth::sin((1 - (1 - r.attack) * (1 - r.attack)) * kPi);
        for (bool side : {false, true}) {
            const char* name = side ? "left_arm" : "right_arm";
            const auto& initial = m.layer->nodes[m.layer->index.at(name)].initial;
            auto& arm = m[name];
            arm.x = initial.x;
            arm.z = initial.z;
            arm.zRot = (mth::cos(r.age * .09f) * .05f + .05f) * (side ? -1 : 1);
            arm.yRot = (side ? -kPi : kPi) / 20;
            arm.xRot = side == left ? -1.8849558f + mth::cos(r.age * .09f) * .15f : mth::cos(r.age * .19f) * .5f;
            arm.xRot += a * (side == left ? 2.2f : 1.2f) - b * .4f;
            arm.xRot += mth::sin(r.age * .067f) * .05f * (side ? -1 : 1);
        }
        return;
    }
    if (!zombie(v.type)) return;
    const auto& weapon = v.item("mainhand").item;
    const auto& hands = r.hands();
    if (hands.right == ArmPose::Spear || hands.left == ArmPose::Spear) return;
    const bool raised = !v.baby || v.item("mainhand").empty();
    const float swing = (raised ? 1 : -1) * mth::sin(r.attack * kPi);
    const float swingX = mth::sin((1 - (1 - r.attack) * (1 - r.attack)) * kPi);
    const float x = (raised ? -kPi / (aggressive(v) ? 1.5f : 2.25f) : 0) + swing * 1.2f - swingX * .4f;
    const float y = .1f - swing * .6f;
    const bool throwing = v.type == "drowned" && aggressive(v) && weapon == "minecraft:trident";
    const bool mainLeft = v.i("leftHanded", v.i("DATA_MOB_FLAGS_ID") & 2) != 0;
    if (hands.right != ArmPose::ThrowTrident && !(throwing && !mainLeft)) {
        m["right_arm"].xRot = x;
        m["right_arm"].yRot = raised ? -y : y;
        m["right_arm"].zRot = 0;
    }
    if (hands.left != ArmPose::ThrowTrident && !(throwing && mainLeft)) {
        m["left_arm"].xRot = x;
        m["left_arm"].yRot = raised ? y : -y;
        m["left_arm"].zRot = 0;
    }
}

void finishMobArms(EntityModel& m, const Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    auto& rr = m["right_arm"];
    auto& ll = m["left_arm"];
    if (skeleton(t) && aggressive(v) && !v.i("isHoldingBow", v.item("mainhand").item == "minecraft:bow")) {
        const float a = mth::sin(r.attack * kPi), b = mth::sin((1 - (1 - r.attack) * (1 - r.attack)) * kPi);
        rr.yRot = -(.1f - a * .6f);
        ll.yRot = -rr.yRot;
        rr.xRot = ll.xRot = -kPi / 2 - (a * 1.2f - b * .4f);
        rr.zRot = mth::cos(r.age * .09f) * .05f + .05f;
        ll.zRot = -rr.zRot;
        rr.xRot += mth::sin(r.age * .067f) * .05f;
        ll.xRot -= mth::sin(r.age * .067f) * .05f;
    } else if (t == "enderman") {
        for (auto part : {"left_arm", "right_arm", "left_leg", "right_leg"}) m[part].xRot = std::clamp(m[part].xRot * .5f, -.4f, .4f);
        if (v.i("carriedBlock", v.i("DATA_CARRY_STATE"))) {
            rr.xRot = ll.xRot = -.5f;
            rr.zRot = .05f;
            ll.zRot = -.05f;
        }
        if (v.i("isCreepy", v.i("DATA_CREEPY"))) {
            m["head"].y -= 5;
            m["hat"].y += 5;
        }
    } else if (t == "drowned" && r.swim > 0) {
        const float wave = mth::sin(.1f * r.age), a = r.swim;
        rr.xRot = rotLerp(a, rr.xRot, -4 * kPi / 5) + a * .35f * wave;
        ll.xRot = rotLerp(a, ll.xRot, -4 * kPi / 5) - a * .35f * wave;
        rr.zRot = rotLerp(a, rr.zRot, -.15f);
        ll.zRot = rotLerp(a, ll.zRot, .15f);
        m["left_leg"].xRot -= a * .55f * wave;
        m["right_leg"].xRot += a * .55f * wave;
        m["head"].xRot = 0;
    } else if (t == "piglin" || t == "piglin_brute" || t == "zombified_piglin") {
        piglin(m, r);
    }
}

bool mobs(Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    if (skeleton(t) || zombie(t) || t == "piglin" || t == "piglin_brute") biped(r);
    else if (t == "creeper") creeper(r);
    else if (t == "spider" || t == "cave_spider") spider(r);
    else if (t == "slime" || t == "magma_cube") cube(r);
    else if (t == "iron_golem") golem(r);
    else if (t == "allay" || t == "vex") winged(r);
    else if (t == "warden") warden(r);
    else if (t == "wither") wither(r);
    else if (t == "sulfur_cube") sulfur(r);
    else if (t == "shulker") shulker(r);
    else if (t == "parrot") parrot(r);
    else if (t == "panda") panda(r);
    else if (t == "fox") fox(r);
    else if (t == "villager" || t == "wandering_trader") {
        const auto layer = t + (t == "villager" && v.baby ? "_baby" : "");
        auto m = r.models.bake(layer);
        villager(m, r);
        r.livingStart();
        r.rotations();
        r.livingEnd();
        r.body(m, "textures/entity/" + t + "/" + layer + ".png");
        customHead(m, r);
        if (t == "villager") profession(m, r, layer);
        if (r.cb.item && !v.item("mainhand").empty()) {
            EntityPose p = r.pose;
            m.apply(p, "arms");
            p.rotateX(.75f).scale(1.07f, 1.07f, 1.07f).translate(0, .13f, -.34f).rotateX(kPi);
            r.cb.item(v.item("mainhand"), ItemDisplayContext::Ground, p, v.light, kNoOverlay);
        }
    } else if (t == "enderman") {
        auto m = r.models.bake(t);
        setupHumanoid(m, r);
        r.livingStart();
        r.rotations();
        r.livingEnd();
        r.body(m, "textures/entity/enderman/enderman.png");
        r.draw(m, r.pose, "textures/entity/enderman/enderman_eyes.png", "eyes", v.light, kNoOverlay, 0xffffffff, nullptr, {}, 1);
        const int block = v.i("carriedBlock", v.i("DATA_CARRY_STATE"));
        if (block && r.cb.block) {
            EntityPose p = r.pose;
            p.translate(0, .6875f, -.75f).rotateX(20 * kDegToRad).rotateY(45 * kDegToRad).translate(.25f, .1875f, .25f);
            p.scale(-.5f, -.5f, .5f).rotateY(90 * kDegToRad);
            r.cb.block(block, p, v.light, kNoOverlay);
        }
    } else return animals(r) || creatures(r) || illagers(r);
    return true;
}

} // namespace mc::entity
