#include "interaction.h"
#include "item_enchantments.h"
#include "rows.h"

#include <algorithm>

namespace mc {
namespace effect_biome { bool rain(const Game&, Int3, int); }  // effects_biome.cpp
namespace {
enum Kind {
    Base, Stand, FrameItem, Painting, Cushion, Crystal, Cart, Boat,
    Flint, Charge, Bone, Shears, Egg, Bottle, Bucket, OnWater, Brush, Honey, Rocket, Eye, Compass,
    FilledMap, Potion, Debug, Bow, Crossbow, Trident, Horn, Knowledge, Lead
};
bool sameParts(const ItemStack& a,const ItemStack& b) {
    if (a.item!=b.item || a.components.size()!=b.components.size()) return false;
    for (const auto& [k,v]:a.components) {
        const auto* w=b.component(k);
        if (!w || snbt(v)!=snbt(*w)) return false;
    }
    return true;
}

bool flying(const Entity& player) {
    static const int key=entityField("Entity.DATA_SHARED_FLAGS_ID");
    auto f=player.get<int>(key);
    return f && (*f&128);
}

bool inRain(const Game& g,const Entity& me) {
    const auto& dim=g.world.dimension();
    if (g.weather.rainLevel()<=0.2 || !dim.skyLight || dim.name=="minecraft:the_end") return false;
    auto type=g.registries.value("minecraft:dimension_type",dim.type);
    if (type && type->i32("has_ceiling")) return false;
    // 급류는 발이나 충돌 상자 윗면 중 한 곳만 비에 닿아도 된다.
    const int x=mth::floor(me.pos[0]), z=mth::floor(me.pos[2]), ground=g.world.rainHeight(x,z);
    auto wet=[&](int y) {
        return y>=ground && g.world.skyLight(x,y,z)>=15 && effect_biome::rain(g,{x,y,z},g.seaLevel);
    };
    return wet(mth::floor(me.pos[1])) || wet(mth::floor(entityBox(me).max[1]));
}

bool accepts(const Registries& reg,const Nbt& armor,int type) {
    auto set=armor.find("allowed_entities");
    if (!set) return true;
    auto contains=[&](const Nbt& n) {
        if (n.text.empty()) return false;
        return n.text[0]=='#'?reg.tagged("minecraft:entity_type",std::string_view(n.text).substr(1),type)
                            :reg.id("minecraft:entity_type",n.text)==type;
    };
    return set->type==Nbt::List?std::any_of(set->list.begin(),set->list.end(),contains):contains(*set);
}

bool effect(const Registries& reg,const ItemStack& s,const std::string& key,const std::string& vanilla) {
    if (auto ench=s.component("minecraft:enchantments")) for (auto& [name,n]:ench->fields) {
        auto data=reg.value("minecraft:enchantment",reg.id("minecraft:enchantment",name));
        auto effects=data?data->find("effects"):nullptr;
        if (n.i32()>0 && (data?(effects && effects->find(key)):name==vanilla)) return true;
    }
    return false;
}
}  // namespace

int Interaction::itemId(const ItemStack& s) const {
    if (s.empty()) return 0;
    const std::size_t mask=itemIndex.size()-1;
    for (std::size_t slot=quickHash(std::string_view(s.item).substr(std::min<std::size_t>(10,s.item.size())))&mask;;slot=(slot+1)&mask) {
        const int id=itemIndex[slot];
        if (id<0 || items[id].name==s.item) return id;
    }
}

bool Interaction::canSpawnEgg(const ItemStack& stack) const {
    auto data=stack.component("minecraft:entity_data");
    if (!data) return false;
    int type=g.registries.id("minecraft:entity_type",data->string("id"));
    return type>=0 && (!peaceful || eggTypes[type]);
}

void Interaction::initItems(const std::filesystem::path& path) {
    static const std::map<std::string,Kind> types={
        {"ArmorStandItem",Stand},{"ItemFrameItem",FrameItem},{"HangingEntityItem",Painting},{"CushionItem",Cushion},
        {"EndCrystalItem",Crystal},{"MinecartItem",Cart},{"BoatItem",Boat},{"FlintAndSteelItem",Flint},
        {"FireChargeItem",Charge},{"BoneMealItem",Bone},{"ShearsItem",Shears},{"SpawnEggItem",Egg},{"BottleItem",Bottle},
        {"BucketItem",Bucket},{"MobBucketItem",Bucket},{"PlaceOnWaterBlockItem",OnWater},{"BrushItem",Brush},
        {"HoneycombItem",Honey},{"FireworkRocketItem",Rocket},{"EnderEyeItem",Eye},{"CompassItem",Compass},
        {"MapItem",FilledMap},{"PotionItem",Potion},{"SplashPotionItem",Potion},{"LingeringPotionItem",Potion},
        {"DebugStickItem",Debug},{"BowItem",Bow},{"CrossbowItem",Crossbow},{"TridentItem",Trident},
        {"InstrumentItem",Horn},{"KnowledgeBookItem",Knowledge},{"LeadItem",Lead}
    };
    Rows in(path/"interaction_items.tsv");
    waxed.resize(states.size());
    std::size_t size=1;
    while (size<items.size()*2) size*=2;
    itemIndex.assign(size,-1);
    eggTypes.resize(g.registries.size("minecraft:entity_type"));
    liquidRules.resize(states.size());
    LiquidRule liquid;
    int liquidStart=0;
    char row;
    int id,n=0;
    while (in>>row>>id) {
        if (row=='I') {
            auto& rule=items.at(id);
            std::string cls;
            in>>cls>>rule.action>>rule.enabled>>rule.liquid;
            rule.name=g.registries.name("minecraft:item",id);
            auto slot=quickHash(std::string_view(rule.name).substr(10))&(size-1);
            while (itemIndex[slot]!=-1) slot=(slot+1)&(size-1);
            itemIndex[slot]=id;
            auto i=types.find(cls);
            if (i!=types.end()) rule.kind=i->second;
            ++n;
        } else if (row=='W') in>>waxed.at(id);
        else if (row=='E') {
            bool allowed=false;
            in>>allowed;
            eggTypes.at(id)=allowed;
        } else if (row=='L') {
            if (id<liquidStart || id>=int(states.size())) throw ProtocolError("양동이 상태 오류");
            std::fill(liquidRules.begin()+liquidStart,liquidRules.begin()+id,liquid);
            liquidStart=id;
            in>>liquid.flags>>liquid.fill>>liquid.drain>>liquid.filled;
        }
        else throw ProtocolError("사용 규칙 형식 오류");
    }
    std::fill(liquidRules.begin()+liquidStart,liquidRules.end(),liquid);
    if (n!=int(items.size())) throw ProtocolError("사용 규칙 누락");
    Rows sounds(path/"bucket_sounds.tsv");
    if (!sounds) throw ProtocolError("양동이 소리 표 누락");
    int sound;
    while (sounds>>row>>id>>sound) {
        if (row=='B') blocks.at(id).pickupSound=sound;
        else if (row=='I') items.at(id).emptySound=sound;
        else throw ProtocolError("양동이 소리 표 형식 오류");
    }
}

HitResult Interaction::itemRay(RayFluid fluid) const {
    const auto& me=*g.entities.find(g.playerId);
    const auto from=eyePosition(me);
    auto to=viewVector(me.yRot,me.xRot);
    double reach=std::clamp(me.attribute("minecraft:block_interaction_range",4.5),0.,64.);
    for (int i=0;i<3;i++) to[i]=from[i]+to[i]*reach;
    RayContext context{inventory.hand().item,me.pos[1]};
    return clip(g,from,to,RayBlock::Outline,fluid,&context);
}

Interaction::Result Interaction::applyItem(int hand,int id,const HitResult& hit,bool sneak,bool creative,bool master,BlockPos& placed,InteractionEvent& feedback) {
    auto& held=inventory.hand(hand);
    const int kind=items[id].kind;
    auto p=hit.pos;
    int state=g.world.block(p.x,p.y,p.z);
    if (kind>=Stand && kind<=Cart) return spawnItem(hand,hit,sneak,creative,kind-Stand);
    if (kind>=Flint && kind<=Shears) {
        auto result=plantOrFire(hand,hit,creative,kind-Flint,feedback);
        if (kind!=Shears || result!=Pass) return result;
    }
    Result r=Pass;
    switch (kind) {
    case OnWater: case Lead: return Pass;
    case Egg: return canSpawnEgg(held)?Swing:Fail;
    case Rocket: return flying(*g.entities.find(g.playerId))?Pass:Swing;
    case Eye:
        return g.blocks.type(state).name=="minecraft:end_portal_frame" && states[state].props.find("eye=false")!=std::string::npos?Swing:Pass;
    case Brush:
        if (brushTarget()) beginUse(hand);
        return Consume;
    case Honey:
        if (!waxed[state]) return Pass;
        feedback.use=Use::Wax;
        feedback.face=states[state].waxNeighbor;
        predict(p,waxed[state]);
        if (!creative) --held.count;
        return Swing;
    case Debug: return Swing;
    case FilledMap:
        if (g.registries.tagged("minecraft:block","banners",g.blocks[state].block)) return Swing;
        break;
    case Compass:
        if (g.blocks.type(state).name=="minecraft:lodestone") {
            auto target=parseSnbt("{target:{dimension:\""+g.world.dimension().name+"\",pos:[I;"+std::to_string(p.x)+","+std::to_string(p.y)+","+std::to_string(p.z)+"]}}");
            if (!creative && held.count==1) held.components["minecraft:lodestone_tracker"]=std::move(target);
            else {
                auto compass=held;
                compass.count=1;
                compass.components["minecraft:lodestone_tracker"]=std::move(target);
                if (!creative) --held.count;
                inventory.putBack(std::move(compass));
            }
            return Swing;
        }
        break;
    case Potion: {
        auto c=held.component("minecraft:potion_contents");
        if (!c || hit.face==0 || !g.registries.tagged("minecraft:block","convertible_to_mud",g.blocks[state].block)) return Pass;
        auto fx=c->find("custom_effects");
        auto potion=c->type==Nbt::String?c:c->find("potion");
        if ((fx && !fx->list.empty()) || !potion || (potion->text!="minecraft:water" && potion->text!="water")) return Pass;
#if MC >= 260400
        if (!creative) --held.count;  // 빈 병은 use_remainder 가 남긴다
#else
        exchangeItem(hand,newItemStack("minecraft:glass_bottle"),creative);
#endif
        predict(p,g.blocks.defaultState("minecraft:mud"));
        return Swing;
    }
    default:
        if (placeItems[id][0]) {
            r=placeBlock(hand,hit,sneak,creative,master,placed);
            if (success(r)) return r;
        }
    }
    if (held.component("minecraft:block_transformer") && (hand || sneak || !inventory.hand(1).component("minecraft:blocks_attacks"))) {
        int next=transformed(held,p,hit.face,creative,feedback);
        if (next>=0) {
            feedback.face=states[state].waxNeighbor;  // 큰 구리 상자는 짝에도 입자가 난다
            if constexpr (MC<260400) predict(p,next);  // 26.4 부터는 서버가 바꾸고 소리와 입자만 먼저 낸다
            return Swing;
        }
    }
    if (r==Fail && held.component("minecraft:consumable")) return airItem(hand,id,sneak,creative,master,feedback);
    return r;
}

bool Interaction::hasAmmo(bool crossbow) const {
    for (int i=0;i<=40;++i) {
        const auto& stack=inventory.item(i);
        if (stack.empty()) continue;
        if (g.registries.tagged("minecraft:item","arrows",itemId(stack)) ||
            (crossbow && (i==40 || i==inventory.selected()) && stack.item=="minecraft:firework_rocket")) return true;
    }
    return false;
}

void Interaction::releaseUse(bool creative,const Notify& notify) {
    auto& held=inventory.hand(usingHand);
    const int id=itemId(held), elapsed=duration-remaining;
    if (id<=0 || held.item!=used.item) return;
    switch (items[id].kind) {
    case Bow: {
        const float t=float(elapsed)/20;
        if ((t*t+t*2)/3<0.1 || (!creative && !hasAmmo(false))) return;
        break;
    }
    case Crossbow: {
        const auto* loaded=held.component("minecraft:charged_projectiles");
        if (!loaded || loaded->list.empty() || elapsed<crossbowChargeDuration(g.registries,held)) return;
        break;
    }
    case Trident: {
        if (elapsed<10 || held.nextDamageWillBreak()) return;
        const auto& me=*g.entities.find(g.playerId);
        const float strength=enchantmentValue(g.registries,held,"minecraft:trident_spin_attack_strength");
        if (strength<=0 || me.vehicle>=0 || (!me.inWater && !inRain(g,me))) return;
        if (notify) {
            InteractionEvent e{};
            e.kind=InteractionEvent::Riptide, e.hand=usingHand, e.strength=strength;
            notify(e);
        }
        break;
    }
    default: if (held.item!="minecraft:spyglass") return;
    }
    // 클라이언트는 놓을 때 스택 수를 줄이지 않는다.
    afterUse(held,held,creative);
}

Interaction::Result Interaction::airItem(int hand,int id,bool sneak,bool creative,bool master,InteractionEvent& feedback) {
    auto& held=inventory.hand(hand);
    auto& rule=items[id];
    switch (rule.kind) {
    case Bucket: return bucket(hand,creative,sneak,feedback);
    case Boat: return spawnItem(hand,itemRay(RayFluid::Any),sneak,creative,6);
    case Rocket: return flying(*g.entities.find(g.playerId))?Swing:Pass;
    case Egg:
        if (itemRay(RayFluid::SourceOnly).type!=HitResult::Block) return Pass;
        return canSpawnEgg(held)?Swing:Fail;
    case Bottle: {
        auto h=itemRay(RayFluid::SourceOnly);
        if (h.type!=HitResult::Block || !RayContext::water(g,g.blocks[g.world.block(h.pos.x,h.pos.y,h.pos.z)])) return Pass;
        feedback.use=Use::BottleWater;
        auto result=newItemStack("minecraft:potion");
        result.components["minecraft:potion_contents"]=parseSnbt("{potion:\"minecraft:water\"}");
        exchangeItem(hand,std::move(result),creative);
        return Swing;
    }
    case Eye: {
        auto hit=itemRay(RayFluid::None);
        auto p=hit.pos;
        if (hit.type==HitResult::Block && g.blocks.type(g.world.block(p.x,p.y,p.z)).name=="minecraft:end_portal_frame") return Pass;
        break;
    }
    case OnWater: {
        auto h=itemRay(RayFluid::SourceOnly);
#if MC >= 260400  // PlaceOnFluidBlockItem: 허공이면 보통 아이템처럼 쓴다
        if (h.type!=HitResult::Block) break;
#endif
        ++h.pos.y;
        BlockPos p;
        return placeBlock(hand,h,sneak,creative,master,p);
    }
    case Bow: case Crossbow: {
        bool cross=rule.kind==Crossbow;
        auto loaded=held.component("minecraft:charged_projectiles");
        if (cross && loaded && !loaded->list.empty()) return Consume;
        if (!creative && !hasAmmo(cross)) return Fail;
        beginUse(hand);
        return Consume;
    }
    case Horn: {
        auto c=held.component("minecraft:instrument");
        if (!c) return Fail;
        beginUse(hand);
        auto spec=g.registries.value("minecraft:instrument",g.registries.id("minecraft:instrument",c->text));
        if (spec) duration=remaining=int(float(spec->number("use_duration",duration/20.))*20);
        if (duration>0) inventory.cooldown(held,duration);
        return Consume;
    }
    case Trident: {
        if (held.nextDamageWillBreak()) return Fail;
        auto& me=*g.entities.find(g.playerId);
        if (effect(g.registries,held,"minecraft:trident_spin_attack_strength","minecraft:riptide") && !me.inWater && !inRain(g,me)) return Fail;
        break;
    }
    case Knowledge: {
        auto recipes=held.component("minecraft:recipes");
        if (!creative) --held.count;
        return recipes && !recipes->list.empty()?Swing:Fail;
    }
    default: break;
    }
    if (rule.action!=Pass) {
        if (rule.holds) beginUse(hand);
        if (!creative && success(Result(rule.action))) held.count-=rule.consumed;
        return Result(rule.action);
    }
    if (auto c=held.component("minecraft:consumable")) {
        auto food=held.component("minecraft:food");
        if (food && !invulnerable() && !food->i32("can_always_eat") && g.food>=20) return Fail;
        if (int(float(c->number("consume_seconds",1.6))*20)>0) beginUse(hand);
        else if (!creative) --held.count;
        return Consume;
    }
    if (auto eq=held.component("minecraft:equippable"); eq && eq->i32("swappable",1)) {
        auto slot=eq->string("slot");
        int idx=slot=="feet"?36:slot=="legs"?37:slot=="chest"?38:slot=="head"?39:slot=="offhand"?40:slot=="mainhand"?inventory.selected():-1;
        if (idx<0 || !accepts(g.registries,*eq,g.entities.find(g.playerId)->type)) return Pass;
        auto& other=inventory.item(idx);
        if (sameParts(held,other) || (g.gameMode!=1 && effect(g.registries,other,"minecraft:prevent_armor_change","minecraft:binding_curse"))) return Fail;
        if (held.count==1) {
            if (g.gameMode==1 && other.empty()) other=held;
            else std::swap(held,other);
        } else {
            auto old=std::move(other);
            other=held;
            other.count=1;
            if (!creative) --held.count;
            if (!old.empty()) inventory.putBack(std::move(old));
        }
        return Swing;
    }
    if (held.component("minecraft:blocks_attacks") || held.component("minecraft:kinetic_weapon")) {
        beginUse(hand);
        return Consume;
    }
    return Pass;
}

}  // namespace mc
