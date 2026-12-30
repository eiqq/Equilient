#pragma once
// 구역(16x16x16)을 정점으로 바꾼다 (바닐라 SectionCompiler + ModelBlockRenderer + BlockModelLighter + FluidRenderer + VisGraph + 바이옴 색)
// 정점의 값과 순서가 바닐라와 바이트까지 같다 (dev/tools/oracle/Mesher.java, src/app/verify_mesher.cpp)
#include "matrix.h"
#include "version.h"
#include "world.h"

#include <cstring>
#include <functional>

namespace mc {

struct BlockVertex {  // DefaultVertexFormat.BLOCK (28바이트). 자리는 구역의 모서리 기준
    float x, y, z;
    std::uint32_t color;  // 메모리 순서 R, G, B, A
    float u, v;
    std::uint32_t light;  // UV2: 아래 16비트 블록빛, 위 16비트 하늘빛 (0~240)
};
static_assert(sizeof(BlockVertex) == 28);

#if MC >= 260400
// 26.4 의 지형은 정점 대신 면을 적고, 셰이더가 텍셀 버퍼에서 꺼내 편다 (SectionBufferBuilder, PulledFormats).
// 한 층의 버퍼는 면들과, 그 뒤에 면들이 번호로 나눠 쓰는 모양들(꼭짓점 넷씩)이다
struct BlockFace {
    std::uint32_t at;        // 구역 안의 자리 x, y, z 가 한 바이트씩: 15분의 1칸 단위에 7을 더한 것
    std::uint32_t color;     // 둘째 바이트부터 R, G, B
    std::uint32_t shade;     // 꼭짓점마다 밝기 한 바이트
    std::uint32_t light[2];  // 꼭짓점마다 블록빛, 하늘빛 한 바이트씩
    std::uint32_t shape;
    std::uint32_t unused[2];
};
struct ShapeCorner { float x, y, z, u, v, unused[3]; };
static_assert(sizeof(BlockFace) == 32 && sizeof(ShapeCorner) == 32);

// 면 하나의 네 꼭짓점. 자리는 셰이더처럼 모양의 자리에 면의 자리를 더한 것이다 (MeshData.decodeQuadCentroidsFromPerFaceData)
inline std::array<ShapeCorner, 4> cornersOf(const std::vector<BlockFace>& layer, std::size_t faces, std::size_t face) {
    std::array<ShapeCorner, 4> out;
    std::memcpy(out.data(), &layer[faces + std::size_t(layer[face].shape) * 4], sizeof out);
    const auto origin = [at = layer[face].at](int axis) { return float(int(at >> axis * 8 & 255) - 7) / 15.0f; };
    for (ShapeCorner& c : out) c.x += origin(0), c.y += origin(1), c.z += origin(2);
    return out;
}
#endif

struct FluidModel {  // 물과 용암의 그림. 층은 세 그림의 투명함에서 나온다 (FluidModel.bake)
    struct Uv { float u0 = 0, v0 = 0, u1 = 0, v1 = 0; };
    Layer layer = Layer::Solid;
    Uv still, flow, overlay;
    bool hasOverlay = false;  // 유리·얼음·잎에 닿은 옆면은 overlay 로 그린다 (물)
    bool tinted = false;      // 바이옴의 물 색을 곱한다 (물)
    bool faint = false;       // 세 그림이 모두 Sprite::faint 다
};

struct BiomeTint {
    enum Modifier { None, DarkForest, Swamp };
    int grass = 0, foliage = 0, dryFoliage = 0, water = 0;
    Modifier grassModifier = None;
};
// 바이옴 번호 순. 서버가 준 바이옴 내용과 리소스팩의 textures/colormap/{grass,foliage,dry_foliage}.png
std::vector<BiomeTint> loadBiomeTints(const Registries& registries, const Resources& resources);

struct SectionMesh {
    SectionPos at;
    std::array<std::vector<std::uint32_t>, 3> states;  // 요청한 때만, 면마다 한 칸
#if MC >= 260400
    std::array<std::vector<BlockFace>, 3> layers;    // [Layer]. 앞의 faces 개가 면이고 나머지는 모양이다 (ShapeCorner)
    std::array<std::uint32_t, 3> faces{};
#else
    std::array<std::vector<BlockVertex>, 3> layers;  // [Layer]. 네 점씩 한 면이고, 색인은 0 1 2 2 3 0
#endif
    std::vector<Float3> centers;                     // 반투명 면들의 가운데 (정렬용)
    std::uint64_t openFaces = 0;                     // 비트 [a + b*6]: a 면으로 들어와 b 면으로 나갈 수 있는가 (VisibilitySet)
    std::vector<BlockPos> blockEntities;             // 따로 그릴 블록 엔티티의 자리
    bool spots = false;                              // 비치는 층에 완전히 불투명한 점이 있을 수 있다 (유리의 테두리, 레드스톤 가루...)

    bool sees(Direction a, Direction b) const { return (openFaces >> (int(a) + int(b) * 6) & 1) != 0; }
    bool drawable() const { return !layers[0].empty() || !layers[1].empty() || !layers[2].empty(); }
};

// 반투명 면을 먼 것부터 그리는 색인. 바닐라가 만드는 색인 버퍼와 같은 바이트다 (점이 65536개 미만이면 16비트, 아니면 32비트)
// camera 는 구역 모서리 기준: float(카메라 - 구역 자리)
std::vector<std::uint8_t> sortedIndices(const std::vector<Float3>& centers, const Float3& camera);

class Mesher {
public:
    // 이 상태가 이 씨앗(BlockState.getSeed)에서 쓰는 모델 조각들을 out 뒤에 붙인다. 여러 스레드에서 불린다
    using ModelOf = std::function<void(int stateId, std::int64_t seed, std::vector<const ModelPart*>& out)>;
    struct Options {
        bool ambientOcclusion = true;  // 부드러운 조명
        bool cutoutLeaves = true;      // 거짓이면 잎을 불투명하게, 잎끼리 맞닿은 면은 빼고 그린다
        int biomeBlend = 2;            // 바이옴 색을 섞는 반지름 (0~7)
        // [상태] 어느 씨앗에서도 faces[6] 이 비어 있는가. 주면 사방이 막힌 블록은 모델을 묻지도 않는다 (땅속이 빨라진다). 비워 두면 늘 묻는다
        std::vector<bool> culledOnly;
    };

    Mesher(const Blocks& blocks, std::vector<BiomeTint> tints, ModelOf models, FluidModel water, FluidModel lava, Options options);
    void set(const Options& next) { options = next; }  // 만드는 스레드가 없을 때만

    SectionMesh build(const Region& region, bool states = false) const;  // 여러 스레드에서 한꺼번에 불러도 된다

    static std::int64_t seed(int x, int y, int z);  // Mth.getSeed

private:
    struct Job;
    const Blocks& blocks;
    std::vector<BiomeTint> tints;
    ModelOf models;
    FluidModel fluids[2];
    Options options;
    int waterState;
};

}  // namespace mc
