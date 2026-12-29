// dev/tools/oracle.sh Effects build/effects/effects.tsv
#include "../effects.h"
#include "../ambience.h"
#include "../gen/packet_ids.h"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <cstdio>

using namespace mc;
bool verifyEffectUses(Game&,ParticleEngine&,SoundEngine&,const std::filesystem::path&);
namespace {
struct Expected {
    std::string id;
    Double3 pos{};
    float volume = 1, pitch = 1;
    int source = 0;
    bool matches(const SoundRequest& r) const {
        return id == r.id && pos == r.position && volume == r.volume && pitch == r.pitch && source == int(r.source);
    }
};
std::istream& operator>>(std::istream& in, Expected& e) {
    return in >> e.id >> e.pos[0] >> e.pos[1] >> e.pos[2] >> e.volume >> e.pitch >> e.source;
}

struct Spawn {
    std::string id;
    Double3 pos{}, vel{};
};

std::istream& operator>>(std::istream& in, Spawn& p) {
    return in >> p.id >> p.pos[0] >> p.pos[1] >> p.pos[2] >> p.vel[0] >> p.vel[1] >> p.vel[2];
}

struct Counts {
    int total = 0, bad = 0, sounds = 0, particles = 0;
};

void loadTestChunks(Game& game, bool biomes) {
    for (int x=0; x<5; ++x) {
        Writer chunk;
        chunk.i32(x).i32(0).varint(0).varint(6*8);
        for (int y=0; y<6; ++y) chunk.i32(0).u16(0).u8(0).varint(!biomes || y<2 ? 0 : y<4 ? 1 : 2);
        for (int i=0; i<7; ++i) chunk.varint(0);
        game.world.handle(packets::play_in::LEVEL_CHUNK_WITH_LIGHT,Reader(chunk.data));
        if (!game.world.loaded(x,0)) throw ProtocolError("검사용 청크 없음");
    }
}

// 서버 없이도 실제 레지스트리와 청크 수신 경로를 거친다.
void fixture(Game& game, const std::vector<std::string>& script) {
    Writer dim, biome, damage, tags, login;
    dim.utf("dimension_type").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Int).u16(5).raw("min_y",5).i32(0).u8(Nbt::Int).u16(6).raw("height",6).i32(96).u8(0);
    biome.utf("worldgen/biome").varint(3);
    for (auto id : {"plains","basalt_deltas","crimson_forest"}) biome.utf(id).boolean(false);
    std::set<std::string> causes;
    tags.varint(1).utf("block").varint(4);
    for (const auto& line : script) {
        if (line.empty()) throw ProtocolError("빈 검사 행");
        if (line[0] == 'T') {
            std::istringstream s(line);
            std::string id;
            int count = 0;
            s.ignore();
            s >> id >> count;
            tags.utf(id).varint(count);
            for (int i = 0, value = 0; i < count; ++i) {
                s >> value;
                tags.varint(value);
            }
            if (!s || (s >> id)) throw ProtocolError("태그 행 오류");
        } else if (line[0] == 'D') {
            std::istringstream s(line);
            std::string id;
            s >> id >> id >> id >> id;
            if (id != "-") causes.insert(id);
        }
    }
    if (causes.size()!=51) throw ProtocolError("피해 종류 수가 다름");
    damage.utf("damage_type").varint(int(causes.size()));
    for (const auto& id : causes) damage.utf(id).boolean(false);
    for (const auto* w : {&dim,&biome,&damage}) game.registries.readRegistryData(Reader(w->data));
    game.registries.readTags(Reader(tags.data));
#if MC >= 260400  // 블록 소리는 서버가 주는 등록부에서 찾는다. 이름은 표의 마지막 칸
    std::set<std::string> sets;
    std::ifstream table("data/block_sounds.tsv");
    for (std::string line; std::getline(table,line);) if (line.back()!='-') sets.insert(line.substr(line.rfind('\t')+1));
    Writer sounds;
    sounds.utf("block_sound_set").varint(int(sets.size()));
    for (const auto& id : sets) sounds.utf(id).boolean(false);
    game.registries.readRegistryData(Reader(sounds.data));
#endif
    login.i32(1).boolean(false).varint(0).varint(1).varint(6).varint(6).u8(0).u8(1).u8(0).varint(0).utf("overworld");
    if constexpr (MC < 260400) login.i64(0);  // 26.4 부터 씨앗과 디버그 월드인지가 오지 않는다
    login.varint(0).varint(0);
    if constexpr (MC < 260400) login.u8(0);
    login.u8(0).u8(0).varint(0).varint(63).u8(0).u8(0);
    game.handle(State::Play,{packets::play_in::LOGIN,login.data});
    loadTestChunks(game,true);
}

