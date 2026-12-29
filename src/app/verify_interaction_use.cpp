// dev/tools/oracle.sh InteractionUse build/uses
#include "../interaction.h"
#include "../gen/packet_ids.h"

#include <fstream>
#include <iostream>
#include <sstream>
#include <iomanip>

#include <chrono>

namespace {
using namespace mc;

void level(Game& game,bool daylight) {
    // 빈 구역도 실제 청크 수신 경로로 만든다.
    Writer dim, biome, login, chunk;
    dim.utf("dimension_type").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Int).u16(5).raw("min_y",5).i32(0).u8(Nbt::Int).u16(6).raw("height",6).i32(16)
        .u8(Nbt::Byte).u16(12).raw("has_skylight",12).boolean(daylight).u8(0);
    biome.utf("worldgen/biome").varint(1).utf("plains").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Byte).u16(17).raw("has_precipitation",17).u8(1).u8(Nbt::Float).u16(11).raw("temperature",11).f32(.8f).u8(0);
    game.registries.readRegistryData(Reader(dim.data));
    game.registries.readRegistryData(Reader(biome.data));
    login.i32(1).boolean(false).varint(0).varint(1).varint(2).varint(2).u8(0).u8(0).u8(0).varint(0).utf("overworld").i64(0);
    game.world.handle(packets::play_in::LOGIN, Reader(login.data));
    chunk.i32(0).i32(0).varint(0).varint(8).i64(0);
    for (int i=0;i<7;i++) chunk.varint(0);
    game.world.handle(packets::play_in::LEVEL_CHUNK_WITH_LIGHT, Reader(chunk.data));
    if (!game.world.loaded(0,0)) throw std::runtime_error("청크 생성 실패");
}

void fixture(Game& game) {
    level(game,false);
    game.playerId = game.entities.playerId = 1;
    auto& me = game.entities.add(1,game.registries.id("minecraft:entity_type","player"));
    me.old = me.pos = {8.5,4,5.5};
    me.onGround = true;
}

void benchmark(Game& g) {
    using Clock = std::chrono::steady_clock;
    Interaction a(g);
    auto& inv=a.inventory;
    auto send=[](int,const Writer&) {};
    inv.hand()=newItemStack("minecraft:diamond_pickaxe");
    InteractionInput input;
    input.submerged=false;
    input.hit=HitResult{};
    for (int click=0;click<=1;click++) {
        input.use=click;
        const int n=click?20000:200000;
        std::array<double,9> trials{};
        for (auto& t:trials) {
            auto start=Clock::now();
            for (int i=0;i<n;i++) a.tick(send,input);
            t=std::chrono::duration<double,std::nano>(Clock::now()-start).count()/n;
        }
        std::sort(trials.begin(),trials.end());
        std::cout << (click?"click":"idle") << " median ns/tick " << trials[4] << " min " << trials[0] << '\n';
    }
}
void tags(std::istream& s, Registries& reg) {
    std::string key;
    int n = 0;
    s >> key >> n;
    Writer w;
    w.varint(1).utf(key).varint(n);
    for (int i=0;i<n;i++) {
        int size = 0;
        s >> key >> size;
        w.utf(key).varint(size);
        while (size-- > 0) {
            int value = 0;
            s >> value;
            w.varint(value);
        }
    }
    reg.readTags(Reader(w.data));
}

Bytes unhex(std::istream& s) {
    std::string hex;
    s >> hex;
    if (hex.size()&1) throw ProtocolError("정답지 바이트 오류");
    Bytes b;
    b.reserve(hex.size()/2);
    for (std::size_t i=0;i<hex.size();i+=2)
        b.push_back(std::uint8_t(std::stoi(hex.substr(i,2),nullptr,16)));
    return b;
}


