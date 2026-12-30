#include "../sight.h"
#include "../entities.h"
#include "../entity_packets.h"
#include "../gen/packet_ids.h"

#include <fstream>
#include <iostream>

namespace {
using namespace mc;

struct Check {
    std::ifstream in;
    Registries reg{"data/registries.tsv", nullptr};
    Entities entities{reg};
    int row = 0, column = 0, values = 0, floats = 0;
    explicit Check(const char* file) : in(file) { in.exceptions(std::ios::failbit | std::ios::badbit); }
    int read() { int n; in >> n; return n; }
    float number() {
        int bits = read();
        float v;
        std::memcpy(&v, &bits, sizeof v);
        return v;
    }
    void expect(int n) {
        ++column;
        ++values;
        const int answer = read();
        if (answer != n) {
            std::cerr << "row " << row << " field " << column << " 0x" << std::hex << n << " != 0x" << answer << std::dec << '\n';
            throw std::runtime_error("불일치");
        }
    }
    void expect(float v) {
        ++floats;
        int bits;
        std::memcpy(&bits, &v, sizeof v);
        expect(bits);
    }
    template<std::size_t N> void expect(const std::array<float, N>& a) { for (float v : a) expect(v); }
    template<class... T> void check(const T&... v) { (expect(v), ...); }

    void timing() {
        Sight s;
        auto& t = s.timing;
        for (row = 0; row < 2048; ++row) {
            column = 0;
            std::int64_t ms, ui;
            in >> ms >> ui;
            const int n = t.advance(ms, read() != 0);
            const float rate = number();
            const bool freeze = read() != 0;
            const int steps = read();
            if (rate > 0) s.handle(packets::play_in::TICKING_STATE,Reader(Writer().f32(rate).boolean(freeze).data),reg,19,1);
            if (steps >= 0) s.handle(packets::play_in::TICKING_STEP,Reader(Writer().varint(steps).data),reg,19,1);
            int mask = 0;
            for (int i = 0; i < n; ++i) {
                s.tick({}, s.timing.tick());
                if (t.running()) mask |= 1 << i;
            }
            const auto f = t.frame(ui);
            check(n, mask, t.running(), f.player, f.entity, f.world, f.delta, f.realtime, f.camera);
        }
        std::cout << "timing " << row << '\n';
    }
    template<std::size_t N> void vector(std::array<float,N>& v) { for (float& x : v) x = number(); }

    void packets(Sight& s) {
        namespace id = packets::play_in;
        auto send = [&](int kind, const Writer& w) { s.handle(kind, Reader(w.data), reg, 19, 1); };
        const int type = read();
        if (type >= 0) {
            const int who = read(), flags = read(), amp = read(), ticks = read();
            Writer w;
            w.varint(who).varint(type);
            if (flags < 0) send(id::REMOVE_MOB_EFFECT, w);
            else send(id::UPDATE_MOB_EFFECT, w.varint(amp).varint(ticks).u8(flags));
        }
        const int bar = read();
        if (bar >= 0) {
            const int op = read(), flags = read();
            Writer w;
            w.i64(0).i64(bar).varint(op);
            if (op == packet::BossEvent::Add) w.u8(8).u16(0).f32(1).varint(0).varint(0);
            if (op != packet::BossEvent::Remove) w.u8(flags);
            send(id::BOSS_EVENT, w);
        }
        const int seed = read();
        if (seed) {
            Writer w;
            w.varint(25).i64(0).i64(seed).varint(reg.id("minecraft:entity_type","minecraft:lightning_bolt"));
            w.f64(0).f64(0).f64(0).u8(0).u8(0).u8(0).u8(0).varint(0);
            entities.context.randomSeed = seed;
            entities.handle(id::ADD_ENTITY, Reader(w.data));
        }
        send(id::TICKING_STATE, Writer().f32(20).boolean(read() != 0));
    }

