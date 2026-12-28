// dev/tools/oracle.sh Interaction build/interaction
#include "../interaction.h"
#include "../gen/packet_ids.h"

#include <fstream>
#include <iostream>
#include <sstream>
#include <iomanip>

namespace mc { int verifyInteractionMenus(const std::filesystem::path& script, const Registries& reg); }

namespace {
using namespace mc;

void fixture(Game& game) {
    // 빈 구역도 실제 청크 수신 경로로 만든다.
    Writer dim, biome, login, chunk;
    dim.utf("dimension_type").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Int).u16(5).raw("min_y",5).i32(0).u8(Nbt::Int).u16(6).raw("height",6).i32(16).u8(0);
    biome.utf("worldgen/biome").varint(1).utf("plains").boolean(true).u8(Nbt::Compound).u8(0);
    game.registries.readRegistryData(Reader(dim.data));
    game.registries.readRegistryData(Reader(biome.data));
    login.i32(1).boolean(false).varint(0).varint(1).varint(2).varint(2).u8(0).u8(0).u8(0).varint(0).utf("overworld").i64(0);
    game.world.handle(packets::play_in::LOGIN, Reader(login.data));
    chunk.i32(0).i32(0).varint(0).varint(8).i64(0);
    for (int i=0;i<7;i++) chunk.varint(0);
    game.world.handle(packets::play_in::LEVEL_CHUNK_WITH_LIGHT, Reader(chunk.data));
    game.playerId = game.entities.playerId = 1;
    auto& me = game.entities.add(1,game.registries.id("minecraft:entity_type","player"));
    me.old = me.pos = {8.5,4,5.5};
    me.onGround = true;
    if (!game.world.loaded(0,0)) throw std::runtime_error("청크 생성 실패");
}

struct Count {
    std::string name;
    int n = 0, bad = 0;
    void compare(bool ok, int line, const std::string& detail = {}) {
        n++;
        if (!ok && !bad++) std::cerr << name << " first diff, line " << line << " " << detail << '\n';
    }
    bool report() const {
        std::cout << name << ' ' << n-bad << '/' << n << '\n';
        return bad==0 && n>0;
    }
};

Double3 vec(std::istream& s) {
    Double3 v{};
    s >> v[0] >> v[1] >> v[2];
    return v;
}

