#include "entity_motion.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace mc::motion {

// Mth.atan2는 길이의 근삿값으로 표를 찾은 뒤 나머지 각만 더한다.
double atan2(double y, double x) {
    struct Trig { double angle, cosine; };
    static const auto table = [] {
        std::array<Trig, 257> t;
        for (std::size_t i = 0; i < t.size(); ++i) {
            const double a = std::asin(double(i) / 256);
            t[i] = {a, std::cos(a)};
        }
        return t;
    }();
    const double d = x * x + y * y;
    if (!std::isfinite(d)) return std::atan2(y, x);
    const bool negY = y < 0, negX = x < 0;
    if (negY) y = -y;
    if (negX) x = -x;
    const bool steep = y > x;
    if (steep) std::swap(x, y);
    std::uint64_t bits;
    std::memcpy(&bits, &d, sizeof(bits));
    bits = 6910469410427058090ULL - (bits >> 1);
    double r;
    std::memcpy(&r, &bits, sizeof(r));
    r *= 1.5 - 0.5 * d * r * r;
    x *= r, y *= r;
    constexpr double bias = 17592186044416.0, pi = 3.141592653589793;
    const double rounded = bias + y;
    std::memcpy(&bits, &rounded, sizeof(bits));
    const Trig t = table[std::uint32_t(bits)];
    const double s = y * t.cosine - x * (rounded - bias);
    double a = t.angle + (6 + s * s) * s * (1.0 / 6.0);
    if (steep) a = pi / 2 - a;
    if (negX) a = pi - a;
    return negY ? -a : a;
}

namespace {
struct Fields {
    int flags = entityField("AbstractArrow.ID_FLAGS"), ground = entityField("AbstractArrow.IN_GROUND"), pierce = entityField("AbstractArrow.PIERCE_LEVEL");
    int loyalty = entityField("ThrownTrident.ID_LOYALTY"), dangerous = entityField("WitherSkull.DATA_DANGEROUS");
    int hooked = entityField("FishingHook.DATA_HOOKED_ENTITY"), biting = entityField("FishingHook.DATA_BITING");
    int attached = entityField("FireworkRocketEntity.DATA_ATTACHED_TO_TARGET"), angled = entityField("FireworkRocketEntity.DATA_SHOT_AT_ANGLE");
    int shared = entityField("Entity.DATA_SHARED_FLAGS_ID"), hand = entityField("Avatar.DATA_PLAYER_MAIN_HAND");
    int health = entityField("LivingEntity.DATA_HEALTH_ID");
};

const Fields& fields() {
    static const Fields f;
    return f;
}

bool isArrow(std::string_view n) { return n == "minecraft:arrow" || n == "minecraft:spectral_arrow" || n == "minecraft:trident"; }
bool isWind(std::string_view n) { return n == "minecraft:wind_charge" || n == "minecraft:breeze_wind_charge"; }
double squared(const Double3& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }
Double3 plus(Double3 a, const Double3& b) { for (std::size_t i = 0; i < 3; ++i) a[i] += b[i]; return a; }
Double3 minus(Double3 a, const Double3& b) { for (std::size_t i = 0; i < 3; ++i) a[i] -= b[i]; return a; }
Double3 times(Double3 a, double k) { for (double& v : a) v *= k; return a; }
Double3 unit(Double3 a) {
    const double length = std::sqrt(squared(a));
    if (length < 1e-5f) return {};
    for (double& v : a) v /= length;
    return a;
}

}  // namespace

// Entity.setSynchronizedRandomSeed: 서버와 같은 난수를 쓴다
void syncRandom(LegacyRandom& random, const Entity& e, const MotionContext& c) {
    std::uint64_t low = 0;
    for (std::size_t i = 8; i < 16; ++i) low = low << 8 | e.uuid[i];
    random.setSeed(std::int64_t(low ^ std::uint64_t(c.gameTime)));
}

