// dev/tools/oracle.sh EntityLive data/entity_live_packets.tsv
#include "../entity_extract.h"
#include "../entity_motion.h"
#include "../gen/packet_ids.h"
#include "../scoreboard.h"
#include "../maps.h"
#include <charconv>
#include <set>
#include "../entities.h"
#include "../pack.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace {
using namespace mc;

// 같은 입력으로 그리는 비용만 잰다. GPU 제출 직전까지, 처음 한 번 굽는 비용 제외.
int bench(const Registries& reg, const EntityModels& models, const Resources& packs) {
    gpu::Device device{false};
    Features features{device};
    EntityCallbacks cb;
    cb.resources = &packs;
    gpu::Texture skin;
    cb.texture = [&](const std::string&) { return &skin; };
    using Clock = std::chrono::steady_clock;
    for (int i = 0; i < reg.size("minecraft:entity_type"); ++i) {
        EntityView v;
        v.type = entityType(i).name.substr(10);
        v.skin = &skin;
        v.partialTick = .375f;
        v.tickCount = 17;
        v.yaw = 45;
        v.headYaw = 27;
        v.walkSpeed = .625f;
        auto draw = [&] {
            features.clear();
            renderEntity(models, v, &features, cb);
        };
        draw();
        double ns[9];
        constexpr int n = 250;
        for (double& time : ns) {
            const auto start = Clock::now();
            for (int j = 0; j < n; ++j) draw();
            time = std::chrono::duration<double, std::nano>(Clock::now() - start).count() / n;
        }
        std::sort(std::begin(ns), std::end(ns));
        std::printf("%s\t%.1f\n", v.type.c_str(), ns[4]);
    }
    return 0;
}
std::uint64_t fnv(const Bytes& bytes) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (auto b : bytes) hash = (hash ^ b) * 0x100000001b3ull;
    return hash;
}

struct Replay {
    Registries& reg;
    const EntityModels& models;
    const Blocks blocks{"data/blocks.tsv"};
    Entities scene;
    EntityExtract context;
    std::map<std::string,gpu::Texture> handles;
    EntityCallbacks cb;
    struct Count { int same = 0, total = 0, draws = 0, scenes = 0; };
    std::map<std::string,Count> counts;
    std::vector<std::string> got;
    std::string type;
    EntityView v;
    int sample = 0, packets = 0, ticks = 0, frames = 0, failed = 0, draws = 0, items = 0, blockCalls = 0;
    std::size_t vertices = 0;
    bool debug = false, water = false, onSpawn = false;
    int bed = 0, rawErrors = 0;
    Scoreboard board;
    Maps maps;
    std::ifstream raw;
    std::map<std::pair<int,int>,std::streamoff> offsets;
    void indexRaw() {
        raw.open("build/live/live.raw",std::ios::binary);
        if (!raw) throw ProtocolError("missing live.raw");
        std::uint8_t header[12];
        while (raw.read(reinterpret_cast<char*>(header),12)) {
            Reader r(header,12);
            const int frame=r.i32(), drawId=r.i32(), size=r.i32();
            if (size<0 || !offsets.emplace(std::make_pair(frame,drawId),raw.tellg()).second) throw ProtocolError("bad raw record");
            raw.seekg(size,std::ios::cur);
        }
        raw.clear();
    }

