#include "debug_shapes.h"
#include "debug_screen.h"
#include "entity_motion.h"
#include "gizmos.h"
#include "physics.h"
#include "raycast.h"

#include <algorithm>
#include <charconv>
#include <chrono>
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

}  // namespace

void debugShapes(Gizmos& out, const Game& game, const Camera& camera, const DebugScreen& debug, float) {
    using Id = DebugScreen::Id;
    if (debug.enabled(Id::VisualizeSolidFaces)) faces(out,game,camera.position);
}

}  // namespace mc
