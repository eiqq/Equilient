#include "terrain.h"
#include "scene_look.h"
#include "gizmos.h"
#include "profile.h"

#include <algorithm>
#include <cstring>
#include <execution>
#include <limits>

namespace mc {
namespace {

int section(double v) { return mth::floor(v) >> 4; }
int mod(int v, int n) { const int m = v % n; return m < 0 ? m + n : m; }
Float3 cornerOf(const SectionPos& s, const Double3& eye) { return {float(s.x * 16 - eye[0]), float(s.y * 16 - eye[1]), float(s.z * 16 - eye[2])}; }
int distanceOf(const SectionPos& a, const SectionPos& b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z); }

bool inView(const SectionPos& center, int distance, int x, int z) {  // ChunkTrackingView.isInViewDistance
    const long long dx = std::max(0, std::abs(x - center.x) - 1), dz = std::max(0, std::abs(z - center.z) - 1);
    return dx * dx + dz * dz < distance * distance;
}

#if MC >= 260400
constexpr std::uint32_t kTexel = 16;  // TERRAIN_VERTEX_TEXEL_FORMAT (RGBA32_UINT)
#endif

}  // namespace

// 직교 시점은 눈의 시야와 따로 보관한다. 구역이 바뀌면 그 정점 버퍼의 명령만 다시 쓴다.
struct Terrain::Ortho {
    struct Slot {
        int page[2]{-1, -1};
        std::uint32_t at[2]{};
        bool inside = false, seen = false, queued = false, wanted = false;
    };
    struct Page {
        std::vector<std::size_t> ids;
        gpu::BufferPtr buffer;
        std::size_t offset = 0;
        int count = 0;
        bool dirty = false;
    };
    struct Column { int x, z; bool loaded; };
    std::vector<Slot> slots;
    std::vector<std::size_t> selected, next, changes, requests;
    std::vector<Column> columns;
    std::vector<Page> pages[2];
    std::array<Double3, 8> corners{};
    int centerX = 0, centerZ = 0, slack = -1, worldX = 0, worldZ = 0;
    std::uint32_t revision = 0;
    unsigned facing = 0;
    int largest = 1;
    bool changed = false;

    void touch(std::size_t i, bool mesh) {
        if (slots.empty() || !slots[i].inside) return;
        Slot& s = slots[i];
        if (!std::exchange(s.queued, true)) changes.push_back(i);
        if (mesh) for (int l : {0, 1}) if (s.page[l] >= 0) pages[l][std::size_t(s.page[l])].dirty = true;
    }

    void select(const Terrain& t, const World& world, const Camera& view) {
        const float* v = view.view.m;
        const float* p = view.projection.m;
        const unsigned mask = t.options.facingCull ? 64u | (v[6] < 0 ? 1u : v[6] > 0 ? 2u : 0u)
            | (v[10] < 0 ? 4u : v[10] > 0 ? 8u : 0u) | (v[2] < 0 ? 16u : v[2] > 0 ? 32u : 0u) : 127u;
        if (facing != mask) {
            facing = mask, changed = true;
            for (auto& layer : pages) for (Page& page : layer) page.dirty = true;
        }

        // 여덟 모서리의 이동을 보면 회전과 격자 보정까지 한 번에 걸러진다.
        std::array<Double3, 8> box;
        bool shifted = std::abs(t.center.x - centerX) > slack || std::abs(t.center.z - centerZ) > slack;
        for (int i = 0; i < 8; i++) {
            const float x = ((i & 1 ? 1.f : -1.f) - p[12]) / p[0] - v[12];
            const float y = ((i & 2 ? 1.f : -1.f) - p[13]) / p[5] - v[13];
            const float z = ((i & 4 ? 1.f : 0.f) - p[14]) / p[10] - v[14];
            for (int a = 0; a < 3; a++) {
                box[i][a] = view.position[a] + (x * v[a * 4] + y * v[a * 4 + 1] + z * v[a * 4 + 2]);
                if (std::abs(box[i][a] - corners[i][a]) > 8) shifted = true;
            }
        }
        if (revision != world.biomeChanges || worldX != world.viewCenterX || worldZ != world.viewCenterZ) {
            revision = world.biomeChanges, worldX = world.viewCenterX, worldZ = world.viewCenterZ;
            // 청크가 빠질 때는 구역 변경 통지가 오지 않을 수 있다.
            for (Column& c : columns) if (const bool loaded = world.loaded(c.x, c.z); loaded != c.loaded) {
                c.loaded = loaded;
                std::size_t i = t.indexOf(c.x, t.bottom, c.z);
                for (int y = 0; y < t.height; y++, i += t.grid) touch(i, false);
            }
        }
        if (!shifted) return;
        PROFILE(" 직교 구역 고르기");
        corners = box, centerX = t.center.x, centerZ = t.center.z;
        if (slots.empty()) slots.resize(t.cells.size());
        constexpr float pad = 8.25f;
        Double3 low = box[0], high = box[0];
        for (const auto& q : box) for (int a = 0; a < 3; a++) low[a] = std::min(low[a], q[a]), high[a] = std::max(high[a], q[a]);
        const int r = t.options.renderDistance;
        const int x0 = std::max(centerX - r, section(low[0] - pad)), x1 = std::min(centerX + r, section(high[0] + pad));
        const int z0 = std::max(centerZ - r, section(low[2] - pad)), z1 = std::min(centerZ + r, section(high[2] + pad));
        const int y0 = std::max(t.bottom, section(low[1] - pad)), y1 = std::min(t.bottom + t.height - 1, section(high[1] + pad));
        // 격자가 옮겨져도 고른 범위가 잘리지 않으면 그대로 쓴다.
        slack = r - std::max({centerX - x0, x1 - centerX, centerZ - z0, z1 - centerZ});
        columns.clear(), next.clear();
        if (y0 <= y1) for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
            const Float3 o = cornerOf({x, y0, z}, view.position);
            const auto sees = [&](float a, float b) { return view.sees(o[0] - pad, a - pad, o[2] - pad, o[0] + 16 + pad, b + pad, o[2] + 16 + pad); };
            if (!sees(o[1], o[1] + (y1 - y0 + 1) * 16.f)) continue;
            const auto* solid = world.solid(x, z);
            columns.push_back({x, z, solid != nullptr});
            std::size_t i = t.indexOf(x, y0, z);
            for (int y = y0; y <= y1; y++, i += t.grid) {
                const float h = o[1] + (y - y0) * 16.f;
                if (!sees(h, h + 16)) continue;
                Slot& s = slots[i];
                s.seen = true;
                next.push_back(i);
                if (!std::exchange(s.inside, true) && solid && solid[y - t.bottom]) touch(i, false);
            }
        }
        for (auto i : selected) if (!slots[i].seen) {
            touch(i, false);
            slots[i].inside = false;
        }
        selected.swap(next);
        for (auto i : selected) slots[i].seen = false;
    }

    void sync(const Terrain& t, const World& world) {
        if (changes.empty()) return;
        changed = true;
        for (auto i : changes) {
            Slot& s = slots[i];
            s.queued = false;
            const Cell& c = t.cells[i];
            const bool live = s.inside && !world.empty(c.at);
            if (live && c.dirty && !std::exchange(s.wanted, true)) requests.push_back(i);
            for (int l : {0, 1}) {
                const int page = live ? c.vertices[l].page : -1;
                if (s.page[l] == page) continue;
                if (s.page[l] >= 0) {
                    Page& old = pages[l][std::size_t(s.page[l])];
                    old.ids[s.at[l]] = old.ids.back();
                    slots[old.ids.back()].at[l] = s.at[l];
                    old.ids.pop_back();
                    old.dirty = true;
                }
                s.page[l] = page;
                if (page < 0) continue;
                if (pages[l].size() <= std::size_t(page)) pages[l].resize(std::size_t(page) + 1);
                Page& into = pages[l][std::size_t(page)];
                s.at[l] = std::uint32_t(into.ids.size());
                into.ids.push_back(i);
                into.dirty = true;
            }
        }
        changes.clear();
    }

    void upload(Terrain& t) {
        if (!std::exchange(changed, false)) return;
        PROFILE(" 직교 명령 올리기");
        auto& device = t.gfx.device;
        for (int l : {0, 1}) for (Page& page : pages[l]) {
            if (!std::exchange(page.dirty, false)) continue;
            page.count = 0;
            if (page.ids.empty()) continue;
            t.instances.clear(), t.all.clear();
            for (auto i : page.ids) {
                const Cell& c = t.cells[i];
                const auto& piece = c.vertices[l];
                const auto instance = std::uint32_t(t.instances.size());
#if MC >= 260400
                constexpr int kStep = sizeof(BlockFace) / kTexel;
                const auto faces = c.faces[std::size_t(l)];
                const int start = int(piece.offset) * kStep;
                t.instances.push_back({{c.at.x * 16, c.at.y * 16, c.at.z * 16}, 1, {start, start + int(faces) * kStep}});
#else
                const auto faces = piece.size;
                t.instances.push_back({{c.at.x * 16, c.at.y * 16, c.at.z * 16}, 1});
#endif
                const auto emit = [&](std::uint32_t first, std::uint32_t count) {
                    largest = std::max(largest, int(count));
#if MC >= 260400
                    t.all.push_back({count * 6, 1, 0, std::int32_t(first * 4), instance});
#else
                    t.all.push_back({count * 6, 1, 0, std::int32_t((piece.offset + first) * 4), instance});
#endif
                };
                if (facing == 127u) emit(0, faces);
                else for (const Group& g : c.groups[l]) if ((facing >> g.facing) & 1) emit(g.first, g.count);
            }
            if (t.all.empty()) continue;
            const std::size_t bytes = t.all.size() * sizeof(t.all[0]);
            page.count = int(t.all.size());
            page.offset = t.instances.size() * sizeof(Instance);
            const std::size_t need = page.offset + bytes;
            if (!page.buffer || page.buffer->size < need)
                page.buffer = device.createBuffer(std::max<std::size_t>(4096, need * 2), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
            device.upload(*page.buffer, 0, t.instances.data(), page.offset, false);
            device.upload(*page.buffer, page.offset, t.all.data(), bytes, false);
            t.uploaded = true;
        }
    }

    void draw(const Terrain& t, gpu::RenderPass& pass, const gpu::PipelinePtr& solid, const gpu::PipelinePtr& cutout) const {
        for (int l : {0, 1}) {
            bool first = true;
            for (std::size_t p = 0; p < pages[l].size(); p++) {
                const Page& page = pages[l][p];
                if (!page.count) continue;
                if (std::exchange(first, false)) {
                    pass.setPipeline(l == 0 ? solid : cutout);
                    pass.setIndexBuffer(t.quadIndices);
                }
#if MC >= 260400
                pass.setVertexBuffer(0, {page.buffer->handle, 0, page.offset});
                pass.setUniform("TerrainVertexBuffer", t.vertexArena.page(int(p)));
#else
                pass.setVertexBuffer(0, t.vertexArena.page(int(p)));
                pass.setVertexBuffer(1, {page.buffer->handle, 0, page.offset});
#endif
                if (t.tracking) t.bindStates(pass, int(p));
                pass.drawIndexedIndirect({page.buffer->handle, page.offset, page.count * sizeof(VkDrawIndexedIndirectCommand)}, page.count);
            }
        }
    }
};