    Replay(Registries& ids, const EntityModels& geometry, const Resources& packs, const BlockModels& states)
        : reg(ids), models(geometry), scene(reg) {
        scene.context.randomSeed = 0;
        scene.context.blocks = &blocks;
        const int fluid = blocks.defaultState("minecraft:water");
        scene.context.block = [this,fluid](int x,int y,int z) {
            if (bed && x==2 && y==4 && z==-4) return bed;
            return water && x>=0 && x<=5 && y>=2 && y<=8 && z>=-6 && z<=0 ? fluid : 0;
        };
        context.blocks = &blocks;
        context.entities = &scene;
        context.registries = &reg;
        context.blockModels = &states;
        context.maps = &maps;
        cb.map = [this](int id) {
            EntityMap result;
            if (maps.info(id)) result.texture = "map/"+std::to_string(id);
            return result;
        };
        context.lineWidth = 2;
        context.light = [](int x,int y,int z){ return ((11+y)&15)<<20 | ((6+x-z)&15)<<4; };
        cb.resources = &packs;
        cb.texture = [&](const std::string& key) { return &handles[key]; };
        cb.sprite = [](const std::string& name) {
            if (name=="block/fire_0") return Float4{.25f,.5f,.625f,.75f};
            if (name=="back" || name=="block/fire_1") return Float4{.125f,.25f,.25f,.375f};
            unsigned code = 0;
            for (const char ch : fullId(name)) code=code*31+std::uint8_t(ch);
            const float u = float(code&255)/256, t = float((code>>8)&255)/256;
            return Float4{u,t,u+1.f/256,t+1.f/256};
        };
        cb.paletted = [](const std::string& base, const std::string& palette) {
            return std::make_pair(splitId(base).second + "/" + splitId(palette).second, Float4{.25f,.5f,.625f,.75f});
        };
        cb.observe = [this](Features::Phase phase, Features::Kind kind, const RenderType& rt, const std::string& texture, const Bytes& data, int order) {
            std::ostringstream line;
            line << order << ':' << int(phase) << ':' << int(kind) << ':' << rt.pipeline.str() << ':';
            auto binding = [&](const char* name, const gpu::Texture* tex) {
                if (!tex) return;
                for (const auto& [key, handle] : handles) if (&handle == tex) {
                    line << name << '=' << key << ',';
                    return;
                }
                throw ProtocolError("missing sampler");
            };
            binding("DissolveMaskSampler",rt.mask);
            binding("GlintSampler",rt.glint);
            if (rt.texture != (texture.empty()?nullptr:&handles[texture])) line << "handle?";
            line << (texture.empty()?"-":texture) << ':' << int(rt.sort) << ':' << rt.vertexSize << ':' << data.size() << ':' << std::hex << fnv(data);
            got.push_back(line.str());
            ++draws;
            vertices += data.size()/rt.vertexSize;
            if (debug) {
                const auto at = offsets.find({frames,int(got.size())});
                if (at==offsets.end()) throw ProtocolError("missing raw draw");
                raw.clear();
                raw.seekg(at->second-4);
                std::uint8_t size[4];
                raw.read(reinterpret_cast<char*>(size),4);
                if (!raw) throw ProtocolError("bad raw size");
                Bytes ref(std::size_t(Reader(size,4).i32()));
                raw.read(reinterpret_cast<char*>(ref.data()),std::streamsize(ref.size()));
                if (!raw || data!=ref) ++rawErrors;
                for (std::size_t i=0;i<data.size() && i<ref.size();++i) if (data[i]!=ref[i]) {
                    float a = 0, b = 0;
                    if (i/4*4+4<=std::min(ref.size(),data.size())) {
                        std::memcpy(&a,&ref[i/4*4],4);
                        std::memcpy(&b,&data[i/4*4],4);
                    }
                    std::printf("byte %s %d #%d.%zu %zu+%zu java %02x %.9g cpp %02x %.9g\n",type.c_str(),sample,frames,got.size(),i/rt.vertexSize,i%rt.vertexSize,ref[i],a,data[i],b);
                    break;
                }
            }
        };
        cb.item = [this](const ItemStack& stack,ItemDisplayContext where,const EntityPose& p,int light,int overlay) {
            auto pose = p;
            pose.translate(-.5f,-.5f,-.5f);
            probe(std::string(kItemDisplayContexts[int(where)])+"/"+std::to_string(reg.id("minecraft:item",stack.item))+"/"+std::to_string(stack.count),pose,light,overlay);
            ++items;
        };
        cb.block = [this](int state,const EntityPose& pose,int light,int overlay) {
            probe("block/"+std::to_string(state),pose,light,overlay);
            ++blockCalls;
        };
    }
    void probe(const std::string& id,const EntityPose& pose,int light,int overlay) {
        Bytes bytes;
        models.bake("arrow").render(bytes,pose,light,overlay);
        RenderType rt;
        rt.pipeline = "entity_cutout";
        rt.texture = cb.texture("probe/"+id);
        cb.observe(Features::Solid,Features::Model,rt,"probe/"+id,bytes,0);
    }
    const Entity& target() {
        const auto* e = scene.find(19);
        if (!e || entityType(e->type).name != "minecraft:"+type) throw ProtocolError("missing "+type+" "+std::to_string(sample));
        return *e;
    }
    void draw(std::istringstream& row) {
        const Entity& e = target();
        row >> v.partialTick;
        std::vector<std::string> expected;
        for (std::string s; row >> s;) expected.push_back(s);
        if (expected.empty()) throw ProtocolError("missing submission");
        if (expected.size()==1 && expected.front()=="empty") expected.clear();
        got.clear();
        v.light = 0xb00000 | ((v.i("DATA_SHARED_FLAGS_ID")&1) ? 240 : 96);
        v.skin = &handles["skin"];
        if (!board.teams.empty() && !context.scoreboard) {
            static const std::string viewer = "me";
            context.scoreboard = &board;
            context.viewer = &viewer;
            cb.nameTag = [this](const std::string& name,const EntityPose& pose,int light,bool through,int offset){
                probe("name/"+name+"/"+(through?"true":"false")+"/"+std::to_string(offset),pose,light,kNoOverlay);
            };
        }
        extractEntity(v,e,context);
        if (!renderEntity(models,v,nullptr,cb) && (!e.display || e.display->ready)) got.emplace_back("unimplemented");
        auto& c = counts[type];
        c.total++;
        c.draws += int(got.size());
        if (got == expected) ++c.same;
        else {
            ++failed;
            std::size_t i=0;
            while (i<got.size() && i<expected.size() && got[i]==expected[i]) ++i;
            std::printf("diff %s %d #%d t%d+%g [%zu] java %s cpp %s\n",type.c_str(),sample,frames,e.age,v.partialTick,i+1,
                        i<expected.size()?expected[i].c_str():"-",i<got.size()?got[i].c_str():"-");
        }
        ++frames;
    }
    void packet(const std::string& hex) {
        if (hex.size()%2) throw ProtocolError("bad packet length");
        Bytes bytes(hex.size()/2);
        for(std::size_t i=0;i<bytes.size();++i) {
            const char* end = hex.data()+i*2+2;
            auto result = std::from_chars(end-2,end,bytes[i],16);
            if (result.ec!=std::errc{} || result.ptr!=end) throw ProtocolError("bad packet");
        }
        Reader r(bytes);
        const int id = r.varint();
        if (id==packets::play_in::MAP_ITEM_DATA) maps.apply(r);
        else if (!scene.handle(id,r) && !board.handle(id,r,reg) && id!=packets::play_in::ENTITY_EVENT && id!=packets::play_in::ANIMATE) throw ProtocolError("unhandled "+std::to_string(id));
        ++packets;
    }
    int run(const char* path) {
        if (debug) indexRaw();
        std::ifstream in(path);
        if (!in) throw ProtocolError("cannot open "+std::string(path));
        std::set<std::pair<std::string,int>> seen;
        int expectedTypes=0, expectedFrames=0, expectedPackets=0, expectedDraws=0, errors=-1;
        std::size_t expectedVertices=0;
        int start=0;
        for(std::string line;std::getline(in,line);) {
            std::istringstream row(line);
            std::string op;
            row >> op;
            if (op=="r") {
                std::string key;
                row >> key;
                std::vector<std::string> names;
                for(std::string s;row>>s;) names.push_back(s);
                Writer w;
                w.utf("minecraft:"+key).varint(int(names.size()));
                for (auto& name:names) w.utf(name).boolean(false);
                reg.readRegistryData(Reader(w.data));
            } else if (op=="s") {
                if (!type.empty() && frames-start<2) ++failed;
                start=frames;
                row >> type >> sample;
                if (!seen.emplace(type,sample).second) throw ProtocolError("duplicate scenario");
                ++counts[type].scenes;
                scene.clear();
                cb.nameTag=nullptr;
                context.scoreboard=nullptr;
                board=Scoreboard{};
                maps.clear();
                v=EntityView{};
                water=false;
                bed=0;
            } else if (op=="p") {
                std::string payload;
                row >> payload;
                packet(payload);
            } else if (op=="w") water=true;
            else if (op=="b") row >> bed;
            else if (op=="t") {
                if (onSpawn && v.revision<0) tick(v,target());
                scene.tick();
                tick(v,target());
                ++ticks;
            } else if (op=="d") draw(row);
            else if (op=="end") {
                if (!(row>>expectedTypes>>expectedFrames>>expectedPackets>>expectedDraws>>expectedVertices>>errors) || std::getline(in,line))
                    throw ProtocolError("bad footer");
                break;
            } else throw ProtocolError("bad row");
        }
        std::string missing;
        const int total = reg.size("minecraft:entity_type");
        for (int i=0;i<total;++i) {
            const auto name=entityType(i).name.substr(10);
            const auto& c=counts[name];
            std::printf("%-25s %d/%d scenes %d draws %d\n",name.c_str(),c.same,c.total,c.scenes,c.draws);
            if (!c.total || c.total!=c.same) missing+=" "+name;
        }
        std::printf("missing/mismatch%s\n",missing.c_str());
        std::puts("Inactive only (drawn by ModelDrawer): block_display item_display text_display");
        std::puts("Item/block/name callbacks use probe geometry. GPU, packs, arbitrary worlds and timing are outside this check.");
        if (debug) std::printf("raw byte comparisons %zu errors %d\n",offsets.size(),rawErrors);
        std::printf("types %zu/%d scenes %zu ticks %d packets %d/%d frames %d/%d expected %d draws %d/%d vertices %zu/%zu items %d blocks %d oracle errors %d\n",
                    counts.size(),total,seen.size(),ticks,packets,expectedPackets,frames-failed,frames,expectedFrames,draws,expectedDraws,vertices,expectedVertices,items,blockCalls,errors);
        return !missing.empty() || failed || errors || rawErrors || (debug && int(offsets.size())!=draws) ||
               frames-start<2 || total!=expectedTypes || int(counts.size())!=total || frames!=expectedFrames ||
               packets!=expectedPackets || draws!=expectedDraws || vertices!=expectedVertices || !items || !blockCalls;
    }
};
}  // namespace

int main(int argc, char** argv) try {
    const auto vanilla = Pack::open("dev/ref/vanilla");
    Resources packs({vanilla});
    Registries reg("data/registries.tsv",Pack::open("dev/ref/mc"));
    loadItems("data/item_components.tsv");
    loadEntityTypes("data/entities.tsv", reg);
    const auto models = EntityModels::load("data/entity_models.bin");
    if (argc > 1 && std::string_view(argv[1]) == "--bench") return bench(reg, models, packs);
    const Atlas blocks(packs,"minecraft:blocks"),items(packs,"minecraft:items");
    const Models geometry(packs,blocks,items);
    const BlockModels states(packs,geometry,"data/block_states.tsv");
    Replay replay(reg,models,packs,states);
    for (int i=2;i<argc;++i) {
        if (std::string_view(argv[i])=="debug") replay.debug=true;
        else if (std::string_view(argv[i])=="spawn") replay.onSpawn=true;
        else throw ProtocolError("unknown option");
    }
    return replay.run(argc>1?argv[1]:"data/entity_live_packets.tsv");
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n",e.what());
    return 2;
}
