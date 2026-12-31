#pragma once
// 엔티티, 아이템, 글자를 모아서 바닐라 순서대로 그린다 (SubmitNodeCollection + FeatureRenderDispatcher + RenderTypeFeatureRenderer).
// 좌표는 카메라가 원점인 세계 방향이고, 카메라 회전은 그릴 때 DynamicTransforms 로 건다.
#include "quad.h"
#include "render_context.h"

namespace mc {

constexpr int kNoOverlay = 10 << 16;   // OverlayTexture.NO_OVERLAY
constexpr int kFullBright = 15728880;  // 하늘 15, 블록 15

class PipelineName {  // 같은 이름은 같은 주소. 프레임마다 수천 번 베끼고 견주므로 글자를 들고 다니지 않는다
public:
    enum class Shape : std::int8_t { Unknown, Quads, Lines, Triangles, Strip };
    PipelineName() : name(none()) {}
    PipelineName(const char* s) : name(intern(s)) {}
    PipelineName(std::string_view s) : name(intern(s)) {}
    PipelineName(const std::string& s) : name(intern(s)) {}
    const std::string& str() const { return name->text; }
    operator const std::string&() const { return name->text; }
    PipelineName& operator+=(const char* tail) { return *this = PipelineName(name->text + tail); }
    bool operator==(const PipelineName& o) const { return name == o.name; }
    Shape shape() const { return name->shape != Shape::Unknown ? name->shape : look(); }  // 무엇을 그리는 파이프라인인가
    bool blended() const { return shape(), name->blend; }
    bool writesDepth() const { return shape(), name->write; }
    float pull() const { return shape(), name->pull; }  // 겹치는 면이 이기도록 눈 쪽으로(1) 아주 조금 당기거나 뒤로(-1) 민다 (RenderTypes 의 setLayeringTransform)

private:
    struct Known { std::string text; mutable Shape shape = Shape::Unknown; mutable float pull = 0; mutable bool write = false, blend = false; };  // 처음 물을 때 찾아 둔다
    const Known* name;
    static const Known* intern(std::string_view s);
    static const Known* none() { static const Known* const empty = intern({}); return empty; }
    Shape look() const;
};

struct RenderType {
    PipelineName pipeline;                  // "item_cutout"
    const gpu::Texture* texture = nullptr;  // Sampler0
    std::optional<gpu::SamplerInfo> sampler;  // 비어 있으면 그림의 것
    const gpu::Texture* glint = nullptr;    // GlintSampler
    const gpu::Texture* mask = nullptr;     // DissolveMaskSampler (죽는 드래곤)
    const gpu::Texture* second = nullptr;   // Sampler1 에 덧씌움(overlay) 대신 넣을 그림 (엔드 차원문)
    Mat4 textureMatrix;
    bool sort = false;                      // sortOnUpload: 먼 면부터
    bool pulled = false;                    // 갑옷의 glint. 같은 파이프라인이라도 갑옷처럼 눈 쪽으로 당겨 그린다 (LayeringTransform)
    int vertexSize = 36;
    bool operator==(const RenderType& o) const;
};

// 미리 펴 둔 모델 하나. 그릴 때는 행렬과 색만 곱해 GPU 메모리에 바로 쓴다 (정점의 값은 QuadWriter 로 쓴 것과 비트까지 같다)
struct QuadMesh {
    struct Face { float x[4], y[4], z[4], uv[8]; std::uint8_t direction, emission; std::int16_t tint; std::uint32_t pad[3]; };
    std::vector<Face> faces;
    mutable int stored = -1;  // 마지막으로 쓴 MeshBank 에서의 번호. 그림을 그리는 곳(Renderer)마다 저장소가 따로라, 그 저장소의 것일 때만 믿는다
    mutable std::uint32_t bank = 0, id = 0;  // 그 저장소의 이름 · 처음 쓸 때 받는 이 모델의 번호 (주소는 없어진 뒤 다시 쓰인다)
    void add(const Quad& q);
    std::size_t bytes(int vertexSize = 36) const { return faces.size() * 4 * std::size_t(vertexSize); }
};
struct MeshInstance {
    static constexpr int kTints = 12;
    const QuadMesh* mesh = nullptr;
    Mat4 pose;
    std::uint32_t normals[6]{};       // [Direction] packNormal
    std::uint32_t tints[kTints]{};    // ARGB. 넘는 칸은 흰색
    int light = 0, overlay = kNoOverlay;
    // 정점마다 36바이트. 20(자리, 무늬)과 24(자리, 무늬, 0번 색)도 된다. to 는 16의 배수. stream: 읽지 않을 GPU 메모리에 쓴다
    void write(std::uint8_t* to, bool stream, int vertexSize = 36) const;
};
std::uint32_t packNormal(const Float3& n);

class MeshBank;

class Features {
public:
    enum Phase { Solid, Shadows, TranslucentModels, NameTags, Texts, TranslucentCustom, ShapeOutlines, TranslucentBlocksAndItems, BreakingOverlay, WaterMask, AfterTerrain, Outline, SeeThrough, kPhases };
    enum Kind { Shadow, Flame, Model, Text, Leash, Item, Custom, BlockModel, MovingBlock, Particle, ShapeOutline, Foreground };  // 같은 단계 안에서 그리는 순서 (FeatureRendererType 번호)
    enum Stage { Opaque, Clear, ClearItems, LateClear, Outlines, OnTop, Mixed, Mask, DepthModels, kStages };                                // 렌더러가 부르는 묶음: 지형 앞, 비치는 지형 앞 둘(그 사이에 F3+B 의 선), 비치는 지형 뒤, 외곽선 그림, 맨 위. 개선된 투명도에서는 비치는 것을 모두 Mixed 에, 배의 물막이를 Mask 에 모은다

