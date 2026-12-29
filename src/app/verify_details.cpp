// dev/tools/oracle.sh Details && OUT=build/details ./build.sh verify_details && build/details/verify_details.exe
#include "../game.h"
#include "../model_drawer.h"
#include "../hud.h"
#include "../weather.h"
#include "../interaction.h"
#include "../mesher.h"
#include "../leashes.h"
#include "../waypoints.h"
#include "../text_objects.h"
#include "../transient_blocks.h"
#include "../block_entity_scene.h"
#include "../teams.h"
#include "../gen/packet_ids.h"

#include <fstream>
#include <iostream>
#include <sstream>

namespace mc {
int verifyDetailLeashes(const std::string&, const Registries&);
int verifyDetailWaypoints(const std::string&);
int verifyDetailObjects(const std::string&);
int verifyDetailTeams(const std::string&, Game&);
int verifyDetailMoving(const std::string&, const Blocks&);
LoadedTexture loadBorderTexture(gpu::Device&, Textures&, const Resources*);
int verifyDetailTransient(const std::string& path, const World& world) {
    std::ifstream in(path);
    TransientBlocks queue;
    int checks = 0;
    auto require = [&](bool valid) {
        if (!valid) throw std::runtime_error(path + " 줄 " + std::to_string(checks+1));
    };
    for (std::string line; std::getline(in,line); ++checks) {
        std::istringstream row(line);
        char op;
        std::int64_t n;
        require(bool(row >> op >> n));
        if (op=='P') {
            std::string hex;
            row >> hex;
            Bytes bytes;
            for (std::size_t i=0; i<hex.size(); i+=2) bytes.push_back(std::uint8_t(std::stoi(hex.substr(i,2),nullptr,16)));
            require(queue.handle(packets::play_in::ADD_TRANSIENT_BLOCK,Reader(bytes),n));
        } else if (op=='R') {
            std::int64_t time;
            require(bool(row >> time));
            queue.rebuilt(SectionPos::of(n),time);
        } else if (op=='F') {
            queue.prepare(world,n);
            for (const auto& t : queue.live) {
                std::int64_t packed;
                int state;
                Float3 at;
                require(bool(row >> packed >> state >> at[0] >> at[1] >> at[2]));
                require(packed == World::packed(t.pos) && state==t.state && at==Float3{float(t.pos.x-2.25),float(t.pos.y-65.375),float(t.pos.z+3.625)});
            }
        } else require(false);
        std::string extra;
        require(!(row >> extra));
    }
    require(checks==19 && queue.empty());
    return checks;
}
}  // namespace mc

namespace {
using namespace mc;
void expect(bool ok, const std::string& path, int line) {
    if (!ok) throw std::runtime_error(path+" 줄 "+std::to_string(line));
}

int weatherCases(const std::string& path) {
    std::ifstream in(path);
    float base;
    int n = 0, sea, expected, kind;
    bool frozen, wet;
    BlockPos p;
    while (in >> base >> frozen >> wet >> p.x >> p.y >> p.z >> sea >> expected >> kind) {
        const float t = climate::temperature(base,frozen,p,sea);
        int bits;
        std::memcpy(&bits,&t,4);
        expect(bits==expected && kind==(!wet ? 0 : t>=0.15f ? 1 : 2),path,++n);
    }
    expect(in.eof() && n==(MC >= 260400 ? 4352 : 4288),path,n);
    return n;
}

int mipCases(const std::string& path, gpu::Device& device) {
    std::ifstream in(path);
    int index, w, h, levels, n = 0, files = 0;
    while (in >> index >> w >> h >> levels) {
        ++files;
        expect(files-1 == index,path,files);
        Image im;
        if (!index) im = Image::load("dev/ref/vanilla/assets/minecraft/textures/misc/forcefield.png").value();
        else {
            im.width = w;
            im.height = h;
            for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
                const int a = index==1 ? 255 : index==2 ? 127 : index==3 ? 0 : (x*23+y*37)&255;
                const int rgb = x*1234+y*828367;
                for (int c : {rgb>>16,rgb>>8,rgb,a}) im.rgba.push_back(std::uint8_t(c));
            }
        }
        expect(im.width==w && im.height==h,path,files);
        const auto mips = WorldBorderRenderer::mipmaps(std::move(im));
        expect(int(mips.size())==levels,path,files);
        if (!index) {
            const Resources vanilla({Pack::open("dev/ref/vanilla")});
            Textures textures(device,vanilla);
            for (int i=0;i<2;++i) {
                const auto t = loadBorderTexture(device,textures,i ? &vanilla : nullptr);
                expect(t.texture->mips==levels && t.sampler.linearMin && t.sampler.maxLod>=float(levels-1),path,files);
                expect(device.read(*t.texture)==mips[0].rgba,path,files);
            }
        }
        for (const auto& m : mips) {
            unsigned hash = 1;
            for (std::size_t i=0;i<m.rgba.size();i+=4) {
                unsigned abgr;
                std::memcpy(&abgr,&m.rgba[i],4);
                hash = hash*31 + abgr;
            }
            int value;
            expect(bool(in >> value) && unsigned(value)==hash,path,files);
            ++n;
        }
    }
    expect(in.eof() && files==6 && n==23,path,files);
    return n;
}

