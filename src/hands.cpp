#include "hands.h"
#include "item_codec.h"
#include "scene_look.h"
#include "world.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace mc {
namespace {
using Hands = FirstPersonHands;
using Hand = Hands::Hand;
using Display = ItemDisplayContext;

bool matches(const ItemStack& a, const ItemStack& b) {
    if (a.empty() || b.empty()) return a.empty() && b.empty();
    if (a.item != b.item || a.count != b.count || a.components.size() != b.components.size()) return false;
    for (const auto& [key, value] : a.components) {
        const auto* other = b.component(key);
        if (!other || (key != "minecraft:damage" && snbt(value) != snbt(*other))) return false;
    }
    return true;
}

bool charged(const ItemStack& item) {
    const auto* projectiles = item.component("minecraft:charged_projectiles");
    return item.item == "minecraft:crossbow" && projectiles && !projectiles->list.empty();
}

struct Usage { std::string animation; int ticks; };
Usage usage(const ItemStack& item) {
    const auto& id = item.item;
    if (id == "minecraft:bow" || id == "minecraft:crossbow" || id == "minecraft:trident") return {id.substr(10), 72000};
    if (id == "minecraft:brush") return {"brush", 200};
    if (id == "minecraft:spyglass") return {"spyglass", 1200};
    if (id == "minecraft:bundle" || (id.size() >= 7 && id.compare(id.size() - 7, 7, "_bundle") == 0)) return {"bundle", 200};
    if (id == "minecraft:goat_horn") return {"toot_horn", 0};
    if (const auto* c = item.component("minecraft:consumable"))
        return {c->string("animation", "eat"), mth::floor(float(c->number("consume_seconds", 1.6)) * 20)};
    if (item.component("minecraft:blocks_attacks")) return {"block", 72000};
    if (item.component("minecraft:kinetic_weapon")) return {"spear", 72000};
    return {"none", 0};
}

}  // namespace

void FirstPersonHands::tick(const Input& in) {
    if (in.controlled) {
        oldXBob = xBob;
        oldYBob = yBob;
        xBob += (in.pitch - xBob) * .5f;
        yBob += (in.yaw - yBob) * .5f;
    }
    spinSpeed = in.portal > 0 || in.nausea > 0 ? (in.portal * 20 + in.nausea * 7) / (in.portal + in.nausea) : 0;
    spinTime += spinSpeed;
    attack.previous = attack.value;
    if (attack.hand != Neither) {
        if (attack.duration > 0) attack.value = std::min(float(attack.ticks) / float(attack.duration), 1.f);
        if (attack.ticks++ > attack.duration) attack.hand = Neither;
    }
    if (attack.hand == Neither) attack.value = 0;

    for (Hand h : {Main, Off}) {
        const auto& next = in.items[h];
        auto& s = slots[h];
        const auto& props = in.models ? in.models->properties(next) : in.properties[h];
        s.previous = s.height;
        // 활 선택은 실제 손을, 자세는 아직 화면에 남은 스택을 본다.
        s.ranged = !next.empty() && (next.item == "minecraft:bow" || next.item == "minecraft:crossbow");
        s.loaded = s.ranged && charged(next);
        s.spyglass = !next.empty() && next.item == "minecraft:spyglass";
        s.current = (s.identity && s.identity == in.identity[h]) || !props.handAnimationOnSwap || matches(s.visible, next);
        const float target = !s.current ? 0 : h == Main ? in.swapScale * in.swapScale * in.swapScale : 1;
        if (in.busy) s.height = std::clamp(s.height - .4f, 0.f, 1.f);
        else s.height += std::clamp(target - s.height, -.4f, .4f);
        if (s.current || s.height < .1f) {
            s.visible = next;
            s.identity = in.identity[h];
            s.scale = props.swapAnimationScale;
            s.current = true;
        } else if (in.models) s.scale = in.models->properties(s.visible).swapAnimationScale;
    }
}

void FirstPersonHands::itemUsed(Hand hand) {
    if (hand != Neither) slots[hand].height = 0;
}

bool FirstPersonHands::startSwing(Hand hand, Swing type, int duration) {
    if (hand == Neither || (attack.hand != Neither && attack.ticks > 0 && attack.ticks <= attack.duration / 2)) return false;
    if (attack.hand != hand || attack.type != type || attack.duration != duration) attack = {hand, type, 0, duration};
    attack.ticks = 0;
    return true;
}

float FirstPersonHands::swingAnimation(float partial) const {
    return mth::lerp(partial,attack.previous,attack.value < attack.previous ? attack.value+1 : attack.value);
}

std::array<bool, 2> FirstPersonHands::selection(Hand use) const {
    if (use != Neither && slots[use].ranged) return {use == Main, use == Off};
    return {true, !(use == Neither ? slots[Main].loaded : use == Main && slots[Off].loaded)};
}

int FirstPersonHands::packedLight(const World& world, const Double3& eye, bool burning) {
    const int x = mth::floor(eye[0]), y = mth::floor(eye[1]), z = mth::floor(eye[2]);
    return (burning ? 15 : world.blockLight(x,y,z)) << 4 | world.skyLight(x,y,z) << 20;
}

namespace {
bool identity(const Mat4& m) {
    const Mat4 unit;
    return std::memcmp(m.m, unit.m, sizeof(m.m)) == 0;
}
}  // namespace

