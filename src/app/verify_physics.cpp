// 검사: dev/tools/oracle/Physics.java 의 입력만 재생한다. 정답으로 중간 상태를 보정하지 않는다.
#include "../bytes.h"
#include "../physics.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace mc;

static Bytes load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto n = std::streamsize(in.tellg());
    if (n <= 0) throw ProtocolError("정답지를 열 수 없음 " + path.u8string());
    Bytes bytes(static_cast<std::size_t>(n));
    if (!in.seekg(0).read(reinterpret_cast<char*>(bytes.data()), n)) throw ProtocolError("정답지 읽기 실패");
    return bytes;
}

static PhysicsVec vec(Reader& r) { return {r.f64(), r.f64(), r.f64()}; }

struct TestWorld final : PhysicsWorld {
    struct Fill { int x1, y1, z1, x2, y2, z2, id; };
    std::vector<Fill> fills;
    std::vector<PhysicsBox> boxes;
    std::vector<PhysicsBox> piston;
    int px = 0, py = 0, pz = 0;
    PhysicsBox limits;
    bool spinTarget = false;

    TestWorld(Reader& r, int states) {
        for (int n = r.i32(); n > 0; --n) {
            Fill f{r.i32(), r.i32(), r.i32(), r.i32(), r.i32(), r.i32(), r.i32()};
            if (f.x2 < f.x1 || f.y2 < f.y1 || f.z2 < f.z1 || f.id < 0 || f.id >= states) throw ProtocolError("잘못된 블록 배치");
            fills.push_back(f);
        }
        for (int n = r.i32(); n > 0; --n) boxes.push_back({vec(r), vec(r)});
        limits = {{r.f64(), -1e30, r.f64()}, {r.f64(), 1e30, r.f64()}};
    }

    int block(int x, int y, int z) const override {
        // 겹치는 곳은 나중에 놓은 블록을 쓴다.
        for (auto f = fills.rbegin(); f != fills.rend(); ++f)
            if (x >= f->x1 && x <= f->x2 && y >= f->y1 && y <= f->y2 && z >= f->z1 && z <= f->z2) return f->id;
        return 0;
    }

    std::vector<PhysicsBox> entities(const PhysicsBox& q) const override {
        std::vector<PhysicsBox> result;
        for (const auto& b : boxes)
            if (b.min.x < q.max.x + 1e-7 && b.max.x > q.min.x - 1e-7 && b.min.y < q.max.y + 1e-7 && b.max.y > q.min.y - 1e-7 &&
                b.min.z < q.max.z + 1e-7 && b.max.z > q.min.z - 1e-7) result.push_back(b);
        return result;
    }
    PhysicsBox border() const override { return limits; }
    std::vector<PhysicsBox> movingPiston(int x, int y, int z) const override {
        if (x == px && y == py && z == pz) return piston;
        return {};
    }
    bool spinHit(const PhysicsBox&) const override { return spinTarget; }
};

static void init(Reader& r, TestWorld& world, PlayerPhysics& p) {
    p.position = vec(r);
    const int flags = r.i32();
    if (flags & ~511) throw ProtocolError("알 수 없는 초기 상태");
    p.onGround = (flags & 1) != 0;
    p.mayFly = (flags & 2) != 0;
    p.flying = (flags & 4) != 0;
    p.spectator = p.alwaysFlies = (flags & 8) != 0;
    p.autoJump = (flags & 16) != 0;
    p.glider = (flags & 32) != 0;
    p.leatherBoots = (flags & 64) != 0;
    p.sprintWindow = (flags & 128) ? 7 : 0;
    p.flySpeed = r.f32();
    auto& a = p.attributes;
    for (auto* value : {&a.movementSpeed, &a.sneakingSpeed, &a.jumpStrength, &a.stepHeight, &a.gravity, &a.scale,
                        &a.waterMovementEfficiency, &a.movementEfficiency, &a.airDragModifier, &a.frictionModifier, &a.bounciness})
        *value = r.f64();
    if (flags & 256) {
        world.px = r.i32();
        world.py = r.i32();
        world.pz = r.i32();
        for (int n = r.i32(); n > 0; --n) world.piston.push_back({vec(r), vec(r)});
    }
}

static std::uint8_t input(Reader& r, TestWorld& world, PlayerPhysics& p) {
    p.yaw = r.f32();
    p.pitch = r.f32();
    const auto keys = r.u8();
    p.food = r.u8();
    const int flags = r.i32();
    if ((flags & ~4095) || (keys & 128)) throw ProtocolError("알 수 없는 입력");
    p.usingItem = (flags & 1) != 0;
    p.effects.slowFalling = (flags & 2) != 0;
    p.effects.blindness = (flags & 4) != 0;
    p.effects.dolphinsGrace = (flags & 8) != 0;
    p.effects.weaving = (flags & 512) != 0;
    world.spinTarget = (flags & 1024) != 0;
    p.effects.jumpBoost = r.u8();
    p.effects.levitation = r.u8();
    if (int spin = r.u8()) p.spinTicks = spin;
    p.autoSpinAttack = (flags & 128) != 0;
    if (flags & 32) p.velocity = vec(r);
    else if (flags & 64) p.addVelocity(vec(r));
    if (flags & 256) {
        const double x = r.f64(), z = r.f64();
        p.push(world, x, z);
    }
    if (flags & 16) p.fireworkBoost();
    if (flags & 2048) p.riptide(world,r.f32());
    return keys;
}

static int stateFlags(const PlayerPhysics& p) {
    return int(p.onGround) | p.horizontalCollision << 1 | p.verticalCollision << 2 | p.minorHorizontalCollision << 3 |
           p.sprinting << 4 | p.swimming << 5 | p.fallFlying << 6 | p.flying << 7 | p.inWater << 8 | p.inLava << 9 |
           p.autoSpinAttack << 10 | p.crouching << 11 | p.underWater << 12 | p.inPowderSnow << 13;
}