void projectileVelocity(Entity& e) {
    if (isArrow(entityType(e.type).name) && squared(e.motion) > 0) e.data[std::size_t(fields().ground)] = false;
}

void projectileData(Entity& e, int field) {
    if (entityType(e.type).name == "minecraft:fishing_bobber" && field == fields().biting && value<bool>(e, field))
        e.motion[1] = -0.4f * (e.hookRandom.nextFloat() * (1.0f - 0.6f) + 0.6f);
}

namespace {
// 자바 상수식은 라디안 변환 배율을 먼저 float로 반올림한다.
float angle(double y, double x) { return float(motion::atan2(y, x) * (180.0f / kPi)); }
float pitch(float x) { return std::clamp(std::fmod(x, 360.0f), -90.0f, 90.0f); }
float turn(float& old, float target, float rate) {
    if (std::abs(old) > 1e6f) old = std::fmod(old, 360.0f);
    while (target - old < -180) old -= 360;
    while (target - old >= 180) old += 360;
    return mth::lerp(rate, old, target);
}

// 화살은 현재 각도에서, 다른 던진 물체는 틱 시작 각도에서 따라간다.
void rotate(Entity& e, const Double3& v, bool arrow = false, bool reverse = false) {
    float x = arrow ? e.xRot : e.oldXRot, y = arrow ? e.yRot : e.oldYRot;
    e.xRot = pitch(turn(x, angle(v[1], std::sqrt(v[0] * v[0] + v[2] * v[2])), 0.2f));
    e.yRot = turn(y, reverse ? angle(-v[0], -v[2]) : angle(v[0], v[2]), 0.2f);
}

// ProjectileUtil 쪽은 이전 틱 각도 자체도 한 바퀴씩 돌린다.
void faceMovement(Entity& e, float rate) {
    const Double3& v = e.motion;
    if (squared(v) == 0) return;
    const float x = pitch(angle(std::sqrt(v[0] * v[0] + v[2] * v[2]), v[1]) - 90);
    e.xRot = pitch(turn(e.oldXRot, x, rate));
    e.yRot = turn(e.oldYRot, angle(v[2], v[0]) + 90, rate);
}

Box bounds(const Entity& e) {
    const EntitySize d = size(e);
    const double r = d.width * 0.5, bottom = e.pos[1] - (isWind(entityType(e.type).name) ? 0.15f : 0.0f);
    return {{e.pos[0] - r, bottom, e.pos[2] - r}, {e.pos[0] + r, bottom + d.height, e.pos[2] + r}};
}

Box grow(Box b, double k) {
    for (std::size_t i = 0; i < 3; ++i) b.min[i] -= k, b.max[i] += k;
    return b;
}

bool contains(const Box& b, const Double3& pos) {
    for (std::size_t i = 0; i < 3; ++i) if (pos[i] < b.min[i] || pos[i] >= b.max[i]) return false;
    return true;
}

constexpr double epsilon = 1e-7;
double intersection(const Box& b, const Double3& from, const Double3& diff, double t = 1) {
    const auto within = [&](std::size_t i, double u) {
        const double p = from[i] + u * diff[i];
        return b.min[i] - epsilon < p && p < b.max[i] + epsilon;
    };
    for (std::size_t i = 0; i < 3; ++i) {
        if (std::abs(diff[i]) <= epsilon) continue;
        const double u = ((diff[i] > 0 ? b.min[i] : b.max[i]) - from[i]) / diff[i];
        if (0 < u && u < t && within((i + 1) % 3, u) && within((i + 2) % 3, u)) t = u;
    }
    return t;
}

}  // namespace

