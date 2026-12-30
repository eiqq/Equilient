#include "block_group.h"

#include "log.h"
#include "model_drawer.h"

#include <algorithm>
#include <chrono>

namespace mc {
namespace {

using Stamp = ModelDrawer::Stamp;
double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
SectionPos beside(SectionPos at, int side) { return {at.x + kSteps[side][0], at.y + kSteps[side][1], at.z + kSteps[side][2]}; }

}  // namespace

// ---- 무엇이 어디에 ----
const BlockGroup::Section* BlockGroup::find(SectionPos at) const {
    const std::int64_t node = at.node();
    if (recent.second && recent.first == node) return recent.second;
    const auto it = sections.find(node);
    return it == sections.end() ? nullptr : (recent = {node, &it->second}).second;
}

void BlockGroup::set(BlockPos p, int state) {
    const int old = get(p);
    if (old == state) return;
    const SectionPos at{p.x >> 4, p.y >> 4, p.z >> 4};
    Section& s = sections[at.node()];
    const int more = int(state != 0) - int(old != 0);
    s.states[std::size_t(cellIndex(p.x, p.y, p.z))] = std::uint16_t(state), s.changed = ++revision, s.count += more, blocks += more;
    for (int side = 0; side < 6; side++) {  // 옆 구역과 맞닿은 자리면 그쪽의 면도 드러나거나 가려진다
        const int along = side < 2 ? p.y : side < 4 ? p.z : p.x;
        if ((along & 15) != (side & 1 ? 15 : 0)) continue;
        if (const auto next = sections.find(beside(at, side).node()); next != sections.end()) next->second.changed = revision;
    }
    if (!s.count) sections.erase(at.node()), recent = {};
}

// ---- 펴서 올리기 ----
void GroupMeshes::begin() {
    placed.clear(), calls.clear();
    if (built.empty()) return;
    now = seconds();
    built.erase(std::remove_if(built.begin(), built.end(), [&](const auto& b) { return b->group.expired() || now - b->seen > 10; }), built.end());  // 숨겨 둔 도면이 그래픽 메모리를 계속 쥐고 있지 않게. 다시 그리면 다시 편다
    for (const auto& b : built) {
        b->source = nullptr;
        for (auto i = b->parts.begin(); i != b->parts.end();) {
            if (i->first == kWhole || std::exchange(i->second.used, false)) { ++i; continue; }
            for (auto& [node, mesh] : i->second.meshes) drop(*b, mesh);
            i = b->parts.erase(i), b->revision = 0;
        }
    }
}

void GroupMeshes::drop(Built& b, Mesh& mesh) {
    for (Batch& q : mesh.batches) b.faces -= q.piece.size, b.arena.release(q.piece);
    mesh.batches.clear();
}

void GroupMeshes::place(ModelDrawer& d, const std::shared_ptr<BlockGroup>& group, const Double3& at, std::uint32_t argb, int bottom, int top, bool through) {
    if (!group->count() || bottom > top) return;
    drawer = &d;
    auto found = std::find_if(built.begin(), built.end(), [&](const auto& b) { return b->group.lock() == group; });
    if (found == built.end()) {
        now = seconds();
        const auto page = std::clamp(std::uint32_t(group->count()) * 2, 4096u, 65536u);  // 면. 0.5 MB 에서 7 MB
        found = built.insert(found, std::unique_ptr<Built>(new Built{group, gpu::Arena(device, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 4 * sizeof(BlockVertex), page)}));
        (*found)->parts[kWhole];
    }
    Built& b = **found;
    if (!std::exchange(b.source, group.get())) b.at = at;
    b.seen = now;
    const auto cut = [&](int layer, int side) {
        const auto [part, fresh] = b.parts.try_emplace(layer * 2 + side);
        part->second.used = true;
        if (fresh) b.revision = 0;
    };
    if (top < BlockGroup::kReach - 1) cut(top, 1);
    if (bottom > -BlockGroup::kReach) cut(bottom, 0);
    placed.push_back({&b, group, at, argb, bottom, top, through});
}

void GroupMeshes::refresh(Built& b, const Camera& camera) {
    const auto again = [&](bool all) {
        for (auto& [key, part] : b.parts) for (auto& [node, mesh] : part.meshes) if (all || mesh.batches.empty()) mesh.made = 0;
        b.revision = 0;
    };
    const World& world = *drawer->moving.setting().world;
    const BlockPos home{mth::floor(b.at[0]), mth::floor(b.at[1]), mth::floor(b.at[2])};
    if (const int biome = world.biome(home.x, home.y, home.z); std::exchange(b.biome, biome) != biome || b.dyes != world.dyes) {
        b.dyes = world.dyes;
        bool same = true;  // 여기 쓰지 않은 색만 바뀌었으면 그대로 둔다
        for (auto& [key, color] : b.hues) { const auto next = drawer->hue(key.first, key.second, home); same &= std::exchange(color, next) == next; }
        if (!same) again(true);
    }
    std::uint64_t faces = b.lacking;
    for (const auto& one : built) faces += one->faces;
    if (faces <= kMostFaces) b.lacking = ~0u, again(false);  // 자리가 나서, 못 올린 것을 다시 펴 본다
    if (std::exchange(b.revision, b.source->revision) == b.source->revision) return;
    b.queue.clear();
    for (auto& [key, part] : b.parts) {
        for (auto i = part.meshes.begin(); i != part.meshes.end();) {
            if (b.source->sections.count(i->first)) ++i;
            else drop(b, i->second), i = part.meshes.erase(i);
        }
        for (const auto& [node, section] : b.source->sections) {
            const SectionPos s = SectionPos::of(node);
            if ((key != kWhole && s.y != key >> 5) || part.meshes[node].made >= section.changed) continue;
            const double x = b.at[0] + s.x * 16 + 8 - camera.position[0], y = b.at[1] + s.y * 16 + 8 - camera.position[1], z = b.at[2] + s.z * 16 + 8 - camera.position[2];
            b.queue.emplace_back(-(x * x + y * y + z * z), key, node);
        }
    }
    std::sort(b.queue.begin(), b.queue.end());
}

void GroupMeshes::unfold(Built& b, SectionPos at, int from, int to, int only) {
    const BlockGroup::Section *const here = b.source->find(at), *next[6];
    for (int side = 0; side < 6; side++) next[side] = b.source->find(beside(at, side));
    const Blocks& blocks = *drawer->callbacks.blocks;
    const BlockPos home{mth::floor(b.at[0]), mth::floor(b.at[1]), mth::floor(b.at[2])};
    int dyed = 0, index = Stamp::kBare;  // 지난 면의 상태와 색 칸. 같은 것이 이어지면 색을 다시 찾지 않는다
    std::uint32_t hue = 0xffffffff;
    for (Pile& p : piles) p.layers = {};
    for (int y = from; y < to; y++) {
        for (Pile& p : piles) p.layers[std::size_t(y)] = p.faces();
        for (int i = 0; i < 256; i++) {
            const int x = i & 15, z = i >> 4, state = here->states[std::size_t(cellIndex(x, y, z))];
            if (!state) continue;
            bool covered[2][6]{};  // [유체의 면인가]
            for (int side = 0; side < 6; side++) {
                const int nx = x + kSteps[side][0], ny = y + kSteps[side][1], nz = z + kSteps[side][2];
                const BlockGroup::Section* const in = (nx | ny | nz) & ~15 ? next[side] : here;
                const int near = in ? in->states[std::size_t(cellIndex(nx, ny, nz))] : 0;
                if (!near) continue;
                covered[0][side] = drawer->covered(state, near, side, false);
                if (blocks[state].fluid != Fluid::None) covered[1][side] = drawer->covered(state, near, side, true);
            }
            if (only >= 0 && !covered[0][only] && !covered[1][only]) continue;
            for (const auto& sheet : drawer->stamp(state).sheets) {
                auto found = std::find_if(b.sheets.begin(), b.sheets.end(), [&](const Sheet& s) { return s.texture == sheet.texture && s.clear == sheet.clear; });
                if (found == b.sheets.end()) found = b.sheets.insert(found, {sheet.texture, sheet.sampler, sheet.clear});
                if (piles.size() < b.sheets.size()) piles.resize(b.sheets.size());
                auto& points = piles[std::size_t(found - b.sheets.begin())].points;
                for (const auto& face : sheet.faces) {
                    const bool wet = face.tint == Stamp::kWet, behind = face.side >= 0 && covered[wet][face.side];
                    if (only < 0 ? behind : !behind || face.side != only) continue;
                    if (std::exchange(dyed, state) != state || index != face.tint) {
                        const auto [known, fresh] = b.hues.try_emplace({state, index = face.tint});
                        if (fresh) known->second = drawer->hue(state, index, home);
                        hue = known->second;
                    }
                    for (BlockVertex v : face.at) {
                        if (wet && covered[1][1] && v.y > 0.01f) v.y = 1;  // 위에도 같은 유체면 끝까지 찬다
                        v.x += float(at.x * 16 + x), v.y += float(at.y * 16 + y), v.z += float(at.z * 16 + z);
                        v.color = Stamp::times(v.color, hue), v.light = std::uint32_t(kFullBright);
                        points.push_back(v);
                    }
                }
            }
        }
    }
    for (Pile& p : piles) std::fill(p.layers.begin() + to, p.layers.end(), p.faces());
}

void GroupMeshes::build(Built& b) {
    const auto [far, key, node] = b.queue.back();
    b.queue.pop_back();
    Mesh& mesh = b.parts[key].meshes[node];
    drop(b, mesh), mesh.made = b.source->revision;
    if (const int y = key >> 1 & 15; key == kWhole) unfold(b, SectionPos::of(node), 0, 16, -1);
    else unfold(b, SectionPos::of(node), y, y + 1, key & 1);
    std::uint64_t total = 0, more = 0;
    for (const auto& one : built) total += one->faces;
    for (const Pile& p : piles) more += p.faces();
    const bool fits = total + more <= kMostFaces;
    if (static bool told = false; !fits) {
        b.lacking = std::min(b.lacking, std::uint32_t(more));
        if (!std::exchange(told, true)) logWarn("The groups of blocks that add-ons draw have more than %u faces. The rest is not shown", kMostFaces);
    }
    for (std::size_t i = 0; i < piles.size(); i++) {
        Pile& p = piles[i];
        if (fits && !p.points.empty()) b.faces += p.faces(), mesh.batches.push_back({int(i), b.arena.upload(p.points.data(), p.faces(), false), p.layers});
        p.points.clear();
    }
}

unsigned GroupMeshes::prepare(const Camera& camera) {
    if (placed.empty()) return 0;
    for (const auto& b : built) if (b->source) refresh(*b, camera);
    const double start = seconds();
    bool uploaded = false;
    for (std::size_t idle = 0; idle < built.size() && seconds() - start < 0.002; turn++) {
        Built& b = *built[turn % built.size()];
        if (!b.source || b.queue.empty()) { idle++; continue; }
        build(b), uploaded = true, idle = 0;
    }
    if (uploaded) device.barrier();

    unsigned waiting = 0;
    struct Pick { int sheet, page; std::vector<VkDrawIndexedIndirectCommand> commands; };
    for (const Placed& p : placed) {
        const Built& b = *p.built;
        const Float3 offset{float(p.at[0] - camera.position[0]), float(p.at[1] - camera.position[1]), float(p.at[2] - camera.position[2])};
        std::vector<Pick> picks;
        std::uint32_t largest = 0;
        for (const int key : {kWhole, p.top * 2 + 1, p.bottom * 2}) {
            const auto part = b.parts.find(key);
            if (part == b.parts.end()) continue;
            for (const auto& [node, mesh] : part->second.meshes) {
                const SectionPos s = SectionPos::of(node);
                const int low = s.y * 16;
                if (mesh.batches.empty() || low > p.top || low + 15 < p.bottom) continue;
                const float x = offset[0] + float(s.x * 16), y = offset[1] + float(low), z = offset[2] + float(s.z * 16);
                if (!camera.sees(x, y, z, x + 16, y + 16, z + 16)) continue;
                const auto from = std::size_t(std::max(p.bottom - low, 0)), to = std::size_t(std::min(p.top + 1 - low, 16));
                for (const Batch& q : mesh.batches) {
                    const std::uint32_t first = q.layers[from], count = q.layers[to] - first;
                    if (!count) continue;
                    auto pick = std::find_if(picks.begin(), picks.end(), [&](const Pick& o) { return o.sheet == q.sheet && o.page == q.piece.page; });
                    if (pick == picks.end()) pick = picks.insert(pick, {q.sheet, q.piece.page, {}});
                    pick->commands.push_back({count * 6, 1, 0, std::int32_t((q.piece.offset + first) * 4), 0});
                    largest = std::max(largest, count);
                }
            }
        }
        if (picks.empty()) continue;
        device.quadIndices(int(largest));  // 렌더패스 안에서는 늘리지 못한다
        const std::uint32_t c = p.argb;
        const Float4 color{float(c >> 16 & 255) / 255, float(c >> 8 & 255) / 255, float(c & 255) / 255, float(c >> 24) / 255};
        for (const Pick& pick : picks) {
            const Sheet& sheet = b.sheets[std::size_t(pick.sheet)];
            const bool clear = sheet.clear || c >> 24 != 255;
            waiting |= 1u << (int(p.through) * 2 + int(clear));
            calls.push_back({b.arena.page(pick.page), device.transient(pick.commands.data(), pick.commands.size() * sizeof pick.commands[0], 16), int(pick.commands.size()), int(largest), sheet.texture, sheet.sampler, color, offset, p.through, clear});
        }
    }
    return waiting;
}

void GroupMeshes::draw(gpu::RenderPass& pass, RenderContext& gfx, const Mat4& view, bool through, bool clear) const {
    for (const Call& c : calls) {
        if (c.through != through || c.clear != clear) continue;
        pass.setUniform("DynamicTransforms", gfx.transforms(view, c.color, {}, c.offset));
        pass.setTexture("Sampler0", *c.texture, c.sampler);
        pass.setVertexBuffer(0, c.points);
        pass.setIndexBuffer(device.quadIndices(c.largest));
        pass.drawIndexedIndirect(c.commands, c.count);
    }
}

}  // namespace mc
