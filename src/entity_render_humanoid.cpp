#include "dressing.h"
#include "entity_look.h"
#include "json.h"
#include "model_drawer.h"
#include "pack.h"

#include <algorithm>
#include <cstring>
#include <iterator>

namespace mc {
namespace entity {

// 좀비의 팔은 흔들기 전, 해골의 팔은 모든 동작이 끝난 뒤에 덮어쓴다.
void setupUndeadArms(EntityModel& m, const Render& r);
void finishMobArms(EntityModel& m, const Render& r);

static bool avatar(const EntityView& v) { return v.type == "player" || v.type == "mannequin"; }
static bool skeleton(const EntityView& v) {
    return v.type == "skeleton" || v.type == "stray" || v.type == "bogged" || v.type == "wither_skeleton" || v.type == "parched";
}
static double speedSqr(const EntityView& v) {
    const auto& d = v.velocity;
    return d[0]*d[0] + d[1]*d[1] + d[2]*d[2];
}

void tickAvatar(EntityView& v) {
    const auto pose = v.str("DATA_POSE", v.pose);
    const bool glide = v.flying();
    if (v.i("isUsingItem", v.i("DATA_LIVING_ENTITY_FLAGS") & 1)) v.animations.try_emplace("useItem", v.tickCount - 1);
    else if (!v.animations.empty()) v.animations.erase("useItem");
    v.flyingTicks = glide ? v.flyingTicks + 1 : 0;
    v.prevWing = v.wing;
    Float3 goal{kPi / 12, 0, -kPi / 12};
    if (glide) {
        const double length = std::sqrt(speedSqr(v));
        float ratio = 1;
        if (v.velocity[1] < 0 && length >= 1e-4) ratio -= float(std::pow(-v.velocity[1] / length, 1.5));
        goal = {mth::lerp(ratio, kPi / 12, 0.34906584f), 0, mth::lerp(ratio, -kPi / 12, -kPi / 2)};
    } else if (v.crouching || pose == "crouching" || pose == "CROUCHING") goal = {0.6981317f, 0.08726646f, -kPi / 4};
    for (int j = 0; j < 3; ++j) v.wing[j] += (goal[j] - v.wing[j]) * 0.3f;
    if (!avatar(v)) return;

    // 플레이어의 망토는 이동 전, 마네킹의 망토는 이동 후 자리를 따라간다.
    const auto& anchor = v.type == "player" ? v.prevPos : v.pos;
    if (v.type == "mannequin") v.prevVelocity = v.velocity;
    v.prevCloak = v.cloak;
    for (int j = 0; j < 3; ++j) {
        const double d = anchor[j] - v.cloak[j];
        if (std::abs(d) > 10) v.cloak[j] = v.prevCloak[j] = anchor[j];
        else v.cloak[j] += d * 0.25;
    }
    v.prevBob = v.bob;
    v.prevWalkDist = v.walkDist;
    if (v.type == "player") {
        const auto& d = v.velocity;
        const float horizontal = float(std::sqrt(d[0]*d[0] + d[2]*d[2]));
        const bool walk = v.i("onGround") && !v.deathTime && !(v.i("DATA_SHARED_FLAGS_ID") & 16);
        v.bob += ((walk ? std::min(horizontal, 0.1f) : 0.0f) - v.bob) * 0.4f;
        if (v.riding) v.prevBob = v.bob, v.bob = 0;
        const float x = float(v.pos[0] - v.prevPos[0]), z = float(v.pos[2] - v.prevPos[2]);
        v.walkDist += v.f("walkedDistance", v.i("localPlayer") ? std::sqrt(x*x + z*z)*0.6f : 0.0f);
    }
}

static bool twoArms(ArmPose p) { return p == ArmPose::BowAndArrow || p == ArmPose::CrossbowHold || p == ArmPose::CrossbowCharge; }

static ArmPose armPose(std::string_view name) {
    static const char* const kNames[] = {"EMPTY", "ITEM", "BRUSH", "THROW_TRIDENT", "BLOCK", "BOW_AND_ARROW", "CROSSBOW_HOLD", "CROSSBOW_CHARGE", "SPYGLASS", "TOOT_HORN", "SPEAR"};
    for (int i = 0; i < int(std::size(kNames)); i++) if (name == kNames[i]) return ArmPose(i);
    return ArmPose::Empty;
}

Hands::Hands(const EntityView& view) : v(view), mainhand(&view.item("mainhand")), offhand(&view.item("offhand")) {
    auto label = [&](std::string_view key) -> std::string_view {
        const auto it = v.data.lookup(key);
        return it != v.data.end() && it->second.type == Nbt::String ? std::string_view(it->second.text) : std::string_view{};
    };
    const int flags = v.i("DATA_LIVING_ENTITY_FLAGS");
    const auto hand = label("DATA_PLAYER_MAIN_HAND");
    mainRight = v.i("DATA_PLAYER_MAIN_HAND", !v.i("leftHanded", v.i("DATA_MOB_FLAGS_ID") & 2)) != 0 && hand != "left" && hand != "LEFT";
    usingItem = v.i("isUsingItem", flags & 1) != 0;
    useRight = mainRight != (v.i("useOffhand", flags & 2) != 0);
    const auto start = usingItem ? v.animations.find("useItem") : v.animations.end();
    useTicks = v.f("ticksUsingItem", usingItem ? (start != v.animations.end() ? float(v.tickCount-start->second) : 0.0f)+v.partialTick : 0.0f);
    swinging = v.i("hasSwing", v.swingTicks >= 0 || v.attack > 0) != 0;
    swingRight = mainRight != (v.i("offhandSwing") != 0);
    auto kind = v.str("swingType", "WHACK");
    for (char& c : kind) if (c >= 'a' && c <= 'z') c = char(c - ('a' - 'A'));
    swing = kind == "WHACK" ? Swing::Whack : kind == "STAB" ? Swing::Stab : Swing::Other;
    const ArmPose main = pose(mainRight);
    ArmPose off = pose(!mainRight);
    if (avatar(v) && twoArms(main)) off = item(!mainRight).empty() ? ArmPose::Empty : ArmPose::Item;
    right = mainRight ? main : off, left = mainRight ? off : main;
    if (const auto named = label("rightArmPose"); !named.empty()) right = armPose(named);
    if (const auto named = label("leftArmPose"); !named.empty()) left = armPose(named);
}

ArmPose Hands::pose(bool isRight) const {
    const auto& stack = item(isRight);
    const std::string& id = stack.item;
    const bool stab = swinging && swingRight == isRight && swing == Swing::Stab;
    auto spear = [&] {
        if (stab) return true;
        if (stack.empty()) return false;
        const int hands = v.i("spearHands", -1);
        return hands >= 0 ? (hands & (mainRight == isRight ? 1 : 2)) != 0 : id.size() >= 6 && id.compare(id.size()-6, 6, "_spear") == 0;
    };
    if (!avatar(v)) {
        if (v.type == "armor_stand" || v.type == "giant") return ArmPose::Empty;
        if (isRight == mainRight && v.i("isAggressive", v.i("DATA_MOB_FLAGS_ID") & 4)) {
            if (skeleton(v) && id == "minecraft:bow") return ArmPose::BowAndArrow;
            if (v.type == "drowned" && id == "minecraft:trident") return ArmPose::ThrowTrident;
        }
        return spear() ? ArmPose::Spear : ArmPose::Empty;
    }
    if (stack.empty()) return ArmPose::Empty;
    if (!swinging && id == "minecraft:crossbow") {
        const auto* charged = stack.component("minecraft:charged_projectiles");
        if (charged && !charged->list.empty()) return ArmPose::CrossbowHold;
    }
    if (usingItem && useRight == isRight) {
        const float ticks = useTicks - v.partialTick;
        if (id == "minecraft:bow") return ArmPose::BowAndArrow;
        if (id == "minecraft:trident") return ArmPose::ThrowTrident;
        if (id == "minecraft:crossbow") return ArmPose::CrossbowCharge;
        if (id == "minecraft:spyglass") return ticks < 1200 ? ArmPose::Spyglass : ArmPose::Item;
        if (id == "minecraft:goat_horn") return ticks < v.f("hornDuration", 140) ? ArmPose::TootHorn : ArmPose::Item;
        if (id == "minecraft:brush") return ticks < 200 && v.i("brushing", 1) ? ArmPose::Brush : ArmPose::Item;
        if (const auto* consume = stack.component("minecraft:consumable")) {
            if (ticks < std::floor(float(consume->number("consume_seconds", 1.6))*20)) {
                const auto* animation = consume->find("animation");
                if (animation) {
                    const auto& name = animation->text;
                    if (name == "block") return ArmPose::Block;
                    if (name == "bow") return ArmPose::BowAndArrow;
                    if (name == "trident") return ArmPose::ThrowTrident;
                    if (name == "crossbow") return ArmPose::CrossbowCharge;
                    if (name == "spyglass") return ArmPose::Spyglass;
                    if (name == "toot_horn") return ArmPose::TootHorn;
                    if (name == "brush") return ArmPose::Brush;
                    if (name == "spear") return ArmPose::Spear;
                }
            }
        } else if (stack.component("minecraft:blocks_attacks")) return ArmPose::Block;
        else if (stack.component("minecraft:kinetic_weapon")) return ArmPose::Spear;
    }
    return spear() ? ArmPose::Spear : ArmPose::Item;
}

static float progress(float x, float a, float b) { return std::clamp((x-a)/(b-a), 0.0f, 1.0f); }
static float square(float x) { return x*x; }
static float cube(float x) { return x*x*x; }
static float sineEase(float x) { return -(mth::cos(kPi*x)-1)/2; }
static float expoEase(float x) {
    if (x == 0 || x == 1) return x;
    return x < 0.5f ? float(std::pow(2.0, 20.0*x-10.0)/2) : float((2.0-std::pow(2.0, -20.0*x+10.0))/2);
}
static float elastic(float x) {
    if (x == 0 || x == 1) return x;
    const double s = std::sin((20.0*x - 11.125) * kPi * 4 / 9);
    return x < 0.5f ? float(-std::pow(2.0, 20.0*x-10.0)*s/2) : float(std::pow(2.0, -20.0*x+10.0)*s/2+1);
}
struct Spear {
    float raise, sway, lower, back, intensity, slow, fast;
    Spear(const Nbt& weapon, float time) {
        const float delay = float(weapon.i32("delay_ticks"));
        auto finish = [&](const char* key) {
            const auto* condition = weapon.find(key);
            return delay + (condition ? float(condition->i32("max_duration_ticks")) : 0.0f);
        };
        const float a = finish("dismount_conditions"), b = finish("knockback_conditions"), c = finish("damage_conditions");
        raise = delay > 0 ? progress(time, 0, delay) : 1;
        sway = progress(time, a-20, a);
        lower = 1 - cube(1 - elastic(progress(time-20, b-40, b)));
        back = progress(time, c-5, c);
        intensity = 2 * std::sqrt(1 - square(sway - 1)) - 2 * (1 - std::sqrt(1 - back*back));
        slow = mth::sin(time * 19 * kDegToRad) * intensity;
        fast = mth::sin(time * 30 * kDegToRad) * intensity;
    }
};

static void poseArm(EntityModel& m, const Render& r, const Hands& h, bool right) {
    auto& a = m.limb(right ? Limb::RightArm : Limb::LeftArm);
    auto& b = m.limb(right ? Limb::LeftArm : Limb::RightArm);
    const auto& head = m.limb(Limb::Head);
    const float sign = right ? 1.0f : -1.0f;
    const ArmPose p = right ? h.right : h.left;
    if (p == ArmPose::Empty) a.yRot = 0;
    else if (p == ArmPose::Item || p == ArmPose::Brush || p == ArmPose::ThrowTrident) {
        a.xRot = a.xRot*0.5f - (p == ArmPose::Item ? kPi/10 : p == ArmPose::Brush ? kPi/5 : kPi);
        a.yRot = 0;
    } else if (p == ArmPose::Block) {
        a.xRot = a.xRot*0.5f - 0.9424779f + std::clamp(head.xRot, -1.3962634f, 0.43633232f);
        a.yRot = -sign*30*kDegToRad + std::clamp(head.yRot, -kPi/6, kPi/6);
    } else if (p == ArmPose::BowAndArrow) {
        a.yRot = -sign*0.1f + head.yRot;
        b.yRot = sign*0.1f + head.yRot + sign*0.4f;
        a.xRot = b.xRot = -kPi/2 + head.xRot;
    } else if (p == ArmPose::CrossbowHold) {
        a.yRot = -sign*0.3f + head.yRot;
        b.yRot = sign*0.6f + head.yRot;
        a.xRot = -kPi/2 + head.xRot + 0.1f;
        b.xRot = -1.5f + head.xRot;
    } else if (p == ArmPose::CrossbowCharge) {
        const float t = progress(h.useTicks, 0, r.v.f("maxCrossbowChargeDuration", 25));
        a.yRot = -sign*0.8f;
        a.xRot = -0.97079635f;
        b.yRot = mth::lerp(t, 0.4f, 0.85f)*sign;
        b.xRot = mth::lerp(t, a.xRot, -kPi/2);
    } else if (p == ArmPose::Spyglass) {
        a.xRot = std::clamp(head.xRot - 1.9198622f - (r.v.crouching ? kPi/12 : 0), -2.4f, 3.3f);
        a.yRot = head.yRot - sign*(kPi/12);
    } else if (p == ArmPose::TootHorn) {
        a.xRot = std::clamp(head.xRot, -1.2f, 1.2f) - 1.4835298f;
        a.yRot = head.yRot - sign*(kPi/6);
    } else if (p == ArmPose::Spear) {
        a.yRot = -sign*0.1f + head.yRot;
        a.xRot = -kPi/2 + head.xRot + 0.8f;
        if (r.v.flying() || r.swim > 0) a.xRot -= 0.9599311f;
        a.yRot = kDegToRad * std::clamp((180.0f/kPi)*a.yRot, -60.0f, 60.0f);
        a.xRot = kDegToRad * std::clamp((180.0f/kPi)*a.xRot, -120.0f, 30.0f);
        const auto* weapon = h.item(right).component("minecraft:kinetic_weapon");
        if (weapon && h.useTicks > 0 && (!h.usingItem || h.useRight == right)) {
            const Spear s(*weapon, h.useTicks);
            a.yRot += -sign * s.fast * kDegToRad * s.intensity;
            a.zRot += -sign * s.slow * kDegToRad * s.intensity * 0.5f;
            a.xRot += kDegToRad * (-40 * progress(s.raise, 0, 0.5f) + 30 * progress(s.raise, 0.5f, 0.8f)
                - 20 * progress(s.raise, 0.8f, 1) + 20*s.lower + 10*s.back + 0.6f*s.slow*s.intensity);
        }
    }
}

static void swing(EntityModel& m, const Render& r, const Hands& h) {
    const float t = r.attack;
    if (!h.swinging || t <= 0) return;
    auto& arm = m.limb(h.swingRight ? Limb::RightArm : Limb::LeftArm);
    auto& right = m.limb(Limb::RightArm);
    auto& left = m.limb(Limb::LeftArm);
    const float angle = m.limb(Limb::Body).yRot = mth::sin(std::sqrt(t) * (2*kPi)) * (h.swingRight ? 0.2f : -0.2f);
    const float scale = r.v.f("ageScale", r.v.baby ? 0.5f : 1.0f);
    right.z = mth::sin(angle)*5*scale;
    right.x = -mth::cos(angle)*5*scale;
    left.z = -right.z;
    left.x = -right.x;
    right.yRot += angle;
    left.yRot += angle;
    left.xRot += angle;
    if (h.swing == Hands::Swing::Whack) {
        const float a = mth::sin((1-square(square(1-t)))*kPi), b = mth::sin(t*kPi);
        arm.xRot -= a*1.2f + b*-(m.limb(Limb::Head).xRot - 0.7f)*0.75f;
        arm.yRot += angle*2;
        arm.zRot += b*-0.4f;
    } else if (h.swing == Hands::Swing::Stab) {
        right.yRot -= angle;
        left.yRot -= angle;
        left.xRot -= angle;
        arm.xRot += (90*sineEase(progress(t, 0, 0.05f)) - 120*square(progress(t, 0.05f, 0.2f)) + 30*expoEase(progress(t, 0.4f, 1))) * kDegToRad;
    }
}

static float rotLerpRad(float t, float a, float b) {
    float d = std::fmod(b-a, 2*kPi);
    if (d < -kPi) d += 2*kPi;
    if (d >= kPi) d -= 2*kPi;
    return a + t*d;
}
static void swim(EntityModel& m, const Render& r, const Hands& h) {
    if (!r.v.flying()) m.limb(Limb::Head).xRot = rotLerpRad(r.swim, m.limb(Limb::Head).xRot, -kPi/4);
    const float t = std::fmod(r.walkPos, 26.0f);
    if (!h.usingItem) {
        const float l = (h.left == ArmPose::Spear || (h.swinging && !h.swingRight)) ? 0 : r.swim;
        const float a = (h.right == ArmPose::Spear || (h.swinging && h.swingRight)) ? 0 : r.swim;
        float x = 0, lz = kPi, rz = kPi;
        if (t < 14) {
            const float delta = 1.8707964f * (-65*t + t*t) / (-65*14 + 14*14);
            lz += delta;
            rz -= delta;
        } else if (t < 22) {
            const float f = (t-14)/8;
            x = kPi/2*f;
            lz = 5.012389f - 1.8707964f*f;
            rz = 1.2707963f + 1.8707964f*f;
        } else x = kPi/2 - kPi/2*((t-22)/4);
        auto& left = m.limb(Limb::LeftArm);
        auto& right = m.limb(Limb::RightArm);
        left.xRot = rotLerpRad(l, left.xRot, x);
        left.yRot = rotLerpRad(l, left.yRot, kPi);
        left.zRot = rotLerpRad(l, left.zRot, lz);
        right.xRot = mth::lerp(a, right.xRot, x);
        right.yRot = mth::lerp(a, right.yRot, kPi);
        right.zRot = mth::lerp(a, right.zRot, rz);
    }
    const float leg = r.walkPos*0.33333334f;
    m.limb(Limb::LeftLeg).xRot = mth::lerp(r.swim, m.limb(Limb::LeftLeg).xRot, 0.3f*mth::cos(leg+kPi));
    m.limb(Limb::RightLeg).xRot = mth::lerp(r.swim, m.limb(Limb::RightLeg).xRot, 0.3f*mth::cos(leg));
}

void setupHumanoid(EntityModel& m, const Render& r) {
    const auto& v = r.v;
    auto& right = m.limb(Limb::RightArm);
    auto& left = m.limb(Limb::LeftArm);
    auto& rl = m.limb(Limb::RightLeg);
    auto& ll = m.limb(Limb::LeftLeg);
    m.limb(Limb::Head).xRot = v.flying() ? -kPi/4 : r.xRot*kDegToRad;
    m.limb(Limb::Head).yRot = r.yRot*kDegToRad;
    const float speed = float(speedSqr(v))/0.2f;
    const float divisor = v.f("speedValue", v.flying() ? std::max(1.0f, speed*(speed*speed)) : 1.0f);
    const float c = mth::cos(r.walkPos*0.6662f), d = mth::cos(r.walkPos*0.6662f + kPi);
    right.xRot = d*2*r.walkSpeed*0.5f/divisor;
    left.xRot = c*2*r.walkSpeed*0.5f/divisor;
    rl.xRot = c*1.4f*r.walkSpeed/divisor;
    ll.xRot = d*1.4f*r.walkSpeed/divisor;
    rl.yRot = rl.zRot = 0.005f;
    ll.yRot = ll.zRot = -0.005f;
    if (v.riding) {
        right.xRot -= kPi/5;
        left.xRot -= kPi/5;
        rl.xRot = ll.xRot = -1.4137167f;
        rl.yRot = kPi/10;
        ll.yRot = -kPi/10;
        rl.zRot = 0.07853982f;
        ll.zRot = -0.07853982f;
    }
    const Hands& h = r.hands();
    const bool firstRight = h.usingItem ? h.useRight : (h.mainRight == twoArms(h.mainRight ? h.left : h.right));
    const ArmPose first = firstRight ? h.right : h.left;
    poseArm(m, r, h, firstRight);
    if (!twoArms(first) && first != ArmPose::ThrowTrident) poseArm(m, r, h, !firstRight);
    swing(m, r, h);
    const bool mob = !avatar(v) && v.type != "armor_stand";
    if (mob) setupUndeadArms(m, r);
    if (v.crouching) {
        m.limb(Limb::Body).xRot = 0.5f;
        left.xRot += 0.4f;
        right.xRot += 0.4f;
        rl.z += 4;
        ll.z += 4;
        m.limb(Limb::Head).y += 4.2f;
        m.limb(Limb::Body).y += 3.2f;
        left.y += 3.2f;
        right.y += 3.2f;
    }
    const float z = mth::cos(r.age*0.09f)*0.05f + 0.05f, x = mth::sin(r.age*0.067f)*0.05f;
    if (h.right != ArmPose::Spyglass) right.zRot += z, right.xRot += x;
    if (h.left != ArmPose::Spyglass) left.zRot -= z, left.xRot -= x;
    if (r.swim > 0 && v.type != "drowned") swim(m, r, h);
    if (mob) finishMobArms(m, r);
}

static float flightScale(const EntityView& v) {
    const float t = v.f("fallFlyingTimeInTicks", float(v.flyingTicks) + v.partialTick);
    return std::clamp(t*t/100, 0.0f, 1.0f);
}

static void avatarRotations(Render& r) {
    const auto& v = r.v;
    if (v.crouching && v.i("renderOffset", 1)) r.pose.translate(0, -v.scale*2/16, 0);
    r.livingStart();
    r.rotations();
    if (v.flying()) {
        if (!v.spin) r.pose.rotateX(flightScale(v)*(-90-r.xRot)*kDegToRad);
        const auto velocity = [&](int j) { return mth::lerp(double(v.partialTick), v.prevVelocity[j], v.velocity[j]); };
        const double x = velocity(0), z = velocity(2), length = x*x + z*z;
        const float cosPitch = mth::cos(r.pitch*kDegToRad), yaw = -mth::rotLerp(v.partialTick, v.prevHeadYaw, v.headYaw)*kDegToRad;
        const double dx = mth::sin(yaw)*cosPitch, dz = mth::cos(yaw)*cosPitch;
        const double look = dx*dx + dz*dz;
        if (v.i("shouldApplyFlyingYRot", length > 1e-5f && look > 1e-5f)) {
            const double sign = x*dz-z*dx, a = 1/std::sqrt(length), b = 1/std::sqrt(look);
            const double dot = (x*a)*(dx*b) + (z*a)*(dz*b);
            const float angle = float(((sign > 0) - (sign < 0)) * std::acos(std::min(1.0, std::abs(dot))));
            r.pose.rotateY(v.f("flyingYRot", angle));
        }
    } else if (r.swim > 0) {
        r.pose.rotateX(mth::lerp(r.swim, 0.0f, v.inWater ? -90-r.xRot : -90.0f)*kDegToRad);
        if (v.visuallySwimming()) r.pose.translate(0, -1, 0.3f);
    }
    r.livingEnd(0.9375f, 0.9375f, 0.9375f);
}

static void avatarParts(EntityModel& m, const EntityView& v) {
    const bool visible = !v.i("isSpectator");
    for (const auto* name : {"body", "left_arm", "right_arm", "left_leg", "right_leg"}) m[name].visible = visible;
    const int mask = v.i("DATA_PLAYER_MODE_CUSTOMISATION", 127);
    m["jacket"].visible = v.i("showJacket", mask & 2) != 0;
    m["left_sleeve"].visible = v.i("showLeftSleeve", mask & 4) != 0;
    m["right_sleeve"].visible = v.i("showRightSleeve", mask & 8) != 0;
    m["left_pants"].visible = v.i("showLeftPants", mask & 16) != 0;
    m["right_pants"].visible = v.i("showRightPants", mask & 32) != 0;
    m["hat"].visible = v.i("showHat", mask & 64) != 0;
}

static bool smallStand(const EntityView& v) {
    return v.type == "armor_stand" && v.i("isSmall", v.i("DATA_CLIENT_FLAGS", v.baby ? 1 : 0) & 1);
}

static void standParts(EntityModel& m, const Render& r, bool wood) {
    const auto& v = r.v;
    const int flags = v.i("DATA_CLIENT_FLAGS", v.baby ? 1 : 0);
    auto pose = [&](const char* name, const char* key, Float3 rot = {}) {
        auto& part = m[name];
        const auto field = v.data.lookup(key);
        if (field != v.data.end() && field->second.list.size() == 3) {
            for (int j = 0; j < 3; ++j) rot[j] = float(field->second.list[j].number());
        }
        part.xRot = kDegToRad*rot[0];
        part.yRot = kDegToRad*rot[1];
        part.zRot = kDegToRad*rot[2];
    };
    pose("head", "DATA_HEAD_POSE");
    pose("body", "DATA_BODY_POSE");
    pose("left_arm", "DATA_LEFT_ARM_POSE", {-10, 0, -10});
    pose("right_arm", "DATA_RIGHT_ARM_POSE", {-15, 0, 10});
    pose("left_leg", "DATA_LEFT_LEG_POSE", {-1, 0, -1});
    pose("right_leg", "DATA_RIGHT_LEG_POSE", {1, 0, 1});
    if (wood) {
        m["hat"].visible = false;
        m["right_arm"].visible = m["left_arm"].visible = v.i("showArms", flags & 4) != 0;
        m["base_plate"].visible = v.i("showBasePlate", !(flags & 8)) != 0;
        m["base_plate"].yRot = -r.yaw*kDegToRad;
        for (const auto* name : {"left_body_stick", "right_body_stick", "shoulder_stick"}) pose(name, "DATA_BODY_POSE");
    }
}

static Dressing& dressing(const Render& r) {
    const auto& v = r.v;
    if (!v.worn.is) v.worn.is = std::make_shared<Dressing>();
    auto& d = *v.worn.is;
    if (d.source != &r.models || !d.matches(v)) d.start(v), d.source = &r.models;
    return d;
}

bool humanoid(Render& r) {
    const auto& v = r.v;
    const bool stand = v.type == "armor_stand";
    if (!stand && !avatar(v)) return false;
    const int flags = v.i("DATA_CLIENT_FLAGS", v.baby ? 1 : 0);
    static const std::string layers[] = {"player", "player_slim", "armor_stand", "armor_stand_small"};
    const auto& layer = layers[stand ? 2 + int(smallStand(v)) : int(v.slim)];
    EntityModel temporary{};
    Dressing* d = r.direct() ? &dressing(r) : nullptr;
    auto& model = d ? d->posed : temporary;
    if (!model.layer) {
        model = r.models.bake(layer);
        if (stand) standParts(model, r, true);
        else avatarParts(model, v);
        if (d) {
            d->initial = model.parts;
            if (stand) d->plate = model.layer->index.at("base_plate");
        }
    } else {
        model.parts = d->initial;
        if (stand) model.parts[std::size_t(d->plate)].yRot = -r.yaw*kDegToRad;
    }
    if (stand) {
        r.livingStart();
        r.pose.rotateY((180-r.bodyRot)*kDegToRad);
        const float wiggle = v.f("wiggle", v.gameTime < 0 ? 5 : float(v.gameTime-v.i("standHit"))+v.partialTick);
        if (wiggle < 5) r.pose.rotateY(mth::sin(wiggle/1.5f*kPi)*3*kDegToRad);
        r.livingEnd();
        // 팔과 몸의 각도는 받침대 메타데이터가 전부 덮는다. 자리까지 바뀌는 때만 다시 계산한다.
        if (v.crouching || r.attack > 0) {
            setupHumanoid(model, r);
            standParts(model, r, true);
        }
        static const std::string skin = "textures/entity/armorstand/armorstand.png";
        if (v.i("isMarker", flags & 16)) {
            if (!v.invisible || v.seeInvisible)
                r.draw(model, r.pose, skin, v.invisible ? "entity_translucent" : "entity_cutout", v.light, r.overlay,
                       v.invisible ? 0x26ffffff : 0xffffffff, nullptr, {}, 0, false);
        } else r.body(model, skin);
    } else {
        avatarRotations(r);
        setupHumanoid(model, r);
        r.body(model, "skin", "entity_translucent", 0xffffffff, v.skin);
        if (v.i("isSpectator")) return true;
    }
    humanoidLayers(model, r, layer);
    return true;
}

static void headItemTransform(EntityPose& p, float offset = 0) {
    p.translate(0, -0.25f+offset, 0).rotateY(180*kDegToRad).scale(0.625f, -0.625f, -0.625f);
}

static void spearItem(EntityPose& p, const Render& r, const Hands& h, bool right) {
    const bool stab = h.swinging && h.swingRight == right && h.swing == Hands::Swing::Stab && r.attack > 0;
    const bool use = h.usingItem && h.useRight == right && h.useTicks != 0 && (right ? h.right : h.left) == ArmPose::Spear;
    if (!stab && !use) return;
    auto turn = [&](const Quat& rotation, float y) {
        // rotateAround는 두 축을 더한 뒤 평행 이동을 더한다.
        Float3 center;
        for (int i = 0; i < 3; ++i)
            center[i] = p.pose.m[4+i]*y + p.pose.m[8+i]*.125f + p.pose.m[12+i];
        p.rotate(rotation);
        for (int i = 0; i < 3; ++i)
            p.pose.m[12+i] = center[i] - (p.pose.m[4+i]*y + p.pose.m[8+i]*.125f);
    };
    const float attack = square(progress(r.attack, 0.05f, 0.2f)), retract = expoEase(progress(r.attack, 0.4f, 1));
    if (stab) {
        const auto* main = r.v.item("mainhand").component("minecraft:kinetic_weapon");
        const float jet = main ? float(main->number("forward_movement")) : 0;
        turn(Quat::axis(-1, 0, 0, 70*(attack-retract)*kDegToRad), -.125f);
        p.translate(0, jet*(attack-retract), 0);
    }
    const auto* weapon = use ? h.item(right).component("minecraft:kinetic_weapon") : nullptr;
    if (!weapon) return;
    const Spear s(*weapon, h.useTicks);
    const int hit = r.v.i("kineticHit", -1);
    const float t = r.v.f("ticksSinceKineticHitFeedback", hit < 0 ? 0 : float(r.v.gameTime-hit)+r.v.partialTick);
    const float feedback = 0.4f*(1 - square(square(1-progress(t, 1, 3))) - sineEase(progress(t, 3, 10)));
    const float x = (1-s.raise)-1, raised = 1 - (1 + 2.70158f*cube(x) + 1.70158f*square(x));
    p.translate(0, float(-feedback*0.4), -float(weapon->number("forward_movement"))*(raised-s.back)+feedback);
    turn(Quat::axis(-1, 0, 0, (70*(s.raise-s.back) - 40*(attack-retract))*kDegToRad), -.03125f);
    turn(Quat::axis(0, 1, 0, (right ? 90.0f : -90.0f)*(s.raise-s.sway + 3*retract+attack)*kDegToRad), 0);
}

void heldItems(const EntityModel& m, const Render& r) {
    if (!r.cb.item) return;
    const auto& v = r.v;
    const Hands& h = r.hands();
    for (bool right : {true, false}) {
        const auto& stack = h.item(right);
        if (stack.empty()) continue;
        const float sign = right ? 1.0f : -1.0f;
        if (avatar(v) && h.usingItem && h.useRight == right && r.attack < 1e-5f && stack.item == "minecraft:spyglass") {
            auto p = r.pose;
            m.parts.front().apply(p);
            auto head = m.limb(Limb::Head);
            head.xRot = std::clamp(head.xRot, -kPi/6, kPi/2);
            head.apply(p);
            headItemTransform(p);
            p.translate(sign*2.5f/16, -0.0625f, 0);
            r.cb.item(stack, ItemDisplayContext::Head, p, v.light, kNoOverlay);
        } else {
            const int id = m.limbId(right ? Limb::RightArm : Limb::LeftArm);
            const ModelPlacement& body = r.placed(m);
            auto p = body[id].pose;
            float aside = 0;  // 손은 팔이 매달린 자리만 옮긴다. 기울기는 같다
            if (avatar(v) && v.slim) aside = sign*0.5f;
            if (skeleton(v)) aside = sign;
            if (aside != 0) {
                const auto& arm = m.parts[std::size_t(id)];
                auto hung = body[0].pose;
                hung.translate((arm.x + aside)/16, arm.y/16, arm.z/16);
                p.pose.set(3, hung.pose.column(3));
            }
            p.rotateX(-90*kDegToRad).rotateY(180*kDegToRad);
            if (v.baby && v.type != "armor_stand") p.translate(0, 1.0f/16, -4.5f/16);
            else p.translate(sign/16, 2.0f/16, -10.0f/16);
            spearItem(p, r, h, right);
            r.cb.item(stack, right ? ItemDisplayContext::ThirdPersonRightHand : ItemDisplayContext::ThirdPersonLeftHand, p, v.light, kNoOverlay);
        }
    }
}

static std::string equipmentId(const ItemStack& stack, const char* slot) {
    const auto* eq = stack.component("minecraft:equippable");
    return !stack.empty() && eq && eq->string("slot") == slot ? eq->string("asset_id") : "";
}

void customHead(const EntityModel& m, const Render& r) {
    const auto& t = r.v.type;
    const bool sulfur = t == "sulfur_cube", villager = t == "villager" || t == "zombie_villager";
    const auto& stack = r.v.item(sulfur ? "body" : "head");
    if (stack.empty()) return;
    if (!sulfur) {
        if (const auto* eq = stack.component("minecraft:equippable"); eq && eq->find("asset_id") && eq->string("slot") == "head")
            return;
    }
    auto p = r.pose;
    if (sulfur) p.scale(0.84210527f, 0.84210527f, 0.84210527f);
    if (t == "piglin" || t == "piglin_brute" || t == "zombified_piglin") p.scale(1.0019531f, 1, 1.0019531f);
    m.apply(p, sulfur ? "cube" : "head");
    if (t == "copper_golem") p.translate(0, 0.125f, 0).scale(1.0625f, 1.0625f, 1.0625f);
    if constexpr (MC >= 260400) {  // HeadedModel.getCustomHeadLayerScale
        const float s = !r.v.baby ? 1 : villager ? 0.85f : t == "piglin" || t == "zombified_piglin" ? 0.9f :
                        t == "zombie" || t == "husk" || t == "drowned" || t == "frostbite" ? 0.75f : 1;
        if (s != 1) p.scale(s, s, s);
    }
    struct Head { std::string_view name; std::string texture; };
    static const Head heads[] = {
        {"skeleton_skull", "textures/entity/skeleton/skeleton.png"}, {"wither_skeleton_skull", "textures/entity/skeleton/wither_skeleton.png"},
        {"zombie_head", "textures/entity/zombie/zombie.png"}, {"creeper_head", "textures/entity/creeper/creeper.png"},
        {"dragon_head", "textures/entity/enderdragon/dragon.png"}, {"piglin_head", "textures/entity/piglin/piglin.png"},
        {"player_head", "textures/entity/player/slim/steve.png"}
    };
    const auto id = stack.item.compare(0,10,"minecraft:") == 0 ? std::string_view(stack.item).substr(10) : std::string_view{};
    for (const auto& head : heads) {
        if (id != head.name) continue;
        if (villager || sulfur) p.translate(0, villager ? -0.07421875f : 0.625f, 0);
        p.scale(1.1875f, 1.1875f, 1.1875f);
        const bool dragon = stack.item == "minecraft:dragon_head";
        auto skull = r.models.bake(dragon ? "dragon_skull" : head.name);
        skull["head"].xRot = skull["head"].yRot = 0;
        const float angle = r.v.f("wornHeadAnimationPos", r.walkPos)*kPi*0.2f;
        if (dragon) skull["jaw"].xRot = float(std::sin(double(angle))+1)*0.2f;
        else if (stack.item == "minecraft:piglin_head") {
            skull["left_ear"].zRot = float(-(std::cos(double(angle*1.2f))+2.5))*0.2f;
            skull["right_ear"].zRot = float(std::cos(double(angle))+2.5)*0.2f;
        }
        const auto overrideTexture = r.v.data.lookup("wornHeadTexture");
        const auto& texture = overrideTexture == r.v.data.end() ? head.texture : overrideTexture->second.text;
        const bool profile = stack.item == "minecraft:player_head" && stack.component("minecraft:profile");
        r.draw(skull, p, texture, profile ? (sulfur ? "entity_cutout" : "entity_translucent") : "entity_cutout_z_offset", r.v.light);
        return;
    }
    if (sulfur || !r.cb.item) return;
    headItemTransform(p, villager ? -0.1171875f : 0);
    r.cb.item(stack, ItemDisplayContext::Head, p, r.v.light, kNoOverlay);
}

static std::string asset(const std::string& id, const std::string& prefix, const char* suffix = "") {
    const auto [ns, path] = splitId(id);
    return (ns == "minecraft" ? "" : ns + ":") + prefix + path + suffix;
}

static const Json& equipment(const Render& r, const std::string& id) {
    static const Json none;
    return id.empty() ? none : r.cb.file(asset(id, "equipment/", ".json"));
}

static const Json* layers(const Json& info, const std::string& type) {
    const auto* sets = info.find("layers");
    const auto* group = sets ? sets->find(type) : nullptr;
    return group && group->is(Json::Type::Array) && !group->items().empty() ? group : nullptr;
}

static Mat4 armorGlint(const Render& r) {
    if (r.v.drawer) return r.v.drawer->glint(.16f);
    const auto stamp = r.v.data.find("glintMillis");
    const double now = stamp == r.v.data.end() ? double(r.age)*50 : stamp->second.number();
    const auto t = std::int64_t(now*r.v.f("glintSpeed", 0.5f)*8);
    EntityPose p;
    p.translate(-float(t%110000)/110000, float(t%30000)/30000, 0).rotateZ(kPi/18).scale(0.16f, 0.16f, 0.16f);
    return p.pose;
}

static void trimLayer(const Render& r, const EntityModel& model, const EntityPose& p, const std::string& type, const Json& info, const Nbt& trim, bool foil, int order) {
    const auto* mat = trim.find("material");
    const auto* pat = trim.find("pattern");
    if (!mat || !pat) return;
    auto resolve = [&](std::string_view key, const Nbt& ref) -> const Nbt& {
        const auto it = r.v.data.find(key);
        if (it != r.v.data.end() && ref.type == Nbt::String)
            if (const auto* value = it->second.find(ref.text)) return *value;
        return ref;
    };
    const auto& pattern = resolve("trimPatterns", *pat);
    std::string texture = pattern.string("asset_id", pat->text), palette = resolve("trimMaterials", *mat).string("palette_id", asset(mat->text, "trim/"));
    if (const auto* overrides = info.find("trim_overrides")) {
        for (const auto& rule : overrides->items()) {
            const auto& test = rule.at("when");
            if (fullId(test.string("material", mat->text)) != fullId(mat->text) || fullId(test.string("pattern", pat->text)) != fullId(pat->text)) continue;
            texture = rule.string("texture", texture);
            palette = rule.string("palette", "");
            break;
        }
    }
    const auto base = asset(texture, "trims/entity/" + type + "/");
    texture = asset(base, "textures/", ".png");
    Float4 uv{0, 0, 1, 1};
    if (!palette.empty() && r.cb.paletted) {
        const auto slot = r.cb.paletted(fullId(base), fullId(palette));
        texture = slot.first;
        uv = slot.second;
    }
    const PipelineName pipeline = pattern.i32("decal") ? "armor_decal_cutout_no_cull" : "armor_cutout_no_cull";
    if (r.direct()) {
        r.draw(model, p, texture, pipeline, r.v.light, kNoOverlay, 0xffffffff, nullptr, {}, order, true, &uv);
        if (foil) r.draw(model, p, "textures/misc/enchanted_glint_armor.png", "glint", r.v.light, kNoOverlay, 0xffffffff, nullptr, armorGlint(r), order + 1, false);
        return;
    }
    Bytes bytes;
    model.render(bytes, p, r.v.light);
    Bytes glint;
    // 장식 무늬만 아틀라스 좌표로 바꾸고 광택은 원래 UV를 쓴다.
    for (std::size_t i = 0; i < bytes.size(); i += 36) {
        if (foil) {
            glint.insert(glint.end(), &bytes[i], &bytes[i+12]);
            glint.insert(glint.end(), &bytes[i+16], &bytes[i+24]);
        }
        float st[2];
        std::memcpy(st, &bytes[i+16], sizeof st);
        st[0] = mth::lerp(st[0], uv[0], uv[2]);
        st[1] = mth::lerp(st[1], uv[1], uv[3]);
        std::memcpy(&bytes[i+16], st, sizeof st);
    }
    RenderType rt;
    rt.pipeline = pipeline;
    const float distance = distanceSqOf(p.pose);
    r.submitOutlined(Features::Solid, Features::Model, rt, texture, std::move(bytes), distance, order);
    if (foil) {
        rt.pipeline = "glint";
        rt.pulled = true;
        rt.vertexSize = 20;
        rt.textureMatrix = armorGlint(r);
        texture = "textures/misc/enchanted_glint_armor.png";
        r.submit(Features::Solid, Features::Model, rt, texture, std::move(glint), distance, order + 1);
    }
}

static bool capeShown(const EntityView& v) {  // 끄면 겉날개도 망토의 무늬를 쓰지 않는다
    return v.cape && v.i("showCape", v.i("DATA_PLAYER_MODE_CUSTOMISATION", 127) & 1) && !(v.look && v.look->has(EntityLook::NoCape));
}

// 다음에 쓸 번호를 돌려준다.
static int drawEquipment(const Render& r, const EntityModel& model, const EntityPose& p, const ItemStack& stack, const Json& info, const std::string& type, int order) try {
    const auto* set = layers(info, type);
    if (!set) return order;
    const auto& v = r.v;
    const auto* dye = stack.component("minecraft:dyed_color");
    const auto* enchant = stack.component("minecraft:enchantments");
    const auto* overrideGlint = stack.component("minecraft:enchantment_glint_override");
    const auto* trim = type == "humanoid_baby" ? nullptr : stack.component("minecraft:trim");
    const bool foil = overrideGlint ? overrideGlint->i32() != 0 : (enchant && !enchant->fields.empty());
    const bool thin = v.look && v.look->opacity < 1;  // 따로 얹는 광택은 비치는 갑옷에 그려지지 않는다. 그때는 무늬가 있어도 갑옷이 반짝인다
    bool glint = foil && (!trim || thin);
    for (const auto& layer : set->items()) {
        std::uint32_t color = 0xffffffff;
        if (const auto* dyeable = layer.find("dyeable")) {
            if (!dye && !dyeable->find("color_when_undyed")) continue;
            color = 0xff000000 | std::uint32_t(dye ? dye->i32() : dyeable->integer("color_when_undyed", 0));
        }
        std::string texture = asset(layer.at("texture").string(), "textures/entity/equipment/" + type + "/", ".png");
        const gpu::Texture* handle = nullptr;
        if (type == "wings" && avatar(v) && layer.boolean("use_player_texture", false)) {
            if (v.elytra) texture = "elytra", handle = v.elytra;
            else if (capeShown(v)) texture = "cape", handle = v.cape;
        }
        // 염색 조건으로 건너뛴 층은 번호를 쓰지 않는다.
        r.draw(model, p, texture, glint ? "armor_cutout_no_cull_glint" : "armor_cutout_no_cull", v.light, kNoOverlay, color, handle, glint ? armorGlint(r) : Mat4{}, order++);
        glint = false;
    }
    if (!trim) return order;
    trimLayer(r, model, p, type, info, *trim, foil && !thin, order);
    return order + (foil ? 2 : 1);
} catch (const JsonError&) {
    return order;  // 잘못된 팩 하나가 다른 장비까지 가리지 않도록 한다.
}

int equipmentLayers(const Render& r, const EntityModel& model, const ItemStack& stack, const std::string& equipmentType, int order) {
    const auto* eq = stack.component("minecraft:equippable");
    return eq && !stack.empty() ? drawEquipment(r, model, r.pose, stack, equipment(r, eq->string("asset_id")), equipmentType, order) : order;
}

}  // namespace entity

void Dressing::start(const EntityView& v) {
    draws.clear();
    chest = nullptr, ready = false, usable = true, body = nullptr;
    posed.layer = nullptr, plate = -1;
    data = v.data.revision, looks = v.looks, skin = v.skin, cape = v.cape, elytra = v.elytra, slim = v.slim, baby = v.baby, invisible = v.invisible;
}

void Dressing::add(const EntityModels& models, const EntityModel& model, const RenderType& type, Features::Phase phase, int order, int overlay, std::uint32_t color, bool outlined, const Float4* uv) {
    const auto& nodes = model.layer->nodes;
    const auto& limbs = model.layer->limbs;
    Draw d{type, phase, order, overlay, color, outlined, {}};
    usable = usable && model.parts[0].sameAs(body->parts[0]);
    for (std::size_t i = 0; i < nodes.size() && usable;) {
        if (!model.parts[i].visible) {
            i = std::size_t(nodes[i].end);
            continue;
        }
        if (!model.parts[i].skipDraw && !nodes[i].mesh.faces.empty()) {
            int at = int(i), hung = at == 0 ? 0 : -1;
            while (hung < 0 && usable) {  // 위로 올라가며 매달린 팔다리를 찾는다
                const int limb = int(std::find(limbs, limbs + 6, at) - limbs);
                if (limb < 6) {
                    hung = body->layer->limbs[limb];
                    usable = hung > 0 && nodes[std::size_t(at)].parent == 0 && body->layer->nodes[std::size_t(hung)].parent == 0 && model.parts[std::size_t(at)].sameAs(body->parts[std::size_t(hung)]);
                } else {
                    usable = model.parts[std::size_t(at)].still();
                    at = nodes[std::size_t(at)].parent;
                    if (at == 0) hung = 0;
                }
            }
            if (usable) d.parts.emplace_back(uv ? &models.inAtlas(nodes[i].mesh, *uv) : &nodes[i].mesh, hung);
        }
        i++;
    }
    if (!d.parts.empty()) draws.push_back(std::move(d));
}

namespace entity {

static void replay(const Render& r, Dressing& d, const EntityModel& body) {
    if (d.draws.empty()) return;
    const ModelPlacement& at = r.placed(body);
    const float distance = distanceSqOf(r.pose.pose);
    const std::uint32_t edge = r.outlineColor();
    std::optional<Mat4> shine;
    auto put = [&](Features::Phase phase, int order, const RenderType& type, const Dressing::Draw& d, std::uint32_t color) {
        auto& list = r.features->submit(phase, Features::Model, distance, order).meshes(type);
        for (const auto& [mesh, node] : d.parts) {
            const ModelPlacement::Spot& s = at[node];
            MeshInstance& m = list.emplace_back();
            m.mesh = mesh, m.pose = s.pose.pose, m.light = r.v.light, m.overlay = d.overlay, m.tints[0] = color;
            std::copy_n(s.normals, 6, m.normals);
        }
    };
    static const PipelineName kGlint = "glint";
    for (Dressing::Draw& x : d.draws) {
        if (x.type.glint || x.type.pipeline == kGlint) x.type.textureMatrix = shine ? *shine : shine.emplace(armorGlint(r));
        put(x.phase, x.order, x.type, x, x.color);
        if (edge && x.outlined) put(Features::Outline, x.order, outlineOf(x.type), x, edge);
    }
}

static void armor(const Render& r, const EntityModel& body, const std::string& layer, const Json& chest) {
    struct Slot { const char* name; const char* suffix; };
    static constexpr Slot slots[] = {{"chest", "#chestplate"}, {"legs", "#leggings"}, {"feet", "#boots"}, {"head", "#helmet"}};
    const auto& v = r.v;
    const bool stand = v.type == "armor_stand";
    Dressing* d = r.direct() ? v.worn.is.get() : nullptr;
    if (d && d->ready) return replay(r, *d, body);
    if (d && d->usable) d->body = &body, r.recording = d;
    for (const auto& slot : slots) {
        const auto& stack = v.item(slot.name);
        const auto id = equipmentId(stack, slot.name);
        if (id.empty() || !r.models.has(layer + slot.suffix)) continue;
        const std::string type = v.baby && !stand ? "humanoid_baby" : (*slot.name == 'l' ? "humanoid_leggings" : "humanoid");
        auto model = r.models.bake(layer + slot.suffix);
        setupHumanoid(model, r);
        if (stand) standParts(model, r, false);
        if (avatar(v)) avatarParts(model, v);
        if (*slot.name == 'c') drawEquipment(r, model, r.pose, stack, chest, type, 1);
        else drawEquipment(r, model, r.pose, stack, equipment(r, id), type, 1);
    }
    if (r.recording) d->ready = d->usable, r.recording = nullptr;
}

static void wings(const Render& r, const Json& chest) {
    if (!layers(chest, "wings")) return;
    const auto& v = r.v;
    const bool small = v.baby || smallStand(v);
    auto model = r.models.bake(small ? "elytra_baby" : "elytra");
    auto& left = model["left_wing"];
    auto& right = model["right_wing"];
    left.y = right.y = v.crouching ? 3.0f : 0.0f;
    left.xRot = right.xRot = v.f("elytraRotX", mth::lerp(v.partialTick, v.prevWing[0], v.wing[0]));
    left.yRot = v.f("elytraRotY", mth::lerp(v.partialTick, v.prevWing[1], v.wing[1]));
    left.zRot = v.f("elytraRotZ", mth::lerp(v.partialTick, v.prevWing[2], v.wing[2]));
    right.yRot = -left.yRot;
    right.zRot = -left.zRot;
    auto p = r.pose;
    p.translate(0, 0, 0.125f);
    drawEquipment(r, model, p, v.item("chest"), chest, "wings", 0);
}

static void stuck(const EntityModel& m, const Render& r, bool stinger) {
    const int count = r.v.i(stinger ? "stingerCount" : "arrowCount", r.v.i(stinger ? "DATA_STINGER_COUNT_ID" : "DATA_ARROW_COUNT_ID"));
    if (count <= 0 || (r.v.look && r.v.look->has(EntityLook::NoArrows))) return;
    auto model = r.models.bake(stinger ? "bee_stinger" : "arrow");
    static const std::string textures[] = {"textures/entity/projectiles/arrow.png", "textures/entity/bee/bee_stinger.png"};
    const auto& texture = textures[int(stinger)];
    std::uint64_t seed = std::uint64_t(r.v.id) ^ 25214903917ull;
    auto bits = [&](int n) {
        seed = (seed*25214903917ull + 11) & ((1ull << 48)-1);
        return std::uint32_t(seed >> (48-n));
    };
    auto next = [&](std::uint32_t n) {
        if (!(n & (n-1))) return std::uint32_t(std::uint64_t(n)*bits(31) >> 31);
        std::uint32_t b;
        do b = bits(31); while (b - b%n + n - 1 >= 0x80000000u);
        return b%n;
    };
    static constexpr const char* names[] = {"head", "body", "left_arm", "right_arm", "left_leg", "right_leg"};
    for (int k = 0; k < count; ++k) {
        auto p = r.pose;
        const int index = m.layer->index.at(names[next(6)]);
        const auto& cubes = m.layer->nodes[index].cubes;
        const auto& c = cubes[next(std::uint32_t(cubes.size()))];
        m.parts[index].apply(p);
        Float3 d{}, point{};
        for (auto& x : d) x = float(bits(24))/16777216;
        if (stinger) {
            float& f = d[next(3)];
            f = f > 0.5f ? 1.0f : 0.5f;
        }
        for (int j = 0; j < 3; ++j) {
            point[j] = mth::lerp(d[j], c.min[j], c.max[j])/16;
            d[j] = -(d[j]*2-1);
        }
        const float len = std::sqrt(d[0]*d[0]+d[2]*d[2]);
        // 자바가 컴파일 때 float로 미리 계산하는 도 변환 계수.
        constexpr float toDegrees = 180.0f/kPi;
        const float yaw = float(std::atan2(double(d[0]), double(d[2]))*toDegrees);
        const float pitch = float(std::atan2(double(d[1]), double(len))*toDegrees);
        p.translate(point[0], point[1], point[2]).rotateY((yaw-90)*kDegToRad).rotateZ(pitch*kDegToRad);
        r.draw(model, p, texture, "entity_cutout_cull", r.v.light);
    }
}

static void cape(const Render& r, const Json& plate, const Json& wing) {
    const auto& v = r.v;
    if (v.invisible || !capeShown(v) || layers(wing, "wings")) return;
    auto p = r.pose;
    if (layers(plate, "humanoid")) p.translate(0, -0.053125f, 0.06875f);
    const float t = v.partialTick;
    auto delta = [&](int j) {
        return mth::lerp(double(t), v.prevCloak[j], v.cloak[j]) - mth::lerp(double(t), v.prevPos[j], v.pos[j]);
    };
    const float yaw = mth::rotLerp(t, v.prevBodyYaw, v.bodyYaw)*kDegToRad;
    const double sx = mth::sin(yaw), sz = -mth::cos(yaw);
    const float bob = mth::sin(mth::lerp(t, v.prevWalkDist, v.walkDist)*6)*32*mth::lerp(t, v.prevBob, v.bob);
    const float flap = v.f("capeFlap", std::clamp(float(delta(1))*10, -6.0f, 32.0f) + bob);
    const float lean = v.f("capeLean", std::clamp(float(delta(0)*sx+delta(2)*sz)*100*(1-flightScale(v)), 0.0f, 150.0f));
    const float side = v.f("capeLean2", std::clamp(float(delta(0)*sz-delta(2)*sx)*100, -20.0f, 20.0f))/2;
    auto model = r.models.bake("player#cape");
    setupHumanoid(model, r);
    auto& cloth = model["cape"];
    // rotateBy는 각도를 더하지 않고 합성한 행렬에서 다시 각도를 얻는다.
    EntityPose transform;
    transform.rotateY(cloth.yRot);
    auto axis = [](int i, float angle) {
        const float s = float(std::sin(double(angle*0.5f))), c = std::copysign(std::sqrt(1-s*s), float(std::cos(double(angle*0.5f))));
        return Quat{i == 0 ? s : 0, i == 1 ? s : 0, i == 2 ? s : 0, c};
    };
    transform.rotate(axis(1, -kPi) * axis(0, (6+lean/2+flap)*kDegToRad) * axis(2, side*kDegToRad) * axis(1, (180-side)*kDegToRad));
    const auto* a = transform.pose.m;
    cloth.xRot = float(std::atan2(double(a[6]), double(a[10])));
    cloth.yRot = float(std::atan2(double(-a[2]), double(std::sqrt(a[6]*a[6]+a[10]*a[10]))));
    cloth.zRot = float(std::atan2(double(a[1]), double(a[0])));
    r.draw(model, p, "cape", "entity_solid", v.light, kNoOverlay, 0xffffffff, v.cape);
}

static void shoulders(const Render& r) {
    static const std::string textures[] = {"textures/entity/parrot/parrot_red_blue.png", "textures/entity/parrot/parrot_blue.png",
        "textures/entity/parrot/parrot_green.png", "textures/entity/parrot/parrot_yellow_blue.png", "textures/entity/parrot/parrot_grey.png"};
    for (bool left : {true, false}) {
        const int id = r.v.i(left ? "DATA_SHOULDER_PARROT_LEFT" : "DATA_SHOULDER_PARROT_RIGHT", -1);
        if (id < 0 || id >= 5) continue;
        auto model = r.models.bake("parrot");
        model["head"].xRot = r.xRot*kDegToRad;
        model["head"].yRot = r.yRot*kDegToRad;
        model["tail"].xRot += mth::cos(r.walkPos*0.6662f)*0.3f*r.walkSpeed;
        model["left_wing"].zRot = -0.0873f;
        model["right_wing"].zRot = 0.0873f;
        auto p = r.pose;
        p.translate(left ? 0.4f : -0.4f, r.v.crouching ? -1.3f : -1.5f, 0);
        r.draw(model, p, textures[id], "entity_cutout", r.v.light);
    }
}

void humanoidLayers(const EntityModel& m, const Render& r, const std::string& armorLayer) {
    const auto& v = r.v;
    const bool dressed = !v.equipment.empty();
    if (!dressed && !avatar(v)) return;
    Dressing* d = r.direct() && dressed ? &dressing(r) : nullptr;
    const Json* known = d ? d->chest : nullptr;
    if (!known) known = &equipment(r, equipmentId(v.item("chest"), "chest"));
    if (d) d->chest = known;
    const auto kept = [&](EntityLook::Field without) -> const Json& { return v.look && v.look->has(without) ? equipment(r, {}) : *known; };
    const Json &plate = kept(EntityLook::NoArmor), &wing = kept(EntityLook::NoElytra);  // 가슴에 찬 것 하나가 갑옷이면서 겉날개일 수도 있다
    if (avatar(v)) {
        if (dressed) {
            armor(r, m, armorLayer, plate);
            heldItems(m, r);
        }
        stuck(m, r, false);
        if (!v.invisible && v.i("showExtraEars", v.type == "player" && v.name == "deadmau5")) {
            auto ears = r.models.bake("player#ears");
            setupHumanoid(ears, r);
            r.draw(ears, r.pose, "skin", "entity_solid", v.light, r.overlay, 0xffffffff, v.skin);
        }
        cape(r, plate, wing);
        if (dressed) {
            customHead(m, r);
            wings(r, wing);
        }
        if (v.type == "player") shoulders(r);
        if (v.spin) {
            auto spin = r.models.bake("spin_attack");
            spin["box0"].yRot = mth::wrapDegrees(r.age*-50)*kDegToRad;
            spin["box1"].yRot = mth::wrapDegrees(r.age*-55)*kDegToRad;
            static const std::string texture = "textures/entity/trident/trident_riptide.png";
            r.draw(spin, r.pose, texture, "entity_cutout", v.light);
        }
        stuck(m, r, true);
    } else if (v.type == "armor_stand") {
        armor(r, m, armorLayer, plate);
        heldItems(m, r);
        wings(r, wing);
        customHead(m, r);
    } else {
        if (v.type != "giant") {
            customHead(m, r);
            wings(r, wing);
        }
        heldItems(m, r);
        armor(r, m, armorLayer, plate);
    }
}
}  // namespace entity
}  // namespace mc