void FirstPersonView::bobHurt(EntityPose& p, float tilt) const {
    if (!living) return;
    if (dead) {
        const float angleZ = (40 - 8000 / (std::min(deathTime, 20.f) + 200)) * kDegToRad;
        if (identity(p.pose)) p.pose = p.normal = JomlMatrix::rotation(2,angleZ).mat4();
        else p.rotateZ(angleZ);
    }
    if (hurtTime < 0) return;
    const float t = hurtTime / hurtDuration;
    const float amount = float(-mth::sin(t*t*t*t*kPi) * 14.0 * tilt);
    if (!dead && identity(p.pose)) p.pose = p.normal = JomlMatrix::rotation(1,-hurtDir*kDegToRad).mat4();
    else p.rotateY(-hurtDir * kDegToRad);
    p.rotateZ(amount*kDegToRad).rotateY(hurtDir*kDegToRad);
}

void FirstPersonView::bobView(EntityPose& p) const {
    if (!player) return;
    const float a = walk*kPi, x = mth::sin(a)*bob;
    const float y = -std::abs(mth::cos(a)*bob);
    // 단위 행렬에서는 JOML이 첫 이동과 회전을 직접 기록해 음의 0도 보존한다.
    if (identity(p.pose)) {
        p.pose = p.normal = JomlMatrix::rotation(2,x*3*kDegToRad).mat4();
        p.pose.m[12] = x*.5f;
        p.pose.m[13] = y;
    } else p.translate(x*.5f, y, 0).rotateZ(x*3*kDegToRad);
    p.rotateX(std::abs(mth::cos(a-.2f)*bob)*5*kDegToRad);
}

namespace {
void skewRotation(Mat4& m, float angle) {
    const float axis = std::sqrt(2.f) / 2, s = joml::sin(angle), c = joml::cosFromSin(s, angle);
    const float b = axis*s, d = axis*axis*(1-c);
    for (int r = 0; r < 4; ++r) {
        const float x = m.m[r], y = m.m[r+4], z = m.m[r+8];
        m.m[r] = x*c + y*b - z*b;
        m.m[r+4] = x*-b + y*(d+c) + z*d;
        m.m[r+8] = x*b + y*d + z*(d+c);
    }
}
}  // namespace

Mat4 FirstPersonView::levelProjection(const Mat4& base, const Options& o) const {
    EntityPose p;
    bobHurt(p, o.damageTiltStrength);
    if (o.bobView) bobView(p);
    // JOML은 원근 투영과 아핀 행렬의 곱에서 0인 항을 생략한다. 음의 0도 남긴다.
    Mat4 m = base;
    if ((living && (dead || hurtTime >= 0)) || (o.bobView && player)) {
        for (int i = 0; i < 16; i += 4) {
            m.m[i] = base.m[0]*p.pose.m[i];
            m.m[i+1] = base.m[5]*p.pose.m[i+1];
            m.m[i+2] = base.m[10]*p.pose.m[i+2];
            m.m[i+3] = base.m[11]*p.pose.m[i+2];
        }
        m.m[14] += base.m[14];
    }
    const float strength = std::max(portal, nausea) * (o.screenEffectScale * o.screenEffectScale);
    if (strength > 0) {
        const float skew = 5 / (strength * strength + 5) - strength * .04f;
        skewRotation(m, angle * kDegToRad);
        m.scale(1 / (skew * skew), 1, 1);
        skewRotation(m, -angle * kDegToRad);
    }
    return m;
}

float FirstPersonView::modifiedFov(float fov, const Options& o) const {
    if constexpr (MC >= 260401) fov = std::min(fov, 135.f);  // Camera.MAX_FOV
    const float deathZoom = (1 - 500 / (std::min(deathTime, 20.f) + 500)) * 2 + 1;
    if (living && dead) fov /= MC >= 260400 ? mth::lerp(o.fovEffectScale, 1.f, deathZoom) : deathZoom;
    if (fluid) fov *= mth::lerp(o.fovEffectScale, 1.f, .85714287f);
    return fov;
}

Mat4 FirstPersonView::hudProjection(float aspect, const Options& o) const {
    return Mat4::perspective(modifiedFov(70, o), aspect, .05f, depthFar);
}

EntityPose FirstPersonView::handPose(const Mat4& view, const Options& o) const {
    // 카메라 회전의 역행렬을 정점에 먼저 곱해야 조명과 셰이더 입력이 맞는다.
    EntityPose p;
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c)
        p.pose.m[r*4+c] = p.normal.m[r*4+c] = view.m[c*4+r];
    bobHurt(p, o.damageTiltStrength);
    if (o.bobView) bobView(p);
    return p;
}

