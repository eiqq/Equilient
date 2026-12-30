// 캡처한 접속을 되살려 마지막 장면을 그림으로 저장하고, 바닐라가 같은 자리에서 찍은 사진과 견준다.
// 사용: snapshot <캡처.bin> <저장할 png> [바닐라 사진 png] [--pack 폴더나 zip]... [--time 초] [--phase 틱] [--freeze 번째] [--live 틱마다그릴프레임] [--list 종류]      dev/client.txt(클라이언트 jar)와 dev/assets.txt 를 쓴다
#include "../capture.h"
#include "../gen/packet_ids.h"
#include "../renderer.h"
#include "../hud_feed.h"
#include "../profile.h"
#include "crash.h"
#include "sampler.h"

#include <chrono>
#include <cstdio>
#include <sstream>

using namespace mc;
namespace fs = std::filesystem;

static std::vector<std::string> split(const std::string& line, char by) {
    std::vector<std::string> out;
    std::stringstream in(line);
    for (std::string s; std::getline(in, s, by);) out.push_back(s);
    return out;
}
static std::string firstLine(const fs::path& p) {
    std::ifstream in(p);
    std::string line;
    if (!std::getline(in, line)) throw std::runtime_error("읽을 수 없음: " + p.u8string());
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    return line;
}

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    reportCrashes();
    fs::path capture, output, reference;
    std::vector<fs::path> extra;
    double wait = 1;
    std::string list;
    int freeze = 0;
    int live = 0, drawn = 0, shift = 0, clock = 0, bench = 0, copies = 0, crowd = 0, steady = 0, keep = -1, kWidth = 1280, kHeight = 720;
    std::optional<float> yaw;
    bool between = false, roam = false;
    std::vector<std::pair<std::string, std::string>> sets;
    int phase = 0;  // 움직이는 그림의 시점을 이만큼까지 넘겨 보며 바닐라 사진과 가장 닮은 때를 찾는다 (바닐라가 켜진 뒤 흐른 틱은 알 수 없다)
    for (int i = 1; i < argc; i++) {
        const std::wstring a = argv[i];
        if (a == L"--pack") extra.emplace_back(argv[++i]);
        else if (a == L"--time") wait = std::stod(argv[++i]);
        else if (a == L"--phase") phase = std::stoi(argv[++i]);
        else if (a == L"--live") live = std::stoi(argv[++i]);  // 되살리는 동안 틱마다 그린다. 앞 프레임을 이어받는 포스트 이펙트가 있을 때
        else if (a == L"--shift") shift = std::stoi(argv[++i]);  // 마지막 멈춤 앞에서 틱을 이만큼 더(음수면 덜) 돌린다. 두 클라이언트의 틱이 어긋난 만큼
        else if (a == L"--clock") clock = std::stoi(argv[++i]);  // 마지막에 게임 시각을 이만큼 옮긴다
        else if (a == L"--yaw") yaw = std::stof(argv[++i]);  // 마지막에 내 시선을 이 값으로 둔다. -180 과 180 은 같은 방향이지만 끝자리가 다르다
        else if (a == L"--bench") bench = std::stoi(argv[++i]), copies = std::stoi(argv[++i]);  // 프레임 수, 엔티티를 몇 벌 더 둘지
        else if (a == L"--roam") roam = true;  // --bench 와 함께: 카메라가 돌아다닌다
        else if (a == L"--set") { const std::string name = fs::path(argv[++i]).u8string(); sets.emplace_back(name, fs::path(argv[++i]).u8string()); }  // 설정 하나 (options.txt 의 이름과 값)
        else if (a == L"--crowd") crowd = std::stoi(argv[++i]);  // --bench 와 함께: 갑옷 입은 플레이어를 이만큼 세운다
        else if (a == L"--size") { const std::wstring s = argv[++i]; kWidth = std::stoi(s), kHeight = std::stoi(s.substr(s.find(L'x') + 1)); }
        else if (a == L"--between") between = true;  // 마지막 멈춤으로 가는 동안은 패킷마다도 그린다
        else if (a == L"--list") list = fs::path(argv[++i]).u8string();  // 이 글자가 든 종류의 엔티티를 적는다
        else if (a == L"--steady") steady = std::stoi(argv[++i]);  // 고치기 전후를 견준다 (dev/tools/speed/same.py): 프레임 번호로만 정해지는 길을 가며 프레임마다 그림의 지문을 적는다
        else if (a == L"--keep") keep = std::stoi(argv[++i]);  // 그 프레임의 그림을 남긴다
        else if (a == L"--freeze") freeze = std::stoi(argv[++i]);  // 서버가 /tick freeze 로 몇 번째 멈췄을 때의 장면인가 (dev/tools/compare/show.py)
        else (capture.empty() ? capture : output.empty() ? output : reference) = a;
    }
    if (output.empty()) return std::puts("사용: snapshot <캡처.bin> <저장할 png> [바닐라 사진 png] [--pack 폴더]... [--time 초]"), 2;
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    auto seconds = [&] { return std::chrono::duration<double>(Clock::now() - start).count(); };

    const auto jar = Pack::open(fs::u8path(firstLine("dev/client.txt")));
    const auto assets = split(firstLine("dev/assets.txt"), '\t');
    std::vector<std::shared_ptr<Pack>> packs{jar, Pack::fromAssetIndex(fs::u8path(assets.at(0)), assets.at(1))};
    for (const fs::path& p : extra) packs.push_back(Pack::open(p));

    Game game("data", jar);
    Options options;  // 비교 사진을 찍은 dev/test-client 의 설정
    options.renderDistance = 8, options.clouds = Options::Clouds::Off, options.bobView = false, options.entityDistanceScaling = 5, options.lang = "ko_kr";
    for (const auto& [name, value] : sets) options.set(name, value);
    const ShaderCompiler compiler("dev/natives/shaderc.dll");
    gpu::Device device(GetEnvironmentVariableA("MC_VALIDATE", nullptr, 0) != 0);
    const auto baked = std::make_shared<Baked>(device, compiler, packs, options, "data", "dev/natives");
    std::unique_ptr<Renderer> made;
    // 그릴 시각. 장면은 멈춰 있으므로 부분 틱은 대개 1 이다
    auto when = [before = 0.0](double t, float partial = 1) mutable { return Sight::Timing::Result{partial, partial, partial, float((t - std::exchange(before, t)) * 20), 1, partial}; };
    auto prepare = [&] {  // 바이옴 색이 필요해서 레지스트리를 받은 다음에 만든다
        if (made) return;
        made = std::make_unique<Renderer>(baked, game, options, "data");
        for (const std::string& p : made->problems) std::printf("문제: %s\n", p.c_str());
    };

    constexpr VkImageUsageFlags kColor = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, kDepth = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    const auto color = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, kWidth, kHeight, kColor), depth = device.createTexture(VK_FORMAT_D32_SFLOAT, kWidth, kHeight, kDepth);
    double now = 0;
    auto step = [&] {
        game.tick();
        if (!live || !game.environment) return;
        prepare();
        if (game.running()) made->tick();
        for (int k = 1; k <= live; k++) {
            now += 0.05 / live, made->render(game.world, color, depth, when(now, game.running() ? float(k) / float(live) : 1), now);
            device.submit();
        }
    };
    std::unique_ptr<HudFeed> hud = bench ? std::make_unique<HudFeed>(game, options) : nullptr;  // 겨룰 때는 손과 화면 정보까지
    int frozen = 0;
    bool still = false;
    std::vector<Captured> packets = readCapture(capture);
    if (shift < 0 && freeze) {  // 멈춤 앞의 틱을 몇 번 뺀다
        int seen = 0;
        std::size_t at = 0;
        for (bool on = false; at < packets.size() && seen < freeze; at++) {
            if (packets[at].state != State::Play || packets[at].packet.id != packets::play_in::TICKING_STATE) continue;
            Reader r(packets[at].packet.body);
            r.f32();
            const bool stop = r.boolean();
            seen += stop && !on, on = stop;
        }
        for (int left = -shift; at-- > 0 && left > 0;)
            if (packets[at].state == State::Tick) packets.erase(packets.begin() + std::ptrdiff_t(at)), left--;
    }
    for (const Captured& c : packets) {
        if (c.state == State::Play && c.packet.id == packets::play_in::TICKING_STATE) {
            Reader r(c.packet.body);
            r.f32();
            const bool stop = r.boolean();
            if (freeze && still && !stop && frozen == freeze) break;  // 멈춤이 풀리기 바로 앞
            frozen += stop && !still;
            if (stop && !still && frozen == freeze)
                for (int i = 0; i < shift; i++) step();
            still = stop;
        }
        if (c.state == State::Tick) {
            step();
            if (hud) hud->tick();
            continue;
        }
        game.handle(c.state, c.packet);
        if (hud && c.state == State::Play) hud->handle(c.packet.id, Reader(c.packet.body), std::int64_t(now * 1000));
        if (between && frozen == freeze - 1 && !still && made) made->render(game.world, color, depth, when(now), now), device.submit(), drawn++;
    }
    if (freeze && frozen != freeze) throw std::runtime_error("그만큼 멈춘 적이 없음: " + std::to_string(frozen) + "번");
    const double loaded = seconds();
    game.clocks.gameTime += clock;
    if (Entity* me = yaw ? game.entities.find(game.playerId) : nullptr) me->yRot = me->oldYRot = *yaw;
    if (between) std::printf("패킷 사이에 그린 프레임 %d\n", drawn);
    if (!list.empty()) game.entities.each([&](const Entity& e) {
        const EntityType& t = entityType(e.type);
        if (t.name.find(list) == std::string::npos) return;
        std::printf("%d %s 자리 %.2f %.2f %.2f 방향 %.0f %.0f 탈것 %d 속성", e.id, t.name.c_str(), e.pos[0], e.pos[1], e.pos[2], double(e.yRot), double(e.xRot), e.vehicle);
        for (const auto& [name, value] : e.attributes) std::printf(" %s=%g", name.c_str(), value);
        if (e.display) std::printf(" 보간 %d/%d (나이 %d) 크기 z %g -> %g", int(e.age - e.display->startTick), e.display->duration, e.age, double(e.display->from.scale[2]), double(e.display->to.scale[2]));
        std::printf("\n   ");
        const auto fresh = newEntityData(e.type, game.registries);
        for (std::size_t i = 0; i < e.data.size(); i++) {
            const int* n = std::get_if<int>(&e.data[i]);
            const float* f = std::get_if<float>(&e.data[i]);
            const std::string* s = std::get_if<std::string>(&e.data[i]);
            const ItemStack* stack = std::get_if<ItemStack>(&e.data[i]);
            const char* name = t.fields[i].name.c_str() + t.fields[i].name.find('.') + 1;
            if (n && *n != std::get<int>(fresh[i])) std::printf(" %s=%d", name, *n);
            if (f && *f != std::get<float>(fresh[i])) std::printf(" %s=%g", name, double(*f));
            if (s) std::printf(" %s=%s", name, s->c_str());
            if (stack && !stack->empty()) std::printf(" %s=%s(%s)", name, stack->item.c_str(), stack->component("minecraft:item_model") ? stack->component("minecraft:item_model")->text.c_str() : "");
            if (const Float3* v = std::get_if<Float3>(&e.data[i])) std::printf(" %s=%g,%g,%g", name, double((*v)[0]), double((*v)[1]), double((*v)[2]));
        }
        std::printf("\n");
    });

    prepare();
    Renderer& renderer = *made;
    const double built = seconds();
    // 지형이 다 만들어질 때까지 돌리고, 서서히 나타나는 것이 끝나도록 시간을 더 보낸다
    int frames = 0, quiet = 0;
    for (; quiet < 5 && seconds() - built < 60; frames++) {
        if (!steady) game.tick(), renderer.tick();
        renderer.render(game.world, color, depth, when(now), now);
        device.submit();
        quiet = renderer.busy() ? 0 : quiet + 1;
        if (!steady) now += 0.05;
        if (renderer.busy()) Sleep(2);
    }
    for (int i = 0; i < int(wait * 20); i++) {
        game.tick();
        renderer.tick();
        now += 0.05;
    }
    if (steady) {  // 가만히 → 돌아보며 걷기 → 제자리로 돌아와 가만히 → 돌아보기만
        Entity* me = game.entities.find(game.playerId);
        if (!me) throw std::runtime_error("내가 없음");
        const Double3 from = me->pos;
        const float yaw0 = me->yRot;
        for (int k = 0; k < steady; k++) {
            if (k % 3 == 0) game.tick(), renderer.tick();
            const int walk = k >= 8 && k < 28 ? k - 7 : 0, turn = k >= 36 ? k - 35 : walk;
            me->pos = me->old = {from[0] + walk * 0.37, from[1] - walk * 0.11, from[2] + walk * 0.23};
            me->yRot = me->oldYRot = yaw0 + float(turn) * 9;
            now += 1 / 60.0;
            const float partial = float(k % 3 + 1) / 3;
            for (int calm = 0, tries = 0; calm < 4 && tries < 4000; tries++) {
                renderer.render(game.world, color, depth, when(now, partial), now), device.submit();
                calm = renderer.busy() ? 0 : calm + 1;
                if (!calm) Sleep(1);
            }
            Image view;
            view.width = kWidth, view.height = kHeight, view.rgba = device.read(*color);
            std::uint64_t hash = 14695981039346656037ull;
            for (std::size_t i = 0; i < view.rgba.size(); i += 4) {
                std::uint32_t rgb = 0;
                std::memcpy(&rgb, &view.rgba[i], 3), hash = (hash ^ rgb) * 1099511628211ull, view.rgba[i + 3] = 255;
            }
            std::printf("프레임 %d %016llx\n", k, static_cast<unsigned long long>(hash));
            if (k + 1 == steady) std::printf("지름길 %d %d\n", renderer.shortcuts().first, renderer.shortcuts().second);
            if (k == keep) view.flipVertically(), fs::create_directories(output.parent_path()), view.save(output);
        }
        const int bad = device.validationMessages();
        if (bad) std::printf("Vulkan 검증 지적 %d개\n", bad);
        return bad ? 1 : 0;
    }
    if (bench) {  // 이 스레드가 쓴 CPU 시간만 잰다
        profiling = true;
        Interaction interaction(game, "data");
        interaction.inventory.item(0) = newItemStack("minecraft:diamond_sword"), interaction.inventory.item(1) = newItemStack("minecraft:oak_stairs"), interaction.inventory.item(40) = newItemStack("minecraft:shield");
        renderer.play(interaction);
        hud->play = &interaction;
        hud->hud.loadWaypoints(baked->resources);
        for (int k = 0; k < 20; k++) hud->tick();
        if (game.gameMode == 3) game.gameMode = 0;
        std::vector<const Entity*> all;
        game.entities.each([&](const Entity& e) { if (e.id != game.playerId && e.vehicle < 0) all.push_back(&e); });
        int id = 1 << 24;
        for (int k = 1; k <= copies; k++)
            for (const Entity* e : all) {
                Entity& c = game.entities.add(id++, e->type);
                c.pos = c.old = {e->pos[0] + (k % 8 - 4) * 0.7, e->pos[1] + k / 8 % 8 * 0.7, e->pos[2] - 2 - k / 64 * 1.5};
                c.yRot = c.oldYRot = e->yRot, c.data = e->data, c.age = e->age, c.equipment = e->equipment, c.uuid = e->uuid;
                if (e->display) *c.display = *e->display;
            }
        const Entity* me = game.entities.find(game.playerId);
        for (int k = 0; k < crowd && me; k++) {
            Entity& p = game.entities.add(id++, game.registries.id("minecraft:entity_type", "player"));
            p.uuid[0] = std::uint8_t(k), p.uuid[1] = 77;
            const float side = float(k % 10) - 4.5f, away = 4 + float(k / 10) * 1.5f, turn = me->yRot * kDegToRad;
            p.pos = p.old = {me->pos[0] + double(std::cos(turn) * side - std::sin(turn) * away), me->pos[1], me->pos[2] + double(std::sin(turn) * side + std::cos(turn) * away)};
            p.yRot = p.oldYRot = p.headYRot = p.oldHeadYRot = me->yRot + 180;
            const char* const kSuit[][2] = {{"head", "minecraft:diamond_helmet"}, {"chest", "minecraft:diamond_chestplate"}, {"legs", "minecraft:iron_leggings"}, {"feet", "minecraft:leather_boots"}, {"mainhand", "minecraft:diamond_sword"}};
            static const char* const plain = std::getenv("CROWD");  // 살펴볼 때: "맨몸", "갑옷", "이름없이"
            const std::string how = plain ? plain : "";
            for (const auto& [slot, item] : kSuit)
                if (how != "bare" && !(how == "armor" && slot == std::string("mainhand"))) p.equipment[slot] = newItemStack(item);
            if (how == "bare" || how == "armor") continue;
            packet::PlayerInfo& info = game.players[p.uuid];
            info.profile.type = Nbt::Compound;
            Nbt name;
            name.type = Nbt::String, name.text = "Player" + std::to_string(k);
            info.profile.fields.emplace_back("name", name);
        }
        for (int k = 0; k < 2; k++) renderer.tick(), renderer.render(game.world, color, depth, when(now), now), device.submit(), device.waitIdle();
        if (crowd) {
            Image view;
            view.width = kWidth, view.height = kHeight, view.rgba = device.read(*color);
            view.flipVertically();
            for (std::size_t i = 3; i < view.rgba.size(); i += 4) view.rgba[i] = 255;
            view.save(output);
        }
        profileReport(1);
        device.gpuReport(), device.timing = true;
        auto sampler = std::make_unique<Sampler>("build/samples.txt");
        const double cpu = cpuMillis(), wall = seconds();
        for (int k = 0; k < bench; k++) {
            if (k % 3 == 0) renderer.tick();
            if (Entity* self = game.entities.find(game.playerId)) {  // 카메라는 조금씩 움직인다
                self->yRot = self->oldYRot = self->yRot + 0.01f;
                if (roam) for (std::size_t i = 0; i < 3; i++) self->old[i] = self->pos[i] += std::array<double, 3>{0.01731, 0.00417, -0.01153}[i] * (k / 100 % 2 ? -1 : 1);
            }
            now += 1 / 60.0;
            renderer.render(game.world, color, depth, when(now), now);
            const HudInput& in = hud->input(1, std::int64_t(now * 1000), 1, false);
            renderer.renderGui(color, depth, [&](GuiGraphics& g) { hud->hud.draw(g, in); });
            device.mark("화면");
            device.submit();
            if (k % 3 == 0) hud->tick();
        }
        const double used = cpuMillis() - cpu, took = seconds() - wall;
        sampler.reset();
        device.waitIdle();
        const auto& reuse = renderer.parts().drawer.still;
        std::printf("디스플레이: 다시 쓴 것 %lld, 새로 적어 둔 것 %lld, 검사에서 다른 것 %lld\n", reuse.reused, reuse.made, reuse.different);
        std::printf("엔티티 %zu개로 %d프레임: 한 프레임의 CPU %.3f ms (흐른 시간 %.3f)\n", game.entities.size(), bench, used / bench, took * 1000 / bench);
        profileReport(bench);
        device.gpuReport();
        return 0;
    }
    const auto want = reference.empty() ? std::nullopt : Image::load(reference);
    if (!reference.empty() && (!want || want->width != kWidth || want->height != kHeight)) throw std::runtime_error("비교할 사진이 없거나 크기가 다름: " + reference.u8string());
    Image shot;
    std::size_t least = std::size_t(-1);
    int best = 0;
    for (int t = 0; t <= phase; t++) {
        renderer.render(game.world, color, depth, when(now), now);
        Image view;
        view.width = kWidth, view.height = kHeight, view.rgba = device.read(*color);
        view.flipVertically();
        std::size_t off = 0;
        for (std::size_t i = 0; i < view.rgba.size(); i += 4) {
            view.rgba[i + 3] = 255;
            if (want) off += std::memcmp(&view.rgba[i], &want->rgba[i], 3) != 0;
        }
        if (off < least) least = off, best = t, shot = std::move(view);
        renderer.tick();
    }
    fs::create_directories(output.parent_path());
    shot.save(output);
    const Terrain::Stats s = renderer.terrainStats();
    std::printf("%s: 읽기 %.1f초, 준비 %.1f초, 지형 %d프레임 %.1f초. 보이는 구역 %d (퍼진 구역 %d), 면 %d, 그리기 명령 %d, 정점 메모리 %zu MB, 엔티티 %zu\n", capture.stem().u8string().c_str(), loaded,
                built - loaded, frames, seconds() - built, s.visible, s.reached, s.quads, s.commands, s.bytes >> 20, game.entities.size());
    if (!list.empty()) std::printf("그린 것: %s\n", renderer.featureSummary().c_str());
    int bad = device.validationMessages();
    if (bad) std::printf("Vulkan 검증 지적 %d개\n", bad);
    if (reference.empty()) return bad ? 1 : 0;

    Image diff = shot;
    std::size_t off = 0, plain = 0;
    int worst = 0;
    double total = 0;
    for (std::size_t i = 0; i < shot.rgba.size(); i += 4) {
        int d = 0;
        for (std::size_t c = 0; c < 3; c++) d = std::max(d, std::abs(int(shot.rgba[i + c]) - int(want->rgba[i + c])));
        off += d > 0, plain += d > 8, worst = std::max(worst, d), total += d;
        for (std::size_t c = 0; c < 3; c++) diff.rgba[i + c] = std::uint8_t(std::min(255, d * 8));
    }
    diff.save(output.parent_path() / (output.stem().wstring() + L"_diff.png"));
    const double n = kWidth * kHeight / 100.0;
    std::printf("  바닐라와 비교: 다른 픽셀 %.3f%%, 눈에 띄게(8 넘게) 다른 픽셀 %.3f%%, 가장 큰 차이 %d, 평균 %.4f (시점 %d)\n", double(off) / n, double(plain) / n, worst, total / (kWidth * kHeight), best);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