bool equalTag(const Nbt& a,const Nbt& b) {
    if (a.type!=b.type || a.integer!=b.integer || a.real!=b.real || a.text!=b.text || a.numbers!=b.numbers ||
        a.fields.size()!=b.fields.size() || a.list.size()!=b.list.size()) return false;
    for (std::size_t i=0;i<a.list.size();++i) if (!equalTag(a.list[i],b.list[i])) return false;
    for (std::size_t i=0;i<a.fields.size();++i) {
        const auto& [key,v]=a.fields[i];
        auto other=key==b.fields[i].first?&b.fields[i].second:b.find(key);
        if (!other || !equalTag(v,*other)) return false;
    }
    return true;
}

bool same(const ItemStack& a,const ItemStack& b) {
    if (a.empty() || b.empty()) return a.empty() && b.empty();
    if (a.count!=b.count || a.item!=b.item || a.components.size()!=b.components.size()) return false;
    auto it=b.components.begin();
    for (const auto& [k,v]:a.components) {
        if (it->first!=k || !equalTag(v,it->second)) return false;
        ++it;
    }
    return true;
}
} // namespace

namespace mc {
struct InteractionCheck {
    Game& g;
    Interaction a;
    Inventory& inv;
    Entity& me;
    static constexpr BlockPos at{8,5,8};
    struct TargetCase {
        int flags=0;
        std::vector<EntityValue> data;
        std::map<std::string,ItemStack> equipment;
    };
    std::array<TargetCase,6> variants{};
    std::map<int,Bytes> be;
    std::vector<std::pair<std::int64_t,int>> changes,expected;
    std::vector<std::int64_t> nudged;  // 정답지의 가짜 월드는 이웃의 모양까지 바꾸지 않는다
    std::vector<ItemStack> defaults;
    Writer packets,reference;
    int currentType=-1,seq=0,rows=0,bad=0,total=0,sent=0;
    int counts[13]{},failed[13]{},diff[7]{};
    std::ofstream log;
    explicit InteractionCheck(Game& game,const std::filesystem::path& path)
        : g(game),a(g),inv(a.inventory),me(*g.entities.find(1)),log(path/"diff.tsv",std::ios::binary) {
        a.predictions=&changes, a.nudged=&nudged;
        g.myUuid[15]=42;
        me.uuid=g.myUuid;
        std::ifstream in(path/"context.tsv");
        if (!in) throw ProtocolError("context.tsv 없음");
        for (std::string line;std::getline(in,line);) {
            std::istringstream s(line);
            s.exceptions(std::ios::failbit|std::ios::badbit);
            char op;
            s>>op;
            if (op=='G') tags(s,g.registries);
            else if (op=='D') g.registries.readRegistryData(Reader(unhex(s)));
            else if (op=='V') {
                auto b=unhex(s);
                Reader r(b);
                if (r.varint()!=packets::play_in::UPDATE_RECIPES) throw ProtocolError("조합법 패킷 오류");
                a.handle({packets::play_in::UPDATE_RECIPES,Bytes(b.end()-std::ptrdiff_t(r.remaining()),b.end())});
            } else throw ProtocolError("사용 조건 오류");
        }
        defaults.resize(g.registries.size("minecraft:item"));
        for (int id=1;id<int(defaults.size());id++) defaults[id]=newItemStack(g.registries.name("minecraft:item",id));
    }
    void targets(Reader& input) {
        currentType=input.u16();
        for (auto& t:variants) {
            int size=input.varint();
            Reader r(input.take(size),size);
            t.flags=r.u8();
            t.data=newEntityData(currentType,g.registries);
            auto md=packet::SetEntityData::read(r,g.registries);
            applyEntityData(t.data,currentType,std::move(md.values));
            t.equipment.clear();
            if (r.remaining()) {
                auto eq=packet::SetEquipment::read(r,g.registries);
                for (auto& slot:eq.slots) t.equipment.emplace(slot.slot,std::move(slot.item));
            }
            if (r.remaining()) throw ProtocolError("잘못된 엔티티");
        }
        g.entities.add(2,currentType);
    }
    void loadEntity(Reader& r) {
        const int key=r.varint();
        const auto n=r.remaining();
        auto first=r.take(0);
        r.varint();
        Nbt::read(r);
        Writer data;
        data.i64(World::packed(at)).raw(first,n-r.remaining());
        be[key]=std::move(data.data);
    }
    void clearTarget() {
        if (g.entities.find(2)) {
            Writer w;
            w.varint(1).varint(2);
            g.entities.handle(packets::play_in::REMOVE_ENTITIES,Reader(w.data));
        }
    }
    void step(Reader& r,int group) {
        auto& world=g.world;
        int s=r.u16(),id=r.u16(),off=r.u16(),flags=r.u8(),near=r.u8(),face=r.u8();
        int x=r.u8(),y=r.u8(),z=r.u8(),v=r.u8();
        InteractionInput keys;
        keys.use=1;
        keys.submerged=false;
        keys.sneak=(flags&4)!=0;
        g.gameMode=flags&3;
        g.food=(flags&8)?8:20;
        if (group==12 && !counts[12]) level(g,true);
        if (group==10) {
            g.weather.rain=(v==1 || v==2 || v==4)?1.f:0.f;
            me.inWater=v==3;
            world.setBlock({8,6,5},v==2?g.blocks.defaultState("minecraft:stone"):0);
        }
        a.stopUsing();
        inv.cooldowns.clear();
        inv.ticksElapsed=0;
        inv.hand()=defaults.at(id);
        if ((flags&16) && id) inv.hand().count=3;
        inv.hand(1)=defaults.at(off);
        if (flags&64) inv.hand()=readItemStack(r,g.registries);
        a.peaceful=(flags&128)!=0;
        if (flags&32) inv.cooldown(inv.hand(),12);
        a.pending.clear();
        const bool follow=group==11 && near>0;
        if (!follow) {
            a.useStew.clear(); a.cartFuel.clear(); a.useLeashes.clear(); a.growth.clear(); a.weaknessUntil.clear();
        }
        a.seedPlacement(rows);
        a.seq=seq;
        const bool entity=group==3 || group==8 || group==11, ray=group==4 || group==9;
        me.xRot=group==4?35.f:group==9?30.f:0.f;
        HitResult hit;
        BlockPos adjacent=at;
        adjacent.x+=kSteps[face][0]; adjacent.y+=kSteps[face][1]; adjacent.z+=kSteps[face][2];
        if (entity) {
            auto& e=*g.entities.find(2);
            auto& t=variants.at(v);
            if (!follow) {
                e.removed=false;
                e.spawnData=3;
                e.onGround=(t.flags&2)!=0;
                e.data=t.data;
                e.equipment=t.equipment;
                e.old=e.pos={8.5,4,7.5};
                if (t.flags&1) a.useLeashes[2]=1;
            }
            hit.type=HitResult::Entity;
            hit.entity=2;
            hit.location={8.5,4+z/128.,7.5};
        } else {
            clearTarget();
            if (world.block(at.x,at.y,at.z)!=s) world.setBlock(at,s);
            if (near==1 || near==2) world.setBlock(adjacent,g.blocks.defaultState(near==1?"minecraft:stone":"minecraft:water"));
            if (near==3) {
                auto& e=g.entities.add(2,me.type);
                e.old=e.pos={adjacent.x+.5,double(adjacent.y),adjacent.z+.5};
                g.players[e.uuid].gameMode=0;
            }
            if (near==4) world.setBlock({8,4,8},g.blocks.defaultState("minecraft:stone"));
            if (ray) world.setBlock({8,3,8},s);
            else {
                if (auto it=be.find(s*4+v);it!=be.end()) world.handle(packets::play_in::BLOCK_ENTITY_DATA,Reader(it->second));
                hit.type=HitResult::Block;
                hit.pos=at;
                hit.location={8+x/128.,5+y/128.,8+z/128.};
                hit.face=face;
            }
        }
        keys.hit=hit;
        int swing=0;
        packets.data.clear();
        changes.clear(), nudged.clear();
        a.tick([&](int pid,const Writer& w) {
            ++sent;
            Writer tmp;
            tmp.varint(pid);
            packets.u16(int(tmp.data.size()+w.data.size())).varint(pid).raw(w.data.data(),w.data.size());
        },keys,[&](const InteractionEvent& e){ if(e.kind==InteractionEvent::Swing) swing=e.hand+1; });
        const int actions=r.u16(), arm=r.u8(), hand=r.u8(), duration=r.varint();
        std::uint64_t seen=0;
        int mismatch=-1;
        std::string detail;
        for(int slot=r.u8();slot!=255;slot=r.u8()) {
            // 변경이 없을 때는 기본 구성요소를 복사하지 않고 그대로 대조한다.
            Reader peek=r;
            int count=peek.varint(),type=peek.varint();
            bool plain=count>0 && !peek.varint() && !peek.varint();
            ItemStack patched;
            if (plain) { r=peek; defaults.at(type).count=count; }
            else patched=readItemStack(r,g.registries);
            const auto& stack=plain?defaults.at(type):patched;
            auto& actual=inv.item(slot);
            if (!same(stack,actual)) {
                mismatch=slot;
                detail=stack.item+"*"+std::to_string(stack.count)+" vs "+actual.item+"*"+std::to_string(actual.count);
                for (const auto& [k,val]:stack.components) if (!actual.component(k) || !equalTag(val,*actual.component(k))) {
                    detail+=" "+k+"="+snbt(val);
                    if (auto b=actual.component(k)) detail+=" vs "+snbt(*b);
                    break;
                }
            }
            seen|=1ull<<slot;
            if (plain) defaults.at(type).count=1;
        }
        for(int i=0;i<43;i++) if(!inv.item(i).empty()) {
            if (!(seen&(1ull<<i))) {
                mismatch=i;
                detail="extra "+inv.item(i).item;
            }
            if (i!=0 && i!=40) inv.item(i)={};
        }
        int timers=r.u8();
        bool cooldown=int(inv.cooldowns.size())==timers;
        for(int i=0;i<timers;i++) {
            auto name=r.utf();
            int end=r.varint();
            auto it=inv.cooldowns.find(name);
            if (it==inv.cooldowns.end() || it->second.duration!=end || it->second.end!=end) cooldown=false;
        }
        expected.clear();
        for(int n=r.u8();n>0;n--) {
            auto p=r.i64();
            expected.emplace_back(p,r.u16());
        }
        reference.data.clear();
        for(int n=r.u8();n>0;n--) {
            ++total;
            int len=r.u16();
            auto start=r.take(len);
            Reader packet(start,len);
            int pid=packet.varint();
            if (pid==packets::play_out::USE_ITEM_ON || pid==packets::play_out::USE_ITEM) ++seq;
            reference.u16(len).raw(start,len);
        }
        // 벽에 붙는 엔티티의 자리는 정답지에서 방향 없이 만든 가짜다. 누른 자리는 쌍둥이 시험(액자, 그림)이 진짜 바닐라와 견준다
        if (entity && packets.data!=reference.data) {
            const std::string& kind=entityType(currentType).name;
            if (kind.find("item_frame")!=kind.npos || kind=="minecraft:painting") reference.data=packets.data;
        }
        bool errors[]={a.useTrace!=actions,swing!=arm,mismatch!=-1,changes!=expected,
            a.usedHand()+1!=hand || (hand && a.useDuration()!=duration),!cooldown,packets.data!=reference.data};
        if (std::any_of(std::begin(errors),std::end(errors),[](bool b){return b;})) {
            for(int i=0;i<7;i++) diff[i]+=errors[i];
            ++failed[group]; ++bad;
            log<<rows<<'\t'<<group<<'\t'<<(entity?entityType(currentType).name:g.blocks.type(s).name)<<'\t'
               <<g.registries.name("minecraft:item",id)<<'\t'<<g.registries.name("minecraft:item",off)<<'\t'
               <<s<<'\t'<<flags<<'\t'<<near<<'\t'<<face<<'\t'<<v<<'\t'<<x<<','<<y<<','<<z<<'\t';
            for(bool err:errors) log<<int(err);
            log<<'\t'<<actions<<'/'<<a.useTrace<<'\t'<<hand<<','<<duration<<'/'<<a.usedHand()+1<<','<<a.useDuration()<<'\t';
            for(auto [p,b]:expected) log<<p<<'='<<b<<',';
            log<<'/';
            for(auto [p,b]:changes) log<<p<<'='<<b<<',';
            log<<'\t'<<mismatch<<' '<<detail<<'\n';
        }
        for (auto [p,b]:changes) world.setBlock(World::unpacked(p),0);
        for (auto p:nudged) world.setBlock(World::unpacked(p),0);
        if (!entity) {
            // 전수 검사의 같은 기본 상태는 그대로 두고, 예측으로 바뀐 칸은 위에서 전부 비운다.
            if (group!=1 || id+1==int(defaults.size())) world.setBlock(at,0);
            if (near==1 || near==2) world.setBlock(adjacent,0);
            if (near==4) world.setBlock({8,4,8},0);
            if (ray) world.setBlock({8,3,8},0);
        }
        ++counts[group];
        ++rows;
        if (rows%250000==0) log.flush();
    }
    // 정답지의 가짜 월드는 이웃을 바꾸지 않는다. 짝을 짓고 푸는 것(ChestBlock, CopperChestBlock.updateShape)은 여기서 따로 본다
    void pairs() {
        const auto chest=[&](const std::string& block,const std::string& type,const char* facing="north") {
            return a.property(a.property(g.blocks.defaultState("minecraft:"+block),"facing",facing),"type",type);
        };
        const BlockPos p{4,5,4},east{5,5,4},below{4,4,4};
        const auto look=[&](BlockPos q,int old,int next) {
            g.world.setBlock(q,old);
            a.predict(p,next);
            const int s=g.world.block(q.x,q.y,q.z);
            for (auto at:{p,q}) g.world.setBlock(at,0);
            a.pending.clear();
            return s;
        };
        const auto want=[&](BlockPos q,int old,int next,int result) { if (look(q,old,next)!=result) throw ProtocolError("이웃의 모양: "+g.blocks.type(old).name); };
        want(east,chest("chest","single"),chest("chest","left"),chest("chest","right"));
        want(east,chest("chest","single","south"),chest("chest","left"),chest("chest","single","south"));
        want(east,chest("trapped_chest","single"),chest("chest","left"),chest("trapped_chest","single"));
        want(east,chest("copper_chest","single"),chest("exposed_copper_chest","left"),chest("exposed_copper_chest","right"));
        g.world.setBlock(p,chest("chest","left"));
        want(east,chest("chest","right"),0,chest("chest","single"));
#if MC >= 260400  // JukeboxBlock.updateShape
        const int box=g.blocks.defaultState("minecraft:jukebox"),list=a.property(box,"playlist_mode","true");
        want(below,box,chest("chest","single"),list);
        want(below,list,chest("chest","left"),box);
        g.world.setBlock(p,chest("chest","single"));
        want(below,list,0,box);
#endif
        changes.clear(),nudged.clear();
    }
    // 4x5x4 칸에 진짜 updateShape 들이 만든 결과와 견준다 (oracle.sh InteractionUse build/uses shapes)
    bool shapes(const std::filesystem::path& path) {
        std::ifstream f(path/"shapes.bin",std::ios::binary);
        const Bytes buf((std::istreambuf_iterator<char>(f)),{});
        if (buf.empty()) throw ProtocolError("shapes.bin 없음");
        Reader r(buf);
        const auto cell=[](int i) { return BlockPos{4+i%4,4+i/16,4+i/4%4}; };
        const auto now=[&](int i) { const auto p=cell(i); return g.world.block(p.x,p.y,p.z); };
        const auto text=[&](int s) { return g.blocks.type(s).name+"["+std::string(a.blockProperties(s))+"]"; };
        int count=0,wrong=0,moved=0;
        std::map<std::string,int> worst;
        for (;r.u8();++count) {
            std::array<int,80> want{},start{};
            for (int i=0;i<80;++i) want[i]=r.u16(),g.world.setBlock(cell(i),want[i]);
            start=want;
            const int where=r.u8(),next=r.u16();
            want[where]=next;
            for (int n=r.u8();n--;++moved) { const int i=r.u8(); want[i]=r.u16(); }
            a.predict(cell(where),next);
            a.pending.clear(),changes.clear(),nudged.clear();
            bool ok=true;
            for (int i=0;i<80;++i) if (now(i)!=want[i]) {
                ok=false;
                if (!worst[g.blocks.type(want[i]).name]++)
                    log<<"모양 "<<count<<" 칸 "<<i<<" (바꾼 칸 "<<where<<" "<<text(start[where])<<" -> "<<text(next)<<"): "
                             <<text(start[i])<<" -> "<<text(want[i])<<" 이어야 하는데 "<<text(now(i))<<'\n';
                for (int j:{i-1,i+1,i-4,i+4,i-16,i+16}) if (worst[g.blocks.type(want[i]).name]==1 && j>=0 && j<80)
                    log<<"    "<<j<<' '<<text(start[j])<<" -> "<<text(want[j])<<'\n';
            }
            wrong+=!ok;
        }
        for (int i=0;i<80;++i) g.world.setBlock(cell(i),0);
        std::cout<<"neighbour shapes "<<count-wrong<<'/'<<count<<" 바뀐 이웃 "<<moved<<'\n';
        for (const auto& [name,n]:worst) log<<name<<' '<<n<<'\n';
        log.flush();
        return !wrong && count>=100000;
    }
    int run(const std::filesystem::path& path) {
        std::ifstream f(path/"use.bin",std::ios::binary|std::ios::ate);
        if (!f) throw ProtocolError("use.bin 없음");
        Bytes buf(std::size_t(f.tellg()));
        f.seekg(0);
        if (!f.read(reinterpret_cast<char*>(buf.data()),std::streamsize(buf.size()))) throw ProtocolError("사용 입력 오류");
        Reader r(buf);
        try {
            for(int group=r.u8();group;group=r.u8()) {
                if (group==6) loadEntity(r);
                else if (group==7) targets(r);
                else if (group<=12) step(r,group);
                else throw ProtocolError("사용 행 오류");
            }
        } catch (...) { std::cerr<<"row "<<rows<<'\n'; throw; }
        if (rows!=r.i32() || r.remaining()) throw ProtocolError("정답지 잘림");
        const char* groups[]={"","block","random","entity","ray","special","","","metadata","ground","riptide","tadpole","daylight"};
        for(int i:{1,2,3,4,5,8,9,10,11,12}) std::cout<<groups[i]<<" "<<counts[i]-failed[i]<<'/'<<counts[i]<<'\n';
        const char* checks[]={"result","swing","inventory","prediction","started","cooldown","packets"};
        for(int i=0;i<7;i++) std::cout<<checks[i]<<" "<<rows-diff[i]<<'/'<<rows<<'\n';
        std::cout<<"packets expected "<<total<<" sent "<<sent<<" | total "<<rows-bad<<'/'<<rows<<'\n';
        if (counts[1]!=int(g.blocks.types.size()*defaults.size()) || counts[2]<200000 ||
            counts[3]!=int(defaults.size())*g.registries.size("minecraft:entity_type") || !counts[4] || !counts[5] ||
            counts[8]!=23*6*g.registries.size("minecraft:entity_type") || counts[9]!=4*int(defaults.size()) ||
            counts[10]!=5 || counts[11]!=6 || counts[12]!=9)
            throw ProtocolError("전체 조합 누락");
        return int(bad!=0);
    }
};
} // namespace mc

int main(int argc,char** argv) try {
    const std::filesystem::path dir(argc>1?argv[1]:"build/uses");
    mc::Game game("data",nullptr);
    fixture(game);
    benchmark(game);
    mc::InteractionCheck check(game,dir);
    check.pairs();
    const bool same=check.shapes(dir);
    return check.run(dir) || !same;
} catch (const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
