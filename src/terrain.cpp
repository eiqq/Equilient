#include "terrain.h"
#include "gizmos.h"

#include <algorithm>
#include <cstring>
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

}  // namespace

Terrain::Terrain(RenderContext& context, const World& world, const Mesher& m, int aw, int ah, Options o)
    : gfx(context), mesher(m), options(o), atlasWidth(aw), atlasHeight(ah), grid(o.renderDistance * 2 + 1), height(world.sectionCount()), bottom(world.minSection()),
      cells(std::size_t(grid * grid * height)), nodes(cells.size()),
      vertexArena(context.device, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 4 * sizeof(BlockVertex), (32 << 20) / (4 * sizeof(BlockVertex))),
      orderArena(context.device, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, 24, (4 << 20) / 24) {
    const char* names[] = {"solid_terrain_multidraw", "cutout_terrain_multidraw", "translucent_terrain_multidraw"};
    for (int i = 0; i < 3; i++) pipelines[i] = gfx.pipeline(names[i]);
    const int count = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 6);
    for (int i = 0; i < count; i++) workers.emplace_back([this] { work(); });
}

Terrain::~Terrain() {
    {
        std::lock_guard guard(lock);
        stopping = true;
    }
    wake.notify_all();
    for (auto& w : workers) w.join();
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
        }
        Built b = build(job);
        std::lock_guard guard(lock);
        done.push_back(std::move(b));
    }
}

Terrain::Built Terrain::build(const Job& job) {
    Built b;
    b.cell = job.cell, b.version = job.version, b.started = std::chrono::steady_clock::now().time_since_epoch().count();
    try {
        b.mesh = mesher.build(*job.region);
        for (int i = 0; i < 2; i++) b.groups[i] = groupByFacing(b.mesh.layers[std::size_t(i)]);
        const auto& water = b.mesh.layers[2];
        for (int axis = 0; axis < 3 && !water.empty() && !b.flat; axis++) {
            const float plane = (&water[0].x)[axis];
            b.flat = std::all_of(water.begin(), water.end(), [&](const BlockVertex& v) { return (&v.x)[axis] == plane; });
        }
    } catch (...) {
        b.error = std::current_exception();
    }
    return b;
}