struct Compare {
    std::vector<SoundRequest> sounds;
    std::vector<Spawn> particles;
    std::map<char,Counts> totals;
    std::map<char,int> required{{'D',MC >= 260400 ? 240 : 238},{'E',16},{'G',12},{'L',MC >= 260400 ? 160 : 148},{'H',30},{'B',30},{'P',30},{'W',39},{'R',60},{'A',6400},{'U',1152},{'Y',4}};
    void check(std::istream& in, char kind, int row, bool ok) {
        int n = 1, count = 0;
        if (kind!='L' && kind!='G') in >> n;
        auto& c = totals[kind];
        ++c.total;
        std::ostringstream detail;
        detail.precision(17);
        if (int(sounds.size())!=n) detail << " sounds " << sounds.size() << "/" << n;
        for (int i=0; i<n; ++i) {
            Expected e;
            in >> e;
            if (i>=int(sounds.size())) continue;
            const auto& heard = sounds[std::size_t(i)];
            if (e.matches(heard)) continue;
            detail << " sound " << i << " got " << heard.id;
            for (double a : heard.position) detail << " " << a;
            detail << " " << heard.volume << " " << heard.pitch << " " << int(heard.source);
        }
        if (kind=='H' || kind=='B' || kind=='P' || kind=='R' || kind=='W' || kind=='X' || kind=='C' || kind=='F' ||
            kind=='J' || kind=='Y' || kind=='N' || kind=='S') in >> count;
        if (int(particles.size())!=count) detail << " particles " << particles.size() << "/" << count;
        bool first = true;
        for (int i=0; i<count; ++i) {
            Spawn p;
            in >> p;
            if (i>=int(particles.size())) continue;
            const auto& got = particles[std::size_t(i)];
            if (p.id==got.id && p.pos==got.pos && p.vel==got.vel) continue;
            if (first) {
                detail << " particle " << i << " got " << got.id;
                for (double a : got.pos) detail << " " << a;
                for (double a : got.vel) detail << " " << a;
                first = false;
            }
        }
        std::string tail;
        if (!in || (in >> tail)) throw ProtocolError("검사 행 오류 " + std::to_string(row));
        if (!ok || !detail.str().empty()) {
            if (++c.bad<=3) std::printf("%c row %d%s%s\n",kind,row,ok ? "" : " value/RNG/tick mismatch",detail.str().c_str());
        }
        c.sounds += n;
        c.particles += count;
        sounds.clear();
        particles.clear();
    }
    bool report() {
        bool ok = true;
        int ticks = 0, events = 0, spawns = 0;
        for (const auto& [kind,n] : required) {
            const auto& c = totals[kind];
            std::printf("%c %d/%d expected %d, sounds %d, particles %d\n",kind,c.total-c.bad,c.total,n,c.sounds,c.particles);
            ok &= c.total==n && !c.bad;
            ticks += c.total;
            events += c.sounds;
            spawns += c.particles;
        }
        std::printf("%s rows %d, sounds %d, particles %d\n",ok?"PASS":"FAIL",ticks,events,spawns);
        return ok;
    }
};