namespace {
float progress(float t, float a, float b) { return std::clamp((t-a)/(b-a), 0.f, 1.f); }
float cube(float x) { return x*x*x; }
float sineEase(float t) { return -(mth::cos(kPi*t)-1)/2; }
float elastic(float x) {
    if (x == 0 || x == 1) return x;
    // 바닐라는 이 상수를 먼저 float로 반올림한다.
    constexpr float period = kPi * 4 / 9;
    const double s = std::sin((20.0*x - 11.125) * period);
    return x < .5f ? float(-std::pow(2.0, 20.0*x-10)*s/2) : float(std::pow(2.0, -20.0*x+10)*s/2+1);
}

// SpearAnimations.firstPersonAttack. 지도를 든 손은 26.4 부터 shift 만큼 옮긴 축으로 찌르고, 두 손으로 든 지도는 돌지 않는다.
// wide: 휘두르는 폭 (ViewTweaks::Grip::swing). 1 을 곱하는 것은 비트까지 그대로다
void stab(EntityPose& p, float side, float attack, float wide, [[maybe_unused]] double shift = 0, [[maybe_unused]] bool turn = true) {
    const float start = sineEase(progress(attack, 0, .05f)), t = progress(attack, .05f, .2f)-1;
    const float mid = 1 + 2.70158f*cube(t) + 1.70158f*(t*t), x = progress(attack, .4f, 1);
    const float end = x == 0 || x == 1 ? x : x < .5f ? float(std::pow(2.0, 20.0*x-10)/2) : float((2-std::pow(2.0, -20.0*x+10))/2);
    const float reach = (start-mid)*wide, tip = (start-end)*wide, back = (end-mid)*wide;
#if MC >= 260400
    p.translate(side*.1f*reach, float(-.075f*tip + shift), .65f*reach);
    if (turn) p.rotateX(-70*tip*kDegToRad);
    p.translate(0, float(-shift), -.25f*back);
#else
    p.translate(side*.1f*reach, -.075f*tip, .65f*reach).rotateX(-70*tip*kDegToRad).translate(0,0,-.25f*back);
#endif
}

void spear(EntityPose& p, float side, float time, float feedback, const Nbt& weapon) {
    const float delay = float(weapon.i32("delay_ticks"));
    auto finish = [&](const char* key) {
        const auto* c = weapon.find(key);
        return delay + (c ? float(c->i32("max_duration_ticks")) : 0.f);
    };
    const float a = finish("dismount_conditions"), b = finish("knockback_conditions"), c = finish("damage_conditions");
    const float r = progress(time, 0, delay), start = progress(r,0,.5f), mid = progress(r,.5f,.8f), end = progress(r,.8f,1);
    const float sway = progress(time,a-20,a), lower = 1 - cube(1 - elastic(progress(time-20,b-40,b))), back = progress(time,c-5,c);
    const float intensity = 2*std::sqrt(1-(sway-1)*(sway-1)) - 2*(1-std::sqrt(1-back*back));
    const float slow = mth::sin(time*19*kDegToRad)*intensity, fast = mth::sin(time*30*kDegToRad)*intensity;
    p.translate(side*(r*.15f + end*-.05f + sway*-.1f + slow*.005f), r*-.075f + mid*.075f + fast*.01f, float(start*.05 + end*-.05 + slow*.005f));
    const float d = r*2-2;
    const float raise = r < .5f ? 4*r*r*(7.189819f*r-2.5949094f)/2 : (d*d*(3.5949094f*d+2.5949094f)+2)/2;
    const float x = -65*raise - 35*lower + 100*back + -.5f*fast;
    const float y = side*(-90*progress(r,.5f,.55f) + 90*sway + 2*slow);
    // rotateAround는 축 회전과 달리 쿼터니언을 거친다.
    p.translate(0,.1f,0).rotate(Quat::axis(1,0,0,x*kDegToRad)).translate(0,-.1f,0);
    p.translate(side*.15f,0,0).rotate(Quat::axis(0,1,0,-y*kDegToRad)).translate(side*-.15f,0,0);
    const float f = 1 - progress(feedback,1,3), hit = .4f*(1 - (f*f)*(f*f) - sineEase(progress(feedback,3,10)));
    p.translate(0,-hit,0);
}

void whack(EntityPose& p, float side, float attack, float wide) {
    const float a = std::sqrt(attack)*kPi, s = mth::sin(a)*wide;
    p.translate(side*(-.4f*s), .2f*mth::sin(a*2)*wide, -.2f*mth::sin(attack*kPi)*wide);
    p.rotateY(side*(45 + mth::sin(attack*attack*kPi)*-20*wide)*kDegToRad).rotateZ(side*s*-20*kDegToRad)
        .rotateX(s*-80*kDegToRad).rotateY(side*-45*kDegToRad);
}

void pull(EntityPose& p, float side, float time, bool crossbow, bool trident, int charge) {
    const float y = crossbow ? 65.3f : 35.3f;
    if (trident) p.translate(side*-.5f,.7f,.1f).rotateX(-55*kDegToRad);
    else if (crossbow) p.translate(side*-.4785682f,-.094387f,.05731531f).rotateX(-11.935f*kDegToRad);
    else p.translate(side*-.2785682f,.18344387f,.15731531f).rotateX(-13.935f*kDegToRad);
    p.rotateY(side*y*kDegToRad).rotateZ(side*-9.785f*kDegToRad);
    float power = time / (crossbow ? float(charge) : trident ? 10.f : 20.f);
    if (!crossbow && !trident) power = (power*power + power*2)/3;
    power = std::min(power, 1.f);
    if (power > .1f) {
        const float shake = mth::sin((time-.1f)*1.3f)*(power-.1f);
        p.translate(shake*0, shake*.004f, shake*0);
    }
    const float zero = trident ? 0 : power*0;
    p.translate(zero,zero,power*(trident ? .2f : .04f)).scale(1,1,1+power*.2f).rotateY(side*-45*kDegToRad);
}

void consume(EntityPose& p, float side, float remaining, int duration) {
    const float fraction = remaining/float(duration);
    if (fraction < .8f) p.translate(0, std::abs(mth::cos(remaining/4*kPi)*.1f), 0);
    const float t = 1 - float(std::pow(double(fraction),27.0));
    p.translate(t*.6f*side, t*-.5f, t*0).rotateY(side*t*90*kDegToRad).rotateX(t*10*kDegToRad).rotateZ(side*t*30*kDegToRad);
}

void brush(EntityPose& p, float side, int remaining, float partial) {
    const float t = 1 - (std::fmod(float(remaining),10.f)-partial+1)/10;
    const float angle = (-15 + 75*mth::cos(t*2*kPi))*kDegToRad;
    if (side < 0) p.translate(.1f,.83f,.35f).rotateX(-80*kDegToRad).rotateY(-90*kDegToRad).rotateX(angle).translate(-.3f,.22f,.35f);
    else p.translate(-.25f,.22f,.35f).rotateX(-80*kDegToRad).rotateY(90*kDegToRad).rotateZ(0).rotateX(angle);
}

struct HandDraw {
    const Hands& hands;
    const Hands::Frame& f;
    const EntityModels& models;
    Features* out;
    const Hands::Callbacks& cb;
    bool sleeve;