// 축에 나란한 면을 바라보는 방향끼리 모은다. 묶음 안의 순서는 그대로라 겹친 면의 위아래가 바뀌지 않는다
std::vector<Terrain::Group> Terrain::groupByFacing(std::vector<BlockVertex>& v) {
    const std::size_t quads = v.size() / 4;
    std::vector<std::uint8_t> facing(quads, 6);
    Group groups[7];
    for (int i = 0; i < 6; i++) groups[i].facing = i, groups[i].plane = i % 2 ? std::numeric_limits<float>::max() : std::numeric_limits<float>::lowest();
    for (std::size_t q = 0; q < quads; q++) {
        const BlockVertex* p = &v[q * 4];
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
    std::vector<BlockVertex> sorted(v.size());
    for (std::size_t q = 0; q < quads; q++) std::memcpy(&sorted[std::size_t(at[facing[q]]++) * 4], &v[q * 4], 4 * sizeof(BlockVertex));
    v = std::move(sorted);
    return out;
}

std::size_t Terrain::indexOf(int x, int y, int z) const { return std::size_t((mod(z, grid) * height + y - bottom) * grid + mod(x, grid)); }

Terrain::Cell* Terrain::cellAt(int x, int y, int z) {
    if (y < bottom || y >= bottom + height || std::abs(x - center.x) > options.renderDistance || std::abs(z - center.z) > options.renderDistance) return nullptr;
    return &cells[indexOf(x, y, z)];
}

void Terrain::reset(Cell& c) {
    for (auto& p : c.vertices) vertexArena.release(p);
    orderArena.release(c.order);
    const std::uint32_t version = c.version + 1;
    c = {};
    c.version = version;
}

void Terrain::clear() {
    for (Cell& c : cells) reset(c);
    center = {INT_MIN, INT_MIN, INT_MIN};
    eighth = sortedAt = {INT_MIN, INT_MIN, INT_MIN};
    reached.clear(), visible.clear();
    graphDirty = true;
}

void Terrain::moveTo(const SectionPos& to) {
    if (center.x == to.x && center.y == to.y && center.z == to.z) return;
    center = to;
    graphDirty = true;
    for (int x = to.x - options.renderDistance; x <= to.x + options.renderDistance; x++)
        for (int z = to.z - options.renderDistance; z <= to.z + options.renderDistance; z++)
            for (int y = bottom; y < bottom + height; y++) {
                Cell& c = cells[indexOf(x, y, z)];
                if (c.at.x == x && c.at.y == y && c.at.z == z) continue;
                reset(c);
                c.at = {x, y, z};
            }
}

void Terrain::take(Built& b) {
    pending--;
    if (b.error) std::rethrow_exception(b.error);
    Cell& c = cells[b.cell];
    if (c.version != b.version) return;  // 그사이 다시 시켰거나 다른 자리가 되었다
    for (auto& p : c.vertices) vertexArena.release(p);
    orderArena.release(c.order);
    for (int i = 0; i < 3; i++) {
        const auto& v = b.mesh.layers[std::size_t(i)];
        c.vertices[i] = vertexArena.upload(v.data(), std::uint32_t(v.size() / 4));
        c.groups[i] = std::move(b.groups[i]);
    }
    c.centers = std::move(b.mesh.centers);
    c.flat = b.flat;
    c.side[0] = 2;  // 다음에 정렬한다
    c.blockEntities = std::move(b.mesh.blockEntities);
    if (c.state != Cell::Compiled || c.openFaces != b.mesh.openFaces) graphDirty = true;
    c.state = Cell::Compiled;
    c.openFaces = b.mesh.openFaces;
    if (c.since == 0) c.since = now;
    if (rebuilt) rebuilt(c.at, b.started);
}

// SectionOcclusionGraph.runUpdates: 카메라가 있는 구역부터 뚫린 면을 따라 퍼진다
void Terrain::flood(const World& world, const Camera& camera, bool smartCull) {
    epoch++;
    reached.clear();
    std::vector<std::size_t> queue;
    auto visit = [&](std::size_t i, int from, std::uint8_t went) {
        nodes[i] = {epoch, std::uint8_t(from < 0 ? 0 : 1 << from), went};
        queue.push_back(i);
    };
    const int radius = options.renderDistance;
    if (cellAt(center.x, center.y, center.z)) visit(indexOf(center.x, center.y, center.z), -1, 0);
    else {
        const bool below = center.y < bottom;
        const int y = below ? bottom : bottom + height - 1, source = int(below ? Direction::Up : Direction::Down);
        std::vector<std::pair<double, std::size_t>> start;
        for (int dx = -radius; dx <= radius; dx++)
            for (int dz = -radius; dz <= radius; dz++) {
                if (!inView(center, radius, center.x + dx, center.z + dz)) continue;
                const double x = (center.x + dx) * 16 + 8 - std::floor(camera.position[0]), yy = y * 16 + 8 - std::floor(camera.position[1]), z = (center.z + dz) * 16 + 8 - std::floor(camera.position[2]);
                start.emplace_back(x * x + yy * yy + z * z, indexOf(center.x + dx, y, center.z + dz));
            }
        std::stable_sort(start.begin(), start.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [distance, i] : start) {
            const SectionPos& s = cells[i].at;
            int went = 1 << source;
            if (s.x != center.x) went |= 1 << int(s.x > center.x ? Direction::East : Direction::West);
            if (s.z != center.z) went |= 1 << int(s.z > center.z ? Direction::South : Direction::North);
            visit(i, source, std::uint8_t(went));
        }
    }
    const Float3 middle{float(center.x * 16 + 8), float(center.y * 16 + 8), float(center.z * 16 + 8)};
    const double top = (bottom + height) * 16, floor = bottom * 16;
    for (std::size_t head = 0; head < queue.size(); head++) {
        const std::size_t i = queue[head];
        Cell& c = cells[i];
        const SectionPos s = c.at;
        if (!world.loaded(s.x, s.z)) continue;
        if (world.empty(s)) {
            if (c.state != Cell::Empty) {
                const double since = c.since;
                reset(c);
                c.at = s, c.state = Cell::Empty, c.dirty = false, c.since = since == 0 ? now : since;
            }
        } else {
            if (c.state == Cell::Empty) c.state = Cell::Uncompiled, c.dirty = true;
            reached.push_back(i);
        }
        const bool distant = std::abs(s.x - center.x) > 3 || std::abs(s.y - center.y) > 3 || std::abs(s.z - center.z) > 3;
        for (int d = 0; d < 6; d++) {
            const int x = s.x + kSteps[d][0], y = s.y + kSteps[d][1], z = s.z + kSteps[d][2];
            if (!inView(center, radius, x, z) || std::abs(y - center.y) > radius || y < bottom || y >= bottom + height) continue;
            const Node node = nodes[i];
            if (smartCull && (node.went >> opposite(d) & 1)) continue;
            if (smartCull && node.from) {
                bool open = false;
                for (int f = 0; f < 6 && !open; f++)
                    open = (node.from >> f & 1) && (c.state == Cell::Empty || (c.state == Cell::Compiled && (c.openFaces >> (opposite(f) + d * 6) & 1)));
                if (!open) continue;
            }
            if (smartCull && distant) {  // 카메라까지 되짚어 가는 길이 이미 퍼진 구역만 지나는가
                const double origin[3] = {s.x * 16.0, s.y * 16.0, s.z * 16.0};
                double at[3], step[3], length = 0;
                for (int a = 0; a < 3; a++) {
                    const bool along = kSteps[d][a] != 0, far = along ? middle[std::size_t(a)] > origin[a] : middle[std::size_t(a)] < origin[a];
                    at[a] = origin[a] + (far ? 16 : 0);
                    step[a] = camera.position[std::size_t(a)] - at[a];
                    length += step[a] * step[a];
                }
                for (double& v : step) v *= 28 / std::sqrt(length);  // ceil(sqrt(3) * 16)
                bool open = true;
                for (;;) {
                    double left = 0;
                    for (int a = 0; a < 3; a++) left += (at[a] - camera.position[std::size_t(a)]) * (at[a] - camera.position[std::size_t(a)]);
                    if (left <= 3600) break;
                    for (int a = 0; a < 3; a++) at[a] += step[a];
                    if (at[1] > top || at[1] < floor) break;
                    const int cx = section(at[0]), cy = section(at[1]), cz = section(at[2]);
                    if (!cellAt(cx, cy, cz) || nodes[indexOf(cx, cy, cz)].seen != epoch) {
                        open = false;
                        break;
                    }
                }
                if (!open) continue;
            }
            const std::size_t next = indexOf(x, y, z);
            if (nodes[next].seen == epoch) nodes[next].from |= std::uint8_t(1 << d);
            else visit(next, d, std::uint8_t(node.went | 1 << d));
        }
    }
    // 격자에서는 이 거리가 곧 앞뒤 순서다 (시선을 따라가면 늘 커진다)
    std::stable_sort(reached.begin(), reached.end(), [&](std::size_t a, std::size_t b) { return distanceOf(cells[a].at, center) < distanceOf(cells[b].at, center); });
}

void Terrain::sort(Cell& c, const Camera& camera) {
    const Float3 corner = cornerOf(c.at, camera.position);
    const std::vector<std::uint8_t> bytes = sortedIndices(c.centers, {-corner[0], -corner[1], -corner[2]});
    std::vector<std::uint32_t> wide(c.centers.size() * 6);  // 한 번에 몰아 그리려고 폭을 맞춘다
    if (c.centers.size() * 4 < 65536)
        for (std::size_t i = 0; i < wide.size(); i++) wide[i] = std::uint32_t(bytes[i * 2] | bytes[i * 2 + 1] << 8);
    else std::memcpy(wide.data(), bytes.data(), bytes.size());
    orderArena.release(c.order);
    c.order = orderArena.upload(wide.data(), std::uint32_t(c.centers.size()));
}

// LevelRenderer.scheduleTranslucentSectionResort
void Terrain::resort(const Camera& camera) {
    const std::array<int, 3> block{mth::floor(camera.position[0]), mth::floor(camera.position[1]), mth::floor(camera.position[2])};
    const bool moved = block != sortedAt;
    sortedAt = block;
    auto consider = [&](Cell& c, bool near) {
        if (!c.vertices[2] || c.flat) return;
        const int side[3] = {std::clamp(center.x - c.at.x, -1, 1), std::clamp(center.y - c.at.y, -1, 1), std::clamp(center.z - c.at.z, -1, 1)};
        const bool fresh = std::equal(side, side + 3, c.side), aligned = side[0] == 0 || side[1] == 0 || side[2] == 0;
        if (fresh && !(moved && (near || aligned))) return;
        std::copy(side, side + 3, c.side);
        sort(c, camera);
    };
    auto isNear = [&](const Cell& c) {
        const int m[3] = {center.x * 16 + 8, center.y * 16 + 8, center.z * 16 + 8}, o[3] = {c.at.x * 16, c.at.y * 16, c.at.z * 16};
        for (int a = 0; a < 3; a++)
            if (m[a] <= o[a] - 32 || m[a] >= o[a] + 16 + 32) return false;
        return true;
    };
    for (const std::size_t i : visible) consider(cells[i], isNear(cells[i]));
}

void Terrain::buildCommands(const Camera& camera) {
    static_assert(sizeof(Instance) == 16);
    instances.resize(visible.size());
    all.clear();
    std::uint32_t largest = 1;
    last = {int(visible.size()), int(reached.size()), 0, 0, vertexArena.bytes() + orderArena.bytes()};
    for (std::size_t i = 0; i < visible.size(); i++) {
        const Cell& c = cells[visible[i]];
        instances[i] = {{c.at.x * 16, c.at.y * 16, c.at.z * 16}, options.fadeSeconds <= 0 ? 1.0f : std::min(1.0f, float((now - c.since) / options.fadeSeconds))};
    }
    for (int layer = 0; layer < 3; layer++) {
        entries.clear();
        bool onePage = true;
        auto add = [&](std::size_t i, const Cell& c, std::uint32_t first, std::uint32_t count, bool ordered) {
            const auto& piece = c.vertices[layer];
            onePage = onePage && (entries.empty() || entries.back().page == piece.page);
            entries.push_back({piece.page, ordered ? c.order.page : -1, {count * 6, 1, ordered ? c.order.offset * 6 : 0, std::int32_t((piece.offset + first) * 4), std::uint32_t(i)}});
            if (!ordered) largest = std::max(largest, count);
            last.quads += int(count);
        };
        if (layer == int(Layer::Translucent)) {
            for (std::size_t i = visible.size(); i-- > 0;)
                if (const Cell& c = cells[visible[i]]; c.vertices[2]) add(i, c, 0, c.vertices[2].size, !c.flat);
        } else {
            for (std::size_t i = 0; i < visible.size(); i++) {
                const Cell& c = cells[visible[i]];
                if (!c.vertices[layer]) continue;
                const Float3 corner = cornerOf(c.at, camera.position);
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
                    if (count) add(i, c, first, count, false);
                    first = g.first, count = g.count;
                }
                if (count) add(i, c, first, count, false);
            }
            if (!onePage) std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.page < b.page; });
        }
        batches[layer].clear();
        for (const Entry& e : entries) {
            if (batches[layer].empty() || batches[layer].back().page != e.page || batches[layer].back().order != e.order) batches[layer].push_back({e.page, e.order, int(all.size()), 0});
            batches[layer].back().count++;
            all.push_back(e.command);
        }
    }
    last.commands = int(all.size());
    if (all.empty()) return;
    commands = gfx.device.transient(all.data(), all.size() * sizeof all[0], 16);
    sections = gfx.device.transient(instances.data(), instances.size() * sizeof(Instance), 16);
    uniform = gfx.uniform(Std140().mat4(camera.view).ivec2(atlasWidth, atlasHeight));
    quadIndices = gfx.device.quadIndices(int(largest));
}