bool verifyMoving(Game& g, ParticleEngine& pe, SoundEngine& sound, const std::vector<std::string>& script) {
    namespace net = packets::play_in;
    std::vector<SoundRequest> requests;
    Effects fx(g,pe,sound);
    fx.ambience().loading = true;
    fx.onSound = [&](const SoundRequest& r){ requests.push_back(r); };
    SoundRandom random(0);
    int rows = 0, bad = 0, previous = -1, tick = 0;
    for (const auto& line : script) {
        if (line[0]!='K') continue;
        std::istringstream in(line);
        int example = 0, type = 0, t = 0;
        Expected expected;
        std::string tail;
        in.ignore();
        if (!(in >> example >> type >> t >> expected) || (in >> tail)) throw ProtocolError("반복음 검사 행 오류");
        if (example != previous) {
            if (example!=previous+1) throw ProtocolError("반복음 순서 오류");
            previous = example;
            tick = 0;
            requests.clear();
            g.entities.clear();
            Entity& e = g.entities.add(example+10,type);
            Writer p;
            if (example < 3) {
                if (example==2) e.data[entityField("Bee.DATA_ANGER_END_TIME")] = std::int64_t(10000);
                p.varint(e.id);
                fx.handle(net::ADD_ENTITY,Reader(p.data));
            } else {
                if (example==4) e.data[entityField("Sniffer.DATA_STATE")] = std::string("digging");
                else e.data[entityField("Guardian.DATA_ID_ATTACK_TARGET")] = 200;
                p.i32(e.id).u8(example==4 ? 63 : 21);
                fx.handle(net::ENTITY_EVENT,Reader(p.data));
            }
        }
        Entity& e = *g.entities.find(example+10);
        e.age = t;
        e.pos = {1+t*0.1,9.25+t*0.01,4.375-t*0.01};
        e.motion = {t==1 ? 0 : t==2 ? 0.0099 : t==3 ? 0.01 : (t-3)*0.1,0.125,0};
        fx.tick();
        ++rows;
        ++tick;
        bool ok = tick==t && e.type==type && requests.size()==1;
        if (ok) {
            const auto& s = requests.front();
            ok = s.entity && s.volumeSampler && s.pitchSampler && s.id==expected.id && int(s.source)==expected.source &&
                 s.entity()==expected.pos && s.volumeSampler(random)==expected.volume && s.pitchSampler(random)==expected.pitch &&
                 s.looping==(example!=4) && s.canStartSilent==(example<3) &&
                 (s.attenuation==Attenuation::NONE)==(example==3 || example==5);
        }
        if (!ok && ++bad<=3) std::printf("K case %d tick %d starts %d\n",example,t,int(requests.size()));
    }
    g.entities.clear();
    g.entities.add(g.playerId,g.registries.id("minecraft:entity_type","player"));
    std::printf("K %d/%d expected 250, 6 sounds\n",rows-bad,rows);
    return rows==250 && !bad && previous==5;
}

