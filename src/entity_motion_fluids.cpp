#include "entity_motion.h"

#include <algorithm>

namespace mc::motion {
namespace {

double lengthSq(const Double3& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }
Double3 normal(Double3 v) {
    const double length = std::sqrt(lengthSq(v));
    if (length < 1e-5f) return {};
    for (double& a : v) a /= length;
    return v;
}

struct Current {
    Double3 sum{};
    int count = 0;

#if MC >= 260400
    void add(Double3& total, double scale, bool player) const {
        if (!count || lengthSq(sum) < 1e-5f) return;
        const Double3 push = player ? sum : normal(sum);
        for (std::size_t i = 0; i < 3; ++i) total[i] += (player ? push[i] * (1.0 / count) : push[i]) * scale;
    }
#else
    void apply(Entity& e, double scale, bool player) const {
        if (!count || lengthSq(sum) < 1e-5f) return;
        // 플레이어에게는 평균 유속, 나머지에는 일정한 세기로 힘을 준다.
        Double3 push = player ? sum : normal(sum);
        if (player) for (double& v : push) v *= 1.0 / count;
        for (double& v : push) v *= scale;
        constexpr double minimum = 0.0045000000000000005;
        if (std::abs(e.motion[0]) < 0.003 && std::abs(e.motion[2]) < 0.003 && std::sqrt(lengthSq(push)) < minimum) {
            push = normal(push);
            for (double& v : push) v *= minimum;
        }
        for (std::size_t i = 0; i < 3; ++i) e.motion[i] += push[i];
    }
#endif
};

Double3 flow(const MotionContext& c, int x, int y, int z, const BlockFacts& s) {
    Double3 v{};
    bool down = false;
    for (int face : {2, 5, 3, 4}) {
        const int dx = kSteps[face][0], dz = kSteps[face][2];
        const auto neighbor = [&](int h) -> const BlockFacts& { return (*c.blocks)[c.block(x + dx, h, z + dz)]; };
        const auto& side = neighbor(y);
        if (s.is(BlockFacts::FluidFalling) && !down) {
            const auto solid = [&](const BlockFacts& b) { return b.fluid != s.fluid && !b.is(BlockFacts::Ice) && (b.sturdy & (1 << face)); };
            down = solid(side) || solid(neighbor(y + 1));
        }
        float d = 0;
        if (side.fluid == s.fluid) d = s.fluidHeight - side.fluidHeight;
        else if (side.fluid == Fluid::None && !side.is(BlockFacts::BlocksFluidFlow)) {
            const auto& below = neighbor(y - 1);
            if (below.fluid == s.fluid) d = s.fluidHeight - (below.fluidHeight - 0.8888889f);
        }
        if (d != 0) v[0] += float(dx) * d, v[2] += float(dz) * d;
    }
    if (down) v = normal(v), v[1] -= 6;
    return normal(v);
}

bool pushes(const Entity& e, const std::string& name) {
    const bool arrow = name == "minecraft:arrow" || name == "minecraft:spectral_arrow" || name == "minecraft:trident";
    return pushedByFluid(e) && !(arrow && value<bool>(e, entityField("AbstractArrow.IN_GROUND"))) &&
           !(name == "minecraft:drowned" && (value<int>(e, entityField("Entity.DATA_SHARED_FLAGS_ID")) & 16));
}

}  // namespace

void updateFluids(Entity& e, const MotionContext& c) {
    const auto& name = entityType(e.type).name;
#if MC >= 260400  // 앞에서 닿았던 유체는 한 번 더 남아 0 을 더한다 (EntityFluidInteraction.Tracker.reset, -0 이 0 이 된다)
    const bool before = e.inWater || e.inLava;
    const auto dry = [&] { if (before && pushes(e, name)) for (double& v : e.motion) v += 0.0; };
#else
    const auto dry = [] {};
#endif
    e.inWater = e.inLava = e.eyeInWater = false;
    e.waterDepth = e.lavaDepth = 0;
    if (!c.blocks) return dry();
    const auto dimensions = size(e);
    const double radius = dimensions.width * 0.5;
    const bool wind = name == "minecraft:wind_charge" || name == "minecraft:breeze_wind_charge";
    const double bottom = e.pos[1] - (wind ? 0.15f : 0.0f), eye = e.pos[1] + dimensions.eyeHeight;
    const double top = bottom + dimensions.height - 0.001;
    double low = bottom + 0.001;
    if (const Entity* v = e.vehicle >= 0 ? c.entities.find(e.vehicle) : nullptr) {
        const auto& vehicle = entityType(v->type).name;
        if ((vehicle.find("_boat") != vehicle.npos || vehicle.find("_raft") != vehicle.npos) && v->boatStatus != 1 && v->boatStatus != 2) {
            low = std::max(low, v->pos[1] + size(*v).height);
            if (low >= top) return dry();
        }
    }
    const int x0 = mth::floor(e.pos[0] - radius + 0.001), x1 = int(std::ceil(e.pos[0] + radius - 0.001)) - 1;
    const int y0 = mth::floor(low), y1 = int(std::ceil(top)) - 1;
    const int z0 = mth::floor(e.pos[2] - radius + 0.001), z1 = int(std::ceil(e.pos[2] + radius - 0.001)) - 1;
    // 주변 청크가 빠졌으면 한쪽으로만 흐르는 일이 없게 유체 판정도 건너뛴다.
    if (c.loaded) for (int x = (x0 - 1) >> 4; x <= (x1 + 1) >> 4; ++x)
        for (int z = (z0 - 1) >> 4; z <= (z1 + 1) >> 4; ++z)
            if (!c.loaded(x * 16, z * 16)) return dry();
    const bool pushed = pushes(e, name);
    Current water, lava;
    for (int x = x0; x <= x1; ++x) for (int y = y0; y <= y1; ++y) for (int z = z0; z <= z1; ++z) {
        const auto& b = (*c.blocks)[c.block(x, y, z)];
        if (b.fluid == Fluid::None) continue;
        const auto& above = (*c.blocks)[c.block(x, y + 1, z)];
        const double level = double(y) + (above.fluid == b.fluid ? 1.0f : b.fluidHeight);
        if (level < low) continue;
        const bool wet = b.fluid == Fluid::Water;
        double& depth = wet ? e.waterDepth : e.lavaDepth;
        depth = std::max(depth, level - bottom);
#if MC >= 260400
        if (wet) e.waterTop = float(y) + (above.fluid == b.fluid ? 1.0f : b.fluidHeight);
#endif
        const double camera = b.is(BlockFacts::FluidSource) && (above.sturdy & 1) ? y + 1.0 : level;
        if (wet && x == mth::floor(e.pos[0]) && z == mth::floor(e.pos[2]) && y <= eye && eye <= camera) e.eyeInWater = true;
        if (!pushed) continue;
        // 얕은 물에서는 이 칸까지 만난 최대 수심을 쓰므로 순회 순서가 중요하다.
        auto& current = wet ? water : lava;
        auto velocity = flow(c, x, y, z, b);
        if (depth < 0.4) for (double& a : velocity) a *= depth;
        for (std::size_t i = 0; i < 3; ++i) current.sum[i] += velocity[i];
        ++current.count;
    }
    e.inWater = e.waterDepth > 0;
    e.inLava = e.lavaDepth > 0;
    const bool player = name == "minecraft:player";
#if MC >= 260400  // EntityFluidInteraction.applyCurrentsTo: 두 유체의 물살을 더한 다음 한 번 민다
    if (!pushed || !(before || e.inWater || e.inLava)) return;
    Double3 push{};
    water.add(push, 0.014, player);
    lava.add(push, c.fastLava ? 0.007 : 0.0023333333333333335, player);
    constexpr double minimum = 0.0045000000000000005;
    const double x = e.motion[0] + push[0], z = e.motion[2] + push[2], strength = std::sqrt(lengthSq(push));
    if (x * x + z * z < 9e-6 && strength > 1e-5f && strength < minimum) {
        push = normal(push);
        for (double& v : push) v *= minimum;
    }
    for (std::size_t i = 0; i < 3; ++i) e.motion[i] += push[i];
#else
    if (e.inWater) water.apply(e, 0.014, player);
    if (e.inLava) lava.apply(e, c.fastLava ? 0.007 : 0.0023333333333333335, player);
#endif
}

}  // namespace mc::motion