void Terrain::update(World& world, const Camera& camera, double seconds, bool smartCull, int priority) {
    now = seconds;
    std::vector<Built> ready;
    {
        std::lock_guard guard(lock);
        ready.swap(done);
    }
    for (Built& b : ready) take(b);

    moveTo({section(camera.position[0]), section(camera.position[1]), section(camera.position[2])});
    world.consumeDirty([&](SectionPos s, bool player) {
        Cell* c = cellAt(s.x, s.y, s.z);
        if (!c) return;
        c->dirty = true, c->playerChanged |= player;
        // 이미 그리던 구역이면 다시 만든 다음에 열린 면이 달라졌을 때만 가림을 다시 셈한다 (take)
        if (c->state == Cell::Uncompiled || !world.loaded(s.x, s.z) || world.empty(s) != (c->state == Cell::Empty)) graphDirty = true;
    });
    const std::array<int, 3> cell{mth::floor(camera.position[0] / 8), mth::floor(camera.position[1] / 8), mth::floor(camera.position[2] / 8)};
    if (cell != eighth || smartCull != lastSmartCull) graphDirty = true;
    eighth = cell, lastSmartCull = smartCull;
    if (graphDirty) flood(world, camera, smartCull);
    graphDirty = false;

    visible.clear();
    wanted.clear();
    for (const std::size_t i : reached) {
        Cell& c = cells[i];
        const Float3 o = cornerOf(c.at, camera.position);
        if (!camera.sees(o[0], o[1], o[2], o[0] + 16, o[1] + 16, o[2] + 16)) continue;
        visible.push_back(i);
        if (!c.dirty) continue;
        if (c.state == Cell::Uncompiled && !world.readyToMesh(c.at.x, c.at.z)) continue;
        c.dirty = false;
        const double dx = o[0] + 8, dy = o[1] + 8, dz = o[2] + 8;
        Job job{dx * dx + dy * dy + dz * dz, i, ++c.version, world.snapshot(c.at)};
        const int x = c.at.x * 16 + 8 - mth::floor(camera.position[0]), y = c.at.y * 16 + 8 - mth::floor(camera.position[1]), z = c.at.z * 16 + 8 - mth::floor(camera.position[2]);
        if ((priority != 0 && c.playerChanged) || (priority == 2 && double(x) * x + double(y) * y + double(z) * z < 768)) {
            Built b = build(job);
            ++pending;
            take(b);
        } else wanted.push_back(std::move(job));
        c.playerChanged = false;
    }
    if (!wanted.empty()) {
        pending += int(wanted.size());
        std::lock_guard guard(lock);
        for (Job& j : wanted) jobs.push(std::move(j));
        wake.notify_all();
    }
    resort(camera);
    buildCommands(camera);
}