bool run(Game& g, ParticleEngine& pe, SoundEngine& sound, const std::vector<std::string>& script) {
    namespace net = packets::play_in;
    const bool moving = verifyMoving(g,pe,sound,script);
    Compare test;
    Effects fx(g,pe,sound);
    const BlockPhysics blocks;
    PlayerPhysics physics(blocks);
    Entity& me = *g.entities.find(g.playerId);
    fx.onSound = [&](const SoundRequest& r){ test.sounds.push_back(r); };
    pe.cb.particleSeed = []{ return 3049LL; };
    pe.cb.intercept = [&](const Particle& p,Double3 pos,Double3 v) {
        test.particles.push_back({p.type,pos,v});
        return true;
    };
    std::unique_ptr<Ambience> ambience;
    const BlockPos at{4,1,5};
    int row = 0, tagCount = 0;
    for (const auto& line : script) {
        ++row;
        std::istringstream in(line);
        char kind = 0;
        in >> kind;
        if (kind=='K') continue;
        if (kind=='T') { ++tagCount; continue; }
        if (!test.required.count(kind)) throw ProtocolError("검사 종류 오류 " + std::to_string(row));
        const int index = test.totals[kind].total;
        bool ok = true;
        if (kind=='D' || kind=='E') {
            int type=0, local=0, seed=0, next=0, event=3;
            std::string name;
            if (kind=='D') in >> type >> local >> name >> seed >> next;
            else {
                in >> type >> event >> seed >> next;
                name = "-";
            }
            Entity& e = local ? me : g.entities.add(type+10,type);
            e.pos = e.old = {1.25,63.5,-3.75};
            e.random.setSeed(seed);
            Writer p;
            const int packetId = name=="-" ? net::ENTITY_EVENT : net::DAMAGE_EVENT;
            if (name=="-") p.i32(e.id).u8(event);
            else p.varint(e.id).varint(g.registries.id("minecraft:damage_type",name)).varint(0).varint(0).u8(0);
            g.handle(State::Play,{packetId,p.data});
            fx.handle(packetId,Reader(p.data));
            ok = e.type==type && e.random.nextInt()==next;
        } else if (kind=='L' || kind=='G') {
            int id=0, seed=0, next=0;
            in >> id >> seed >> next;
            Writer p;
            p.i32(id).i64(World::packed({3,44,-7})).i32(0).boolean(kind=='G');
            pe.camera = {};
            pe.levelRandom().setSeed(seed);
            fx.handle(net::LEVEL_EVENT,Reader(p.data));
            ok = pe.levelRandom().nextInt()==next;
        } else if (kind=='H' || kind=='B' || kind=='P') {
            using E = InteractionEvent;
            E event{};
            in >> event.state;
            event.pos = at;
            pe.clear();
            if (kind=='H' && !index) {
                me.pos = me.old = {2,1,2};
                g.world.setBlock({4,0,5},g.blocks.defaultState("minecraft:stone"));
                pe.levelRandom().setSeed(715);
            }
            g.world.setBlock(at,event.state);
            if (kind=='H') in >> event.face;
            event.kind = kind=='H' ? E::HitSound : kind=='B' ? E::BreakSound : E::PlaceSound;
            fx.interaction(event);
            if (kind!='P') {
                event.kind = kind=='H' ? E::HitParticles : E::BreakParticles;
                fx.interaction(event);
            }
            // 생성 대기열만 비우는 첫 틱에 위치와 속도를 읽는다.
            pe.tick();
            pe.visit([&](const ParticleEngine::Snapshot& p){ test.particles.push_back({fullId(p.type),p.pos,p.vel}); });
        } else if (kind=='W') {
            int t=0, floorState=0, cover=0;
            in >> t >> floorState >> cover;
            ok = t==index+1;
            if (!index) {
                g.world.setBlock(at,0);
                g.world.setBlock({4,0,5},0);
                me.pos = me.old = {0.5,1,0.5};
                me.random.setSeed(8683);
            }
            g.world.setBlock({2*t,0,0},floorState);
            g.world.setBlock({2*t,1,0},cover);
            physics.position = {2*t+0.5,1,0.5};
            physics.velocity = {2,0,0};
            physics.inWater = t>=36;
            physics.onGround = !physics.inWater;
#if MC >= 260400
            physics.waterTop = 1 + 8 / 9.f;
#endif
            me.age = t;
            fx.playerTick(physics);
            me.old = me.pos;
            me.pos = {2*t+0.5,1,0.5};
            me.motion = {2,0,0};
            me.onGround = physics.onGround;
            me.inWater = physics.inWater;
        } else if (kind=='R') {
            int t = 0;
            in >> t >> g.weather.rain;
            ok = t==index+1;
            if (!index) {
                for (int i=1; i<=39; ++i) g.world.setBlock({i*2,0,0},0),g.world.setBlock({i*2,1,0},0);
                const int magma = g.blocks.defaultState("minecraft:magma_block"), stone = g.blocks.defaultState("minecraft:stone");
                for (int x=0; x<16; ++x) for (int z=0; z<16; ++z) g.world.setBlock({x,0,z},(x+z)%3 ? stone : magma);
                pe.camera = {8.5,2.5,8.5};
            }
            pe.weatherTick(t,g.weather.rain,6);
        } else if (kind=='Y') {
            int t=0, next=0;
            in >> t >> next;
            if (!index) {
                me.old=me.pos={2.125,3,5.625};
                pe.levelRandom().setSeed(17371);
            }
            Writer event;
            event.u8(t==0 ? 6 : t==1 ? 9 : 10).f32(t==3 ? 1.f : 0.f);
            ok=t==index && fx.handle(net::GAME_EVENT,Reader(event.data)) && pe.levelRandom().nextInt()==next;
        } else {
            int t = 0;
            in >> t;
            const bool water = kind=='U';
            ok = t==index;
            if (!index) {
                ambience = std::make_unique<Ambience>(g,sound,water ? 1807 : 1793341);
                ambience->loading = true;
                ambience->onSound = fx.onSound;
                me.inWater = false;
                g.weather = {};
            }
            me.pos = me.old = {2.25,water || t<50 || (t>=70 && t<130) ? 32.5 : 64.75,3.125};
            if (water) ambience->underwater((t>=4 && t<60) || (t>=88 && t<1110));
            ambience->tick();
            auto check = [&](float value) {
                float expected = 0;
                in >> expected;
                if (value!=expected && ok && test.totals[kind].bad<3)
                    std::printf("tick %d got %.9g expected %.9g\n",t,value,expected);
                ok &= value==expected;
            };
            if (water) check(ambience->loopVolume("minecraft:ambient.underwater.loop"));
            else {
                check(ambience->moodiness());
                check(ambience->loopVolume("minecraft:ambient.basalt_deltas.loop"));
                check(ambience->loopVolume("minecraft:ambient.crimson_forest.loop"));
            }
        }
        test.check(in,kind,row,ok);
    }
    pe.cb.intercept = {};
    return test.report() && tagCount==4 && moving;
}
}