void fixture(Game& g) {
    // 실제 청크 수신과 SET_CAMERA를 거친 뒤 조준 판단을 비교한다.
    Writer dim, biome, login, chunk;
    dim.utf("dimension_type").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Int).u16(5).raw("min_y",5).i32(64).u8(Nbt::Int).u16(6).raw("height",6).i32(16).u8(0);
    biome.utf("worldgen/biome").varint(1).utf("plains").boolean(true).u8(Nbt::Compound).u8(0);
    g.registries.readRegistryData(Reader(dim.data));
    g.registries.readRegistryData(Reader(biome.data));
    login.i32(1).boolean(false).varint(0).varint(1).varint(2).varint(2).u8(0).u8(0).u8(0).varint(0).utf("overworld").i64(0);
    g.world.handle(packets::play_in::LOGIN,Reader(login.data));
    chunk.i32(0).i32(0).varint(0).varint(8).i64(0);
    for (int i=0;i<7;i++) chunk.varint(0);
    g.world.handle(packets::play_in::LEVEL_CHUNK_WITH_LIGHT,Reader(chunk.data));
    g.playerId = g.entities.playerId = 1;
    g.entities.add(1,g.registries.id("minecraft:entity_type","player"));
    g.handle(State::Play,{packets::play_in::SET_CAMERA,Writer().varint(1).data});
    if (!g.world.loaded(0,0) || !g.cameraEntity()) throw std::runtime_error("검사용 청크와 시점");
}

int outlineCases(const std::string& path, Game& game, const BlockOutline& outline) {
    std::ifstream in(path);
    int n = 0, id, d;
    bool shown, conductor, chest;
    while (in >> id >> shown >> conductor >> chest >> d) {
        expect(id==n && n<game.blocks.size() && outline.spectator(game,{1,65,2},id)==shown,path,n+1);
        ++n;
    }
    expect(in.eof() && n==game.blocks.size(),path,n);
    return n;
}

int predicateCases(const std::string& path, Game& game, const BlockOutline& outline) {
    std::ifstream in(path);
    HitResult hit;
    hit.type = HitResult::Block;
    hit.pos = {1,65,2};
    auto held = newItemStack("minecraft:stick");
    auto& cat = game.entities.add(411,game.registries.id("minecraft:entity_type","cat"));
    const int stone = game.blocks.defaultState("minecraft:stone");
    int n = 0, chests = 0;
    for (char op; in >> op;) {
        ++n;
        int state = 0;
        bool want = false;
        expect(bool(in >> state),path,n);
        game.world.setBlock(hit.pos,state);
        if (op=='C') {
            int other = 0, flags = 0;
            expect(bool(in >> other >> flags >> want),path,n);
            game.gameMode = 3;
            game.world.setBlock({2,65,2},other);
            game.world.setBlock({1,66,2},flags < 4 && (flags&1) ? stone : 0);
            game.world.setBlock({2,66,2},flags < 4 && (flags&2) ? stone : 0);
            cat.data.at(entityField("TamableAnimal.DATA_FLAGS_ID")) = int(flags>=5);
            cat.pos = {1.5+std::max(0,flags-5),66,2.5};
            ++chests;
        } else {
            std::string tag;
            expect(op=='B' && bool(in >> want >> tag),path,n);
            game.gameMode = 2;
            held.components["minecraft:can_break"] = parseSnbt(tag);
        }
        expect(outline.allowed(game,hit,held)==want,path,n);
    }
    expect(in.eof() && chests==72 && n==127,path,n);
    return n;
}

