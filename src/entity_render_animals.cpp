#include "entity_render.h"

#include <algorithm>

namespace mc::entity {
namespace {

bool horseType(const std::string& t) {
    return t == "horse" || t == "donkey" || t == "mule" || t == "skeleton_horse" || t == "zombie_horse";
}

std::string animalVariant(const EntityView& v, const char* fallback) {
    auto name = v.variant.empty() ? v.str("DATA_VARIANT_ID", fallback) : v.variant;
    if (name.compare(0, 10, "minecraft:") == 0) name.erase(0, 10);
    return name;
}

const std::string* skinOf(const EntityView& v) {
    const auto it = v.data.find("texture");
    return it != v.data.end() && it->second.type == Nbt::String ? &it->second.text : nullptr;
}

float sample(const EntityView& v, const char* before, const char* now) {
    const float x = v.f(now);
    return mth::lerp(v.partialTick, v.f(before, x), x);
}

float ageScale(const EntityView& v) { return v.f("ageScale", v.baby ? .5f : 1.f); }

void walk(EntityModel& m, const Render& r) {
    m["right_hind_leg"].xRot = m["left_front_leg"].xRot = mth::cos(r.walkPos * .6662f) * 1.4f * r.walkSpeed;
    m["left_hind_leg"].xRot = m["right_front_leg"].xRot = mth::cos(r.walkPos * .6662f + kPi) * 1.4f * r.walkSpeed;
}

void look(EntityModel& m, const Render& r) {
    m["head"].xRot = r.xRot * kDegToRad;
    m["head"].yRot = r.yRot * kDegToRad;
}

void sheep(const Render& r) {
    const auto& v = r.v;
    const float tick = v.f("eatAnimationTick"), partial = v.partialTick;
    float down = 0, pitch = r.pitch * kDegToRad;
    if (tick > 0) {
        down = tick < 4 ? (tick - partial) / 4 : tick > 36 ? -(tick - 40 - partial) / 4 : 1;
        pitch = kPi / 5;
        if (tick > 4 && tick <= 36) pitch += .21991149f * mth::sin((tick - 4 - partial) / 32 * 28.7f);
    }
    auto model = [&](std::string_view layer) {
        auto m = r.models.bake(layer);
        walk(m, r);
        m["head"].yRot = r.yRot * kDegToRad;
        m["head"].xRot = v.f("headEatAngleScale", pitch);
        m["head"].y += v.f("headEatPositionScale", down) * 9 * ageScale(v);
        return m;
    };
    r.body(model(v.baby ? "sheep_baby" : "sheep"), v.baby ? "textures/entity/sheep/sheep_baby.png" : "textures/entity/sheep/sheep.png");
    const int flags = v.i("DATA_WOOL_ID"), dye = v.i("woolColor", flags & 15);
    const bool jeb = v.name == "jeb_" || v.i("isJebSheep");
    std::uint32_t tint = r.models.dye(dye, true);
    if (jeb) {
        const int ticks = mth::floor(r.age), n = ticks / 25;
        const float step = (float(ticks % 25) + (r.age - float(ticks))) / 25;
        const auto a = r.models.dye(n, true), b = r.models.dye(n + 1, true);
        tint = 0;
        for (int shift = 0; shift <= 24; shift += 8) {
            int x = (a >> shift) & 255, y = (b >> shift) & 255;
            tint |= std::uint32_t(x + mth::floor(float(y - x) * step)) << shift;
        }
    }
    if (!v.invisible && !v.baby && (jeb || dye))
        r.draw(model("sheep#wool_undercoat"), r.pose, "textures/entity/sheep/sheep_wool_undercoat.png", "entity_cutout", v.light, r.overlay, tint, nullptr, {}, 1);
    if (!v.i("isSheared", flags & 16) && (!v.invisible || v.glowing)) {
        auto wool = model(v.baby ? "sheep_baby#wool" : "sheep#wool");
        auto path = v.baby ? "textures/entity/sheep/sheep_wool_baby.png" : "textures/entity/sheep/sheep_wool.png";
        r.draw(wool, r.pose, path, v.invisible ? "outline" : "entity_cutout", v.light, r.overlay, v.invisible ? 0xff000000 : tint, nullptr, {}, v.baby && !v.invisible ? 1 : 0);
    }
}

void farm(const Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    const auto fallback = v.variant.empty() ? animalVariant(v, "temperate") : std::string{};
    const auto& name = v.variant.empty() ? fallback : v.variant;
    // 닭과 돼지의 새끼는 추운 지방에서도 같은 뼈대를 쓴다.
    const std::string_view layer =
        t == "chicken" ? (v.baby ? "chicken_baby" : name == "cold" ? "cold_chicken" : "chicken") :
        t == "pig" ? (v.baby ? "pig_baby" : name == "cold" ? "cold_pig" : "pig") :
        name == "cold" ? (v.baby ? "cold_cow_baby" : "cold_cow") :
        name == "warm" ? (v.baby ? "warm_cow_baby" : "warm_cow") : (v.baby ? "cow_baby" : "cow");
    auto m = r.models.bake(layer);
    if (t == "chicken") {
        const float flap = (mth::sin(sample(v, "oFlap", "flap")) + 1) * sample(v, "oFlapSpeed", "flapSpeed");
        m["right_wing"].zRot = flap;
        m["left_wing"].zRot = -flap;
        m["right_leg"].xRot = mth::cos(r.walkPos * .6662f) * 1.4f * r.walkSpeed;
        m["left_leg"].xRot = mth::cos(r.walkPos * .6662f + kPi) * 1.4f * r.walkSpeed;
        if (!v.baby) look(m, r);
    } else {
        walk(m, r);
        look(m, r);
    }
    if (const auto* skin = skinOf(v)) r.body(m, *skin);
    else r.body(m, "textures/entity/" + t + "/" + t + "_" + name + (v.baby ? "_baby.png" : ".png"));
    if (t == "pig" && !v.baby && !v.item("saddle").empty()) {
        auto saddle = r.models.bake("pig#saddle");
        walk(saddle, r);
        look(saddle, r);
        equipmentLayers(r, saddle, v.item("saddle"), "pig_saddle", 0);
    }
}

void mooshroom(const Render& r) {
    const auto& v = r.v;
    auto m = r.models.bake(v.baby ? "mooshroom_baby" : "mooshroom");
    walk(m, r);
    look(m, r);
    const auto variant = v.variant.empty() ? v.str("DATA_TYPE", v.i("DATA_TYPE") == 1 ? "brown" : "red") : v.variant;
    r.body(m, "textures/entity/cow/mooshroom_" + variant + (v.baby ? "_baby.png" : ".png"));
    const int block = v.i("mushroomBlock");
    if (!block || !r.cb.block || v.baby || (v.invisible && !v.glowing)) return;
    for (int i = 0; i < 3; ++i) {
        auto p = r.pose;
        if (i == 2) {
            m["head"].apply(p);
            p.translate(0, -.7f, -.2f).rotateY(-78 * kDegToRad);
        } else {
            p.translate(.2f, -.35f, .5f);
            if (i == 1) p.rotateY(42 * kDegToRad).translate(.1f, 0, -.6f);
            p.rotateY(-48 * kDegToRad);
        }
        p.scale(-1, -1, 1).translate(-.5f, -.5f, -.5f);
        r.cb.block(block, p, v.light, r.overlay);
    }
}

EntityModel equine(const Render& r, const std::string& layer) {
    auto m = r.models.bake(layer);
    const auto& v = r.v;
    auto& head = m["head_parts"];
    auto& tail = m["tail"];
    auto& lf = m["left_front_leg"];
    auto& rf = m["right_front_leg"];
    auto& lh = m["left_hind_leg"];
    auto& rh = m["right_hind_leg"];
    const bool donkey = v.type == "donkey" || v.type == "mule", foal = donkey && v.baby;
    const float eat = sample(v, "eatAnimO", "eatAnimation"), stand = sample(v, "standAnimO", "standAnimation");
    const float feed = sample(v, "mouthAnimO", "feedingAnimation"), rest = 1 - std::max(eat, stand);
    const float speed = r.walkSpeed, yaw = std::clamp(r.yRot, -20.f, 20.f);
    float pitch = r.xRot * kDegToRad;
    if (speed > .2f) pitch += mth::cos(r.walkPos * .8f) * .15f * speed;
    if (foal) pitch = -30 * kDegToRad;
    const float base = rest * (kPi / 6 + pitch + feed * mth::sin(r.age) * .05f);
    head.xRot = stand * (kPi / 12 + pitch) + eat * ((foal ? kPi / 2 : 2.1816616f) + mth::sin(r.age) * .05f) + base;
    head.yRot = stand * yaw * kDegToRad + rest * (yaw * kDegToRad);
    if (foal) {
        head.y = mth::lerp(eat, head.y, -1.2f);
        head.z = mth::lerp(stand, head.z, -3.6f);
        lh.y = mth::lerp(stand, lh.y, -.3f);
        rh.y = mth::lerp(stand, lh.y, -.3f);
    } else {
        head.y += mth::lerp(eat, mth::lerp(stand, 0.f, v.baby ? -2.f : -8.f), v.baby ? 2.f : 7.f);
        head.z = mth::lerp(stand, head.z, -4.f);
    }
    m["body"].xRot = stand * (-kPi / 4) + (1 - stand) * m["body"].xRot;
    lf.y -= (foal ? 1.f : v.baby ? 4.f : 12.f) * stand;
    lf.z += (foal ? .5f : v.baby ? 0.f : 4.f) * stand;
    rf.y = lf.y;
    rf.z = lf.z;
    const float leg = mth::cos((v.inWater ? .2f : 1.f) * r.walkPos * .6662f + kPi);
    const float wave = mth::cos(r.age * .6f + kPi), offset = foal ? 0.f : -kPi / 3;
    const float angle = (foal ? kPi / 3 : kPi / 12) * stand;
    lh.xRot = angle - leg * .5f * speed * (1 - stand);
    rh.xRot = angle + leg * .5f * speed * (1 - stand);
    lf.xRot = (offset + wave) * stand + leg * .8f * speed * (1 - stand);
    rf.xRot = (offset - wave) * stand - leg * .8f * speed * (1 - stand);
    tail.xRot = (foal ? -kPi / 4 : v.baby ? -kPi / 2 : 0.f) + kPi / 6 + speed * .75f;
    tail.y += speed * ageScale(v);
    tail.z += speed * 2 * ageScale(v);
    tail.yRot = v.i("animateTail", v.i("tailCounter")) ? mth::cos(r.age * .7f) : 0.f;
    if (m.find("left_chest")) m["left_chest"].visible = m["right_chest"].visible = v.i("hasChest", v.i("DATA_ID_CHEST")) != 0;
    if (m.find("left_saddle_line")) m["left_saddle_line"].visible = m["right_saddle_line"].visible = v.i("isRidden", v.i("isVehicle")) != 0;
    return m;
}

void horse(const Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    const bool donkey = t == "donkey" || t == "mule";
    constexpr const char* variants[] = {"white", "creamy", "chestnut", "brown", "black", "gray", "darkbrown"};
    constexpr const char* marks[] = {"", "white", "whitefield", "whitedots", "blackdots"};
    const int bits = v.i("DATA_ID_TYPE_VARIANT");
    auto variant = v.variant.empty() ? variants[(bits & 255) % 7] : v.variant;
    if (variant == "dark_brown") variant = "darkbrown";
    const std::string suffix = v.baby ? "_baby" : "";
    auto m = equine(r, t + suffix);
    const auto skin = donkey ? t : t == "horse" ? "horse_" + variant : t == "zombie_horse" ? "horse_zombie" : "horse_skeleton";
    r.body(m, "textures/entity/horse/" + skin + suffix + ".png");
    int mark = (v.i("markings", bits >> 8) & 255) % 5;
    if (t == "horse" && mark && !v.invisible) {
        std::string path = "textures/entity/horse/horse_markings_";
        r.draw(m, r.pose, path + marks[mark] + suffix + ".png", "entity_translucent", v.light, r.overlay, 0xffffffff, nullptr, {}, 1);
    }
    if (v.baby) return;
    if (!donkey && !v.item("body").empty())
        equipmentLayers(r, equine(r, t == "horse" ? "horse_armor" : "undead_horse_armor"), v.item("body"), "horse_body", t == "horse" ? 2 : 0);
    if (!v.item("saddle").empty()) equipmentLayers(r, equine(r, t + "#saddle"), v.item("saddle"), t + "_saddle", t == "horse" ? 2 : 0);
}

bool tame(const EntityView& v) { return v.i("isTame", v.i("DATA_FLAGS_ID") & 4) != 0; }
bool sits(const EntityView& v) { return v.i("isSitting", v.i("DATA_FLAGS_ID") & 1) != 0; }
int collar(const EntityView& v) { return v.i("collarColor", tame(v) ? v.i("DATA_COLLAR_COLOR", 14) : -1); }

void wolf(const Render& r) {
    const auto& v = r.v;
    const bool angry = v.i("isAngry", v.i("DATA_ANGER_END_TIME") > v.i("gameTime", std::max(0, v.gameTime))) != 0;
    const float s = ageScale(v), shake = sample(v, "shakeAnimO", "shakeAnim");
    const auto roll = [=](float offset) {
        const float a = std::clamp((shake + offset) / 1.8f, 0.f, 1.f) * kPi;
        return mth::sin(a) * mth::sin(a * 11) * .15f * kPi;
    };
    auto model = [&](std::string_view layer) {
        auto m = r.models.bake(layer);
        auto& tail = m["tail"];
        auto& body = m["body"];
        tail.yRot = angry ? 0 : mth::cos(r.walkPos * .6662f) * 1.4f * r.walkSpeed;
        if (sits(v)) {
            body.y += 4 * s;
            body.z -= 2 * s;
            body.xRot = v.baby ? -kPi / 4 : kPi / 4;
            tail.y += 9 * s;
            tail.z -= 2 * s;
            for (auto part : {"right_hind_leg", "left_hind_leg"}) {
                m[part].y += 6.7f * s;
                m[part].z -= 5 * s;
                m[part].xRot = 1.5f * kPi;
            }
            m["right_front_leg"].xRot = m["left_front_leg"].xRot = 5.811947f;
            m["right_front_leg"].x += .01f * s;
            m["left_front_leg"].x -= .01f * s;
            m["right_front_leg"].y += s;
            m["left_front_leg"].y += s;
            if (!v.baby) {
                m["upper_body"].y += 2;
                m["upper_body"].xRot = kPi * 2 / 5;
                m["upper_body"].yRot = 0;
            }
        } else walk(m, r);
        body.zRot = roll(-.16f);
        const float interested = sample(v, "interestedAngleO", "interestedAngle") * .15f * kPi;
        m[v.baby ? "head" : "real_head"].zRot = v.f("headRollAngle", interested) + roll(0);
        m[v.baby ? "tail" : "real_tail"].zRot = roll(-.2f);
        if (!v.baby) m["upper_body"].zRot = roll(-.08f);
        look(m, r);
        const float maximum = v.f("maxHealth", 40), ratio = (maximum - v.f("DATA_HEALTH_ID", maximum)) / maximum;
        tail.xRot = v.f("tailAngle", angry ? 1.5393804f : tame(v) ? (.55f - ratio * .4f) * kPi : kPi / 5);
        return m;
    };
    const auto* skin = skinOf(v);
    std::string path;
    if (!skin) {
        const auto name = animalVariant(v, "pale");
        path = "textures/entity/wolf/wolf";
        if (name != "pale") path += "_" + name;
        if (tame(v)) path += "_tame";
        else if (angry) path += "_angry";
        path += v.baby ? "_baby.png" : ".png";
    }
    const float wet = v.f("wetShade", v.i("isWet") ? std::min(.75f + shake / 2 * .25f, 1.f) : 1.f);
    const auto m = model(v.baby ? "wolf_baby" : "wolf");
    r.body(m, skin ? *skin : path, "entity_cutout", 0xff000000 | (std::uint32_t(mth::floor(wet * 255)) * 0x010101));
    const auto& armor = v.item("body");
    if (!v.baby && !armor.empty()) {
        const auto shell = model("wolf_armor");
        const int above = equipmentLayers(r, shell, armor, "wolf_body", 1);
        const auto damage = armor.component("minecraft:damage"), maxDamage = armor.component("minecraft:max_damage");
        if (damage && maxDamage && maxDamage->i32() && !armor.component("minecraft:unbreakable")) {
            const float fraction = float(maxDamage->i32() - damage->i32()) / float(maxDamage->i32());
            if (fraction < .95f) {
                const std::string cracks = fraction < .32f ? "high" : fraction < .69f ? "medium" : "low";
                r.draw(shell, r.pose, "textures/entity/wolf/wolf_armor_crackiness_" + cracks + ".png", "armor_translucent", v.light, kNoOverlay, 0xffffffff, nullptr, {},
                       MC >= 260400 ? above : 1);  // WolfArmorLayer: 26.4 는 염색한 층 위에 금을 그린다
            }
        }
    }
    if (!v.invisible && collar(v) >= 0)
        r.draw(m, r.pose, v.baby ? "textures/entity/wolf/wolf_collar_baby.png" : "textures/entity/wolf/wolf_collar.png",
               "entity_cutout", v.light, kNoOverlay, r.models.dye(collar(v)), nullptr, {}, 1);
}

void feline(const Render& r) {
    const auto& v = r.v;
    const auto layer = v.type + (v.baby ? "_baby" : "");
    const float lie = sample(v, "lieDownAmountO", "lieDownAmount");
    const float tail = sample(v, "lieDownAmountOTail", "lieDownAmountTail");
    const float relax = sample(v, "relaxStateOneAmountO", "relaxStateOneAmount");
    const bool run = v.i("isSprinting", v.i("DATA_SHARED_FLAGS_ID") & 8) != 0, crouch = v.crouching || v.i("isCrouching");
    auto model = [&](const std::string& key) {
        auto m = r.models.bake(key);
        auto& head = m["head"];
        auto& body = m["body"];
        auto& a = m["tail1"];
        auto& b = m["tail2"];
        auto& lf = m["left_front_leg"];
        auto& rf = m["right_front_leg"];
        auto& lh = m["left_hind_leg"];
        auto& rh = m["right_hind_leg"];
        const float s = ageScale(v);
        if (crouch || run) {
            if (crouch) {
                body.y += s;
                head.y += 2 * s;
                a.y += s;
                b.y -= 4 * s;
            } else b.y = a.y;
            b.z += 2 * s;
            a.xRot = b.xRot = kPi / 2;
        }
        look(m, r);
        if (!sits(v)) {
            if (!v.baby) body.xRot = kPi / 2;
            const float pos = r.walkPos * .6662f;
            lh.xRot = mth::cos(pos) * r.walkSpeed;
            rh.xRot = mth::cos(pos + (run ? .3f : kPi)) * r.walkSpeed;
            lf.xRot = mth::cos(pos + kPi + (run ? .3f : 0)) * r.walkSpeed;
            rf.xRot = mth::cos(run ? pos + kPi : pos) * r.walkSpeed;
            b.xRot = 1.7278761f + (run ? kPi / 10 : crouch ? .47123894f : kPi / 4) * mth::cos(r.walkPos) * r.walkSpeed;
        } else if (v.baby) {
            body.xRot -= .43633232f;
            body.y += 1.25f;
            head.z += .75f;
            a.xRot += .5454154f;
            a.y += 4;
            a.z -= .9f;
            lh.z -= .9f;
            rh.z -= .9f;
        } else {
            body.xRot = kPi / 4;
            body.y -= 4 * s;
            body.z += 5 * s;
            head.y -= 3.3f * s;
            head.z += s;
            a.y += 8 * s;
            a.z -= 2 * s;
            b.y += 2 * s;
            b.z -= .8f * s;
            a.xRot = 1.7278761f;
            b.xRot = 2.670354f;
            for (auto leg : {&lf, &rf}) {
                leg->xRot = -kPi / 20;
                leg->y += 2 * s;
                leg->z -= 2 * s;
            }
            for (auto leg : {&lh, &rh}) {
                leg->xRot = -kPi / 2;
                leg->y += 3 * s;
                leg->z -= 4 * s;
            }
        }
        if (lie > 0 && v.baby) {
            body.x++;
            head.xRot = mth::rotLerp(lie, head.xRot, .17453292f);
            head.zRot = mth::rotLerp(lie, head.zRot, -1.3089969f);
            head.x += 1.5f;
            head.y += .75f;
            head.z -= .5f;
            rf.xRot = -kPi / 4;
            rf.x += 3.5f;
            rf.y -= .5f;
            lf.xRot = -kPi / 2;
            lf.x += 1.5f;
            lf.y--;
            lf.z -= 2;
            rh.xRot = .6981317f;
            rh.yRot = .34906584f;
            rh.zRot = -.34906584f;
            rh.x += 2.5f;
            rh.y -= .25f;
            rh.z += .5f;
            lh.x += 1.5f;
            lh.z--;
            a.xRot += mth::rotLerp(tail, a.xRot, -kPi / 6);
            a.yRot += mth::rotLerp(tail, a.yRot, 0);
            a.zRot += mth::rotLerp(tail, a.zRot, -.17453292f);
            a.x++;
            a.y += .5f;
            a.z -= .25f;
        } else if (lie > 0) {
            head.zRot = mth::rotLerp(lie, head.zRot, -1.2707963f);
            head.yRot = mth::rotLerp(lie, head.yRot, 1.2707963f);
            lf.xRot = -1.2707963f;
            rf.xRot = -.47079635f;
            rf.zRot = -.2f;
            rf.x += s;
            lh.xRot = -.4f;
            rh.xRot = .5f;
            rh.zRot = -.5f;
            rh.x += .8f * s;
            rh.y += 2 * s;
            a.xRot = mth::rotLerp(tail, a.xRot, .8f);
            b.xRot = mth::rotLerp(tail, b.xRot, -.4f);
        }
        if (relax > 0) head.xRot = mth::rotLerp(relax, head.xRot, -.58177644f);
        return m;
    };
    if (const auto* skin = skinOf(v)) r.body(model(layer), *skin);
    else {
        const auto name = v.type == "cat" ? "cat_" + animalVariant(v, "tabby") : "ocelot";
        r.body(model(layer), "textures/entity/cat/" + name + (v.baby ? "_baby.png" : ".png"));
    }
    if (v.type == "cat" && !v.invisible && collar(v) >= 0)
        r.draw(model(layer + "#collar"), r.pose, v.baby ? "textures/entity/cat/cat_collar_baby.png" : "textures/entity/cat/cat_collar.png",
               "entity_cutout", v.light, r.overlay, r.models.dye(collar(v)), nullptr, {}, 1);
}

} // namespace

bool animals(Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    if (t != "cow" && t != "pig" && t != "chicken" && t != "mooshroom" && t != "sheep" && !horseType(t) &&
        t != "wolf" && t != "cat" && t != "ocelot") return false;
    r.livingStart();
    r.rotations();
    if (t == "cat") {
        const float lie = sample(v, "lieDownAmountO", "lieDownAmount");
        if (lie > 0) {
            r.pose.translate(.4f * lie, .15f * lie, .1f * lie).rotateZ(mth::rotLerp(lie, 0, 90) * kDegToRad);
            if (v.i("isLyingOnTopOfSleepingPlayer")) r.pose.translate(.15f * lie, 0, 0);
        }
    }
    r.livingEnd();
    if (t == "sheep") sheep(r);
    else if (t == "mooshroom") mooshroom(r);
    else if (horseType(t)) horse(r);
    else if (t == "wolf") wolf(r);
    else if (t == "cat" || t == "ocelot") feline(r);
    else farm(r);
    return true;
}

void tickMobs(EntityView& v) {
    const auto& t = v.type;
    auto set = [&](const char* key, float value) {
        auto& n = v.data[key];
        n.type = Nbt::Float;
        n.real = value;
    };
    auto advance = [&](const char* old, const char* current, float next) {
        set(old, v.f(current));
        set(current, next);
    };
    auto decrease = [&](const char* key) {
        if (v.i(key) > 0) set(key, v.f(key) - 1);
    };
    auto animate = [&](const char* key, bool active) {
        // 패킷 직후 시작하는 동작은 틱 번호를 올리기 전부터 잰다.
        if (active) v.animations.try_emplace(key, v.tickCount - int(t == "sniffer"));
        else v.animations.erase(key);
    };
    auto changed = [&](const std::string& state) {
        auto& n = v.data["previousAnimationState"];
        if (n.type == Nbt::String && n.text == state) return false;
        n.type = Nbt::String;
        n.text = state;
        return true;
    };
    const bool ground = v.i("onGround") != 0;
    if (t == "creeper" && !v.deathTime) {
        const float dir = v.i("DATA_IS_IGNITED") ? 1.f : v.f("DATA_SWELL_DIR", -1);
        advance("oldSwell", "swell", std::clamp(v.f("swell") + dir, 0.f, v.f("maxSwell", 30)));
    } else if (t == "slime" || t == "magma_cube" || t == "sulfur_cube") {
        if (t == "sulfur_cube") {
            if (v.i("MAX_FUSE", -1) != v.i("previousMaxFuse", -1)) {
                set("previousMaxFuse", v.f("MAX_FUSE", -1));
                set("fuse", v.f("MAX_FUSE", -1));
            }
            decrease("fuse");
        }
        float target = v.f("targetSquish");
        advance("oSquish", "squish", mth::lerp(.5f, v.f("squish"), target));
        if (ground != (v.i("wasOnGround") != 0)) target = ground ? -.5f : 1.f;
        set("wasOnGround", ground ? 1.f : 0.f);
        set("targetSquish", target * (t == "magma_cube" ? .9f : .6f));
    } else if (t == "ravager" && v.revision < 0) {
        decrease("attackTick");
        decrease("roarTick");
        if (v.i("stunnedTick") == 1) set("roarTick", 20);
        decrease("stunnedTick");
    } else if (t == "illusioner" && v.revision < 0) decrease("illusionTicks");
    else if (t == "sheep") decrease("eatAnimationTick");
    else if (t == "rabbit") {
        const int ticks = v.i("jumpTicks", -1);
        animate("hopAnimationState", ticks > 0);
        if (ticks > 0) v.animations.erase("idleHeadTiltAnimationState");
        if (ticks >= 0) v.data.set("jumpTicks", ticks == 15 ? -1 : ticks + 1);
        const int idle = v.i("idleTimeout", 180);
        if (idle <= 0 && !(v.i("DATA_MOB_FLAGS_ID") & 1) && v.leashes.empty()) {
            v.data.set("idleTimeout", v.visualRandom.nextInt(40) + 180);
            v.animations["idleHeadTiltAnimationState"] = v.tickCount;
        } else if (ticks <= 0) v.data.set("idleTimeout", idle - 1);
    }
    else if (t == "iron_golem") {
        decrease("attackAnimationTick");
        decrease("offerFlowerTick");
    } else if (horseType(t)) {
        const int flags = v.i("DATA_ID_FLAGS");
        auto blend = [](float x, bool active, float step) {
            const float delta = active ? (1 - x) * step + .05f : -x * step - .05f;
            return std::clamp(x + delta, 0.f, 1.f);
        };
        const float stand = v.f("standAnimation");
        if (flags & 32) {
            set("eatAnimO", 0);
            set("eatAnimation", 0);
            advance("standAnimO", "standAnimation", blend(stand, true, .4f));
        } else {
            advance("eatAnimO", "eatAnimation", blend(v.f("eatAnimation"), (flags & 16) != 0, .4f));
            advance("standAnimO", "standAnimation", std::max(0.f, stand + ((.8f * stand * stand * stand - stand) * .6f - .05f)));
        }
        advance("mouthAnimO", "feedingAnimation", blend(v.f("feedingAnimation"), (flags & 64) != 0, .7f));
        if (v.revision >= 0) {
            if (v.f("DATA_HEALTH_ID") > 0) v.visualRandom.nextInt(1000);
            if (!v.visualRandom.nextInt(200)) set("tailCounter", 1);
        }
        if (v.i("tailCounter") > 0) set("tailCounter", v.i("tailCounter") >= 8 ? 0 : v.f("tailCounter") + 1);
    } else if (t == "chicken" || t == "parrot") {
        float flap = v.f("flapping", 1);
        if (!ground) flap = std::max(1.f, flap);
        flap *= .9f;
        set("flapping", flap);
        const bool flying = !ground && (t != "parrot" || !v.riding);
        advance("oFlapSpeed", "flapSpeed", std::clamp(v.f("flapSpeed") + (flying ? 4.f : -1.f) * .3f, 0.f, 1.f));
        advance("oFlap", "flap", v.f("flap") + flap * 2);
    } else if (t == "cat") {
        const bool lying = v.i("IS_LYING") != 0;
        advance("lieDownAmountO", "lieDownAmount", std::clamp(v.f("lieDownAmount") + (lying ? .15f : -.22f), 0.f, 1.f));
        advance("lieDownAmountOTail", "lieDownAmountTail", std::clamp(v.f("lieDownAmountTail") + (lying ? .08f : -.13f), 0.f, 1.f));
        advance("relaxStateOneAmountO", "relaxStateOneAmount", std::clamp(v.f("relaxStateOneAmount") + (v.i("RELAX_STATE_ONE") ? .1f : -.13f), 0.f, 1.f));
    } else if (t == "fox") {
        const int flags = v.i("DATA_FLAGS_ID");
        advance("interestedAngleO", "interestedAngle", mth::lerp(.4f, v.f("interestedAngle"), flags & 8 ? 1.f : 0.f));
        advance("crouchAmountO", "crouchAmount", flags & 4 ? std::min(5.f, v.f("crouchAmount") + .2f) : 0.f);
    } else if (t == "panda") {
        int flags = v.i("DATA_ID_FLAGS");
        if (v.i("MAIN_GENE_ID") == 2) {
            if (v.i("isScared") && !v.inWater) flags |= 8;
            else if (!v.i("EAT_COUNTER")) flags &= ~8;
        }
        decrease("UNHAPPY_COUNTER");
        if (flags & 2) {
            const int tick = v.i("SNEEZE_COUNTER") + 1;
            if (tick > 20) flags &= ~2;
            v.data.set("SNEEZE_COUNTER", tick > 20 ? 0 : tick);
        }
        if ((flags & 4) && v.i("rollCounter") >= 32) flags &= ~4;
        if (flags & 8) v.pitch = 0;
        if (!(flags & 8) || v.item("mainhand").empty()) v.data.set("EAT_COUNTER", 0);
        v.data.set("DATA_ID_FLAGS", flags);
        auto amount = [&](const char* old, const char* key, int bit) {
            advance(old, key, std::clamp(v.f(key) + (flags & bit ? .15f : -.19f), 0.f, 1.f));
        };
        amount("sitAmountO", "sitAmount", 8);
        amount("rollAmountO", "rollAmount", 4);
        amount("lieOnBackAmountO", "lieOnBackAmount", 16);
        set("rollCounter", flags & 4 ? v.f("rollCounter") + 1 : 0.f);
    } else if (t == "bee") {
        advance("rollAmountO", "rollAmount", std::clamp(v.f("rollAmount") + (v.i("DATA_FLAGS_ID") & 2 ? .2f : -.24f), 0.f, 1.f));
    } else if (t == "shulker") {
        const float target = v.f("DATA_PEEK_ID") * .01f, old = v.f("peekAmount");
        advance("peekAmountO", "peekAmount", old < target ? std::min(target, old + .05f) : std::max(target, old - .05f));
    } else if (t == "polar_bear") {
        advance("clientSideStandAnimationO", "clientSideStandAnimation",
                std::clamp(v.f("clientSideStandAnimation") + (v.i("DATA_STANDING_ID") ? 1.f : -1.f), 0.f, 6.f));
    } else if (t == "goat") {
        set("lowerHeadTick", std::clamp(v.f("lowerHeadTick") + (v.i("isLoweringHead") ? 1.f : -2.f), 0.f, 20.f));
    } else if (t == "hoglin" || t == "zoglin") {
        decrease("attackAnimationRemainingTicks");
    } else if (t == "bat") {
        const bool rest = v.i("isResting", v.i("DATA_ID_FLAGS") & 1) != 0;
        animate("restAnimationState", rest);
        animate("flyAnimationState", !rest);
    } else if (t == "breeze") {
        const auto pose = v.str("DATA_POSE", v.pose);
        if (changed(pose)) {
            for (auto key : {"idle", "shoot", "inhale", "longJump"}) v.animations.erase(key);
            if (pose == "shooting") v.animations["shoot"] = v.tickCount - 1;
            if (pose == "inhaling") v.animations["inhale"] = v.tickCount - 1;
            animate("longJump", pose == "long_jumping");
            if (pose == "sliding") v.animations["slide"] = v.tickCount - 1;
        }
        animate("idle", true);
        if (pose != "sliding" && v.animations.erase("slide")) v.animations["slideBack"] = v.tickCount;
    } else if (t == "creaking") {
        decrease("attackAnimationRemainingTicks");
        decrease("invulnerabilityAnimationRemainingTicks");
        animate("attackAnimationState", v.i("attackAnimationRemainingTicks") > 0);
        animate("invulnerabilityAnimationState", v.i("invulnerabilityAnimationRemainingTicks") > 0);
        animate("deathAnimationState", v.i("IS_TEARING_DOWN") != 0);
        if (v.i("IS_TEARING_DOWN")) {
            bool eyes = v.i("eyesGlowing") != 0;
            if (v.deathTime > v.i("nextFlicker")) {
                const int lo = eyes ? 2 : v.deathTime / 4, hi = eyes ? 8 : v.deathTime / 2;
                v.data.set("nextFlicker", v.deathTime + lo + v.visualRandom.nextInt(hi - lo + 1));
                eyes = !eyes;
            }
            v.data.set("eyesGlowing", eyes);
        } else v.data.erase("eyesGlowing");
    } else if (t == "sniffer") {
        const auto state = v.str("DATA_STATE");
        if (!state.empty()) {
            animate("feelingHappyAnimationState", state == "feeling_happy");
            animate("scentingAnimationState", state == "scenting");
            animate("sniffingAnimationState", state == "sniffing");
            animate("diggingAnimationState", state == "digging");
            animate("risingAnimationState", state == "rising");
        }
    } else if (t == "copper_golem") {
        const auto state = v.str("copperGolemState", v.str("COPPER_GOLEM_STATE"));
        if (state == "idle") {
            const int start = v.i("idleStart");
            if (!start) v.data.set("idleStart", v.tickCount + 200 + v.visualRandom.nextInt(40));
            else if (start == v.tickCount) v.animations["idleAnimationState"] = start;
            else if (start + 10 == v.tickCount) v.data.set("idleStart", 0);
        } else {
            v.animations.erase("idleAnimationState");
            v.data.set("idleStart", 0);
        }
        if (!state.empty()) {
            animate("interactionGetItem", state == "getting_item");
            animate("interactionGetNoItem", state == "getting_no_item");
            animate("interactionDropItem", state == "dropping_item");
            animate("interactionDropNoItem", state == "dropping_no_item");
        }
    } else if (t == "armadillo") {
        const auto state = v.str("ARMADILLO_STATE");
        if (!state.empty()) {
            const bool start = changed(state);
            set("inStateTicks", start ? 1.f : v.f("inStateTicks") + 1);
            animate("rollUpAnimationState", state == "rolling");
            animate("rollOutAnimationState", state == "unrolling");
            animate("peekAnimationState", state == "scared");
            if (state == "scared" && start) v.animations["peekAnimationState"] -= 50;
            if (state == "scared" && v.i("peekReceivedClient")) {
                v.animations["peekAnimationState"] = v.tickCount;
                set("peekReceivedClient", 0);
            }
        }
    } else if (t == "camel" || t == "camel_husk") {
        const auto change = v.i("LAST_POSE_CHANGE_TICK");
        const auto elapsed = v.i("gameTime", v.gameTime < 0 ? v.tickCount + 52 : v.gameTime) - std::abs(change);
        const bool down = change < 0 && elapsed >= 0 && elapsed < 40;
        const bool sitting = (elapsed < 0) != (change < 0);
        animate("sitAnimationState", down);
        animate("sitPoseAnimationState", sitting && !down);
        animate("sitUpAnimationState", !sitting && elapsed >= 0 && elapsed < 52);
        animate("dashAnimationState", !sitting && v.i("DASH"));
        if (v.i("idleTimeout") <= 0) {
            v.animations["idleAnimationState"] = v.tickCount;
            v.data.set("idleTimeout", 80 + v.visualRandom.nextInt(40));
        } else decrease("idleTimeout");
        decrease("jumpCooldownTicks");
    } else if (t == "allay") {
        const float held = v.f("holdingItemAnimationTicks") + (v.item("mainhand").empty() ? -1.f : 1.f);
        advance("holdingItemAnimationTicks0", "holdingItemAnimationTicks", std::clamp(held, 0.f, 5.f));
        if (v.i("isDancing", v.i("DATA_DANCING"))) {
            const float ticks = v.f("dancingAnimationTicks") + 1;
            set("dancingAnimationTicks", ticks);
            const float spin = v.f("spinningAnimationTicks") + (std::fmod(ticks, 55.f) < 15 ? 1.f : -1.f);
            advance("spinningAnimationTicks0", "spinningAnimationTicks", std::clamp(spin, 0.f, 15.f));
        } else {
            for (auto key : {"dancingAnimationTicks", "spinningAnimationTicks", "spinningAnimationTicks0"}) set(key, 0);
        }
    } else if (t == "warden") {
        const int delay = 40 - mth::floor(std::clamp(v.f("CLIENT_ANGER_LEVEL") / 80, 0.f, 1.f) * 30);
        if (v.tickCount % delay == 0) set("heartTicks", 10);
        advance("heartTicksO", "heartTicks", std::max(0.f, v.f("heartTicks") - 1));
        advance("tendrilTicksO", "tendrilTicks", std::max(0.f, v.f("tendrilTicks") - 1));
        const auto pose = v.str("DATA_POSE", v.pose);
        if (changed(pose)) {
            if (pose == "emerging") v.animations["emergeAnimationState"] = v.tickCount - 1;
            if (pose == "digging") v.animations["diggingAnimationState"] = v.tickCount - 1;
            if (pose == "roaring") v.animations["roarAnimationState"] = v.tickCount - 1;
            if (pose == "sniffing") v.animations["sniffAnimationState"] = v.tickCount - 1;
        }
    } else if (t == "wolf") {
        advance("interestedAngleO", "interestedAngle", mth::lerp(.4f, v.f("interestedAngle"), v.i("DATA_INTERESTED_ID") ? 1.f : 0.f));
        if (v.inWater || v.i("inRain")) {
            set("isWet", 1);
        } else if (v.i("isShaking")) {
            advance("shakeAnimO", "shakeAnim", v.f("shakeAnim") + .05f);
            if (v.f("shakeAnimO") >= 2) {
                for (auto key : {"isWet", "isShaking", "shakeAnimO", "shakeAnim"}) set(key, 0);
            }
        }
    }
}

} // namespace mc::entity