    // 물체 하나의 정점을 모은다. 투명한 단계(TranslucentModels, TranslucentBlocksAndItems, SeeThrough)는 distanceSq 가 먼 것부터 그린다
    class Submit {
    public:
        std::vector<std::uint8_t>& vertices(const RenderType& type);  // 이 렌더 타입의 정점을 이어 붙일 곳
        std::vector<MeshInstance> instances() const { return used ? parts[0].meshes : std::vector<MeshInstance>(); }  // 검사용
        std::vector<MeshInstance>& meshes(const RenderType& type);     // 미리 펴 둔 모델을 이어 붙일 곳
        MeshInstance& mesh(const RenderType& type) { return meshes(type).emplace_back(); }  // 하나만. 받은 것을 채운다
        MeshInstance& kept() { return parts[0].meshes[0]; }              // mesh 로 하나만 넣은 것
        RenderType& type() { return parts[0].type; }
        template <class F> void types(F f) { for (std::size_t i = 0; i < used; i++) f(parts[i].type); }

    private:
        friend class Features;
        struct Part { RenderType type; std::vector<std::uint8_t> data; std::vector<MeshInstance> meshes; };  // 둘 중 하나만 쓴다
        std::vector<Part> parts;  // 앞의 used 개만 쓴다. 나머지는 다음 프레임에 다시 쓸 메모리다
        std::size_t used = 0;
        Phase phase = Solid;
        int order = 0;
        Part& next(const RenderType& type);
        Kind kind = Custom;
        int material = 0;
        bool front = false;
        float distanceSq = 0;
    };

