#include "entity_render.h"

#include <algorithm>

namespace mc::entity {
void customHead(const EntityModel& m, const Render& r);
namespace {

void look(EntityModel& m, const Render& r) {
    m["head"].yRot = r.yRot * kDegToRad;
    m["head"].xRot = r.xRot * kDegToRad;
}

void legs(EntityModel& m, const Render& r) {
    m["right_hind_leg"].xRot = m["left_front_leg"].xRot = mth::cos(r.walkPos * .6662f) * 1.4f * r.walkSpeed;
    m["left_hind_leg"].xRot = m["right_front_leg"].xRot = mth::cos(r.walkPos * .6662f + kPi) * 1.4f * r.walkSpeed;
}

void ghast(const Render& r) {
    const auto& v = r.v;
    const auto& item = v.item("body");
    const bool happy = v.type == "happy_ghast";
    const auto layer = v.type + (happy && v.baby ? "_baby" : "");
    auto model = [&](const std::string& key) {
        auto m = r.models.bake(key);
        static constexpr std::string_view legs[] = {"tentacle0","tentacle1","tentacle2","tentacle3","tentacle4","tentacle5","tentacle6","tentacle7","tentacle8"};
        for (int i = 0; i < 9; ++i) m[legs[i]].xRot = .2f * mth::sin(r.age * .3f + float(i)) + .4f;
        if (happy && !item.empty()) m["body"].xScale = m["body"].yScale = m["body"].zScale = .9375f;
        return m;
    };
    const auto skin = !happy && v.i("isCharging", v.i("DATA_IS_CHARGING")) ? "ghast_shooting" : layer;
    r.body(model(layer), "textures/entity/ghast/" + skin + ".png");
    if (happy && !item.empty()) {
        auto harness = r.models.bake(layer + "_harness");
        const bool ridden = v.i("isRidden", v.i("isVehicle")) != 0;
        harness["goggles"].xRot = ridden ? 0.f : -.7854f;
        harness["goggles"].y = ridden ? 14.f : 9.f;
        equipmentLayers(r, harness, item, "happy_ghast_body", 0);
        if (v.i("isLeashHolder") && item.item.find("_harness") != std::string::npos)
            r.draw(model(layer + "_ropes"), r.pose, "textures/entity/ghast/happy_ghast_ropes.png", "entity_cutout", v.light);
    }
}

void segmented(const Render& r) {
    const auto& t = r.v.type;
    auto m = r.models.bake(t);
    if (t == "blaze") {
        look(m, r);
        float angle = r.age * kPi * -.1f;
        static constexpr std::string_view rods[] = {"part0","part1","part2","part3","part4","part5","part6","part7","part8","part9","part10","part11"};
        for (int i = 0; i < 12; ++i) {
            auto& part = m[rods[i]];
            if (i == 4) angle = kPi / 4 + r.age * kPi * .03f;
            if (i == 8) angle = .47123894f + r.age * kPi * -.05f;
            part.y = i < 8 ? (i < 4 ? -2.f : 2.f) + mth::cos((float(i * 2) + r.age) * .25f)
                           : 11 + mth::cos((float(i) * 1.5f + r.age) * .5f);
            const float radius = i < 4 ? 9.f : i < 8 ? 7.f : 5.f;
            part.x = mth::cos(angle) * radius;
            part.z = mth::sin(angle) * radius;
            angle += kPi / 2;
        }
    } else {
        const bool silver = t == "silverfish";
        static constexpr std::string_view segments[] = {"segment0","segment1","segment2","segment3","segment4","segment5","segment6"};
        for (int i = 0; i < (silver ? 7 : 4); ++i) {
            auto& part = m[segments[i]];
            const float a = r.age * .9f + float(i) * .15f * kPi, d = float(std::abs(i - 2));
            part.yRot = mth::cos(a) * kPi * (silver ? .05f : .01f) * (1 + d);
            part.x = mth::sin(a) * kPi * (silver ? .2f : .1f) * d;
        }
        if (silver) {
            m["layer0"].yRot = m["segment2"].yRot;
            m["layer1"].yRot = m["segment4"].yRot;
            m["layer1"].x = m["segment4"].x;
            m["layer2"].yRot = m["segment1"].yRot;
            m["layer2"].x = m["segment1"].x;
        }
    }
    r.body(m, "textures/entity/" + t + "/" + t + ".png");
}

void bee(const Render& r) {
    const auto& v = r.v;
    const int flags = v.i("DATA_FLAGS_ID");
    const bool angry = v.i("isAngry", v.i("DATA_ANGER_END_TIME") > v.i("gameTime", std::max(0, v.gameTime))) != 0;
    const bool nectar = v.i("hasNectar", flags & 8) != 0;
    const auto& d = v.velocity;
    const bool still = v.i("onGround") && d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 1e-7;
    auto m = r.models.bake(v.baby ? "bee_baby" : "bee");
    m["stinger"].visible = v.i("hasStinger", !(flags & 4)) != 0;
    if (!v.i("isOnGround", still)) {
        m["right_wing"].yRot = m["left_wing"].yRot = 0;
        m["right_wing"].zRot = mth::cos(r.age * 120.32113f * kDegToRad) * kPi * .15f;
        m["left_wing"].zRot = -m["right_wing"].zRot;
        m["left_wing"].xRot = m["right_wing"].xRot;
        m["front_legs"].xRot = m["middle_legs"].xRot = m["back_legs"].xRot = kPi / 4;
        if (!angry) {
            const float s = mth::cos(r.age * .18f);
            m["bone"].xRot = .1f + s * kPi * .025f;
            m["bone"].y -= s * .9f;
            m["front_legs"].xRot = -s * kPi * .1f + kPi / 8;
            m["back_legs"].xRot = -s * kPi * .05f + kPi / 4;
            if (!v.baby) m["left_antenna"].xRot = m["right_antenna"].xRot = s * kPi * .03f;
        }
    }
    const float roll = mth::lerp(v.partialTick, v.f("rollAmountO", v.f("rollAmount")), v.f("rollAmount"));
    if (roll > 0) {
        auto& x = m["bone"].xRot;
        float delta = 3.0915928f - x;
        if (delta >= kPi) delta -= 2 * kPi;
        x += delta * roll;
    }
    std::string texture = "textures/entity/bee/bee";
    if (angry) texture += "_angry";
    if (nectar) texture += "_nectar";
    r.body(m, texture + (v.baby ? "_baby.png" : ".png"));
}

void snow(const Render& r) {
    auto m = r.models.bake("snow_golem");
    look(m, r);
    const float a = m["head"].yRot * .25f;
    m["upper_body"].yRot = m["left_arm"].yRot = a;
    m["right_arm"].yRot = a + kPi;
    m["left_arm"].x = mth::cos(a) * 5;
    m["left_arm"].z = -mth::sin(a) * 5;
    m["right_arm"].x = -m["left_arm"].x;
    m["right_arm"].z = -m["left_arm"].z;
    r.body(m, "textures/entity/snow_golem/snow_golem.png");
    if (r.v.i("headBlock") && r.cb.block && (!r.v.invisible || r.v.glowing)) {
        EntityPose p = r.pose;
        m["head"].apply(p);
        p.translate(0, -.34375f, 0).rotateY(180 * kDegToRad).scale(.625f, -.625f, -.625f).translate(-.5f, -.5f, -.5f);
        r.cb.block(r.v.i("headBlock"), p, r.v.light, r.overlay);
    }
}

void quadruped(const Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    const std::string suffix = v.baby ? "_baby" : "";
    auto m = r.models.bake(t + suffix);
    look(m, r);
    legs(m, r);
    if (t == "goat") {
        m["left_horn"].visible = v.i("hasLeftHorn", v.i("DATA_HAS_LEFT_HORN", 1)) != 0;
        m["right_horn"].visible = v.i("hasRightHorn", v.i("DATA_HAS_RIGHT_HORN", 1)) != 0;
        const float ram = v.f("rammingXHeadRot", v.f("lowerHeadTick") / 20 * (v.baby ? 52.5f : 30.f) * kDegToRad);
        if (ram != 0 || v.baby) m["head"].xRot = ram != 0 ? ram : kPi / 8;
        r.body(m, "textures/entity/goat/goat" + suffix + ".png");
    } else if (t == "polar_bear") {
        const float scale = v.f("standScale", mth::lerp(v.partialTick, v.f("clientSideStandAnimationO"), v.f("clientSideStandAnimation")) / 6);
        const float stand = scale * scale, s = stand * v.f("ageScale", v.baby ? .5f : 1.f);
        m["body"].xRot -= stand * kPi * .35f;
        m["body"].y += s * 2;
        auto& rf = m["right_front_leg"];
        rf.y -= s * 20;
        rf.z += s * 4;
        rf.xRot -= stand * kPi * .45f;
        m["left_front_leg"].y = rf.y;
        m["left_front_leg"].z = rf.z;
        m["left_front_leg"].xRot -= stand * kPi * .45f;
        m["head"].y -= stand * 24;
        m["head"].z += stand * 13;
        m["head"].xRot += stand * kPi * .15f;
        r.body(m, "textures/entity/bear/polarbear" + suffix + ".png");
    } else if (t == "hoglin" || t == "zoglin") {
        const float factor = 1 - std::abs(10 - 2 * v.f("attackAnimationRemainingTicks")) / 10;
        m["head"].xRot = mth::lerp(factor, .87266463f, -.34906584f);
        if (v.baby) m["head"].y += factor * 2.5f;
        m["left_ear"].zRot = .6981317f + r.walkSpeed * mth::sin(r.walkPos);
        m["right_ear"].zRot = -m["left_ear"].zRot;
        m["right_front_leg"].xRot = m["left_hind_leg"].xRot = mth::cos(r.walkPos) * 1.2f * r.walkSpeed;
        m["left_front_leg"].xRot = m["right_hind_leg"].xRot = mth::cos(r.walkPos + kPi) * 1.2f * r.walkSpeed;
        r.body(m, "textures/entity/hoglin/" + t + suffix + ".png");
    } else {
        const bool chest = v.i("hasChest", v.i("DATA_ID_CHEST") && !v.baby) != 0;
        constexpr const char* skins[] = {"creamy", "white", "brown", "gray"};
        const std::string variant = v.variant.empty() ? skins[v.i("DATA_VARIANT_ID") & 3] : v.variant;
        m["left_chest"].visible = m["right_chest"].visible = chest;
        r.body(m, "textures/entity/llama/llama_" + variant + suffix + ".png");
        const auto& item = v.item("body");
        const bool equipped = !item.empty() && !v.baby;
        if (equipped || v.i("isTraderLlama", t == "trader_llama")) {
            auto decor = r.models.bake("llama" + suffix + "#decor");
            look(decor, r);
            legs(decor, r);
            decor["left_chest"].visible = decor["right_chest"].visible = chest;
            if (equipped) equipmentLayers(r, decor, item, "llama_body", 1);
            else r.draw(decor, r.pose, "textures/entity/equipment/llama_body/trader_llama" + suffix + ".png", "armor_cutout_no_cull", v.light, kNoOverlay, 0xffffffff, nullptr, {}, 1);
        }
    }
}

void strider(const Render& r, bool cold) {
    const auto& v = r.v;
    const float a = r.walkPos * 1.5f, speed = std::min(r.walkSpeed, .25f);
    auto setup = [&](std::string_view layer) {
        auto m = r.models.bake(layer);
        auto& body = m["body"];
        const bool ridden = v.i("isRidden", v.i("isVehicle")) != 0;
        body.xRot = ridden ? 0 : r.xRot * kDegToRad;
        body.yRot = ridden ? 0 : r.yRot * kDegToRad;
        body.zRot = .1f * mth::sin(a) * 4 * speed;
        body.y = (v.baby ? 17.25f : 2.f) - (v.baby ? 1.f : 2.f) * mth::cos(a) * 2 * speed;
        for (bool left : {false, true}) {
            auto& leg = m[left ? "left_leg" : "right_leg"];
            const float phase = a * .5f + (left ? 0 : kPi);
            leg.xRot = mth::sin(phase) * 2 * speed;
            leg.zRot = .17453292f * mth::cos(phase) * speed;
            leg.y = (v.baby ? 20.f : 8.f) + 2 * mth::sin(a * .5f + (left ? kPi : 0)) * 2 * speed;
        }
        const float flow = mth::cos(a + kPi) * speed;
        static constexpr std::string_view names[][3] = {
            {"bristle2", "bristle1", "bristle0"},
            {"left_top_bristle", "left_middle_bristle", "left_bottom_bristle"},
            {"right_top_bristle", "right_middle_bristle", "right_bottom_bristle"}};
        const float angle[] = {.87266463f, 1.134464f, 1.2217305f}, weight[] = {.6f, 1.2f, 1.3f};
        const float offset[] = {.1f * mth::sin(r.age * .4f), .1f * mth::sin(r.age * .2f), .05f * mth::sin(r.age * -.4f)};
        for (int i = 0; i < 3; ++i) {
            if (v.baby) {
                auto& bristle = m[names[0][i]];
                bristle.xRot += flow * weight[i];
                bristle.xRot += offset[i];
            } else {
                m[names[1][i]].zRot = angle[i] + flow * weight[i] + offset[i];
                m[names[2][i]].zRot = -angle[i] + flow * weight[i] + offset[i];
            }
        }
        return m;
    };
    std::string texture = cold ? "textures/entity/strider/strider_cold" : "textures/entity/strider/strider";
    r.body(setup(v.baby ? "strider_baby" : "strider"), texture + (v.baby ? "_baby.png" : ".png"));
    if (!v.baby && !v.item("saddle").empty()) equipmentLayers(r, setup("strider#saddle"), v.item("saddle"), "strider_saddle", 0);
}

struct Animation {
    const Render& r;
    EntityModel& m;
    std::string_view prefix;