struct Coverage {
    unsigned flags = 0, poses = 0, kinds = 0;

    bool complete() const {
        // 시나리오가 있어도 실제로 해당 동작이 일어나야 한다.
        if (flags == 0x3fff && poses == 0x3b && kinds == 0x1ff) return true;
        std::printf("정답지에서 빠진 비트  상태 0x%x  자세 0x%x  패킷 0x%x\n", 0x3fff & ~flags, 0x3b & ~poses, 0x1ff & ~kinds);
        return false;
    }
};

struct Check {
    Coverage& seen;
    const std::string& name;
    int tick, keys;
    bool show, ok = true;

    template<class T>
    void field(const char* label, T expected, T actual) {
        // +0과 -0도 구별한다.
        if (std::memcmp(&expected, &actual, sizeof(T)) == 0) return;
        if (show) {
            if (ok) std::printf("[%s] %d틱 입력 0x%02x\n", name.c_str(), tick, unsigned(keys));
            unsigned long long a = 0, b = 0;
            std::memcpy(&a, &expected, sizeof(T));
            std::memcpy(&b, &actual, sizeof(T));
            std::printf("  %-15s 바닐라 %.17g (0x%llx) / C++ %.17g (0x%llx)\n", label, double(expected), a, double(actual), b);
        }
        ok = false;
    }

    void state(Reader& r, const PlayerPhysics& p) {
        field("x", r.f64(), p.position.x);
        field("y", r.f64(), p.position.y);
        field("z", r.f64(), p.position.z);
        field("vx", r.f64(), p.velocity.x);
        field("vy", r.f64(), p.velocity.y);
        field("vz", r.f64(), p.velocity.z);
        field("fallDistance", r.f64(), p.fallDistance);
        field("yaw", r.f32(), p.yaw);
        field("pitch", r.f32(), p.pitch);
        const int flags = r.i32(), pose = r.u8();
        if (pose > 5) throw ProtocolError("알 수 없는 자세");
        seen.flags |= unsigned(flags);
        seen.poses |= 1u << pose;
        field("flags", flags, stateFlags(p));
        field("pose", pose, int(p.pose));
    }

    int packets(Reader& r, const std::vector<PhysicsEvent>& events) {
        const int n = r.u8();
        field("packet.count", n, int(events.size()));
        for (int i = 0; i < n; ++i) {
            const int kind = r.u8();
            const bool present = i < int(events.size());
            const PhysicsEvent e = present ? events[i] : PhysicsEvent{};
            field("packet.kind", kind, present ? int(e.kind) : -1);
            if (kind == 0) field("packet.input", int(r.u8()), int(e.input));
            if (kind == 4) field("packet.flying", int(r.u8()), int(e.flying));
            if (kind > 8) throw ProtocolError("알 수 없는 패킷");
            seen.kinds |= 1u << kind;
            if (kind < 5) continue;
            field("packet.flags", int(r.u8()), int(e.onGround) | e.horizontalCollision << 1);
            if (kind == 6 || kind == 8) {
                field("packet.x", r.f64(), e.position.x);
                field("packet.y", r.f64(), e.position.y);
                field("packet.z", r.f64(), e.position.z);
            }
            if (kind == 7 || kind == 8) {
                field("packet.yaw", r.f32(), e.yaw);
                field("packet.pitch", r.f32(), e.pitch);
            }
        }
        return n;
    }
};

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc > 3) return std::puts("사용: verify_physics [ticks.bin [block_physics.tsv]]"), 2;
    const auto bytes = load(argc > 1 ? argv[1] : L"build/physics/ticks.bin");
    Reader r(bytes);
    if (r.i32() != 0x50485931) throw ProtocolError("Physics.java 정답지 형식이 다름");
    const int cases = r.i32();
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const BlockPhysics table(argc > 2 ? argv[2] : L"data/block_physics.tsv");
    std::printf("블록 상태 %d개 읽기 %.2f ms\n", table.size(), std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    int random = 0, ticks = 0, packets = 0, badCases = 0, badTicks = 0;
    Coverage seen;
    std::set<std::string> names;
    for (int c = 0; c < cases; ++c) {
        const int len = r.u16();
        std::string name(reinterpret_cast<const char*>(r.take(len)), len);
        const int count = r.i32();
        if (count < 1 || !names.insert(name).second) throw ProtocolError("중복되거나 비어 있는 시나리오 " + name);
        if (name.rfind("random-", 0) == 0) {
            if (count < 200) throw ProtocolError("무작위 시나리오가 200틱 미만 " + name);
            ++random;
        }
        TestWorld world(r, table.size());
        PlayerPhysics p(table);
        init(r, world, p);
        bool failed = false;
        for (int t = 1; t <= count; ++t) {
            const auto keys = input(r, world, p);
            const auto events = p.tick(world, keys);
            Check check{seen, name, t, keys, !failed && badCases < 10};
            check.state(r, p);
            packets += check.packets(r, events);
            ++ticks;
            if (!check.ok) {
                ++badTicks;
                if (!failed) ++badCases;
                failed = true;
            }
        }
    }
    if (r.remaining()) throw ProtocolError("정답지 끝에 남는 데이터");
    const bool pass = seen.complete() && random >= 200 && cases > random && !badCases;
    std::printf("%s: 고정 %d개, 무작위 %d개, 시나리오 일치 %d/%d개, 비트 일치 %d/%d틱, 정답 패킷 %d개\n",
                pass ? "통과" : "실패", cases - random, random, cases - badCases, cases, ticks - badTicks, ticks, packets);
    return pass ? 0 : 1;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
