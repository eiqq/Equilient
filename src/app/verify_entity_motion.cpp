// dev/tools/oracle.sh EntityMotion build/entity_motion/ticks.bin
// OUT=build/entity_motion ./build.sh verify_entity_motion
#include "../entity_motion.h"
#include "../gen/packet_ids.h"
#include "../physics.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <tuple>

namespace {
using namespace mc;

struct Counts {
    int samples = 0, draws = 0, wrong = 0, fields = 0;
};

struct Check : PhysicsWorld {
    Reader& r;
    Entities& entities;
    BlockPhysics ground;
    std::optional<PlayerPhysics> driver;
    std::map<std::string, Counts> counts;
    std::map<std::tuple<int,int,int>,int> blocks;
    std::deque<Bytes> sent;
    std::string name;
    Counts* current = nullptr;
    int area = 0, tick = 0, id = 0;
    int packets = 0, samples = 0, frames = 0, removed = 0, outgoing = 0, carts = 0, boats = 0, bad = 0, fields = 0;
    bool mismatch = false;
    std::pair<int,int> shown{-1,-1};
    Check(Reader& input, Entities& scene, const Blocks& table) : r(input), entities(scene) {
        entities.context.blocks = &table;
        entities.context.randomSeed = 0;
        entities.context.block = [this](int x,int y,int z) {
            const auto it = blocks.find({x,y,z});
            return it == blocks.end() ? 0 : it->second;
        };
        entities.context.send = [this](int packet, const Bytes& bytes) {
            Writer w;
            w.varint(packet).raw(bytes.data(), bytes.size());
            sent.push_back(std::move(w.data));
        };
    }
    int block(int x, int y, int z) const override { return entities.context.block(x,y,z); }
    void passenger() {
        Entity* p = entities.find(entities.playerId);
        const Entity* v = p && p->rides() ? entities.find(p->vehicle) : nullptr;
        if (!v) return;
        if (!driver) driver.emplace(ground);
        driver->passenger = true;
        driver->driver = motion::controlled(*v, entities);
        driver->vehicleSprint = driver->driver && motion::canSprint(*v);
        for (const auto& event : driver->tick(*this, entities.context.keys)) {
            if (event.kind != PhysicsEvent::StartSprint && event.kind != PhysicsEvent::StopSprint) continue;
            const int action = event.kind == PhysicsEvent::StartSprint ? 1 : 2;
            entities.context.send(packets::play_out::PLAYER_COMMAND, Writer().varint(p->id).varint(action).varint(0).data);
        }
        static const int flags = entityField("Entity.DATA_SHARED_FLAGS_ID");
        p->data[flags] = (motion::value<int>(*p, flags) & ~8) | (driver->sprinting ? 8 : 0);
    }
    const Entity& next() {
        id = r.i32();
        const Entity* e = entities.find(id);
        if (!e) throw ProtocolError("missing entity " + std::to_string(id) + " at " + std::to_string(area) + "/" + std::to_string(tick));
        name = entityType(e->type).name.substr(10);
        current = &counts[name];
        mismatch = false;
        return *e;
    }
    template<class T> void compare(const char* field, T expected, T actual, int index = -1) {
        ++fields, ++current->fields;
        if (!std::memcmp(&expected, &actual, sizeof(T))) return;
        if (shown.first != area) shown = {area, tick};
        if (shown.second == tick)  // 장면마다 처음 어긋난 틱만
            std::printf("  %s #%d scene %d tick %d %s%s expected %.17g got %.17g\n", name.c_str(),id,area,tick,field,
                        index < 0 ? "" : std::to_string(index).c_str(), double(expected),double(actual));
        mismatch = true;
    }
    void done() { if (mismatch) ++current->wrong, ++bad; }
    void literal(const char* label, const std::string& actual) {
        const auto n = r.u16();
        const std::string expected(reinterpret_cast<const char*>(r.take(n)), n);
        ++fields, ++current->fields;
        if (expected == actual) return;
        if (current->wrong < 3) std::printf("  %s #%d %s expected %s got %s\n",name.c_str(),id,label,expected.c_str(),actual.c_str());
        mismatch = true;
    }
    void vec(const char* label, const Double3& v) { for (int i = 0; i < 3; ++i) compare(label,r.f64(),v[std::size_t(i)],i); }
    void sample() {
        const Entity& e = next();
        ++samples, ++current->samples;
        compare("age", r.i32(), e.age);
        vec("pos", e.pos); vec("old", e.old); vec("motion",e.motion);
        vec("base",e.base);
        const auto target = e.glide.active() ? e.glide.target : Glide::Point{e.pos,e.yRot,e.xRot};
        vec("target",target.pos);
        compare("target yaw",r.f32(),target.yRot); compare("target pitch",r.f32(),target.xRot);
        compare("yaw",r.f32(),e.yRot); compare("pitch",r.f32(),e.xRot);
        compare("old yaw",r.f32(),e.oldYRot); compare("old pitch",r.f32(),e.oldXRot);
        compare("ground",r.boolean(),e.onGround); compare("glide",r.boolean(),e.glide.active());
        compare("vehicle",r.i32(),e.rides() ? e.vehicle : -1);
        if (name=="end_crystal") compare("crystal time",r.i32(),e.crystalTime);
        if (r.boolean()) {
            compare("head",r.f32(),e.headYRot); compare("old head",r.f32(),e.oldHeadYRot);
            compare("body",r.f32(),e.bodyYRot); compare("old body",r.f32(),e.oldBodyYRot); compare("scale",r.f32(),e.scale());
        }
        done();
    }
    void draw() {
        const Entity& e = next();
        if (!e.display) throw ProtocolError("missing display");
        const auto& d = *e.display;
        const float partial = r.f32();
        const bool ready = r.boolean();
        compare("ready",ready,d.ready);
        if (ready) {
            ++frames, ++current->draws;
            vec("draw pos",e.at(partial));
            compare("draw yaw",r.f32(),e.yaw(partial)); compare("draw pitch",r.f32(),e.pitch(partial));
            const float t = d.progress(e.age,partial);
            compare("progress",r.f32(),t);
            const Mat4 matrix = d.transformation(t).matrix();
            for (int i = 0; i < 16; ++i) compare("matrix",r.f32(),matrix.m[i],i);
            compare("shadow radius",r.f32(),mth::lerp(t,d.shadowRadius[0],d.shadowRadius[1]));
            compare("shadow strength",r.f32(),mth::lerp(t,d.shadowStrength[0],d.shadowStrength[1]));
            compare("brightness",r.i32(),d.brightness); compare("billboard",r.i32(),d.billboard);
            compare("glow",r.i32(),d.glowColor);
            if (r.boolean()) {
                compare("opacity",r.i32(),d.textOpacity(t));
                compare("background",r.i32(),d.backgroundColor(t));
                compare("line width",r.i32(),d.lineWidth); compare("style",r.i32(),d.style);
                literal("text",d.text.type == Nbt::String ? d.text.text : d.text.string("text"));
            } else if (name=="item_display") {
                literal("item",d.item.item);
                compare("item count",r.i32(),d.item.count); compare("item context",r.i32(),d.itemContext);
            } else compare("block",r.i32(),d.blockState);
        }
        done();
    }
    void cart() {
        const Entity& e = next();
        ++carts;
        const auto step = motion::minecartAt(e, r.f32());
        vec("cart pos",step.position); vec("cart velocity",step.movement);
        compare("cart yaw",r.f32(),step.yRot); compare("cart pitch",r.f32(),step.xRot);
        done();
    }
    void checkSent() {
        if (!sent.empty()) {
            std::printf("extra outgoing packets %zu scene %d tick %d\n",sent.size(),area,tick);
            ++bad;
            sent.clear();
        }
    }
    int run() {
        if (r.i32() != 0x454d0004) throw ProtocolError("oracle version");
        while (const int op = r.u8()) {
            switch (op) {
                case 1:
                    checkSent();
                    ++area; tick = 0;
                    entities.clear(); blocks.clear(); entities.playerId = -1;
                    driver.reset();
                    entities.context.keys = 0;
                    entities.context.relativeTickSpeed = 1;
                    entities.context.newMinecarts = r.boolean();
                    break;
                case 2: {
                    const auto n = std::size_t(r.i32());
                    Reader bytes(r.take(n), n);
                    const int packet = bytes.varint();
                    const bool forward = packet == packets::play_in::SET_TIME || packet == packets::play_in::TICKING_STATE;
                    if (entities.handle(packet, bytes) == forward) throw ProtocolError("packet routing " + std::to_string(packet));
                    ++packets;
                    break;
                }
                case 3: ++tick; entities.tick(); passenger(); break;
                case 4: sample(); break;
                case 5: draw(); break;
                case 6: {
                    const int dead = r.i32();
                    if (entities.find(dead)) {
                        std::printf("not removed %d scene %d tick %d\n",dead,area,tick);
                        ++bad;
                    }
                    ++removed;
                    break;
                }
                case 7: {
                    const int x0=r.i32(), y0=r.i32(), z0=r.i32(), x1=r.i32(), y1=r.i32(), z1=r.i32(), state=r.i32();
                    for (int x=x0;x<=x1;x++) for (int y=y0;y<=y1;y++) for (int z=z0;z<=z1;z++) blocks[{x,y,z}]=state;
                    break;
                }
                case 8:
                    entities.playerId = r.i32();
                    if (Entity* player = entities.find(entities.playerId)) player->local = true;
                    entities.context.keys = r.u8();
                    break;
                case 9: {
                    const auto n = std::size_t(r.i32());
                    const auto p = r.take(n);
                    if (sent.empty() || sent.front().size()!=n || std::memcmp(p,sent.front().data(),n)) {
                        std::printf("outgoing scene %d tick %d expected %d got %d\n",area,tick,int(*p),sent.empty() ? -1 : int(sent.front()[0]));
                        ++bad;
                    }
                    if (!sent.empty()) sent.pop_front();
                    ++outgoing;
                    break;
                }
                case 10: cart(); break;
                case 11: {
                    const Entity& e = next();
                    const float partial = r.f32();
                    compare("left",r.f32(),e.paddle(0,partial));
                    compare("right",r.f32(),e.paddle(1,partial));
                    compare("bubble",r.f32(),e.bubble(partial));
                    ++boats;
                    done();
                    break;
                }
                default: throw ProtocolError("unknown opcode " + std::to_string(op));
            }
        }
        checkSent();
        if (samples!=r.i32() || packets!=r.i32() || frames!=r.i32() || !samples || !packets)
            throw ProtocolError("incomplete oracle");
        const int errors = r.i32();
        if (errors || r.remaining()) {
            std::printf("oracle failures %d, trailing bytes %zu\n",errors,r.remaining());
            ++bad;
        }
        for (const auto& pair : counts) {
            const auto& n = pair.second;
            std::printf("%-25s samples %4d display %4d fields %6d failed %d\n",pair.first.c_str(),n.samples,n.draws,n.fields,n.wrong);
        }
        std::printf("types %zu scenes %d incoming %d samples %d display %d cart %d boat %d removed %d outgoing %d fields %d failed %d\n",
                    counts.size(),area,packets,samples,frames,carts,boats,removed,outgoing,fields,bad);
        std::puts("Uncovered: live network timing, random effects, entity-specific AI, untested dynamic blocks and vehicle combinations.");
        return bad ? 1 : 0;
    }
};
}  // namespace

int main(int argc, char** argv) try {
    Registries reg("data/registries.tsv", nullptr);
    loadItems("data/item_components.tsv");
    loadEntityTypes("data/entities.tsv",reg);
    Blocks table("data/blocks.tsv");
    // steer.bin: 내가 모는 탈것과 블록 효과 (oracle.sh EntityMotion build/entity_motion/steer.bin steer)
    int bad = 0;
    for (const std::string path : {argc > 1 ? argv[1] : "build/entity_motion/ticks.bin", "build/entity_motion/steer.bin"}) {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw ProtocolError("missing " + path);
        const Bytes bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        Reader r(bytes);
        Entities scene(reg);
        bad += Check(r,scene,table).run();
    }
    return bad;
} catch (const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