    void play(std::string_view name, std::int64_t millis, float weight = 1) const {
        // 모든 이름은 이 파일에 있는 리터럴이다. 수명이 호출 안에서 끝난다.
        char key[96];
        if (prefix.size() + name.size() > sizeof(key)) throw ProtocolError("animation key");
        std::memcpy(key, prefix.data(), prefix.size());
        std::memcpy(key + prefix.size(), name.data(), name.size());
        r.models.animate(m, {key,prefix.size()+name.size()}, float(millis) / 1000, weight);
    }
    void walk(std::string_view name, float speed, float scale) const {
        const auto millis = std::int64_t(r.walkPos * 50 * speed);
        play(name, millis, std::min(1.f, r.walkSpeed * scale));
    }
    const int* start(std::string_view field, std::string_view name) const {
        const int* alternate = nullptr;
        for (const auto& [key, time] : r.v.animations) {
            if (key == field) return &time;
            const std::string_view id = key;
            if (id.size() == prefix.size()+name.size() && id.substr(0,prefix.size()) == prefix && id.substr(prefix.size()) == name)
                alternate = &time;
        }
        return alternate;
    }
    void apply(std::string_view field, std::string_view name) const {
        if (const auto* time = start(field,name)) play(name, std::int64_t((r.age - float(*time)) * 50));
    }
};

void copper(const Render& r) {
    const auto& v = r.v;
    auto m = r.models.bake("copper_golem");
    look(m, r);
    const Animation anim{r, m, "CopperGolemAnimation.COPPER_GOLEM_"};
    const bool held = !v.item("mainhand").empty() || !v.item("offhand").empty();
    anim.walk(held ? "WALK_ITEM" : "WALK", 2, 2.5f);
    if (held) {
        auto& a = m["right_arm"];
        auto& b = m["left_arm"];
        a.xRot = std::min(a.xRot, -.87266463f);
        b.xRot = std::min(b.xRot, -.87266463f);
        a.yRot = std::min(a.yRot, -.1134464f);
        b.yRot = std::max(b.yRot, .1134464f);
        a.zRot = std::min(a.zRot, -.064577185f);
        b.zRot = std::max(b.zRot, .064577185f);
    }
    anim.apply("idleAnimationState", "IDLE");
    anim.apply("interactionGetItem", "CHEST_INTERACTION_NOITEM_GET");
    anim.apply("interactionGetNoItem", "CHEST_INTERACTION_NOITEM_NOGET");
    anim.apply("interactionDropItem", "CHEST_INTERACTION_ITEM_DROP");
    anim.apply("interactionDropNoItem", "CHEST_INTERACTION_ITEM_NODROP");
    const auto weather = v.str("weathering", v.str("DATA_WEATHER_STATE", "unaffected"));
    const auto suffix = (weather == "unaffected" ? "" : "_" + weather) + ".png";
    r.body(m, "textures/entity/copper_golem/copper_golem" + suffix);
    if (!v.invisible) r.draw(m, r.pose, "textures/entity/copper_golem/copper_golem_eyes" + suffix, "eyes", v.light, r.overlay, 0xffffffff, nullptr, {}, 1);
    if (held && r.cb.item) for (bool left : {false, true}) {
        const auto& stack = v.item(left ? "offhand" : "mainhand");
        if (stack.empty()) continue;
        EntityPose p = r.pose;
        m.apply(p, left ? "left_arm" : "right_arm");
        if (v.str("copperGolemState", v.str("COPPER_GOLEM_STATE", "idle")) == "idle") p.rotateY((left ? 90 : -90) * kDegToRad).translate(0, 0, .125f);
        else p.scale(.55f, .55f, .55f).translate(-.125f, .3125f, -.1875f);
        p.rotateX(-90 * kDegToRad).rotateY(180 * kDegToRad).translate(left ? -.0625f : .0625f, .125f, -.625f);
        r.cb.item(stack, left ? ItemDisplayContext::ThirdPersonLeftHand : ItemDisplayContext::ThirdPersonRightHand, p, v.light, kNoOverlay);
    }
    if (v.i("blockOnAntenna") && r.cb.block) {
        auto p = r.pose;
        m.apply(p, "head");
        // BlockDecorationLayer는 블록 중심 둘레를 돌린 행렬을 한 번에 곱한다.
        static const auto block = EntityPose{}.translate(0, .5f, 0).rotate(Quat::axis(0, 0, 1, kPi)).translate(-.5f, -.5f, -.5f);
        p.translate(0, -1.75f, 0);
        p.pose.mul(block.pose);
        p.normal.mul(block.normal);
        r.cb.block(v.i("blockOnAntenna"), p, v.light, kNoOverlay);
    }
    customHead(m, r);
}

void animated(const Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    const std::string suffix = v.baby ? "_baby" : "";
    if (t == "breeze") {
        const auto model = [&](std::string_view key) {
            auto m = r.models.bake(key);
            Animation a{r, m, "BreezeAnimation."};
            a.apply("idle", "IDLE");
            a.apply("shoot", "SHOOT");
            a.apply("slide", "SLIDE");
            a.apply("slideBack", "SLIDE_BACK");
            a.apply("inhale", "INHALE");
            a.apply("longJump", "JUMP");
            return m;
        };
        r.body(model(t), "textures/entity/breeze/breeze.png", "entity_translucent");
        r.draw(model("breeze#wind"), r.pose, "textures/entity/breeze/breeze_wind.png", "breeze_wind", v.light, kNoOverlay, 0xffffffff,
               nullptr, Mat4{}.translate(std::fmod(r.age * .02f, 1.f), 0, 0), 1);
        r.draw(model("breeze#eyes"), r.pose, "textures/entity/breeze/breeze_eyes.png", "entity_translucent_emissive", v.light, kNoOverlay, 0xffffffff, nullptr, {}, 1, false);
    } else if (t == "creaking") {
        const auto model = [&](std::string_view key) {
            auto m = r.models.bake(key);
            look(m, r);
            Animation a{r, m, "CreakingAnimation.CREAKING_"};
            if (v.i("canMove", v.i("CAN_MOVE"))) a.walk("WALK", 1, 1);
            a.apply("attackAnimationState", "ATTACK");
            a.apply("invulnerabilityAnimationState", "INVULNERABLE");
            a.apply("deathAnimationState", "DEATH");
            return m;
        };
        r.body(model(t), "textures/entity/creaking/creaking.png");
        if (v.i("eyesGlowing", v.i("IS_ACTIVE"))) r.draw(model("creaking#eyes"), r.pose, "textures/entity/creaking/creaking_eyes.png", "eyes", v.light, r.overlay, 0xffffffff, nullptr, {}, 1);
    } else if (t == "camel" || t == "camel_husk") {
        const auto model = [&](const std::string& key) {
            auto m = r.models.bake(key);
            float pitch = std::clamp(r.xRot, -25.f, 45.f);
            const float jump = v.f("jumpCooldown", v.f("jumpCooldownTicks") - v.partialTick);
            if (jump > 0) pitch = std::clamp(pitch + 45 * jump / 55, -25.f, 70.f);
            m["head"].xRot = pitch * kDegToRad;
            m["head"].yRot = std::clamp(r.yRot, -30.f, 30.f) * kDegToRad;
            Animation a{r, m, v.baby ? "CamelBabyAnimation.CAMEL_BABY_" : "CamelAnimation.CAMEL_"};
            a.walk("WALK", 2, 2.5f);
            a.apply("sitAnimationState", "SIT");
            a.apply("sitPoseAnimationState", "SIT_POSE");
            a.apply("sitUpAnimationState", "STANDUP");
            a.apply("idleAnimationState", "IDLE");
            a.apply("dashAnimationState", "DASH");
            if (auto reins = m.find("reins")) reins->visible = v.i("isRidden", v.i("isVehicle")) != 0;
            return m;
        };
        r.body(model("camel" + suffix), "textures/entity/camel/" + t + suffix + ".png");
        if (!v.baby && !v.item("saddle").empty()) equipmentLayers(r, model(t + "#saddle"), v.item("saddle"), t + "_saddle", 0);
    } else if (t == "bat") {
        auto m = r.models.bake(t);
        if (v.i("isResting", v.i("DATA_ID_FLAGS") & 1)) m["head"].yRot = r.yRot * kDegToRad;
        Animation a{r, m, "BatAnimation.BAT_"};
        a.apply("flyAnimationState", "FLYING");
        a.apply("restAnimationState", "RESTING");
        r.body(m, "textures/entity/bat/bat.png", "entity_cutout_cull");
    } else if (t == "armadillo") {
        auto m = r.models.bake(t + suffix);
        Animation a{r, m, v.baby ? "BabyArmadilloAnimation.ARMADILLO_BABY_" : "ArmadilloAnimation.ARMADILLO_"};
        const auto state = v.str("ARMADILLO_STATE");
        const bool inShell = state == "scared" || (state == "rolling" && v.i("inStateTicks") > 5) ||
                             (state == "unrolling" && v.i("inStateTicks") < 26);
        const bool hide = v.i("isHidingInShell", inShell) != 0;
        m["cube"].visible = m["body"].skipDraw = hide;
        m["left_hind_leg"].visible = m["right_hind_leg"].visible = m["tail"].visible = !hide;
        if (!hide) {
            m["head"].xRot = std::clamp(r.xRot, -22.5f, 25.f) * kDegToRad;
            m["head"].yRot = std::clamp(r.yRot, -32.5f, 32.5f) * kDegToRad;
            a.walk("WALK", 16.5f, 2.5f);
        }
        a.apply("rollOutAnimationState", "ROLL_OUT");
        a.apply("rollUpAnimationState", "ROLL_UP");
        a.apply("peekAnimationState", "PEEK");
        r.body(m, "textures/entity/armadillo/armadillo" + suffix + ".png");
    } else if (t == "rabbit") {
        auto m = r.models.bake(t + suffix);
        Animation a{r, m, v.baby ? "BabyRabbitAnimation." : "RabbitAnimation."};
        if (!a.start("idleHeadTiltAnimationState", "IDLE_HEAD_TILT")) look(m, r);
        a.apply("hopAnimationState", "HOP");
        a.apply("idleHeadTiltAnimationState", "IDLE_HEAD_TILT");
        constexpr const char* variants[] = {"brown", "white", "black", "white_splotched", "gold", "salt"};
        const int index = v.i("DATA_TYPE_ID");
        auto name = v.variant.empty() ? (index == 99 ? "evil" : variants[index > 0 && index < 6 ? index : 0]) : v.variant;
        if (name == "evil") name = "caerbannog";
        if (v.i("isToast") || v.name == "Toast") name = "toast";
        r.body(m, "textures/entity/rabbit/rabbit_" + name + suffix + ".png");
    } else if (t == "sniffer") {
        auto m = r.models.bake(t + suffix);
        look(m, r);
        Animation a{r, m, "SnifferAnimation.SNIFFER_"};
        a.walk(v.i("isSearching", v.str("DATA_STATE") == "searching") ? "SNIFF_SEARCH" : "WALK", 9, 100);
        a.apply("diggingAnimationState", "DIG");
        a.apply("sniffingAnimationState", "LONGSNIFF");
        a.apply("risingAnimationState", "STAND_UP");
        a.apply("feelingHappyAnimationState", "HAPPY");
        a.apply("scentingAnimationState", "SNIFFSNIFF");
        static const std::string skins[] = {"textures/entity/sniffer/sniffer.png", "textures/entity/sniffer/snifflet.png"};
        r.body(m, skins[v.baby]);
    }
}

} // namespace

bool creatures(Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    const bool insect = t == "silverfish" || t == "endermite";
    const bool quad = t == "llama" || t == "trader_llama" || t == "goat" || t == "polar_bear" || t == "hoglin" || t == "zoglin";
    const bool keyframe = t == "armadillo" || t == "sniffer" || t == "camel" || t == "camel_husk" || t == "bat" ||
                          t == "creaking" || t == "breeze" || t == "rabbit";
    if (!insect && !quad && !keyframe && t != "blaze" && t != "ghast" && t != "happy_ghast" && t != "snow_golem" && t != "bee" &&
        t != "strider" && t != "copper_golem" && t != "phantom") return false;
    const bool cold = t == "strider" && v.i("isSuffocating", v.i("DATA_SUFFOCATING"));
    if (t == "creaking" && v.i("IS_TEARING_DOWN")) r.death = 0, r.overlay = kNoOverlay;
    r.livingStart();
    r.rotations(insect ? 180.f : 90.f, cold || (t == "hoglin" && v.i("isConverting")));
    if (t == "phantom") {
        const float size = 1 + .15f * v.f("size", v.f("ID_SIZE"));
        r.pose.rotateX(r.xRot * kDegToRad).scale(-1, -1, 1).scale(size, size, size).translate(0, 1.3125f, .1875f).translate(0, -1.501f, 0);
        auto m = r.models.bake(t);
        const float a = v.f("flapTime", float(v.id) * 3 + r.age) * 7.448451f * kDegToRad;
        m["left_wing_base"].zRot = m["left_wing_tip"].zRot = mth::cos(a) * 16 * kDegToRad;
        m["right_wing_base"].zRot = m["right_wing_tip"].zRot = -m["left_wing_base"].zRot;
        m["tail_base"].xRot = m["tail_tip"].xRot = -(5 + mth::cos(a * 2) * 5) * kDegToRad;
        r.body(m, "textures/entity/phantom/phantom.png");
        r.draw(m, r.pose, "textures/entity/phantom/phantom_eyes.png", "eyes", v.light, kNoOverlay, 0xffffffff, nullptr, {}, 1);
        return true;
    }
    r.livingEnd();
    if (insect || t == "blaze") segmented(r);
    else if (t == "ghast" || t == "happy_ghast") ghast(r);
    else if (t == "bee") bee(r);
    else if (t == "snow_golem") snow(r);
    else if (t == "copper_golem") copper(r);
    else if (t == "strider") strider(r, cold);
    else if (quad) quadruped(r);
    else animated(r);
    return true;
}

} // namespace mc::entity
