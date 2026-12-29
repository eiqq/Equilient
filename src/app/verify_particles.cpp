#include "../particles.h"
#define MC_PARTICLE_CHECKS
#include "../particle_checks.cpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <set>

namespace {
using namespace mc;
using Engine=ParticleEngine;
using Sample=Engine::Snapshot;
struct Child { std::string type; Double3 pos,vel; };
struct Counts { int runs=0,states=0,vertices=0,spawns=0,views=0,failures=0; };
struct Oracle {
    Engine engine;
    Camera camera;
    std::map<std::string,Counts> counts;
    std::map<std::string,int> frames;
    std::vector<Sprite> sprites;
    Sprite stone,apple;
    struct Sound { std::string id; Double3 pos; float volume,pitch; bool delay; std::int64_t seed; };
    std::vector<Sound> sounds;
    std::function<std::int64_t()> seeded;
    bool compareSound=false;
    int soundCount=0,soundIndex=0;
    std::vector<Child> children,expected;
    std::vector<Sample> sparks;
    std::string name;
    std::set<std::string> reported;
    int tick=-1,views=0,particleSeed=0,sparkTick=-1,sparkIndex=0,sparkCount=0,guardians=0,errors=0;
    bool created=false,section=false,rejected=false;
    std::optional<std::pair<Mat4,std::uint32_t>> guardian;
    Sample current;
    std::unique_ptr<Blocks> blocks;
    LegacyRandom animation{0};
    bool event=false;
    int blockTests=0,levelTests=0,entityTests=0,eventSpawns=0,wet=0,capped=0;
    Engine::Entity villager;
    float lastPartial=0;

    Oracle() {
        loadItems("data/item_components.tsv");
        camera.look({0,2,3},17,-11);
        std::ifstream table("data/particles.tsv");
        int maxFrames=1,dust=0;
        for (std::string line;std::getline(table,line);) {
            std::istringstream in(line);
            std::string type,provider;
            int overrideLimit=0,set=0,n=0;
            in>>type;
            if (type=="@dust" && (in>>provider) && provider=="minecraft:stone") in>>dust;
            if (type.empty() || type[0]=='@') continue;
            in>>overrideLimit>>provider>>set>>n;
            frames[type]=n;
            maxFrames=std::max(maxFrames,n);
        }
        sprites.resize(std::size_t(maxFrames));
        for (int i=0;i<maxFrames;++i) {
            auto& s=sprites[i];
            s.atlas="minecraft:particles";
            s.u0=float(i)/64; s.u1=float(i+1)/64; s.v0=.25f; s.v1=.5f;
        }
        for (const auto& pair:frames) if (pair.second) {
            std::vector<const Sprite*> set;
            for (int i=0;i<pair.second;++i) set.push_back(&sprites[i]);
            engine.sprites(pair.first,std::move(set));
        }
        stone=apple=sprites[0];
        stone.atlas="minecraft:blocks"; apple.atlas="minecraft:items";
        auto& cb=engine.cb;
        seeded=cb.soundSeed;
        cb.soundSeed={};
        cb.sound=[this](const std::string& id,Double3 pos,float volume,float pitch,bool delay,std::int64_t seed) {
            if (compareSound) sounds.push_back({id,pos,volume,pitch,delay,seed});
        };
        cb.visible=[](Double3){return true;};
        cb.block=[](Int3 p){return int(p[1]<0);};
        cb.shapes=[](int state,Int3){
            std::vector<Engine::Box> boxes;
            if (state) boxes.push_back({{}, {1,1,1}});
            return boxes;
        };
        cb.tint=[dust](int,Int3,bool falling){return falling?dust:-1;};
        cb.blockSprite=[this](int){return &stone;};
        cb.itemSprite=[this](const ItemStack&,LegacyRandom& r){r.nextInt(1);return &apple;};
        cb.particleSeed=[this]{return particleSeed;};
        cb.intercept=[this](const Particle& o,Double3 pos,Double3 v) {
            children.push_back({splitId(o.type).second,pos,v});
            return true;
        };
        cb.guardian=[this](const Mat4& m,std::uint32_t c){guardian=std::make_pair(m,c);};
    }