    void emit(const EntityPose& p, RenderType type, const std::string& texture, Bytes bytes, bool model) const {
        if (!type.texture && cb.texture) type.texture = cb.texture(texture);
        const auto phase = model ? Features::TranslucentModels : Features::TranslucentCustom;
        const auto kind = model ? Features::Model : Features::Custom;
        if (cb.observe) cb.observe(phase, kind, type, texture, bytes, 0);
        if (out) out->submit(phase, kind, distanceSqOf(p.pose)).vertices(type) = std::move(bytes);
    }

    void arm(const EntityPose& p, float side) const {
        auto m = models.bake(f.slim ? "player_slim" : "player");
        for (auto& part : m.parts) part.visible = false;
        m.parts[0].visible = true;
        auto& a = m[side > 0 ? "right_arm" : "left_arm"];
        a.visible = true;
        a.zRot = .1f*side;
        m[side > 0 ? "right_sleeve" : "left_sleeve"].visible = sleeve;
        Bytes bytes;
        m.render(bytes, p, f.light);
        RenderType type;
        type.pipeline = "entity_translucent";
        type.texture = f.skin;
        type.sort = true;
        emit(p, type, "skin", std::move(bytes), true);
    }

    // 26.4 는 손마다 currentSwing 을 보고, 26.3 은 빈팔·지도·쇠뇌를 언제나 휘두르기로 그린다. (손의 아이템은 26.3 도 본다)
    Hands::Swing swinging(Hand h) const {
        return MC < 260400 ? Hands::Swing::Whack : hands.attack.hand == h ? hands.attack.type : Hands::Swing::None;
    }

    float wide(Hand h) const { return f.grips ? f.grips[h].swing : 1; }
    void grip(EntityPose& p, Hand h, float side) const {  // 휘두른 다음에 든 자리에서 돌린다. 휘두르는 쪽은 그대로다
        if (!f.grips || f.grips[h].still()) return;
        const auto& g = f.grips[h];
        p.rotateY(-side*g.turn[1]*kDegToRad).rotateX(g.turn[0]*kDegToRad).rotateZ(-side*g.turn[2]*kDegToRad).scale(g.scale,g.scale,g.scale);
    }

    void emptyArm(EntityPose p, Hand h, float side, float height, float attack) const {
        const auto swing = swinging(h);
        const float amount = swing == Hands::Swing::Whack ? attack : 0;
        const float w = wide(h), x = std::sqrt(amount)*kPi, s = mth::sin(x)*w;
        p.translate(side*(-.3f*s+.64000005f), .4f*mth::sin(x*2)*w-.6f+height*-.6f, -.4f*mth::sin(amount*kPi)*w-.71999997f)
            .rotateY(side*45*kDegToRad);
        if (swing == Hands::Swing::Whack) p.rotateY(side*s*70*kDegToRad).rotateZ(side*mth::sin(amount*amount*kPi)*w*-20*kDegToRad);
        if (swing == Hands::Swing::Stab) stab(p,side,attack,w);
        grip(p,h,side);
        p.translate(-side,3.6f,3.5f).rotateZ(side*120*kDegToRad).rotateX(200*kDegToRad).rotateY(side*-135*kDegToRad)
            .translate(side*5.6f,0,0);
        arm(p, side);
    }

    void mapQuad(const EntityPose& p, const std::string& texture, float start, float end, float z, Float4 uv = {0,0,1,1}) const {
        struct Vertex { Float3 position; float u, v; int light; std::uint32_t color; };
        static_assert(sizeof(Vertex) == 28);
        Bytes bytes(sizeof(Vertex)*4);
        for (int i = 0; i < 4; ++i) {
            const bool right = i == 1 || i == 2, bottom = i < 2;
            const Vertex v{p.point({right ? end : start, bottom ? end : start, z}), uv[right ? 2 : 0], uv[bottom ? 3 : 1], f.light, 0xffffffff};
            std::memcpy(bytes.data()+sizeof(v)*i, &v, sizeof(v));
        }
        RenderType type;
        type.pipeline = "text";
        type.vertexSize = sizeof(Vertex);
        emit(p, type, texture, std::move(bytes), false);
    }

