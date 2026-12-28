#include "entity_render.h"

#include <algorithm>

namespace mc::entity {
void customHead(const EntityModel& model, const Render& r);
void heldItems(const EntityModel& model, const Render& r);

namespace {
std::string_view raiderPose(const EntityView& v, bool aggressive, bool casting) {
    if (auto it = v.data.lookup("armPose"); it != v.data.end() && it->second.type == Nbt::String) return it->second.text;
    if (v.type == "pillager") {
        if (v.i("IS_CHARGING_CROSSBOW")) return "CROSSBOW_CHARGE";
        if (v.item("mainhand").item == "minecraft:crossbow" || v.item("offhand").item == "minecraft:crossbow") return "CROSSBOW_HOLD";
        return aggressive ? "ATTACKING" : "NEUTRAL";
    }
    if (v.type == "vindicator" && aggressive) return "ATTACKING";
    if (casting) return "SPELLCASTING";
    if (v.type == "illusioner") return aggressive ? "BOW_AND_ARROW" : "CROSSED";
    return v.i("IS_CELEBRATING") ? "CELEBRATING" : "CROSSED";
}

void attack(EntityModel& m, const Render& r) {
    auto& left = m["left_arm"];
    auto& right = m["right_arm"];
    const float swing = mth::sin(r.attack*kPi);
    const float lift = mth::sin((1-(1-r.attack)*(1-r.attack))*kPi);
    if (r.v.item("mainhand").empty()) {
        left.xRot = right.xRot = -kPi/1.5f + swing*1.2f - lift*0.4f;
        left.yRot = 0.1f - swing*0.6f;
        right.yRot = -left.yRot;
    } else {
        const bool mainLeft = r.v.i("leftHanded", r.v.i("DATA_MOB_FLAGS_ID") & 2) != 0;
        auto& main = mainLeft ? left : right;
        auto& off = mainLeft ? right : left;
        right.yRot = kPi/20;
        left.yRot = -right.yRot;
        main.xRot = -1.8849558f + mth::cos(r.age*0.09f)*0.15f;
        off.xRot = mth::cos(r.age*0.19f)*0.5f;
        main.xRot += swing*2.2f - lift*0.4f;
        off.xRot += swing*1.2f - lift*0.4f;
    }
    right.zRot = mth::cos(r.age*0.09f)*0.05f + 0.05f;
    left.zRot = -right.zRot;
    right.xRot += mth::sin(r.age*0.067f)*0.05f;
    left.xRot -= mth::sin(r.age*0.067f)*0.05f;
}

void raider(EntityModel& m, const Render& r, std::string_view armPose) {
    const auto& v = r.v;
    auto& left = m["left_arm"];
    auto& right = m["right_arm"];
    const auto& head = m["head"];
    m["hat"].visible = v.type == "illusioner";
    m["arms"].visible = armPose == "CROSSED";
    left.visible = right.visible = armPose != "CROSSED";
    if (v.i("isRiding", v.riding)) {
        left.xRot = right.xRot = -kPi/5;
        auto& rl = m["right_leg"];
        auto& ll = m["left_leg"];
        rl.xRot = ll.xRot = -1.4137167f;
        rl.yRot = kPi/10;
        ll.yRot = -kPi/10;
        rl.zRot = 0.07853982f;
        ll.zRot = -0.07853982f;
    } else {
        left.xRot = mth::cos(r.walkPos*0.6662f)*2*r.walkSpeed*0.5f;
        right.xRot = mth::cos(r.walkPos*0.6662f+kPi)*2*r.walkSpeed*0.5f;
    }
    if (armPose == "ATTACKING") attack(m, r);
    else if (armPose == "SPELLCASTING" || armPose == "CELEBRATING") {
        const bool spell = armPose == "SPELLCASTING";
        right.xRot = left.xRot = mth::cos(r.age*0.6662f)*(spell ? 0.25f : 0.05f);
        right.zRot = spell ? 2.3561945f : 2.670354f;
        left.zRot = -2.3561945f;
    } else if (armPose == "BOW_AND_ARROW") {
        right.yRot = -0.1f + head.yRot;
        right.xRot = -kPi/2 + head.xRot;
        left.xRot = -0.9424779f + head.xRot;
        left.yRot = head.yRot - 0.4f;
        left.zRot = kPi/2;
    } else if (armPose == "CROSSBOW_HOLD") {
        right.yRot = -0.3f + head.yRot;
        left.yRot = 0.6f + head.yRot;
        right.xRot = -kPi/2 + head.xRot + 0.1f;
        left.xRot = -1.5f + head.xRot;
    } else if (armPose == "CROSSBOW_CHARGE") {
        const float duration = v.f("maxCrossbowChargeDuration", 25);
        const float t = std::clamp(r.hands().useTicks, 0.0f, duration)/duration;
        right.yRot = -0.8f;
        right.xRot = -0.97079635f;
        left.yRot = mth::lerp(t, 0.4f, 0.85f);
        left.xRot = mth::lerp(t, right.xRot, -kPi/2);
    }
}

void illusion(const EntityView& v, EntityPose& p, int index, float age) {
    // 새 위치는 개체별 난수로 정해지므로 이전 네 위치와 함께 받는다.
    auto location = [&](const char* key, int j) {
        const auto field = v.data.find(key);
        if (field == v.data.end() || field->second.list.size() <= std::size_t(index)) return 0.0;
        const auto& offset = field->second.list[index].list;
        return offset.size() == 3 ? offset[j].number() : 0.0;
    };
    const float ticks = v.f("illusionTicks");
    const double a = ticks > 0 ? std::pow(double((ticks-v.partialTick)/3), 0.25) : 0;
    auto delta = [&](int j, float speed, double scale) {
        const double base = location("illusionOffsets", j)*(1-a) + location("prevIllusionOffsets", j)*a;
        return float(base + mth::cos(float(index)+age*speed)*scale);
    };
    p.translate(delta(0, 0.5f, 0.025), delta(1, 0.75f, 0.0125), delta(2, 0.7f, 0.025));
}

void witch(EntityModel& m, const Render& r) {
    const auto& v = r.v;
    const auto& stack = v.item("mainhand");
    const float speed = 0.01f*float(v.i("entityId", v.id)%10);
    auto& nose = m["nose"];
    nose.xRot = mth::sin(r.age*speed)*4.5f*kDegToRad;
    nose.zRot = mth::cos(r.age*speed)*2.5f*kDegToRad;
    if (v.i("isHoldingItem", !stack.empty())) {
        nose.x = 0;
        nose.y = 1;
        nose.z = -1.5f;
        nose.xRot = -0.9f;
    }
    static const std::string texture = "textures/entity/witch/witch.png";
    r.body(m, texture);
    if (!r.cb.item || stack.empty()) return;
    auto p = r.pose;
    if (v.i("isHoldingPotion", stack.item == "minecraft:potion")) {
        m.apply(p, "nose");
        p.translate(0.0625f, 0.25f, 0).rotateZ(kPi).rotateX(140*kDegToRad).rotateZ(10*kDegToRad).rotateX(kPi);
    } else {
        m.apply(p, "arms");
        p.rotateX(0.75f).scale(1.07f, 1.07f, 1.07f).translate(0, 0.13f, -0.34f).rotateX(kPi);
    }
    r.cb.item(stack, ItemDisplayContext::Ground, p, v.light, kNoOverlay);
}

void ravager(EntityModel& m, const Render& r) {
    const auto& v = r.v;
    auto& neck = m["neck"];
    auto& jaw = m["mouth"];
    const float hit = v.f("attackTicksRemaining", std::max(0.0f, v.f("attackTick")-v.partialTick));
    if (hit > 0) {
        const float triangle = (std::abs(std::fmod(hit, 10.0f)-5)-2.5f)/2.5f;
        const float t = (1+triangle)*0.5f, extend = t*t*t*12;
        neck.z = -6.5f + extend;
        neck.y = -7 - extend*mth::sin(neck.xRot);
        jaw.xRot = hit > 5 ? mth::sin((hit-4)/4)*kPi*0.4f : kPi/20*mth::sin(kPi*hit/10);
    } else {
        const float stun = v.f("stunnedTicksRemaining", std::max(0.0f, v.f("stunnedTick")-v.partialTick));
        const float roar = v.f("roarAnimation", v.i("roarTick") > 0 ? (20-v.f("roarTick")+v.partialTick)/20 : 0.0f);
        neck.xRot = stun > 0 ? 0.21991149f : 0.0f;
        jaw.xRot = kPi*(stun > 0 ? 0.05f : 0.01f);
        if (stun > 0) neck.x = float(std::sin(stun/40.0*10))*3;
        else if (roar > 0) jaw.xRot = kPi/2*mth::sin(roar*kPi*0.25f);
    }
    const float swing = 0.4f*r.walkSpeed;
    m["right_hind_leg"].xRot = m["left_front_leg"].xRot = mth::cos(r.walkPos*0.6662f)*swing;
    m["left_hind_leg"].xRot = m["right_front_leg"].xRot = mth::cos(r.walkPos*0.6662f + kPi)*swing;
    static const std::string texture = "textures/entity/illager/ravager.png";
    r.body(m, texture);
}
}  // namespace

bool illagers(Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    if (t != "evoker" && t != "illusioner" && t != "vindicator" && t != "pillager" && t != "witch" && t != "ravager") return false;
    auto m = r.models.bake(t);
    m["head"].xRot = r.xRot*kDegToRad;
    m["head"].yRot = r.yRot*kDegToRad;
    if (t != "ravager") {
        m["right_leg"].xRot = mth::cos(r.walkPos*0.6662f)*1.4f*r.walkSpeed*0.5f;
        m["left_leg"].xRot = mth::cos(r.walkPos*0.6662f+kPi)*1.4f*r.walkSpeed*0.5f;
    }
    const bool copies = v.invisible && t == "illusioner";
    const auto original = r.pose;
    for (int i = 0; i < (copies ? 4 : 1); ++i) {
        r.pose = original;
        if (copies) {
            r.stood = nullptr;  // 같은 모델이어도 손에 든 물건의 기준점이 달라진다.
            illusion(v, r.pose, i, r.age);
        }
        r.livingStart();
        r.rotations();
        r.livingEnd();
        if (t == "witch") witch(m, r);
        else if (t == "ravager") ravager(m, r);
        else {
            const bool aggressive = v.i("isAggressive", v.i("DATA_MOB_FLAGS_ID") & 4) != 0;
            const bool casting = v.i("isCastingSpell", v.i("DATA_SPELL_CASTING_ID") > 0) != 0;
            if (!i) raider(m, r, raiderPose(v, aggressive, casting));
            static const std::string textures[] = {
                "textures/entity/illager/pillager.png", "textures/entity/illager/vindicator.png",
                "textures/entity/illager/evoker.png", "textures/entity/illager/illusioner.png"
            };
            const auto& texture = textures[t == "pillager" ? 0 : t == "vindicator" ? 1 : t == "evoker" ? 2 : 3];
            if (copies) r.draw(m, r.pose, texture, "entity_cutout", v.light, r.overlay);
            else r.body(m, texture);
            customHead(m, r);
            if (t == "pillager" || (t != "vindicator" && casting) || (t != "evoker" && aggressive)) heldItems(m, r);
        }
    }
    return true;
}
}  // namespace mc::entity
