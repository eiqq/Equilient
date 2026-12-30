// 애드온이 세계에 놓는 블록과 아이템 (w:block, w:blocks, w:item).
// 도면처럼 블록 수천 개를 놓아도 프레임마다 할 일이 없게, 목록이 바뀔 때만 정점으로 펴서 그래픽 카드에 올려 둔다. block.vsh 는 ModelOffset 을 더한 자리로 안개까지 셈하므로 카메라가 움직이면 그 값만 바꾼다
#include "gizmos.h"

#include "block_group.h"
#include "log.h"
#include "model_drawer.h"
#include "scene_look.h"

#include <algorithm>

namespace mc {
namespace {

using Stamp = ModelDrawer::Stamp;
constexpr std::size_t kMostFaces = 1u << 18;  // 면이 아주 많은 블록만 골라 놓아도 여기까지만 편다

BlockPos cell(const Double3& p) { return {mth::floor(p[0]), mth::floor(p[1]), mth::floor(p[2])}; }

}  // namespace

struct Gizmos::Previews {
    explicit Previews(gpu::Device& d) : ahead(d), groups(d) {}
    Features ahead;  // 벽 너머로도 보일 아이템
    struct Stack {   // 애드온 하나가 놓은 블록들. 정점은 origin 에서 잰 것이라 카메라가 움직여도 그대로다
        int owner = 0;
        unsigned version = 0;
        bool used = true;  // 이번 프레임에도 놓았다
        Double3 origin{};
        gpu::BufferPtr points;
        struct Batch { const gpu::Texture* texture; gpu::SamplerInfo sampler; bool top, clear; int first, count; };  // 면의 번호와 수
        std::vector<Batch> batches;
        struct Hue { int state, tint; BlockPos at; std::uint32_t color; };
        std::vector<Hue> hues;             // 이 색들로 폈다
        std::shared_ptr<const Dyes> dyes;  // 그때의 world.tint 와 World::biomeChanges
        std::uint32_t biomes = 0;
    };
    std::vector<Stack> stacks;
    GroupMeshes groups;
};

Gizmos::Gizmos(gpu::Device& d) : device(d), lines(d), points(d) {}
Gizmos::~Gizmos() = default;

Gizmos::Previews& Gizmos::preview() {
    if (!previews) previews = std::make_unique<Previews>(device);
    return *previews;
}

void Gizmos::beginBlocks() {
    auto& stacks = previews->stacks;
    stacks.erase(std::remove_if(stacks.begin(), stacks.end(), [](auto& s) { return !std::exchange(s.used, false); }), stacks.end());  // 지난 프레임에 놓지 않은 애드온의 것
    previews->ahead.clear(), previews->groups.begin();
}

void Gizmos::blocks(ModelDrawer& drawer, int owner, unsigned version, const std::vector<GhostBlock>& list) {
    if (list.empty()) return;
    auto& stacks = preview().stacks;
    auto at = std::find_if(stacks.begin(), stacks.end(), [&](const auto& s) { return s.owner == owner; });
    if (at == stacks.end()) at = stacks.insert(at, Previews::Stack{owner, version - 1});
    auto& s = *at;
    s.used = true;
    const World& world = *drawer.moving.setting().world;
    if (std::exchange(s.version, version) == version) {
        if (s.dyes == world.dyes && s.biomes == world.biomeChanges) return;
        s.dyes = world.dyes, s.biomes = world.biomeChanges;
        if (std::all_of(s.hues.begin(), s.hues.end(), [&](const auto& h) { return drawer.hue(h.state, h.tint, h.at) == h.color; })) return;  // 청크가 나중에 왔거나 다른 블록의 색이 바뀌었을 뿐이다
    }
    s.dyes = world.dyes, s.biomes = world.biomeChanges, s.batches.clear(), s.hues.clear();
    const BlockPos corner = cell(list.front().at);
    s.origin = {double(corner.x), double(corner.y), double(corner.z)};
    const Blocks& facts = *drawer.callbacks.blocks;

    const auto fits = [](const GhostBlock& b) { return b.scale == 1 && b.at[0] == std::floor(b.at[0]) && b.at[1] == std::floor(b.at[1]) && b.at[2] == std::floor(b.at[2]) && std::abs(b.at[1]) < 2047; };  // World::packed 의 높이는 12비트다
    std::unordered_map<std::int64_t, const GhostBlock*> placed;  // 칸에 꼭 맞는 것. 서로 맞닿은 면은 뺀다
    placed.reserve(list.size());
    for (const auto& b : list) if (fits(b)) placed[World::packed(cell(b.at))] = &b;

    struct Pile { Previews::Stack::Batch batch; std::vector<BlockVertex> points; };
    std::vector<Pile> piles;
    std::size_t faces = 0;
    for (const auto& b : list) {
        if (faces >= kMostFaces) {
            static bool told = false;
            if (!std::exchange(told, true)) logWarn("The blocks of an add-on's w:block have more than %zu faces. The rest is not shown", kMostFaces);
            break;
        }
        const BlockPos p = cell(b.at);
        const bool fit = fits(b);
        bool covered[2][6]{};  // [유체의 면인가]
        for (int side = 0; fit && side < 6; side++) {
            const auto n = placed.find(World::packed({p.x + kSteps[side][0], p.y + kSteps[side][1], p.z + kSteps[side][2]}));
            if (n == placed.end() || (b.top && !n->second->top) || n->second->color >> 24 < b.color >> 24) continue;
            for (const int wet : {0, 1}) covered[wet][side] = drawer.covered(b.state, n->second->state, side, wet != 0);
        }
        Float3 from;
        const auto shift = fit ? blockOffset(facts[b.state], p.x, p.y, p.z) : Double3{};
        for (std::size_t i = 0; i < 3; i++) from[i] = float(b.at[i] - s.origin[i] + shift[i]) + 0.5f - 0.5f * b.scale;
        const std::uint32_t mine = Stamp::rgba(b.color);
        int known = Stamp::kBare;
        std::uint32_t color = mine;
        for (const auto& sheet : drawer.stamp(b.state).sheets) {
            const bool clear = sheet.clear || b.color >> 24 != 255;
            auto pile = std::find_if(piles.begin(), piles.end(), [&](const Pile& o) { return o.batch.texture == sheet.texture && o.batch.top == b.top && o.batch.clear == clear; });
            if (pile == piles.end()) pile = piles.insert(pile, {{sheet.texture, sheet.sampler, b.top, clear, 0, 0}, {}});
            for (const auto& face : sheet.faces) {
                const bool wet = face.tint == Stamp::kWet;
                if (face.side >= 0 && covered[wet][face.side]) continue;
                if (face.tint != known) {
                    known = face.tint;
                    s.hues.push_back({b.state, known, p, drawer.hue(b.state, known, p)});
                    color = Stamp::times(mine, s.hues.back().color);
                }
                for (BlockVertex v : face.at) {
                    if (wet && covered[1][1] && v.y > 0.01f) v.y = 1;  // 위에도 같은 유체면 끝까지 찬다
                    v.x = from[0] + v.x * b.scale, v.y = from[1] + v.y * b.scale, v.z = from[2] + v.z * b.scale;
                    v.color = Stamp::times(v.color, color);
                    v.light = std::max(v.light & 0xffff, std::uint32_t(b.light) & 0xffff) | std::max(v.light >> 16, std::uint32_t(b.light) >> 16) << 16;
                    pile->points.push_back(v);
                }
                faces++;
            }
        }
    }
    if (!faces) return;
    std::vector<BlockVertex> all;
    all.reserve(faces * 4);
    for (Pile& pile : piles) {
        if (pile.points.empty()) continue;
        pile.batch.first = int(all.size() / 4), pile.batch.count = int(pile.points.size() / 4);
        all.insert(all.end(), pile.points.begin(), pile.points.end());
        s.batches.push_back(pile.batch);
    }
    const std::size_t bytes = all.size() * sizeof(BlockVertex);
    if (!s.points || s.points->size < bytes) s.points = device.createBuffer(bytes + bytes / 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    device.upload(*s.points, 0, all.data(), bytes);
    device.quadIndices(int(faces));  // 렌더패스 안에서는 늘리지 못한다
}

void Gizmos::group(ModelDrawer& drawer, const std::shared_ptr<BlockGroup>& blocks, const Double3& at, std::uint32_t argb, int bottom, int top) {
    preview().groups.place(drawer, blocks, at, argb, bottom, top, onTop);
}

void Gizmos::item(ModelDrawer& drawer, const Double3& pos, const ItemStack& stack, const ItemRender& look, const Quat* turn, float scale, int light) {
    Mat4 pose;
    pose.translate(float(pos[0] - eye[0]), float(pos[1] - eye[1]), float(pos[2] - eye[2])).rotate(turn ? *turn : rotation).scale(scale, scale, scale);
    EntityPose at = poseOf(pose);
    if (!turn) {  // 카메라를 보는 것은 고개를 돌려도 가방 속의 그림처럼 늘 같은 쪽에서 빛을 받는다 (Lighting.ITEMS_3D, ITEMS_FLAT)
        const auto lit = [](const Quat& first) { return Mat4::rotation((first * Quat::axis(0, 1, 0, -kPi / 8) * Quat::axis(1, 0, 0, 3 * kPi / 4)).conjugate()); };
        static const Mat4 solid = lit(Quat::axis(0, 1, 0, 1.0821041f) * Quat::axis(1, 0, 0, 3.2375858f)), flat = lit({});
        const ItemGeometry* const model = look.layers.empty() ? nullptr : look.layers.front().model;
        at.normal = model && !model->usesBlockLight ? flat : solid, at.trusted = true;
    }
    drawer.item(onTop ? preview().ahead : *shared, stack, look, at, light);
}

void Gizmos::prepareBlocks(RenderContext& gfx) {
    waiting = previews->groups.prepare(*sight);
    for (const auto& s : previews->stacks) if (s.used) for (const auto& b : s.batches) waiting |= 1u << (int(b.top) * 2 + int(b.clear));
    if (previews->ahead.count()) previews->ahead.prepare(), waiting |= 16;
    if (has(false, true) || has(true, true)) gfx.derive("ghost_depth", "minecraft:pipeline/translucent_block", [](gpu::PipelineInfo& i) { i.targets[0].blend.colorWriteMask = 0; });
}

void Gizmos::drawBlocks(gpu::RenderPass& pass, RenderContext& gfx, bool top, bool clear) const {
    if (!has(top, clear) || (gfx.scene && gfx.scene->late && !gfx.scene->rest)) return;  // 팩의 마지막 단계가 화면을 덮는 팩에서는 그 위에 얹는다
    Mat4 seen = viewMatrix;
    seen.scale(1 - 1.0f / 4096, 1 - 1.0f / 4096, 1 - 1.0f / 4096);  // 진짜 블록과 겹친 면이 깜박이지 않게 눈 쪽으로 조금 당긴다 (applyLayeringTransform)
    // 비치는 것은 깊이를 먼저 적어, 겹친 가운데 가장 가까운 면 하나만 비친다. 그래서 줄을 세우지 않아도 된다
    static constexpr const char* kPasses[] = {"cutout_block", "ghost_depth", "translucent_block"};
    for (int i = clear ? 1 : 0; i < (clear ? 3 : 1); i++) {
        pass.setPipeline(gfx.pipeline(kPasses[i]));
        gfx.bindDefaults(pass);
        for (const auto& s : previews->stacks) {
            bool bound = false;
            for (const auto& b : s.batches) {
                if (!s.used || b.top != top || b.clear != clear) continue;
                if (!std::exchange(bound, true)) {
                    pass.setUniform("DynamicTransforms", gfx.transforms(seen, {1, 1, 1, 1}, {}, {float(s.origin[0] - eye[0]), float(s.origin[1] - eye[1]), float(s.origin[2] - eye[2])}));
                    pass.setVertexBuffer(0, {s.points->handle, 0, s.points->size});
                }
                pass.setTexture("Sampler0", *b.texture, b.sampler);
                pass.setIndexBuffer(gfx.device.quadIndices(b.count));
                pass.drawIndexed(b.count * 6, 1, 0, b.first * 4);
            }
        }
        previews->groups.draw(pass, gfx, seen, top, clear);
    }
}

void Gizmos::drawAhead(gpu::RenderPass& pass, RenderContext& gfx, const gpu::Texture& overlay) const {
    for (const bool clear : {false, true}) drawBlocks(pass, gfx, true, clear);
    if (!(waiting & 16)) return;
    pass.setTexture("Sampler1", overlay, {true, true, false, false, 1, 0});
    for (const auto stage : {Features::Opaque, Features::Clear, Features::ClearItems}) previews->ahead.draw(stage, pass, gfx, viewMatrix);
}

}  // namespace mc