    void map(EntityPose p, int id, Hand h, bool two, float side, float height, float attack) const {
        const float w = wide(h), a = std::sqrt(attack)*kPi, s = mth::sin(a)*w, t = mth::sin(attack*kPi)*w;
        // 두 손으로 들면 어느 손이 휘두르는지 가리지 않는다.
        const auto swing = two && hands.attack.hand == Hands::Off ? swinging(Hands::Off) : swinging(h);
        if (two) {
            const float tilt = -mth::cos(std::clamp(1 - f.xRot/45 + .1f,0.f,1.f)*kPi)*.5f + .5f;
            if (swing == Hands::Swing::Whack) p.translate(0,-(-.2f*t)/2,-.4f*s);
            if (swing == Hands::Swing::Stab) stab(p,1,attack,w,0,false);
            p.translate(0,.04f+height*-1.2f+tilt*-.5f,-.72f).rotateX(tilt*-85*kDegToRad);
            grip(p,h,side);
            if (!f.invisible) for (float sign : {1.f,-1.f}) {
                auto q = p;
                q.rotateY(90*kDegToRad).rotateY(92*kDegToRad).rotateX(45*kDegToRad).rotateZ(sign*-41*kDegToRad).translate(sign*.3f,-1.1f,.45f);
                arm(q, sign);
            }
            if (swing != Hands::Swing::None) p.rotateX(s*20*kDegToRad);
            p.scale(2,2,2);
        } else {
            p.translate(side*.125f,-.125f,0);
            if (!f.invisible) emptyArm(EntityPose(p).rotateZ(side*10*kDegToRad),h,side,height,attack);
            p.translate(side*.51f,-.08f+height*-1.2f,-.75f);
            if (swing == Hands::Swing::Whack) p.translate(side*(-.5f*s),.4f*mth::sin(a*2)*w-.3f*s,-.3f*t)
                .rotateX(s*-45*kDegToRad).rotateY(side*s*-30*kDegToRad);
            if (swing == Hands::Swing::Stab) stab(p,side,attack,w,-.3);
            grip(p,h,side);
        }
        p.rotateY(180*kDegToRad).rotateZ(180*kDegToRad).scale(.38f,.38f,.38f).translate(-.5f,-.5f,0).scale(1.f/128,1.f/128,1.f/128);
        const auto data = cb.map ? cb.map(id) : Hands::Map{};
        mapQuad(p, data.texture.empty() ? "textures/map/map_background.png" : "textures/map/map_background_checkerboard.png", -7,135,0);
        if (data.texture.empty()) return;
        mapQuad(p,data.texture,0,128,-.01f);
        int count = 0;
        for (const auto& marker : data.decorations) {
            const float x = float(marker.x)/2+64, y = float(marker.y)/2+64;
            auto icon = p;
            icon.translate(x,y,-.02f).rotateZ(float(marker.rotation*360)/16*kDegToRad).scale(4,4,3).translate(-.125f,.125f,0);
            const auto& uv = marker.uv;
            if (!marker.atlas.empty()) mapQuad(icon,marker.atlas,-1,1,float(count)*-.001f,{uv[0],uv[3],uv[2],uv[1]});
            if (cb.mapLabel && !marker.label.empty()) {
                const float k = marker.labelWidth > 0 ? std::min(25/marker.labelWidth, 6.f/9) : 6.f/9;
                auto label = p;
                label.translate(x-marker.labelWidth*k/2,y+4,-.025f).scale(k,k,-1).translate(0,0,.1f);
                cb.mapLabel(out,marker.label,label,f.light,1);
            }
            ++count;
        }
    }

    void draw(EntityPose p, Hand h, float attack) const {
        const auto& slot = hands.slots[h];
        const auto& item = slot.visible;
        const bool main = h == Hands::Main;
        const float side = main != f.leftHanded ? 1.f : -1.f;
        const float height = slot.scale*(1-mth::lerp(f.partialTick,slot.previous,slot.height))*(f.grips ? f.grips[h].dip : 1), w = wide(h);
        if (f.grips && !f.grips[h].still()) p.translate(side*f.grips[h].move[0],f.grips[h].move[1],f.grips[h].move[2]);
        if (item.empty()) {
            if (main && !f.invisible) emptyArm(p,h,side,height,attack);
            return;
        }
        if (const auto* id = item.component("minecraft:map_id")) {
            map(p,id->i32(),h,main && hands.slots[Hands::Off].visible.empty(),side,height,attack);
            return;
        }
        const bool usingItem = f.use == h && f.remaining > 0, crossbow = item.item == "minecraft:crossbow";
        const Usage use = usage(item);
        const int duration = f.duration[h] < 0 ? use.ticks : f.duration[h];
        const float remaining = float(f.remaining) - f.partialTick + 1, time = float(duration) - remaining;
        const auto& anim = use.animation;
        const bool eating = anim == "eat" || anim == "drink";
        auto base = [&] { p.translate(side*.56f,-.52f+height*-.6f,-.72f); };
        if (!usingItem || (!eating && anim != "spear")) base();
        if (crossbow) {
            const bool loaded = charged(item);
            if (usingItem && !loaded) pull(p,side,time,true,false,f.charge[h]);
            else {
                if (swinging(h) == Hands::Swing::Whack) whack(p,side,attack,w);
                if (swinging(h) == Hands::Swing::Stab) stab(p,side,attack,w);
                if (const float rest = attack < .001f ? 1 : 1-w; main && loaded && rest > 0) p.translate(side*-.641864f*rest,0,0).rotateY(side*10*rest*kDegToRad);  // 덜 휘두르면 그만큼 든 자세가 남는다
            }
        } else if (usingItem) {
            if (eating) {
                consume(p,side,remaining,duration);
                base();
            } else if (anim == "block" && item.item != "minecraft:shield") {
                p.translate(side*-.14142136f,.08f,.14142136f).rotateX(-102.25f*kDegToRad).rotateY(side*13.365f*kDegToRad).rotateZ(side*78.05f*kDegToRad);
            } else if (anim == "bow" || anim == "trident") pull(p,side,time,false,anim == "trident",0);
            else if (anim == "brush") brush(p,side,f.remaining,f.partialTick);
            else if (anim == "bundle") whack(p,side,attack,w);
            else if (anim == "spear") {
                p.translate(side*.56f,-.52f,-.72f);
                if (const auto* weapon = item.component("minecraft:kinetic_weapon")) spear(p,side,time,f.feedback,*weapon);
            }
        } else if (f.spin) {
            p.translate(side*-.4f,.8f,.3f).rotateY(side*65*kDegToRad).rotateZ(side*-85*kDegToRad);
        } else if (hands.attack.hand == h) {
            if (hands.attack.type == Hands::Swing::Whack) whack(p,side,attack,w);
            if (hands.attack.type == Hands::Swing::Stab) stab(p,side,attack,w);
        }
        grip(p,h,side);
        if (cb.item) cb.item(item, side > 0 ? ItemDisplayContext::FirstPersonRightHand : ItemDisplayContext::FirstPersonLeftHand, p, f.light, kNoOverlay);
    }
};
}  // namespace