Double3 shapeOffset(const BlockFacts& f, Int3 p) {
    if (!f.shapeOffset) return {};
    auto s = std::uint64_t(std::int32_t(unsigned(p[0]) * 3129871u)) ^ (std::uint64_t(p[2]) * 116129781ULL);
    s = (s * s * 42317861 + s * 11) >> 16;
    const auto sample = [&](int shift) { return double(float(s >> shift & 15) / 15.0f); };
    const double limit = f.maxHorizontalOffset;
    const auto side = [&](int shift) { return std::clamp((sample(shift) - 0.5) * 0.5, -limit, limit); };
    return {side(0), f.offset == 2 ? (sample(4) - 1) * f.maxVerticalOffset : 0, side(8)};
}

namespace {
// 블록 충돌은 투사체의 상자가 아니라 중심이 지나간 선분으로 찾는다.
bool blockHit(const MotionContext& c, const Double3& from, Double3& to) {
    const Double3 diff = minus(to, from);
    if (!c.blocks || squared(diff) < epsilon) return false;
    Int3 p{}, sign{};
    Double3 delta{}, t{};
    for (std::size_t i = 0; i < 3; ++i) {
        const double a = mth::lerp(-epsilon, from[i], to[i]), d = mth::lerp(-epsilon, to[i], from[i]) - a;
        p[i] = mth::floor(a);
        sign[i] = d > 0 ? 1 : d < 0 ? -1 : 0;
        delta[i] = d == 0 ? std::numeric_limits<double>::max() : sign[i] / d;
        t[i] = delta[i] * (d > 0 ? 1 - (a - p[i]) : a - p[i]);
    }
    const Double3 test = plus(from, times(diff, 0.001));
    for (;;) {
        const auto& f = (*c.blocks)[c.block(p[0], p[1], p[2])];
        const auto& boxes = c.blocks->shape(f.collision);
        if (!boxes.empty()) {
            const auto offset = shapeOffset(f, p);
            double hit = 1;
            for (Box b : boxes) {
                for (std::size_t i = 0; i < 3; ++i) b.min[i] += offset[i], b.max[i] += offset[i], b.min[i] += p[i], b.max[i] += p[i];
                if (contains(b, test)) { to = test; return true; }
                hit = intersection(b, from, diff, hit);
            }
            if (hit < 1) { to = plus(from, times(diff, hit)); return true; }
        }
        std::size_t axis = t[0] < t[1] ? 0 : 1;
        if (!(t[axis] < t[2])) axis = 2;
        if (!(t[axis] <= 1)) return false;
        p[axis] += sign[axis], t[axis] += delta[axis];
    }
}

int rootVehicle(const Entities& entities, const Entity* e) {
    for (int i = 0; i < 16 && e && e->rides(); ++i) e = entities.find(e->vehicle);
    return e ? e->id : Entity::kNobody;
}

bool alive(const Entity& e) {
    if (e.removed) return false;
    const auto& f = entityType(e.type).fields;
    const auto index = std::size_t(fields().health);
    return f.size() <= index || f[index].name != "LivingEntity.DATA_HEALTH_ID" || value<float>(e, fields().health) > 0;
}

bool entityHit(Entity& e, const MotionContext& c, Double3& to, bool arrow = false) {
    const auto& n = entityType(e.type).name;
    const bool trident = n == "minecraft:trident";
    if ((trident && e.dealtDamage) || c.entities.size() <= 1) return false;
    const Double3 diff = minus(to, e.pos);
    const double margin = std::clamp(float(e.age - 2) / 20, 0.0f, 0.3f);
    const int owner = e.leftOwner ? Entity::kNobody : rootVehicle(c.entities, c.entities.find(e.spawnData));
    const int pierce = arrow ? value<int>(e, fields().pierce) : 0;
    bool left = true;
    Box area = grow(bounds(e), 1);
    for (std::size_t i = 0; i < 3; ++i) area.min[i] += std::min(e.motion[i], 0.0), area.max[i] += std::max(e.motion[i], 0.0);
    struct Hit { int id; double distance; Double3 point; };
    std::vector<Hit> hits;
    c.entities.eachActor([&](const Entity& target) {
#if MC >= 260400  // 겨눌 수 없는 주인과 그 일행도 본다 (Projectile.isOutsideOwnerCollisionRange)
        if (owner != Entity::kNobody && left && rootVehicle(c.entities, &target) == owner) {
            const Box b = bounds(target);
            bool near = true;
            for (std::size_t i = 0; i < 3; ++i) if (area.max[i] <= b.min[i] || area.min[i] >= b.max[i]) near = false;
            if (near) left = false;
        }
#endif
        if (e.id == target.id || !alive(target)) return;
        const auto& name = entityType(target.type).name;
        if (!pickable(target) && !(n == "minecraft:fishing_bobber" && name == "minecraft:item")) return;
        if (isWind(n) && (isWind(name) || name == "minecraft:end_crystal")) return;
        const Box b = bounds(target);
        for (std::size_t i = 0; i < 3; ++i) if (area.max[i] <= b.min[i] || area.min[i] >= b.max[i]) return;
        if (owner != Entity::kNobody && rootVehicle(c.entities, &target) == owner) { left = false; return; }
        if (pierce > 0 && std::find(e.pierced.begin(), e.pierced.end(), target.id) != e.pierced.end()) return;
        double t = intersection(arrow ? b : grow(b, margin), e.pos, diff);
        if (arrow && t == 1 && margin > 0) {
            t = intersection(grow(b, margin), e.pos, diff);
            if (t < 1) {
                const Double3 outside = plus(e.pos, times(diff, t));
                Double3 center{};
                for (std::size_t i = 0; i < 3; ++i) center[i] = mth::lerp(0.5, b.min[i], b.max[i]);
                blockHit(c, outside, center);
                if (intersection(b, outside, minus(center, outside)) == 1) return;
            }
        }
        if (t < 1) {
            const auto point = plus(e.pos, times(diff, t));
            hits.push_back({target.id, squared(minus(arrow ? target.pos : point, e.pos)), point});
        }
    });
    e.leftOwner = left;
    if (hits.empty()) return false;
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.distance < b.distance; });
    if (trident) e.dealtDamage = true;
    if (pierce > 0) {
        for (const Hit& h : hits) {
            if (int(e.pierced.size()) >= pierce + 1) { e.removed = true; break; }
            e.pierced.push_back(h.id);
        }
        if (!e.removed) return false;
    }
    to = hits.front().point;
    return true;
}