    void mixes() {
        loadItems("data/item_components.tsv");
        loadEntityTypes("data/entities.tsv", reg);
        Sight s;
        Float3 oldSky{};
        float oldFactor = 1;
        int count[4]{}, effects = 0;
        const int types = reg.size("minecraft:mob_effect");
        for (row = 0; row < 4096; ++row) {
            column = 0;
            packets(s);
            Sight::PlayerInput p;
            p.endFlashes = true;
            p.clock = read();
            Sight::FogInput a;
            const int fluid = read();
            if (fluid < 0 || fluid > 3) throw std::runtime_error("안개 종류 오류");
            ++count[fluid];
            a.fluid = Sight::Fluid(fluid);
            a.flat = read() != 0;
            a.renderDistance = read();
            a.cloudRange = read();
            a.minY = read();
            a.skyLight = read();
            a.precipitation = read() != 0;
            a.y = number();
            a.forwardX = number();
            a.spectator = p.spectator = read() != 0;
            p.invisible = read() != 0;
            p.seeFriendlyInvisibles = read() != 0;
            p.eyeInWater = read() != 0;
            const float t = number();
            a.deltaTicks = number();
            a.rain = number();
            a.thunder = number();
            a.sunAngle = number();
            vector(a.color);
            vector(a.sunrise);
            a.start = number();
            a.end = number();
            a.sky = number();
            a.cloud = number();
            Float3 sky;
            vector(sky);
            Sight::LightInput b;
            p.hideLightningFlashes = read() != 0;
            b.skyFactor = number();
            b.flicker = number();
            b.gamma = number();
            b.darknessScale = number();
            b.tickCount = read();
            vector(b.blockTint);
            vector(b.skyColor);
            vector(b.ambientColor);
            vector(b.nightColor);
            const bool running = s.timing.tick();
            entities.tick(running);
            p.lightning = entities.skyFlash;
            s.tick(p, running);

            int n = 0;
            for (int j = 0; j < types; ++j) if (s.effect(j).present) ++n;
            expect(n);
            effects += n;
            for (int j = 0; j < n; ++j) {
                const auto& e = s.effect(read());
                if (!e.present) throw std::runtime_error("효과 누락");
                check(e.duration,e.amplifier,e.ambient,e.visible,e.showIcon,e.previous,e.blend(1),e.blend(t));
            }
            a.skyColor = s.skyColor(oldSky,sky,t);
            oldSky = sky;
            const auto o = s.overlay(t);
            check(s.waterVision(),s.nightVision(t),o.nausea,o.angle,o.invisibleToSelf,s.worldFog(),s.bossDarkening(t),
                  s.end.x,s.end.y,s.end.intensity(t),s.skyFlash(),a.skyColor);
            const auto f = s.fog(a,t);
            check(f.color,f.start,f.end,f.renderStart,f.renderEnd,f.sky,f.cloud,f.renderSky);
            const auto l = s.lightmap(b);
            check(l.skyFactor,l.blockFactor,l.nightVision,l.darknessScale,l.bossDarkening,l.brightness,
                  l.blockTint,l.skyColor,l.ambientColor,l.nightColor);
            b.light = 1;  // 애드온의 camera.light
            const auto lit = s.lightmap(b);
            const float left = std::max(0.0f, 1 - s.blend(Sight::Effect::Darkness, 1) * b.darknessScale);
            for (int j = 0; j < 3; ++j) if (std::abs(lit.ambientColor[j] - mth::lerp(left, b.ambientColor[j], 1.0f)) > 1e-6f) throw std::runtime_error("더한 빛");
            if (std::abs(lit.bossDarkening - l.bossDarkening * (1 - left)) > 1e-6f || lit.darknessScale != l.darknessScale) throw std::runtime_error("더한 빛과 어둠");
            b.light = 0;
            b.previousSkyFactor = oldFactor;
            oldFactor = b.skyFactor;
            expect(s.lightmap(b).skyFactor);
            if (row%8 == 0) {
                a.local = a.spectator = false;
                const auto remote = s.fog(a,t);
                check(remote.color,remote.start,remote.end,remote.renderStart,remote.renderEnd,remote.sky,remote.cloud,remote.renderSky);
            }
        }
        std::cout << "frames " << row << " air " << count[0] << " water " << count[1] << " lava " << count[2]
                  << " snow " << count[3] << " active " << effects << " remote " << row/8 << '\n';
    }

