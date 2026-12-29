#include "interaction.h"
#include "physics.h"
#include "gen/packet_ids.h"
#include "rows.h"

#include <algorithm>
#include <climits>

namespace mc {
namespace {
enum Species {
    Other, Player, Boat, ChestBoat, Cart, FurnaceCart, CommandCart, ContainerCart, Cushion,
    ArmorStand, ItemFrame, Knot, Response, Allay, Armadillo, Axolotl, Bee, Bogged, Camel,
    Cat, CopperGolem, Cow, Creeper, Dolphin, Fish, Goat, HappyGhast, Horse, PackHorse,
    Llama, SkeletonHorse, ZombieHorse, IronGolem, Mooshroom, Nautilus, Ocelot, Panda, Parrot,
    Pig, Piglin, Salmon, Sheep, SnowGolem, Strider, Sulfur, Tadpole, Tropical, Villager,
    Wandering, Wolf, ZombieVillager
};
enum Trait { Living=1, Mob=2, Ageable=4, Animal=8, Tameable=16, Equine=32, Serializable=64 };
enum UseItem {
    Ordinary, Egg, Dye, Tag, Shears, Brush, Bucket, WaterBucket, FishBucket, Bowl, Lead,
    Chest, Dandelion, Gold, GoldApple, Iron, Flower, Wheat, Hay, HorseFood
};
enum SpecialTag {
    Duplicates=1, Fishes=2, ParrotFood=4, Poison=8, Igniters=16, Fuel=32, Swallow=64,
    WolfDyes=128, CatDyes=256, PiglinLoved=512, Antenna=1024, NautilusTame=2048, NautilusBucket=4096, WoolDyes=8192
};
constexpr const char* specialTags[] = {
    "duplicates_allays", "fishes", "parrot_food", "parrot_poisonous_food", "creeper_igniters",
    "furnace_minecart_fuel", "sulfur_cube_swallowable", "wolf_collar_dyes", "cat_collar_dyes",
    "piglin_loved", "shearable_from_copper_golem", "nautilus_taming_items", "nautilus_bucket_food", "sheep_wool_dyes"
};
constexpr std::string_view foods[] = {
    "armadillo", "axolotl", "bee", "camel", "camel_husk", "cat", "chicken", "cow", "fox",
    "frog", "goat", "happy_ghast", "hoglin", "horse", "llama", "nautilus", "ocelot", "panda",
    "pig", "rabbit", "sheep", "sniffer", "strider", "sulfur_cube", "turtle", "wolf", "zombie_horse"
};
enum EntityIndex { Kind, Traits, MaxHealth, Diet, Slots, BucketItem, AgeLockForbidden };
enum ItemIndex { Action, FoodMask, Tags, HorseHealing };
using Rules = std::vector<std::array<int,8>>;

bool ends(std::string_view s, std::string_view suffix) {
    return s.size()>=suffix.size() && s.substr(s.size()-suffix.size())==suffix;
}

// 서버의 태그가 바뀐 뒤 처음 클릭했을 때 한 번만 펼친다.
void refreshTags(const Registries& reg, Rules& entities, Rules& items) {
    for (auto& row:items) row[FoodMask]=row[Tags]=0;
    auto mark=[&](const std::string& name, ItemIndex index, int bit) {
        if (auto* tag=reg.tag("minecraft:item",name))
            for (int id:*tag) if (std::size_t(id)<items.size()) items[id][index]|=bit;
    };
    int bit=1;
    for (auto name:foods) {
        mark(std::string(name)+"_food",FoodMask,bit);
        bit*=2;
    }
    bit=1;
    for (auto name:specialTags) {
        mark(name,Tags,bit);
        bit*=2;
    }
    for (auto& row:entities) row[AgeLockForbidden]=0;
    if (auto* tag=reg.tag("minecraft:entity_type","cannot_be_age_locked"))
        for (int id:*tag) if (std::size_t(id)<entities.size()) entities[id][AgeLockForbidden]=1;
}

template<class T> T meta(const Entity& e, int index, T fallback={}) {
    const auto* ptr=e.get<T>(index);
    return ptr?*ptr:fallback;
}
template<class T> void change(Entity& e, int index, T value) {
    if (std::size_t(index)<e.data.size()) {
        e.data[index]=value;
        ++e.revision;
    }
}
const ItemStack& wearing(const Entity& e, const std::string& slot) {
    static const ItemStack empty;
    const auto i=e.equipment.find(slot);
    return i==e.equipment.end()?empty:i->second;
}
void setEquipment(Entity& e, const std::string& slot, ItemStack stack) {
    e.equipment[slot]=std::move(stack);
    ++e.looks;
}
bool includes(const Registries& reg, const std::string& registry, const Nbt* set, int id) {
    if (!set) return true;
    if (set->type==Nbt::String) {
        if (!set->text.empty() && set->text[0]=='#')
            return reg.tagged(registry,std::string_view(set->text).substr(1),id);
        return reg.id(registry,set->text)==id;
    }
    for (const auto& name:set->list) if (reg.id(registry,name.text)==id) return true;
    return false;
}
bool bound(const Registries& reg, const ItemStack& stack) {
    auto* enchantments=stack.component("minecraft:enchantments");
    if (enchantments) for (auto& [name,level]:enchantments->fields) {
        auto* def=reg.value("minecraft:enchantment",reg.id("minecraft:enchantment",name));
        auto* effects=def?def->find("effects"):nullptr;
        if (level.i32()>0 && effects && effects->find("minecraft:prevent_armor_change")) return true;
    }
    return false;
}
bool nearbyLeash(const Entity& e, const Entity* other) {
    if (!other || other->removed) return false;
    const auto source=entityBox(e), target=entityBox(*other);
    for (int i=0;i<3;++i) {
        const double center=(source.min[i]+source.max[i])*.5;
        if (target.max[i]<=center-16 || target.min[i]>=center+16) return false;
    }
    return true;
}
void unlink(Game& g, int id) {
    // 예측한 연결 해제를 렌더링 쪽에도 같은 순서로 반영한다.
    Writer w;
    w.i32(id).i32(0);
    g.leashes.handle(packets::play_in::SET_ENTITY_LINK,Reader(w.data),g.entities);
}
Nbt numberTag(int value, Nbt::Type type=Nbt::Int) {
    Nbt n;
    n.type=type;
    n.integer=value;
    return n;
}
Nbt stringTag(const std::string& s) {
    Nbt n;
    n.type=Nbt::String;
    n.text=s;
    return n;
}
Nbt itemTag(const ItemStack& s) {
    Nbt result, patch;
    result.type=patch.type=Nbt::Compound;
    result.fields.emplace_back("id",stringTag(s.item));
    if (s.count!=1) result.fields.emplace_back("count",numberTag(s.count));
    const auto& defaults=itemInfo(s.item).components;
    for (const auto& [key,value]:s.components) {
        auto it=defaults.find(key);
        if (it==defaults.end() || snbt(it->second)!=snbt(value)) patch.fields.emplace_back(key,value);
    }
    for (const auto& part:defaults) if (!s.component(part.first)) {
        Nbt removed;
        removed.type=Nbt::Compound;
        patch.fields.emplace_back("!"+part.first,std::move(removed));
    }
    if (!patch.fields.empty()) result.fields.emplace_back("components",std::move(patch));
    return result;
}

ItemStack filledBucket(const Entity& e, int kind, const std::string& item, float hp, int age, bool locked, bool persistent) {
    auto result=newItemStack(item);
    static const int name=entityField("Entity.DATA_CUSTOM_NAME"), flags=entityField("Mob.DATA_MOB_FLAGS_ID"),
        silent=entityField("Entity.DATA_SILENT"), gravity=entityField("Entity.DATA_NO_GRAVITY"),
        axolotl=entityField("Axolotl.DATA_VARIANT"), salmon=entityField("Salmon.DATA_TYPE"),
        fish=entityField("TropicalFish.DATA_ID_TYPE_VARIANT");
    if (auto* n=e.get<Nbt>(name)) result.components["minecraft:custom_name"]=*n;
    Nbt tag, health;
    tag.type=Nbt::Compound;
    health.type=Nbt::Float;
    health.real=hp;
    tag.fields.emplace_back("Health",health);
    if (meta<int>(e,flags)&1) tag.fields.emplace_back("NoAI",numberTag(1,Nbt::Byte));
    if (meta<bool>(e,silent)) tag.fields.emplace_back("Silent",numberTag(1,Nbt::Byte));
    if (meta<bool>(e,gravity)) tag.fields.emplace_back("NoGravity",numberTag(1,Nbt::Byte));
    if (persistent) tag.fields.emplace_back("PersistenceRequired",numberTag(1,Nbt::Byte));
    if (kind==Axolotl || kind==Tadpole || kind==Sulfur) {
        tag.fields.emplace_back(kind==Sulfur?"age":"Age",numberTag(age));
        tag.fields.emplace_back(kind==Sulfur?"age_locked":"AgeLocked",numberTag(locked,Nbt::Byte));
    }
    result.components["minecraft:bucket_entity_data"]=std::move(tag);
    if (kind==Axolotl) result.components["minecraft:axolotl/variant"]=stringTag(wire::enumName("Axolotl.Variant",meta<int>(e,axolotl)));
    if (kind==Salmon) result.components["minecraft:salmon/size"]=stringTag(wire::enumName("Salmon.Variant",meta<int>(e,salmon,1)));
    if (kind==Tropical) {
        int packed=meta<int>(e,fish);
        result.components["minecraft:tropical_fish/pattern"]=stringTag(wire::enumName("TropicalFish.Pattern",packed&65535));
        result.components["minecraft:tropical_fish/base_color"]=stringTag(wire::enumName("DyeColor",(packed>>16)&255));
        result.components["minecraft:tropical_fish/pattern_color"]=stringTag(wire::enumName("DyeColor",(packed>>24)&255));
    }
    if (kind==Sulfur && !wearing(e,"body").empty()) result.components["minecraft:sulfur_cube_content"]=itemTag(wearing(e,"body"));
    return result;
}
}  // namespace

bool Interaction::menuProvider(const Entity& entity) const {
    const int kind = entityUse[entity.type][Kind];
    return kind == ChestBoat || kind == ContainerCart;
}

void Interaction::initEntityUse(const std::filesystem::path& data) {
    initSpawn(data);
    const auto& reg=g.registries;
    entityUse.resize(reg.size("minecraft:entity_type"));
    entityItems.resize(reg.size("minecraft:item"));
    Rows input(data/"interaction_entities.tsv");
    for (int id=0;id<int(entityUse.size());++id) {
        auto& row=entityUse[id];
        int n=0, serialize=0, animal=0;
        float hp=0;
        if (!(input>>n>>hp>>serialize>>animal) || id!=n) throw ProtocolError("엔티티 상호작용 표 누락");
        row[MaxHealth]=int(hp);
        for (int i=0;i<4;++i) {
            int allow=0;
            if (!(input>>allow)) throw ProtocolError("엔티티 장비 표 누락");
            row[Slots]|=allow<<i;
        }
        row[Traits]=(serialize?Serializable:0)|(animal?Animal:0);
        const auto& type=entityType(id);
        for (const auto& field:type.fields) {
            if (field.name=="LivingEntity.DATA_HEALTH_ID") row[Traits]|=Living;
            if (field.name=="Mob.DATA_MOB_FLAGS_ID") row[Traits]|=Mob;
            if (field.name=="AgeableMob.DATA_BABY_ID") row[Traits]|=Ageable;
            if (field.name=="TamableAnimal.DATA_FLAGS_ID") row[Traits]|=Tameable;
            if (field.name=="AbstractHorse.DATA_ID_FLAGS") row[Traits]|=Equine;
        }
        std::string_view name=std::string_view(type.name).substr(10);
        if (ends(name,"_boat") || ends(name,"_raft")) row[Kind]=name.find("_chest_")!=name.npos?ChestBoat:Boat;
        constexpr std::pair<std::string_view,Species> kinds[]={
            {"player",Player},{"minecart",Cart},{"furnace_minecart",FurnaceCart},{"command_block_minecart",CommandCart},
            {"chest_minecart",ContainerCart},{"hopper_minecart",ContainerCart},{"cushion",Cushion},{"armor_stand",ArmorStand},
            {"item_frame",ItemFrame},{"glow_item_frame",ItemFrame},{"leash_knot",Knot},{"interaction",Response},
            {"allay",Allay},{"armadillo",Armadillo},{"axolotl",Axolotl},{"bee",Bee},{"bogged",Bogged},{"camel",Camel},
            {"camel_husk",Camel},{"cat",Cat},{"copper_golem",CopperGolem},{"cow",Cow},{"creeper",Creeper},
            {"dolphin",Dolphin},{"cod",Fish},{"pufferfish",Fish},{"goat",Goat},{"happy_ghast",HappyGhast},
            {"horse",Horse},{"donkey",PackHorse},{"mule",PackHorse},{"llama",Llama},{"trader_llama",Llama},
            {"skeleton_horse",SkeletonHorse},{"zombie_horse",ZombieHorse},{"iron_golem",IronGolem},
            {"mooshroom",Mooshroom},{"nautilus",Nautilus},{"zombie_nautilus",Nautilus},{"ocelot",Ocelot},
            {"panda",Panda},{"parrot",Parrot},{"pig",Pig},{"piglin",Piglin},{"salmon",Salmon},{"sheep",Sheep},
            {"snow_golem",SnowGolem},{"strider",Strider},{"sulfur_cube",Sulfur},{"tadpole",Tadpole},
            {"tropical_fish",Tropical},{"villager",Villager},{"wandering_trader",Wandering},{"wolf",Wolf},
            {"zombie_villager",ZombieVillager}
        };
        for (const auto& [key,kind]:kinds) if (name==key) row[Kind]=kind;
        if (name=="camel_husk" || name=="parrot" || name=="slime" || name=="magma_cube" ||
            name=="zombie_nautilus" || name=="frog") row[Traits]&=~Ageable;
        row[BucketItem]=reg.id("minecraft:item",type.name+"_bucket");
        switch (row[Kind]) {
        case Llama: name="llama"; break;
        case PackHorse: case SkeletonHorse: name="horse"; break;
        case Mooshroom: name="cow"; break;
        case Nautilus: name="nautilus"; break;
        case Tadpole: name="frog"; break;
        }
        int mask=1;
        for (auto food:foods) {
            if (food==name) row[Diet]=mask;
            mask*=2;
        }
    }
    char key;
    while (input>>key) {
        int id=0;
        std::string tag;
        if (key!='F' || !(input>>id) || !getline(input.skipSpace(),tag)) throw ProtocolError("수상한 스튜 표 오류");
        stewEffects.emplace(id,parseSnbt(tag));
    }
    for (int id=0;id<int(entityItems.size());++id) {
        const auto name=std::string_view(reg.name("minecraft:item",id)).substr(10);
        if (ends(name,"_spawn_egg")) entityItems[id][Action]=Egg;
        if (ends(name,"_dye")) entityItems[id][Action]=Dye;
    }
    constexpr std::pair<std::string_view,UseItem> actions[]={
        {"name_tag",Tag},{"shears",Shears},{"brush",Brush},{"bucket",Bucket},{"water_bucket",WaterBucket},
        {"tropical_fish_bucket",FishBucket},{"bowl",Bowl},{"lead",Lead},{"chest",Chest},{"golden_dandelion",Dandelion},
        {"gold_ingot",Gold},{"golden_apple",GoldApple},{"iron_ingot",Iron},{"wither_rose",Flower},
        {"open_eyeblossom",Flower},{"closed_eyeblossom",Flower},{"wheat",Wheat},{"hay_block",Hay},
        {"sugar",HorseFood},{"apple",HorseFood},{"red_mushroom",HorseFood},{"carrot",HorseFood},
        {"golden_carrot",HorseFood},{"enchanted_golden_apple",HorseFood}
    };
    for (const auto& [name,action]:actions) {
        auto& row=entityItems.at(reg.id("minecraft:item",name));
        row[Action]=action;
        if (action==Wheat || action==Hay || action==GoldApple || action==HorseFood)
            row[HorseHealing]=action==Wheat?2:action==Hay?20:name=="sugar"?1:name=="golden_carrot"?4:
                action==GoldApple || name=="enchanted_golden_apple"?10:3;
    }
}

bool Interaction::rowing(const Entity& player) const {
    const auto* v=player.vehicle>=0 ? g.entities.find(player.vehicle) : nullptr;
    if (!v || v->passengers.empty() || v->passengers.front()!=player.id) return false;
    const int kind=entityUse[v->type][Kind];
    return (kind==Boat || kind==ChestBoat) && (v->ridingKeys & (PlayerPhysics::Forward|PlayerPhysics::Backward|PlayerPhysics::Left|PlayerPhysics::Right));
}

void Interaction::entityUsePacket(const Packet& packet) {
    namespace in=packets::play_in;
    Reader r(packet.body);
    if (packet.id==in::SET_ENTITY_LINK) {
        auto link=packet::SetEntityLink::read(r,g.registries);
        auto* source=g.entities.find(link.leashed);
        if (link.holder && source && ((entityUse[source->type][Traits]&Mob) ||
            entityUse[source->type][Kind]==Boat || entityUse[source->type][Kind]==ChestBoat)) useLeashes[link.leashed]=link.holder;
        else useLeashes.erase(link.leashed);
    } else if (packet.id==in::UPDATE_MOB_EFFECT) {
        auto effect=packet::UpdateMobEffect::read(r,g.registries);
        auto* e=g.entities.find(effect.id);
        if (e && effect.effect=="minecraft:weakness" && entityUse[e->type][Kind]==ZombieVillager)
            weaknessUntil[e->id]=effect.duration<0 || effect.duration>INT_MAX-e->age?INT_MAX:e->age+effect.duration;
    } else if (packet.id==in::REMOVE_MOB_EFFECT && !weaknessUntil.empty()) {
        auto effect=packet::RemoveMobEffect::read(r,g.registries);
        if (effect.effect=="minecraft:weakness") weaknessUntil.erase(effect.id);
    } else if (packet.id==in::SET_PASSENGERS && !useLeashes.empty()) {
        if (!g.entities.find(r.varint())) return;
        for (int n=wire::count(r);n>0;--n) {
            const Entity* rider=g.entities.find(r.varint());
            if (rider && (entityUse[rider->type][Traits]&Living)) useLeashes.erase(rider->id);
        }
    } else if ((packet.id==in::REMOVE_ENTITIES || packet.id==in::ADD_ENTITY) &&
        !(growth.empty() && cartFuel.empty() && useLeashes.empty() && useStew.empty() && weaknessUntil.empty())) {
        for (int n=packet.id==in::REMOVE_ENTITIES?wire::count(r):1;n>0;--n) {
            int id=r.varint();
            useLeashes.erase(id);
            useStew.erase(id);
            growth.erase(id);
            weaknessUntil.erase(id);
            cartFuel.erase(id);
        }
    }
}

Interaction::Result Interaction::interactEntity(int hand, Entity& e, const HitResult&, bool sneak, bool creative, bool gameMaster, InteractionEvent& feedback) {
    if (g.spectator()) return Pass;
    const auto& reg=g.registries;
    if (entityTagRevision!=reg.tagRevision) {
        refreshTags(reg,entityUse,entityItems);
        entityTagRevision=reg.tagRevision;
    }
    const auto& rule=entityUse[e.type];
    const int kind=rule[Kind], flags=rule[Traits];
    auto& held=inventory.hand(hand);
    auto indexOf=[&](const ItemStack& stack) { return std::max(0,itemId(stack)); };
    int id=indexOf(held);
    const auto& item=entityItems[id];
    int action=item[Action], tags=item[Tags];
    auto take=[&](Result result=Swing) {
        if (!creative && !held.empty() && --held.count==0) held={};
        return result;
    };
    static const int healthField=entityField("LivingEntity.DATA_HEALTH_ID"), babyField=entityField("AgeableMob.DATA_BABY_ID"),
        lockedField=entityField("AgeableMob.AGE_LOCKED"), tadpoleLock=entityField("Tadpole.AGE_LOCKED"),
        tameFlags=entityField("TamableAnimal.DATA_FLAGS_ID"), ownerField=entityField("TamableAnimal.DATA_OWNERUUID_ID"),
        horseFlags=entityField("AbstractHorse.DATA_ID_FLAGS");
    const float hp=meta<float>(e,healthField,float(rule[MaxHealth]));
    const bool alive=!e.removed && (!(flags&Living) || hp>0);
    const bool riding=!e.passengers.empty();
    const bool named=action==Tag && (flags&Serializable) && held.component("minecraft:custom_name");
    switch (kind) {
    case Cart: case Cushion: return sneak || riding?Pass:Consume;
    case FurnaceCart:
        if ((tags&Fuel) && cartFuel[e.id]<=32000-3600) {
            cartFuel[e.id]+=3600;
            return take();
        }
        return Swing;
    case CommandCart: return gameMaster && creative?Swing:Pass;
    case Knot: case ContainerCart: return Swing;
    case Response: {
        static const int response=entityField("Interaction.DATA_RESPONSE_ID");
        return meta<bool>(e,response)?Swing:Consume;
    }
    case ItemFrame: {
        static const int shown=entityField("ItemFrame.DATA_ITEM");
        auto* display=e.get<ItemStack>(shown);
        return !held.empty() || (display && !display->empty())?Swing:Pass;
    }
    case ArmorStand: {
        static const int stand=entityField("ArmorStand.DATA_CLIENT_FLAGS");
        if (!(meta<int>(e,stand)&16) && action!=Tag) return Server;
        break;
    }
    }
    if ((flags&Mob) && alive) {
        if (named) return Swing;
        if (action==Egg) return Server;
    }
    const bool baby=(flags&Ageable) && meta<bool>(e,babyField);
    const bool locked=kind==Tadpole?meta<bool>(e,tadpoleLock):(flags&Ageable) && meta<bool>(e,lockedField);
    const bool tame=(flags&Tameable)?(meta<int>(e,tameFlags)&4)!=0:
                    kind==Camel || ((flags&Equine) && (meta<int>(e,horseFlags)&2));
    const auto* owner=(flags&Tameable)?e.get<Uuid>(ownerField):nullptr;
    const bool mine=owner && *owner==g.myUuid;
    const bool leashable=(flags&Mob) || kind==Boat || kind==ChestBoat;
    if (action==Shears && (!(flags&Mob) || alive)) {
        bool dropped=false;
        for (auto it=useLeashes.begin();it!=useLeashes.end();) {
            if ((it->first==e.id && leashable && g.entities.find(it->second)) ||
                (it->second==e.id && nearbyLeash(e,g.entities.find(it->first)))) {
                dropped=true;
                unlink(g,it->first);
                it=useLeashes.erase(it);
            } else ++it;
        }
        if (dropped) return Swing;
        const bool trader=MC>=260400 && (kind==Villager || kind==Wandering);  // AbstractVillager.canShearEquipment
        if ((flags&Mob) && !sneak && !trader && (kind==Wolf?mine:!riding)) {
            constexpr const char* order[]={"mainhand","offhand","feet","legs","chest","head","body","saddle"};
            for (auto slot:order) {
                const auto& stack=wearing(e,slot);
                auto* eq=stack.component("minecraft:equippable");
                if (eq && eq->i32("can_be_sheared") && (MC<260400 || eq->string("slot")==slot) && (g.gameMode==1 || !bound(reg,stack))) {
                    setEquipment(e,slot,{});
                    return Swing;
                }
            }
        }
    }
    if (alive && leashable) {
        auto it=useLeashes.find(e.id);
        auto* holder=it==useLeashes.end()?nullptr:g.entities.find(it->second);
        if (holder && holder->id==g.playerId) return Swing;
        if (action==Lead && (!holder || entityUse[holder->type][Kind]!=Player)) return Consume;
    }
    if (kind==Boat || kind==ChestBoat) return kind==ChestBoat || !sneak?Swing:Pass;
    if (!(flags&Living)) return Pass;
    if (!alive) return named?Swing:Pass;

    auto validSlot=[&](const Nbt& eq, const std::string& slot) {
        if (slot=="body" || slot=="saddle") {
            if (kind==Nautilus || (kind==PackHorse && slot=="saddle")) {
                if (baby || !tame) return false;
            } else if (!(rule[Slots]&(1<<((baby?2:0)+(slot=="saddle"?1:0))))) return false;
        }
        return includes(reg,"minecraft:entity_type",eq.find("allowed_entities"),e.type);
    };
    auto equipped=[&](const std::string& slot) {
        const auto& stack=wearing(e,slot);
        auto* eq=stack.component("minecraft:equippable");
        return !stack.empty() && eq && eq->string("slot")==slot && validSlot(*eq,slot);
    };
    auto* equip=held.empty()?nullptr:held.component("minecraft:equippable");
    auto canEquip=[&] {
        if (!equip || !equip->i32("equip_on_interact")) return false;
        auto slot=equip->string("slot");
        if (kind==Sulfur && slot=="body") return (tags&Swallow) && wearing(e,slot).empty();
        return validSlot(*equip,slot) && wearing(e,slot).empty();
    };
    auto equipBody=[&] {
        if (!equip || equip->string("slot")!="body" || !validSlot(*equip,"body") || equipped("body")) return false;
        auto single=held;
        single.count=1;
        setEquipment(e,"body",std::move(single));
        take();
        return true;
    };
    // interactLivingEntity는 엔티티가 PASS를 돌려주면 플레이어가 한 번 더 시도한다.
    auto fallback=[&] {
        if (canEquip() || named) return Swing;
        if constexpr (MC<260400) if (action==Dye && kind==Sheep) {
            static const int woolField=entityField("Sheep.DATA_WOOL_ID");
            int wool=meta<int>(e,woolField);
            auto* dye=held.component("minecraft:dye");
            if (!(wool&16) && dye && wire::enumName("DyeColor",wool&15)!=dye->text) {
                feedback.use=Use::Dye;
                return Swing;
            }
        }
        return Pass;
    };
    if (!(flags&Mob)) return fallback();
    auto fill=[&](ItemStack result, bool limit=true) {
        if (!creative && --held.count==0) held=std::move(result);
        else {
            if (creative && limit) for (int i=0;i<43;++i) {
                const auto& other=inventory.item(i);
                if (other.empty() || other.item!=result.item || other.components.size()!=result.components.size()) continue;
                bool same=true;
                for (auto& [key,value]:result.components) {
                    auto* c=other.component(key);
                    if (!c || snbt(*c)!=snbt(value)) { same=false; break; }
                }
                if (same) return Swing;
            }
            inventory.putBack(std::move(result));
        }
        return Swing;
    };
    auto feed=[&](Result result=Swing) {
        if ((kind==Axolotl && action==FishBucket) || (kind==Nautilus && (tags&NautilusBucket)))
            return fill(newItemStack("minecraft:water_bucket"));
        if (auto* remainder=held.component("minecraft:use_remainder"); remainder && !creative && held.count==1) {
            held=itemFromNbt(*remainder);
            return result;
        }
        return take(result);
    };
    auto bucketMob=[&] {
        auto it=growth.find(e.id);
        const auto data=it==growth.end()?Growth{}:it->second;
        int age=kind==Tadpole?data.tadpoleAge:baby?-1:1;
        auto stack=filledBucket(e,kind,reg.name("minecraft:item",rule[BucketItem]),hp,age,locked,data.persistent);
        if (useLeashes.erase(e.id)) unlink(g,e.id);
        e.removed=true;
        return fill(std::move(stack),false);
    };
    auto injured=[&] { return hp<float(e.attribute("minecraft:max_health",rule[MaxHealth])); };
    auto heal=[&](float amount) {
        float maxHp=float(e.attribute("minecraft:max_health",rule[MaxHealth]));
        change(e,healthField,std::min(hp+amount,maxHp));
    };
    const bool food=kind==Nautilus && !baby && !tame ? (tags&NautilusTame)!=0 : (item[FoodMask]&rule[Diet])!=0;
    // 언데드 말은 아기여도 먹이로 자라지 않는다.
    const bool grows=baby && !locked && kind!=SkeletonHorse && kind!=ZombieHorse;
    auto dandelion=[&] {
        if (action!=Dandelion || (!baby && kind!=Tadpole) || rule[AgeLockForbidden]) return Pass;
        auto& data=growth[e.id];
        if (e.age<data.lockedUntil) return Pass;
        data.lockedUntil=e.age+40;
        data.tadpoleAge=0;
        if (!locked) data.persistent=true;
        change(e,kind==Tadpole?tadpoleLock:lockedField,!locked);
        return take();
    };
    auto animal=[&] {
        if (food && (flags&Animal)) return grows?feed():Consume;
        return dandelion();
    };
    switch (kind) {
    case Villager: {
        static const int sleeping=entityField("LivingEntity.SLEEPING_POS_ID");
        if (!e.get<Int3>(sleeping)) return Swing;
        break;
    }
    case Wandering:
        if (!baby) return Server;
        break;
    case ZombieVillager:
        if (action==GoldApple) {
            auto it=weaknessUntil.find(e.id);
            if (it!=weaknessUntil.end() && e.age<it->second) return take(Server);
            return Consume;
        }
        break;
    case Creeper:
        if (tags&Igniters) {
            feedback.use=held.item=="minecraft:fire_charge"?Use::CreeperCharge:Use::CreeperFlint;
            return Swing;
        }
        break;
    case Piglin: {
        static const int young=entityField("Piglin.DATA_BABY_ID"), dancing=entityField("Piglin.DATA_IS_DANCING");
        if (action==Gold && !meta<bool>(e,young) &&
            (meta<bool>(e,dancing) || !(entityItems[indexOf(wearing(e,"offhand"))][Tags]&PiglinLoved))) return Swing;
        break;
    }
    case Allay: {
        static const int dancing=entityField("Allay.DATA_DANCING"), duplicate=entityField("Allay.DATA_CAN_DUPLICATE");
        if ((tags&Duplicates) && meta<bool>(e,dancing) && meta<bool>(e,duplicate)) {
            feedback.use=Use::AllayCopy;
            return take();
        }
        const auto& carried=wearing(e,"mainhand");
        if (carried.empty() && !held.empty()) {
            auto one=held;
            one.count=1;
            setEquipment(e,"mainhand",std::move(one));
            feedback.use=Use::AllayGive;
            return take();
        }
        if (!carried.empty() && !hand && held.empty()) {
            inventory.putBack(carried);
            setEquipment(e,"mainhand",{});
            feedback.use=Use::AllayTake;
            return Swing;
        }
        break;
    }
    case CopperGolem:
        if (held.empty() && !wearing(e,"mainhand").empty()) {
            setEquipment(e,"mainhand",{});
            return Swing;
        }
        if (action==Shears && (entityItems[indexOf(wearing(e,"saddle"))][Tags]&Antenna)) return Swing;
        return fallback();
    case IronGolem:
        if (action==Iron && injured()) {
            heal(25);
            return take();
        }
        return fallback();
    case SnowGolem: {
        static const int pumpkin=entityField("SnowGolem.DATA_PUMPKIN_ID");
        if (action==Shears && (meta<int>(e,pumpkin)&16)) return Swing;
        return fallback();
    }
    case Bogged: {
        static const int sheared=entityField("Bogged.DATA_SHEARED");
        if (action==Shears && !meta<bool>(e,sheared)) return Swing;
        break;
    }
    case Sheep:
        if (action==Shears) return Consume;
#if MC >= 260400  // 염료 아이템이 아니라 양이 태그로 받는다. 같은 색이면 다른 손으로 넘어가지 않는다
        if (tags&WoolDyes) {
            static const int woolField=entityField("Sheep.DATA_WOOL_ID");
            const int wool=meta<int>(e,woolField);
            const auto* dye=held.component("minecraft:dye");
            if (wool&16) break;
            if (!dye || wire::enumName("DyeColor",wool&15)==dye->text) return Consume;
            feedback.use=Use::Dye;
            return Swing;
        }
#endif
        break;
    case Mooshroom:
        if (!baby) {
            if (action==Bowl) {
                auto it=useStew.find(e.id);
                if (it==useStew.end()) return fill(newItemStack("minecraft:mushroom_stew"),false);
                auto stew=newItemStack("minecraft:suspicious_stew");
                stew.components["minecraft:suspicious_stew_effects"]=std::move(it->second);
                useStew.erase(it);
                return fill(std::move(stew),false);
            }
            if (action==Shears) return Swing;
            static const int variant=entityField("MushroomCow.DATA_TYPE");
            if (meta<int>(e,variant)==1) {
                auto it=stewEffects.find(id);
                if (it!=stewEffects.end()) return useStew.emplace(e.id,it->second).second?take():Swing;
            }
        }
        [[fallthrough]];
    case Cow: case Goat:
        if (action==Bucket && !baby) {
            static const int screaming=entityField("Goat.DATA_IS_SCREAMING_GOAT");
            feedback.use=kind!=Goat?Use::CowMilk:meta<bool>(e,screaming)?Use::ScreamingGoatMilk:Use::GoatMilk;
            return fill(newItemStack("minecraft:milk_bucket"));
        }
        break;
    case Armadillo: {
        if (action==Brush && !baby) return Swing;
        static const int status=entityField("Armadillo.ARMADILLO_STATE");
        auto* state=e.get<std::string>(status);
        if (state && *state!="idle") return fallback();
        break;
    }
    case Bee:
        if (food && action==Flower) return feed();
        break;
    case Dolphin:
        if (tags&Fishes) return take();
        break;
    case Tadpole:
        if (food && !locked) {
            // 클라이언트의 올챙이는 먹인 만큼만 자란다. 잡을 때 양동이에 남는 값이다.
            int& age=growth[e.id].tadpoleAge;
            age+=int(float((24000-age)/20)*.1f)*20;
            return take();
        }
        if (dandelion()==Swing) return Swing;
        [[fallthrough]];
    case Fish: case Axolotl: case Salmon: case Tropical:
        if (action==WaterBucket) return bucketMob();
        break;
    case Sulfur:
        if (baby) {
            if (food && grows) return feed();
        } else {
            static const int fuse=entityField("SulfurCube.MAX_FUSE");
            if (meta<int>(e,fuse,-1)>=0) return fallback();
            const auto& body=wearing(e,"body");
            if (action==Shears && !body.empty()) return Swing;
            if (tags&Swallow) return body.item==held.item?fallback():take(Server);
            if (action==Bucket) return bucketMob();
        }
        break;
    case Pig: case Strider:
        if (!food && !riding && !sneak && equipped("saddle")) return Swing;
        break;
    case HappyGhast:
        if (!baby && (canEquip() || (!sneak && equipped("body")))) return Swing;
        break;
    case Nautilus:
        if (!baby) {
            if (tame && sneak) return Swing;
            if (food && injured()) {
                auto* nutrition=held.component("minecraft:food");
                heal(nutrition?2.f*float(nutrition->i32("nutrition")):1.f);
                return feed();
            }
            if (canEquip() || (tame && !food)) return Swing;
        }
        break;
    case Camel:
        if ((!baby && sneak) || canEquip()) return Swing;
        if (food) {
            if (injured() || grows) {
                heal(2);
                return take(Server);
            }
            return Server;
        }
        if (!baby && e.passengers.size()<2) return Consume;
        break;
    case SkeletonHorse: case Horse: case ZombieHorse: case PackHorse: case Llama: {
        if (kind==SkeletonHorse && !tame) return fallback();
        if (riding) break;
        if (tame && sneak && !baby) return Swing;
        if (baby && kind!=ZombieHorse && (action==Dandelion || entityItems[indexOf(inventory.hand(1-hand))][Action]==Dandelion)) break;
        if (!held.empty() && kind!=SkeletonHorse) {
            if (food) {
                int value=kind==Llama?(action==Wheat?2:action==Hay?10:0):item[HorseHealing];
                if (value && injured()) {
                    heal(float(value));
                    return take(Server);
                }
                return Server;
            }
            if (!tame) return Swing;
            if ((kind==PackHorse || kind==Llama) && action==Chest) {
                static const int chest=entityField("AbstractChestedHorse.DATA_ID_CHEST");
                if (!meta<bool>(e,chest)) {
                    change(e,chest,true);
                    return take();
                }
            }
        }
        if (!baby) {
            if (!canEquip()) equipBody();
            return Swing;
        }
        break;
    }
    case Cat:
        if (!tame && food) return Swing;
        if (tame && mine) {
            auto* dye=held.component("minecraft:dye");
            static const int collar=entityField("Cat.DATA_COLLAR_COLOR");
            if ((tags&CatDyes) && dye && dye->text!=wire::enumName("DyeColor",meta<int>(e,collar))) return Swing;
            if (!(tags&CatDyes) && food && injured()) return Swing;
            auto result=animal();
            return result==Pass?Swing:result;
        }
        break;
    case Wolf:
        if (tame && food && injured()) {
            auto* nutrition=held.component("minecraft:food");
            heal(nutrition?2.f*float(nutrition->i32("nutrition")):2.f);
            return feed();
        }
        if (tame && mine) {
            if (tags&WolfDyes) {
                static const int collar=entityField("Wolf.DATA_COLLAR_COLOR");
                auto* dye=held.component("minecraft:dye");
                if (dye && dye->text!=wire::enumName("DyeColor",meta<int>(e,collar))) {
                    for (int i=0;i<16;++i) if (wire::enumName("DyeColor",i)==dye->text) change(e,collar,i);
                    if constexpr (MC>=260400) feedback.use=Use::Dye;
                    return take();
                }
                if constexpr (MC>=260400) {  // 같은 색이면 앉고 일어선다
                    auto result=animal();
                    return result==Pass?Swing:result;
                }
            } else {
                if (!baby && equipBody()) return Swing;
                if ((meta<int>(e,tameFlags)&1) && equipped("body")) {
                    auto& armor=e.equipment.at("body");
                    auto* repair=armor.component("minecraft:repairable");
                    auto* damage=armor.component("minecraft:damage");
                    auto* limit=armor.component("minecraft:max_damage");
                    if (damage && damage->i32()>0 && limit && repair && includes(reg,"minecraft:item",repair->find("items"),id)) {
                        int value=std::max(0,damage->i32()-limit->i32()/8);
                        armor.components["minecraft:damage"]=numberTag(value);
                        ++e.looks;
                        return take();
                    }
                }
                auto result=animal();
                return result==Pass?Swing:result;
            }
        }
        break;
    case Ocelot: {
        static const int trusting=entityField("Ocelot.DATA_TRUSTING");
        if (food && !meta<bool>(e,trusting)) {
            if (auto* player=g.entities.find(g.playerId)) {
                double d2=0;
                for (int i=0;i<3;++i) {
                    double d=player->pos[i]-e.pos[i];
                    d2+=d*d;
                }
                if (d2<9) return feed();
            }
        }
        break;
    }
    case Panda: {
        static const int gene=entityField("Panda.MAIN_GENE_ID"), pose=entityField("Panda.DATA_ID_FLAGS");
        if (meta<int>(e,gene)==2 && g.weather.thunderLevel()>.9) {
            const auto* dimension=reg.value("minecraft:dimension_type",g.world.dimension().type);
            if (dimension && dimension->i32("has_skylight") && !dimension->i32("has_ceiling") &&
                g.world.dimension().name!="minecraft:the_end") return fallback();
        }
        if (meta<int>(e,pose)&16) {
            change(e,pose,meta<int>(e,pose)&~16);
            return Swing;
        }
        if (food) return grows?feed(Server):fallback();
        break;
    }
    case Parrot:
        if ((!tame && (tags&ParrotFood)) || (tags&Poison)) return feed();
        if (e.onGround && tame && mine) return Swing;
        break;
    }
    Result result=animal();
    return result==Pass?fallback():result;
}

}  // namespace mc
