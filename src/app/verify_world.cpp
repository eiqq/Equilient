// 검사: 같은 패킷을 넣었을 때 C++ World 의 블록, 바이옴, 빛, 블록 엔티티, 다시 그릴 구역이 진짜 ClientLevel 과 같은가.
// 정답은 dev/tools/oracle.sh World check <캡처> <정답> <간격> 이 만든다.
// 사용: verify_world data 클라이언트.jar <캡처> <정답> [<캡처> <정답>...]      하나라도 다르면 종료 코드 1
#include "../capture.h"
#include "../gen/packet_ids.h"
#include "../world.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace mc;

constexpr int kPacketsPerFrame = 16, kThreads = 2;  // World.java 의 PACKETS_PER_FRAME

static std::uint64_t mix(std::uint64_t h, std::uint64_t v) {
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ h >> 29;
}

struct Counts { std::size_t frames = 0, checkpoints = 0, columns = 0, sections = 0, lights = 0, entities = 0, dirty = 0, bad = 0; };

class Check {
public:
    Check(const World& world, Reader& answers, Counts& counts, const std::string& name) : w(world), r(answers), n(counts), name(name) {}

    void frame(World& world) {
        if (r.u8() != 'F') throw std::runtime_error("정답지의 차례가 어긋남 (프레임)");
        std::unordered_set<std::int64_t> want;
        for (int count = r.i32(); count-- > 0;) want.insert(r.i64());
        n.frames++;
        n.dirty += want.size();
        for (const SectionPos& s : world.takeDirty())
            if (!want.erase(s.node())) problem("다시 그릴 구역이 아닌데 표시함: 프레임 %zu, 구역 %d,%d,%d", n.frames, s.x, s.y, s.z);
        for (const std::int64_t node : want) {
            const SectionPos s = SectionPos::of(node);
            problem("다시 그릴 구역을 빠뜨림: 프레임 %zu, 구역 %d,%d,%d", n.frames, s.x, s.y, s.z);
        }
        n.bad = bad;
    }

    void checkpoint(int played) {
        if (r.u8() != 'C') throw std::runtime_error("정답지의 차례가 어긋남 (비교 지점)");
        if (const int at = r.i32(); at != played) throw std::runtime_error("비교 지점의 패킷 번호가 다름");
        const int columns = r.i32(), sections = w.sectionCount();
        const std::size_t size = std::size_t(9 + sections * 17 + (sections + 2) * 16 + 20);
        const std::uint8_t* all = r.take(size * std::size_t(columns));
        int side = 1;  // 청크 자리는 정사각형이고 x 가 먼저 는다
        while (side * side < columns) side++;
        const auto usable = [&](int i) { return all[size * std::size_t(i) + 8] == 3; };  // 청크가 있고 빛이 켜졌다
        std::atomic<int> next = 0;
        std::atomic<std::size_t> loaded = 0, entities = 0;
        std::vector<std::thread> threads;
        for (int t = 0; t < kThreads; t++)
            threads.emplace_back([&] {
                for (int i; (i = next++) < columns;) {
                    Reader c(all + size * std::size_t(i), size);
                    if (i % side && i / side && i % side < side - 1 && i / side < side - 1) {  // SectionUpdateTracker.hasAllNeighbors
                        bool ready = true;
                        for (int d = 0; d < 9; d++) ready &= d == 4 || usable(i + d % 3 - 1 + (d / 3 - 1) * side);
                        Reader at = c;
                        const int x = at.i32(), z = at.i32();
                        if (w.readyToMesh(x, z) != ready) problem("그릴 준비가 됐는지가 다름: 패킷 %d, 청크 %d,%d", played, x, z);
                    }
                    column(c, played, loaded, entities);
                }
            });
        for (auto& t : threads) t.join();
        n.checkpoints++;
        n.columns += loaded;
        n.sections += loaded * std::size_t(sections);
        n.lights += std::size_t(columns) * std::size_t(sections + 2) * 2;
        n.entities += entities;
        n.bad = bad;
    }

private:
    const World& w;
    Reader& r;
    Counts& n;
    const std::string& name;
    std::atomic<std::size_t> bad = 0;  // 여러 스레드가 센다