Terrain::Terrain(RenderContext& context, const World& world, const Mesher& m, int aw, int ah, Options o)
    : gfx(context), mesher(m), options(o), atlasWidth(aw), atlasHeight(ah), grid(o.renderDistance * 2 + 1), height(world.sectionCount()), bottom(world.minSection()),
      cells(std::size_t(grid * grid * height)), known(cells.size()),
#if MC >= 260400
      vertexArena(context.device, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, sizeof(BlockFace), std::uint32_t(std::min<std::uint64_t>(32 << 20, std::uint64_t(context.device.maxTexelBufferElements()) * kTexel) / sizeof(BlockFace))),
#else
      vertexArena(context.device, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 4 * sizeof(BlockVertex), (32 << 20) / (4 * sizeof(BlockVertex))),
#endif
      orderArena(context.device, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, 24, (4 << 20) / 24) {
    const char* names[] = {"solid_terrain_multidraw", "cutout_terrain_multidraw", "translucent_terrain_multidraw"};
    for (int i = 0; i < 3; i++) pipelines[i] = gfx.pipeline(names[i]);
    const int count = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 6);
    for (int i = 0; i < count; i++) workers.emplace_back([this] { work(); });
    flooder = std::thread([this] { floodLoop(); });
}

Terrain::~Terrain() {
    {
        std::lock_guard guard(lock);
        stopping = true;
    }
    wake.notify_all(), floodWake.notify_all();
    for (auto& w : workers) w.join();
    flooder.join();
    ortho.reset();
    for (Cell& c : cells) reset(c);
}

void Terrain::work() {
    for (;;) {
        Job job;
        {
            std::unique_lock guard(lock);
            wake.wait(guard, [this] { return stopping || !jobs.empty(); });
            if (stopping) return;
            job = jobs.top();
            jobs.pop();
            working++;
        }
        Built b = build(job);
        std::lock_guard guard(lock);
        working--;
        done.push_back(std::move(b));
    }
}

Terrain::Built Terrain::build(const Job& job) {
    Built b;
    b.cell = job.cell, b.version = job.version, b.turn = job.turn, b.started = std::chrono::steady_clock::now().time_since_epoch().count();
    b.side = sideOf({section(job.eye[0]), section(job.eye[1]), section(job.eye[2])}, job.at);
    b.block = {mth::floor(job.eye[0]), mth::floor(job.eye[1]), mth::floor(job.eye[2])};
    try {
        if (!job.region) return b.order = farFirst(*job.centers, job.at, job.eye), b;
        b.mesh = mesher.build(*job.region, job.states);
#if MC >= 260400
        for (int i = 0; i < 2; i++) b.groups[i] = groupByFacing(b.mesh.layers[std::size_t(i)], b.mesh.faces[std::size_t(i)], b.mesh.states[std::size_t(i)]);
        const auto& water = b.mesh.layers[2];
        for (int axis = 0; axis < 3 && !water.empty() && !b.flat; axis++) {
            const float plane = (&cornersOf(water, b.mesh.faces[2], 0)[0].x)[axis];
            b.flat = true;
            for (std::size_t i = 0; b.flat && i < b.mesh.faces[2]; i++)
                for (const ShapeCorner& v : cornersOf(water, b.mesh.faces[2], i)) b.flat = b.flat && (&v.x)[axis] == plane;
        }
        if (b.flat) b.groups[2] = groupByFacing(b.mesh.layers[2], b.mesh.faces[2], b.mesh.states[2]);
#else
        for (int i = 0; i < 2; i++) b.groups[i] = groupByFacing(b.mesh.layers[std::size_t(i)], b.mesh.states[std::size_t(i)]);
        const auto& water = b.mesh.layers[2];
        for (int axis = 0; axis < 3 && !water.empty() && !b.flat; axis++) {
            const float plane = (&water[0].x)[axis];
            b.flat = std::all_of(water.begin(), water.end(), [&](const BlockVertex& v) { return (&v.x)[axis] == plane; });
        }
        if (b.flat) b.groups[2] = groupByFacing(b.mesh.layers[2], b.mesh.states[2]);  // 잔잔한 물은 앞뒤 두 장이다. 정렬하지 않으니 불투명처럼 등진 쪽을 뺀다
#endif
        if (!water.empty() && !b.flat) b.order = farFirst(b.mesh.centers, job.at, job.eye);
    } catch (...) {
        b.error = std::current_exception();
    }
    return b;
}