namespace {
bool verifyTicks(Game& g, ParticleEngine& pe, SoundEngine& sound, const std::filesystem::path& path) {
    std::ifstream input(path.parent_path()/"ticks.tsv");
    if (!input) throw ProtocolError("ticks.tsv 열기 실패");
    g.entities.clear();
    auto& player=g.entities.add(g.playerId,g.registries.id("minecraft:entity_type","player"));
    player.old=player.pos={8.5,2,8.5};
    auto& mite=g.entities.add(888,g.registries.id("minecraft:entity_type","endermite"));
    mite.pos=mite.old={6.375,3,6.75};
    g.weather={};
    // 자바의 빈 월드와 맞춘다. 앞 검사의 현무암 삼각주가 반경 32의 위쪽 두 칸에 걸친다.
    loadTestChunks(g,false);
    for (int x=0;x<16;++x) for (int z=0;z<16;++z)
        g.world.setBlock({x,1,z},g.blocks.defaultState("minecraft:torch"));
    Compare test;
    test.required={{'J',80},{'N',25},{'S',8}};
    Effects effects(g,pe,sound,nullptr,"data",5173);
    effects.ambience().loading=true;
    effects.onSound=[&](const SoundRequest& r){test.sounds.push_back(r);};
    pe.cb.intercept=[&](const Particle& p,Double3 pos,Double3 v) {
        test.particles.push_back({p.type,pos,v});
        return true;
    };
    pe.levelRandom().setSeed(3717);
    // 연결한 뒤에 들어온 모닥불도 이 틱부터 입자를 내야 한다.
    Writer w;
    w.i64(World::packed({6,1,7})).varint(g.blocks.defaultState("minecraft:campfire"));
    g.handle(State::Play,{packets::play_in::BLOCK_UPDATE,w.data});
    effects.handle(packets::play_in::BLOCK_UPDATE,Reader(w.data));
    BlockPhysics blocks;
    PlayerPhysics physics(blocks);
    int tick=0;
    for (std::string line;std::getline(input,line);++tick) {
        std::istringstream row(line);
        int time,next;
        char kind;
        if (!(row>>kind>>time>>next) || time!=tick || kind!=(tick<80 ? 'J' : tick<105 ? 'N' : 'S'))
            throw ProtocolError("ticks.tsv 형식 오류");
        if (kind=='N') {
            int state=-1;
            if (!(row>>state) || !g.world.setBlock({4,1,5},state)) throw ProtocolError("음표 블록 상태 오류");
            Writer note;
            note.i64(World::packed({4,1,5})).u8(0).u8(0).varint(g.blocks[state].block);
            effects.handle(packets::play_in::BLOCK_EVENT,Reader(note.data));
            test.check(row,kind,tick,pe.levelRandom().nextInt()==next);
            continue;
        }
        if (kind=='S') {
            // 입자 위치와 속도에는 이동하기 전의 값이 들어가야 한다.
            if (tick==105) {
                g.world.setBlock({4,1,5},g.blocks.defaultState("minecraft:stone"));
                player.pos=player.old={4.25,2,5.625};
                physics.position={4.25,2,5.625};
                physics.sprinting=physics.onGround=true;
                player.random.setSeed(10891);
                effects.playerTick(physics);
            }
            player.motion={.03125*(tick-105),0,-.125};
            physics.position.x+=.0625;
            effects.playerTick(physics);
            player.pos[0]=physics.position.x;
            test.check(row,kind,tick,player.random.nextInt()==next);
            continue;
        }
        mite.age=player.age=tick+1;
        g.clocks.gameTime=tick+1;
        mite.random.setSeed(8099+tick);
        effects.tick();
        test.check(row,kind,tick,pe.levelRandom().nextInt()==next);
    }
    pe.cb.intercept={};
    return test.report();
}
}