    void camera() {
        namespace id = packets::play_in;
        auto& mob = entities.add(29, reg.id("minecraft:entity_type","minecraft:zombie"));
        for (const char* name : {"blindness","darkness","night_vision","fire_resistance"}) {
            Sight local, remote;
            Writer w;
            w.varint(mob.id).varint(reg.id("minecraft:mob_effect",name)).varint(0).varint(35).u8(8);
            local.handle(id::UPDATE_MOB_EFFECT,Reader(w.data),reg,mob.id,1);
            remote.handle(id::UPDATE_MOB_EFFECT,Reader(w.data),reg,19,1,&entities,19);
            Sight::FogInput a;
            a.color = a.skyColor = {.2f,.3f,.4f};
            a.end = a.sky = a.cloud = 128;
            for (int tick = 0; tick < 42; ++tick) {
                ++mob.age;
                local.tick({},true);
                remote.tickObserved(entities);
                if (tick < 2) continue;
                if (tick == 2) remote.handle(id::SET_CAMERA,Reader(Writer().varint(mob.id).data),reg,19,1,&entities,mob.id);
                if (tick == 38) {
                    local.handle(id::REMOVE_MOB_EFFECT,Reader(w.data),reg,mob.id,1);
                    remote.handle(id::REMOVE_MOB_EFFECT,Reader(w.data),reg,19,1,&entities,mob.id);
                }
                for (auto fluid : {Sight::Fluid::None,Sight::Fluid::Lava}) {
                    a.fluid = fluid;
                    a.local = true;
                    const auto expected = local.fog(a,.375f);
                    a.local = false;
                    const auto actual = remote.fog(a,.375f);
                    if (actual.color != expected.color || actual.start != expected.start || actual.end != expected.end ||
                        actual.renderSky != expected.renderSky || actual.cloud != expected.cloud || actual.sky != expected.sky)
                        throw std::runtime_error(std::string("관전 안개 불일치 ") + name);
                }
            }
        }
    }

    void removal() {
        Sight s;
        Writer w;
        w.varint(19).varint(reg.id("minecraft:mob_effect","minecraft:darkness")).varint(0).varint(160).u8(8);
        s.handle(packets::play_in::UPDATE_MOB_EFFECT,Reader(w.data),reg,19,1);
        for (row = 0; row < 32; ++row) {
            column = 0;
            Sight::PlayerInput p;
            p.clientLoaded = read() != 0;
            p.removed = read() != 0;
            const float t = number();
            s.tick(p, s.timing.tick());
            check(s.duration(Sight::Effect::Darkness),s.blend(Sight::Effect::Darkness,t));
        }
        std::cout << "removal " << row << '\n';
    }

    void player() {
        Sight::PlayerState p;
        LegacyRandom rng(404);
        p.portalCooldown = 5;
        for (row = 0; row < 1024; ++row) {
            column = 0;
            Sight::PlayerInput a;
            a.random = &rng;
            a.eyeInWater = read() != 0;
            a.spectator = read() != 0;
            a.sleeping = read() != 0;
            a.inPortal = read() != 0;
            a.loading = read() != 0;
            a.frozenTicks = read();
            a.skyLight = read();
            a.blockLight = read();
            a.skyDarken = read();
            a.ambientLight = number();
            const float nausea = number(), partial = number();
            p.tick(a, nausea);
            check(p.portalOld, p.portal, p.intensity(partial), p.angle(partial), p.waterVision, p.frozen,
                  p.brightness, p.portalPitch, p.sleepTimer, p.waterTicks, p.spinTime, p.spinSpeed, p.portalCooldown, p.trigger);
        }
        std::cout << "player " << row << '\n';
    }
};
}  // namespace

int main(int argc, char** argv) try {
    Check c(argc > 1 ? argv[1] : "build/sight/answers.tsv");
    c.timing();
    c.mixes();
    c.camera();
    c.removal();
    c.player();
    c.in >> std::ws;
    if (!c.in.eof()) throw std::runtime_error("남은 정답");
    std::cout << c.values << " matched (" << c.floats << " floats)\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
