#pragma once
#include "blocks.h"

namespace mc {

struct Camera;
class Game;
class DebugScreen;
class Gizmos;

struct DebugShapes {
    struct Nearby { int id; double bias; };
    struct Solid { Box box; std::uint8_t faces; };
    std::vector<Nearby> nearby;
    std::vector<Box> collisions;
    std::vector<int> states;
    std::vector<Solid> solids;
    int x = 0, y = 0, z = 0, epoch = -1;
    std::uint64_t revision = 0;
    std::int64_t updated = 0;
};

void debugShapes(Gizmos& gizmos, const Game& game, const Camera& camera, const DebugScreen& debug, float partial);

}  // namespace mc
