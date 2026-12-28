#include "entity_render.h"

#include <algorithm>

namespace mc::entity {
bool readVec(const EntityView& v, const char* key, std::array<double, 3>& dst);
namespace {

bool sitting(const EntityView& v) {
    const int phase = v.i("DATA_PHASE");
    return v.i("isSitting", phase == 10 || (phase >= 5 && phase <= 7)) != 0;
}

void beam(const Render& r, EntityPose p, float dx, float dy, float dz, float time) {
    const float horizontal = std::sqrt(dx * dx + dz * dz), length = std::sqrt(dx * dx + dy * dy + dz * dz);
    p.translate(0, 2, 0).rotateY(float(-std::atan2(double(dz), double(dx))) - kPi / 2);
    p.rotateX(float(-std::atan2(double(horizontal), double(dy))) - kPi / 2);
    const auto normal = p.transformNormal({0,-1,0});
    const float v0 = 0.0f - time * 0.01f, v1 = length / 32 - time * 0.01f;
    Bytes bytes;
    const QuadWriter writer(p.pose);
    auto vertex = [&](float x, float y, float u, bool end) {
        const auto pos = end ? p.point({x,y,length}) : p.point({x*0.2f,y*0.2f,0});
        writer.vertex(bytes, pos, end ? 0xffffffffu : 0xff000000u, u, end ? v1 : v0, kNoOverlay, r.v.light, normal);
    };
    float x0 = 0, y0 = 0.75f, u0 = 0;
    for (int i = 1; i <= 8; ++i) {
        const float angle = float(i) * (2 * kPi) / 8;
        const float x = mth::sin(angle) * 0.75f, y = mth::cos(angle) * 0.75f, u = float(i) / 8;
        vertex(x0,y0,u0,false); vertex(x0,y0,u0,true); vertex(x,y,u,true); vertex(x,y,u,false);
        x0 = x; y0 = y; u0 = u;
    }
    RenderType type;
    type.pipeline = "end_crystal_beam";
    r.submit(Features::Solid, Features::Custom, type, "textures/entity/end_crystal/end_crystal_beam.png", std::move(bytes));
}

float cosine(float sine, float angle) {
    const float a = angle + kPi * 0.5f;
    float turns = a - float(int(a / (2 * kPi))) * (2 * kPi);
    if (turns < 0) turns += 2 * kPi;
    const float c = std::sqrt(1 - sine * sine);
    return turns >= kPi ? -c : c;
}

float crystalHeight(float time) {
    const float h = mth::sin(time * 0.2f) / 2 + 0.5f;
    return (h * h + h) * 0.4f - 1.4f;
}

void crystal(const Render& r, const Float3* offset) {
    const auto& v = r.v;
    const float time = v.f("time", float(v.tickCount)) + v.partialTick;
    const float y = crystalHeight(time);
    auto model = r.models.bake("end_crystal");
    model["base"].visible = v.i("DATA_SHOW_BOTTOM", v.i("showsBottom", 1)) != 0;
    model["outer_glass"].y += y * 16 / 2;
    // rotateBy는 회전 행렬을 오일러 각으로 되돌린 뒤 모델에 저장한다.
    auto tilt = [](EntityPart& part, const Quat& q) {
        EntityPose rotation;
        rotation.rotate(q);
        const auto* m = rotation.normal.m;
        part.xRot = float(std::atan2(double(m[6]), double(m[10])));
        part.yRot = float(std::atan2(double(-m[2]), double(std::sqrt(1 - m[2]*m[2]))));
        part.zRot = float(std::atan2(double(m[1]), double(m[0])));
    };
    const float spin = time * 3 * kDegToRad / 2, s = float(std::sin(double(spin))), c = cosine(s, spin);
    const float axis = 0.70710677f, a = kPi / 6, sa = float(std::sin(double(a))), ca = cosine(sa, a);
    const float t = axis * sa, unit = axis * (1 / std::sqrt(axis * axis + axis * axis)) * sa;
    tilt(model["outer_glass"], Quat{0,s,0,c} * Quat{unit,0,unit,ca});
    const Quat inside = Quat{t,0,t,ca} * Quat{0,s,0,c};
    tilt(model["inner_glass"], inside);
    tilt(model["cube"], inside);
    auto p = r.pose;
    p.scale(2,2,2).translate(0,-0.5f,0);
    r.draw(model, p, "textures/entity/end_crystal/end_crystal.png", "entity_cutout", v.light);
    if (offset) {
        const auto& d = *offset;
        p = r.pose;
        beam(r, p.translate(d[0], d[1], d[2]), -d[0], -d[1] + y, -d[2], time);
    }
}

struct Sample {
    double y = 0;
    float yaw = 0;
};

void poseDragon(const EntityView& v, EntityModel& m, const Sample* points) {
    const float flap = mth::lerp(v.partialTick, v.f("oFlapTime", v.f("flapTime")), v.f("flapTime")) * (kPi * 2);
    m["jaw"].xRot = (mth::sin(flap) + 1) * 0.2f;
    const float wave = mth::sin(flap - 1) + 1, bounce = (wave * wave + wave * 2) * 0.05f;
    auto& root = m.parts.front();
    root.y = (bounce - 2) * 16;
    root.z = -48;
    root.xRot = bounce * 2 * kDegToRad;
    const float turn = mth::wrapDegrees(points[5].yaw - points[10].yaw), middle = mth::wrapDegrees(points[5].yaw + turn / 2);
    const int phase = v.i("DATA_PHASE");
    const bool landing = v.i("isLandingOrTakingOff", phase == 3 || phase == 4) != 0, seated = sitting(v);
    const auto egg = v.data.find("distanceToEgg");
    const double distance = egg == v.data.end() ? 0 : egg->second.number();
    auto headDelta = [&](int i, Sample point) {
        if (landing) return float(i / std::max(distance / 4, 1.0));
        if (seated) return float(i);
        return i == 6 ? 0.0f : float(point.y - points[6].y);
    };
    // 앞 조각의 끝을 다음 조각 시작점으로 사용한다.
    EntityPart origin = m["neck0"];
    auto place = [&](EntityPart& part) {
        part.x = origin.x; part.y = origin.y; part.z = origin.z;
        origin.x -= mth::sin(part.yRot) * mth::cos(part.xRot) * 10;
        origin.y += mth::sin(part.xRot) * 10;
        origin.z -= mth::cos(part.yRot) * mth::cos(part.xRot) * 10;
    };
    for (int i = 0; i < 5; ++i) {
        const auto& point = points[5-i];
        auto& neck = m["neck" + std::to_string(i)];
        neck.yRot = mth::wrapDegrees(point.yaw - points[6].yaw) * kDegToRad * 1.5f;
        neck.xRot = mth::cos(float(i) * 0.45f + flap) * 0.15f + headDelta(i, point) * kDegToRad * 1.5f * 5;
        neck.zRot = -mth::wrapDegrees(point.yaw - middle) * kDegToRad * 1.5f;
        place(neck);
    }
    auto& head = m["head"];
    head.x = origin.x; head.y = origin.y; head.z = origin.z;
    head.yRot = mth::wrapDegrees(points[0].yaw - points[6].yaw) * kDegToRad;
    head.xRot = mth::wrapDegrees(headDelta(6, points[0])) * kDegToRad * 1.5f * 5;
    head.zRot = -mth::wrapDegrees(points[0].yaw - middle) * kDegToRad;
    m["body"].zRot = -turn * 1.5f * kDegToRad;
    for (bool left : {true, false}) {
        const std::string side = left ? "left_" : "right_";
        const float sign = left ? 1.0f : -1.0f;
        auto& wing = m[side + "wing"];
        wing.xRot = 0.125f - mth::cos(flap) * 0.2f;
        wing.yRot = -0.25f * sign;
        wing.zRot = -(mth::sin(flap) + 0.125f) * 0.8f * sign;
        m[side + "wing_tip"].zRot = (mth::sin(flap + 2) + 0.5f) * 0.75f * sign;
        for (const char* limb : {"front_leg","front_foot","hind_leg","hind_leg_tip","hind_foot"}) m[side + limb].xRot += bounce * 0.1f;
        m[side + "front_leg_tip"].xRot -= bounce * 0.1f;
    }
    float tailAngle = 0;
    origin = m["tail0"];
    for (int i = 0; i < 12; ++i) {
        const auto& point = points[12+i];
        tailAngle += mth::sin(float(i) * 0.45f + flap) * 0.05f;
        auto& tail = m["tail" + std::to_string(i)];
        tail.yRot = (mth::wrapDegrees(point.yaw - points[11].yaw) * 1.5f + 180) * kDegToRad;
        tail.xRot = tailAngle + float(point.y - points[11].y) * kDegToRad * 1.5f * 5;
        tail.zRot = mth::wrapDegrees(point.yaw - middle) * kDegToRad * 1.5f;
        place(tail);
    }
}

}  // namespace

void dragonRays(const Render& r, EntityPose p, float progress);

void dragon(const Render& r) {
    const auto& v = r.v;
    const bool isCrystal = v.type == "end_crystal";
    std::array<double, 3> d{};
    bool hasTarget = readVec(v, "beamOffset", d);
    if (!hasTarget && readVec(v, isCrystal ? "DATA_BEAM_TARGET" : "nearestCrystalPos", d)) {
        if (isCrystal) {
            for (auto& c : d) c += 0.5;
        } else {
            std::array<double, 3> old{};
            if (readVec(v, "nearestCrystalPrevPos", old)) {
                for (int i = 0; i < 3; ++i) d[i] = mth::lerp(double(v.partialTick), old[i], d[i]);
            }
            d[1] += crystalHeight(v.f("nearestCrystalTime") + v.partialTick);
        }
        for (int i = 0; i < 3; ++i) d[i] -= mth::lerp(double(v.partialTick), v.prevPos[i], v.pos[i]);
        hasTarget = true;
    }
    const Float3 offset{float(d[0]), float(d[1]), float(d[2])};
    if (isCrystal) return crystal(r, hasTarget ? &offset : nullptr);
    const float death = v.f("dragonDeathTime", float(v.deathTime));
    const float progress = v.f("deathTime", death > 0 ? death + v.partialTick : 0.0f) / 200;
    const float t = progress > 0 || v.i("isDeadOrDying") ? 0.0f : v.partialTick;
    Sample points[24]{};
    const auto history = v.data.find("flightHistory");
    if (history != v.data.end() && history->second.list.size() == 128) {
        const auto& data = history->second.list;
        const int head = v.i("flightHead") & 63;
        for (int i = 0; i < 24; ++i) {
            const auto at = 2 * ((head - i) & 63), old = (at - 2) & 127;
            points[i].y = mth::lerp(double(t), data[old].number(), data[at].number());
            points[i].yaw = mth::rotLerp(t, float(data[old+1].number()), float(data[at+1].number()));
        }
    }
    auto p = r.pose;
    p.rotateY(-points[7].yaw * kDegToRad).rotateX(float(points[5].y - points[10].y) * 10 * kDegToRad);
    p.translate(0,0,1).scale(-1,-1,1).translate(0,-1.501f,0);
    auto m = r.models.bake(v.type);
    poseDragon(v, m, points);
    const char* texture = "textures/entity/enderdragon/dragon.png";
    if (progress > 0) {
        const unsigned alpha = unsigned(mth::floor((1 - progress) * 255));
        r.draw(m, p, texture, "entity_cutout_dissolve", v.light, kNoOverlay, (alpha << 24) | 0xffffffu);
    } else r.draw(m, p, texture, "entity_cutout", v.light, v.hurtTime > 0 || v.i("hasRedOverlay") ? 3 << 16 : kNoOverlay);
    r.draw(m, p, "textures/entity/enderdragon/dragon_eyes.png", "eyes", v.light);
    if (progress > 0) dragonRays(r, p.translate(0,-1,-2), progress);
    if (hasTarget) beam(r, r.pose, offset[0], offset[1], offset[2], r.age);
}

void tickDragon(EntityView& v) {
    auto& previous = v.data["oFlapTime"];
    previous.type = Nbt::Float;
    previous.real = v.f("flapTime");
    const int death = v.i("dragonDeathTime");
    if (death > 0 || v.i("isDeadOrDying") || v.f("DATA_HEALTH_ID", 1) <= 0) {
        auto& count = v.data["dragonDeathTime"];
        count.type = Nbt::Int;
        count.integer = death == 0 && v.deathTime > 0 ? v.deathTime : int(unsigned(death) + 1);
        return;
    }
    if (v.deathTime > 0) return;
    const auto& vel = v.velocity;
    float speed = 0.2f / (float(std::sqrt(vel[0] * vel[0] + vel[2] * vel[2])) * 10 + 1);
    speed *= float(std::pow(2.0, vel[1]));
    const float last = float(previous.real);
    auto& flap = v.data["flapTime"];
    flap.type = Nbt::Float;
    flap.real = last + (sitting(v) ? 0.1f : v.i("inWall") ? speed * 0.5f : speed);
    if (v.i("DATA_MOB_FLAGS_ID") & 1) {
        flap.real = 0.5f;
        return;
    }
    // 비행 이력은 높이와 회전각을 한 쌍씩 64틱 보존한다.
    const int before = v.i("flightHead");
    auto& history = v.data["flightHistory"];
    const bool first = history.list.size() != 128;
    history.type = Nbt::List;
    if (first) history.list.resize(128);
    const int begin = first ? 0 : (before + 1) & 63, end = first ? 64 : begin + 1;
    for (int i = begin; i < end; ++i) {
        auto& y = history.list[2*i];
        auto& angle = history.list[2*i+1];
        y.type = angle.type = Nbt::Double;
        y.real = v.pos[1];
        angle.real = mth::wrapDegrees(v.yaw);
    }
    v.data.set("flightHead", begin);
}

}  // namespace mc::entity
