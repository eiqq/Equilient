#include "debug_shapes.h"
#include "debug_screen.h"
#include "entity_motion.h"
#include "gizmos.h"
#include "physics.h"
#include "raycast.h"

#include <algorithm>
#include <charconv>
#include <optional>
#include <tuple>

namespace mc {
namespace {

Box expand(Box b, double amount) {
    for (int i = 0; i < 3; ++i) b.min[i] -= amount, b.max[i] += amount;
    return b;
}

Box shift(Box b, BlockPos p, const Double3& offset) {
    const int cell[] = {p.x, p.y, p.z};
    for (int i = 0; i < 3; ++i) {
        b.min[i] = (b.min[i] + offset[i]) + cell[i];
        b.max[i] = (b.max[i] + offset[i]) + cell[i];
    }
    return b;
}

void faces(Gizmos& out, const Game& g, const Double3& eye) {
    auto& cache = out.shapes;
    const int x = mth::floor(eye[0]), y = mth::floor(eye[1]), z = mth::floor(eye[2]);
    bool changed = cache.states.empty() || x != cache.x || y != cache.y || z != cache.z;
    cache.x = x, cache.y = y, cache.z = z;
    cache.states.resize(13*13*13);
    int i = 0;
    for (int k = z-6; k <= z+6; ++k) for (int j = y-6; j <= y+6; ++j) for (int h = x-6; h <= x+6; ++h) {
        const int state = g.world.block(h,j,k);
        changed |= cache.states[i] != state;
        cache.states[i++] = state;
    }
    if (changed) {
        cache.solids.clear();
        i = 0;
        for (int k = z-6; k <= z+6; ++k) for (int j = y-6; j <= y+6; ++j) for (int h = x-6; h <= x+6; ++h) {
            const auto& f = g.blocks[cache.states[i++]];
            if (!f.sturdy) continue;
            const auto offset = motion::shapeOffset(f,{h,j,k});
            for (const auto& b : g.blocks.shape(f.outline))
                cache.solids.push_back({expand(shift(b,{h,j,k},offset),.002), f.sturdy});
        }
    }
    // RectGizmo의 면 순서와 감기는 방향을 지킨다.
    constexpr int corners[6][4] = {{0,1,5,4},{2,6,7,3},{0,2,3,1},{4,5,7,6},{0,4,6,2},{1,3,7,5}};
    for (const auto& s : cache.solids) {
        const auto point = [&](int n) -> Double3 {
            return {n&1 ? s.box.max[0] : s.box.min[0], n&2 ? s.box.max[1] : s.box.min[1], n&4 ? s.box.max[2] : s.box.min[2]};
        };
        for (int d : {4,3,5,2,0,1}) if (s.faces & (1 << d)) {
            const auto& q = corners[d];
            out.quad(point(q[0]),point(q[1]),point(q[2]),point(q[3]),0x80ff0000u);
        }
    }
}

// ---- 몸을 받치는 블록 (SupportBlockRenderer) ----
void highlight(Gizmos& out, const Game& g, BlockPos p, double offset, std::uint32_t color) {  // 옅은 것은 블록의 자리, 진한 것은 부딪히는 모양
    const double x = p.x - 2 * offset, y = p.y - 2 * offset, z = p.z - 2 * offset, size = 1 + 4 * offset;
    out.cuboid({{x, y, z}, {x + size, y + size, z + size}}, 0x66000000u | (color & 0xffffffu));
    RayContext nobody;
    nobody.bottom = -1e300;
    for (const Box& b : nobody.collision(g.blocks, p, g.world.block(p.x, p.y, p.z), false)) out.cuboid(b, color);
}

void support(Gizmos& out, const Game& g, BlockPos on, double feet, double bias, std::uint32_t color) {
    highlight(out, g, on, .02 + bias, color);
    const int block = g.blocks[g.world.block(on.x, on.y, on.z)].block;
    const bool tall = g.registries.tagged("minecraft:block", "fences", block) || g.registries.tagged("minecraft:block", "walls", block) || g.registries.tagged("minecraft:block", "fence_gates", block);
    const BlockPos legacy{on.x, tall ? on.y : mth::floor(feet - double(0.2f)), on.z};  // Entity.getOnPosLegacy
    if (legacy.y != on.y) highlight(out, g, legacy, .04 + bias, 0xff00ffffu);
}

bool touching(const Box& a, const Box& b) {
    for (int i = 0; i < 3; ++i) if (!(a.min[i] < b.max[i] && a.max[i] > b.min[i])) return false;
    return true;
}

std::optional<BlockPos> supportOf(const Game& g, const Entity& e) {  // Entity.checkSupportingBlock, CollisionGetter.findSupportingBlock
    if (!e.onGround) return std::nullopt;
    Box feet = entityBox(e);
    feet.max[1] = feet.min[1], feet.min[1] -= 1e-6;
    RayContext body;
    body.bottom = e.pos[1];
    std::optional<BlockPos> best;
    double nearest = 1e300;
    for (int y = mth::floor(feet.min[1]) - 1; y <= mth::floor(feet.max[1]); ++y)
        for (int z = mth::floor(feet.min[2]); z <= mth::floor(feet.max[2]); ++z)
            for (int x = mth::floor(feet.min[0]); x <= mth::floor(feet.max[0]); ++x) {
                const auto boxes = body.collision(g.blocks, {x, y, z}, g.world.block(x, y, z), false);
                if (std::none_of(boxes.begin(), boxes.end(), [&](const Box& b) { return touching(b, feet); })) continue;
                const double dx = x + .5 - e.pos[0], dy = y + .5 - e.pos[1], dz = z + .5 - e.pos[2], away = dx * dx + dy * dy + dz * dz;
                if (away < nearest || (away == nearest && std::tie(y, z, x) > std::tie(best->y, best->z, best->x))) best = BlockPos{x, y, z}, nearest = away;
            }
    return best;
}

void supports(Gizmos& out, const Game& g) {
    int x, y, z;
    if (g.playerPhysics && g.playerPhysics->supportingBlock(x, y, z)) support(out, g, {x, y, z}, g.playerPhysics->position.y, 0, 0xffff0000u);
    const Entity* watching = g.cameraEntity();
    if (!watching) return;
    const Box near = expand(entityBox(*watching), 16);
    static const int flags = entityField("Entity.DATA_SHARED_FLAGS_ID");
    g.entities.each([&](const Entity& e) {
        if (e.id == g.playerId || e.id == watching->id || e.removed || (motion::value<int>(e, flags) & 32) || !touching(entityBox(e), near)) return;
        const auto on = supportOf(g, e);
        if (!on) return;
        char text[40];  // 겹친 상자가 깜박이지 않게 엔티티마다 조금씩 다르게. 자바의 String.valueOf(double).hashCode()
        std::uint32_t hash = 0;
        for (const char* c = text, *end = std::to_chars(text, text + sizeof text, e.id + 0.132453657, std::chars_format::fixed).ptr; c < end; ++c) hash = hash * 31 + std::uint8_t(*c);
        support(out, g, *on, e.pos[1], 0.02 * (std::int32_t(hash) % 1000) / 1000.0, 0xff00ff00u);
    });
}

}  // namespace

void debugShapes(Gizmos& out, const Game& game, const Camera& camera, const DebugScreen& debug, const std::function<std::vector<Box>()>& obstacles) {
    using Id = DebugScreen::Id;
    if (debug.enabled(Id::VisualizeCollisionBoxes) && obstacles) for (const Box& b : obstacles()) out.cuboid(b, 0xffffffffu);
    if (debug.enabled(Id::VisualizeEntitySupportingBlocks)) supports(out, game);
    if (debug.enabled(Id::VisualizeSolidFaces)) faces(out,game,camera.position);
}

}  // namespace mc
