// dev/tools/oracle.sh Pistons src/gen/pistons.h build/pistons/pistons.bin
#include "../world.h"
#include "../physics.h"
#include "../gen/pistons.h"
#include "../gen/packet_ids.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

using namespace mc;
using V = PhysicsVec;
using B = PhysicsBox;

struct Scene final : PhysicsWorld {
    const Blocks& blocks;
    PistonMotion motion;
    int noClip = -1;
    explicit Scene(const Blocks& b) : blocks(b) {}
    int block(int x, int y, int z) const override {
        return x || y || z ? 0 : piston::parts[0][motion.facing].moving;
    }
    std::vector<B> movingPiston(int, int, int) const override { return motion.shape(blocks,{},noClip); }
};

static V vec(Reader& r) { return {r.f64(),r.f64(),r.f64()}; }
static bool match(V a, V b) {
    return std::abs(a.x-b.x) < 1e-12 && std::abs(a.y-b.y) < 1e-12 && std::abs(a.z-b.z) < 1e-12;
}

// 합집합은 겹친 상자의 분해 순서가 달라도 같다. 두 모양의 모든 경계로 공간을 나누어 비교한다.
static bool equalShape(const std::vector<B>& a, const std::vector<B>& b) {
    const auto cuts = [&](auto axis) {
        std::vector<double> values;
        for (const auto* group : {&a,&b}) for (const B& box : *group) {
            values.push_back(box.min.*axis);
            values.push_back(box.max.*axis);
        }
        std::sort(values.begin(),values.end());
        values.erase(std::unique(values.begin(),values.end()),values.end());
        if (!values.empty()) {
            for (std::size_t i = 1; i < values.size(); ++i) values[i-1] = (values[i-1]+values[i])/2;
            values.pop_back();
        }
        return values;
    };
    const auto inside = [](const std::vector<B>& group, double x, double y, double z) {
        for (const B& box : group)
            if (box.min.x < x && x < box.max.x && box.min.y < y && y < box.max.y && box.min.z < z && z < box.max.z) return true;
        return false;
    };
    const auto xs = cuts(&V::x), ys = cuts(&V::y), zs = cuts(&V::z);
    for (double x : xs) for (double y : ys) for (double z : zs)
        if (inside(a,x,y,z) != inside(b,x,y,z)) return false;
    return true;
}

static void event(const Blocks& blocks, const BlockPhysics& table) {
    Registries reg("data/registries.tsv",nullptr);
    World world(reg,blocks);
    Writer dim, biome, login, chunk;
    dim.utf("dimension_type").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Int).u16(6).raw("height",6).i32(16).u8(0);
    biome.utf("worldgen/biome").varint(1).utf("plains").boolean(true).u8(Nbt::Compound).u8(0);
    reg.readRegistryData(Reader(dim.data));
    reg.readRegistryData(Reader(biome.data));
    login.i32(1).boolean(false).varint(0).varint(1).varint(2).varint(2).u8(0).u8(0).u8(0).varint(0).utf("overworld").i64(0);
    world.handle(packets::play_in::LOGIN,Reader(login.data));
    chunk.i32(0).i32(0).varint(0).varint(8).i64(0);
    for (int i = 0; i < 7; ++i) chunk.varint(0);
    world.handle(packets::play_in::LEVEL_CHUNK_WITH_LIGHT,Reader(chunk.data));
    struct Level final : PhysicsWorld {
        World& w;
        explicit Level(World& level) : w(level) {}
        int block(int x, int y, int z) const override { return w.block(x,y,z); }
        std::vector<B> movingPiston(int x, int y, int z) const override { return w.pistonShape({x,y,z}); }
        void beforeSend(PlayerPhysics& player) const override { w.tickPistons(&player,this); }
    } level(world);
    PlayerPhysics p(table);
    p.position = {8.5,4,8.5};
    const auto& part = piston::parts[1][1];
    const int stone = blocks.defaultState("minecraft:stone");
    world.setBlock({8,2,8},part.base);
    world.setBlock({8,3,8},piston::slime);
    world.setBlock({9,3,8},stone);
    world.pistonEvent({8,2,8},0,1,true);
    const auto packets = p.tick(level,0);
    if (packets.empty() || packets.back().kind != PhysicsEvent::Pos || packets.back().position.y != 4.51 || p.velocity.y != 1)
        throw ProtocolError("슬라임 피스톤을 같은 틱에 보고하지 않음");
    for (int i = 0; i < 7; ++i) world.tickPistons();
    if (world.block(8,3,8) != part.head || world.block(8,4,8) != piston::slime || world.block(9,4,8) != stone)
        throw ProtocolError("피스톤 확장 오류");
    world.pistonEvent({8,2,8},1,1,true);
    for (int i = 0; i < 8; ++i) world.tickPistons();
    if (world.block(8,2,8) != part.base || world.block(8,3,8) != piston::slime || world.block(9,3,8) != stone)
        throw ProtocolError("피스톤 수축 오류");
}

int main(int argc, char** argv) try {
    std::ifstream in(argc > 1 ? argv[1] : "build/pistons/pistons.bin",std::ios::binary);
    const Bytes data{std::istreambuf_iterator<char>(in),{}};
    Reader r(data);
    Blocks blocks("data/blocks.tsv");
    BlockPhysics table;
    event(blocks,table);
    int bad = 0;
    for (int i = 0; i < 48; ++i) {
        Scene scene(blocks);
        auto& m = scene.motion;
        m = {r.i32(),r.i32(),r.boolean(),r.boolean()};
        PlayerPhysics p(table);
        p.position = vec(r);
        p.onGround = r.boolean();
        for (; m.age <= 2; ++m.age) {
            std::vector<B> expected;
            for (int n = r.i32(); n > 0; --n) expected.push_back({vec(r),vec(r)});
            if (!equalShape(expected,scene.movingPiston(0,0,0))) {
                std::printf("충돌 모양 불일치 %d 틱 %d\n",i,m.age);
                ++bad;
            }
            if (m.age == 2) break;
            V total{};
            scene.noClip = m.direction();
            m.push(blocks,{},p,scene,total);
            scene.noClip = -1;
            const V pos = vec(r), vel = vec(r);
            const bool ground = r.boolean();
            if (!match(pos,p.position) || !match(vel,p.velocity) || ground != p.onGround) {
                std::printf("밀림 불일치 %d 틱 %d  위치 %g,%g,%g / %g,%g,%g\n",i,m.age,
                    p.position.x,p.position.y,p.position.z,pos.x,pos.y,pos.z);
                ++bad;
            }
        }
    }
    std::printf("피스톤 48개 모양 144개 밀기 96회, 불일치 %d\n",bad);
    return bad || r.remaining() ? 1 : 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