void bubbles(Entity& e, const MotionContext& c, bool initial = false) {
    if (!c.blocks) return;
    const Box b = grow(bounds(e), initial ? 0.0 : -1e-5f);
    for (int z = mth::floor(b.min[2]); z <= mth::floor(b.max[2]); ++z)
        for (int y = mth::floor(b.min[1]); y <= mth::floor(b.max[1]); ++y)
            for (int x = mth::floor(b.min[0]); x <= mth::floor(b.max[0]); ++x) {
                const int id = c.block(x, y, z);
                const auto& type = c.blocks->type(id);
                if (type.name != "minecraft:bubble_column") continue;
                const auto& above = (*c.blocks)[c.block(x, y + 1, z)];
                const bool surface = above.fluid == Fluid::None && c.blocks->shape(above.collision).empty();
                const bool down = type.defaultState == id;
                double& v = e.motion[1];
                v += down ? -0.03 : surface ? 0.1 : 0.06;
                if (entityType(e.type).name == "minecraft:ender_pearl")
                    v = down ? std::max(surface ? -0.9 : -0.3, v) : std::min(surface ? 1.8 : 0.7, v);
            }
}

void arrowTick(Entity& e, const MotionContext& c, bool trident) {
    const auto& f = fields();
    int flags = value<int>(e, f.flags);
    bool& ground = std::get<bool>(e.data[std::size_t(f.ground)]);
    if (trident) {
        if (e.inGroundTime > 4) e.dealtDamage = true;
        const int loyalty = value<int>(e, f.loyalty);
        if (const auto* owner = c.entities.find(e.spawnData); owner && loyalty > 0 && (e.dealtDamage || (flags & 2))) {
            Double3 eye = owner->pos;
            const auto d = size(*owner);
            eye[1] += d.eyeHeight;
            const Double3 dir = minus(eye, e.pos);
            if (!alive(*owner) || (entityType(owner->type).name != "minecraft:player" && std::sqrt(squared(dir)) < d.width + 1.0)) {
                e.removed = true;
                return;
            }
            flags |= 2;
            e.data[std::size_t(f.flags)] = flags;
            e.pos[1] += dir[1] * 0.015 * loyalty;
            e.motion = plus(times(e.motion, 0.95), times(unit(dir), 0.05 * loyalty));
        }
    }
    const bool physics = !(flags & 2);
    if (physics && c.blocks) {
        const Int3 cell{mth::floor(e.pos[0]), mth::floor(e.pos[1]), mth::floor(e.pos[2])};
        const auto& facts = (*c.blocks)[c.block(cell[0], cell[1], cell[2])];
        const Double3 offset = shapeOffset(facts, cell);
        for (Box b : c.blocks->shape(facts.collision)) {
            for (std::size_t i = 0; i < 3; ++i) b.min[i] += offset[i], b.max[i] += offset[i], b.min[i] += cell[i], b.max[i] += cell[i];
            if (contains(b, e.pos)) { e.motion = {}; ground = true; break; }
        }
    }
    if (physics && ground) { ++e.inGroundTime; return; }
    e.inGroundTime = 0;
    const Double3 v = e.motion;
    if (e.inWater) e.motion = times(v, trident ? 0.99f : 0.6f);
    rotate(e, v, true, !physics);
    Double3 to = plus(e.pos, v);
    bool hit = false;
    if (physics) {
        hit = blockHit(c, e.pos, to);
        if (entityHit(e, c, to, !trident)) hit = false;
    }
    e.pos = to;
    if (!ground) bubbles(e, c);
    if (hit) {
        for (std::size_t i = 0; i < 3; ++i) {
            const double d = e.motion[i];
            e.pos[i] -= (d == 0 ? d : std::copysign(1.0, d)) * 0.05f;
        }
        ground = true;
        e.motion = {};
        e.data[std::size_t(f.flags)] = flags & ~1;
        e.data[std::size_t(f.pierce)] = 0;
        e.pierced.clear();
    }
    if (!e.inWater) e.motion = times(e.motion, 0.99f);
    if (physics && !ground && !noGravity(e)) e.motion[1] -= 0.05;
    updateFluids(e, c);
}