    template <class... A>
    void problem(const char* format, A... a) {
        if (bad++ < 12) std::printf(("다름  [%s] " + std::string(format) + "\n").c_str(), name.c_str(), a...);
    }

    void column(Reader& c, int played, std::atomic<std::size_t>& loaded, std::atomic<std::size_t>& entityCount) {
        const int x = c.i32(), z = c.i32(), flags = c.u8(), minSection = w.minSection();
        const bool here = w.loaded(x, z);
        if (here != ((flags & 1) != 0)) problem("청크 유무가 다름: 패킷 %d, 청크 %d,%d", played, x, z);
        loaded += here;
        for (int i = 0; i < w.sectionCount(); i++) {
            const int y = minSection + i, bx = x * 16, by = y * 16, bz = z * 16;
            std::uint64_t blocks = 0, biomes = 0;
            if (here)
                for (int k = 0; k < 4096; k++) blocks = mix(blocks, std::uint64_t(w.block(bx + (k & 15), by + (k >> 8), bz + (k >> 4 & 15))));
            for (int k = 0; k < 64; k++) biomes = mix(biomes, std::uint64_t(w.noiseBiome(x * 4 + (k & 3), y * 4 + (k >> 4), z * 4 + (k >> 2 & 3))));
            for (int k = 0; k < 6; k++) biomes = mix(biomes, std::uint64_t(w.biome(bx + k * 3, by + (k * 7 & 15), bz + (k * 5 & 15))));
            if (std::uint64_t(c.i64()) != blocks) problem("블록이 다름: 패킷 %d, 구역 %d,%d,%d", played, x, y, z);
            if (std::uint64_t(c.i64()) != biomes) problem("바이옴이 다름: 패킷 %d, 구역 %d,%d,%d", played, x, y, z);
            if ((c.u8() != 0) != w.empty({x, y, z})) problem("비었는지가 다름: 패킷 %d, 구역 %d,%d,%d", played, x, y, z);
        }
        for (int y = minSection - 1; y <= minSection + w.sectionCount(); y++)
            for (int layer = 0; layer < 2; layer++) {
                std::uint64_t h = 0;
                for (int k = 0; k < 4096; k += 16) {
                    std::uint64_t v = 0;
                    for (int j = 15; j >= 0; j--) {
                        const int cell = k + j, bx = x * 16 + (cell & 15), by = y * 16 + (cell >> 8), bz = z * 16 + (cell >> 4 & 15);
                        v = v << 4 | std::uint64_t(layer == 0 ? w.blockLight(bx, by, bz) : w.skyLight(bx, by, bz));
                    }
                    h = mix(h, v);
                }
                if (std::uint64_t(c.i64()) != h) problem(layer == 0 ? "블록빛이 다름: 패킷 %d, 구역 %d,%d,%d" : "하늘빛이 다름: 패킷 %d, 구역 %d,%d,%d", played, x, y, z);
            }
        std::uint64_t sum = 0;
        std::size_t count = 0;
        if (const auto* all = w.blockEntities(x, z))
            for (const auto& [key, e] : *all) sum += mix(mix(1, std::uint64_t(World::packed(e.pos))), std::uint64_t(e.type)), count++;
        entityCount += count;
        if (const int want = c.i32(); std::size_t(want) != count || std::uint64_t(c.i64()) != sum) problem("블록 엔티티가 다름: 패킷 %d, 청크 %d,%d: 바닐라 %d개 / C++ %zu개", played, x, z, want, count);
        std::uint64_t rain = 0;
        for (int k = 0; k < 256; k++) rain = mix(rain, std::uint64_t(std::int64_t(w.rainHeight(x * 16 + (k & 15), z * 16 + (k >> 4)))));
        if (std::uint64_t(c.i64()) != rain) problem("비가 멎는 높이가 다름: 패킷 %d, 청크 %d,%d", played, x, z);
    }
};

