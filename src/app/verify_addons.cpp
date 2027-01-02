// 애드온: 다른 서버에는 조용한가, GCB 애드온이 원래 모드(자바)와 같은 말을 하고 같은 도형을 그리는가
//   verify_addons dev/gcb_shapes.txt     원래 모드의 코드를 돌려 얻은 정답 (줄마다 "# 받은 글", 그다음에 생긴 입자들)
#include "../addons/gcb/gcb.h"
#include "../addons/addons.h"
#include "../blocks.h"
#include "../component.h"
#include "../entity_data.h"
#include "../item_codec.h"
#include "../particle_codec.h"
#include "../pack.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

using namespace mc;
namespace fs = std::filesystem;

namespace {
struct Seen { std::string wire; bool force; double v[6]; };
struct {  // 흉내 낸 본체
    std::vector<std::string> said;      // 채널 글
    std::vector<Seen> particles;
    std::vector<std::string> logs;
    std::string metadata;
    int entity = 0, camera = 0, looked = -1, leads = 0;
    bool screen = false;
    int held = -1;
    std::vector<std::string> keys;
} world;
const Registries* registries = nullptr;
const Blocks* blocks = nullptr;

std::string hex(const void* data, std::size_t n) {
    std::string out;
    for (std::size_t i = 0; i < n; i++) out += "0123456789abcdef"[static_cast<const std::uint8_t*>(data)[i] >> 4], out += "0123456789abcdef"[static_cast<const std::uint8_t*>(data)[i] & 15];
    return out;
}
std::string named(const std::string& wire, const Registries& reg, const Blocks& states) {  // 번호를 이름으로 푼 것. 번호는 버전마다 다르다
    Bytes bytes;
    for (std::size_t i = 0; i < wire.size(); i += 2) bytes.push_back(std::uint8_t(std::stoi(wire.substr(i, 2), nullptr, 16)));
    Reader r(bytes);
    const Particle p = readParticle(r, reg);
    const BlockType& block = states.type(p.blockState);
    std::ostringstream out;
    out << p.type << ' ' << block.name << '+' << p.blockState - block.firstState << ' ' << p.color << ' ' << p.toColor << ' ' << p.scale << ' ' << p.power << ' ' << p.roll << ' '
        << p.waterBlocks << ' ' << p.ticks << ' ' << p.item.item << '*' << p.item.count << ' ' << r.remaining();
    return out.str();
}
const addons::Host kHost{[](const char* text) { world.logs.push_back(text); },
    [](const char* channel, const void* data, size_t size) {
        std::string text(static_cast<const char*>(data), size);
        if (std::string(channel) == "minecraft:gcb") text = Reader(static_cast<const std::uint8_t*>(data), size).utf();
        for (char& c : text) if (!c) c = '|';
        world.said.push_back(std::string(channel) + " " + text);
    },
    [](const char* name) { world.keys.push_back(name); return int(world.keys.size()) - 1; }, [](int key) { return int(key == world.held); }, []() { return int(world.screen); }, []() { return world.camera; },
    [](int camera) { world.looked = world.camera = camera; }, [](const char* registry, const char* name) { return registries->id(registry, name); },
    [](const char* name) { try { return blocks->defaultState(name); } catch (const std::exception&) { return 0; } }, [](const char* name) { return int(std::string("VBFIQ").find(name[0])) + 10 * int(std::string(name).size()); },
    [](int entity, const void* metadata, size_t size) { world.entity = entity, world.metadata = hex(metadata, size); return 1; },
    [](const std::uint8_t uuid[16], double pos[3]) { if (uuid[0] != 0x22) return 0; pos[0] = 100, pos[1] = 64, pos[2] = -5; return 1; },
    [](const void* wire, size_t size, const double pos[3], const double velocity[3], int force) {
        try {
            Reader r(static_cast<const std::uint8_t*>(wire), size);
            (void)readParticle(r, *registries);
        } catch (const std::exception&) { return 0; }
        world.particles.push_back({hex(wire, size), force != 0, {pos[0], pos[1], pos[2], velocity[0], velocity[1], velocity[2]}});
        return 1;
    },
    []() -> ParticleEngine* { return nullptr; }, [](int steps, double ahead, int most) { world.leads += steps == 1 && ahead == 1 && most == 3; }};
}  // namespace