void spit(Entity& e, const MotionContext& c) {
    updateFluids(e, c);
    rotate(e, e.motion);
    bool air = !c.blocks;
    const Box b = bounds(e);
    for (int z = mth::floor(b.min[2]); !air && z <= mth::floor(b.max[2]); ++z)
        for (int y = mth::floor(b.min[1]); !air && y <= mth::floor(b.max[1]); ++y)
            for (int x = mth::floor(b.min[0]); !air && x <= mth::floor(b.max[0]); ++x)
                air = (*c.blocks)[c.block(x, y, z)].is(BlockFacts::Air);
    if (!air || e.inWater) { e.removed = true; return; }
    e.pos = plus(e.pos, e.motion);
    e.motion = times(e.motion, 0.99f);
    if (!noGravity(e)) e.motion[1] -= 0.06;
}

Double3 look(float yaw, float xRot) {
    const float y = -yaw * kDegToRad, x = xRot * kDegToRad;
    return {mth::sin(y) * mth::cos(x), -mth::sin(x), mth::cos(y) * mth::cos(x)};
}

void firework(Entity& e, const MotionContext& c) {
    updateFluids(e, c);
    const auto& f = fields();
    if (const auto* id = e.get<int>(f.attached)) {
        Entity* target = c.entities.find(*id);
        if (target && target->get<float>(f.health)) {
            Double3 hand{};
            if (value<int>(*target, f.shared) & 128) {
                const auto dir = look(target->yRot, target->xRot);
                for (std::size_t i = 0; i < 3; ++i) {
                    double& v = target->motion[i];
                    v += dir[i] * 0.1 + (dir[i] * 1.5 - v) * 0.5;
                }
                if (entityType(target->type).name == "minecraft:player") {
                    const auto rocket = [&](const char* slot) {
                        const auto it = target->equipment.find(slot);
                        return it != target->equipment.end() && it->second.item == "minecraft:firework_rocket";
                    };
                    const bool left = value<std::string>(*target, f.hand) == "left";
                    const bool offhand = rocket("offhand") && !rocket("mainhand");
                    hand = times(look(target->yRot + (left == offhand ? 80.0f : -80.0f), 0), 0.5);
                }
            }
            e.pos = plus(target->pos, hand);
            e.motion = target->motion;
        }
    } else {
        if (!value<bool>(e, f.angled)) {
            if (!e.horizontalCollision) e.motion[0] *= 1.15, e.motion[2] *= 1.15;
            e.motion[1] += 0.04;
        }
        const Double3 v = e.motion;
        move(e, c, v);
        e.motion = v;
    }
    rotate(e, e.motion);
}

