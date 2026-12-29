#ifdef MC_PARTICLE_CHECKS
// verify_particles 에서 포함한다. 오라클이 한 입자씩 볼 때 지나치는 월드 쪽 경계와 순서다.
#include "particles.h"
#include "gen/packet_ids.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {
int verifyParticleEvents() {
    using namespace mc;
    using namespace packets::play_in;
    using Setting = ParticleEngine::Setting;
    int total = 0, failed = 0;
    auto check = [&](bool ok, const char* label) {
        ++total;
        if (!ok) {
            ++failed;
            std::cerr << "particle event mismatch " << label << '\n';
        }
    };
    const auto option = [](const char* path) {
        Particle o;
        o.type = std::string("minecraft:") + path;
        return o;
    };
    std::map<std::string, int> events;
    std::ifstream defs("data/particles.tsv");
    for (std::string line; std::getline(defs, line);) {
        std::istringstream row(line);
        std::string key, name;
        int id;
        if ((row >> key) && (key == "@level" || key == "@entity") && (row >> id >> name)) events[name] = id;
    }
    Registries reg("data/registries.tsv", nullptr);
    Blocks blocks("data/blocks.tsv");
    const int stone = blocks.defaultState("minecraft:stone");
    ParticleEngine e(777);
    e.cb.particleSeed = [] { return 12345; };
    const auto states = [&] {
        std::vector<ParticleEngine::Snapshot> out;
        e.visit([&](const ParticleEngine::Snapshot& p) { out.push_back(p); });
        return out;
    };
    const auto pop = option("bubble_pop");
    auto marker = option("block_marker");
    marker.blockState = stone;
    int preference = 2;
    e.clientSetting = &preference;
    check(!e.add(pop,{}), "minimal from options");
    preference = 0;
    check(e.particleSetting() == Setting::All, "live particle option");
    e.clientSetting = nullptr;
    check(e.add(pop,{32,0,0}) && !e.add(pop,{32,0,0.001}), "distance");
    e.setting = Setting::Minimal;
    check(!e.add(pop,{}) && e.add(pop,{80,0,0},{},true) && e.add(marker,{80,0,0}), "limiter override");
    check(!e.count(), "delayed insertion");
    e.tick();
    check(e.count() == 3, "first tick");
    check(!e.addAlwaysVisible(marker,{80,0,0}), "always visible distance");
    e.clear();
    e.levelRandom().setSeed(12345);
    e.setting = Setting::Decreased;
    int accepted = 0;
    for (int i = 0; i < 100; ++i) accepted += e.add(pop,{});
    check(accepted == 66, "decreased");
    e.setting = Setting::Minimal;
    accepted = 0;
    for (int i = 0; i < 100; ++i) accepted += e.add(pop,{},{},false,true);
    check(accepted == 10 && e.levelRandom().nextInt() == -587469330, "always show");
    e.clear();
    e.setting = Setting::All;
    const auto spore = option("spore_blossom_air");
    accepted = 0;
    for (int i = 0; i < 1005; ++i) accepted += e.create(spore,{});
    e.tick();
    check(accepted == 1000 && e.count() == 1000, "spore limit");
    e.clear();
    check(e.create(spore,{}), "clear limit");
    e.clear();
    e.engineRandom().setSeed(12345);
    for (int i = 0; i < 20000; ++i) e.create(marker,{});
    e.create(option("elder_guardian"),{});
    e.tick();
    check(e.count() == 14970 && e.engineRandom().nextInt() == 76179596, "quad reservoir / independent groups");
    e.clear();

    const Double3 origin{3.5,4,-1.25};
    const Float3 spread{0.1f,1.25f,-2}, speed{-0.3f,0.5f,0.25f};
    const auto send = [&](int count, int mode) {
        Writer w;
        w.varint(reg.id("minecraft:particle_type", pop.type)).boolean(true).boolean(false);
        for (double a : origin) w.f64(a);
        for (float a : spread) w.f32(a);
        for (float a : speed) w.f32(a);
        w.varint(count).varint(mode);
        return e.handle(LEVEL_PARTICLES, Reader(w.data), reg);
    };
    e.setting = Setting::Minimal;
    e.seed(777,777,777,777);
    LegacyRandom expected(777);
    bool ok = send(0,0);
    e.tick();
    auto samples = states();
    check(ok && samples.size() == 1 && samples[0].pos == origin &&
          samples[0].vel == Double3{spread[0]*speed[0],0.625,-0.5}, "packet directed");
    for (int mode : {0,1,2}) {
        e.clear();
        ok = send(9,mode);
        e.tick();
        samples = states();
        for (const auto& p : samples) {
            for (int i = 0; i < 3; ++i) {
                const double offset = mode ? expected.nextDouble() : expected.nextGaussian();
                if (p.pos[i] != origin[i] + offset * spread[i]) ok = false;
            }
            for (int i = 0; i < 3; ++i) {
                const double factor = mode == 0 ? expected.nextGaussian() : mode == 1 ? 1 : expected.nextDouble();
                if (p.vel[i] != factor * speed[i]) ok = false;
            }
        }
        check(ok && samples.size() == 9, mode == 0 ? "packet Gaussian" : mode == 1 ? "packet alternative" : "packet alternative with speed");
    }
    e.clear();
    e.setting = Setting::All;
    e.cb.blocks = &blocks;
    e.cb.block = [=](Int3 p) { return p[1] == 0 ? stone : 0; };
    e.cb.shapes = [](int s, Int3) {
        std::vector<ParticleEngine::Box> boxes;
        if (s != 0) boxes.push_back({{}, {1,0.5,1}});
        return boxes;
    };
    e.create(pop,{0.5,0.75,0.5},{0,-0.5,0});
    e.tick();
    e.tick();
    samples = states();
    check(samples.size() == 1 && samples[0].ground && samples[0].pos[1] == 0.5, "slab stop");
    e.clear();
    e.cb.outline = e.cb.shapes;
    e.destroy({},stone);
    e.crack({},1,true);
    e.tick();
    samples = states();
    check(samples.size() == 33 && samples[0].pos == Double3{0.125,0.125,0.125} &&
          samples[31].pos == Double3{0.875,0.375,0.875} && samples[32].pos[1] == 0.5 + 0.1f, "slab debris / hit face");
    e.clear();
    e.cb.outline = {};
    e.cb.shapes = {};
    int hitSounds = 0;
    const Int3 hit{-10,-15,24};
    e.cb.blockSound = [&](int state, Int3 at, bool crack) { if (state == stone && at == hit && !crack) ++hitSounds; };
    Writer block;
    block.i32(events.at("PARTICLES_AND_SOUND_DESTROY_BLOCK"));
    block.i64(std::int64_t((std::uint64_t(hit[0]) << 38) | (std::uint64_t(hit[2]) << 12) | (hit[1] & 4095))).i32(stone).boolean(false);
    ok = e.handle(LEVEL_EVENT, Reader(block.data), reg);
    e.tick();
    check(ok && e.count() == 64 && hitSounds == 1, "level event destroy");
    e.clear();
    e.cb.fluidOf = nullptr, e.cb.fluid = [](Int3) { return 3; };
    e.create(option("bubble"),origin);
    e.create(option("sulfur_bubbles"),origin);
    e.tick();
    e.tick();
    samples = states();
    check(samples.size() == 1 && samples[0].type == "bubble", "source versus flowing water");
    e.cb.fluid = [](Int3) { return 0; };
    e.tick();
    check(e.count() == 0, "bubble exits water");

    std::vector<std::string> requests, sounds;
    std::vector<Double3> points;
    e.cb.sound = [&](std::string sound, Double3, float, float, bool, std::int64_t) { sounds.push_back(sound); };
    e.cb.intercept = [&](const Particle& o, Double3 p, Double3) {
        requests.push_back(o.type);
        points.push_back(p);
        return true;
    };
    e.levelEvent(events.at("LAVA_FIZZ"),{},0);
    check(std::count(requests.begin(), requests.end(), "minecraft:large_smoke") == 8 &&
          sounds == std::vector<std::string>{"minecraft:block.lava.extinguish"}, "lava fizz");
    requests.clear();
    points.clear();
    LegacyRandom animation(777);
    const int torch = blocks.defaultState("minecraft:torch");
    e.cb.block = [=](Int3) { return torch; };
    e.animateBlock({},animation);
    check(requests == std::vector<std::string>{"minecraft:smoke","minecraft:flame"} &&
          points[0] == Double3{0.5,0.7,0.5} && points[1] == points[0], "torch");
    requests.clear();
    e.cb.block = [](Int3) { return 0; };
    e.cb.ambient = [&](Int3) { return std::vector<std::pair<Particle,float>>{{spore,1.f}}; };
    e.animateTick({},animation);
    check(requests.size() == 1334 && std::count(requests.begin(),requests.end(),spore.type) == 1334, "ambient sampling");
    requests.clear();
    e.cb.ambient = {};
    e.explode({origin,4,600,{{pop,1,1,2}}}, option("explosion"), "minecraft:entity.generic.explode");
    check(requests == std::vector<std::string>{"minecraft:explosion"} && sounds.back() == "minecraft:entity.generic.explode", "explosion initial");
    e.tick();
    e.tick();
    check(requests.size() == 513 && std::count(requests.begin(),requests.end(),pop.type) == 512, "explosion limit / single drain");
    requests.clear();
    points.clear();
    ParticleEngine::Entity target;
    target.type = "minecraft:villager";
    target.pos = {8,9,10};
    target.eyeHeight = 2;
    e.cb.entity = [&](int id) -> std::optional<ParticleEngine::Entity> {
        if (id == 1) return target;
        if (id != 2) return {};
        ParticleEngine::Entity item;
        item.type = "minecraft:item";
        return item;
    };
    e.track(1,pop);
    check(requests.size() == 6, "tracking immediate");
    target.pos[0] += 10;
    e.tick();
    check(requests.size() == 13 && points[5][0] < 9 && points[6][0] > 17, "tracking follows");
    e.tick();
    e.tick();
    check(requests.size() == 22, "tracking lifetime");
    requests.clear();
    e.entityEvent(1,events.at("VILLAGER_HAPPY"));
    check(std::count(requests.begin(),requests.end(),"minecraft:happy_villager") == 5, "entity event");
    e.clear();
    e.cb.intercept = {};
    e.pickup(2,1);
    e.tick();
    target.pos[0] += 4;
    e.tick();
    Camera cam;
    cam.position = {1,1,1};
    int drawn = 0;
    e.cb.pickupModel = [&](int id, Double3 p) { if (id == 2 && p == Double3{4,1.5,1.5}) ++drawn; };
    e.extract(cam,0.5f);
    check(drawn == 1, "moving pickup");
    e.tick();
    e.tick();
    check(e.count() == 0, "pickup lifetime");
    int cached = 0;
    e.cb.capturePickup = [&](int id) { return [&,id](Double3 p) { if (id == 2 && p == Double3{-1,-1,-1}) ++cached; }; };
    e.pickup(2,1);
    e.cb.capturePickup = {};
    e.tick();
    e.extract(cam,0);
    check(cached == 1 && drawn == 1, "pickup retains render state");
    e.clear();
    sounds.clear();
    e.cb.sound = [&](std::string sound, Double3, float volume, float pitch, bool delay, std::int64_t) {
        if (volume == 20 && pitch >= 0.9f && pitch < 1.05f && delay) sounds.push_back(sound);
    };
    e.firework({16,0,0},{},{{0,{0x123456},{0xabcdef},true,true}});
    e.tick();
    e.tick();
    check(e.count() == 100 && sounds == std::vector<std::string>{"minecraft:entity.firework_rocket.blast_far"}, "firework far sound / small ball");
    e.tick();
    int trails = 0;
    e.visit([&](const auto& p) {
        if (p.type == "firework" && p.age == 28 && p.vel == Double3{} && p.color == Float3{18/255.f,52/255.f,86/255.f}) ++trails;
    });
    check(trails == 98, "firework trails");
    e.camera = {16,0,0};
    for (int i = 0; i < 14; ++i) e.tick();
    check(sounds.size() == 1, "firework twinkle delay");
    e.tick();
    check(sounds.size() == 2 && sounds.back() == "minecraft:entity.firework_rocket.twinkle", "firework near twinkle");
    e.clear();

    // 서로 다른 아틀라스를 섞고 z 로 각 묶음 안의 제출 순서를 확인한다.
    std::array<Sprite,ParticleEngine::LayerCount> sheet;
    for (std::size_t i = 0; i < sheet.size(); ++i) {
        auto& s = sheet[i];
        s.atlas = i < 2 ? "minecraft:particles" : i < 4 ? "minecraft:blocks" : "minecraft:items";
        s.transparency.translucent = (i & 1) != 0;
        s.u0 = float(i) / 8;
        s.u1 = s.u0 + 0.125f;
        s.v1 = 1;
    }
    e.sprites(pop.type,{&sheet[0]});
    e.sprites("minecraft:flash",{&sheet[1]});
    e.cb.light = [](Int3) { return 0xb00070; };
    e.cb.blockSprite = [&](int state) { return &sheet[state == stone ? 2 : 3]; };
    e.cb.itemSprite = [&](const ItemStack& stack, LegacyRandom&) { return &sheet[stack.item == "minecraft:apple" ? 4 : 5]; };
    auto transparent = marker;
    transparent.blockState = blocks.defaultState("minecraft:glass");
    auto item = option("item");
    item.item = newItemStack("minecraft:apple");
    e.create(marker,{0,0,12});
    e.create(item,{0,0,14});
    e.create(pop,{0,0,10});
    e.create(transparent,{0,0,13});
    item.item = newItemStack("minecraft:diamond");
    e.create(item,{0,0,15});
    e.create(option("flash"),{0,0,11});
    e.create(marker,{0,0,3});
    e.tick();
    const auto layers = e.extract(Camera{},0.5f);
    ok = true;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const auto& bytes = layers[i];
        if (bytes.size() != (i == 2 ? 224u : 112u)) ok = false;
        for (std::size_t j = 0; j + 28 <= bytes.size(); j += 28) {
            float z, u;
            int light;
            std::memcpy(&z, &bytes[j + 8], 4);
            std::memcpy(&u, &bytes[j + 12], 4);
            std::memcpy(&light, &bytes[j + 24], 4);
            if (z != (j < 112 ? float(i) + 10 : 3.f) || u < sheet[i].u0 || u > sheet[i].u1 || light != 0xb00070) ok = false;
        }
    }
    check(ok, "six layers / order / UV / light");
    e.clear();
    e.cb.block = [=](Int3) { return stone; };
    e.cb.tint = [&](int state, Int3 at, bool falling) { return state == stone && at == hit && !falling ? 0xff0000 : 0; };
    e.crack(hit,1);
    e.tick();
    const auto debris = e.extract(Camera{},0)[ParticleEngine::Terrain];
    check(debris.size() == 112 && debris[20] == 153 && debris[21] == 0 && debris[22] == 0 && debris[23] == 255, "debris source tint");
    std::cout << "particle events (independent) " << total - failed << "/" << total << '\n';
    return failed;
}
}  // namespace
#endif