int aimCases(const std::string& path, Game& g, BlockOutline& outline, gpu::Device& device) {
    std::ifstream in(path);
    HitResult hit;
    hit.type = HitResult::Block;
    hit.pos = {1,65,2};
    ItemStack stacks[4];
    for (int i=1;i<4;i++) stacks[i] = newItemStack("minecraft:stick");
    stacks[2].components["minecraft:can_break"] = parseSnbt("[{blocks:'minecraft:stone'}]");
    stacks[3].components["minecraft:can_place_on"] = parseSnbt("[{blocks:'minecraft:stone'}]");
    struct Line { std::string type; int color; float width; bool late; };
    std::vector<Line> expected;
    Features features(device);
    int n = 0;
    for (char op; in >> op;) {
        ++n;
        if (op=='A') {
            int id, hand;
            bool hide, want;
            expect(bool(in >> g.gameMode >> hide >> id >> hand >> want) && hand>=0 && hand<4,path,n);
            g.world.setBlock(hit.pos,id);
            expect(outline.allowed(g,hit,stacks[hand],hide)==want,path,n);
        } else {
            bool high = false, improved = false;
            Line line{};
            expect(op=='L' && bool(in >> high >> improved >> line.type >> line.color >> line.width >> line.late),path,n);
            expected.push_back(line);
            if (high && expected.size()==1) continue;
            features.clear();
            const int stone = g.blocks.defaultState("minecraft:stone");
            outline.draw(features,g.blocks,g.blocks[stone].outline,{},{},2688,line.late,high,improved);
            std::size_t index = 0;
            features.inspect([&](int order, Features::Phase phase, Features::Kind kind, float, const RenderType& type, const Bytes& bytes) {
                expect(index<expected.size(),path,n);
                const auto& l = expected[index++];
                expect(order==0 && kind==Features::ShapeOutline && phase==(l.late?Features::AfterTerrain:Features::ShapeOutlines),path,n);
                expect(type.vertexSize==24 && "pipeline/"+type.pipeline.str()==l.type && bytes.size()==12*4*24,path,n);
                for (std::size_t i=0;i<bytes.size();i+=24) {
                    float w;
                    std::memcpy(&w,&bytes[i+20],4);
                    const auto color = unsigned(bytes[i+15])<<24 | unsigned(bytes[i+12])<<16 | unsigned(bytes[i+13])<<8 | bytes[i+14];
                    expect(color==unsigned(l.color) && w==l.width,path,n);
                }
            });
            expect(index==expected.size(),path,n);
            expected.clear();
        }
    }
    expect(in.eof() && n==172 && expected.empty(),path,n);
    return n;
}
}  // namespace

int main() {
    mc::Game game("data", nullptr);
    int failures = 0;
    auto check = [&](const char* name, auto run) {
        try {
            int n = run(std::string("data/detail_") + name + ".tsv");
            if (n <= 0) throw std::runtime_error("빈 검사");
            std::cout << name << " " << n << "/" << n << '\n';
        } catch (const std::exception& e) {
            std::cerr << name << " FAIL " << e.what() << '\n';
            ++failures;
        }
    };
    check("leashes", [&](const std::string& path) { return mc::verifyDetailLeashes(path, game.registries); });
    check("waypoints", mc::verifyDetailWaypoints);
    check("objects", mc::verifyDetailObjects);
    check("teams", [&](const std::string& path) { return mc::verifyDetailTeams(path, game); });
    check("weather", weatherCases);
    mc::gpu::Device device(false);
    check("mips", [&](const std::string& path) { return mipCases(path,device); });
    fixture(game);
    check("transient", [&](const std::string& path) { return mc::verifyDetailTransient(path,game.world); });
    check("moving", [&](const std::string& path) { return mc::verifyDetailMoving(path,game.blocks); });
    mc::BlockOutline outline;
    check("outline", [&](const std::string& path) { return outlineCases(path,game,outline); });
    check("aim", [&](const std::string& path) { return aimCases(path,game,outline,device); });
    check("predicates", [&](const std::string& path) { return predicateCases(path,game,outline); });
    return failures ? 1 : 0;
}
