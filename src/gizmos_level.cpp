#include "gizmos.h"

#include "debug_screen.h"
#include "game.h"

namespace mc {

void Gizmos::level(const Game& game, ModelDrawer& drawer, const DebugScreen& debug, double seconds) {
    using Id = DebugScreen::Id;
    const auto& world = game.world;
    const int cx = mth::floor(eye[0]), cy = mth::floor(eye[1]), cz = mth::floor(eye[2]);
    if (debug.enabled(Id::VisualizeWaterLevels)) {
        if (const auto* me = game.entities.find(game.playerId)) {
            const int px = mth::floor(me->pos[0]), py = mth::floor(me->pos[1]), pz = mth::floor(me->pos[2]);
            const auto& r = game.registries;
            const bool still = r.tagged("minecraft:fluid", "water", r.id("minecraft:fluid", "water"));
            const bool flow = r.tagged("minecraft:fluid", "water", r.id("minecraft:fluid", MC >= 260400 ? "water" : "flowing_water"));
            for (int z = pz - 10; z <= pz + 10; ++z) for (int y = py - 10; y <= py + 10; ++y) for (int x = px - 10; x <= px + 10; ++x) {
                const auto& b = game.blocks[world.block(x, y, z)];
                if (b.fluid != Fluid::Water || !(b.is(BlockFacts::FluidSource) ? still : flow)) continue;
                const float h = game.blocks[world.block(x, y + 1, z)].fluid == b.fluid ? 1.f : b.fluidHeight;
                cuboid({{float(x) + .01f, float(y) + .01f, float(z) + .01f}, {float(x) + .99f, float(y) + h, float(z) + .99f}}, 0x2600ff00, true);
                label(drawer, {x + .5, double(y) + h, z + .5}, b.fluidAmount, 0xff000000);
            }
        }
    }
    if (debug.enabled(Id::VisualizeHeightmap)) {
        constexpr std::uint32_t colors[] = {0xff00b200, 0xff00007f, 0xff004c4c, 0xff007f7f};
        constexpr int offsets[] = {1, 3, 4, 5};
        for (int i = (cx >> 4) - 2; i <= (cx >> 4) + 2; ++i) for (int j = (cz >> 4) - 2; j <= (cz >> 4) + 2; ++j) {
            if (!world.loaded(i, j)) continue;
            for (int h = 0; h < 4; ++h) for (int x = i * 16; x < i * 16 + 16; ++x) for (int z = j * 16; z < j * 16 + 16; ++z) {
                const float y = float(world.heightAt(World::Height(h), x, z)) + float(offsets[h]) * .09375f;
                cuboid({{float(x) + .25f, y, float(z) + .25f}, {float(x) + .75f, y + .09375f, float(z) + .75f}}, colors[h], true);
            }
        }
    }
    const bool block = debug.enabled(Id::VisualizeBlockLightLevels), sky = debug.enabled(Id::VisualizeSkyLightLevels);
    if (block || sky) {
        for (int z = cz - 10; z <= cz + 10; ++z) for (int y = cy - 10; y <= cy + 10; ++y) for (int x = cx - 10; x <= cx + 10; ++x) {
            if ((x == cx - 10 || !(x & 15)) && (y == cy - 10 || !(y & 15)) && (z == cz - 10 || !(z & 15))) {
                const int type = world.skySection({x >> 4, y >> 4, z >> 4});
                const Double3 p{(x & ~15) + 8., (y & ~15) + 8., (z & ~15) + 8.};
                if (type < 0) label(drawer, p, "n/a", 0xffff0000, 4.8f);
                else label(drawer, p, type, 0xffff0000, 4.8f);
            }
            if (sky) {
                const int n = world.skyLight(x, y, z);
                if (n != 15) label(drawer, {x + .5, y + .25, z + .5}, n, 0xff0000ffu | (unsigned(n) * 17 << 8));
            }
            if (block) {
                const int n = world.blockLight(x, y, z);
                const unsigned red = 170 + unsigned(float(n) / 15 * 85);
                if (n) label(drawer, {x + .5, y + .5, z + .5}, n, 0xff000000u | (red << 16) | (unsigned(n) * 17 << 8));
            }
        }
    }
    if (debug.enabled(Id::VisualizeSkyLightSections)) {
        if (const auto* me = game.entities.find(game.playerId)) {
            if (lightEpoch != game.epoch || seconds - lightTime > .5) {
                lightSections(game, me->pos);
                lightTime = seconds, lightEpoch = game.epoch;
            }
            for (const auto& e : lightEdges) line(e.from, e.to, e.color);
            for (const auto& f : lightFaces) quad(f.p[0], f.p[1], f.p[2], f.p[3], f.color);
        }
    } else lightEpoch = -1;
}

void Gizmos::lightSections(const Game& game, const Double3& center) {
    // 반 초마다 두 부피의 겉면과 이어진 모서리만 다시 구한다.
    lightEdges.clear(), lightFaces.clear();
    constexpr int n = 21;
    const int x0 = (mth::floor(center[0]) >> 4) - 10, y0 = (mth::floor(center[1]) >> 4) - 10, z0 = (mth::floor(center[2]) >> 4) - 10;
    std::int8_t cells[n][n][n];
    for (int z = 0; z < n; ++z) for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x)
        cells[z][y][x] = std::int8_t(game.world.skySection({x0 + x, y0 + y, z0 + z}));
    for (int type = 0; type <= 1; ++type) {
        const std::uint32_t color = type ? 0x1f3f1f00u : 0x3fffff00u;
        for (int axis = 0; axis < 3; ++axis) {
            const auto full = [&](int a, int b, int c) {
                if (std::min({a, b, c}) < 0 || std::max({a, b, c}) >= n) return false;
                const int state = axis == 0 ? cells[c][b][a] : axis == 1 ? cells[b][a][c] : cells[a][c][b];
                return state >= 0 && state <= type;
            };
            const auto point = [&](int a, int b, int c) -> Double3 {
                return {(x0 + (axis == 0 ? a : axis == 1 ? c : b)) * 16., (y0 + (axis == 0 ? b : axis == 1 ? a : c)) * 16.,
                        (z0 + (axis == 0 ? c : axis == 1 ? b : a)) * 16.};
            };
            for (int a = 0; a <= n; ++a) for (int b = 0; b <= n; ++b) {
                int start = -1;
                for (int c = 0; c <= n; ++c) {
                    const bool here = full(a, b, c);
                    if (here != full(a, b, c - 1)) {
                        LightFace face{{point(a,b,c), point(a+1,b,c), point(a+1,b+1,c), point(a,b+1,c)}, color};
                        if (here) std::swap(face.p[1], face.p[3]);
                        lightFaces.push_back(face);
                    }
                    const bool left = full(a-1,b,c), down = full(a,b-1,c), corner = full(a-1,b-1,c);
                    const bool edge = (here != corner) != (left != down) || (here == corner && down == left && here != left);
                    if (edge && start < 0) start = c;
                    if (!edge && start >= 0) {
                        lightEdges.push_back({point(a,b,start), point(a,b,c), color | 0xff000000u});
                        start = -1;
                    }
                }
            }
        }
    }
}

}  // namespace mc