void verifyLevel(Game& g, ParticleEngine& pe, SoundEngine& sound) {
    namespace net = packets::play_in;
    auto require=[](bool ok,const char* what) { if (!ok) throw ProtocolError(what); };
    const BlockPos p{8,5,8};
    const auto key=World::packed(p);
    require(g.spawn && g.spawn->pos==Int3{8,64,8},"초기 스폰");
    g.world.setBlock(p,g.blocks.defaultState("minecraft:jukebox"));
    g.border.centerX=g.border.centerZ=8.5;
    g.border.warningTime=10;
    g.border.handle(net::SET_BORDER_LERP_SIZE,Reader(Writer().f64(100).f64(20).varint(40).data));
    require(g.border.warning(48.5,8.5)==.5f,"움직이는 경계");
    g.handle(State::Play,{net::SET_DEFAULT_SPAWN_POSITION,Writer().utf("overworld").i64(World::packed({80,1,80})).f32(0).f32(0).data});
    require(g.spawn && g.spawn->pos==Int3{8,6,8},"경계 밖 스폰");
    g.registries.readRegistryData(Reader(Writer().utf("jukebox_song").varint(1).utf("13").boolean(false).data));
    auto& bird=g.entities.add(2001,g.registries.id("minecraft:entity_type","parrot"));
    bird.pos={9,6,9};
    Effects fx(g,pe,sound);
    int particles=0, sounds=0, records=0;
    pe.cb.intercept=[&](const Particle&,Double3,Double3) { ++particles; return true; };
    fx.onSound=[&](const SoundRequest&) { ++sounds; };
    fx.onRecord=[&](const Nbt& n) { if (n.string("translate")=="jukebox_song.minecraft.13") ++records; };
    auto event=[&](int id) { fx.handle(net::LEVEL_EVENT,Reader(Writer().i32(id).i64(key).i32(0).boolean(false).data)); };
    event(3015);
    require(!sounds && !particles,"금고가 아닌 블록에 금고 효과");
    event(1010);
    require(records==1 && bird.jukebox && *bird.jukebox==Int3{8,5,8},"주크박스 시작");
    event(1011);
    require(!bird.jukebox,"주크박스 중지");
    event(1010);
    g.world.setBlock(p,g.blocks.defaultState("minecraft:vault"));
    event(3015);
    require(particles==40,"금고 활성 입자");
    pe.cb.intercept={};
    g.entities.tick();
    require(!bird.jukebox,"주크박스 제거");
    auto& mob=g.entities.add(2002,g.registries.id("minecraft:entity_type","cow"));
    mob.data[entityField("LivingEntity.DATA_HEALTH_ID")]=0.f;
    mob.pos={32,4,4};
    auto& tnt=g.entities.add(2003,g.registries.id("minecraft:entity_type","tnt"));
    tnt.pos={-8,4,4};
    g.entities.find(g.playerId)->pos={8,4,4};
    g.entities.tick(true,1);
    require(!tnt.age && mob.age==1 && !mob.deathTime,"청크·시뮬레이션 거리");
    g.entities.tick(true,2);
    require(mob.deathTime==1,"시뮬레이션 경계");
    g.clocks.gameTime=0;
    g.destroyProgress(50,p,4);
    g.sight.timing.set(packet::TickingState{20,true});
    for (int i=0;i<421;++i) g.tick();
    require(g.cracks.count(key) && g.clocks.gameTime==0,"동결 중 균열 유지");
    g.sight.timing.set(packet::TickingState{20,false});
    g.clocks.gameTime=399;
    g.tick();
    require(g.cracks.count(key)!=0,"균열 400틱");
    g.clocks.gameTime=419;
    g.tick();
    require(!g.cracks.count(key),"균열 만료");
}