void FirstPersonHands::submit(const Frame& f, const EntityModels& models, Features* out, const Callbacks& cb, EntityPose pose) const {
    if (f.scoping || (f.use != Neither && slots[f.use].spyglass)) return;
    const float t = f.partialTick;
    pose.rotateX((f.viewX - mth::lerp(t,oldXBob,xBob))*.1f*kDegToRad).rotateY((f.viewY - mth::lerp(t,oldYBob,yBob))*.1f*kDegToRad);
    const auto show = selection(f.use);
    const float value = swingAnimation(t);
    // 두 팔을 제출하면 마지막 팔의 소매 설정이 공유 모델에 남는다.
    const bool two = slots[Main].visible.component("minecraft:map_id") && slots[Off].visible.empty();
    const bool lastOff = show[Off] && slots[Off].visible.component("minecraft:map_id");
    const bool left = two || (lastOff != f.leftHanded);
    const HandDraw draw{*this,f,models,out,cb,left ? f.leftSleeve : f.rightSleeve};
    for (Hand h : {Main,Off}) if (show[h]) draw.draw(pose,h,(attack.hand == Neither ? Main : attack.hand) == h ? value : 0);
}


namespace {
EntityPose layerPose(EntityPose p, const ItemLayer& l, bool left) {
    JomlMatrix local;
    if (l.display && l.local) {
        const auto& t = *l.display;
        if (t.present) {
            const float side = left ? -1.f : 1.f;
            p.translate(side*t.translation[0],t.translation[1],t.translation[2]);
            p.rotate(t.turn(left));
            p.scale(t.scale[0],t.scale[1],t.scale[2]);
        }
        p.translate(-.5f,-.5f,-.5f);
        local = *l.local;
    } else {
        std::copy_n(l.transform.m,16,local.m);
        local.determineProperties();
    }
    if (local.properties & JomlMatrix::Identity) return p;
    JomlMatrix pose;
    std::copy_n(p.pose.m,16,pose.m);
    pose.properties = JomlMatrix::Affine;
    pose = pose * local;
    p.pose = pose.mat4();
    if (local.properties & JomlMatrix::Translation) return p;
    if (local.properties & JomlMatrix::Orthonormal) p.normal.mul(local.mat4());
    else {
        p.normal = pose.invertAffine().mat4();
        for (int i = 0; i < 3; ++i) for (int j = 0; j < i; ++j) std::swap(p.normal.m[4*i+j],p.normal.m[4*j+i]);
        p.trusted = false;
    }
    return p;
}

// 나침반의 반짝임은 첫 시점에서 행렬의 오른쪽 아래 값까지 줄인 뒤 역변환한다.
Mat4 decalInverse(Mat4 pose, bool fixed) {
    if (fixed) {
        JomlMatrix m;
        std::copy_n(pose.m,16,m.m);
        return m.invertAffine().mat4();
    }
    for (float& x : pose.m) x *= .75f;
    const float* m = pose.m;
    const float a = m[0]*m[5]-m[1]*m[4], b = m[0]*m[6]-m[2]*m[4], d = m[1]*m[6]-m[2]*m[5];
    const float g = m[8]*m[13]-m[9]*m[12], h = m[8]*m[14]-m[10]*m[12], j = m[9]*m[14]-m[10]*m[13];
    const float i = m[8]*m[15], k = m[9]*m[15], l = m[10]*m[15], s = 1/(a*l-b*k+d*i);
    return Mat4{{
        (m[5]*l-m[6]*k)*s, (-m[1]*l+m[2]*k)*s, m[15]*d*s, 0,
        (-m[4]*l+m[6]*i)*s, (m[0]*l-m[2]*i)*s, -m[15]*b*s, 0,
        (m[4]*k-m[5]*i)*s, (-m[0]*k+m[1]*i)*s, m[15]*a*s, 0,
        (-m[4]*j+(m[5]*h-m[6]*g))*s, (m[0]*j+(-m[1]*h+m[2]*g))*s, (-m[12]*d+(m[13]*b-m[14]*a))*s, 1
    }};
}

void decalUv(Bytes& bytes, Float3 p, Direction face) {
    const float half = kPi/2;
    const float x = face == Direction::Down ? kPi : face == Direction::Up ? 0 : half;
    const float z = face == Direction::North ? kPi : face == Direction::West ? half : face == Direction::East ? -half : 0;
    p = JomlMatrix::rotation(1,kPi).direction(p);
    p = JomlMatrix::rotation(0,-half).direction(p);
    p = JomlMatrix::rotationXYZ(x,0,z).rotate(p);
    const float uv[] = {-p[0]/128,-p[1]/128};
    const auto offset = bytes.size()-4;
    bytes.resize(offset+12);
    std::memcpy(bytes.data()+offset+8,bytes.data()+offset,4);
    std::memcpy(bytes.data()+offset,uv,8);
}
}  // namespace

