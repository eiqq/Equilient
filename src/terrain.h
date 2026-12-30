#pragma once
// 지형: 구역을 메시로 만들고(다른 스레드), 보이는 구역만 골라 한꺼번에 그린다.
// 무엇을 어떤 순서로 그리는지는 바닐라 SectionOcclusionGraph, LevelRenderer, SectionRenderDispatcher 를 따른다.
// 그림이 같으면서 빠르게: 정점은 큰 버퍼에 모아 층마다 간접 그리기로 몰아 그리고, 카메라에 등을 돌린 면 묶음과 필요 없는 재정렬을 건너뛴다.
#include "camera.h"
#include "mesher.h"
#include "render_context.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <queue>
#include <array>
#include <deque>
#include <thread>

namespace mc {

class Gizmos;
class ModelDrawer;

class Terrain {
public:
    struct Options {
        int renderDistance = 8;    // 청크
        float fadeSeconds = 0.75f;  // 처음 나타날 때 서서히 (chunkSectionFadeInTime)
        bool facingCull = true;    // 팩이 지형 셰이더로 정점을 옮기면 꺼야 한다
    };
    Terrain(RenderContext& context, const World& world, const Mesher& mesher, int atlasWidth, int atlasHeight, Options options);
    ~Terrain();
    Terrain(const Terrain&) = delete;

    // 렌더패스 밖에서 프레임마다: 바뀐 구역을 다시 만들게 시키고, 다 된 것을 올리고, 보이는 것을 고른다. smartCull: 가려진 구역을 뺀다 (관전자가 블록 속이면 끈다)
    void setFade(float seconds) { options.fadeSeconds = seconds; }
    void update(World& world, const Camera& camera, double seconds, bool smartCull = true, int priority = 0, bool sorting = true, const Camera* other = nullptr, const Camera* inner = nullptr);
    void trackStates(bool on);
    void drawLayer(gpu::RenderPass& pass, int layer, const gpu::PipelinePtr& program) const;
    enum class View { Main, Secondary, Outer };
    void drawView(gpu::RenderPass& pass, View view, const gpu::PipelinePtr& solid, const gpu::PipelinePtr& cutout) const;
    void draw(Layer layer, gpu::RenderPass& pass, const gpu::Texture& atlas, const gpu::SamplerInfo& sampler, const gpu::Texture& lightmap, const char* pipeline = nullptr) const;  // pipeline: 다른 셰이더로 (개선된 투명도)

    bool empty(Layer layer) const { return batches[int(layer)].empty(); }  // update 다음에: 이번 프레임에 그릴 것이 없다
    bool faint() const { return !spots; }         // update 다음에: 보이는 비치는 면의 그림에 완전히 불투명한 점이 없다
    void clear();                                 // 차원이 바뀌었다
    bool busy() const { return pending != 0 || graphDirty || flooding || leftover; }  // 만드는 중인 구역이 있다
    bool shown(int x, int y, int z) const;        // 이 블록 자리의 구역이 만들어져서 30% 넘게 나타났는가 (엔티티를 그릴지 정한다)
    bool compiled(int x, int y, int z) const {    // 이 블록 자리의 구역을 그릴 준비가 됐나
        const Cell* c = cellAt(x >> 4, y >> 4, z >> 4);
        return c && c->state != Cell::Uncompiled;
    }
    std::function<void(SectionPos, std::int64_t startedNs)> rebuilt;  // 이 구역을 새로 만들어 올렸다. 만들기 시작한 때(steady_clock)
    template<class F> void visitBlockEntities(F visit) const {
        for (const auto i : visible) for (const auto p : cells[i].blockEntities) visit(p);
    }
    void debugOctree(Gizmos& gizmos, ModelDrawer& drawer, const Camera& camera) const;

    void debugCulling(Gizmos& gizmos, bool paths, bool faces) const;  // ChunkCullingDebugRenderer
    void trace(bool on) { graphDirty = graphDirty || (on && !tracing), tracing = on; }  // 위의 것을 그리려고 퍼진 길을 적어 둔다

