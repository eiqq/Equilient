#include "entity_render.h"

#include <algorithm>
#include <cstring>

namespace mc::entity {
bool readVec(const EntityView& v, const char* key, std::array<double, 3>& dst);
namespace {

float interpolated(const EntityView& v, const std::string& old, const std::string& key) {
    const float value = v.f(key);
    return mth::lerp(v.partialTick, v.f(old, value), value);
}

std::string variantName(const EntityView& v) {
    const auto name = v.variant.empty() ? v.str("DATA_VARIANT_ID", "temperate") : v.variant;
    return name.compare(0, 10, "minecraft:") == 0 ? name.substr(10) : name;
}

void swimWalk(const Render& r, EntityModel& m, const char* key, float speed, float scale, float offset = 0, float idle = 0) {
    const auto time = std::int64_t((r.walkPos + offset) * 50 * speed);
    r.models.animate(m, key, float(time) / 1000, std::min((r.walkSpeed + idle) * scale, 1.0f));
}

bool play(const Render& r, EntityModel& m, const char* key, const char* animation) {
    auto start = r.v.animations.find(std::string(key) + "AnimationState");
    if (start == r.v.animations.end()) start = r.v.animations.find(key);
    if (start == r.v.animations.end()) return false;
    r.models.animate(m, animation, float(std::int64_t((r.age - float(start->second)) * 50)) / 1000);
    return true;
}

void fish(Render& r) {
    const auto& v = r.v;
    const bool salmon = v.type == "salmon", cod = v.type == "cod";
    const float multiplier = salmon && !v.inWater ? 1.3f : 1.0f;
    const float wave = mth::sin((salmon && !v.inWater ? 1.7f : 1.0f) * 0.6f * r.age);
    r.rotations();
    r.pose.rotateY(multiplier * 4.3f * wave * kDegToRad);
    if (!v.inWater) r.pose.translate(cod ? 0.1f : 0.2f, 0.1f, cod ? -0.1f : 0.0f).rotateZ(kPi / 2);
    r.livingEnd();
    const float tail = -(v.inWater ? 1.0f : 1.5f) * 0.45f * wave;
    if (cod) {
        auto m = r.models.bake("cod");
        m["tail_fin"].yRot = tail;
        r.body(m, "textures/entity/fish/cod.png");
    } else if (salmon) {
        const int size = v.i("DATA_TYPE", v.variant == "small" ? 0 : v.variant == "large" ? 2 : 1);
        auto m = r.models.bake(size < 1 ? "salmon_small" : size > 1 ? "salmon_large" : "salmon");
        m["body_back"].yRot = -multiplier * 0.25f * wave;
        r.body(m, "textures/entity/fish/salmon.png");
    } else {
        const int packed = v.i("DATA_ID_TYPE_VARIANT", -1);
        const int ordinal = v.i("pattern", -1);
        int pattern = packed == -1 ? 1 : packed & 65535;
        if (ordinal >= 0 && ordinal < 12) pattern = (ordinal % 6) * 256 + ordinal / 6;
        if ((pattern & 255) > 1 || unsigned(pattern) > 0x501u) pattern = 0;
        const std::string layer = (pattern & 1) ? "tropical_fish_large" : "tropical_fish_small";
        const std::string path = (pattern & 1) ? "textures/entity/fish/tropical_b" : "textures/entity/fish/tropical_a";
        auto color = [&](const char* field, int shift) {
            const int dye = (packed >> shift) & 255;
            const auto argb = packed == -1 ? 0xffffffffu : r.models.dye(dye > 15 ? 0 : dye);
            return std::uint32_t(v.i(field, int(argb)));
        };
        auto m = r.models.bake(layer);
        m["tail"].yRot = tail;
        r.body(m, path + ".png", "entity_cutout", color("baseColor", 16));
        if (!v.invisible) {
            auto patternModel = r.models.bake(layer + "#pattern");
            patternModel["tail"].yRot = tail;
            r.draw(patternModel, r.pose, path + "_pattern_" + std::to_string(1 + (pattern >> 8)) + ".png", "entity_cutout", v.light, r.overlay, color("patternColor", 24), nullptr, {}, 1);
        }
    }
}

void puff(Render& r) {
    const auto& v = r.v;
    const int size = v.i("PUFF_STATE", v.i("puffState"));
    auto m = r.models.bake(size == 0 ? "pufferfish_small" : size == 1 ? "pufferfish_medium" : "pufferfish_big");
    const float wave = 0.4f * mth::sin(r.age * 0.2f);
    m[size == 0 ? "right_fin" : "right_blue_fin"].zRot = -0.2f + wave;
    m[size == 0 ? "left_fin" : "left_blue_fin"].zRot = 0.2f - wave;
    r.pose.translate(0, mth::cos(r.age * 0.05f) * 0.08f, 0);
    r.rotations();
    r.livingEnd();
    r.body(m, "textures/entity/fish/pufferfish.png");
}

void turtle(const Render& r) {
    const auto& v = r.v;
    auto m = r.models.bake(v.baby ? "turtle_baby" : "turtle");
    m["head"].xRot = r.xRot * kDegToRad;
    m["head"].yRot = r.yRot * kDegToRad;
    m["right_hind_leg"].xRot = m["left_front_leg"].xRot = mth::cos(r.walkPos * 0.6662f) * 1.4f * r.walkSpeed;
    m["left_hind_leg"].xRot = m["right_front_leg"].xRot = mth::cos(r.walkPos * 0.6662f + kPi) * 1.4f * r.walkSpeed;
    if (v.i("isOnLand", !v.inWater && v.i("onGround"))) {
        const bool laying = v.i("LAYING_EGG", v.i("isLayingEgg")) != 0;
        const float angle = r.walkPos * 5;
        const float front = mth::cos((laying ? 4.0f : 1.0f) * angle) * 8 * r.walkSpeed * (laying ? 2.0f : 1.0f);
        const float hind = mth::cos(angle) * 3 * r.walkSpeed;
        m["right_front_leg"].yRot = -front;
        m["left_front_leg"].yRot = front;
        m["right_hind_leg"].yRot = -hind;
        m["left_hind_leg"].yRot = hind;
    } else {
        const float swing = mth::cos(r.walkPos * 0.6662f * 0.6f) * (0.5f * r.walkSpeed);
        m["right_hind_leg"].xRot = m["left_front_leg"].zRot = swing;
        m["left_hind_leg"].xRot = m["right_front_leg"].zRot = -swing;
    }
    if (!v.baby) {
        m["egg_belly"].visible = v.i("HAS_EGG", v.i("hasEgg")) != 0;
        if (m["egg_belly"].visible) m.parts.front().y -= 1;
    }
    static const std::string skins[] = {"textures/entity/turtle/turtle.png", "textures/entity/turtle/turtle_baby.png"};
    r.body(m, skins[v.baby], v.baby ? "entity_cutout_cull" : "entity_cutout");
}

void dolphin(const Render& r) {
    const auto& v = r.v;
    auto m = r.models.bake(v.baby ? "dolphin_baby" : "dolphin");
    m["body"].xRot = r.xRot * kDegToRad;
    m["body"].yRot = r.yRot * kDegToRad;
    const auto& a = v.velocity;
    if (v.i("isMoving", a[0]*a[0] + a[2]*a[2] > 1e-7)) {
        const float wave = mth::cos(r.age * 0.3f);
        m["body"].xRot += -0.05f - 0.05f * wave;
        m["tail"].xRot = -0.1f * wave;
        m["tail_fin"].xRot = -0.2f * wave;
    }
    static const std::string skins[] = {"textures/entity/dolphin/dolphin.png", "textures/entity/dolphin/dolphin_baby.png"};
    r.body(m, skins[v.baby]);
    if (r.cb.item && !v.item("mainhand").empty()) {
        auto p = r.pose;
        const float t = std::abs(r.xRot) / 60;
        if (r.xRot < 0) p.translate(0, 1 - t * 0.5f, -1 + t * 0.5f);
        else p.translate(0, 1 + t * 0.8f, -1 + t * 0.2f);
        r.cb.item(v.item("mainhand"), ItemDisplayContext::Ground, p, v.light, kNoOverlay);
    }
}

void squid(Render& r) {
    const auto& v = r.v;
    const std::string layer = v.type + (v.baby ? "_baby" : "");
    auto m = r.models.bake(layer);
    r.pose.translate(0, v.baby ? 0.25f : 0.5f, 0).rotateY((180 - r.bodyRot) * kDegToRad);
    r.pose.rotateX(interpolated(v, "xBodyRotO", "xBodyRot") * kDegToRad).rotateY(interpolated(v, "zBodyRotO", "zBodyRot") * kDegToRad);
    r.pose.translate(0, v.baby ? -0.6f : -1.2f, 0);
    r.livingEnd();
    const float angle = interpolated(v, "oldTentacleAngle", "tentacleAngle");
    static constexpr std::string_view legs[] = {"tentacle0","tentacle1","tentacle2","tentacle3","tentacle4","tentacle5","tentacle6","tentacle7"};
    for (auto leg : legs) m[leg].xRot = angle;
    r.body(m, "textures/entity/squid/" + layer + ".png");
}

void nautilus(const Render& r) {
    const auto& v = r.v;
    auto model = [&](std::string_view layer) {
        auto m = r.models.bake(layer);
        m["body"].xRot = std::clamp(r.xRot, -10.0f, 10.0f) * kDegToRad;
        m["body"].yRot = std::clamp(r.yRot, -10.0f, 10.0f) * kDegToRad;
        swimWalk(r, m, "NautilusAnimation.SWIMMING", 2, 3, r.age / 5, 0.2f);
        return m;
    };
    const auto layer = v.type == "nautilus" ? (v.baby ? "nautilus_baby" : "nautilus") :
        (variantName(v) == "warm" ? "zombie_nautilus_coral" : "zombie_nautilus");
    if (auto skin = v.data.find("texture"); skin != v.data.end()) r.body(model(layer), skin->second.text);
    else r.body(model(layer), std::string("textures/entity/nautilus/") + layer + ".png");
    if (!v.baby && !v.item("body").empty()) equipmentLayers(r, model("nautilus_armor"), v.item("body"), "nautilus_body", 0);
    if (!v.baby && !v.item("saddle").empty()) equipmentLayers(r, model("nautilus#saddle"), v.item("saddle"), "nautilus_saddle", 0);
}

void frog(const Render& r) {
    const auto& v = r.v;
    auto m = r.models.bake("frog");
    play(r, m, "jump", "FrogAnimation.FROG_JUMP");
    const bool croak = play(r, m, "croak", "FrogAnimation.FROG_CROAK");
    play(r, m, "tongue", "FrogAnimation.FROG_TONGUE");
    if (v.i("isSwimming", v.inWater)) swimWalk(r, m, "FrogAnimation.FROG_SWIM", 1, 2.5f);
    else swimWalk(r, m, "FrogAnimation.FROG_WALK", 1.5f, 2.5f);
    play(r, m, "swimIdle", "FrogAnimation.FROG_IDLE_WATER");
    m["croaking_body"].visible = croak;
    if (auto skin = v.data.find("texture"); skin != v.data.end()) r.body(m, skin->second.text);
    else r.body(m, "textures/entity/frog/frog_" + variantName(v) + ".png");
}

void axolotl(const Render& r) {
    const auto& v = r.v;
    auto m = r.models.bake(v.baby ? "axolotl_baby" : "axolotl");
    if (v.baby) {
        if (v.animations.count("walkAnimationState") || v.animations.count("walk"))
            swimWalk(r, m, "BabyAxolotlAnimation.AXOLOTL_WALK_FLOOR", 15, 30);
        play(r, m, "swim", "BabyAxolotlAnimation.BABY_AXOLOTL_SWIM");
        // 바닐라는 물속 보행에도 walkAnimationState를 읽는다.
        play(r, m, "walk", "BabyAxolotlAnimation.WALK_FLOOR_UNDERWATER");
        play(r, m, "idleOnGround", "BabyAxolotlAnimation.BABY_AXOLOTL_IDLE_FLOOR");
        play(r, m, "idleUnderWater", "BabyAxolotlAnimation.IDLE_UNDERWATER");
        play(r, m, "idleUnderWaterOnGround", "BabyAxolotlAnimation.IDLE_FLOOR_UNDERWATER");
        play(r, m, "playDead", "BabyAxolotlAnimation.BABY_AXOLOTL_PLAY_DEAD");
    } else {
        auto factor = [&](const std::string& key, float fallback = 0.0f) {
            const float t = interpolated(v, key + "TicksO", key + "Ticks") / 10;
            return v.f(key + "Factor", v.data.count(key + "Ticks") ? -(mth::cos(kPi * t) - 1) / 2 : fallback);
        };
        const float water = factor("inWater", 1), land = factor("onGround"), move = factor("moving"), dead = factor("playingDead");
        auto& body = m["body"]; auto& head = m["head"]; auto& tail = m["tail"];
        auto& hind = m["left_hind_leg"]; auto& front = m["left_front_leg"];
        auto& rightHind = m["right_hind_leg"]; auto& rightFront = m["right_front_leg"];
        auto gills = [&](float x, float y) {
            m["top_gills"].xRot += x;
            m["left_gills"].yRot += y;
            m["right_gills"].yRot -= y;
        };
        body.yRot += r.yRot * kDegToRad;
        if (const float a = std::min(move, water); a > 1e-5f) {
            const float speed = r.age * 0.33f, s = mth::sin(speed), c = mth::cos(speed);
            body.xRot += (r.xRot * kDegToRad + 0.13f * s) * a;
            head.xRot -= 0.13f * s * 1.8f * a;
            body.y -= 0.45f * c * a;
            gills((-0.5f*s - 0.8f)*a, (0.3f*s + 0.9f)*a);
            tail.yRot += 0.3f * mth::cos(speed * 0.9f) * a;
            hind.xRot += 1.8849558f * a; hind.yRot += -0.4f * s * a; hind.zRot += kPi / 2 * a;
            front.xRot += 1.8849558f * a; front.yRot += (-0.2f * c - 0.1f) * a; front.zRot += kPi / 2 * a;
        }
        if (const float a = std::min(1 - move, water); a > 1e-5f) {
            const float speed = r.age * 0.075f, c = mth::cos(speed), tilt = (-0.15f + 0.075f*c) * a;
            body.xRot += tilt;
            body.y -= mth::sin(speed) * 0.15f * a;
            head.xRot -= tilt;
            gills(0.2f*c*a, (-0.3f*c - 0.19f)*a);
            hind.xRot += (kPi * 0.75f - c * 0.11f) * a; hind.yRot += 0.47123894f*a; hind.zRot += 1.7278761f*a;
            front.xRot += (kPi / 4 - c * 0.2f) * a; front.yRot += 2.042035f*a;
            tail.yRot += 0.5f * c * a;
        }
        if (const float a = std::min(move, land); a > 1e-5f) {
            const float speed = r.age * 0.11f, c = mth::cos(speed), h = (c*c - 2*c) / 5, f = 0.7f*c;
            head.yRot += 0.09f*c*a;
            tail.yRot += 0.09f*c*a;
            const float g = (0.6f - 0.08f * (c*c + 2*mth::sin(speed))) * a;
            gills(g, -g);
            hind.xRot += 0.9424779f*a; hind.yRot += (1.5f-h)*a; hind.zRot += -0.1f*a;
            front.xRot += 1.0995574f*a; front.yRot += (kPi / 2 - f)*a;
            rightHind.xRot += 0.9424779f*a; rightHind.yRot += (-1-h)*a;
            rightFront.xRot += 1.0995574f*a; rightFront.yRot += (-kPi / 2 - f)*a;
        }
        if (const float a = std::min(1 - move, land); a > 1e-5f) {
            const float speed = r.age * 0.09f, s = mth::sin(speed), c = mth::cos(speed), sway = s*s - 2*s;
            head.xRot += -0.09f * sway * a;
            head.zRot += -0.2f * a;
            tail.yRot += (-0.1f + 0.1f * sway) * a;
            const float g = (0.6f + 0.05f*(c*c - 3*s))*a;
            gills(g, -g);
            hind.xRot += 1.1f*a; hind.yRot += a;
            front.xRot += 0.8f*a; front.yRot += 2.3f*a; front.zRot -= 0.5f*a;
        }
        if (dead > 1e-5f) {
            hind.xRot += 1.4137167f*dead; hind.yRot += 1.0995574f*dead; hind.zRot += kPi / 4 * dead;
            front.xRot += kPi / 4 * dead; front.yRot += 2.042035f*dead;
            body.xRot += -0.15f*dead;
            body.zRot += 0.35f*dead;
        }
        const float mirror = 1 - std::min(land, move);
        if (mirror > 1e-5f) {
            rightHind.xRot += hind.xRot * mirror; rightHind.yRot -= hind.yRot * mirror; rightHind.zRot -= hind.zRot * mirror;
            rightFront.xRot += front.xRot * mirror; rightFront.yRot -= front.yRot * mirror; rightFront.zRot -= front.zRot * mirror;
        }
    }
    const int id = v.i("DATA_VARIANT");
    const char* colors[] = {"lucy", "wild", "gold", "cyan", "blue"};
    const std::string name = v.variant.empty() ? colors[id >= 0 && id < 5 ? id : 0] : v.variant;
    r.body(m, "textures/entity/axolotl/axolotl_" + name + (v.baby ? "_baby.png" : ".png"));
}

using Position = std::array<double, 3>;

double normalize(Position& p) {
    const double length = std::sqrt(p[0]*p[0] + p[1]*p[1] + p[2]*p[2]);
    if (length < 1e-5f) p = {};
    else for (auto& x : p) x /= length;
    return length;
}

void guardianBeam(const Render& r, EntityPose p, Position delta, float duration) {
    const auto& v = r.v;
    const float time = v.f("attackTime", v.f("clientSideAttackTime") + v.partialTick);
    const float scale = v.f("attackScale", time / duration);
    const float length = float(normalize(delta) + 1);
    const float xRot = float(std::acos(delta[1])), yRot = kPi / 2 - float(std::atan2(delta[2], delta[0]));
    p.translate(0, v.eyeHeight, 0).rotateY(yRot * (180 / kPi) * kDegToRad).rotateX(xRot * (180 / kPi) * kDegToRad);
    const int rise = int(scale * scale * 191), fall = int(scale * scale * 64);
    const std::uint32_t color = 0xff000000u | (unsigned(64 + rise) & 255) << 16 | (unsigned(32 + rise) & 255) << 8 | (unsigned(128 - fall) & 255);
    const float rot = time * 0.05f * -1.5f;
    const float minV = -1 + std::fmod(time * 0.5f, 1.0f), maxV = minV + length * 2.5f;
    Bytes bytes;
    const QuadWriter writer(p.pose);
    const auto normal = p.transformNormal({0,1,0});
    auto vertex = [&](float angle, float radius, float y, float u, float t) {
        const auto pos = p.point({mth::cos(rot + angle) * radius, y, mth::sin(rot + angle) * radius});
        writer.vertex(bytes, pos, color, u, t, kNoOverlay, kFullBright, normal);
    };
    for (bool first : {true,false}) {
        const float a = first ? kPi : kPi / 2, b = first ? 0.0f : kPi * 1.5f;
        vertex(a, 0.2f, length, 0.4999f, maxV); vertex(a, 0.2f, 0, 0.4999f, minV);
        vertex(b, 0.2f, 0, 0, minV); vertex(b, 0.2f, length, 0, maxV);
    }
    const float base = mth::floor(time) % 2 == 0 ? 0.5f : 0.0f;
    vertex(kPi * 3 / 4, 0.282f, length, 0.5f, base + 0.5f); vertex(kPi / 4, 0.282f, length, 1, base + 0.5f);
    vertex(kPi * 7 / 4, 0.282f, length, 1, base); vertex(kPi * 5 / 4, 0.282f, length, 0.5f, base);
    RenderType type;
    type.pipeline = "entity_cutout";
    r.submit(Features::Solid, Features::Custom, type, "textures/entity/guardian/guardian_beam.png", std::move(bytes));
}

void guardian(const Render& r, const EntityPose& start) {
    const auto& v = r.v;
    auto m = r.models.bake(v.type);
    const bool elder = v.type == "elder_guardian";
    m["head"].xRot = r.xRot * kDegToRad;
    m["head"].yRot = r.yRot * kDegToRad;
    const float spikes = interpolated(v,"spikesAnimationO","spikesAnimation"), retract = (1 - spikes) * 0.55f;
    static constexpr std::string_view names[] = {"spike0","spike1","spike2","spike3","spike4","spike5","spike6","spike7","spike8","spike9","spike10","spike11"};
    for (int i = 0; i < 12; ++i) {
        auto& s = m[names[i]];
        const float factor = 1 + mth::cos(r.age * 1.5f + float(i)) * 0.01f - retract;
        // 구운 초기 위치에서 진동분을 빼면 원래의 정수 좌표다.
        s.x = std::round(s.x) * factor;
        s.y = 16 + std::round(s.y - 16) * factor;
        s.z = std::round(s.z) * factor;
    }
    const float tail = mth::sin(interpolated(v, "tailAnimationO", "tailAnimation")) * kPi;
    m["tail0"].yRot = tail * 0.05f;
    m["tail1"].yRot = tail * 0.1f;
    m["tail2"].yRot = tail * 0.15f;
    Position eye{}, target{}, view{};
    if (!readVec(v, "eyePosition", eye)) {
        for (int i = 0; i < 3; ++i) eye[i] = mth::lerp(double(v.partialTick), v.prevPos[i], v.pos[i]);
        eye[1] += v.eyeHeight;
    }
    if (readVec(v, "lookAtPosition", target)) {
        if (!readVec(v, "lookDirection", view)) {
            const float yaw = -mth::rotLerp(v.partialTick, v.prevHeadYaw, v.headYaw) * kDegToRad, pitch = r.pitch * kDegToRad;
            view = {mth::sin(yaw)*mth::cos(pitch), 0, mth::cos(yaw)*mth::cos(pitch)};
        }
        Position dir{eye[0] - target[0], 0, eye[2] - target[2]};
        normalize(dir);
        const float c = mth::cos(kPi / 2), s = mth::sin(kPi / 2);
        const double dot = view[0] * (dir[0]*c + dir[2]*s) + view[2] * (dir[2]*c - dir[0]*s);
        m["eye"].x = std::copysign(std::sqrt(float(std::abs(dot))) * 2, float(dot));
        m["eye"].y = target[1] > eye[1] ? 0.0f : 1.0f;
    }
    r.body(m, elder ? "textures/entity/guardian/guardian_elder.png" : "textures/entity/guardian/guardian.png");
    if (readVec(v, "attackTargetPosition", target)) {
        for (int i = 0; i < 3; ++i) target[i] -= eye[i];
        guardianBeam(r, start, target, elder ? 60.0f : 80.0f);
    }
}

}  // namespace

// 몸의 회전은 Mth의 표와 보정항을 쓴다.
float atan2Mth(double y, double x) {
    const double d = x*x + y*y;
    const bool negX = x < 0, negY = y < 0;
    x = std::abs(x); y = std::abs(y);
    const bool steep = y > x;
    if (steep) std::swap(x, y);
    std::uint64_t raw;
    std::memcpy(&raw, &d, sizeof(raw));
    raw = 6910469410427058090ull - (raw >> 1);
    double inverse;
    std::memcpy(&inverse, &raw, sizeof(raw));
    inverse *= 1.5 - 0.5 * d * inverse * inverse;
    x *= inverse; y *= inverse;
    const double s = std::nearbyint(y * 256) / 256, angle = std::asin(s);
    const double residual = y * std::cos(angle) - x * s;
    double result = angle + (6 + residual*residual) * residual * 0.16666666666666666;
    constexpr double pi = 3.141592653589793;
    if (steep) result = pi / 2 - result;
    if (negX) result = pi - result;
    return float(negY ? -result : result);
}

void tickOther(EntityView& v, float random) {
    auto set = [&](const std::string& key, float value) {
        auto& field = v.data[key];
        field.type = Nbt::Float;
        field.real = value;
    };
    auto animation = [&](const char* name, bool active) {
        const auto key = std::string(name) + "AnimationState";
        if (active) v.animations.try_emplace(key, v.tickCount - int(v.type == "frog" && key != "swimIdleAnimationState"));
        else v.animations.erase(key);
    };
    // baseTick과 개구리의 물속 대기는 이동 보간보다 먼저 돈다.
    const bool moving = v.prevWalkSpeed > 1e-5f;
    if (v.type == "frog") {
        auto pose = v.str("DATA_POSE", v.pose);
        for (char& c : pose) if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
        animation("jump", pose == "long_jumping");
        animation("croak", pose == "croaking");
        animation("tongue", pose == "using_tongue");
        animation("swimIdle", v.i("wasInWater", v.revision < 0 && v.inWater) && !moving);
        v.data.set("wasInWater", v.inWater);
    } else if (v.type == "axolotl") {
        const bool dead = v.i("DATA_PLAYING_DEAD") != 0, land = v.i("onGround") != 0;
        const bool active = moving || v.yaw != v.prevYaw || v.pitch != v.prevPitch;
        auto animator = [&](const std::string& name, bool enabled) {
            const float ticks = v.f(name + "Ticks");
            set(name + "TicksO", ticks);
            set(name + "Ticks", std::clamp(ticks + (enabled ? 1.0f : -1.0f), 0.0f, 10.0f));
        };
        animator("moving", active);
        if (v.baby || v.i("DATA_BABY_ID")) {
            animation("playDead", dead);
            animation("swim", !dead && active && v.inWater && !land);
            animation("walk", !dead && active && !v.inWater && land);
            animation("walkUnderWater", !dead && active && (v.inWater == land));
            animation("idleOnGround", !dead && !active && !v.inWater);
            animation("idleUnderWater", !dead && !active && v.inWater && !land);
            animation("idleUnderWaterOnGround", !dead && !active && v.inWater && land);
        } else {
            animator("playingDead", dead);
            animator("inWater", !dead && v.inWater);
            animator("onGround", !dead && !v.inWater && land);
        }
    } else if (v.type == "squid" || v.type == "glow_squid") {
        if (v.i("DATA_DARK_TICKS_REMAINING") > 0) v.data.set("DATA_DARK_TICKS_REMAINING", v.i("DATA_DARK_TICKS_REMAINING") - 1);
        const float speed = v.f("tentacleSpeed", 1 / (random + 1) * 0.2f);
        float t = v.f("tentacleMovement") + speed;
        if (v.i("resetTentacles")) t = 0;
        set("tentacleSpeed", speed);
        set("oldTentacleAngle", v.f("tentacleAngle"));
        set("tentacleMovement", std::min(t, 2 * kPi));
        set("xBodyRotO", v.f("xBodyRot"));
        set("zBodyRotO", v.f("zBodyRot"));
        const float x = v.f("xBodyRot");
        if (v.inWater) {
            const float phase = t / kPi;
            const float roll = t >= kPi ? v.f("rotateSpeed") * 0.99f : phase > 0.75f ? 1.0f : v.f("rotateSpeed") * 0.8f;
            set("rotateSpeed", roll);
            set("tentacleAngle", t >= kPi ? 0.0f : mth::sin(phase * phase * kPi) * kPi * 0.25f);
            const auto& a = v.velocity;
            const double horizontal = std::sqrt(a[0]*a[0] + a[2]*a[2]);
            if (v.revision < 0) {
                v.prevBodyYaw = v.bodyYaw;
                v.bodyYaw += (-atan2Mth(a[0], a[2]) * (180 / kPi) - v.bodyYaw) * 0.1f;
                v.yaw = v.bodyYaw;
            }
            set("zBodyRot", v.f("zBodyRot") + kPi * roll * 1.5f);
            set("xBodyRot", x + (-atan2Mth(horizontal, a[1]) * (180 / kPi) - x) * 0.1f);
        } else {
            set("tentacleAngle", std::abs(mth::sin(std::min(t, 2 * kPi))) * kPi * 0.25f);
            set("xBodyRot", x + (-90 - x) * 0.02f);
        }
    } else if ((v.type == "guardian" || v.type == "elder_guardian") && !v.deathTime) {
        const bool swimming = v.i("DATA_ID_MOVING") != 0;
        const float tail = v.f("tailAnimation", random), spikes = v.f("spikesAnimation");
        float speed = v.f("tailAnimationSpeed");
        if (!v.inWater) speed = 2;
        else if (swimming) speed = speed < 0.5f ? 4.0f : speed + (0.5f - speed)*0.1f;
        else speed += (0.125f - speed)*0.2f;
        set("tailAnimationSpeed", speed);
        set("tailAnimationO", tail);
        set("tailAnimation", tail + speed);
        set("spikesAnimationO", spikes);
        if (v.revision >= 0 && !v.inWater) random = v.f("guardianSpikes");
        set("spikesAnimation", !v.inWater ? random : swimming ? spikes + (0 - spikes)*0.25f : spikes + (1 - spikes)*0.06f);
        if (v.revision >= 0) return;
        const int target = v.i("DATA_ID_ATTACK_TARGET");
        float time = target == v.i("previousAttackTarget") ? v.f("clientSideAttackTime") : 0.0f;
        if (target) time = std::min(time + 1, v.type == "elder_guardian" ? 60.0f : 80.0f);
        set("clientSideAttackTime", time);
        auto& id = v.data["previousAttackTarget"];
        id.type = Nbt::Int;
        id.integer = target;
    }
}

bool other(Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    const bool fin = t == "cod" || t == "salmon" || t == "tropical_fish";
    const bool tentacles = t == "squid" || t == "glow_squid";
    if (!fin && !tentacles && t != "pufferfish" && t != "tadpole" && t != "turtle" && t != "dolphin" &&
        t != "nautilus" && t != "zombie_nautilus" && t != "frog" && t != "axolotl" && t != "guardian" && t != "elder_guardian") return false;
    const auto start = r.pose;
    r.livingStart();
    if (fin) fish(r);
    else if (t == "pufferfish") puff(r);
    else if (tentacles) squid(r);
    else {
        r.rotations();
        r.livingEnd();
        if (t == "tadpole") {
            auto m = r.models.bake(t);
            m["tail"].yRot = -(v.inWater ? 1.0f : 1.5f) * 0.25f * mth::sin(0.3f * r.age);
            r.body(m, "textures/entity/tadpole/tadpole.png");
        } else if (t == "turtle") turtle(r);
        else if (t == "dolphin") dolphin(r);
        else if (t == "frog") frog(r);
        else if (t == "axolotl") axolotl(r);
        else if (t == "guardian" || t == "elder_guardian") guardian(r, start);
        else nautilus(r);
    }
    return true;
}

}  // namespace mc::entity