    void diff(const std::string& why) {
        ++counts[name].failures; ++errors;
        if (reported.insert(name).second)
            std::cerr<<"DIFF "<<name<<" seed="<<particleSeed<<" tick="<<tick<<" "<<why<<"\n";
    }
    template<class T> void check(T value,T wanted,const char* key) {
        if (std::memcmp(&value,&wanted,sizeof(T))==0) return;
        if (std::isnan(double(value)) && std::isnan(double(wanted))) return;
        std::ostringstream msg;
        msg<<std::setprecision(17)<<key<<" got "<<value<<" expected "<<wanted;
        diff(msg.str());
    }
    void compareChildren() {
        check(children.size(),expected.size(),"children");
        for (std::size_t i=0;i<std::min(children.size(),expected.size());++i) {
            auto& a=children[i]; auto& b=expected[i];
            if (a.type!=b.type) diff("child "+a.type+" expected "+b.type);
            for (int j=0;j<3;++j) {
                check(a.pos[j],b.pos[j],"child position");
                check(a.vel[j],b.vel[j],"child velocity");
            }
        }
        counts[name].spawns+=int(expected.size());
        children.clear(); expected.clear();
    }
    void begin(std::istringstream& in,bool water) {
        engine.cb.fluid=[water](Int3 at){return int(water && at[1]>=1 && at[1]<=5);};
        wet+=water;
        if (section) diff("missing E");
        int e=0,l=0,s=0;
        Double3 x{},v{};
        in>>name>>e>>particleSeed>>l>>s>>x[0]>>x[1]>>x[2]>>v[0]>>v[1]>>v[2];
        section=true; rejected=false; tick=-1; views=0;
        ++counts[name].runs;
        engine.clear(); engine.seed(e,l,s,0);
        Particle o;
        o.type="minecraft:"+name;
        o.blockState=1; o.item=newItemStack("minecraft:apple");
        o.color=name=="flash" || name=="entity_effect" || name=="tinted_leaves"?int(0x9a53b7edu):0x53b7ed;
        o.toColor=0xe26144; o.scale=1.5f; o.roll=.375f; o.power=1.25f;
        o.ticks=7; o.waterBlocks=2; o.target={4.5,3.5,-1.5};
#if MC >= 260400  // WaterCurrentDownParticleOptions.DEFAULT, BubbleColumnUpParticleOptions.HALF_POP
        if (name=="current_down") o.scale=.5f;
        if (name=="bubble_column_up") o.power=.5f;
#endif
        created=engine.create(o,x,v);
    }
    void state(std::istringstream& in) {
        if (tick>=0 && views!=3) diff("missing partial ticks");
        views=0; ++tick;
        int index=0;
        in>>index;
        check(tick,index,"tick");
        engine.tick();
        compareChildren();
        check(int(engine.count()),1,"alive");
        current={};
        engine.visit([&](const Sample& p){current=p;});
        auto& p=current;
        auto read=[&](auto value,const char* key) {
            std::string token;
            in>>token;
            if constexpr (std::is_same_v<decltype(value),double>) check(value,std::stod(token),key);
            else if constexpr (std::is_same_v<decltype(value),float>) check(value,std::stof(token),key);
            else check(int(value),std::stoi(token),key);
        };
        read(p.age,"age"); read(p.life,"lifetime");
        read(p.pos[0],"x"); read(p.pos[1],"y"); read(p.pos[2],"z");
        read(p.vel[0],"xd"); read(p.vel[1],"yd"); read(p.vel[2],"zd");
        read(p.color[0],"r"); read(p.color[1],"g"); read(p.color[2],"b");
        read(p.alpha,"alpha"); read(p.size,"size"); read(p.roll,"roll"); read(p.oldRoll,"oldRoll");
        read(p.gravity,"gravity"); read(p.friction,"friction"); read(p.ground,"ground"); read(p.physics,"physics");
        ++counts[name].states;
    }
    void view(std::istringstream& in) {
        float partial=0; int layer=0; std::string hex;
        in>>partial>>layer>>hex;
        constexpr float times[]={0,.375f,.875f};
        if (views>=3 || partial!=times[views]) diff("partial order");
        ++views; ++counts[name].views;
        if (guardian) diff("missing guardian record");
        guardian.reset();
        lastPartial=partial;
        auto layers=engine.extract(camera,partial);
        for (int i=0;i<Engine::LayerCount;++i) {
            if (i!=layer) {
                if (!layers[i].empty()) diff("unexpected layer "+std::to_string(i));
                continue;
            }
            const auto& bytes=layers[i];
            if (hex.size()%56!=0 || hex.size()!=bytes.size()*2) {
                diff("layer "+std::to_string(i)+" size "+std::to_string(bytes.size())+" expected "+std::to_string(hex.size()/2));
                continue;
            }
            const auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
            for (std::size_t j=0;j<bytes.size();++j) {
                const int want=16*digit(hex[j*2])+digit(hex[j*2+1]);
                if (bytes[j]!=want) {
                    std::ostringstream m;
                    m<<"partial "<<partial<<" byte "<<j<<" got "<<int(bytes[j])<<" expected "<<want;
                    diff(m.str());
                    break;
                }
            }
            counts[name].vertices+=int(bytes.size()/28);
        }
        if (layer< -1 || layer>=Engine::LayerCount || (layer==-1 && hex!="-")) diff("invalid layer");
    }
    void end(std::istringstream& in) {
        int e=0,p=0,l=0,s=0,removed=0;
        in>>e>>p>>l>>s>>removed;
        if (!section || rejected==created || (!rejected && views!=3)) diff("incomplete scenario");
        if (guardian) diff("missing guardian record");
        if (!removed) {
            check(tick,1023,"tick limit");
            diff("still alive at 1024 ticks");
            ++capped;
        }
        if (created && removed) { ++tick; engine.tick(); }
        compareChildren();
        check(int(engine.count()),1-removed,"final count");
        engine.visit([&](const Sample& live){current=live;});
        if (engine.lastRemoved()) current=*engine.lastRemoved();
        check(engine.engineRandom().nextInt(),e,"engine RNG");
        check(created?current.random.nextInt():0,p,"particle RNG");
        check(engine.levelRandom().nextInt(),l,"level RNG");
        check(engine.spellRandom().nextInt(),s,"spell RNG");
        section=false;
    }
    void firework(std::istringstream& in) {
        int index=0;
        in>>index;
        if (sparkTick<0) {
            name="firework_starter";
            engine.clear(); engine.seed(12345,34567,45678,0); particleSeed=23456;
            std::vector<Engine::Firework> fireworks;
            for (int i=0;i<4;++i) fireworks.push_back({i,{0x53b7ed,0xe26144},{0x100f13},true,true});
            fireworks.push_back({4,{},{},false,false});
            engine.firework({1.25,1.5,-2.75},{.125,.0625,-.1875},fireworks,false);
            engine.tick();
        }
        while (sparkTick<index) {
            check(sparkIndex,int(sparks.size()),"spark count");
            sparks.clear(); sparkIndex=0;
            tick=++sparkTick;
            engine.tick();
            engine.visit([&](const Sample& a){if (a.type=="firework" && a.age==0) sparks.push_back(a);});
        }
        if (sparkIndex>=int(sparks.size())) { diff("missing spark"); return; }
        const auto& spark=sparks[sparkIndex++];
        for (double value:spark.vel) { double expectedValue=0; in>>expectedValue; check(value,expectedValue,"velocity"); }
        for (float value:spark.color) { float expectedValue=0; in>>expectedValue; check(value,expectedValue,"color"); }
        ++sparkCount;
    }
    void soundCase(std::istringstream& in) {
        std::string id;
        Double3 pos{};
        float volume=0,pitch=0;
        bool delay=false;
        std::int64_t seed=0;
        in>>id>>pos[0]>>pos[1]>>pos[2]>>volume>>pitch>>delay>>seed;
        ++soundCount;
        if (soundIndex>=int(sounds.size())) {diff("missing sound "+id);return;}
        const auto& s=sounds[soundIndex++];
        if (s.id!=id) diff("sound "+s.id+" expected "+id);
        for (int j=0;j<3;++j) check(s.pos[j],pos[j],"sound position");
        check(s.volume,volume,"volume"); check(s.pitch,pitch,"pitch");
        check(s.delay,delay,"delay"); check(s.seed,seed,"sound seed");
    }
    void eventCase(std::istringstream& in,bool block,bool audible,bool entity) {
        compareSound=audible;
        sounds.clear(); soundIndex=0;
        engine.cb.soundSeed=audible?seeded:std::function<std::int64_t()>{};
        if (event || section) diff("unfinished section");
        event=true;
        if (!blocks) {
            blocks=std::make_unique<Blocks>("data/blocks.tsv");
            engine.bindBlocks(*blocks);
        }
        int id=0,data=0,a=0,l=0;
        in>>id;
        if (!block && !entity) in>>data;
        in>>a>>l;
        tick=0; particleSeed=block || entity?a:l;
        name=(entity?"entity/":block?"block/":"level/")+std::to_string(id)+(audible?"/sound":"");
        engine.clear(); engine.seed(12345,l,45678,0);
        animation.setSeed(a);
        const Int3 pos{1,5,-3};
        engine.cb.block=[block,id,pos](Int3 at){return block && at==pos?id:int(at[1]<0);};
        if (entity) {
            ++entityTests;
            villager.type="minecraft:villager";
            villager.random=&animation;
            villager.pos={1.25,5.5,-2.75};
            villager.prev=Double3{3,6,-2};
            villager.vel={.125,.0625,-.1875};
            in>>villager.width>>villager.height;
            engine.cb.entity=[this](int){return villager;};
            if (id>=0) engine.entityEvent(1,id);
            else {
                Particle crit;
                crit.type="minecraft:crit";
                engine.track(1,crit);
                for (int i=0;i<3;++i) {
                    for (int j=0;j<3;++j) villager.pos[j]+=villager.vel[j];
                    engine.tick();
                }
            }
        } else if (block) {
            ++blockTests;
            engine.animateBlock(pos,animation);
        } else {
            ++levelTests;
            engine.levelEvent(id,pos,data);
        }
    }
    void atlasCheck() {
        const Resources resources({Pack::open("dev/ref/vanilla")});
        const Atlas atlas(resources,"minecraft:particles");
        engine.reload(resources,atlas);
        int sets=0,images=0;
        for (const auto& entry:frames) if (entry.second) {
            name=entry.first;
            const auto& set=engine.sprites(name);
            check(int(set.size()),entry.second,"atlas frame count");
            for (const Sprite* sprite:set) {
                if (!sprite || sprite==&atlas.missing()) diff("missing atlas sprite");
                ++images;
            }
            ++sets;
        }
        std::cout<<"vanilla atlas sets="<<sets<<" frames="<<images<<"\n";
    }
    void parse(const char* path) {
        std::ifstream file(path);
        if (!file) throw std::runtime_error("cannot open oracle");
        for (std::string line;std::getline(file,line);) {
            std::istringstream in(line);
            char key=0;
            in>>key;
            if (key=='P' || key=='W') begin(in,key=='W');
            else if (key=='B' || key=='L' || key=='C' || key=='M' || key=='T')
                eventCase(in,key=='B'||key=='C',key=='C'||key=='M',key=='T');
            else if (key=='H') soundCase(in);
            else if (key=='D') {
                int a=0,l=0;
                in>>a>>l;
                if (!event) diff("unexpected D");
                check(soundIndex,int(sounds.size()),"sound count");
                eventSpawns+=int(expected.size());
                compareChildren();
                check(animation.nextInt(),a,"animation RNG");
                check(engine.levelRandom().nextInt(),l,"event RNG");
                event=false;
            }
            else if (key=='S') state(in);
            else if (key=='V') view(in);
            else if (key=='E') end(in);
            else if (key=='F') firework(in);
            else if (key=='R') rejected=true;
            else if (key=='G') {
                int c=0; float a=0;
                in>>a>>c;
                check(a,lastPartial,"guardian partial");
                if (!guardian) diff("missing guardian");
                else {
                    check(int(guardian->second),c,"guardian color");
                    for (float m:guardian->first.m) { float x=0; in>>x; check(m,x,"guardian matrix"); }
                    guardian.reset();
                    ++guardians;
                }
            } else if (key=='A') {
                Child a;
                in>>a.type;
                for (double& x:a.pos) in>>x;
                for (double& x:a.vel) in>>x;
                expected.push_back(a);
            } else diff("bad oracle row "+line);
            if (!in) throw std::runtime_error("invalid record "+line);
        }
        if (event || section || sparkTick!=8 || sparkIndex!=int(sparks.size()) || sparkCount!=940 || !guardians ||
            blockTests<560 || levelTests<66 || entityTests<27 || wet!=4 || !soundCount) diff("truncated oracle");
        atlasCheck();
    }
    int report() {
        Counts total;
        int passed=0;
        for (const auto& pair:frames) {
            name=pair.first;
            auto& n=counts[name];
            if (n.runs<3 || !n.states) diff("missing scenarios");
            passed+=n.failures==0;
            total.runs+=n.runs; total.states+=n.states; total.vertices+=n.vertices;
            total.spawns+=n.spawns; total.views+=n.views;
            std::cout<<name<<" runs="<<n.runs<<" states="<<n.states<<" vertices="<<n.vertices<<" children="<<n.spawns<<" errors="<<n.failures<<"\n";
        }
        std::cout<<"types="<<passed<<"/"<<frames.size()<<" runs="<<total.runs<<" states="<<total.states<<" views="<<total.views
                 <<" vertices="<<total.vertices<<" bytes="<<total.vertices*28<<" children="<<total.spawns<<" sparks="<<sparkCount
                 <<" guardian="<<guardians<<" errors="<<errors<<"\n";
        std::cout<<"water="<<wet<<" capped="<<capped<<" blocks="<<blockTests<<" levels="<<levelTests<<" entities="<<entityTests
                 <<" event spawns="<<eventSpawns<<" sounds="<<soundCount<<"\n";
        std::cout<<"Oracle scope: scripted UVs and light, stone floor, water, no player, 1024-tick cap. No pack overrides, live entities, mixed groups or sound playback.\n";
        return errors || !passed;
    }
};
}  // namespace

int main(int argc,char** argv) {
    try {
        Oracle oracle;
        oracle.parse(argc>1?argv[1]:"build/particles/oracle.tsv");
        const auto checked=verifyParticleEvents();
        return oracle.report() || checked!=0;
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<"\n";
        return 1;
    }
}