void Hud3d::Callbacks::submitItem(const ItemStack& stack, const ItemRender& render, const EntityPose& pose, int light, int overlay, Features* out) const {
    // ModelDrawer::item의 합성 행렬 경로는 첫 시점의 비균일 배율과 특수 반짝임을 보존하지 않는다.
    const QuadWriter writer(Mat4{});
    for (const auto& l : render.layers) {
        const auto p = layerPose(pose,l,isLeftHand(render.context));
        if (l.special) {
            if (special) special(out,*l.special,stack,p,render.context,light,overlay,l.foil != FoilType::None);
            continue;
        }
        if (!l.model || l.model->quads.empty()) continue;
        const bool decal = l.foil == FoilType::Special;
        const Mat4 inverse = decal ? decalInverse(p.pose, render.context == Display::Fixed) : Mat4{};
        const auto& atlas = l.model->quads.front().sprite->atlas;
        const std::string path = atlas == "minecraft:blocks" ? "textures/atlas/blocks.png" : "textures/atlas/items.png";
        for (bool clear : {true,false}) {
            Bytes bytes;
            const auto count = std::count_if(l.model->quads.begin(), l.model->quads.end(), [&](const Quad& q) { return (q.layer == Layer::Translucent) == clear; });
            if (!count) continue;
            bytes.reserve(std::size_t(count) * 4 * (decal ? 44 : 36));
            for (const Quad& q : l.model->quads) {
                if ((q.layer == Layer::Translucent) != clear) continue;
                constexpr Float3 unit[] = {{0,-1,0},{0,1,0},{0,0,-1},{0,0,1},{-1,0,0},{1,0,0}};
                const Float3 n = p.transformNormal(unit[int(q.direction)]);
                for (int i = 0; i < 4; ++i) {
                    const auto v = p.point({q.pos[i][0],q.pos[i][1],q.pos[i][2]});
                    writer.vertex(bytes,v,l.tint(q.tintIndex),q.uv[i][0],q.uv[i][1],overlay,lightWithEmission(light,q.lightEmission),n);
                    if (decal) decalUv(bytes,inverse.point(v),q.direction);
                }
            }
            if (bytes.empty()) continue;
            RenderType type;
            type.pipeline = clear ? "item_translucent" : "item_cutout";
            type.sort = clear;
            type.sampler = gpu::SamplerInfo{false,false,false,false,1,0};
            if (texture) type.texture = texture(path);
            if (l.foil != FoilType::None) {
                type.pipeline += decal ? "_glint_special" : "_glint";
                if (decal) type.vertexSize = 44;
                if (texture) type.glint = texture("textures/misc/enchanted_glint_item.png");
                if (glint) type.textureMatrix = glint(8);
            }
            const auto phase = clear ? Features::TranslucentBlocksAndItems : Features::Solid;
            if (observe) observe(phase,Features::Item,type,path,bytes,0);
            if (out) out->submit(phase,Features::Item,distanceSqOf(p.pose)).vertices(type) = std::move(bytes);
        }
    }
}

