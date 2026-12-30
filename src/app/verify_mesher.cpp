// 검사: 같은 월드의 같은 구역을 정점으로 바꿨을 때 진짜 SectionCompiler 와 바이트까지 같은가 (층마다 정점, 반투명 정렬 색인, 가시성, 블록 엔티티 목록).
// 정답과 모델 면은 dev/tools/oracle.sh Mesher <바닐라 팩> <캡처> <수> <정답>... 가 만든다.
// 같은 비교를 두 번 한다: 바닐라가 구운 면으로(이 부품만의 검사), C++ 가 구운 모델과 아틀라스로(그리는 쪽이 실제로 쓰는 길).
// 사용: verify_mesher data 클라이언트.jar packs.txt <캡처> <정답> [<캡처> <정답>...]      하나라도 다르면 종료 코드 1
#include "../block_models.h"
#include "../capture.h"
#include "../gen/packet_ids.h"
#include "../mesher.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace mc;

constexpr int kPacketsPerFrame = 16, kStopEvery = 9973, kThreads = 2;  // World.java, Mesher.java 와 같은 값

static std::uint64_t mix(std::uint64_t h, std::uint64_t v) {
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ h >> 29;
}

struct Answers {  // Mesher.java 의 writeModels
    std::uint64_t sines = 0;
    FluidModel fluids[2];
    std::vector<ModelPart> parts;
    std::vector<std::vector<const ModelPart*>> choices;

    explicit Answers(Reader& r) {
        sines = std::uint64_t(r.i64());
        for (FluidModel& f : fluids) {
            f.layer = Layer(r.u8());
            for (FluidModel::Uv* uv : {&f.still, &f.flow, &f.overlay}) uv->u0 = r.f32(), uv->v0 = r.f32(), uv->u1 = r.f32(), uv->v1 = r.f32();
            const int flags = r.u8();
            f.hasOverlay = (flags & 1) != 0, f.tinted = (flags & 2) != 0;
        }
        parts.resize(std::size_t(r.i32()));
        for (ModelPart& p : parts) {
            p.ambientOcclusion = r.u8() != 0;
            for (auto& face : p.faces) {
                face.resize(std::size_t(r.i32()));
                for (Quad& q : face) {
                    for (int v = 0; v < 4; v++) {
                        for (float& f : q.pos[v]) f = r.f32();
                        for (float& f : q.uv[v]) f = r.f32();
                    }
                    q.direction = Direction(r.u8());
                    if (const int shade = r.u8(); shade < 6) q.shadeDirection = Direction(shade);
                    q.layer = Layer(r.u8());
                    q.lightEmission = r.u8();
                    q.tintIndex = r.i32();
                }
            }
        }
        choices.resize(std::size_t(r.i32()));
        for (auto& c : choices)
            for (int n = r.u8(); n-- > 0;) c.push_back(&parts.at(std::size_t(r.i32())));
    }
};

struct Job {  // 구역 하나: 스냅샷과 바닐라의 답
    std::shared_ptr<const Region> region;
    int flags = 0, blend = 2;
    Float3 camera{};
    std::uint64_t seeds = 0, openFaces = 0, sortHash = 0;
    std::vector<std::uint16_t> picks;
    std::vector<std::int64_t> entities;
    std::vector<std::uint32_t> quads[3];
    int indexBytes = 0;
};

struct Totals { std::atomic<std::size_t> sections = 0, badSections = 0, quads = 0, clear = 0, badQuads = 0, entities = 0, soaked = 0; std::atomic<int> shown = 0; };

// 이 스레드가 지금 만드는 구역에서 (상태, 씨앗) -> 바닐라가 고른 조각들
thread_local std::unordered_map<std::uint64_t, std::uint16_t> picked;
static std::uint64_t pickKey(int state, std::int64_t seed) { return std::uint64_t(seed) * 65536 + std::uint64_t(state); }

struct Own { const BlockModels& models; FluidModel fluids[2]; };  // C++ 가 구운 것