// 축에 나란한 면을 바라보는 방향끼리 모은다. 묶음 안의 순서는 그대로라 겹친 면의 위아래가 바뀌지 않는다
#if MC >= 260400
std::vector<Terrain::Group> Terrain::groupByFacing(std::vector<BlockFace>& v, std::size_t quads, std::vector<std::uint32_t>& states) {
#else
std::vector<Terrain::Group> Terrain::groupByFacing(std::vector<BlockVertex>& v, std::vector<std::uint32_t>& states) {
    const std::size_t quads = v.size() / 4;
#endif
    std::vector<std::uint8_t> facing(quads, 6);
    Group groups[7];
    for (int i = 0; i < 6; i++) groups[i].facing = i, groups[i].plane = i % 2 ? std::numeric_limits<float>::max() : std::numeric_limits<float>::lowest();
    for (std::size_t q = 0; q < quads; q++) {
#if MC >= 260400
        const auto p = cornersOf(v, quads, q);
#else
        const BlockVertex* p = &v[q * 4];
#endif
        const float ax = p[1].x - p[0].x, ay = p[1].y - p[0].y, az = p[1].z - p[0].z, bx = p[2].x - p[0].x, by = p[2].y - p[0].y, bz = p[2].z - p[0].z;
        const float normal[3] = {ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx};
        for (int axis = 0; axis < 3; axis++) {
            const float at = (&p[0].x)[axis];
            if (normal[axis] == 0 || (&p[1].x)[axis] != at || (&p[2].x)[axis] != at || (&p[3].x)[axis] != at) continue;
            const int f = (axis == 0 ? 4 : axis == 1 ? 0 : 2) + (normal[axis] > 0);  // Direction 순서: 아래 위 북 남 서 동
            facing[q] = std::uint8_t(f);
            groups[f].plane = f % 2 ? std::min(groups[f].plane, at) : std::max(groups[f].plane, at);
        }
        groups[facing[q]].count++;
    }
    std::uint32_t at[7], next = 0;
    std::vector<Group> out;
    for (int i = 0; i < 7; i++) {
        at[i] = groups[i].first = next;
        next += groups[i].count;
        if (groups[i].count) out.push_back(groups[i]);
    }
    if (states.size() == quads*4 && out.size() >= 2) {
        std::vector<std::uint32_t> sorted(states.size());
        std::uint32_t nextState[7];
        std::copy_n(at, 7, nextState);
        for (std::size_t q = 0; q < quads; q++) std::copy_n(&states[4*q],4,&sorted[4*nextState[facing[q]]++]);
        states.swap(sorted);
    }
    if (out.size() < 2) return out;  // 이미 한 묶음이다
#if MC >= 260400
    thread_local std::vector<BlockFace> sorted;
    sorted.resize(quads);
    for (std::size_t q = 0; q < quads; q++) sorted[std::size_t(at[facing[q]]++)] = v[q];
    std::copy(sorted.begin(), sorted.end(), v.begin());
#else
    thread_local std::vector<BlockVertex> sorted;
    sorted.resize(v.size());
    for (std::size_t q = 0; q < quads; q++) std::memcpy(&sorted[std::size_t(at[facing[q]]++) * 4], &v[q * 4], 4 * sizeof(BlockVertex));
    v.swap(sorted);
#endif
    return out;
}

std::size_t Terrain::indexOf(int x, int y, int z) const { return std::size_t((mod(z, grid) * height + y - bottom) * grid + mod(x, grid)); }

Terrain::Cell* Terrain::cellAt(int x, int y, int z) {
    if (y < bottom || y >= bottom + height || std::abs(x - center.x) > options.renderDistance || std::abs(z - center.z) > options.renderDistance) return nullptr;
    return &cells[indexOf(x, y, z)];
}

void Terrain::touchViews(const Cell& c, bool mesh) {
    if (!ortho) return;
    const auto i = std::size_t(&c - cells.data());
    for (int j : {0, 1}) ortho[j].touch(i, mesh);
}

void Terrain::reset(Cell& c) {
    touchViews(c, true);
    for (auto& p : c.vertices) vertexArena.release(p);
    orderArena.release(c.order);
    const std::uint32_t version = c.version + 1;
    known[std::size_t(&c - cells.data())] = 0;
    c = {};
    c.version = version;
}

void Terrain::clear() {
    ortho.reset();
    for (Cell& c : cells) reset(c);
    center = {INT_MIN, INT_MIN, INT_MIN};
    eighth = sortedAt = {INT_MIN, INT_MIN, INT_MIN};
    reached.clear(), visible.clear();
    graphDirty = true;
    floodTurn++;  // 지금 뒤에서 하던 것은 쓰지 않는다
}

void Terrain::moveTo(const SectionPos& to) {
    if (center.x == to.x && center.y == to.y && center.z == to.z) return;
    const SectionPos from = center;
    center = to;
    graphDirty = true;
    for (int x = to.x - options.renderDistance; x <= to.x + options.renderDistance; x++)
        for (int z = to.z - options.renderDistance; z <= to.z + options.renderDistance; z++) {
            if (from.x != INT_MIN && std::abs(x - from.x) <= options.renderDistance && std::abs(z - from.z) <= options.renderDistance) continue;  // 전에도 있던 기둥이다
            for (int y = bottom; y < bottom + height; y++) {
                Cell& c = cells[indexOf(x, y, z)];
                if (c.at.x == x && c.at.y == y && c.at.z == z) continue;
                reset(c);
                c.at = {x, y, z};
            }
        }
    reached.erase(std::remove_if(reached.begin(), reached.end(), [&](std::size_t i) { return cells[i].state == Cell::Uncompiled && cells[i].dirty; }), reached.end());  // 다른 자리가 된 것. 다음 답에 다시 들어온다
}

void Terrain::take(Built& b) {
    pending--;
    if (b.error) std::rethrow_exception(b.error);
    Cell& c = cells[b.cell];
    if (c.version != b.version) return;  // 그사이 다시 시켰거나 다른 자리가 되었다
    uploaded = true;
    if (b.turn) {  // 순서만
        if (b.turn <= c.sortTaken) return;
        c.sortTaken = b.turn;
        orderArena.release(c.order);
        c.order = orderArena.upload(b.order.data(), std::uint32_t(b.order.size() / 6), false);
        return;
    }
    touchViews(c, true);
    for (auto& p : c.vertices) vertexArena.release(p);
    orderArena.release(c.order);
    for (int i = 0; i < 3; i++) {
        const auto& v = b.mesh.layers[std::size_t(i)];
#if MC >= 260400
        c.vertices[i] = vertexArena.upload(v.data(), std::uint32_t(v.size()), false);
#else
        c.vertices[i] = vertexArena.upload(v.data(), std::uint32_t(v.size() / 4), false);
#endif
        if (tracking && c.vertices[i]) {
            auto& states = b.mesh.states[i];
            auto& page = statePage(c.vertices[i].page);
            if (states.empty()) c.dirty = true;
            else gfx.device.upload(page, c.vertices[i].offset * 16ull, states.data(), states.size()*4, false);
        }
        c.groups[i] = std::move(b.groups[i]);
    }
#if MC >= 260400
    c.faces = b.mesh.faces;
#endif
    c.flat = b.flat, c.spots = b.mesh.spots;
    c.order = orderArena.upload(b.order.data(), std::uint32_t(b.order.size() / 6), false);
    c.centers = b.order.empty() ? nullptr : std::make_shared<const std::vector<Float3>>(std::move(b.mesh.centers));
    c.side = b.block == sortedAt ? b.side : std::array<int, 3>{2, 2, 2};  // 만드는 사이 카메라가 다른 칸으로 갔으면 다시 정렬하게 한다
    c.sortTaken = c.sortAsked;                                              // 만들기 전에 시킨 정렬의 답은 버린다
    c.blockEntities = std::move(b.mesh.blockEntities);
    if (c.state != Cell::Compiled || c.openFaces != b.mesh.openFaces) graphDirty = true;
    c.state = Cell::Compiled;
    c.openFaces = known[b.cell] = b.mesh.openFaces;
    if (c.since == 0) c.since = now;
    if (rebuilt) rebuilt(c.at, b.started);
}

void Terrain::floodLoop() {
    for (;;) {
        {
            std::unique_lock guard(lock);
            floodWake.wait(guard, [this] { return stopping || floodState == FloodState::Asked; });
            if (stopping) return;
        }
        spread(flood);
        std::lock_guard guard(lock);
        floodState = FloodState::Ready;
    }
}

void Terrain::startFlood(const World& world, const Camera& camera, bool smartCull) {
    Flood& f = flood;
    f.center = center, f.eye = camera.position, f.smartCull = smartCull, f.tracing = tracing, f.turn = floodTurn;
    f.open.assign(cells.size(), 0);
    const int radius = options.renderDistance;
    for (int z = center.z - radius; z <= center.z + radius; z++)
        for (int x = center.x - radius; x <= center.x + radius; x++) {
            const std::uint8_t* solid = inView(center, radius, x, z) ? world.solid(x, z) : nullptr;
            if (!solid) continue;
            std::size_t i = indexOf(x, bottom, z);
            for (int y = 0; y < height; y++, i += std::size_t(grid)) f.open[i] = kLoaded | (solid[y] ? known[i] & ~kKnown : kEmpty | (known[i] & kKnown));
        }
    {
        std::lock_guard guard(lock);
        floodState = FloodState::Asked;
    }
    flooding = true, graphDirty = false;
    floodWake.notify_one();
}

void Terrain::takeFlood(const World& world) {
    if (!flooding) return;
    {
        std::lock_guard guard(lock);
        if (floodState != FloodState::Ready) return;
        floodState = FloodState::Idle;
    }
    flooding = false;
    if (flood.turn != floodTurn) return;  // 차원이 바뀌었다
    epoch++;
    if (tracing && flood.tracing) traced = flood.nodes, tracedEpoch = flood.epoch;
    else traced.clear();
    for (const SectionPos& p : flood.emptied)  // 그사이 움직였으면 범위를 벗어난 것이 있다 (cellAt 이 거른다)
        if (Cell* c = cellAt(p.x, p.y, p.z); c && c->state != Cell::Empty && world.loaded(p.x, p.z) && world.empty(p)) {
            const double since = c->since;
            reset(*c);
            c->at = p, c->state = Cell::Empty, c->dirty = false, c->since = since == 0 ? now : since;
            known[std::size_t(c - cells.data())] = kKnown;
        }
    reached.clear();
    for (const SectionPos& p : flood.reached)
        if (Cell* c = cellAt(p.x, p.y, p.z)) {
            const std::size_t i = std::size_t(c - cells.data());
            if (known[i] & kKnown && !world.empty(p)) {
                c->state = Cell::Uncompiled, c->dirty = true, known[i] = 0;
                touchViews(*c, false);
            }
            reached.push_back(i);
        }
}

// SectionOcclusionGraph.runUpdates: 카메라가 있는 구역부터 뚫린 면을 따라 퍼진다. 뒤 스레드에서 돈다. f 와 바뀌지 않는 것(options, grid, bottom, height)만 본다
void Terrain::spread(Flood& f) const {
    const SectionPos& middleSection = f.center;
    const int radius = options.renderDistance;
    f.epoch++;
    f.nodes.resize(cells.size());
    f.queue.clear(), f.reached.clear(), f.emptied.clear();
    // 자리마다 나머지를 셈하지 않게 미리 적어 둔다
    constexpr std::uint64_t kAllOpen = (1ull << 36) - 1;
    const int west = middleSection.x - radius - 2, north = middleSection.z - radius - 2;
    std::vector<int> column(std::size_t(radius * 2 + 5)), row(column.size());
    for (std::size_t i = 0; i < column.size(); i++) column[i] = mod(west + int(i), grid), row[i] = mod(north + int(i), grid) * height;
    const auto slot = [&](int x, int y, int z) { return std::size_t((row[std::size_t(z - north)] + y - bottom) * grid + column[std::size_t(x - west)]); };
    const auto inside = [&](int x, int y, int z) { return y >= bottom && y < bottom + height && std::abs(x - middleSection.x) <= radius && std::abs(z - middleSection.z) <= radius; };
    const auto visit = [&](const SectionPos& s, int from, std::uint8_t went, int step = 0) {
        f.nodes[slot(s.x, s.y, s.z)] = {f.epoch, std::uint8_t(from < 0 ? 0 : 1 << from), went, std::uint16_t(step)};
        f.queue.push_back(s);
    };
    if (inside(middleSection.x, middleSection.y, middleSection.z)) visit(middleSection, -1, 0);
    else {
        const bool below = middleSection.y < bottom;
        const int y = below ? bottom : bottom + height - 1, source = int(below ? Direction::Up : Direction::Down);
        std::vector<std::pair<double, SectionPos>> start;
        for (int dx = -radius; dx <= radius; dx++)
            for (int dz = -radius; dz <= radius; dz++) {
                if (!inView(middleSection, radius, middleSection.x + dx, middleSection.z + dz)) continue;
                const double x = (middleSection.x + dx) * 16 + 8 - std::floor(f.eye[0]), yy = y * 16 + 8 - std::floor(f.eye[1]), z = (middleSection.z + dz) * 16 + 8 - std::floor(f.eye[2]);
                start.push_back({x * x + yy * yy + z * z, {middleSection.x + dx, y, middleSection.z + dz}});
            }
        std::stable_sort(start.begin(), start.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [distance, s] : start) {
            int went = 1 << source;
            if (s.x != middleSection.x) went |= 1 << int(s.x > middleSection.x ? Direction::East : Direction::West);
            if (s.z != middleSection.z) went |= 1 << int(s.z > middleSection.z ? Direction::South : Direction::North);
            visit(s, source, std::uint8_t(went));
        }
    }
    const Float3 middle{float(middleSection.x * 16 + 8), float(middleSection.y * 16 + 8), float(middleSection.z * 16 + 8)};
    const double top = (bottom + height) * 16, floor = bottom * 16;
    for (std::size_t head = 0; head < f.queue.size(); head++) {
        const SectionPos s = f.queue[head];
        const std::size_t i = slot(s.x, s.y, s.z);
        const std::uint64_t open = f.open[i];
        if (!(open & kLoaded)) continue;
        if (!(open & kEmpty)) f.reached.push_back(s);
        else if (!(open & kKnown)) f.emptied.push_back(s);
        const bool distant = std::abs(s.x - middleSection.x) > 3 || std::abs(s.y - middleSection.y) > 3 || std::abs(s.z - middleSection.z) > 3;
        for (int d = 0; d < 6; d++) {
            const int x = s.x + kSteps[d][0], y = s.y + kSteps[d][1], z = s.z + kSteps[d][2];
            if (!inView(middleSection, radius, x, z) || std::abs(y - middleSection.y) > radius || y < bottom || y >= bottom + height) continue;
            const std::size_t next = slot(x, y, z);
            const bool seen = f.nodes[next].seen == f.epoch;
            if (seen && !f.tracing) {  // 이미 퍼진 곳에 더해지는 것은 들어온 쪽(from)뿐이다. 그것은 일부만 열린 구역을 지날 때만 쓰이니, 나머지는 아래의 비싼 검사를 할 것도 없다
                const std::uint64_t there = f.open[next], faces = there & kAllOpen;
                if (!(there & kLoaded) || (there & kEmpty) || faces == 0 || faces == kAllOpen) continue;
            }
            const Node node = f.nodes[i];
            if (f.smartCull && (node.went >> opposite(d) & 1)) continue;
            if (f.smartCull && node.from && !(open & kEmpty)) {  // 아직 만들지 않은 구역은 열린 면이 하나도 없다
                bool through = false;
                for (int from = 0; from < 6 && !through; from++) through = (node.from >> from & 1) && (open >> (opposite(from) + d * 6) & 1);
                if (!through) continue;
            }
            if (f.smartCull && distant) {  // 카메라까지 되짚어 가는 길이 이미 퍼진 구역만 지나는가
                const double origin[3] = {s.x * 16.0, s.y * 16.0, s.z * 16.0};
                double at[3], step[3], length = 0;
                for (int a = 0; a < 3; a++) {
                    const bool along = kSteps[d][a] != 0, far = along ? middle[std::size_t(a)] > origin[a] : middle[std::size_t(a)] < origin[a];
                    at[a] = origin[a] + (far ? 16 : 0);
                    step[a] = f.eye[std::size_t(a)] - at[a];
                    length += step[a] * step[a];
                }
                for (double& v : step) v *= 28 / std::sqrt(length);  // ceil(sqrt(3) * 16)
                bool clear = true;
                for (;;) {
                    double left = 0;
                    for (int a = 0; a < 3; a++) left += (at[a] - f.eye[std::size_t(a)]) * (at[a] - f.eye[std::size_t(a)]);
                    if (left <= 3600) break;
                    for (int a = 0; a < 3; a++) at[a] += step[a];
                    if (at[1] > top || at[1] < floor) break;
                    const int cx = section(at[0]), cy = section(at[1]), cz = section(at[2]);
                    if (!inside(cx, cy, cz) || f.nodes[slot(cx, cy, cz)].seen != f.epoch) {
                        clear = false;
                        break;
                    }
                }
                if (!clear) continue;
            }
            if (seen) f.nodes[next].from |= std::uint8_t(1 << d);
            else visit({x, y, z}, d, std::uint8_t(node.went | 1 << d), node.step + 1);
        }
    }
    // 격자에서는 이 거리가 곧 앞뒤 순서다 (시선을 따라가면 늘 커진다)
    std::stable_sort(f.reached.begin(), f.reached.end(), [&](const SectionPos& a, const SectionPos& b) { return distanceOf(a, middleSection) < distanceOf(b, middleSection); });
}

std::vector<std::uint32_t> Terrain::farFirst(const std::vector<Float3>& centers, const SectionPos& at, const Double3& eye) {
    const Float3 corner = cornerOf(at, eye);
    const std::vector<std::uint8_t> bytes = sortedIndices(centers, {-corner[0], -corner[1], -corner[2]});
    std::vector<std::uint32_t> wide(centers.size() * 6);  // 한 번에 몰아 그리려고 폭을 맞춘다
    if (centers.size() * 4 < 65536)
        for (std::size_t i = 0; i < wide.size(); i++) wide[i] = std::uint32_t(bytes[i * 2] | bytes[i * 2 + 1] << 8);
    else std::memcpy(wide.data(), bytes.data(), bytes.size());
    return wide;
}

std::array<int, 3> Terrain::sideOf(const SectionPos& eye, const SectionPos& at) { return {std::clamp(eye.x - at.x, -1, 1), std::clamp(eye.y - at.y, -1, 1), std::clamp(eye.z - at.z, -1, 1)}; }

// LevelRenderer.scheduleTranslucentSectionResort: 가까운 구역은 늘, 나머지는 한 프레임에 여덟에 하나씩 돌아가며 본다. 정렬은 작업자가 한다
void Terrain::resort(const Camera& camera) {
    if (visible.empty()) return;
    const std::array<int, 3> block{mth::floor(camera.position[0]), mth::floor(camera.position[1]), mth::floor(camera.position[2])};
    const bool fresh = block != sortedAt;
    sortedAt = block;
    const auto consider = [&](Cell& c, bool close) {
        if (!c.vertices[2] || c.flat || !c.centers || c.sortAsked != c.sortTaken) return;  // 이미 시켜 두었으면 그 답을 기다린다
        const std::array<int, 3> side = sideOf(center, c.at);
        if (side == c.side && !(fresh && (close || side[0] == 0 || side[1] == 0 || side[2] == 0))) return;
        c.side = side;
        wanted.push_back({-1, std::size_t(&c - cells.data()), c.version, nullptr, c.at, camera.position, c.centers, ++c.sortAsked});  // 만드는 일보다 먼저
    };
    const int middle[3] = {center.x * 16 + 8, center.y * 16 + 8, center.z * 16 + 8};
    for (const std::size_t i : visible) {
        const int o[3] = {cells[i].at.x * 16, cells[i].at.y * 16, cells[i].at.z * 16};
        bool close = true;
        for (int a = 0; a < 3 && close; a++) close = middle[a] > o[a] - 32 && middle[a] < o[a] + 16 + 32;
        if (close) consider(cells[i], true);
    }
    resortAt %= visible.size();
    for (std::size_t left = std::max<std::size_t>(visible.size() / 8, 15); left-- > 0; resortAt++) consider(cells[visible[resortAt % visible.size()]], false);
}

// 층마다 같은 버퍼를 쓰는 것끼리 처음 나온 차례(가까운 것부터)로 묶는다. 앞뒤를 맞춰야 하는 반투명 면만 먼 것부터 늘어놓고, 버퍼가 바뀔 때마다 끊는다 (LevelRenderer.extractSectionDrawGroups)
void Terrain::buildCommands(const Camera& camera, bool sorting) {
#if MC >= 260400
    static_assert(sizeof(Instance) == 24);
    instances.clear();  // 층마다 하나 (LevelRenderer.extractSectionDrawGroups)
#else
    static_assert(sizeof(Instance) == 16);
    instances.resize(visible.size());
#endif
    std::uint32_t largest = 1;
    last = {int(visible.size()), int(reached.size()), 0, 0, vertexArena.bytes() + orderArena.bytes()};
    constexpr int layers = 3;
    std::size_t recent[layers]{};
    for (int layer = 0; layer < layers; layer++) entries[layer].clear(), batches[layer].clear();
    spots = false;
    const auto batchOf = [&](int layer, int page, int order, bool inOrder) {
        auto& list = batches[layer];
        std::size_t& at = recent[layer];
        const auto same = [&](const Batch& b) { return b.page == page && b.order == order; };
        if (at < list.size() && same(list[at])) return at;
        at = inOrder ? list.size() : std::size_t(std::find_if(list.begin(), list.end(), same) - list.begin());
        if (at == list.size()) list.push_back({page, order, 0, 0});
        return at;
    };
    const auto record = [&](int layer, std::size_t i, const Cell& c, const gpu::Arena::Piece& piece, std::uint32_t first, std::uint32_t count) {
        const bool water = layer == int(Layer::Translucent), own = water && !c.flat;
        const std::size_t batch = batchOf(layer, piece.page, own ? c.order.page : -1, water && sorting);
        batches[layer][batch].count++;
#if MC >= 260400
        entries[layer].push_back({batch, {count * 6, 1, own ? c.order.offset * 6 : 0, std::int32_t(first * 4), std::uint32_t(i)}});
#else
        entries[layer].push_back({batch, {count * 6, 1, own ? c.order.offset * 6 : 0, std::int32_t((piece.offset + first) * 4), std::uint32_t(i)}});
#endif
        if (!own) largest = std::max(largest, count);
    };
    const auto add = [&](int layer, std::size_t i, const Cell& c, std::uint32_t first, std::uint32_t count) {
        record(layer, i, c, c.vertices[layer], first, count);
        last.quads += int(count);
    };
    const auto pick = [&](int layer, std::size_t i, const Cell& c, const Float3& corner) {
        if (!c.vertices[layer]) return;
#if MC >= 260400
        constexpr int kStep = sizeof(BlockFace) / kTexel;
        const int faces = int(c.faces[std::size_t(layer)]), start = int(c.vertices[layer].offset) * kStep;
        i = instances.size();
        instances.push_back({{c.at.x * 16, c.at.y * 16, c.at.z * 16}, options.fadeSeconds <= 0 ? 1.0f : std::min(1.0f, float((now - c.since) / options.fadeSeconds)), {start, start + faces * kStep}});
        if (c.groups[layer].empty()) return add(layer, i, c, 0, std::uint32_t(faces));
#else
        if (c.groups[layer].empty()) return add(layer, i, c, 0, c.vertices[layer].size);
#endif
        std::uint32_t first = 0, count = 0;
        for (const Group& g : c.groups[layer]) {
            if (options.facingCull && g.facing < 6) {
                const float eye = -corner[g.facing < 2 ? 1 : g.facing < 4 ? 2 : 0];
                if (g.facing % 2 ? eye < g.plane - 0.01f : eye > g.plane + 0.01f) continue;
            }
            if (count && first + count == g.first) {
                count += g.count;
                continue;
            }
            if (count) add(layer, i, c, first, count);
            first = g.first, count = g.count;
        }
        if (count) add(layer, i, c, first, count);
    };
    for (std::size_t i = 0; i < visible.size(); i++) {
        const Cell& c = cells[visible[i]];
        spots = spots || c.spots;
#if MC < 260400
        instances[i] = {{c.at.x * 16, c.at.y * 16, c.at.z * 16}, options.fadeSeconds <= 0 ? 1.0f : std::min(1.0f, float((now - c.since) / options.fadeSeconds))};
#endif
        const Float3 corner = cornerOf(c.at, camera.position);
        for (int layer = 0; layer < (sorting ? 2 : 3); layer++) pick(layer, i, c, corner);
    }
    if (sorting)
        for (std::size_t i = visible.size(); i-- > 0;)
            if (const Cell& c = cells[visible[i]]; c.vertices[2]) pick(2, i, c, cornerOf(c.at, camera.position));
    int total = 0;
    for (int layer = 0; layer < layers; layer++)
        for (Batch& b : batches[layer]) b.first = std::exchange(total, total + b.count), b.count = 0;
    all.resize(std::size_t(total));
    for (int layer = 0; layer < layers; layer++)
        for (const Entry& e : entries[layer]) {
            Batch& b = batches[layer][e.batch];
            all[std::size_t(b.first + b.count++)] = e.command;
        }
    last.commands = total;
    if (all.empty()) return;
    commands = gfx.device.transient(all.data(), all.size() * sizeof all[0], 16);
    sections = gfx.device.transient(instances.data(), instances.size() * sizeof(Instance), 16);
    uniform = gfx.uniform(Std140().mat4(camera.view).ivec2(atlasWidth, atlasHeight));
    quadIndices = gfx.device.quadIndices(int(largest));
}

void Terrain::update(World& world, const Camera& camera, double seconds, bool smartCull, int priority, bool sorting, const Camera* other, const Camera* inner) {
    now = seconds;
    {
        std::lock_guard guard(lock);
        for (Built& b : done) ready.push_back(std::move(b));
        done.clear();
    }
    // 몰려와도 한 프레임에 2 ms 까지만 올린다. 남은 것은 다음 프레임에
    { PROFILE(" 구역 올리기"); for (const auto begun = std::chrono::steady_clock::now(); !ready.empty() && std::chrono::steady_clock::now() - begun < std::chrono::milliseconds(2); ready.pop_front()) take(ready.front()); }

    { PROFILE(" 자리 옮기기"); moveTo({section(camera.position[0]), section(camera.position[1]), section(camera.position[2])}); }
    { PROFILE(" 바뀐 구역 받기"); world.consumeDirty([&](SectionPos s, bool player) {
        Cell* c = cellAt(s.x, s.y, s.z);
        if (!c) return;
        c->dirty = true, c->playerChanged |= player;
        touchViews(*c, false);
        // 이미 그리던 구역이면 다시 만든 다음에 열린 면이 달라졌을 때만 가림을 다시 셈한다 (take)
        if (c->state == Cell::Uncompiled || !world.loaded(s.x, s.z) || world.empty(s) != (c->state == Cell::Empty)) graphDirty = true;
    }); }
    const std::array<int, 3> cell{mth::floor(camera.position[0] / 8), mth::floor(camera.position[1] / 8), mth::floor(camera.position[2] / 8)};
    if (cell != eighth || smartCull != lastSmartCull) graphDirty = moved = true;
    eighth = cell, lastSmartCull = smartCull;
    { PROFILE(" 보이는 구역 받기"); takeFlood(world); }
    // 청크가 이어서 오는 동안에는 답을 받고 다시 시키는 일이 잦아지지 않게 사이를 둔다. 카메라가 옮겨 간 때는 바로 시킨다
    if (const auto clock = std::chrono::steady_clock::now(); graphDirty && !flooding && (moved || clock - floodAt > std::chrono::milliseconds(20))) {
        PROFILE(" 보이는 구역 시키기");
        floodAt = clock, moved = false;
        startFlood(world, camera, smartCull);
    }

    visible.clear();
    wanted.clear(), urgent.clear();
    // 고개를 돌리면 아직 안 만든 구역이 한꺼번에 수백 개 보인다. 만들려면 둘레를 본떠야 하는데(0.01 ms 씩), 작업자가 밀려 있으면 어차피 기다린다.
    // 그래서 한 프레임에 1.5 ms 까지만, 밀린 것이 많지 않을 때만 시킨다. 가까운 것부터이고 남은 것은 다음 프레임에
    leftover = false;
    std::chrono::steady_clock::time_point begun{};
    { PROFILE(" 고르고 만들 것 본뜨기");
    const auto request = [&](std::size_t i, const Float3& o, bool main) {
        Cell& c = cells[i];
        if (leftover && !c.playerChanged) return;
        if (c.state == Cell::Uncompiled && !world.readyToMesh(c.at.x, c.at.z)) return;
        if (wanted.empty()) begun = std::chrono::steady_clock::now();
        if (!c.playerChanged && (pending + int(wanted.size()) >= 512 || (wanted.size() % 8 == 7 && std::chrono::steady_clock::now() - begun > std::chrono::microseconds(1500)))) {
            leftover = true;
            return;
        }
        c.dirty = false;
        const double dx = o[0] + 8, dy = o[1] + 8, dz = o[2] + 8;
        Job job{dx * dx + dy * dy + dz * dz, i, ++c.version, world.snapshot(c.at), c.at, camera.position, nullptr, 0, tracking};
        const int x = c.at.x * 16 + 8 - mth::floor(camera.position[0]), y = c.at.y * 16 + 8 - mth::floor(camera.position[1]), z = c.at.z * 16 + 8 - mth::floor(camera.position[2]);
        const bool atOnce = (priority != 0 && c.playerChanged) || (priority == 2 && double(x) * x + double(y) * y + double(z) * z < 768);
        (main && atOnce ? urgent : wanted).push_back(std::move(job));
        c.playerChanged = false;
    };
    for (const std::size_t i : reached) {
        Cell& c = cells[i];
        const Float3 o = cornerOf(c.at, camera.position);
        if (!camera.sees(o[0], o[1], o[2], o[0] + 16, o[1] + 16, o[2] + 16)) continue;
        visible.push_back(i);
        if (c.dirty) request(i, o, true);
    }
    if (other) {
        if (!ortho) ortho = std::make_unique<Ortho[]>(2);
        const std::size_t limit = wanted.size() + 4;
        int remaining = 64;  // 이웃 청크를 기다리는 구역이 많아도 조금씩만 확인한다
        for (int j = 0; j < (inner ? 2 : 1); j++) {
            Ortho& side = ortho[j];
            side.select(*this, world, j == 0 && inner ? *inner : *other);
            side.sync(*this, world);
            // 본 화면을 먼저 채우고, 남은 일은 다음 프레임에 이어서 한다.
            while (!side.requests.empty() && wanted.size() < limit && !leftover && remaining > 0) {
                --remaining;
                const auto i = side.requests.back();
                Cell& c = cells[i];
                if (side.slots[i].inside && c.dirty && !world.empty(c.at)) {
                    request(i, cornerOf(c.at, camera.position), false);
                    if (leftover) break;
                }
                side.slots[i].wanted = false;
                side.requests.pop_back();
            }
        }
        if (!ortho[0].requests.empty() || !ortho[1].requests.empty()) leftover = true;
    }
    }
    if (!urgent.empty()) {  // 이번 프레임에 보여야 하는 것. 바닐라는 하나씩 만들지만 같은 것을 여러 스레드로 나눠 만든다
        PROFILE(" 바로 만들기");
        std::vector<Built> built(urgent.size());
        std::for_each(std::execution::par, urgent.begin(), urgent.end(), [&](const Job& j) { built[std::size_t(&j - urgent.data())] = build(j); });
        for (Built& b : built) ++pending, take(b);
    }
    if (other) for (int j = 0; j < (inner ? 2 : 1); j++) {
        if (!urgent.empty()) ortho[j].sync(*this, world);
        ortho[j].upload(*this);
    }
    if (std::exchange(uploaded, false)) gfx.device.barrier();
    if (sorting) { PROFILE(" 정렬 시키기"); resort(camera); }
    if (!wanted.empty()) {
        pending += int(wanted.size());
        std::lock_guard guard(lock);
        for (Job& j : wanted) jobs.push(std::move(j));
        wake.notify_all();
    }
    PROFILE(" 그리기 명령");
    buildCommands(camera, sorting);
    // 공용 색인 버퍼는 다른 그리기에서 커질 수 있어 매번 다시 받는다.
    if (other) quadIndices = gfx.device.quadIndices(std::max(ortho[0].largest, ortho[1].largest));
}

gpu::Buffer& Terrain::statePage(int p) {
    if (statePages.size() <= std::size_t(p)) statePages.resize(std::size_t(p)+1);
    auto& page = statePages[p];
    if (!page) {
        const auto unit = MC >= 260400 ? 32 : 112;
        page = gfx.device.createBuffer(16 * (vertexArena.page(p).length / unit), VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT);
        gfx.device.zero(*page);
    }
    return *page;
}

void Terrain::trackStates(bool on) {
    if (on == tracking) return;
    if (!on) statePages.clear();
    else for (auto& c : cells) {
        for (const auto& p : c.vertices) if (p) statePage(p.page);
        if (c.state == Cell::Compiled) c.dirty = true, touchViews(c,true);
    }
    tracking = on;
}

void Terrain::bindStates(gpu::RenderPass& pass, int p) const {
    const auto& b = statePages[p];
    pass.setUniform("FaceStates",{b->handle,0,b->size});
}

void Terrain::drawLayer(gpu::RenderPass& pass, int layer, const gpu::PipelinePtr& program) const {
    if (batches[layer].empty()) return;
    pass.setPipeline(program);
    issue(pass,batches[layer]);
}

void Terrain::draw(Layer layer, gpu::RenderPass& pass, const gpu::Texture& atlas, const gpu::SamplerInfo& sampler, const gpu::Texture& lightmap, const char* pipeline) const {
    const auto& list = batches[int(layer)];
    if (list.empty()) return;
    constexpr const char* stages[]{"solid","cutout","translucent"};
    if (!gfx.scene || !gfx.scene->bind(pass, stages[int(layer)], {}))
        pass.setPipeline(pipeline ? gfx.pipeline(pipeline) : pipelines[int(layer)]);
    gfx.bindDefaults(pass);
    pass.setUniform("TerrainUniform", uniform);
    pass.setTexture("Sampler0", atlas, sampler);
    pass.setTexture("Sampler2", lightmap, {true, true});
    issue(pass, list);
}

void Terrain::drawView(gpu::RenderPass& pass, View view, const gpu::PipelinePtr& solid, const gpu::PipelinePtr& cutout) const {
    if (view != View::Main && !ortho) return;
    if (view != View::Main) return ortho[view == View::Secondary ? 0 : 1].draw(*this, pass, solid, cutout);
    for (int layer : {0, 1}) if (!batches[layer].empty()) {
        pass.setPipeline(layer == 0 ? solid : cutout);
        issue(pass, batches[layer]);
    }
}

void Terrain::issue(gpu::RenderPass& pass, const std::vector<Batch>& list) const {
#if MC >= 260400
    pass.setVertexBuffer(0, sections);
#else
    pass.setVertexBuffer(1, sections);
#endif
    constexpr std::size_t size = sizeof(VkDrawIndexedIndirectCommand);
    for (const Batch& b : list) {
#if MC >= 260400
        pass.setUniform("TerrainVertexBuffer", vertexArena.page(b.page));
#else
        pass.setVertexBuffer(0, vertexArena.page(b.page));
#endif
        if (tracking) bindStates(pass,b.page);
        pass.setIndexBuffer(b.order < 0 ? quadIndices : orderArena.page(b.order));
        pass.drawIndexedIndirect({commands.buffer, commands.offset + VkDeviceSize(b.first) * size, VkDeviceSize(b.count) * size}, b.count);
    }
}

bool Terrain::shown(int x, int y, int z) const {
    const Cell* c = cellAt(x >> 4, y >> 4, z >> 4);
    if (!c || c->state == Cell::Uncompiled) return false;
    return options.fadeSeconds <= 0 || (now - c->since) / options.fadeSeconds >= 0.3;
}

Terrain::Stats Terrain::stats() {
    std::lock_guard guard(lock);
    last.waiting = int(jobs.size()), last.idle = int(workers.size()) - working;
    return last;
}

int Terrain::drawn(const Camera& camera) const {
    // 바닐라는 고개를 돌릴 때 빈 곳이 보이지 않게, 카메라가 든 8칸짜리 상자가 다 보일 만큼 뒤에서 본 것을 센다 (Frustum.offsetToFullyIncludeCameraCube)
    const Float3 ahead = camera.rotation.rotate({0, 0, -1});
    Double3 eye = camera.position, low, high;
    for (std::size_t a = 0; a < 3; a++) low[a] = std::floor(eye[a] / 8) * 8, high[a] = std::ceil(eye[a] / 8) * 8;
    const auto at = [&](const Double3& p) { return Float3{float(p[0] - eye[0]), float(p[1] - eye[1]), float(p[2] - eye[2])}; };
    for (int i = 0; i < 64; i++) {
        const Float3 l = at(low), h = at(high);
        if (camera.sees(h[0], h[1], h[2], l[0], l[1], l[2])) break;  // 거꾸로 넣으면 다 들어왔는지를 본다
        for (std::size_t a = 0; a < 3; a++) eye[a] -= double(ahead[a] * 4);
    }
    int n = 0;
    for (const std::size_t i : reached) {
        const Cell& c = cells[i];
        if (!(c.vertices[0] || c.vertices[1] || c.vertices[2])) continue;
        const Float3 o = cornerOf(c.at, eye);
        n += camera.sees(o[0], o[1], o[2], o[0] + 16, o[1] + 16, o[2] + 16);
    }
    return n;
}

#if MC >= 260400
std::vector<std::pair<bool, std::uint32_t>> Terrain::columns(const World& world) const {  // DebugEntryChunkSectionStatus
    const int r = options.renderDistance;
    std::vector<std::pair<bool, std::uint32_t>> out(std::size_t(grid * grid));
    const auto slot = [&](int x, int z) -> auto& { return out[std::size_t((x - center.x + r) * grid + z - center.z + r)]; };
    for (const std::size_t i : visible) if (const SectionPos p = cells[i].at; std::abs(p.x - center.x) <= r && std::abs(p.z - center.z) <= r) slot(p.x, p.z).first = true;
    for (int x = center.x - r; x <= center.x + r; x++) for (int z = center.z - r; z <= center.z + r; z++) {
        bool drawn = false, asked = false;
        for (int y = bottom + height - 1; y >= bottom && !drawn; y--) {
            const Cell* c = cellAt(x, y, z);
            asked |= c->state == Cell::Uncompiled && !c->dirty;
            drawn = c->vertices[0] || c->vertices[1] || c->vertices[2];
        }
        slot(x, z).second = drawn ? 0xff00ff00u : asked ? 0xffffff00u : world.loaded(x, z) ? 0xff000000u : 0xffff0000u;
    }
    return out;
}
#endif

static std::uint32_t hue(float h) {  // Mth.hsvToRgb(h, 0.9, 0.9)
    const int i = int(h * 6) % 6;
    const float f = h * 6 - float(i), v = 0.9f, s = 0.9f, p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
    const float rgb[6][3]{{v, t, p}, {q, v, p}, {p, v, t}, {p, q, v}, {t, p, v}, {v, p, q}};
    std::uint32_t out = 0xff000000u;
    for (int k = 0; k < 3; k++) out |= std::uint32_t(std::clamp(int(rgb[i][k] * 255), 0, 255)) << (16 - 8 * k);
    return out;
}

void Terrain::debugCulling(Gizmos& gizmos, bool paths, bool faces) const {
    for (const std::size_t i : visible) {
        const Cell& c = cells[i];
        if (i >= traced.size() || traced[i].seen != tracedEpoch) continue;
        const auto at = [&](int d, int far) { return Double3{c.at.x * 16.0 + 8 + kSteps[d][0] * far, c.at.y * 16.0 + 8 + kSteps[d][1] * far, c.at.z * 16.0 + 8 + kSteps[d][2] * far}; };
        if (paths) {
            const std::uint32_t color = traced[i].step ? hue(float(traced[i].step) / 50) : 0xff000000u;
            for (int d = 0; d < 6; d++) if (traced[i].from >> d & 1) gizmos.line(at(d, 0), at(d, -16), color);
        }
        if (!faces || !(c.vertices[0] || c.vertices[1] || c.vertices[2])) continue;
        bool blocked = false;
        for (int a = 0; a < 6; a++)
            for (int b = 0; b < 6; b++)
                if (!(c.openFaces >> (a + b * 6) & 1)) blocked = true, gizmos.line(at(a, 8), at(b, 8), 0xffff0000u);
        if (!blocked) continue;
        const double x = c.at.x * 16.0, y = c.at.y * 16.0, z = c.at.z * 16.0;
        gizmos.cuboid(Box{{x + .5, y + .5, z + .5}, {x + 15.5, y + 15.5, z + 15.5}}, 0x33e6e600u, true);
    }
}

void Terrain::debugOctree(Gizmos& gizmos, ModelDrawer& drawer, const Camera& camera) const {
    int size = 2;
    while (size < grid) size *= 2;
    const int radius = options.renderDistance;
    const SectionPos root{center.x - radius, size >= height ? bottom : center.y - radius, center.z - radius};
    if (treeEpoch != epoch || tree.empty()) {
        treeEpoch = epoch;
        tree.clear();
        tree.push_back({});
        for (const auto i : reached) {
            const auto p = cells[i].at;
            SectionPos base = root;
            std::size_t parent = 0;
            for (int half = size/2; half; half /= 2) {
                const int x = p.x >= base.x + half, y = p.y >= base.y + half, z = p.z >= base.z + half;
                const int slot = x*4 + y*2 + z;
                if (half == 1) {
                    tree[parent][slot] = -1 - int(i);
                    break;
                }
                if (!tree[parent][slot]) {
                    tree[parent][slot] = int(tree.size());
                    tree.push_back({});
                }
                parent = std::size_t(tree[parent][slot]);
                base.x += x*half, base.y += y*half, base.z += z*half;
            }
        }
    }
    int count = 0;
    const auto visit = [&](auto& self, int node, SectionPos base, int span, int depth, bool full, bool close) -> void {
        if (node < 0) base = cells[std::size_t(-node-1)].at;
        if (!full) {
            const auto lo = cornerOf(base, camera.position);
            const auto hi = cornerOf({base.x+span, base.y+span, base.z+span}, camera.position);
            if (!camera.sees(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2])) return;
            // 반대편 꼭짓점도 여섯 면 안이면 자식 검사를 생략한다. 잎은 부모의 판정을 쓴다.
            full = node >= 0 && camera.sees(hi[0], hi[1], hi[2], lo[0], lo[1], lo[2]);
        }
        const int dx = center.x - base.x, dy = center.y - base.y, dz = center.z - base.z;
        const auto nearAxis = [span](int d) { return d >= -2 && d < span+2; };
        close = close && nearAxis(dx) && nearAxis(dy) && nearAxis(dz);
        const double x = base.x*16.0, y = base.y*16.0, z = base.z*16.0, side = span*16.0, pad = 0.1*depth;
        if (node < 0) gizmos.label(drawer, {x+8,y+8,z+8}, ++count, close ? 0xff00ff00u : 0xffffffffu, 4.8f);
        const auto channel = [span](float step) {
            const float s = float(span + 5)*step;
            return std::uint32_t(((s-std::floor(s))*0.9f + 0.1f)*255);
        };
        const auto color = (full ? 0x66000000u : 0xff000000u) | channel(0.3f)<<16 | channel(0.8f)<<8 | channel(0.5f);
        gizmos.cuboid({{x+pad,y+pad,z+pad}, {x+side-pad,y+side-pad,z+side-pad}}, color);
        if (node < 0) return;
        // 가운데에서 가장 멀리 떨어진 축부터 갈라 카메라가 있는 쪽을 먼저 방문한다.
        const int half = span/2, ax = std::abs(2*dx+1-span), ay = std::abs(2*dy+1-span), az = std::abs(2*dz+1-span);
        const int first = ax > ay && ax > az ? 4 : ay > ax && ay > az ? 2 : 1;
        const int second = first == 4 ? (ay > az ? 2 : 1) : first == 2 ? (ax > az ? 4 : 1) : (ax > ay ? 4 : 2);
        const int third = 7 - first - second;
        const int front = (dx >= half)*4 + (dy >= half)*2 + (dz >= half);
        for (int i = 0; i < 8; ++i) {
            const int slot = front ^ ((i & 4 ? first : 0) | (i & 2 ? second : 0) | (i & 1 ? third : 0));
            const int child = tree[std::size_t(node)][slot];
            if (child) self(self, child, {base.x + (slot & 4 ? half : 0), base.y + (slot & 2 ? half : 0), base.z + (slot & 1 ? half : 0)},
                            half, depth+1, full, close);
        }
    };
    visit(visit, 0, root, size, 0, false, true);
}

}  // namespace mc
