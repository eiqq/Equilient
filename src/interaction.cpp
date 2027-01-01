#include "interaction.h"
#include "addons/addon_api.h"
#include "item_enchantments.h"
#include "gen/packet_ids.h"
#include "recorded_body.h"
#include "rows.h"

#include <algorithm>
#include <cmath>
#include <climits>

namespace mc {
namespace {

bool sameStack(const ItemStack& a, const ItemStack& b) {
    if (a.empty() || b.empty()) return a.empty() && b.empty();
    if (a.item!=b.item || a.components.size()!=b.components.size()) return false;
    for (auto& [key,value] : a.components) {
        auto other = b.component(key);
        if (!other || snbt(value)!=snbt(*other)) return false;
    }
    return true;
}

bool inside(const Game& g, BlockPos p) {
    auto edge = g.border.edges(1);
    return p.x>=edge[0] && p.x<edge[1] && p.z>=edge[2] && p.z<edge[3];
}

// 상대 좌표는 Vec3.LP_STREAM_CODEC의 같은 배율을 공유한다.
void relative(Writer& w, Double3 v, Double3 base) {
    double d = 0;
    for (std::size_t i=0;i<3;i++) {
        double a = v[i]-base[i];
        v[i] = std::isnan(a) ? 0 : std::clamp(a,-17179869183.,17179869183.);
        d = std::max(d,std::abs(v[i]));
    }
    if (d<3.051944088384301E-5) { w.u8(0); return; }
    auto scale = std::uint64_t(std::ceil(d));
    auto bits = scale>3 ? (scale&3)|4 : scale;
    for (std::size_t i=0;i<3;i++)
        bits |= std::uint64_t(std::floor((v[i]/double(scale)*.5+.5)*32766+.5)) << (3+i*15);
    w.u8(int(bits&255)).u8(int(bits>>8&255)).i32(int(bits>>16));
    if (scale>3) w.varint(int(scale>>2));
}

int countOf(const ItemStack& s) { return s.empty()?0:s.count; }

}  // namespace

Interaction::Interaction(Game& game, const std::filesystem::path& path)
    : inventory(game.registries,path), g(game), blocks(g.blocks.types.size()), states(g.blocks.size()), epoch(g.epoch) {
    loadRaycast(path/"interaction_shapes.tsv");
    items.resize(g.registries.size("minecraft:item"));
    entityActions.resize(g.registries.size("minecraft:entity_type"));
    for (std::size_t i=0;i<blocks.size();i++) blocks[i].placement.fill(g.blocks.types[i].defaultState);
    Rows in(path/"interaction_rules.tsv");
    char row;
    int n=0;
    while (in >> row) {
        int id=0;
        std::string key;
        if (row=='I') {
            in >> key;
            auto& item = items.at(g.registries.id("minecraft:item",key));
            in >> item.ticks >> item.action >> item.consumed >> item.holds;
        } else {
            in >> id;
            if (row=='S') {
                auto& s = states.at(id);
                in >> s.fluid >> s.action >> s.after >> s.props;
                n++;
            } else if (row=='B') in >> blocks.at(id).master;
            else if (row=='E') {
                for (auto& result:entityActions.at(id)) in >> result;
            }
            else if (row=='P') {
                int k=0;
                in >> k;
                in >> blocks.at(id).placement.at(k);
            } else throw ProtocolError("상호작용 표 형식 오류");
        }
        if (!in) throw ProtocolError("상호작용 표가 잘림");
    }
    if (n!=g.blocks.size() || items.empty()) throw ProtocolError("상호작용 표 누락");
    initItems(path);
    initBlockUse(path);
    initFireUse();
    initPlaceUse(path);
    initEntityUse(path);
}

void Interaction::reset(bool newWorld) {
    checkedBlock.reset();
    if (breaking && !newWorld) g.destroyProgress(g.playerId,digging,-1);
    if (newWorld) {
        pending.clear();
        useLeashes.clear(); useStew.clear(); growth.clear(); weaknessUntil.clear(); cartFuel.clear();
        seq=0;
        teleport=-1;
    }
    epoch=g.epoch;
    instabuild.reset();
    immune.reset();
    delay=miss=destroyDelay=charge=swapTime=0;
    breaking=false;
    progress=0;
    digging={-1,-1,-1};
    direction=-1;
    tool={};
    lastItem.clear();
    stopUsing();
}

void Interaction::predict(BlockPos p, int state, bool immediate, int limit) {
    int old = g.world.block(p.x,p.y,p.z);
    if (!g.world.setBlock(p,state,immediate)) return;
    if (predictions && (limit==512 || limit==kAlone)) predictions->emplace_back(World::packed(p),state);
    else if (nudged) nudged->push_back(World::packed(p));
    // 같은 칸에 또 놓아도 처음 서버 상태와 플레이어 위치는 남긴다.
    pending.try_emplace(World::packed(p),Pending{seq,old,g.entities.find(g.playerId)->pos}).first->second.sequence=seq;
    // 연결 모양도 같은 응답에서 확정한다. 지지가 사라져 부서지는 일은 서버 몫이다.
    if (limit>0) nudgeNeighbours(p,old,state,immediate,limit-1);
}

void Interaction::acknowledge(int n) {
    auto* me = g.entities.find(g.playerId);
    for (auto it=pending.begin();it!=pending.end();) {
        const auto& known = it->second;
        if (known.sequence>n) { ++it; continue; }
        BlockPos p=World::unpacked(it->first);
        if (g.world.setBlock(p,known.state) && me && teleport<n && obstructed(p,known.state,true))
            me->pos=me->old=known.player;
        it=pending.erase(it);
    }
}

bool Interaction::handle(const Packet& p, bool creativeScreen) {
    namespace in = packets::play_in;
    if (p.id != in::SET_CURSOR_ITEM || !creativeScreen) inventory.handle(p,&g.entities);
    else if (inventory.onGetItem) {
        Reader cursor(p.body);
        inventory.onGetItem(readItemStack(cursor,g.registries));
    }
    entityUsePacket(p);
    Reader r(p.body);
    if (p.id==in::LOGIN || p.id==in::RESPAWN) {
        bool change = p.id==in::LOGIN || packet::Respawn::read(r,g.registries).spawn.dimension!=g.world.dimension().name;
        reset(change);
        if (change) epoch++;  // Game 이 곧 따라온다
    } else if (p.id==in::PLAYER_POSITION) teleport=seq;
    else if (p.id==in::CHANGE_DIFFICULTY) peaceful=r.u8()==0;
    else if (p.id==in::PLAYER_ABILITIES) {
        auto abilities=packet::PlayerAbilities::read(r,g.registries);
        instabuild=abilities.instabuild;
        immune=abilities.invulnerable;
    }
    else if (p.id==in::GAME_EVENT && r.u8()==packet::GameEvent::ChangeGameMode) { instabuild.reset(); immune.reset(); }
    else if (p.id==in::ENTITY_EVENT) {
        auto e=packet::EntityEvent::read(r,g.registries);
        if (usingItem() && e.id==g.playerId && e.event==9) {
            const bool creative=instabuild.value_or(g.gameMode==1);
            if (used.item==inventory.hand(usingHand).item) consume(usingHand,creative);
            stopUsing();
        }
    }
    else if (p.id==in::BLOCK_CHANGED_ACK) { acknowledge(r.varint()); return true; }
    else if (p.id==in::SET_ENTITY_DATA) {
        if (r.varint()==g.playerId) {
            for (auto& d : readEntityData(r,g.registries)) if (d.index==entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS")) {
                const int flags=std::get<int>(d.value);
                if (!(flags&1)) stopUsing();
                else if (!usingItem()) beginUse((flags>>1)&1);
            }
        }
    } else if (!pending.empty() && (p.id==in::BLOCK_UPDATE || p.id==in::SECTION_BLOCKS_UPDATE)) {
        // 먼저 반영하면 블록 엔티티와 빛까지 바뀌므로 Game::handle 대신 여기서 분배한다.
        auto update=[&](BlockPos pos,int state) {
            if (state<0 || state>=g.blocks.size()) throw ProtocolError("블록 상태 번호 오류");
            auto i=pending.find(World::packed(pos));
            if (i==pending.end()) g.world.setBlock(pos,state);
            else i->second.state=state;
        };
        if (p.id==in::BLOCK_UPDATE) {
            auto pos=World::unpacked(r.i64());
            update(pos,r.varint());
        } else {
            auto section=SectionPos::of(r.i64());
            for (int i=wire::count(r);i>0;i--) {
                auto a=wire::varlong(r);
                update({section.x*16+int(a>>8&15),section.y*16+int(a&15),section.z*16+int(a>>4&15)},int(a>>12));
            }
        }
        return true;
    }
    return false;
}

bool Interaction::sameTarget(BlockPos p) const {
    return World::packed(p)==World::packed(digging) && sameStack(inventory.hand(),tool);
}

const ItemStack& Interaction::activeItem() const {
    static const ItemStack empty;
    return g.spectator()?empty:usingItem()?used:inventory.hand();
}

HitResult Interaction::target(float partial) const { return pick(g,activeItem(),partial); }

float Interaction::speedMultiplier() const {
    if (!usingItem()) return 1;
    auto c=used.component("minecraft:use_effects");
    return c ? float(c->number("speed_multiplier",.2)) : .2f;
}

bool Interaction::canSprint() const {
    auto c=used.component("minecraft:use_effects");
    return !usingItem() || (c && c->i32("can_sprint"));
}

void Interaction::stopUsing() {
    used={};
    usingHand=-1;
    g.scoping=false;
    duration=remaining=0;
    chargeTicks=25;
}

void Interaction::beginUse(int hand) {
    if (usingItem() || inventory.hand(hand).empty()) return;
    used=inventory.hand(hand);
    usingHand=hand;
    g.scoping=used.item=="minecraft:spyglass";
    int i=itemId(used);
    duration=i>0?items[i].ticks:0;
    if (auto c=used.component("minecraft:consumable")) duration=int(float(c->number("consume_seconds",1.6))*20.f);
    else if (used.component("minecraft:blocks_attacks") || used.component("minecraft:kinetic_weapon")) duration=72000;
    remaining=duration;
    if (used.item=="minecraft:crossbow") chargeTicks=crossbowChargeDuration(g.registries,used);
}

void Interaction::afterUse(const ItemStack& before, ItemStack& held, bool creative) {
    if (auto c=before.component("minecraft:use_cooldown"))
        inventory.cooldown(before,int(float(c->number("seconds"))*20));
    auto remainder=before.component("minecraft:use_remainder");
    // 여러 개 중 하나만 썼을 때 남는 용기는 서버가 따로 준다.
    if (!creative && remainder && held.count<before.count && held.empty()) held=itemFromNbt(*remainder);
    if (held.empty()) held={};
}

void Interaction::consume(int hand, bool creative) {
    auto& stack=inventory.hand(hand);
    ItemStack before=stack;
    if (!creative && stack.component("minecraft:consumable")) --stack.count;
    afterUse(before,stack,creative);
}

struct Interaction::Tick {
    Interaction& a;
    Game& g;
    Inventory& inv;
    Entity& me;
    const InteractionInput& keys;
    const Send& send;
    const Notify& notify;
    HitResult hit;
    bool creative, submerged;
    int state(BlockPos p) const { return g.world.block(p.x,p.y,p.z); }
    void event(InteractionEvent::Kind kind, BlockPos p={}, int s=0, int hand=0, int stage=-1) const {
        if (kind==InteractionEvent::Crack) g.destroyProgress(me.id,p,stage);
        if (!notify) return;
        InteractionEvent e{};
        e.kind=kind;
        e.pos=p; e.state=s; e.hand=hand; e.stage=stage; e.face=hit.face;
        e.entity=hit.entity;
        notify(e);
    }
    InteractionEvent useEvent(int hand) const {
        InteractionEvent e{};
        e.kind=InteractionEvent::UseSound;
        e.hand=hand; e.pos=hit.pos; e.face=hit.face; e.entity=hit.entity;
        return e;
    }
    void swing(const InteractionEvent& e) const {
        me.startSwing(e.hand!=0,e.animation,e.duration);
        if (notify) notify(e);
    }
    void swing(int hand, bool attack=false, bool drop=false, bool punch=true) const;
    void action(int id, BlockPos p={}, int face=0, int seq=0) const;
    void destroy(BlockPos p);
    bool startDestroy();
    bool continueDestroy();
    void stopDestroy();
    bool startAttack(int click);
    bool permit(bool held);
    void continueAttack(bool down);
    Result useOn(int hand);
    Result use(int hand);
    Result interact(int hand, Entity& e);
    void startUse(int click);
    void run();
};

void Interaction::Tick::swing(int hand, bool attack, bool drop, bool punch) const {
    auto c=drop?nullptr:inv.hand(hand).component(attack?"minecraft:attack_animation":"minecraft:interact_animation");
    InteractionEvent e{};
    e.kind=InteractionEvent::Swing;
    e.hand=hand;
    e.animation=c?c->string("type","whack"):"whack";
    e.duration=c?c->i32("duration",6):6;
    swing(e);
    if (attack && punch) send(packets::play_out::PUNCH,{});
}

void Interaction::Tick::action(int id, BlockPos p, int face, int seq) const {
    send(packets::play_out::PLAYER_ACTION,Writer().varint(id).i64(World::packed(p)).u8(face).varint(seq));
}

void Interaction::Tick::destroy(BlockPos p) {
    int s=state(p);
    auto& f=g.blocks[s];
    if (f.is(BlockFacts::Air) || !a.adventure(inv.hand(),p,true) || (a.blocks[f.block].master && !(keys.gameMaster && creative))) return;
    auto c=inv.hand().component("minecraft:tool");
    if ((creative && c && !c->i32("can_destroy_blocks_in_creative",1)) || inv.hand().item=="minecraft:debug_stick") return;
    const auto& name=g.blocks.types[f.block].name;
    if (MC>=260400 || (name!="minecraft:fire" && name!="minecraft:soul_fire")) {  // 26.3 의 BaseFireBlock.spawnDestroyByEntityParticles 는 비어 있다. 꺼지는 소리는 서버가 보낸다
        event(InteractionEvent::BreakSound,p,s);
        event(InteractionEvent::BreakParticles,p,s);
    }
    a.predict(p,a.states[s].fluid,true);
    if (auto report=addons::Controls::broken; report && a.userMining && state(p)!=s) report(p,s);
}

bool Interaction::Tick::startDestroy() {
    auto p=hit.pos;
    if (g.spectator() || !a.adventure(inv.hand(),p,true) || !inside(g,p)) return false;
    if (creative) {
        if (a.onDestroyBlock) a.onDestroyBlock(state(p),1);
        ++a.seq;
        destroy(p);
        a.destroyDelay=5;
    } else {
        if (a.breaking && a.sameTarget(p)) return true;
        if (a.breaking) {
            action(2,a.digging,hit.face);
            g.destroyProgress(me.id,a.digging,-1);
        }
        ++a.seq;
        int s=state(p);
        if (a.onDestroyBlock) a.onDestroyBlock(s,0);
        if (a.progress==0) {
            if (const int lit=a.attackState(s); lit>=0) {
                a.oreParticles(p);
                event(InteractionEvent::OreDust,p,s);
                if (lit!=s) a.predict(p,lit);
            }
        }
        if (!g.blocks[s].is(BlockFacts::Air) && a.destroyStep(s,submerged)>=1) destroy(p);
        else {
            a.breaking=true;
            a.digging=p;
            a.direction=hit.face;
            a.tool=inv.hand();
            a.progress=0;
            event(InteractionEvent::Crack,p,s);
            event(InteractionEvent::HitSound,p,s);
            event(InteractionEvent::HitParticles,p,s);
        }
    }
    action(0,p,hit.face,a.seq);
    return true;
}

bool Interaction::Tick::continueDestroy() {
    inv.sync(send);
    if (a.destroyDelay>0) { --a.destroyDelay; return true; }
    auto p=hit.pos;
    if ((creative && inside(g,p)) || !a.sameTarget(p)) return startDestroy();
    int s=state(p);
    if (g.blocks[s].is(BlockFacts::Air)) { a.breaking=false; return false; }
    a.progress+=a.destroyStep(s,submerged);
    if (a.onDestroyBlock) a.onDestroyBlock(s,std::clamp(a.progress,0.0f,1.0f));
    if (a.progress>=1) {
        a.breaking=false;
        ++a.seq;
        destroy(p);
        action(3,p,hit.face,a.seq);
        a.direction=-1;
        a.progress=0;
        a.destroyDelay=5;
    } else if (a.direction!=hit.face) {
        a.direction=hit.face;
        action(1,p,hit.face);
    }
    event(InteractionEvent::Crack,a.digging,s,0,a.destroyStage());
    return true;
}

void Interaction::stopDestroy(const Send& send, const Notify& notify) {
    if (!breaking || g.replaying) return;  // 녹화한 사람의 손이다
    if (auto* me=g.entities.find(g.playerId))
        Tick{*this,g,inventory,*me,{},send,notify,{},false,false}.stopDestroy();
}

#if MC >= 260400
void Interaction::cancelUse(const Send& send) {
    if (!usingItem() || g.replaying) return;
    stopUsing();
    send(packets::play_out::PLAYER_ACTION,Writer().varint(7).i64(0).u8(0).varint(0));  // CANCEL_USE_ITEM
}
#endif

void Interaction::Tick::stopDestroy() {
    if (!a.breaking) return;
    if (a.onDestroyBlock) a.onDestroyBlock(state(a.digging),-1);
    action(2,a.digging);
    a.breaking=false;
    a.progress=0;
    a.charge=a.swapTime=0;
    event(InteractionEvent::Crack,a.digging,state(a.digging));
}

bool Interaction::Tick::permit(bool held) {
    if (held && hit.type==HitResult::Block && a.checkedBlock) {
        const auto p=*a.checkedBlock;
        if (p.x==hit.pos.x && p.y==hit.pos.y && p.z==hit.pos.z) return a.allowedAttack;
    }
    if (hit.type==HitResult::Block) a.checkedBlock=hit.pos;
    else a.checkedBlock.reset();
    return a.allowedAttack=addons::Controls::attack(hit,inv.hand());
}
bool Interaction::Tick::startAttack(int click) {
    if (a.miss>0 || keys.busy) return false;
    if (addons::Controls::watchHands) {
        a.userMining=keys.realAttack<0 || click<keys.realAttack;
        if (a.userMining && addons::Controls::attack && !permit(keys.attackHeld)) return false;
    }
    if (g.spectator()) {
        Writer w;
        w.varint(hit.type==HitResult::Entity?hit.entity+1:0);
        send(packets::play_out::SPECTATOR_ACTION,w);
        return true;
    }
    const auto& held=inv.hand();
    if (!held.empty() && !g.registries.features.vanilla) return false;
    auto min=held.component("minecraft:minimum_attack_charge");
    if (min && float(a.charge)/float(1./me.attribute("minecraft:attack_speed",4)*20)<float(min->number())) return false;
    if (held.component("minecraft:piercing_weapon")) {
        inv.sync(send);
        action(MC >= 260400 ? 9 : 8);  // STAB
        a.charge=0;  // 찌르기는 손을 내리지 않는다
        swing(0,true,false,false);
        event(InteractionEvent::UseSound);
        return true;
    }
    bool instant=false;
    if (hit.type==HitResult::Entity) {
        if (withinAttackReach(g,held,hit.location)) {
            inv.sync(send);
            send(packets::play_out::ATTACK, Writer().varint(hit.entity));
            a.charge=a.swapTime=0;
            if (creative) a.destroyDelay=5;
        }
    } else if (hit.type==HitResult::Block && !g.blocks[state(hit.pos)].is(BlockFacts::Air)) {
        startDestroy();
        instant=g.blocks[state(hit.pos)].is(BlockFacts::Air);
    } else {
        if (!creative) a.miss=10;
        a.charge=a.swapTime=0;
    }
    swing(0,true);
    return instant;
}

void Interaction::Tick::continueAttack(bool down) {
    if (addons::Controls::watchHands) {
        a.userMining=!keys.autoAttack;
        if (!down || hit.type!=HitResult::Block || keys.autoAttack) a.checkedBlock.reset();
        else if (addons::Controls::attack && !permit(true)) return stopDestroy();
    }
    if (!down) a.miss=0;
    if (a.miss>0 || a.usingItem() || inv.hand().component("minecraft:piercing_weapon")) return;
    if (down && hit.type==HitResult::Block) {
        if (!g.blocks[state(hit.pos)].is(BlockFacts::Air) && continueDestroy()) swing(0,true);
    } else stopDestroy();
}

Interaction::Result Interaction::Tick::useOn(int hand) {
    inv.sync(send);
    if (!inside(g,hit.pos)) return Fail;
    ++a.seq;
    auto& held=inv.hand(hand);
    auto p=hit.pos;
    auto perform=[&]() -> Result {
        if (g.spectator()) return Consume;
        auto feedback=useEvent(hand);
        if (!(keys.sneak && (!inv.hand().empty() || !inv.hand(1).empty()))) {
            if (!g.registries.features.vanilla) return Fail;
            int old=state(p);
            auto r=a.useBlock(hand,hit,keys.sneak,creative,keys.gameMaster,feedback);
            if (success(r)) {
                if (a.blocks[g.blocks[old].block].editor) event(InteractionEvent::EditBlock,p,old,hand);
                if (notify) feedback.state=old, notify(feedback);
                return r;
            }
        }
        if (held.empty() || inv.cooling(held) || !a.adventure(held,p,false)) return Pass;
        int id=a.itemId(held);
        if (id<=0) return Pass;
        bool effects=held.component("minecraft:use_cooldown") || held.component("minecraft:use_remainder");
        ItemStack before;
        if (effects) before=held;
        BlockPos placed{0,INT_MIN,0};
        auto result=a.applyItem(hand,id,hit,keys.sneak,creative,keys.gameMaster,placed,feedback);
        if (success(result)) {
            if (effects) a.afterUse(before,held,creative);
            if (placed.y!=INT_MIN) event(InteractionEvent::PlaceSound,placed,state(placed),hand);
            // 문이나 촛불에 아이템을 썼다고 그 블록을 여닫는 소리와 입자가 나지는 않는다
            else if (result==Swing && notify && (feedback.use!=Use::Default || feedback.transform)) feedback.state=state(feedback.pos), notify(feedback);
        }
        return result;
    };
    Result result=perform();
    Writer w;
    w.varint(hand).i64(World::packed(p)).varint(hit.face).f32(float(hit.location[0]-p.x))
        .f32(float(hit.location[1]-p.y)).f32(float(hit.location[2]-p.z)).boolean(hit.inside).boolean(hit.worldBorder).varint(a.seq);
    send(packets::play_out::USE_ITEM_ON,w);
    return result;
}

Interaction::Result Interaction::Tick::use(int hand) {
    if (g.spectator()) return Pass;
    inv.sync(send);
    send(packets::play_out::USE_ITEM,Writer().varint(hand).varint(++a.seq).f32(me.yRot).f32(me.xRot));
    auto& held=inv.hand(hand);
    if (inv.cooling(held)) return Pass;
    const int id=a.itemId(held);
    if (id<=0) return Pass;
    bool effects=held.component("minecraft:use_cooldown") || held.component("minecraft:use_remainder");
    ItemStack before;
    if (effects) before=held;
    auto feedback=useEvent(hand);
    auto result=a.airItem(hand,id,keys.sneak,creative,keys.gameMaster,feedback);
    if (success(result)) {
        if (effects && !a.usingItem()) a.afterUse(before,held,creative);
        if (notify && (result==Swing || a.items[id].holds || held.component("minecraft:kinetic_weapon")))
            notify(feedback);
    }
    return result;
}

Interaction::Result Interaction::Tick::interact(int hand, Entity& e) {
    inv.sync(send);
    Writer w;
    w.varint(e.id).varint(hand);
    relative(w,hit.location,interactionPosition(g,e));
    send(packets::play_out::INTERACT,w.boolean(keys.sneak));
    if (g.spectator() || (MC>=260400 && inv.cooling(inv.hand(hand)))) return Pass;  // 26.4: 식는 중인 것으로는 엔티티도 못 누른다
    auto feedback=useEvent(hand);
    auto result=a.interactEntity(hand,e,hit,keys.sneak,creative,keys.gameMaster,feedback);
    if (success(result) && feedback.use!=Use::Default && notify) notify(feedback);
    if (result==Swing && keys.gameMaster && creative && entityType(e.type).name=="minecraft:command_block_minecart")
        event(InteractionEvent::EditMinecart,{},0,hand);
    return result;
}

void Interaction::Tick::startUse(int click) {
    if (a.breaking) return;
    a.delay=4;
    if (keys.busy) return;
    a.useTrace=0;
    for (int h=0;h<2;h++) {
        auto& held=inv.hand(h);
        if (auto check=addons::Controls::use; check && (click<0 ? !keys.autoUse : keys.realUse<0 || click<keys.realUse) && !check(hit,held,h)) continue;
        if (!held.empty() && !g.registries.features.vanilla) return;
        if (int id=a.itemId(held); id>0 && !a.items[id].enabled) return;
        // 교환하면서 손이 바뀌어도 흔들기 동작은 누른 순간의 아이템에서 가져온다.
        InteractionEvent motion{};
        {
            auto c=held.empty()?nullptr:held.component("minecraft:interact_animation");
            motion.kind=InteractionEvent::Swing;
            motion.hand=h;
            motion.animation=c?c->string("type","whack"):"whack";
            motion.duration=c?c->i32("duration",6):6;
        }
        if (hit.type==HitResult::Entity) {
            auto e=g.entities.find(hit.entity);
            if (!e || !inside(g,{mth::floor(e->pos[0]),mth::floor(e->pos[1]),mth::floor(e->pos[2])})) return;
            if (withinEntityReach(g,*e)) {
                auto r=interact(h,*e);
                a.useTrace=a.useTrace*8+1+int(r);
                if (r==Swing) swing(motion);
                if (success(r)) return;
            }
        } else if (hit.type==HitResult::Block) {
            int before=countOf(held);
            auto r=useOn(h);
            a.useTrace=a.useTrace*8+1+int(r);
            if (r==Swing) {
                swing(motion);
                if (!held.empty() && (countOf(held)!=before || creative)) event(InteractionEvent::ItemUsed,{},0,h);
            }
            if (r!=Pass) return;
        }
        if (!held.empty()) {
            auto r=use(h);
            a.useTrace=a.useTrace*8+1+int(r);
            if (r==Swing) swing(motion);
            if (success(r)) {
                event(InteractionEvent::ItemUsed,{},0,h);
                return;
            }
        }
    }
}

void Interaction::Tick::run() {
    if (!g.spectator()) {
        if (keys.selected>=0 && keys.selected<9) inv.select(keys.selected);
        for (int i=0;i<keys.swap;i++) inv.swap(send);
        for (int i=0;i<keys.drop;i++) if (inv.drop(send,keys.control)) swing(0,false,true);
    }
    bool instant=false;
    if (a.usingItem()) {
        if (!keys.useHeld) {
            inv.sync(send);
            action(6);
            a.releaseUse(creative,notify);
            a.stopUsing();
        }
    } else {
        for (int i=0;i<keys.attack;i++) instant|=startAttack(i);
        for (int i=0;i<keys.use;i++) startUse(i);
        for (int i=0;i<keys.pick;i++) {
            if (hit.type==HitResult::Block) inv.pickBlock(send,hit.pos.x,hit.pos.y,hit.pos.z,keys.control);
            if (hit.type==HitResult::Entity) inv.pickEntity(send,hit.entity,keys.control);
        }
    }
    if (keys.useHeld && !a.delay && !a.usingItem()) startUse(-1);
    continueAttack(!instant && keys.attackHeld && keys.grabbed);
}

void Interaction::mirror(const RecordedBody& b) {
    if (epoch!=g.epoch) reset(true);
    inventory.select(b.selected);
    if (b.hand<0) stopUsing();
    else {
        usingHand=b.hand, used=inventory.hand(b.hand);
        g.scoping=used.item=="minecraft:spyglass";
    }
    remaining=b.remaining, duration=b.duration, chargeTicks=b.charging;
    charge=b.attack, swapTime=b.swap;
    breaking=b.is(RecordedBody::Mining), busy=b.is(RecordedBody::Rowing);
}

void Interaction::tick(Connection& net, const InteractionInput& input, const Notify& notify) {
    tick([&](int id,const Writer& body){ net.send(id,body); },input,notify);
}

void Interaction::tick(const Send& send, const InteractionInput& input, const Notify& notify) {
    if (epoch!=g.epoch) reset(true);
    busy=input.busy;
    brushHit.type=HitResult::Miss;
    auto* me=g.entities.find(g.playerId);
    if (!me) return;
    if (delay>0) --delay;
    if (!input.slotSynced) inventory.sync(send);
    const bool aim=!input.screen && !input.overlay && (input.attack || input.attackHeld || input.use || input.pick || (input.useHeld && !delay));
    Tick t{*this,g,inventory,*me,input,send,notify,input.hit?*input.hit:aim?target():HitResult{},instabuild.value_or(g.gameMode==1),
           input.submerged?*input.submerged:((input.attack || input.attackHeld) && underWater())};
    if (input.screen) miss=10000;
    else if (!input.overlay) {
        t.run();
        if (miss>0) --miss;
    }
    if (usingItem()) {
        auto& current=inventory.hand(usingHand);
        if (current.empty() || current.item!=used.item) stopUsing();
        else if (current.item=="minecraft:brush" && (remaining<0 || !brushTarget())) stopUsing();
        else {
            if (current.item=="minecraft:crossbow") {
                // 장전 도중 서버가 마법 부여를 바꾼 경우에만 다시 계산한다.
                const auto *a=used.component("minecraft:enchantments"), *b=current.component("minecraft:enchantments");
                if (a && b ? !std::equal(a->fields.begin(),a->fields.end(),b->fields.begin(),b->fields.end(),[](const auto& x,const auto& y) {
                    return x.first==y.first && x.second.i32()==y.second.i32();
                }) : a!=b) chargeTicks=crossbowChargeDuration(g.registries,current);
            }
            used=current;
            if (auto c=used.component("minecraft:consumable"); c && duration-remaining>int(float(duration)*.21875f) && remaining%4==0) {
                const auto crumbs=[&]{ if (c->i32("has_consume_particles",1)) t.event(InteractionEvent::UseParticles,{},0,usingHand); };
                if constexpr (MC >= 260400) crumbs();  // Consumable.emitParticlesAndSounds: 26.4 부터 입자가 먼저다
                t.event(InteractionEvent::UseSound,{},0,usingHand);
                if constexpr (MC < 260400) crumbs();
            }
            // 소비 완료는 서버의 메타데이터로 확정한다.
            --remaining;
        }
    }
    inventory.tick();
    ++charge, ++swapTime;
    const auto& hand=inventory.hand();
    if (hand.empty()) {
        if (!lastItem.empty()) { lastItem.clear(); charge=swapTime=0; }
    } else if (hand.item!=lastItem) { lastItem=hand.item; charge=swapTime=0; }
}

}  // namespace mc