// 도끼가 블록을 바꿀 때의 소리와 입자는 바꾼 규칙의 것이고, 큰 구리 상자는 짝에도 난다 (BlockTransformer.transformBlock).
// 화염구로 초를 켤 때는 아무것도 없다 (소리는 서버가 낸다)
bool verifyTransforms(Game& g, ParticleEngine& pe, SoundEngine& sound) {
    g.registries.readRegistryData(Reader(Writer().utf("block_transformer").varint(1).utf("axe").boolean(false).data));
    g.registries.readTags(Reader(Writer().varint(1).utf("block").varint(1).utf("candles").varint(1).varint(g.registries.id("minecraft:block","candle")).data));
    Interaction play(g);
    Effects fx(g,pe,sound,&play);
    std::string heard, spark;
    double right = 0;
    fx.onSound = [&](const SoundRequest& r) { heard += r.id; };
    pe.cb.intercept = [&](const Particle& p, Double3 pos, Double3) { spark = p.type, right = std::max(right,pos[0]); return true; };
    struct Case { const char *block, *props, *item, *sound, *spark; bool pair; };
    bool good = true;
    for (const Case& c : {Case{"oak_log","axis=y","iron_axe","minecraft:item.axe.strip","",false},
                          Case{"exposed_copper","","iron_axe","minecraft:item.axe.scrape","minecraft:scrape",false},
                          Case{"waxed_copper_block","","iron_axe","minecraft:item.axe.wax_off","minecraft:wax_off",false},
                          Case{"waxed_exposed_copper_door","open=true","iron_axe","minecraft:item.axe.wax_off","minecraft:wax_off",false},
                          Case{"exposed_copper_chest","facing=north,type=left","iron_axe","minecraft:item.axe.scrape","minecraft:scrape",true},
                          Case{"candle","lit=false","fire_charge","","",false}}) {
        int state = g.blocks.types[g.registries.id("minecraft:block",c.block)].firstState;
        while (play.blockProperties(state).find(c.props) == std::string_view::npos) ++state;
        InteractionInput keys;
        keys.use = 1, keys.sneak = true, keys.submerged = false;
        HitResult& hit = keys.hit.emplace();
        hit.type = HitResult::Block, hit.pos = {4,1,5}, hit.location = {4.5,2,5.5}, hit.face = 1;
        g.world.setBlock(hit.pos,state);
        play.inventory.hand() = newItemStack(std::string("minecraft:")+c.item);
        heard.clear(), spark.clear(), right = 0;
        play.tick([](int,const Writer&) {},keys,[&](const InteractionEvent& e) { fx.interaction(e); });
        const bool ok = heard == c.sound && spark == c.spark && (right > 5.1) == c.pair;
        if (!ok) std::printf("transform %s: %s %s %g\n",c.block,heard.c_str(),spark.c_str(),right), good = false;
    }
    // 물에 들어가는 것 가운데 경험치 구슬만 첨벙거리지 않는다 (ExperienceOrb.doWaterSplashEffect)
    const auto entity = std::exchange(pe.cb.entity,{});
    LegacyRandom random{1};
    for (const char* type : {"minecraft:experience_orb","minecraft:item"}) {
        pe.cb.entity = [&](int) { ParticleEngine::Entity e; e.type = type, e.enteredWater = true; return std::optional(e); };
        spark.clear();
        pe.entityTick(1,random);
        if (spark.empty() != (type == std::string("minecraft:experience_orb"))) std::printf("splash %s: %s\n",type,spark.c_str()), good = false;
    }
    pe.cb.entity = entity;
    pe.cb.intercept = {};
    return good;
}