void hook(Entity& e, const MotionContext& c) {
#if MC < 260400  // 26.4 는 입질이 물을 당길 때만 다시 맞춘다
    syncRandom(e.hookRandom, e, c);
#endif
    const bool wet = e.inWater;
    updateFluids(e, c);
    if (e.inWater && !wet && e.age > 1) {
        // 물에 들어갈 때 소리 높이에 float 2개, 물방울과 거품에 한 쌍당 double 5개를 쓴다.
        const int particles = int(std::ceil(1.0f + size(e).width * 20));
        for (int i = 0; i < 2 + 10 * particles; ++i) e.random.nextFloat();
    }
    const auto* owner = c.entities.find(e.spawnData);
    e.inGroundTime = e.onGround ? e.inGroundTime + 1 : 0;
    if (!owner || entityType(owner->type).name != "minecraft:player" || e.inGroundTime >= 1200) { e.removed = true; return; }
    const auto& f = fields();
    const int id = value<int>(e, f.hooked);
    const auto* caught = id > 0 ? c.entities.find(id - 1) : nullptr;
    const int x = mth::floor(e.pos[0]), y = mth::floor(e.pos[1]), z = mth::floor(e.pos[2]);
    float liquid = 0;
    if (c.blocks) {
        const auto& b = (*c.blocks)[c.block(x, y, z)];
        if (b.fluid == Fluid::Water) liquid = (*c.blocks)[c.block(x, y + 1, z)].fluid == Fluid::Water ? 1.0f : b.fluidHeight;
    }
    enum { Flying, Hooked, Bobbing };
    auto& v = e.motion;
    if (e.hookState == Flying) {
        if (caught) { v = {}; e.hookState = Hooked; return; }
        if (liquid > 0) { v[0] *= 0.3, v[1] *= 0.2, v[2] *= 0.3; e.hookState = Bobbing; return; }
        Double3 to = plus(e.pos, v);
        const bool hit = blockHit(c, e.pos, to);
        if (!entityHit(e, c, to) && hit) v = times(unit(v), squared(minus(to, e.pos)));
    } else if (e.hookState == Hooked) {
        if (caught && alive(*caught)) {
            e.pos = caught->pos;
            e.pos[1] += size(*caught).height * 0.8;
        } else if (id > 0) {
            e.hookState = Flying;
            e.data[std::size_t(f.hooked)] = 0;
        }
        return;
    } else {
        double force = e.pos[1] + v[1] - y - liquid;
        if (std::abs(force) < 0.01 && force != 0) force += std::copysign(0.1, force);
        v[0] *= 0.9, v[1] -= force * e.random.nextFloat() * 0.2, v[2] *= 0.9;
        if (liquid > 0 && value<bool>(e, f.biting)) {
#if MC >= 260400
            syncRandom(e.hookRandom, e, c);
#endif
            const float first = e.hookRandom.nextFloat();
            v[1] += -0.1 * first * e.hookRandom.nextFloat();
        }
    }
    if (!liquid && !e.onGround && !caught) v[1] -= 0.03f;
    move(e, c, v);
    bubbles(e, c);
    rotate(e, v);
    if (e.hookState == Flying && (e.onGround || e.horizontalCollision)) v = {};
    v = times(v, 0.92);
}
}  // namespace