static Counts run(const wchar_t* capturePath, const wchar_t* answersPath, const std::filesystem::path& data, const std::shared_ptr<Pack>& jar, const Blocks& blocks) {
    Registries registries(data / "registries.tsv", jar);
    World world(registries, blocks);
    std::ifstream in(std::filesystem::path(answersPath), std::ios::binary);
    if (!in) throw std::runtime_error("정답을 열 수 없음");
    const Bytes answers{std::istreambuf_iterator<char>(in), {}};
    Reader r(answers);
    const int every = r.i32();
    Counts counts;
    const std::string name = std::filesystem::path(capturePath).stem().u8string();
    Check check(world, r, counts, name);
    int played = 0;
    std::chrono::nanoseconds spent{};
    for (const Captured& c : readCapture(capturePath)) {
        if (c.state == State::Configuration) {
            if (c.packet.id == packets::configuration_in::REGISTRY_DATA) registries.readRegistryData(Reader(c.packet.body));
            if (c.packet.id == packets::configuration_in::UPDATE_TAGS) registries.readTags(Reader(c.packet.body));
        }
        if (c.state != State::Play) continue;
        if (c.packet.id == packets::play_in::RESPAWN && world.dimension().type >= 0) check.checkpoint(played);
        played++;
        auto start = std::chrono::steady_clock::now();
        world.handle(c.packet.id, Reader(c.packet.body));
        spent += std::chrono::steady_clock::now() - start;
        if (world.dimension().type < 0) continue;
        if (played % kPacketsPerFrame == 0) {
            start = std::chrono::steady_clock::now();
            world.update();
            spent += std::chrono::steady_clock::now() - start;
            check.frame(world);
        }
        if (played % every == 0) check.checkpoint(played);
    }
    check.checkpoint(played);
    if (r.u8() != 'E' || r.remaining()) throw std::runtime_error("정답지가 남음");
    for (std::uint8_t radius : Bytes{4, 1, 0, 2, 12}) {
        world.handle(packets::play_in::SET_CHUNK_CACHE_RADIUS, Reader(&radius, 1));
        const int width = 2 * std::max(2, int(radius)) + 7;
        if (world.effectiveDistance(8) != (radius ? std::min(8, int(radius)) : 8) || world.chunkCapacity() != width * width) throw std::runtime_error("시야 거리와 청크 캐시 반경 " + std::to_string(radius));
    }
    std::printf("[%s] 패킷 %d개, 프레임 %zu번(다시 그릴 구역 %zu개), 비교 지점 %zu곳: 구역 %zu개의 블록과 바이옴, 빛 자료 %zu개, 블록 엔티티 %zu개. 다른 것 %zu개. World 가 쓴 시간 %.0f ms\n", name.c_str(), played,
                counts.frames, counts.dirty, counts.checkpoints, counts.sections, counts.lights, counts.entities, counts.bad, double(spent.count()) / 1e6);
    return counts;
}

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 5 || argc % 2 != 1) return std::puts("사용: verify_world data 클라이언트.jar <캡처> <정답> [<캡처> <정답>...]"), 2;
    const std::filesystem::path data = argv[1];
    const auto start = std::chrono::steady_clock::now();
    const Blocks blocks(data / "blocks.tsv");
    std::printf("블록 상태 %d개를 읽는 데 %.1f ms\n", blocks.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    const auto jar = Pack::open(argv[2]);
    std::size_t bad = 0, sections = 0;
    for (int i = 3; i + 1 < argc; i += 2) {
        const Counts c = run(argv[i], argv[i + 1], data, jar, blocks);
        bad += c.bad, sections += c.sections;
    }
    std::printf("%s: 구역 %zu개, 다른 것 %zu개\n", bad || !sections ? "실패" : "통과", sections, bad);
    return bad || !sections ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
