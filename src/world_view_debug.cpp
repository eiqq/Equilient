#include "world_view.h"

#include "ambience.h"
#include "entity_scene.h"
#include "version.h"
#include "profile.h"

#include "raycast.h"
#include "terrain.h"

#include <algorithm>
#include <fstream>
#include <intrin.h>
#include <sstream>
#include <SDL3/SDL_stdinc.h>
#define NOMINMAX
#include <windows.h>
#include <psapi.h>

namespace mc {

// 게임 테스트의 표시는 F3을 끄고도 보인다.
void DebugScreen::drawMarkers(Features& out, const Camera& camera, ModelDrawer& drawer, Font& font, std::int64_t millis) {
    markers_.erase(std::remove_if(markers_.begin(), markers_.end(), [=](const Marker& m) { return millis > m.expires; }), markers_.end());
    if (markers_.empty()) return;
    RenderType type;
    type.pipeline = "debug_filled_box";
    type.vertexSize = 16;
    auto& bytes = out.submit(Features::ShapeOutlines, Features::ShapeOutline).vertices(type);
    struct Vertex { Float3 pos; std::uint32_t color; };
    static_assert(sizeof(Vertex) == 16);
    for (auto& m : markers_) {
        double x = m.pos[0] - camera.position[0], y = m.pos[1] - camera.position[1], z = m.pos[2] - camera.position[2];
        constexpr double pad = .02f;
        for (int i : {1,3,7,5, 0,4,6,2, 0,2,3,1, 4,5,7,6, 2,6,7,3, 0,1,5,4}) {
            Vertex vertex{{float(x + (i & 1 ? 1 + pad : -pad)), float(y + (i & 2 ? 1 + pad : -pad)), float(z + (i & 4 ? 1 + pad : -pad))}, 0x6000ff00};
            const auto* data = reinterpret_cast<const std::uint8_t*>(&vertex);
            bytes.insert(bytes.end(), data, data + sizeof vertex);
        }
        if (!m.text) m.text = font.prepare(m.label, -.5f * font.width(m.label), 0, 0xffffffff, false, 0, TextMode::SeeThrough);
        Mat4 pose;
        pose.translate(float(x + .5), float(y + 1.2), float(z + .5)).rotate(camera.rotation).scale(.01f, -.01f, .01f);
        drawer.text(out, *m.text, pose, kFullBright, TextMode::SeeThrough, Features::SeeThrough);
    }
}

// F3 화면에 넣을 값을 모은다 (DebugScreenEntries 가 보는 것들). F3 을 켰을 때만 돈다
namespace {

using Id = DebugScreen::Id;

std::string cpuName() {
    int r[12]{};
    for (int i = 0; i < 3; i++) __cpuid(r + i * 4, int(0x80000002u + unsigned(i)));
    std::string name(reinterpret_cast<const char*>(r), sizeof r);
    name.resize(std::min(name.size(), name.find('\0')));
    while (!name.empty() && name.back() == ' ') name.pop_back();
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return std::to_string(info.dwNumberOfProcessors) + "x " + name;
}

const std::vector<std::string>& stateProperties() {  // 상태 번호 -> "facing=north,half=upper"
    static const std::vector<std::string> all = [] {
        std::vector<std::string> out;
        std::ifstream in("data/block_states.tsv", std::ios::binary);
        for (std::string line; std::getline(in, line);) {
            while (!line.empty() && line.back() == '\r') line.pop_back();
            const auto at = line.rfind('\t');
            out.push_back(at == std::string::npos ? "" : line.substr(at + 1));
        }
        return out;
    }();
    return all;
}

}  // namespace

struct WorldView::Recording {
    struct Sample { std::int64_t millis; int fps, entities, particles; };
    std::vector<Sample> samples;
    std::vector<ProfileStage> before;
    std::int64_t start = 0;