static FluidModel fluidFrom(const Atlas& atlas, const char* still, const char* flow, const char* overlay) {  // FluidStateModelSet, FluidModel.Unbaked.bake
    FluidModel m;
    bool clear = false, holes = false;
    const auto uv = [&](const char* name) {
        const Sprite& s = atlas.find(std::string("minecraft:block/") + name);
        clear |= s.transparency.translucent, holes |= s.transparency.transparent;
        return FluidModel::Uv{s.u0, s.v0, s.u1, s.v1};
    };
    m.still = uv(still), m.flow = uv(flow);
    if (overlay) m.overlay = uv(overlay), m.hasOverlay = m.tinted = true;
    m.layer = clear ? Layer::Translucent : holes ? Layer::Cutout : Layer::Solid;
    return m;
}

static std::size_t facesOf(const SectionMesh& mesh, std::size_t layer) {
#if MC >= 260400
    return mesh.faces[layer];
#else
    return mesh.layers[layer].size() / 4;
#endif
}

static void check(const Job& job, const Blocks& blocks, const std::vector<BiomeTint>& tints, const Answers& answers, const Own* own, Totals& t, const std::string& name) {
    const Region& r = *job.region;
    const auto say = [&](const char* format, auto... a) {
        if (t.shown++ < 12) std::printf(("다름  [%s] 구역 %d,%d,%d: " + std::string(format) + "\n").c_str(), name.c_str(), r.at.x, r.at.y, r.at.z, a...);
    };
    picked.clear();
    std::uint64_t seeds = 0;
    std::size_t n = 0, soaked = 0;
    const int water = blocks[blocks.defaultState("minecraft:water")].block;
    std::vector<bool> culledOnly(std::size_t(blocks.size()), true);
    for (int i = 0; i < 4096; i++) {  // 바닐라 순서: x, y, z
        const int x = i & 15, y = i >> 4 & 15, z = i >> 8, state = r.sections[13]->blocks.get(cellIndex(x, y, z));
        const BlockFacts& f = blocks[state];
        soaked += f.fluid == Fluid::Water && f.block != water;
        if (f.is(BlockFacts::Air) || !f.is(BlockFacts::HasModel)) continue;
        const std::int64_t seed = Mesher::seed(r.at.x * 16 + x + f.seedFrom[0], r.at.y * 16 + y + f.seedFrom[1], r.at.z * 16 + z + f.seedFrom[2]);
        seeds = mix(seeds, std::uint64_t(seed));
        if (n < job.picks.size()) {
            picked[pickKey(state, seed)] = job.picks[n];
            for (const ModelPart* p : answers.choices[job.picks[n]])
                if (!p->faces[6].empty()) culledOnly[std::size_t(state)] = false;
        }
        n++;
    }
    bool bad = false;
    if (seeds != job.seeds || n != job.picks.size()) bad = true, say("모델 씨앗이 다름");
    Mesher::Options options;
    options.ambientOcclusion = (job.flags & 1) != 0, options.cutoutLeaves = (job.flags & 2) != 0, options.biomeBlend = job.blend;
    if (r.at.x & 1) options.culledOnly = std::move(culledOnly);  // 지름길을 켠 것과 끈 것을 반씩
    const FluidModel(&fluids)[2] = own ? own->fluids : answers.fluids;
    const Mesher mesher(blocks, tints, [&](int state, std::int64_t seed, std::vector<const ModelPart*>& out) {
        if (own) return own->models.parts(state, seed, out);
        const auto it = picked.find(pickKey(state, seed));
        if (it != picked.end()) out = answers.choices[it->second];
    }, fluids[0], fluids[1], options);
    const SectionMesh mesh = mesher.build(r);

    if (soaked) {  // 쉐이더팩에 알리는 블록 번호. 물의 면은 담고 있는 블록(방벽, 계단, 해초)이 아니라 물의 것이다
        t.soaked += soaked;
        const SectionMesh told = mesher.build(r, true);
        for (const auto& layer : told.states)
            for (std::size_t i = 0; i < layer.size(); i += 4)
                if (const int id = int(layer[i] & 0x7fffffffu); layer[i] >> 31 && blocks[id].block != water) bad = true, say("물의 면이 다른 블록(%d)으로 적힘", id);
    }

    if (mesh.openFaces != job.openFaces) bad = true, say("가시성이 다름: 바닐라 %09llx / C++ %09llx", static_cast<unsigned long long>(job.openFaces), static_cast<unsigned long long>(mesh.openFaces));
    bool sameEntities = mesh.blockEntities.size() == job.entities.size();
    for (std::size_t i = 0; sameEntities && i < job.entities.size(); i++) sameEntities = World::packed(mesh.blockEntities[i]) == job.entities[i];
    if (!sameEntities) bad = true, say("블록 엔티티 목록이 다름: 바닐라 %zu개 / C++ %zu개", job.entities.size(), mesh.blockEntities.size());
    t.entities += job.entities.size();
    static constexpr const char* kLayers[] = {"solid", "cutout", "translucent"};
    for (std::size_t layer = 0; layer < 3; layer++) {
        const auto& v = mesh.layers[layer];
        const auto& want = job.quads[layer];
        t.quads += want.size();
        const std::size_t quads = facesOf(mesh, layer);
        if (quads != want.size()) bad = true, say("%s 면 수가 다름: 바닐라 %zu / C++ %zu", kLayers[layer], want.size(), quads);
        for (std::size_t q = 0; q < std::min(want.size(), quads); q++) {
#if MC >= 260400  // 모양은 번호가 아니라 내용을 견준다
            const BlockFace& f = v[q];
            ShapeCorner four[4];
            std::memcpy(four, &v[quads + std::size_t(f.shape) * 4], sizeof four);
            std::uint64_t h = mix(mix(mix(mix(0, f.at), f.color >> 8), f.shade), f.light[0] | std::uint64_t(f.light[1]) << 32);
            for (const ShapeCorner& c : four) {
                std::uint32_t words[5];
                std::memcpy(words, &c, sizeof words);
                for (const std::uint32_t w : words) h = mix(h, w);
            }
#else
            std::uint64_t h = 0, words[14];
            std::memcpy(words, &v[q * 4], 112);
            for (const std::uint64_t w : words) h = mix(h, w);
#endif
            if (std::uint32_t(h >> 32) == want[q]) continue;
            bad = true;
            t.badQuads++;
#if MC >= 260400
            const ShapeCorner c = cornersOf(v, quads, q)[0];
            const BlockVertex a{c.x, c.y, c.z, f.color >> 8, c.u, c.v, f.light[0]};
#else
            const BlockVertex& a = v[q * 4];
#endif
            say("%s %zu번째 면이 다름 (설정 %d, 섞기 %d). C++ 의 첫 점 (%g %g %g) 색 %08x uv %g %g 빛 %06x", kLayers[layer], q, job.flags, job.blend, double(a.x), double(a.y), double(a.z), a.color, double(a.u), double(a.v), a.light);
        }
    }
    const auto& clear = job.quads[2];
    t.clear += clear.size();
    if (!clear.empty() && mesh.centers.size() == clear.size()) {
        const auto indices = sortedIndices(mesh.centers, job.camera);
        std::uint64_t h = 0;
        for (const std::uint8_t b : indices) h = mix(h, b);
        for (const Float3& c : mesh.centers)
            for (const float f : c) {
                std::uint32_t bits;
                std::memcpy(&bits, &f, 4);
                h = mix(h, bits);
            }
        if (int(indices.size()) != job.indexBytes || h != job.sortHash) bad = true, say("반투명 정렬이 다름 (면 %zu개)", clear.size());
    }
    t.sections++;
    t.badSections += bad;
}

