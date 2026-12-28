#pragma once
// 모델이 만들고 지형·아이템이 그리는 면 (바닐라 BakedQuad, BlockStateModelPart)
#include <optional>
#include <vector>

namespace mc {

struct Sprite;  // atlas.h

enum class Direction { Down, Up, North, South, West, East };  // 바닐라 번호 순서
enum class Layer { Solid, Cutout, Translucent };              // ChunkSectionLayer

struct Quad {
    float pos[4][3] = {};  // 블록 하나가 0~1
    float uv[4][2] = {};   // 아틀라스 좌표 0~1
    Direction direction = Direction::Down;
    std::optional<Direction> shadeDirection;  // 있으면 밝기는 이 방향으로 셈한다 (shadeDirectionOverride)
    const Sprite* sprite = nullptr;
    Layer layer = Layer::Solid;  // 아이템으로 그릴 때는 Translucent 인지만 본다
    int tintIndex = -1;
    int lightEmission = 0;
};

struct ModelPart {
    std::vector<Quad> faces[7];  // [방향]: 그 방향 이웃이 가리면 안 그린다, [6]: 늘 그린다
    bool ambientOcclusion = true;
    const Sprite* particle = nullptr;
};

}  // namespace mc