int main(int argc, char** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 2) return std::puts("사용: verify_addons gcb_shapes.txt"), 2;
    int bad = 0, count = 0;
    const auto check = [&](bool ok, const std::string& what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what.c_str()); };
    const fs::path home = "build/addon_check";  // 정한 적이 없는 인스턴스
    fs::remove_all(home), fs::create_directories(home);
    const auto usual = [&](const std::string& text) { std::ofstream(home / "options.txt", std::ios::binary) << text; return addons::usual(home); };
    check(addons::usual(home / "none").empty() && usual("lang:en_us\r\n").empty() && usual("equilient.linkPreviews:0\r\n").empty(), "처음에는 모두 꺼져 있다");
    check(usual("version:5023\r\nequilient.linkPreviews:3\r\n").empty(), "링크 미리보기를 쓰던 사람도 꺼진 채로 시작한다 (제작자)");
    fs::remove_all(home);
    check(addons::active().empty(), "개발 판과 시험에서는 모두 꺼져 있다");
    {  // 우리가 더한 글: 한국어 인스턴스에서는 한국어, 나머지 언어에서는 모두 영어
        addons::enable({"gcb", "previews"});
        const Resources vanilla({Pack::open("dev/ref/vanilla")});
        const auto en = Language::load(vanilla, "en_us").entries, ko = Language::load(vanilla, "ko_kr").entries, ja = Language::load(vanilla, "ja_jp").entries;
        const auto hangul = [](const std::string& s) { for (std::size_t i = 0; i + 2 < s.size(); i++) if (std::uint8_t(s[i]) >= 0xea && std::uint8_t(s[i]) <= 0xed) return true; return false; };
        std::set<std::string> ours, plain;  // 우리 키들, 한국어에서도 한글이 없는 것
        for (const auto& [key, text] : ko) if (key.find("equilient") != key.npos || key.find("gcb") != key.npos || key.find("imgurpreview") != key.npos || key == "key.keyboard.z" || key == "key.keyboard.0") {
            ours.insert(key), check(!hangul(en.at(key)) && ja.at(key) == en.at(key), key + ": 한국어가 아니면 영어로");
            if (!hangul(text)) plain.insert(key);
        }
        check(ours.size() > 30 && plain == std::set<std::string>{"category.imgurpreview", "imgurpreview.toggle.message", "key.category.equilient", "options.equilient"}, "한국어에서는 한국어로 " + std::to_string(ours.size()) + [&] { std::string s; for (const auto& k : plain) s += " " + k; return s; }());
        for (const addons::Addon* a : addons::all()) {
            const auto shown = [&] { return std::string(a->name.now()) + a->about.now(); };
            korean = true, check(hangul(shown()), std::string(a->id) + ": 런처가 한국어면 한국어로"), korean = false, check(!hangul(shown()), std::string(a->id) + ": 처음에는 영어로");
        }
    }
    addons::enable({}), check(addons::active().empty(), "모두 끈다"), addons::enable({"gcb", "unknown"}), check(addons::active().size() == 1 && std::string(addons::active()[0]->id) == "gcb", "고른 것만 켠다");
    {  // 기본 애드온의 폴더
        addons::shelf = home / "shelf";
        const auto there = [](const char* id) { return fs::exists(addons::shelf / (std::string(id) + ".eqa")); };
        const auto going = [] { addons::enable({"gcb", "shaders", "zoom-key", "chronobreak"}); std::string out; for (const auto* a : addons::active()) out += std::string(a->id) + " "; return out; };
        check(going() == "shaders ", "폴더가 없으면 기본 애드온은 돌지 않는다. 쉐이더는 늘 있다");
        addons::stock(true);
        check(there("gcb") && there("previews") && there("zoom-key") && there("chat-history") && there("chronobreak") && !there("shaders") && going() == "gcb shaders zoom-key ", "켜면 모두 놓인다");
        fs::remove(addons::shelf / "gcb.eqa");
        const auto real = addons::shared("26.3");
        check(going() == "shaders zoom-key " && real.size() == 1 && !real[0]->problem.empty(), "하나를 지우면 그것만 사라진다. 아직 받지 못한 것은 쓸 수 없다");
        addons::stock(true), check(there("gcb"), "다시 켜면 돌아온다");
        addons::stock(false), check(!fs::exists(addons::shelf) && going() == "shaders ", "끄면 모두 치운다");
        addons::shelf.clear(), addons::enable({"gcb"});
    }

    loadItems("data/item_components.tsv");
    const Registries reg("data/registries.tsv", nullptr);
    const Blocks all("data/blocks.tsv");
    registries = &reg, blocks = &all;
    const addons::Addon& a = addons::gcb();
    const auto me = a.open(kHost);
    const auto say = [&](const std::string& text) { const Bytes b = Writer().utf(text).data; me->payload("minecraft:gcb", b.data(), b.size()); };
    const auto listen = [&](const std::string& channels) { me->payload("minecraft:register", reinterpret_cast<const std::uint8_t*>(channels.data()), channels.size()); };
    const auto taken = [&] { return std::exchange(world.said, {}); };
    using List = std::vector<std::string>;
    const List hello{"minecraft:gcb 4.2.0", "minecraft:gcb FEATURE:SKIN", "minecraft:gcb FEATURE:PERSPECTIVE", "minecraft:gcb MODS:minecraft", "minecraft:gcb MODS:gcbmod", "minecraft:gcb MODS:equilient", "minecraft:gcb PERSPECTIVE:FIRST_PERSON", "minecraft:register minecraft:gcb|gcb:bulk_data"};
    check(a.keys.size() == 5 && std::string(a.keys[0].name) == "key.keyboard.z" && a.texts.size() == 6, "키 다섯과 그 이름");

    me->event(addons::Join), world.held = 0, world.camera = 1, me->tick(), me->tick(), listen("bungeecord:main"), me->tick();
    check(taken().empty() && !world.leads, "GCB 서버가 아니면 아무 말도 하지 않는다");
    me->event(addons::Leave), world.held = -1, world.camera = 0;
    listen(std::string("bungeecord:main\0minecraft:gcb", 29)), check(taken().empty(), "월드에 들어가기 전에는 말하지 않는다");
    me->event(addons::Join), check(taken() == hello, "들어가면 모드와 같은 말을 같은 차례로");
    say("Detecting GCBMOD"), check(taken() == List(hello.begin(), hello.begin() + 3), "물으면 다시 알린다");
    me->event(addons::Leave), me->event(addons::Join), check(taken().empty(), "다음 서버가 듣지 않으면 조용하다");
    say("Detecting GCBMOD"), check(taken() == hello, "먼저 말을 걸어 오면 대답한다");
    world.held = 2, me->tick(), me->tick(), check(taken() == List{"minecraft:gcb KEYINPUT:key.keyboard.c:true"}, "키를 누름");
    world.held = -1, world.screen = true, me->tick(), check(taken().empty(), "화면이 떠 있으면 미룬다");
    world.screen = false, world.held = 5, me->tick(), check(taken() == List{"minecraft:gcb KEYINPUT:key.keyboard.c:false", "minecraft:gcb KEYINPUT:key.hotbar.1:true"}, "키를 뗌, 숫자 키");
    world.held = 17, me->tick(), check(taken() == List{"minecraft:gcb KEYINPUT:key.hotbar.1:false", "minecraft:gcb KEYINPUT:key.drop:true"}, "버리기 키");
    world.camera = 2, me->tick(), check(taken() == List{"minecraft:gcb PERSPECTIVE:THIRD_PERSON_FRONT"}, "내가 바꾼 시점을 알린다");
    say("PERSPECTIVE:THIRD_PERSON_BACK"), me->tick(), check(world.looked == 1 && taken() == List{"minecraft:gcb PERSPECTIVE:THIRD_PERSON_BACK"}, "서버가 시점을 바꾸고, 바뀐 것을 다시 알린다");
    say("PERSPECTIVE:NOWHERE"), say("PERSPECTIVE"), say("SKIN"), check(world.looked == 1 && taken().empty(), "모르는 시점은 그대로");
    check(world.leads == 7, "말하는 동안에만, 틱마다 탈것을 앞당겨 그리게 한다");

    // 도형: 원래 모드가 만든 입자와 하나하나 견준다. 정답은 26.3 에서 뽑아 번호도 26.3 의 것이다
