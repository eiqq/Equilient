#pragma once
#include "blocks.h"

#include <functional>

namespace mc {

struct Camera;
class Game;
class DebugScreen;
class Gizmos;

struct DebugShapes {
    struct Solid { Box box; std::uint8_t faces; };
    std::vector<int> states;
    std::vector<Solid> solids;
    int x = 0, y = 0, z = 0;
};

void debugShapes(Gizmos& gizmos, const Game& game, const Camera& camera, const DebugScreen& debug, const std::function<std::vector<Box>()>& obstacles);

}  // namespace mc