    // 크기가 작은 텍스트라 ZIP에 압축 없이 넣는다.
    void save(const std::filesystem::path& path, const std::string& systemInfo, const Options& options) const {
        std::ostringstream csv, report, settings;
        csv << "@tick,elapsed_ms,fps,entities,particles\n";
        int tick = 0;
        for (auto& s : samples) csv << ++tick << ',' << s.millis << ',' << s.fps << ',' << s.entities << ',' << s.particles << '\n';
        report << "stage\tcalls\tcpu_ms\twall_ms\n";
        for (std::size_t i = 0; i < profileStages().size(); ++i) {
            auto& stage = *profileStages()[i];
            auto base = i < before.size() && before[i].count <= stage.count ? before[i] : ProfileStage{};
            if (base.count != stage.count)
                report << stage.name << '\t' << stage.count - base.count << '\t' << stage.cpu - base.cpu << '\t' << stage.wall - base.wall << '\n';
        }
        settings << "renderDistance:" << options.renderDistance << "\nmaxFps:" << options.maxFps << "\nenableVsync:" << options.enableVsync << '\n';
        std::ofstream file(path, std::ios::binary);
        std::ostringstream directory;
        auto number = [](std::ostream& stream, std::uint32_t n, int count = 4) {
            for (int i = 0; i < count; ++i) stream.put(char(n >> (8 * i)));
        };
        unsigned entries = 0;
        auto add = [&](const std::string& name, const std::string& value) {
            const auto offset = std::uint32_t(std::streamoff(file.tellp()));
            auto common = [&](std::ostream& out) {
                number(out, 20, 2); number(out, 0); number(out, 0x00210000);
                number(out, SDL_crc32(0, value.data(), value.size()));
                number(out, std::uint32_t(value.size())); number(out, std::uint32_t(value.size()));
                number(out, std::uint32_t(name.size()));
            };
            number(file, 0x04034b50); common(file);
            file << name << value;
            number(directory, 0x02014b50); number(directory, 20, 2); common(directory);
            number(directory, 0); number(directory, 0, 2); number(directory, 0); number(directory, offset);
            directory << name;
            ++entries;
        };
        add("system.txt", systemInfo);
        add("client/options.txt", settings.str());
        add("client/profiling.txt", report.str());
        add("client/metrics/rendering.csv", csv.str());
        const auto beginning = std::uint32_t(std::streamoff(file.tellp()));
        file << directory.str();
        number(file, 0x06054b50); number(file, 0); number(file, entries, 2); number(file, entries, 2);
        number(file, std::uint32_t(std::streamoff(directory.tellp()))); number(file, beginning); number(file, 0, 2);
        file.close();
        if (!file) throw std::runtime_error("프로파일을 저장할 수 없음");
    }
};

void WorldView::profile(bool start) try {
    if (start) {
        recording = std::make_shared<Recording>();
        recording->samples.reserve(512);
        for (auto* stage : profileStages()) recording->before.push_back(*stage);
        recording->start = shell.millis();
        return;
    }
    auto data = std::exchange(recording, {});
    const double elapsed = double(std::max<std::int64_t>(1, shell.millis() - data->start)) / 1000;
    const auto dir = std::filesystem::absolute(shell.home / "debug" / "profiling");
    std::filesystem::create_directories(dir);
    SYSTEMTIME t{};
    GetLocalTime(&t);
    char stamp[48];
    std::snprintf(stamp, sizeof stamp, "%04d-%02d-%02d_%02d.%02d.%02d", t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
    const auto base = std::string(stamp) + "-client-" MC_NAME;
    auto path = dir / (base + ".zip");
    for (int i = 1; std::filesystem::exists(path); ++i) path = dir / (base + " (" + std::to_string(i) + ").zip");
    const auto& gpu = shell.device.info();
    data->save(path, "C++17 " MC_NAME "\n" + cpuName() + "\n" + gpu.name + " " + gpu.driver + "\n", shell.options);
    ui.host.files.insert(dir.u8string());
    apply(DebugKeys::profilingStopped(elapsed, int(data->samples.size()), path));
} catch (const std::exception& e) {
    recording.reset();
    hud.hud.addChat(Component::literal(e.what()));
}

void WorldView::debugTick() {
    if (recording) {
        const auto elapsed = shell.millis() - recording->start;
        recording->samples.push_back({elapsed, fps, int(game.entities.size()), scene ? int(scene->particles.count()) : 0});
        if (elapsed >= 10000) profile(false);
    }
    if (dumping.valid() && dumping.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            const auto dir = dumping.get();
            ui.host.files.insert(dir.u8string());
            apply(DebugKeys::texturesSaved(dir));
        } catch (const std::exception& e) {
            hud.hud.addChat(Component::translatable("screenshot.failure", {Component::literal(e.what())}));
        }
    }
}

void WorldView::dumpTextures() try {
    if (!scene || dumping.valid()) return;
    const auto parts = scene->renderer.parts();
    const auto dir = std::filesystem::absolute(shell.home / "screenshots" / "debug");
    std::filesystem::create_directories(dir);
    std::vector<std::pair<std::string, Image>> images;
    auto filename = [](std::string name) {
        for (char& c : name) if (c < ' ' || std::strchr("\\/:*?\"<>|", c)) c = '_';
        if (name.size() > 220) name.resize(220);
        return name;
    };
    for (const char* id : kAtlasIds) {
        const auto& sheet = parts.atlases.at(id);
        const auto& t = sheet.texture();
        const auto prefix = filename("minecraft:textures/atlas/" + splitId(id).second + ".png");
        for (int m = 0; m < t.mips; ++m)
            images.emplace_back(prefix + "_" + std::to_string(m) + ".png", Image{t.width >> m, t.height >> m, shell.device.read(t, m)});
        std::vector<const Sprite*> names;
        for (auto& s : sheet.atlas.sprites()) names.push_back(&s);
        std::sort(names.begin(), names.end(), [](const Sprite* a, const Sprite* b) {
            auto path = [](const std::string& s) { return std::string_view(s).substr(s.find(':') + 1); };
            const auto x = path(a->name), y = path(b->name);
            return x == y ? a->name < b->name : x < y;
        });
        std::ofstream list(dir / (prefix + ".txt"));
        for (auto s : names) list << s->name << "\tx=" << s->x << "\ty=" << s->y << "\tw=" << s->width << "\th=" << s->height << '\n';
        list.close();
        if (!list) throw std::runtime_error("아틀라스 목록을 저장할 수 없음");
    }
    for (auto& p : parts.font.pages()) if (p->colored) {
        Image page{GlyphPage::kSize, GlyphPage::kSize, p->pixels};
        for (std::size_t i = 0; i + 3 < page.rgba.size(); i += 4) if (!page.rgba[i + 3]) {
            page.rgba[i] = page.rgba[i + 1] = page.rgba[i + 2] = 0;
            page.rgba[i + 3] = 255;
        }
        images.emplace_back(filename(p->font) + "_" + std::to_string(p->index) + "_0.png", std::move(page));
    }
    for (auto& [id, entry] : parts.textures.loaded()) if (entry.dynamic && entry.texture) {
        const auto& t = *entry.texture;
        images.emplace_back(filename(id) + ".png", Image{t.width, t.height, shell.device.read(t)});
    }
    // 팩이 바뀌어도 저장이 끝나도록 픽셀만 넘긴다.
    dumping = std::async(std::launch::async, [dir, images = std::move(images)]() mutable {
        for (auto& [name, image] : images) {
            image.save(dir / std::filesystem::u8path(name));
            image = {};
        }
        return dir;
    });
} catch (const std::exception& e) {
    hud.hud.addChat(Component::translatable("screenshot.failure", {Component::literal(e.what())}));
}

bool WorldView::debugKey(const KeyPress& key, bool down) {
    DebugKeyInput in;
    in.gameMaster = game.permission >= 2, in.reduced = game.reducedDebug || shell.options.reducedDebugInfo;
    in.screenOpen = ui.now() != nullptr, in.optionsOpen = dynamic_cast<const DebugOptionsScreen*>(ui.now()) != nullptr, in.interruptible = !in.screenOpen;
    in.previousMode = game.previousMode;
    in.profiling = bool(recording);
    const DebugKeyResult result = debugKeys.key(ui.host, debug, key, down, in);
    apply(result);
    stale = true;
    return result.handled;
}

void WorldView::apply(const DebugKeyResult& result) {
    for (const Component& c : result.messages) hud.hud.addChat(c);
    for (const DebugKeyResult::Action a : result.actions) {
        switch (a) {
            case DebugKeyResult::ReloadChunks: if (scene) scene->renderer.reloadTerrain(); break;
            case DebugKeyResult::ClearChat: hud.hud.clearChat(); break;
            case DebugKeyResult::SaveOptions: if (shell.save) shell.save(); break;
            case DebugKeyResult::ReloadPacks: if (shell.reload) shell.reload(); break;
            case DebugKeyResult::Pause: if (ui.escape) ui.escape(); break;
            case DebugKeyResult::DumpTextures: dumpTextures(); break;
            case DebugKeyResult::Profiling: profile(!recording); break;
            case DebugKeyResult::Crash: throw std::runtime_error("Manually triggered debug crash");
            default: break;
        }
    }
    if (!result.messages.empty()) stale = true;
}

void WorldView::inspect(float partial) {
    DebugScreen::Input& in = looked;
    const Options& o = shell.options;
    const World& w = game.world;
    debug.setReduced(game.reducedDebug || o.reducedDebugInfo);
    in.options = &o, in.language = ui.host.language;
    in.level = in.connected = in.chunk = game.environment.has_value(), in.player = game.entities.find(game.playerId) != nullptr, in.camera = game.cameraEntity() != nullptr;
    in.serverBrand = brand, in.clientBrand = Session::brand;
    in.fps = fps, in.fpsLimit = shell.frameLimit, in.presentMode = shell.presentMode, in.refreshRate = shell.window.refreshRate();
    shell.device.watching = debug.enabled(Id::GpuUtilization);
    in.gpuUtilization = shell.device.watching && shell.frameSeconds > 0 ? shell.device.gpuSeconds() * 100 / shell.frameSeconds : 0;
    in.tx = sentRate, in.rx = receivedRate;
    in.frozen = game.sight.timing.isFrozen(), in.stepping = game.sight.timing.stepping();
    static std::int64_t measured = -1000;
    if (const std::int64_t now = shell.millis(); now - measured >= 500) {  // 자바의 힙 대신 이 프로그램이 쓰는 메모리와 PC 의 메모리를 적는다
        PROCESS_MEMORY_COUNTERS_EX m{};
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
        MEMORYSTATUSEX all{};
        all.dwLength = sizeof all;
        GlobalMemoryStatusEx(&all);
        const std::int64_t used = std::int64_t(m.WorkingSetSize);
        if (in.heap.used && used >= in.heap.used) in.allocationRate = (used - in.heap.used) * 1000 / (now - measured);  // AllocationRateCalculator. 줄었으면 바닐라가 청소한 때처럼 넘긴다
        in.heap = {0, used, std::int64_t(m.PrivateUsage), std::int64_t(all.ullTotalPhys)};
        measured = now;
        if (!in.nonHeap.used && debug.enabled(Id::DetailedMemory)) {  // 힙이 아닌 것: 메모리에 올린 exe 와 DLL
            HMODULE modules[1024];
            DWORD bytes = 0;
            if (EnumProcessModules(GetCurrentProcess(), modules, sizeof modules, &bytes))
                for (DWORD i = 0; i < std::min<DWORD>(bytes / sizeof(HMODULE), 1024); i++)
                    if (MODULEINFO one{}; GetModuleInformation(GetCurrentProcess(), modules[i], &one, sizeof one)) in.nonHeap.used = in.nonHeap.committed += one.SizeOfImage;
        }
        static const std::string cpu = cpuName();
        in.cpu = cpu, in.javaVersion = "C++17 (MSVC " + std::to_string(_MSC_VER) + ")";
        const auto& gpu = shell.device.info();
        in.gpu = gpu.name, in.gpuType = gpu.type, in.vendor = gpu.vendor, in.driver = gpu.driver, in.backend = "Vulkan";
    }
    std::tie(in.pixelWidth, in.pixelHeight) = shell.window.size();
    std::tie(in.windowWidth, in.windowHeight) = shell.window.points();
    in.pixelDensity = float(in.pixelWidth) / float(std::max(1, in.windowWidth));
    if (!scene || !in.level) return;
    const Terrain::Stats t = scene->renderer.terrainStats();
    in.viewDistance = w.effectiveDistance(o.renderDistance);
    const int sectionWidth = in.viewDistance * 2 + 1;
    in.queueSize = t.waiting, in.freeBuffers = t.idle;
    in.renderedSections = scene->renderer.drawnSections, in.totalSections = sectionWidth * sectionWidth * w.sectionCount();
    in.chunkCapacity = w.chunkCapacity(), in.loadedChunks = w.loadedChunks();
    in.multiDrawIndirect = true;
    in.entities = int(game.entities.size()), in.renderedEntities = scene->renderer.parts().entities.drawn, in.simulationDistance = game.simulationDistance;
    in.particles = scene->particles.groups();
    in.tickingChunks = in.loadedChunks;
    if (debug.enabled(Id::ChunkSourceStats)) {  // 엔티티가 하나라도 있는 구역
        static std::vector<std::array<int, 3>> sections;
        sections.clear();
        game.entities.each([](const Entity& e) { sections.push_back({mth::floor(e.pos[0]) >> 4, mth::floor(e.pos[1]) >> 4, mth::floor(e.pos[2]) >> 4}); });
        std::sort(sections.begin(), sections.end());
        in.entitySections = int(std::unique(sections.begin(), sections.end()) - sections.begin());
    }
#if MC >= 260400
    if (debug.enabled(Id::ChunkSectionStatus)) in.sections = scene->renderer.terrainColumns();
#endif
    if (debug.enabled(Id::SoundCache) || debug.enabled(Id::SoundMood)) {
        const auto stats = scene->sound.stats();
        const auto limits = scene->sound.limits();
        in.staticSounds = stats.fixed, in.maxStaticSounds = limits.fixed, in.streams = stats.streams, in.maxStreams = limits.streaming;
        in.soundBuffers = stats.buffers, in.soundBytes = stats.bytes;
    }
    if (scene->effects) in.mood = scene->effects->ambience().moodiness();
    const Entity* watching = game.cameraEntity();
    if (!watching) return;
    const Double3 at = watching->at(partial);
    in.x = watching->pos[0], in.y = watching->pos[1], in.z = watching->pos[2], in.yaw = watching->yRot, in.pitch = watching->xRot;
    in.speed = std::sqrt((watching->pos[0] - watching->old[0]) * (watching->pos[0] - watching->old[0]) + (watching->pos[1] - watching->old[1]) * (watching->pos[1] - watching->old[1]) + (watching->pos[2] - watching->old[2]) * (watching->pos[2] - watching->old[2]));
    in.dimension = w.dimension().name;
    const int x = mth::floor(at[0]), y = mth::floor(at[1]), z = mth::floor(at[2]);
    in.chunk = w.loaded(x >> 4, z >> 4);
    in.biome = y >= w.dimension().minY && y < w.dimension().minY + w.dimension().height ? game.registries.name("minecraft:worldgen/biome", w.biome(x, y, z)) : "";
    in.day.reset();
    if (debug.enabled(Id::DayCount)) {
        const auto& reg = game.registries;
        if (const Nbt* day = reg.value("minecraft:timeline", reg.id("minecraft:timeline", "day"))) {
            const int period = day->i32("period_ticks");
            in.day = period > 0 ? int(game.clocks.total(reg.id("minecraft:world_clock", day->string("clock"))) / period) : 0;
        }
    }
    in.skyLight = w.skyLight(x, y, z), in.blockLight = w.blockLight(x, y, z), in.rawLight = std::max(in.skyLight, in.blockLight);
    if (debug.enabled(Id::Heightmap)) {
        in.motionHeight = w.rainHeight(x, z) - 1;
        in.surfaceHeight = w.heightAt(World::Surface, x, z) - 1;
        in.motionNoLeavesHeight = w.heightAt(World::NoLeaves, x, z) - 1;
    }
    auto fill = [&](DebugScreen::Input::Target& t, const HitResult& hit, bool fluid) {
        t.id.clear(), t.properties.clear(), t.tags.clear();
        if (hit.type != HitResult::Block) return;
        t.x = hit.pos.x, t.y = hit.pos.y, t.z = hit.pos.z;
        const int state = w.block(t.x, t.y, t.z);
        if (fluid) {
            const BlockFacts& b = game.blocks[state];
            if (b.fluid == Fluid::None) return void(t.id = "minecraft:empty");
            const bool source = b.is(BlockFacts::FluidSource);
#if MC >= 260400
            t.id = b.fluid == Fluid::Water ? "minecraft:water" : "minecraft:lava";
            t.properties = {{"level", std::to_string(b.fluidAmount)}, {"source", source ? "true" : "false"}};
#else
            if (b.fluid == Fluid::Water) t.id = source ? "minecraft:water" : "minecraft:flowing_water";
            else t.id = source ? "minecraft:lava" : "minecraft:flowing_lava";
            t.properties.emplace_back("falling", b.is(BlockFacts::FluidFalling) ? "true" : "false");
            if (!source) t.properties.emplace_back("level", std::to_string(b.fluidAmount));
#endif
            t.tags = game.registries.tagsOf("minecraft:fluid", game.registries.id("minecraft:fluid", t.id));
            return;
        }
        t.id = game.blocks.type(state).name;
        const std::string& props = stateProperties().at(std::size_t(state));
        for (std::size_t i = 0; i < props.size();) {
            const std::size_t end = std::min(props.find(',', i), props.size()), eq = props.find('=', i);
            if (eq < end) t.properties.emplace_back(props.substr(i, eq - i), props.substr(eq + 1, end - eq - 1));
            i = end + 1;
        }
        t.tags = game.registries.tagsOf("minecraft:block", game.blocks[state].block);
    };
    fill(in.block, looking(game, *watching, play.inventory.hand().item, 20, RayFluid::None), false);
    fill(in.fluid, looking(game, *watching, play.inventory.hand().item, 20, RayFluid::Any), true);
    in.entity.id.clear(), in.entity.tags.clear();
    if (const HitResult aim = play.target(); aim.type == HitResult::Entity)
        if (const Entity* e = game.entities.find(aim.entity)) in.entity.id = entityType(e->type).name, in.entity.at = e->pos, in.entity.tags = game.registries.tagsOf("minecraft:entity_type", e->type);
}

}  // namespace mc