int main(int argc,char** argv) try {
    const auto path = std::filesystem::u8path(argc>1 ? argv[1] : "build/effects/effects.tsv");
    std::ifstream in(path);
    if (!in) throw ProtocolError("Effects 정답지를 열 수 없음");
    std::vector<std::string> script;
    for (std::string line; std::getline(in,line);) script.push_back(std::move(line));
    Game game("data",Pack::open("dev/ref/mc"));
    fixture(game,script);
    ParticleEngine particles;
    SoundEngine sound{SoundBank{Resources({})}};
    const bool ok = run(game,particles,sound,script);
    const bool use = verifyEffectUses(game,particles,sound,path);
    const bool ticks = verifyTicks(game,particles,sound,path);
    const bool changes = verifyTransforms(game,particles,sound);
    verifyLevel(game,particles,sound);
    return ok && use && ticks && changes ? 0 : 1;
} catch (const std::exception& e) {
    std::printf("verify_effects %s\n",e.what());
    return 1;
}

bool verifyEffectUses(Game& game, ParticleEngine& particles, SoundEngine& sound, const std::filesystem::path& path) {
    std::ifstream input(path.parent_path() / "use.tsv");
    if (!input) throw ProtocolError("use.tsv 열기 실패");
    Compare test;
    test.required = {{'X',52},{'C',152},{'F',10}};
    Interaction play(game);
    Effects effects(game,particles,sound,&play);
    BlockPhysics blocks;
    PlayerPhysics motion(blocks);
    motion.position = {4.375,1,4.625};
    motion.onGround = true;
    Entity* player = game.entities.find(game.playerId);
    if (!player) throw ProtocolError("사용 검사에 플레이어가 없음");
    game.food = 10;
    game.gameMode = 0;
    player->old = player->pos = {4.375,1,4.625};
    player->yRot = 37.625f;
    player->xRot = -16.875f;
    player->random.setSeed(8917);
    effects.onSound = [&](const SoundRequest& r) { test.sounds.push_back(r); };
    particles.cb.intercept = [&](const Particle& o, Double3 p, Double3 v) {
        test.particles.push_back({o.type,p,v});
        return true;
    };
    const auto ignore = [](int,const Writer&) {};
    const auto notify = [&](const InteractionEvent& e) { effects.interaction(e); };
    InteractionInput keys;
    keys.hit = HitResult{};
    keys.submerged = false;
    int ticks = 0, items = 0;
    for (std::string row; std::getline(input,row);) {
        std::istringstream in(row);
        std::string kind;
        int tick;
        if (!(in >> kind >> tick) || tick != ticks) throw ProtocolError("use.tsv 틱 순서 오류");
        if (kind == "end") {
            int next;
            std::string trailing;
            if (!(in >> next) || (in >> trailing) || input.peek() != EOF || items != 5 || play.useRemaining())
                throw ProtocolError("use.tsv 끝 누락 또는 중복");
            particles.cb.intercept = {};
            if (player->random.nextInt() != next) throw ProtocolError("소비 후 난수 불일치");
            return test.report();
        }
        if (kind == "B") {
            InteractionEvent event{};
            event.kind = InteractionEvent::UseSound;
            if (!(in >> event.state)) throw ProtocolError("use.tsv 블록 형식 오류");
            event.pos = {4,1,5};
            event.face = 1;
            particles.levelRandom().setSeed(338+tick*19);
            effects.interaction(event);
            test.check(in,'X',tick,true);
        } else if (kind == "C") {
            std::string item;
            int remain;
            if (!(in >> item >> remain)) throw ProtocolError("use.tsv 소비 형식 오류");
            if (item != play.inventory.hand().item) {
                keys.useHeld = false;
                play.tick(ignore,keys,notify);
                play.inventory.hand() = newItemStack(item);
                keys.use = 1;
                ++items;
            }
            keys.useHeld = true;
            play.tick(ignore,keys,notify);
            keys.use = 0;
            effects.playerTick(motion);
            test.check(in,'C',tick,play.useRemaining() == remain-1);
        } else if (kind == "F") {
            Packet event{packets::play_in::ENTITY_EVENT,Writer().i32(player->id).u8(9).data};
            play.handle(event);
            game.handle(State::Play,event);
            effects.handle(event.id,Reader(event.body));
            test.check(in,'F',tick,!play.usingItem());
        } else throw ProtocolError("use.tsv 종류 오류");
        ++ticks;
    }
    throw ProtocolError("use.tsv 잘림");
}