void checkHit(std::istream& s, const HitResult& h, Count& count, int line) {
    int type = 0;
    s >> type;
    auto v = vec(s);
    std::int64_t pos = 0;
    int entity = -1, face = 0;
    bool inside = false, border = false;
    if (type==HitResult::Entity) s >> entity;
    else s >> pos >> face >> inside >> border;
    bool ok = h.type==type && !std::memcmp(v.data(),h.location.data(),sizeof(double)*3)
        && (type==HitResult::Entity ? entity==h.entity : pos==World::packed(h.pos) && face==h.face && inside==h.inside && border==h.worldBorder);
    if (ok) count.compare(true,line);
    else {
        std::ostringstream msg;
        msg << std::setprecision(17) << "expected " << type << ' ' << v[0] << ' ' << v[1] << ' ' << v[2] << ' ' << pos << ' ' << face << ' ' << entity
            << " got " << h.type << ' ' << h.location[0] << ' ' << h.location[1] << ' ' << h.location[2] << ' ' << World::packed(h.pos) << ' ' << h.face << ' ' << h.entity;
        count.compare(false,line,msg.str());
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

std::string hex(int id, const Writer& body) {
    Writer w;
    w.varint(id);
    w.data.insert(w.data.end(),body.data.begin(),body.data.end());
    static constexpr char digits[]="0123456789abcdef";
    std::string out;
    for (auto b:w.data) { out+=digits[b>>4]; out+=digits[b&15]; }
    return out;
}

struct Ticks {
    Game& g;
    Interaction initial;
    std::optional<Interaction> current;
    Count hits{"tick targets"}, packets{"outgoing sequences"}, blocks{"block snapshots"}, destroy{"destroy progress"},
        use{"item use and hands"}, timers{"delay and sequence"}, ack{"acknowledgements"};
    int total=0, sent=0, flags=0, declared=-1;
    explicit Ticks(Game& game) : g(game), initial(game) {}
    using Snapshot = std::map<std::int64_t,int>;
    Snapshot snapshot() const {
        Snapshot result;
        for (int y=0;y<16;y++) for (int z=0;z<16;z++) for (int x=0;x<16;x++)
            if (int id=g.world.block(x,y,z)) result.emplace(World::packed({x,y,z}),id);
        return result;
    }
    void scene(std::istream& s) {
        for (auto& pair:snapshot()) g.world.setBlock(World::unpacked(pair.first),0);
        Writer remove;
        remove.varint(1).varint(2);
        g.entities.handle(packets::play_in::REMOVE_ENTITIES,Reader(remove.data));
        current.emplace(initial);
        auto& inv=current->inventory;
        auto& me=*g.entities.find(1);
        std::string item,off;
        int count;
        s >> g.gameMode >> item >> count >> off >> flags;
        me.attributes.clear();
        me.old=me.pos={8.5,4,5.5};
        me.onGround=!(flags&2);
        g.food=flags&16?8:20;
        g.effects.clear();
        if (flags&4) {
            g.effects["minecraft:haste"]=2;
            g.effects["minecraft:mining_fatigue"]=1;
            me.attributes["minecraft:mining_efficiency"]=6;
            me.attributes["minecraft:block_break_speed"]=1.75;
            me.attributes["minecraft:submerged_mining_speed"]=.6;
        }
        if (count) inv.hand()=newItemStack(item,count);
        if (off!="minecraft:air") inv.hand(1)=newItemStack(off);
        inv.item(1)=newItemStack("minecraft:stone",4);
        if (flags&8) {
            auto rule=parseSnbt("{blocks:\"minecraft:stone\"}");
            inv.hand().components["minecraft:can_break"]=rule;
            inv.hand().components["minecraft:can_place_on"]=rule;
        }
    }
    void server(std::istream& s, int line) {
        int seq, state, before, after;
        std::int64_t packed;
        s >> seq >> packed >> state >> before >> after;
        auto p=World::unpacked(packed);
        if (state>=0) {
            Packet update{packets::play_in::BLOCK_UPDATE,Writer().i64(packed).varint(state).data};
            if (!current->handle(update)) g.handle(State::Play,update);
        }
        bool kept=before==g.world.block(p.x,p.y,p.z);
        current->handle({packets::play_in::BLOCK_CHANGED_ACK,Writer().varint(seq).data});
        ack.compare(kept && g.world.block(p.x,p.y,p.z)==after,line);
    }
    void step(std::istream& s, int line) {
        auto& me=*g.entities.find(1);
        auto& a=current.value();
        InteractionInput k;
        int mask;
        s >> mask >> k.selected >> me.yRot >> me.xRot;
        me.headYRot=me.yRot;
        k.attack=mask&1; k.attackHeld=(mask&2)!=0;
        k.use=(mask>>2)&1; k.useHeld=(mask&8)!=0;
        k.pick=(mask>>4)&1; k.drop=(mask>>5)&1; k.swap=(mask>>6)&1;
        k.sneak=(mask&128)!=0; k.control=(mask&256)!=0; k.submerged=bool(flags&1);
        checkHit(s,a.target(),hits,line);
        std::vector<std::string> out;
        a.tick([&](int id,const Writer& body){ out.push_back(hex(id,body)); },k);
        int seq, bits, breaking, stage, delay, miss, hand, remaining, mainCount, offCount;
        s >> seq >> bits >> breaking >> stage >> delay >> miss >> hand >> remaining >> mainCount >> offCount;
        auto diff=[](int expected,int got){ return std::to_string(expected)+" vs "+std::to_string(got)+" "; };
        timers.compare(a.sequence()==seq && a.rightClickDelay()==delay && a.missTime()==miss,line,
            diff(seq,a.sequence())+diff(delay,a.rightClickDelay())+diff(miss,a.missTime()));
        int actual;
        float progress=a.destroyProgress();
        std::memcpy(&actual,&progress,4);
        destroy.compare(actual==bits && a.destroying()==bool(breaking) && a.destroyStage()==stage,line,
            diff(bits,actual)+diff(breaking,a.destroying())+diff(stage,a.destroyStage()));
        auto& inv=a.inventory;
        std::string mainId,offId;
        int speed, gotSpeed;
        bool slow;
        s >> mainId >> offId >> speed >> slow;
        auto factor=a.speedMultiplier();
        std::memcpy(&gotSpeed,&factor,4);
        auto id=[](const ItemStack& stack){ return stack.empty()?"minecraft:air":stack.item; };
        use.compare(a.usedHand()==hand && a.useRemaining()==remaining && mainCount==inv.hand().count && offCount==inv.hand(1).count
            && id(inv.hand())==mainId && id(inv.hand(1))==offId && speed==gotSpeed && slow!=a.canSprint(), line,
            diff(hand,a.usedHand())+diff(remaining,a.useRemaining())+diff(mainCount,inv.hand().count)+diff(offCount,inv.hand(1).count)
            +mainId+"/"+offId+" vs "+id(inv.hand())+"/"+id(inv.hand(1))+" "+diff(speed,gotSpeed)+diff(slow,!a.canSprint()));
        int n;
        Snapshot expected;
        s >> n;
        for (int i=0;i<n;i++) {
            std::int64_t pos;
            int state;
            s >> pos >> state;
            expected.emplace(pos,state);
        }
        auto world=snapshot();
        std::string mismatch;
        if (world!=expected) {
            for (auto [p,v]:expected) if (!world.count(p) || world.at(p)!=v) mismatch+=" expected "+std::to_string(p)+"="+std::to_string(v);
            for (auto [p,v]:world) if (!expected.count(p) || expected.at(p)!=v) mismatch+=" got "+std::to_string(p)+"="+std::to_string(v);
        }
        blocks.compare(world==expected,line,mismatch);
        s >> n;
        total+=n;
        sent+=int(out.size());
        std::vector<std::string> wire;
        for (int i=0;i<n;i++) { std::string bytes; s >> bytes; wire.push_back(bytes); }
        mismatch.clear();
        if (out!=wire) {
            for (auto& v:wire) mismatch+=" expected "+v;
            for (auto& v:out) mismatch+=" got "+v;
        }
        packets.compare(out==wire,line,mismatch);
    }
    bool report() const {
        if (declared!=hits.n || declared<=0) throw ProtocolError("틱 정답지 잘림");
        bool ok=true;
        for (auto p:{&hits,&packets,&blocks,&destroy,&use,&timers,&ack}) if (!p->report()) ok=false;
        std::cout << "outgoing packets, expected " << total << ", sent " << sent << '\n';
        return ok;
    }
};

bool localActions(Ticks& ticks) {
    Count checks{"local actions"};
    std::istringstream start("1 minecraft:bow 1 minecraft:air 0");
    ticks.scene(start);
    auto& g=ticks.g;
    auto& a=*ticks.current;
    auto& me=*g.entities.find(g.playerId);
    auto& held=a.inventory.hand();
    auto send=[](int,const Writer&) {};
    InteractionInput key{};
    key.hit=HitResult{};
    held.components["minecraft:use_cooldown"]=parseSnbt("{seconds:1.0f}");
    for (int draw:{2,3}) {
        key.useHeld=true;
        for (int i=0;i<draw;++i) { key.use=int(i==0); a.tick(send,key); }
        checks.compare(a.usingItem(),__LINE__);
        key.useHeld=false;
        a.tick(send,key);
        checks.compare(!a.usingItem() && a.inventory.cooling(held)==(draw==3),__LINE__);
    }
    held=newItemStack("minecraft:trident");
    held.components["minecraft:damage"]=parseSnbt("249");
    held.components["minecraft:max_damage"]=parseSnbt("250");
    checks.compare(held.nextDamageWillBreak(),__LINE__);
    held.components["minecraft:unbreakable"]=parseSnbt("{}");
    checks.compare(!held.nextDamageWillBreak(),__LINE__);

    me.oldYRot=me.yRot=me.oldXRot=me.xRot=0;
    const BlockPos p{8,5,8};
    g.world.setBlock(p,g.blocks.defaultState("minecraft:stone"));
    held=newItemStack("minecraft:brush");
    key.hit=a.target(), key.use=1, key.useHeld=true;
    a.tick(send,key);
    checks.compare(a.usingItem() && a.brushed().type==HitResult::Block,__LINE__);
    g.world.setBlock(p,0);
    key.use=0;
    a.tick(send,key);
    checks.compare(!a.usingItem() && a.speedMultiplier()==1,__LINE__);

    g.world.setBlock(p,g.blocks.defaultState("minecraft:command_block"));
    held={};
    key.hit=a.target(), key.use=1, key.useHeld=false;
    for (bool allowed:{false,true}) {
        bool opened=false;
        key.gameMaster=allowed;
        a.tick(send,key,[&](const InteractionEvent& e) { opened|=e.kind==InteractionEvent::EditBlock; });
        checks.compare(opened==allowed,__LINE__);
    }
    auto& boat=g.entities.add(3,g.registries.id("minecraft:entity_type","oak_boat"));
    me.vehicle=boat.id, boat.passengers={me.id}, boat.ridingKeys=1;
    key.busy=a.rowing(me), key.attack=1;
    const int sequence=a.sequence();
    a.tick(send,key);
    checks.compare(a.handsBusy() && a.sequence()==sequence,__LINE__);
    boat.ridingKeys=16;
    checks.compare(!a.rowing(me),__LINE__);
    key={}, key.hit=HitResult{}, key.attack=1;
    a.tick(send,key);
    checks.compare(a.attackTicks()==1 && a.swapTicks()==1,__LINE__);
    me.swingTicks=-1;
    const int haste=g.registries.id("minecraft:mob_effect","haste");
    g.handle(State::Play,{packets::play_in::UPDATE_MOB_EFFECT,Writer().varint(me.id).varint(haste).varint(1).varint(100).u8(0).data});
    g.handle(State::Play,{packets::play_in::SWING_ANIMATION,Writer().varint(me.id).varint(1).varint(1).varint(6).data});
    checks.compare(me.swing.offhand && me.swing.duration==4,__LINE__);
    return checks.report();
}

bool worldActions() {
    Game g("data",nullptr);
    fixture(g);
    Count checks{"world actions"};
    Interaction play(g);
    auto& me=*g.entities.find(g.playerId);
    const BlockPos p{8,5,8}, fence{9,5,8};
    const int ore=g.blocks.defaultState("minecraft:redstone_ore");
    g.world.setBlock(p,ore);
    InteractionInput key{};
    key.attack=1;
    key.attackHeld=true;
    key.submerged=false;
    auto send=[](int,const Writer&) {};
    bool dust=false;
    play.tick(send,key,[&](const InteractionEvent& e){ dust|=e.kind==InteractionEvent::OreDust; });
    checks.compare(dust && g.blocks[g.world.block(p.x,p.y,p.z)].lightEmission>0,__LINE__);
    const auto pos=World::packed(p);
    checks.compare(play.destroyStage()>=0 && g.cracks.count(pos) && g.cracks.at(pos)==play.destroyStage(),__LINE__);
    g.destroyProgress(42,p,6);
    play.stopDestroy(send);
    checks.compare(g.cracks.count(pos) && g.cracks.at(pos)==6,__LINE__);
    g.destroyProgress(42,p,-1);
    checks.compare(g.cracks.empty(),__LINE__);
    auto ack=[&] { play.handle({packets::play_in::BLOCK_CHANGED_ACK,Writer().varint(play.sequence()).data}); };
    ack();
    checks.compare(g.world.block(p.x,p.y,p.z)==ore,__LINE__);
    g.gameMode=1;
    g.world.setBlock(p,0);
    g.world.setBlock(fence,g.blocks.defaultState("minecraft:oak_fence"));
    const int single=g.world.block(fence.x,fence.y,fence.z);
    play.inventory.hand()=newItemStack("minecraft:stone");
    key={};
    key.use=1;
    key.sneak=true;
    key.hit=HitResult{HitResult::Block,{9,5.5,8.5},fence,4};
    play.tick(send,key);
    const int joined=g.world.block(fence.x,fence.y,fence.z);
    checks.compare(g.world.block(p.x,p.y,p.z)!=0 && g.blocks[single].collision!=g.blocks[joined].collision,__LINE__);
    key={};
    key.attack=1;
    play.tick(send,key);
    checks.compare(g.world.block(p.x,p.y,p.z)==0 && g.world.block(fence.x,fence.y,fence.z)==single,__LINE__);
    ack();
    g.world.setBlock(fence,0);
    auto& dragon=g.entities.add(100,g.registries.id("minecraft:entity_type","ender_dragon"));
    dragon.pos={8.5,5,14};
    dragon.data[entityField("EnderDragon.DATA_PHASE")]=0;
    dragon.dragon->tick(dragon);
    auto attack=[&](Double3 from,float yaw,int expected) {
        me.old=me.pos=from;
        me.yRot=me.headYRot=yaw;
        int target=-1;
        play.tick([&](int id,const Writer& w) {
            if (id==packets::play_out::ATTACK) target=Reader(w.data).varint();
        },key);
        checks.compare(target==expected,__LINE__,std::to_string(target));
    };
    attack({8.5,4,5.5},0,101);
    attack({4.5,4,13.5},-90,103);
    attack({13,6,10},0,107);
    g.entities.handle(packets::play_in::REMOVE_ENTITIES,Reader(Writer().varint(1).varint(100).data));
    checks.compare(play.target().type==HitResult::Miss,__LINE__);
    return checks.report();
}

bool replay(Game& game, const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("ticks.tsv 없음");
    auto& me = *game.entities.find(1);
    Ticks ticks(game);
    Count clipCount{"clip"}, pickCount{"pick"};
    int line = 0;
    for (std::string row;std::getline(file,row);) {
        line++;
        std::istringstream s(row);
        s.exceptions(std::ios::badbit | std::ios::failbit);
        char kind;
        s >> kind;
        if (kind=='G') tags(s,game.registries);
        else if (kind=='L') s >> me.attributes["minecraft:block_interaction_range"] >> me.attributes["minecraft:entity_interaction_range"];
        else if (kind=='D') game.registries.readRegistryData(Reader(unhex(s)));
        else if (kind=='V') {
            auto data=unhex(s);
            Reader r(data);
            int id=r.varint();
            Packet p{id,Bytes(data.end()-std::ptrdiff_t(r.remaining()),data.end())};
            if (!ticks.current->handle(p)) game.handle(State::Play,p);
        }
        else if (kind=='N') ticks.scene(s);
        else if (kind=='F') ticks.step(s,line);
        else if (kind=='A') ticks.server(s,line);
        else if (kind=='Z') s >> ticks.declared;
        else if (kind=='B') {
            std::int64_t p;
            int state;
            s >> p >> state;
            game.world.setBlock(World::unpacked(p),state);
        } else if (kind=='E') {
            auto& e = game.entities.add(2,me.type);
            s >> e.pos[0] >> e.pos[2];
            e.pos[1] = 4;
            e.old = e.pos;
            game.players[e.uuid].gameMode=0;
        } else if (kind=='R') {
            int b, f;
            s >> b >> f;
            auto from = vec(s), to = vec(s);
            checkHit(s,clip(game,from,to,RayBlock(b),RayFluid(f)),clipCount,line);
        } else if (kind=='P') {
            std::string name;
            s >> name >> me.yRot >> me.xRot;
            me.headYRot = me.yRot;
            checkHit(s,pick(game,newItemStack(name)),pickCount,line);
        } else throw std::runtime_error("정답지 오류 "+std::to_string(line));
    }
    bool ok = clipCount.report();
    ok=pickCount.report() && ok;
    ok=localActions(ticks) && ok;
    return ticks.report() && ok;
}

}  // namespace

int main(int argc, char** argv) try {
    const std::filesystem::path dir(argc>1?argv[1]:"build/interaction");
    mc::Game game("data",nullptr);
    fixture(game);
    bool ok = replay(game,dir/"ticks.tsv");
    ok = worldActions() && ok;
    if (mc::verifyInteractionMenus(dir/"menus.tsv",game.registries)!=0) ok = false;
    std::cout << "미검사 범위는 팩별 표시, 특수 아이템과 엔티티의 개별 동작, 서버 지연과 재접속입니다.\n";
    return ok?0:1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