void Hud3d::render3dHud(RenderContext& gfx, const Assets& a, const Options& options, const Camera& camera,
                        const gpu::Texture& color, const gpu::Texture& depth, const Frame& f,
                        const FirstPersonHands& hands, const ScreenEffects& effects) {
    auto& device = gfx.device;
    auto screen = f.screen;
    screen.aspect = float(color.width)/float(color.height);
    struct Restore {
        RenderContext& gfx;
        gpu::Slice projection, lighting;
        ~Restore() { gfx.projection = projection; gfx.lighting = lighting; }
    } restore{gfx,gfx.projection,gfx.lighting};
    gfx.projection = gfx.uniform(Std140().mat4(f.view.hudProjection(screen.aspect,options)));
    const auto part = gfx.scene ? gfx.scene->handPart : SceneLook::Whole;
    const bool split = part != SceneLook::Whole, early = part == SceneLook::SolidHand;
    const bool keep = f.keepDepth && !split;
    if (keep && (!hudDepth || hudDepth->width != depth.width || hudDepth->height != depth.height))
        hudDepth = device.createTexture(depth.format,depth.width,depth.height,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    const auto* target = keep ? hudDepth.get() : &depth;
    if (!split) device.clearDepth(*target,0);
    Features out(device);
    auto cb = a.callbacks;
    auto flush = [&](Features& draws, const Mat4& view, bool reuse) {
        if (!reuse) {
            if (cb.upload) cb.upload();
            draws.prepare();
        }
        gpu::RenderPass pass(device,{{&color,{}}},{target,{}});
        if (split || (gfx.scene && gfx.scene->late)) pass.setDepthRange(.4375f,.5625f);  // MC_HAND_DEPTH: 팩은 이 깊이로 손을 알아본다
        const gpu::SamplerInfo linear{true,true,false,false,1,0};
        for (auto stage : {Features::Opaque,Features::Clear,Features::ClearItems,Features::LateClear,Features::OnTop}) {
            if (draws.empty(stage)) continue;
            pass.setTexture("Sampler1",a.overlay,linear);
            pass.setTexture("Sampler2",a.lightmap,linear);
            draws.draw(stage,pass,gfx,view);
        }
    };
    const auto& player = f.player;
    if (!f.view.panoramic && !f.noHands && screen.hasPlayer && screen.firstPerson && !screen.sleeping && !screen.hideGui && !screen.spectator) {
        if (split && !handDraws) handDraws = std::make_unique<Features>(device);
        auto& models = split ? *handDraws : out;
        if (part != SceneLook::ClearHand) {
            if (split) models.clear();
            models.scene = gfx.scene;
            // 안 그리는 쪽도 먼저 해석한다. 나침반과 시계 모델은 시점을 기억한다.
            ItemRender items[2];
            for (Hand h : {Hands::Main,Hands::Off}) {
                const auto& s = hands.slots[h];
                auto ctx = player.context[h];
                const auto display = (h == Hands::Main) == player.leftHanded ? Display::FirstPersonLeftHand : Display::FirstPersonRightHand;
                ctx.level = ctx.owner = ctx.living = ctx.player = ctx.localPlayer = true;
                ctx.entityType = "minecraft:player";
                ctx.leftHanded = player.leftHanded;
                ctx.viewEntity = true;
                ctx.usingItem = h == player.use && s.current;
                ctx.useTicksRemaining = player.remaining;
                ctx.useDuration = player.duration[h] >= 0 ? player.duration[h] : usage(s.visible).ticks;
                ctx.crossbowChargeDuration = player.charge[h];
                ctx.seed = int(std::uint32_t(player.playerId) + std::uint32_t(display));
                a.items.resolve(s.visible,display,ctx,items[h]);
            }
            cb.item = [&](const ItemStack& stack, ItemDisplayContext where, const EntityPose& pose, int light, int overlay) {
                const bool main = (where == ItemDisplayContext::FirstPersonLeftHand) == player.leftHanded;
                cb.submitItem(stack,items[main ? Hands::Main : Hands::Off],pose,light,overlay,&models);
            };
            hands.submit(player,a.models,&models,cb,f.view.handPose(camera.view,options));
        }
        flush(models,camera.view,part == SceneLook::ClearHand);
        if (!early) models.clear();
    }
    if (early) return;
    if (split) gfx.scene->handPart = SceneLook::Whole;
    cb.item = [&](const ItemStack& stack, ItemDisplayContext, const EntityPose& pose, int light, int overlay) {
        // 발동 아이템에는 월드는 있지만 소유자는 없다.
        const auto& level = player.context[Hands::Main];
        ItemContext ctx;
        ctx.level = true;
        ctx.dimension = level.dimension;
        ctx.gameTime = level.gameTime;
        ctx.sunAngle = level.sunAngle;
        ctx.moonPhase = level.moonPhase;
        ctx.spawn = level.spawn;
        ctx.keyDown = level.keyDown;
        ctx.shiftDown = level.shiftDown;
        ctx.tickRateNormal = level.tickRateNormal;
        ItemRender item;
        a.items.resolve(stack,Display::Fixed,ctx,item);
        gfx.lighting = ScreenEffects::activationLight(gfx);
        cb.submitItem(stack,item,pose,light,overlay,&out);
    };
    effects.submit(screen,&out,cb);
    flush(out,Mat4{},false);
    if (crosshairScale) {
        if (!axes) {
            struct Vertex { Float3 p; std::uint32_t rgba, normal; float width; };
            static_assert(sizeof(Vertex) == 24);
            Vertex vertices[24];
            constexpr std::uint32_t colors[] = {0xff0000ff, 0xff00ff00, 0xffff7f7f};
            for (int i = 0; i < 6; ++i) {
                Float3 axis{};
                axis[i % 3] = 1;
                for (int j = 0; j < 4; ++j)
                    vertices[i * 4 + j] = {j < 2 ? Float3{} : axis, i < 3 ? 0xff000000u : colors[i - 3], packNormal(axis), i < 3 ? 4.f : 2.f};
            }
            axes = device.createBuffer(sizeof vertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            device.upload(*axes, 0, vertices, sizeof vertices);
        }
        const float size = .01f * float(crosshairScale);
        Mat4 m;
        m.translate(0, 0, -1).rotateX(camera.pitch * kDegToRad).rotateY(camera.yaw * kDegToRad).scale(-size, size, -size);
        constexpr float far = std::numeric_limits<float>::max();
        const auto fog = gfx.uniform(Std140().vec4({}).f(far).f(far).f(far).f(far).f(far).f(far));
        const auto transform = gfx.transforms(m), indices = device.lineIndices(6);
        gpu::RenderPass pass(device, {{&color, {}}}, {target, {}});
        for (int i = 0; i < 2; ++i) {
            pass.setPipeline(gfx.pipeline(i ? "lines_depth_bias" : "lines"));
            gfx.bindDefaults(pass);
            pass.setUniform("Fog", fog);
            pass.setUniform("DynamicTransforms", transform);
            pass.setVertexBuffer(0, {axes->handle, 0, axes->size});
            pass.setIndexBuffer(indices);
            pass.drawIndexed(18, 1, 18 * i);
        }
    }
    if (keep) {
        gpu::RenderPass pass(device,{},{&depth,{}});
        pass.setPipeline(gfx.pipeline("integrate_depth"));
        pass.setTexture("InSampler",*target,{false,false,false,false,1,0});
        pass.draw(3);
    }
}
}  // namespace mc