void Terrain::draw(Layer layer, gpu::RenderPass& pass, const gpu::Texture& atlas, const gpu::SamplerInfo& sampler, const gpu::Texture& lightmap, const char* pipeline) const {
    const auto& list = batches[int(layer)];
    if (list.empty()) return;
    pass.setPipeline(pipeline ? gfx.pipeline(pipeline) : pipelines[int(layer)]);
    gfx.bindDefaults(pass);
    pass.setUniform("TerrainUniform", uniform);
    pass.setTexture("Sampler0", atlas, sampler);
    pass.setTexture("Sampler2", lightmap, {true, true});
    pass.setVertexBuffer(1, sections);
    constexpr std::size_t size = sizeof(VkDrawIndexedIndirectCommand);
    for (const Batch& b : list) {
        pass.setVertexBuffer(0, vertexArena.page(b.page));
        pass.setIndexBuffer(b.order < 0 ? quadIndices : orderArena.page(b.order));
        pass.drawIndexedIndirect({commands.buffer, commands.offset + VkDeviceSize(b.first) * size, VkDeviceSize(b.count) * size}, b.count);
    }
}

bool Terrain::shown(int x, int y, int z) const {
    const Cell* c = cellAt(x >> 4, y >> 4, z >> 4);
    if (!c || c->state == Cell::Uncompiled) return false;
    return options.fadeSeconds <= 0 || (now - c->since) / options.fadeSeconds >= 0.3;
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
