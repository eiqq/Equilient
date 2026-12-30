#pragma once
// 아이템, 블록, 글자를 모델로 그리는 곳 (ItemStackRenderState, BlockModelRenderState, TextFeatureRenderer)과 디스플레이 엔티티 (DisplayRenderer)
#include "block_entity_render.h"
#include "camera.h"
#include "entities.h"
#include "skins.h"
#include "textures.h"
#include "transient_blocks.h"

namespace mc {

// 자리(행렬의 넷째 열)에 차례로 더한 값들. Mat4::translate 와 곱셈은 열 셋을 z, y, x 차례로 더한다
struct PoseSteps {
    float add[12][4];
    int count = 0;
    bool whole = true;  // 거짓이면 이 방법으로 되풀이할 수 없다
    void op(const Mat4& m, float x, float y, float z);
    void apply(float (&at)[4]) const;
};

class ModelDrawer {
public:
    struct Assets {
        const Resources& resources;
        const Registries& registries;
        const Blocks& blocks;
        const BlockModels& blockModels;
        const ItemModels& itemModels;
        const Atlases& atlases;
        Textures& textures;
        FontManager& fonts;
        Font& font;
        const Language& language;
        std::filesystem::path data;  // 프로젝트의 data 폴더
    };
    ModelDrawer(gpu::Device& device, Assets assets);

    const EntityModels& models;
    Skins skins;
    const BlockEntityRenderer blockEntities;  // 상자, 머리, 방패처럼 코드가 그리는 모델도 여기 있다
    BlockEntityCallbacks callbacks;           // 그림 찾기, 보통 면, 글자. 엔티티와 블록 엔티티는 이것을 베껴 자기 것을 더한다. 그리는 곳은 aim 으로 정한다
    void aim(Features& out) { target = &out; }

    std::uint32_t edge = 0;  // 지금 그리는 물체의 발광 테두리 색 (ARGB). 0 이면 없다
    bool hollow = false;     // 블록은 테두리만 (BlockModelRenderState.submitOnlyOutline)
    MovingBlocks moving;    // 떨어지는 블록과 움직이는 피스톤
    bool improved = false;  // 개선된 투명도로 그린다. 비치는 블록의 금은 다른 그림을 쓴다
    std::uint32_t textBackground = 63u << 24;

    // glint: 이번 프레임의 반짝임 무늬 행렬
    void begin(double seconds, float glintSpeed);
    void item(Features& out, const ItemStack& stack, const ItemRender& item, const EntityPose& pose, int light, int overlay = kNoOverlay);
    void block(Features& out, int state, const EntityPose& pose, int light, int overlay = kNoOverlay, BlockDisplayContext context = BlockDisplayContext::Display);
    void crack(Features& out, int state, std::int64_t seed, const Float3& origin, int stage);  // 부서지는 블록의 금 0~9. origin: 카메라 기준 블록 자리(흔들림 포함)
    void outline(Features& out, const Float3& origin, const std::vector<Box>& shape, std::uint32_t argb, float width, bool afterTerrain);  // 조준한 블록의 테두리 (submitShapeOutline)
    void text(Features& out, const PreparedText& text, const Mat4& pose, int light, TextMode mode, Features::Phase phase);
    void image(Features& out, const std::string& id, const std::array<Float3, 4>& corners, const float (&uv)[4], Features::Phase phase);  // 그림 한 장. 지도(MapRenderer)와 같은 파이프라인
    // origin: 카메라 기준 엔티티 자리
    void display(Features& out, const Entity& e, const Camera& camera, const Float3& origin, float partial, int light, const ItemContext& context);
    bool translucent(int state);              // 비치는 면이 있는 블록인가 (BlockStateModel.hasMaterialFlag)
    // 블록 하나의 면들을 제 모서리에서 잰 것. 애드온이 세계에 그리는 블록(Gizmos::blocks)이 자리와 색만 바꿔 되풀이해 쓴다. 팩이 바뀔 때까지 그대로다
    struct Stamp {
        static constexpr int kBare = -2, kWet = -3;  // tint 의 다른 뜻: 코드가 그리는 면 (world.tint 가 칠하지 않는다) · 여기 든 유체의 면
        struct Face { BlockVertex at[4]; int side = -1, tint = -1; };  // side: 그쪽 이웃이 가리면 뺀다. tint: 색 칸. light 는 스스로 내는 빛
        struct Sheet { const gpu::Texture* texture; gpu::SamplerInfo sampler; bool clear; std::vector<Face> faces; };
        std::vector<Sheet> sheets;
        static std::uint32_t times(std::uint32_t a, std::uint32_t b) {  // 두 색을 칸마다 곱한다
            std::uint32_t out = 0;
            for (int bit = 0; bit < 32; bit += 8) out |= (a >> bit & 255) * (b >> bit & 255) / 255 << bit;
            return out;
        }
        static std::uint32_t rgba(std::uint32_t argb) { return (argb & 0xff00ff00u) | (argb >> 16 & 255) | (argb & 255) << 16; }  // BlockVertex 의 차례로 (메모리에 R, G, B, A)
    };
    const Stamp& stamp(int state);
    std::uint32_t hue(int state, int tint, BlockPos at) const;        // 그 자리에 놓인 블록에서 Face::tint 에 곱할 색 (BlockVertex 의 차례)
    bool covered(int state, int neighbor, int side, bool wet) const;  // 이웃이 이 블록의 그쪽 면을 가리는가. wet: 여기 든 유체의 면
    void resolve(const ItemStack& stack, ItemDisplayContext where, const ItemContext& context, ItemRender& into) const { a.itemModels.resolve(stack, where, context, into); }  // item 에 넘길 모델
    Box bounds(const ItemRender& item) const;  // ItemStackRenderState.getModelBoundingBox
    void upload();  // 렌더패스 밖에서, 글자를 다 다룬 뒤: 새로 붙은 글자를 올린다