// 붓질은 시선이 블록에 닿는 동안만 이어진다. 앞을 가리는 엔티티도 먼저 검사한다.
bool brushTarget(const Entity& e, const MotionContext& c) {
    static const std::string range = "minecraft:block_interaction_range";
    const double reach = std::clamp(e.attribute(range, 4.5), 0.0, 64.0);
    const float x = e.oldXRot * kDegToRad, y = -e.oldHeadYRot * kDegToRad, horizontal = mth::cos(x);
    auto eye = e.pos;
    eye[1] += size(e).eyeHeight;
    auto to = plus(eye, times({mth::sin(y) * horizontal, -mth::sin(x), mth::cos(y) * horizontal}, reach));
    if (!blockHit(c, eye, to)) return false;
    const auto ray = minus(to, eye);
    bool clear = true;
    c.entities.eachActor([&](const Entity& other) {
        if (clear && other.id != e.id && alive(other) && pickable(other) && intersection(bounds(other), eye, ray) < 1)
            clear = false;
    });
    return clear;
}

bool projectile(Entity& e, const MotionContext& c) {
    const auto& n = entityType(e.type).name;
    if (isArrow(n)) arrowTick(e, c, n == "minecraft:trident");
    else if (n == "minecraft:fishing_bobber") hook(e, c);
    else if (n == "minecraft:firework_rocket") firework(e, c);
    else if (n == "minecraft:llama_spit") spit(e, c);
    else if (n == "minecraft:eye_of_ender" || n == "minecraft:shulker_bullet") {
        updateFluids(e, c);
        e.pos = plus(e.pos, e.motion);
        if (n == "minecraft:shulker_bullet") {
            bubbles(e, c);
            faceMovement(e, 0.5f);
        }
    } else {
        const bool wind = isWind(n);
        const bool hurting = wind || n == "minecraft:fireball" || n == "minecraft:small_fireball" || n == "minecraft:dragon_fireball" || n == "minecraft:wither_skull";
        if (hurting) {
            const bool dangerous = n == "minecraft:wither_skull" && value<bool>(e, fields().dangerous);
            const float inertia = wind ? 1.0f : e.inWater ? 0.8f : dangerous ? 0.73f : 0.95f;
            e.motion = times(plus(e.motion, times(unit(e.motion), e.accelerationPower)), inertia);
        } else {
            const bool potion = n == "minecraft:splash_potion" || n == "minecraft:lingering_potion";
            const bool bottle = n == "minecraft:experience_bottle";
            if (!potion && !bottle && n != "minecraft:ender_pearl" && n != "minecraft:egg" && n != "minecraft:snowball" && n != "minecraft:ice_ball") return false;
            if (e.age == 1) bubbles(e, c, true);
            if (!noGravity(e)) e.motion[1] -= potion ? 0.05 : bottle ? 0.07 : 0.03;
            e.motion = times(e.motion, e.inWater ? 0.8f : 0.99f);
        }
        Double3 to = plus(e.pos, e.motion);
        blockHit(c, e.pos, to);
        entityHit(e, c, to);
        if (hurting) faceMovement(e, 0.2f);
        else rotate(e, e.motion);
        e.pos = to;
        bubbles(e, c);
        updateFluids(e, c);
    }
    return true;
}

}  // namespace mc::motion