template <class F>
static void parallel(std::size_t count, int threads, F f) {
    std::atomic<std::size_t> next = 0;
    std::vector<std::thread> pool;
    for (int i = 0; i < threads; i++)
        pool.emplace_back([&] {
            for (std::size_t k; (k = next++) < count;) f(k);
        });
    for (auto& t : pool) t.join();
}

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 6 || argc % 2 != 0) return std::puts("사용: verify_mesher data 클라이언트.jar packs.txt <캡처> <정답> [<캡처> <정답>...]"), 2;
    const std::filesystem::path data = argv[1];
    const Blocks blocks(data / "blocks.tsv");
    const auto jar = Pack::open(argv[2]);
    const Resources vanilla = loadPackList(argv[3]).front().resources;
    const Atlas blockAtlas(vanilla, "minecraft:blocks"), itemAtlas(vanilla, "minecraft:items");
    const Models models(vanilla, blockAtlas, itemAtlas);
    const BlockModels blockModels(vanilla, models, data / "block_states.tsv");
    const Own own{blockModels, {fluidFrom(blockAtlas, "water_still", "water_flow", "water_overlay"), fluidFrom(blockAtlas, "lava_still", "lava_flow", nullptr)}};
    std::size_t failures = 0, sections = 0, soaked = 0;

    std::uint64_t sines = 0;
    for (int i = 0; i < 65536; i++) {  // Mesher.java 와 같은 셈. 26.4 는 버리지 않고 반올림해 한 칸 다음 것이 나온다
        const float f = mth::sin((i + 0.5) / 10430.378350470453);
        std::uint32_t bits;
        std::memcpy(&bits, &f, 4);
        sines = mix(sines, bits);
    }

    for (int a = 4; a + 1 < argc; a += 2) {
        std::ifstream in(std::filesystem::path(argv[a + 1]), std::ios::binary);
        if (!in) throw std::runtime_error("정답을 열 수 없음");
        const Bytes bytes{std::istreambuf_iterator<char>(in), {}};
        Reader r(bytes);
        const Answers answers(r);
        if (sines != answers.sines) failures++, std::puts("다름  사인 표 (matrix.h 의 mth::sin)");
        const std::string name = std::filesystem::path(argv[a]).stem().u8string();
        Registries registries(data / "registries.tsv", jar);
        World world(registries, blocks);
        std::vector<BiomeTint> tints;
        Totals t, whole;
        double meshMs[2]{}, snapshotMs = 0;  // [1] 은 Options::culledOnly 를 준 것
        std::size_t timed = 0, timedQuads = 0;
        int played = 0;
        const auto stop = [&] {
            if (r.u8() != 'S' || r.i32() != played) throw std::runtime_error("정답지의 차례가 어긋남");
            std::vector<Job> jobs(std::size_t(r.i32()));
            for (Job& j : jobs) {
                const int x = r.i32(), y = r.i32(), z = r.i32();
                j.region = world.snapshot({x, y, z});  // 한 번 만들어 캐시를 데운 뒤에 잰다. 실제로는 붙어 있는 구역들을 이어서 만든다
                const auto start = std::chrono::steady_clock::now();
                j.region = world.snapshot({x, y, z});
                snapshotMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                j.flags = r.u8(), j.blend = r.u8();
                for (float& f : j.camera) f = r.f32();
                j.seeds = std::uint64_t(r.i64());
                j.picks.resize(std::size_t(r.i32()));
                for (auto& p : j.picks) p = r.u16();
                j.openFaces = std::uint64_t(r.i64());
                j.entities.resize(std::size_t(r.i32()));
                for (auto& e : j.entities) e = r.i64();
                for (std::size_t layer = 0; layer < 3; layer++) {
                    j.quads[layer].resize(std::size_t(r.i32()));
                    for (auto& q : j.quads[layer]) q = std::uint32_t(r.i32());
                    if (layer == 2 && !j.quads[layer].empty()) j.indexBytes = r.i32(), j.sortHash = std::uint64_t(r.i64());
                }
            }
            if (tints.empty()) tints = loadBiomeTints(registries, vanilla);
            parallel(jobs.size(), kThreads, [&](std::size_t i) { check(jobs[i], blocks, tints, answers, nullptr, t, name); });
            parallel(jobs.size(), kThreads, [&](std::size_t i) { check(jobs[i], blocks, tints, answers, &own, whole, name + " 모델까지"); });

            // 속도: 그리는 쪽이 쓰는 그대로, 한 스레드에서 다섯 번 재어 가장 빠른 것 (다른 작업이 끼어드는 PC 라서)
            std::vector<bool> loose(std::size_t(blocks.size()));
            std::vector<const ModelPart*> parts;
            for (int s = 0; s < blocks.size(); s++)
                for (int seed = 0; seed < 64 && !loose[std::size_t(s)]; seed++) {  // 재는 데만 쓰는 어림이라 씨앗 몇 개로 충분하다
                    parts.clear();
                    blockModels.parts(s, Mesher::seed(seed, 0, 0), parts);
                    loose[std::size_t(s)] = std::any_of(parts.begin(), parts.end(), [](const ModelPart* p) { return !p->faces[6].empty(); });
                }
            for (int fast = 0; fast < 2; fast++) {
                Mesher::Options options;
                if (fast) options.culledOnly = loose, options.culledOnly.flip();
                const Mesher mesher(blocks, tints, [&](int state, std::int64_t seed, std::vector<const ModelPart*>& out) { blockModels.parts(state, seed, out); }, own.fluids[0], own.fluids[1], options);
                double best = 1e300;
                for (int round = 0; round < 5; round++) {
                    const auto start = std::chrono::steady_clock::now();
                    std::size_t quads = 0;
                    for (const Job& j : jobs) {
                        const SectionMesh m = mesher.build(*j.region);
                        for (std::size_t layer = 0; layer < 3; layer++) quads += facesOf(m, layer);
                    }
                    best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
                    if (!fast && !round) timed += jobs.size(), timedQuads += quads;
                }
                meshMs[fast] += best;
            }
        };
        for (const Captured& c : readCapture(argv[a])) {
            if (c.state == State::Configuration) {
                if (c.packet.id == packets::configuration_in::REGISTRY_DATA) registries.readRegistryData(Reader(c.packet.body));
                if (c.packet.id == packets::configuration_in::UPDATE_TAGS) registries.readTags(Reader(c.packet.body));
            }
            if (c.state != State::Play) continue;
            if (c.packet.id == packets::play_in::RESPAWN && world.dimension().type >= 0) stop();
            played++;
            world.handle(c.packet.id, Reader(c.packet.body));
            if (world.dimension().type < 0) continue;
            if (played % kPacketsPerFrame == 0) world.update();
            if (played % kStopEvery == 0) stop();
        }
        stop();
        if (r.u8() != 'E' || r.remaining()) throw std::runtime_error("정답지가 남음");
        std::printf("[%s] 구역 %zu개, 면 %zu개(반투명 %zu개), 블록 엔티티 %zu개: 다른 구역 %zu개, 다른 면 %zu개. 모델까지 C++ 로 하면 다른 구역 %zu개, 다른 면 %zu개\n", name.c_str(), t.sections.load(), t.quads.load(), t.clear.load(),
                    t.entities.load(), t.badSections.load(), t.badQuads.load(), whole.badSections.load(), whole.badQuads.load());
        const double count = timed ? double(timed) : 1;
        std::printf("    속도(한 스레드, 구역당 평균): 스냅샷 %.1f us, 메시 %.3f ms, culledOnly 를 주면 %.3f ms, 면 %.0f개\n", snapshotMs * 1000 / count, meshMs[0] / count, meshMs[1] / count, double(timedQuads) / count);
        failures += t.badSections + whole.badSections;
        sections += t.sections, soaked += t.soaked;
    }
    std::printf("%s: 구역 %zu개, 물이 든 블록 %zu칸, 다른 것 %zu개\n", failures || !sections || !soaked ? "실패" : "통과", sections, soaked, failures);
    return failures || !sections || !soaked ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