    Mat4 glint(float scale) const;
    struct Still { long long reused = 0, made = 0, different = 0; } still;  // 다시 쓴 수, 새로 만든 수, 검사에서 달랐던 수

private:
    struct Page { gpu::TexturePtr texture; int revision = -1; };
    // 가만히 있는 디스플레이가 지난번에 낸 모델 하나. 카메라가 움직이면 자리만 달라지므로 자리와 빛만 새로 넣어 또 낸다.
    // steps: 자리에 차례로 더하던 값들. 합쳐 두면 반올림이 달라지므로 처음 셈한 차례 그대로 하나씩 더한다
    struct Kept {
        Features::Submit submit;
        Features::Phase phase;
        Features::Kind kind;
        bool far = false;     // 먼 것부터 그리는 단계
        Float3 center{};      // 거리를 재는 점
        int own = 0;          // 스스로 내는 빛
        bool shiny = false;   // 마법 부여 무늬는 프레임마다 흐른다
        PoseSteps steps;
        MeshInstance& mesh() { return submit.kept(); }
    };
    struct Recorder { std::vector<Kept> kept; PoseSteps steps; Mat4 pose; };
    struct Look {  // 디스플레이 하나의 모습. 내용이 그대로인 동안 다시 셈하지 않는다
        Uuid uuid{};
        int contents = -1, tags = -1, frame = 0;
        ItemRender item;
        bool fixed = false;  // item 이 바깥 사정과 상관없이 정해졌다
        int width = 0;       // 글자: 가장 긴 줄 (Display.TextDisplay.CachedInfo)
        struct Line { StyledText text; int width; PreparedText ready; std::uint32_t color = 0; int flags = -1; };  // ready: color 와 flags 로 늘어놓은 글자
        std::vector<Line> lines;
        PreparedText plate;               // 글자 뒤의 판
        std::uint32_t plateColor = 0;
        float yaw = 0, pitch = 0;
        Quat turn;
        Transform shape;
        Mat4 matrix;         // shape 의 행렬
        std::vector<Kept> kept;  // 비었으면 처음부터 만든다
        bool steady = false;     // 지난 프레임에도 이 모습이었다
        bool vain = false;       // 적어 봤지만 다시 쓸 수 없는 모델이었다
        // 위의 길로 못 하는 것(머리, 방패, 상자, 글자): 카메라까지 제자리면 낸 것을 통째로 또 낸다
        struct Whole { bool made = false; Float3 origin{}; int light = 0, skins = 0; std::uint32_t color = 0, plate = 0; std::vector<Features::Submit> submits; } whole;
    };
    gpu::Device& device;
    Assets a;
    Features* target = nullptr;
    std::vector<Page> pages;
    std::unordered_map<int, Look> looks;  // 엔티티 번호
    int frame = 0;
    Recorder* record = nullptr;
    std::unique_ptr<Features> scratch;  // 검사(MC_CHECK_STILL)에서 원래 길로도 만들어 볼 곳
    void keep(const RenderType& type, const MeshInstance& m, Features::Phase phase, Features::Kind kind, bool far, const Float3& center, int own, const PoseSteps& steps);
    void again(Features& out, Kept& k, const Float3& origin, int light) const;
    void compare(std::vector<Kept>& kept, std::vector<Kept>& fresh);
    std::vector<const ModelPart*> parts;
    struct Flat { QuadMesh solid, clear; const gpu::Texture* texture = nullptr; };  // 불투명한 면과 비치는 면
    std::unordered_map<const ItemGeometry*, Flat> flatItems;          // 처음 그릴 때 펴 둔다. 모델은 팩이 바뀔 때까지 그대로다
    std::unordered_map<int, std::pair<QuadMesh, bool>> flatBlocks;    // 블록 상태 -> 면, 비치는 면이 있는가
    std::unordered_map<int, Stamp> stamps;
    double millis = 0;
    int grass = -65281;  // 월드 밖에서의 풀 색 (GrassColor.getDefaultColor)

    int tint(const TintSource& t) const;  // BlockTintSource.color: 월드 밖에서의 색
    void faces(int state, const EntityPose& pose, int light, int overlay);  // 블록 모델의 보통 면
    RenderType textType(int page, bool colored, TextMode mode);
    void glow(Features& out, Features::Kind kind, const Mat4& pose, float distance, std::initializer_list<const QuadMesh*> meshes, const gpu::Texture* texture);
};

struct PoseSteps;
EntityPose layerPose(EntityPose pose, const ItemLayer& layer, bool leftHand, PoseSteps* steps = nullptr);  // LayerRenderState.applyTransform
EntityPose poseOf(const Mat4& matrix);                                         // 법선은 역행렬에서 구한다 (PoseStack.Pose.computeNormalMatrix)

}  // namespace mc
