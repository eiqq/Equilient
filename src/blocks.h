#pragma once
// 블록 상태마다의 사실: 빛, 가림, 충돌, 유체, 색. 모두 data/blocks.tsv (dev/tools/oracle/Blocks.java 가 진짜 바닐라에서 뽑은 것)
#include "quad.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace mc {

enum class Fluid : std::uint8_t { None, Water, Lava };

struct TintSource {
    enum Kind : std::uint8_t { Constant, Grass, Foliage, DryFoliage, Water } kind = Constant;
    int value = -1;  // Constant 면 색(ARGB), 아니면 바이옴 색을 물어볼 자리의 y 차이
};

struct BlockDye {  // 애드온이 정한 블록의 색 (world.tint)
    std::uint32_t color = 0;  // ARGB. 0 이면 게임대로
    bool whole = false;       // 게임이 물들이지 않는 블록이라 모든 면에 곱한다
    bool operator==(const BlockDye& o) const { return color == o.color && whole == o.whole; }
};
using Dyes = std::vector<BlockDye>;  // [상태]. 만든 뒤에는 바뀌지 않아 메시를 만드는 스레드가 함께 읽는다

struct Box { double min[3], max[3]; };  // 블록 하나가 0~1

struct BlockType {
    std::string name;  // "minecraft:stone"
    int firstState = 0, states = 0, defaultState = 0;
    float friction = 0, speedFactor = 0, jumpFactor = 0, bounceRestitution = 0, fallDistanceReduction = 0, destroyTime = 0;
    int blockEntity = -1;               // 놓이면 저절로 생기는 블록 엔티티의 종류 번호. 없으면 -1
    bool hasBlockEntity = false;        // EntityBlock 인가 (움직이는 피스톤은 참이지만 위의 값은 -1)
    std::vector<int> keepsEntityOf;     // 이 블록들에서 바뀌어 왔으면 블록 엔티티를 버리지 않는다 (구리 상자의 산화)
};

struct alignas(64) BlockFacts {
    enum Flag : std::uint32_t {  // Blocks.java 의 bits 순서
        Air = 1, SolidRender = 1 << 1, Emissive = 1 << 2, UsesLightShape = 1 << 3, LightShape = 1 << 4, FullCollision = 1 << 5, HasModel = 1 << 6, Solid = 1 << 7,
        Leaves = 1 << 8, FluidOverlay = 1 << 9, Ice = 1 << 10, BlocksFluidFlow = 1 << 11, LargeCollision = 1 << 12, Replaceable = 1 << 13, Suffocating = 1 << 14,
        ViewBlocking = 1 << 15, NeedsTool = 1 << 16, TerrainParticles = 1 << 17, FluidSource = 1 << 18, FluidFalling = 1 << 19, DynamicShape = 1 << 20,
        MotionBlocking = 1 << 21,  // 비가 멎는 높이(Heightmap MOTION_BLOCKING)를 정하는 블록
    };
    std::uint32_t flags = 0;
    float shade = 1;                          // 부드러운 그늘(AO)에 쓰는 밝기: 꽉 찬 블록 0.2, 나머지 1
    std::uint16_t block = 0;                  // 블록 번호
    std::uint8_t lightEmission = 0, lightDampening = 0;
    std::array<std::uint16_t, 6> face{};      // [방향] 가림 면 번호. 0 없음, 1 꽉 참
    std::array<std::uint16_t, 6> skipRow{};   // [방향] skipRendering 표의 줄. 0 이면 언제나 그린다
    std::uint16_t skipColumn = 0;
    std::uint16_t collision = 0, outline = 0, tint = 0;  // Blocks 의 표 번호. 모양은 흔들리기(offset) 전의 것
    std::uint8_t sturdy = 0;                  // 비트[방향]: 받쳐 주는 면인가 (isFaceSturdy)
    Fluid fluid = Fluid::None;
    std::uint8_t fluidAmount = 0;
    std::uint8_t offset = 0;                  // 자리마다 흔들림: 0 없음, 1 가로, 2 가로와 세로
    bool shapeOffset = false;                 // 충돌·외곽 모양도 흔들림을 따라간다
    std::array<std::int8_t, 3> seedFrom{};    // 모델 고르기 씨앗을 뽑는 자리 (문·침대의 반쪽은 나머지 반쪽의 자리)
    float fluidHeight = 0;
    float maxHorizontalOffset = 0, maxVerticalOffset = 0;

    bool is(Flag f) const { return (flags & f) != 0; }
    bool lightPermeable() const { return !is(SolidRender) || lightDampening == 0; }
    int lightFace(int direction) const { return is(LightShape) ? face[std::size_t(direction)] : 0; }  // LightEngine.getOcclusionShape
};

constexpr int kSteps[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};  // Direction 순서
constexpr int opposite(int direction) { return direction ^ 1; }

std::array<double, 3> blockOffset(const BlockFacts& f, int x, int y, int z);  // 자리마다의 흔들림 (BlockState.getOffset)

class Blocks {
public:
    explicit Blocks(const std::filesystem::path& tsv);

    int size() const { return int(states.size()); }
    const BlockFacts& operator[](int state) const { return states[std::size_t(state)]; }
    const BlockType& type(int state) const { return types[states[std::size_t(state)].block]; }
    int defaultState(std::string_view block) const;  // 없으면 예외
    int fluidBlock(int state) const;  // 이 칸에 든 유체를 블록으로 적은 상태 (FluidState.createLegacyBlock). 계단이나 해초에 든 물은 water 의 처음 상태다

    const std::vector<Box>& shape(int id) const { return shapes[std::size_t(id)]; }             // BlockFacts::collision, outline
    const std::vector<TintSource>& tints(int id) const { return tintLists[std::size_t(id)]; }  // BlockFacts::tint, 색 칸 순서
    bool tinted(const BlockFacts& f, int index) const {  // 게임이 이 색 칸에 색을 곱하는가
        const auto& list = tints(f.tint);
        return unsigned(index) < list.size() && (list[std::size_t(index)].kind != TintSource::Constant || list[std::size_t(index)].value != -1);
    }

    bool shouldRenderFace(const BlockFacts& self, const BlockFacts& neighbor, int direction, bool cutoutLeaves = true) const;  // Block.shouldRenderFace
    bool facesOcclude(int a, int b) const { return merge[std::size_t(a) * faces.size() + std::size_t(b)] != 0; }              // Shapes.faceShapeOccludes
    bool occludesFluid(int face, int direction, float height) const;  // FluidRenderer.isFaceOccludedByState (그 방향으로 나가는 유체를 막는가)

    float dayShade[6]{}, netherShade[6]{};  // CardinalLighting DEFAULT, NETHER
    struct AoFace { int corners[4]; int weights[4][8]; int vertex[4]; };
    AoFace ao[6]{};                         // BlockModelLighter.AdjacencyInfo, AmbientVertexRemap

    std::vector<BlockType> types;  // 블록 번호 순

private:
    struct Face { double y = 0, x = 0, z = 0; };  // 위아래 면으로서 꽉 찼는가(1), 옆면으로서 바닥부터 빈틈없이 막는 높이
    std::vector<BlockFacts> states;
    std::vector<std::vector<Box>> shapes;
    std::vector<std::vector<TintSource>> tintLists;
    std::vector<Face> faces;
    std::vector<std::uint8_t> hide, merge, skip;  // 참거짓 표
    std::size_t skipColumns = 0;
    int water = 0, lava = 0;
};

}  // namespace mc