    // order: SubmitNodeCollector.order. 작은 것부터 단계 전체를 끝내고 다음 번호로 넘어간다 (몸 0, 겹쳐 입는 층 1...)
    Submit& submit(Phase phase, Kind kind, float distanceSq = 0, int order = 0);
    SceneLook* scene = nullptr;
    int material = 0;
    bool foreground = false;  // 화면 앞의 표시물을 모으는 동안만
    // 부르는 쪽이 들고 있는 것을 또 낸다. 이번 프레임을 다 그릴 때까지 살아 있어야 한다
    void again(Phase phase, Kind kind, Submit& s, float distanceSq) { s.kind = kind, s.front = foreground, s.material = material, s.distanceSq = distanceSq, submits[0][phase].push_back(&s); }
    std::size_t count() const { return taken; }                                           // submit 을 부른 수
    std::vector<Submit> since(std::size_t before) const;                                  // count 가 before 이던 때부터 낸 것의 사본. replay 로 또 낸다
    void replay(std::vector<Submit>& all) { for (Submit& s : all) s.front = foreground, submits[s.phase == SeeThrough ? 0 : s.order][s.phase].push_back(&s); }  // 이번 프레임을 다 그릴 때까지 살아 있어야 한다
    void prepare(bool mixed = false, bool separate = false);                                                     // 렌더패스 밖에서: 순서를 정하고 정점을 올린다. mixed: 개선된 투명도 (차례가 상관없다)
    enum Subset { All, Surfaces, Details };
    // oit: 비어 있지 않으면 그 단계(depth_bounds, transmittance, accumulate)의 셰이더로 그린다
    void draw(Stage stage, gpu::RenderPass& pass, RenderContext& gfx, const Mat4& view, const char* oit = nullptr, Subset subset = All) const;
    template<class F> void visitModels(F visit) const {  // prepare 때 이미 올린 사각형만
        for (Stage stage : {Opaque, DepthModels})
            for (const Draw& d : draws[stage])
                if (d.shape == Shape::Quads && (d.kind == Model || d.kind == Item || d.kind == BlockModel || d.kind == MovingBlock))
                    if constexpr (std::is_invocable_v<F, const RenderType&,float,gpu::Slice,gpu::Slice,int,int>)
                        visit(d.type,d.pull,d.buffer,d.indices.buffer ? d.indices : device.quadIndices(d.vertices/4),d.vertices/4*6,d.material);
                    else visit(d.type, d.pull, d.buffer, d.indices.buffer ? d.indices : device.quadIndices(d.vertices / 4), d.vertices / 4 * 6);
    }
    void clear();
    bool empty(Stage stage) const { return draws[stage].empty(); }
    bool faint(Stage stage) const;  // 그림자와 옅은 선뿐이라 어느 조각의 알파도 252 를 넘지 않는다. 셰이더가 바닐라일 때의 이야기다
    std::string summary() const;  // 무엇이 몇 점 그려졌는가 (살펴볼 때)
    // 검사용: 넣은 것을 f(번호, 단계, 종류, 거리, 렌더 타입, 정점) 으로 하나씩
    template <class F> void inspect(F f) const {
        for (const auto& [order, lists] : submits)
            for (int phase = 0; phase < kPhases; phase++)
                for (const Submit* s : lists[std::size_t(phase)])
                    for (std::size_t i = 0; i < s->used; i++) {
                        const Submit::Part& p = s->parts[i];
                        std::vector<std::uint8_t> bytes = p.data;
                        for (const MeshInstance& m : p.meshes) {
                            const std::size_t at = bytes.size();
                            bytes.resize(at + m.mesh->bytes(p.type.vertexSize));
                            m.write(&bytes[at], false, p.type.vertexSize);
                        }
                        f(order, Phase(phase), s->kind, s->distanceSq, p.type, bytes);
                    }
    }
    const gpu::Texture* overlay = nullptr;  // Sampler1 의 보통 그림
    MeshBank* bank = nullptr;               // 있으면 모델은 GPU 가 편다. 없으면 CPU 가

    explicit Features(gpu::Device& device) : device(device) {}

private:
    using Shape = PipelineName::Shape;
    using List = std::vector<Submit*>;
    struct Draw { RenderType type; Shape shape; Kind kind; float pull = 0; bool models = true; std::vector<const Submit::Part*> parts; std::size_t size = 0; gpu::Slice buffer, indices; int vertices = 0, first = -1, material = 0; };  // indices: 줄을 세운 것만
    gpu::Device& device;
    std::map<int, std::array<List, kPhases>> submits;  // order 순
    std::vector<std::unique_ptr<Submit>> pool;         // 앞의 taken 개를 이번 프레임이 쓴다
    std::size_t taken = 0;
    mutable std::unordered_map<const std::string*, gpu::PipelinePtr> pipelines;  // 이름의 주소로 찾는다
    mutable std::unordered_map<const char*, std::unordered_map<const std::string*, gpu::PipelinePtr>> oitPipelines;  // 개선된 투명도의 단계마다
    std::vector<float> keys;
    std::vector<std::uint32_t> sequence;
    std::vector<Draw> draws[kStages];

    List receivers;
    List kinds[Foreground + 1];  // 종류별로 나눠 담을 때 쓰는 메모리

    void arrange(List& list, bool ordered, std::vector<Draw>& out);
    void sort(Draw& d);
};

void farthestFirst(const std::vector<float>& distances, std::vector<std::uint32_t>& sequence);  // 0 이상인 거리의 번호를 먼 것부터. 같은 거리는 넣은 차례대로 (stable_sort 와 같은 답)

// 정점 쓰기 (DefaultVertexFormat.ENTITY: 위치, 색, UV0, 덧씌움, 빛, 법선)
class QuadWriter {
public:
    QuadWriter(const Mat4& pose);
    Float3 normal(Direction direction) const;
    void quad(std::vector<std::uint8_t>& out, const Quad& q, std::uint32_t argb, int light, int overlay) const;
    void vertex(std::vector<std::uint8_t>& out, const Float3& position, std::uint32_t argb, float u, float v, int overlay, int light, const Float3& normal) const;  // 이미 변환된 값

private:
    Mat4 pose;
    float normals[9];
};

int lightWithEmission(int light, int emission);
inline std::uint32_t multiply(std::uint32_t a, std::uint32_t b) {  // ARGB.multiply
    std::uint32_t o = 0;
    for (int s = 0; s < 32; s += 8) o |= ((a >> s & 255) * (b >> s & 255) / 255) << s;
    return o;
}
float distanceSqOf(const Mat4& pose, const Float3& origin = {});

}  // namespace mc