    struct Stats { int visible = 0, reached = 0, quads = 0, commands = 0; std::size_t bytes = 0; int waiting = 0, idle = 0; };  // waiting, idle: 줄 선 일과 노는 작업자
    Stats stats();
    int drawn(const Camera& camera) const;        // F3 의 C: 앞의 수 (LevelExtractor.countRenderedSections)
#if MC >= 260400
    std::vector<std::pair<bool, std::uint32_t>> columns(const World& world) const;  // F3 의 chunk_section_status: 보이는가, 색. x 가 바깥, z 가 안쪽이고 한 변은 시야 x 2 + 1
#endif

private:
    struct Group { int facing = 6; std::uint32_t first = 0, count = 0; float plane = 0; };  // facing 6: 늘 그린다
    struct Built {  // 만드는 스레드가 내놓는 것
        std::size_t cell = 0;
        std::uint32_t version = 0;
        std::int64_t started = 0;
        SectionMesh mesh;
        std::vector<Group> groups[3];
        bool flat = false;  // 반투명 면이 모두 한 평면이라 순서가 상관없다
        std::vector<std::uint32_t> order;  // 반투명 면을 먼 것부터
        std::array<int, 3> side{2, 2, 2}, block{};  // 시켰을 때 카메라가 있던 쪽과 칸
        std::uint32_t turn = 0;            // 0 이 아니면 순서만 다시 셈한 것이다
        std::exception_ptr error;
    };
    using Centers = std::shared_ptr<const std::vector<Float3>>;
    struct Job {
        double distance;
        std::size_t cell;
        std::uint32_t version;
        std::shared_ptr<const Region> region;  // 비었으면 순서만 다시 셈한다
        SectionPos at;
        Double3 eye;
        Centers centers;
        std::uint32_t turn = 0;
        bool states = false;
        bool operator<(const Job& o) const { return distance > o.distance; }
    };
    struct Cell {
        SectionPos at{INT_MIN, INT_MIN, INT_MIN};
        enum State : std::uint8_t { Uncompiled, Empty, Compiled } state = Uncompiled;
        bool dirty = true, flat = false, playerChanged = false, spots = false;
        std::uint32_t version = 0;
        std::uint64_t openFaces = 0;
        double since = 0;  // 처음 나타난 때. 0 이면 아직
        gpu::Arena::Piece vertices[3], order;
#if MC >= 260400
        std::array<std::uint32_t, 3> faces{};  // vertices 의 앞쪽이 면이다 (SectionMesh::faces)
#endif
        std::vector<Group> groups[3];
        Centers centers;
        std::array<int, 3> side{2, 2, 2};  // 마지막으로 정렬했을 때 카메라가 어느 쪽이었나 (TranslucencyPointOfView)
        std::uint32_t sortAsked = 0, sortTaken = 0;
        std::vector<BlockPos> blockEntities;
    };
    struct Node { std::uint32_t seen = 0; std::uint8_t from = 0, went = 0; std::uint16_t step = 0; };
    // 카메라에서 뚫린 면을 따라 퍼뜨려 보이는 구역을 찾는 일 (SectionOcclusionGraph). 시야가 멀면 수십 ms 가 걸리므로 뒤에서 하고,
    // 그리는 스레드는 그동안 지난번 답을 쓴다 (바닐라도 그렇다). 아래의 것은 시킬 때와 받을 때만 그리는 스레드가 만진다
    struct Flood {
        SectionPos center{INT_MIN, INT_MIN, INT_MIN};
        Double3 eye{};
        bool smartCull = true, tracing = false;
        std::uint32_t turn = 0, epoch = 0;
        std::vector<std::uint64_t> open;  // 구역마다: 열린 면 36비트와 kLoaded, kEmpty, kKnown
        std::vector<Node> nodes;
        std::vector<SectionPos> queue, reached, emptied;
    };
    static constexpr std::uint64_t kLoaded = 1ull << 36, kEmpty = 1ull << 37, kKnown = 1ull << 38;  // kKnown: 빈 구역이라고 이미 적어 두었다
    struct Batch { int page, order; int first, count; };  // order: 색인 버퍼. -1 이면 공용
    struct Entry { std::size_t batch; VkDrawIndexedIndirectCommand command; };
#if MC >= 260400
    struct Instance { std::int32_t at[3]; float seen; std::int32_t starts[2]; };  // CHUNK_DATA_INSTANCED. starts: 버퍼에서 면들과 모양들이 시작하는 텍셀
#else
    struct Instance { std::int32_t at[3]; float seen; };
#endif

