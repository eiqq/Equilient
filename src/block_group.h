#pragma once
// 애드온이 한 번 만들어 두고 계속 그리는 블록 묶음 (Lua 의 client.blocks 와 w:blocks). 도면처럼 수십만 개를 놓는 쓰임이다
//   BlockGroup: 어느 자리에 무엇이 있는가. Lua 의 손잡이와 이어져 있고 그래픽 카드는 모른다
//   GroupMeshes: 그것을 16칸 구역마다 정점으로 펴서 올려 둔 것. 바뀐 구역만 다시 펴고, 다 편 다음에는 프레임마다 보이는 구역만 골라 한꺼번에 그린다
#include "camera.h"
#include "mesher.h"
#include "render_context.h"
#include "world.h"

#include <climits>
#include <map>
#include <memory>
#include <tuple>
#include <unordered_map>

namespace mc {

class ModelDrawer;

class BlockGroup {
public:
    static constexpr int kReach = 4096;  // 자리는 -4096 부터 4095 까지. 정점의 자리를 실수로 적어도 틈이 벌어지지 않는 거리다
    struct Section {
        std::array<std::uint16_t, 4096> states{};  // [cellIndex]. 0 이면 비었다
        int count = 0;
        std::uint64_t changed = 0;                 // 이 안이나, 옆 구역의 맞닿은 블록이 마지막으로 바뀐 때의 revision
    };
    int count() const { return blocks; }
    int sectionCount() const { return int(sections.size()); }
    const Section* find(SectionPos at) const;  // 블록이 하나도 없는 구역은 없다
    int get(BlockPos p) const {
        const Section* s = find({p.x >> 4, p.y >> 4, p.z >> 4});
        return s ? s->states[std::size_t(cellIndex(p.x, p.y, p.z))] : 0;
    }
    void set(BlockPos p, int state);  // 0 이면 뺀다
    void clear() { sections.clear(), recent = {}, blocks = 0, revision++; }

private:
    friend class GroupMeshes;
    std::unordered_map<std::int64_t, Section> sections;       // [SectionPos::node()]
    mutable std::pair<std::int64_t, const Section*> recent{};  // 이어진 자리를 차례로 놓는 동안 다시 찾지 않게
    int blocks = 0;
    std::uint64_t revision = 0;                               // 무엇이든 바뀔 때마다 하나씩 커진다
};

class GroupMeshes {
public:
    explicit GroupMeshes(gpu::Device& d) : device(d) {}
    void begin();  // 프레임마다 처음에. 버려졌거나 오래 그리지 않은 묶음의 그래픽 메모리를 돌려준다
    // 이번 프레임에 그릴 것을 적어 둔다. bottom, top: 보일 층 (양 끝도 보인다)
    void place(ModelDrawer& drawer, const std::shared_ptr<BlockGroup>& group, const Double3& at, std::uint32_t argb, int bottom, int top, bool through);
    // 렌더패스 밖에서, 다 적은 뒤에: 바뀐 구역을 펴고(한 프레임에 2 ms 까지) 그릴 것을 고른다. 그릴 곳을 비트 [벽 너머 * 2 + 비치는가]로 준다
    unsigned prepare(const Camera& camera);
    void draw(gpu::RenderPass& pass, RenderContext& gfx, const Mat4& view, bool through, bool clear) const;  // 파이프라인은 부르는 쪽이 정해 둔다

private:
    static constexpr std::uint32_t kMostFaces = 1u << 21;  // 묶음 모두가 올려 둘 수 있는 면. 235 MB
    static constexpr int kWhole = INT_MIN;
    struct Batch { int sheet; gpu::Arena::Piece piece; std::array<std::uint32_t, 17> layers; };  // layers[y]: 구역의 그 층이 시작하는 면
    struct Mesh { std::uint64_t made = 0; std::vector<Batch> batches; };                         // made: 편 때의 revision
    struct Part { bool used = true; std::unordered_map<std::int64_t, Mesh> meshes; };            // [SectionPos::node()]
    struct Sheet { const gpu::Texture* texture; gpu::SamplerInfo sampler; bool clear; };
    struct Built {  // 묶음 하나를 편 것
        std::weak_ptr<BlockGroup> group;
        gpu::Arena arena;
        std::vector<Sheet> sheets;
        std::map<int, Part> parts;                                     // kWhole: 구역 전체. 층 * 2 + 면의 방향: 그 층에서 잘라 볼 때만 드러나는, 옆 층에 가려져 있던 면
        std::vector<std::tuple<double, int, std::int64_t>> queue;      // 다시 펼 것: 거리의 음수, parts 의 열쇠, 구역. 가까운 것이 뒤에 있다
        std::map<std::pair<int, int>, std::uint32_t> hues;             // [상태, 색 칸]. 이 색들로 폈다
        std::shared_ptr<const Dyes> dyes;                              // 그때의 world.tint 와 바이옴
        int biome = -1;
        std::uint64_t revision = 0;                                    // queue 를 정한 때의 것. 0 이면 다시 정한다
        std::uint32_t faces = 0, lacking = ~0u;                        // 올려 둔 면 · 자리가 없어 못 올린 것 가운데 가장 작은 것의 면
        const BlockGroup* source = nullptr;                            // 이번 프레임에 놓였으면
        Double3 at{};                                                  // 그 처음 자리. 바이옴의 색과 가까운 차례를 정한다
        double seen = 0;
    };
    struct Placed { Built* built; std::shared_ptr<BlockGroup> group; Double3 at; std::uint32_t argb; int bottom, top; bool through; };
    struct Pile { std::vector<BlockVertex> points; std::array<std::uint32_t, 17> layers{}; std::uint32_t faces() const { return std::uint32_t(points.size() / 4); } };
    struct Call { gpu::Slice points, commands; int count, largest; const gpu::Texture* texture; gpu::SamplerInfo sampler; Float4 color; Float3 offset; bool through, clear; };
    gpu::Device& device;
    ModelDrawer* drawer = nullptr;
    double now = 0;
    std::vector<std::unique_ptr<Built>> built;
    std::size_t turn = 0;     // 다음에 펼 차례인 묶음. 하나가 시간을 다 쓰지 않게 돌아간다
    std::vector<Placed> placed;
    std::vector<Call> calls;
    std::vector<Pile> piles;  // [Built::sheets]. 펴는 동안 쓰는 메모리

    void refresh(Built& b, const Camera& camera);  // 다시 펼 것을 고른다
    void build(Built& b);                          // queue 에서 하나를 편다
    // 구역의 from 층부터 to 층 앞까지를 piles 에 편다. only 가 음수가 아니면, 이웃에 가려진 그 방향의 면만
    void unfold(Built& b, SectionPos at, int from, int to, int only);
    void drop(Built& b, Mesh& mesh);
};

}  // namespace mc