#if MC >= 260400
    const Registries before("../../data/registries.tsv", nullptr);
    const Blocks blocksBefore("../../data/blocks.tsv");
    const auto alike = [&](const std::string& got, const std::string& right) { return named(got, reg, all) == named(right, before, blocksBefore); };
#else
    const auto alike = [](const std::string& got, const std::string& right) { return got == right; };
#endif
    std::ifstream expected(argv[1]);
    std::string line, text;
    std::vector<std::string> want;
    int shapes = 0, points = 0;
    double worst = 0;
    const auto compare = [&] {
        if (text.empty()) return;
        world.particles.clear(), world.logs.clear();
        say(text), me->frame(1);
        std::vector<Seen> right;
        for (const std::string& w : want) {
            std::istringstream words(w);
            Seen s;
            std::string force, always, number;
            words >> s.wire >> force >> always, s.force = force == "true";
            for (double& v : s.v) words >> number, v = number == "NaN" ? NAN : std::strtod(number.c_str(), nullptr);
            if (std::isfinite(s.v[0] + s.v[1] + s.v[2])) right.push_back(s);  // 자리가 없는 입자는 보이지 않는다
        }
        bool same = right.size() == world.particles.size();
        for (std::size_t i = 0; same && i < right.size(); i++) {
            const Seen &p = world.particles[i], &q = right[i];
            same = alike(p.wire, q.wire) && p.force == q.force;
            for (int k = 0; k < 6; k++) if (const double off = std::abs(p.v[k] - q.v[k]) / std::max(1.0, std::abs(q.v[k])); off > 1e-9) same = false; else worst = std::max(worst, off);
        }
        if (!want.empty() && want.back() == "틀림") same = world.particles.empty();
        shapes++, points += int(right.size());
        check(same, "도형이 모드와 다름 (" + std::to_string(world.particles.size()) + "개, 정답 " + std::to_string(right.size()) + "개): " + text.substr(0, 120));
    };
    while (std::getline(expected, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, 2, "# ") == 0) compare(), text = line.substr(2), want.clear();
        else if (!line.empty()) want.push_back(line);
    }
    compare(), taken();

    const std::string axes = "1,0,0:0,1,0:0,0,1";
    world.particles.clear();
    say("PARTICLE:flame:0,0,0:0:0:false:0:line:1:0:1:" + axes + ":0:0,0,0:0,49,0");  // 50개를 1초에: 0.02초마다 하나
    me->frame(10), check(world.particles.size() == 1, "시간에 걸쳐 그린다: 처음");
    me->frame(10.1001), check(world.particles.size() == 6, "0.1초 뒤");
    me->frame(10.5001), me->event(addons::Dimension), me->frame(12), check(world.particles.size() == 26, "차원이 바뀌면 그친다");
    say("PARTICLE:flame:0,0,0:0:0:true:0:line:1:0:0:" + axes + ":0:0,0,0:0,1,0"), me->event(addons::Skip), world.particles.clear(), me->frame(12.5), check(world.particles.empty(), "다시 보기를 옮기는 동안 지나간 도형은 그리지 않는다");
    world.particles.clear(), say("PARTICLE:flame:0,0,0:0:0:true:0:line:1:0:0:" + axes + ":22222222-0000-0000-0000-000000000000:0,0,0:0,1,0"), me->frame(13);
    check(world.particles.size() == 2 && world.particles[0].v[0] == 100 && world.particles[1].v[1] == 65 && world.particles[0].force, "엔티티를 따라간다");
    world.particles.clear(), say("PARTICLE:flame:1,1,1:7:0.1:false:0:line:1:0:0:" + axes + ":0:0,0,0:0,1,0"), me->frame(14), check(world.particles.size() == 14, "점마다 여러 개");

    Writer w;  // 뼈대 묶음: 엔티티 300 에 모든 칸
    w.varint(1).varint(300).u8(255).f32(1).f32(2).f32(3).f32(0).f32(0).f32(0).f32(1).f32(4).f32(5).f32(6).f32(0).f32(0).f32(1).f32(0).varint(7).u8(64).i32(-1).i32(15728880).u8(3).f32(2).u8(8);
    me->payload("gcb:bulk_data", w.data.data(), w.data.size());
    Writer m;
    const auto kind = [](const char* n) { return kHost.serializer(n); };
    m.u8(8).varint(kind("INT")).varint(0).u8(11).varint(kind("VECTOR3")).f32(1).f32(2).f32(3).u8(13).varint(kind("QUATERNION")).f32(0).f32(0).f32(0).f32(1).u8(12).varint(kind("VECTOR3")).f32(4).f32(5).f32(6)
        .u8(14).varint(kind("QUATERNION")).f32(0).f32(0).f32(1).f32(0).u8(9).varint(kind("INT")).varint(7).u8(0).varint(kind("BYTE")).u8(64).u8(22).varint(kind("INT")).varint(-1).u8(16).varint(kind("INT")).varint(15728880)
        .u8(15).varint(kind("BYTE")).u8(3).u8(17).varint(kind("FLOAT")).f32(2).u8(24).varint(kind("BYTE")).u8(8).u8(255);
    check(world.entity == 300 && world.metadata == hex(m.data.data(), m.data.size()), "모델 뼈대의 묶음을 메타데이터로");
    const auto throws = [&](const char* channel, std::size_t n) { try { me->payload(channel, w.data.data(), n); } catch (const std::exception&) { return true; } return false; };
    check(throws("gcb:bulk_data", 9), "잘린 묶음은 던진다. 본체가 적고 넘어간다 (Link::each)");
    {  // 기본 애드온의 폴더에 든 진짜 패키지(크로노브레이크)는 켠 인스턴스에서만 돈다
        addons::shelf = home / "shelf";
        const auto pack = [](const fs::path& at, const char* id) { fs::create_directories(at), std::ofstream(at / "addon.json") << "{\"api\": 1, \"id\": \"" << id << "\", \"name\": \"x\"}", std::ofstream(at / "main.lua") << ""; };
        pack(addons::shelf / "chronobreak.eqa", "chronobreak"), pack(addons::shelf / "other", "other"), pack(home / "mine/copy", "chronobreak");
        const auto loaded = [&](const std::set<std::string>& ids, const char* folder, const std::set<std::string>& off) { addons::enable(ids); const std::size_t had = addons::active().size(); return addons::load(home / folder, off), int(addons::active().size() - had); };
        check(loaded({}, "none", {}) == 0 && loaded({"chronobreak", "other"}, "mine", {"chronobreak"}) == 0 && loaded({"chronobreak", "other"}, "none", {}) == 1, "폴더의 패키지는 켠 인스턴스에서만. 우리 것만. 인스턴스에서 끈 같은 것이 있으면 돌지 않는다");
        fs::remove_all(home);
    }
    std::printf("%s %d개 중 틀린 것 %d개 · 도형 %d개, 입자 %d개, 가장 큰 차이 %.1e\n", bad ? "실패" : "통과", count, bad, shapes, points, worst);
    return bad != 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 1;
}