    RenderContext& gfx;
    const Mesher& mesher;
    Options options;
    int atlasWidth, atlasHeight, grid, height, bottom;
    std::vector<Cell> cells;
    std::vector<std::uint64_t> known;  // 칸마다: 만든 구역이면 열린 면, 빈 구역이면 kKnown. 시야 전체를 훑을 때 큰 cells 를 건드리지 않으려고 따로 둔다
    std::uint32_t epoch = 0;
    mutable std::uint32_t treeEpoch = 0;
    mutable std::vector<std::array<int,8>> tree;  // F3에서만 필요하다. 음수는 구역, 양수는 자식 가지
    gpu::Arena vertexArena, orderArena;
    bool tracking = false;
    std::vector<gpu::BufferPtr> statePages;
    gpu::Buffer& statePage(int page);
    void bindStates(gpu::RenderPass&, int page) const;
    std::vector<std::size_t> reached, visible;  // 가까운 것부터
    std::size_t resortAt = 0;                   // 정렬을 돌아가며 볼 차례
    SectionPos center{INT_MIN, INT_MIN, INT_MIN};
    std::array<int, 3> eighth{INT_MIN, INT_MIN, INT_MIN}, sortedAt{INT_MIN, INT_MIN, INT_MIN};
    bool graphDirty = true, lastSmartCull = true, moved = true;
    std::chrono::steady_clock::time_point floodAt{};
    bool leftover = false;  // 보이는데 아직 시키지 않은 구역이 남았다
    bool spots = false;     // 보이는 구역 가운데 SectionMesh::spots 인 것이 있다
    bool uploaded = false;  // 이번 프레임에 올린 것이 있다 (장벽은 다 올린 다음에 한 번만)
    double now = 0;
    Stats last;
    struct Ortho;
    std::unique_ptr<Ortho[]> ortho;
    std::vector<Batch> batches[3];
    // 프레임마다 다시 쓰는 메모리
    std::vector<Instance> instances;
    std::vector<Entry> entries[3];
    std::vector<VkDrawIndexedIndirectCommand> all;
    std::vector<Job> wanted, urgent;
    gpu::Slice commands, sections, uniform, quadIndices;
    gpu::PipelinePtr pipelines[3];

    std::vector<std::thread> workers;
    std::mutex lock;
    std::condition_variable wake;
    std::priority_queue<Job> jobs;
    std::vector<Built> done;
    std::deque<Built> ready;   // 다 됐지만 아직 올리지 않은 것. 한 프레임에 몰아 올리지 않는다
    bool stopping = false;
    int pending = 0, working = 0;
    bool tracing = false;
    std::vector<Node> traced;  // 지난번에 퍼진 길. 자리는 cells 와 같다
    std::uint32_t tracedEpoch = 0;

    Flood flood;
    std::thread flooder;
    std::condition_variable floodWake;
    enum class FloodState { Idle, Asked, Ready } floodState = FloodState::Idle;  // lock 이 지킨다
    bool flooding = false;     // 시켜 두고 아직 받지 않았다
    std::uint32_t floodTurn = 0;

    void work();
    Built build(const Job& job);
#if MC >= 260400
    static std::vector<Group> groupByFacing(std::vector<BlockFace>& layer, std::size_t faces, std::vector<std::uint32_t>& states);
#else
    static std::vector<Group> groupByFacing(std::vector<BlockVertex>& vertices, std::vector<std::uint32_t>& states);
#endif
    std::size_t indexOf(int x, int y, int z) const;
    Cell* cellAt(int x, int y, int z);
    const Cell* cellAt(int x, int y, int z) const { return const_cast<Terrain*>(this)->cellAt(x, y, z); }
    void touchViews(const Cell& c, bool mesh);
    void reset(Cell& c);
    void take(Built& b);
    void moveTo(const SectionPos& center);
    void floodLoop();
    void spread(Flood& f) const;
    void startFlood(const World& world, const Camera& camera, bool smartCull);
    void takeFlood(const World& world);
    static std::vector<std::uint32_t> farFirst(const std::vector<Float3>& centers, const SectionPos& at, const Double3& eye);
    static std::array<int, 3> sideOf(const SectionPos& eye, const SectionPos& at);
    void resort(const Camera& camera);
    void buildCommands(const Camera& camera, bool sorting);
    void issue(gpu::RenderPass& pass, const std::vector<Batch>& list) const;
};

}  // namespace mc
