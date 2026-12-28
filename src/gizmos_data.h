#pragma once
#include <cstdint>

namespace mc::gizmo_data {
struct Stroke { std::uint32_t rgba; float width; };
extern const Stroke neighbor, grid, cell, major, section, body, saddle, eyes, dragon, dot, arrow;
extern const float eyePad, seatHeight, nearPlane, faceYaw[6], partSize[8][2];
extern const int edges[12][2];
}  // namespace mc::gizmo_data
