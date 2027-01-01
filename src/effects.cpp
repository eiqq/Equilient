#include "effects.h"

#include "addons/addon_api.h"
#include "ambience.h"
#include "entity_look.h"
#include "entity_motion.h"
#include "entity_render.h"
#include "gen/packet_ids.h"
#include "mesher.h"
#include "rows.h"

#include <algorithm>

namespace mc {
namespace {
using PE = ParticleEngine;
using SS = SoundSource;
using motion::value;
namespace in = packets::play_in;

Int3 cell(const Double3& p) { return {mth::floor(p[0]), mth::floor(p[1]), mth::floor(p[2])}; }
BlockPos blockPos(Int3 p) { return {p[0],p[1],p[2]}; }
Double3 center(Int3 p) { return {p[0]+.5,p[1]+.5,p[2]+.5}; }
double squared(Double3 a, Double3 b) {
    double s = 0;
    for (int i = 0; i < 3; ++i) s += (a[i]-b[i])*(a[i]-b[i]);
    return s;
}
int delayOf(Double3 a, Double3 b) {
    const double d = squared(a,b);
    return d > 100 ? int(std::sqrt(d)/40*20) : 0;
}
std::int64_t nextLong(LegacyRandom& r) {
    const auto hi = std::uint64_t(r.nextInt()) << 32;
    return std::int64_t(hi + std::uint64_t(r.nextInt()));
}

struct EffectType {
    bool special = false, player = false, living = false, raider = false, boat = false;
    int baby = -1, item = -1;
    explicit EffectType(const EntityType& type) {
        const std::string_view n = std::string_view(type.name).substr(10);
        player = n == "player";
        constexpr std::string_view animated[] = {
            "area_effect_cloud","arrow","spectral_arrow","trident","fireball","small_fireball","dragon_fireball",
            "wither_skull","wind_charge","breeze_wind_charge","snowball","ice_ball","egg","ender_pearl","experience_bottle",
            "splash_potion","lingering_potion","firework_rocket","shulker_bullet","eye_of_ender","llama_spit",
            "evoker_fangs","tnt","tnt_minecart","furnace_minecart","enderman","endermite","blaze","glow_squid",
            "dolphin","guardian","elder_guardian","phantom","slime","magma_cube","sulfur_cube","ravager",
            "bee","wolf","evoker","illusioner","ominous_item_spawner","ender_dragon","wither","breeze",
            "warden","sniffer","nautilus","zombie_nautilus","panda","lightning_bolt"
        };
        special = std::find(std::begin(animated),std::end(animated),n) != std::end(animated);
        for (int i=0; i<int(type.fields.size()); ++i) {
            const auto& f = type.fields[i];
            if (f.name=="LivingEntity.DATA_HEALTH_ID") living=true;
            if (f.name=="AbstractBoat.DATA_ID_BUBBLE_TIME") boat=true;
            if (f.name.find(".DATA_BABY_ID")!=std::string::npos) baby=i;
            if (f.name=="ThrowableItemProjectile.DATA_ITEM_STACK" || f.name=="FireworkRocketEntity.DATA_ID_FIREWORKS_ITEM" ||
                f.name=="ItemEntity.DATA_ITEM") item=i;
        }
    }
};
struct EffectAge {
    int counter=0, last=-1, hurt=0, stamp=0;
    float shake=-1;
    std::string pose;
    bool ground=false, wet=false;
};
struct BlockEmitter {
    Int3 pos{};
    PE::BlockTick tick;
    int revision=-1, ring=-1;
    std::int64_t lastRing=-100;
};

void fireworks(PE::Entity& out) {
    const auto* data=out.item.component("minecraft:fireworks");
    const auto* list=data ? data->find("explosions") : nullptr;
    if (!list) return;
    for (const Nbt& ex : list->list) {
        auto& fire=out.fireworks.emplace_back();
        constexpr std::string_view shapes[]{"small_ball","large_ball","star","creeper","burst"};
        const auto name=ex.string("shape");
        for (int i=0; i<5; ++i) if (name==shapes[i]) fire.shape=i;
        fire.trail=ex.i32("has_trail")!=0;
        fire.twinkle=ex.i32("has_twinkle")!=0;
        const auto colors=[&](const char* key,std::vector<int>& dst) {
            if (auto c=ex.find(key)) {
                for (const auto& n:c->list) dst.push_back(n.i32());
                for (auto n:c->numbers) dst.push_back(int(n));
            }
        };
        colors("colors",fire.colors);
        colors("fade_colors",fire.fade);
    }
}

}  // namespace

namespace effect_biome {
bool rain(const Game&, Int3, int);
int tint(const Game&, const std::vector<BiomeTint>&, int, Int3, int);
}
namespace effect_blocks {
void update(const Game&,const BlockEntity&,PE&,PE::BlockTick&,bool);
std::optional<std::vector<int>> vault(const Game&,Int3);
int uuidOf(const Nbt& n, const Entities& entities) {
    if (n.numbers.size()!=4) return -1;
    Uuid u{};
    for (int i=0; i<16; ++i) u[i]=std::uint8_t(n.numbers[i/4]>>(24-8*(i%4)));
    int result=-1;
    entities.each([&](const Entity& e){ if (e.uuid==u) result=e.id; });
    return result;
}
}  // namespace effect_blocks

struct Effects::Binding {
    struct Fields {
        const int shared=entityField("Entity.DATA_SHARED_FLAGS_ID");
        const int silent=entityField("Entity.DATA_SILENT");
        const int pose=entityField("Entity.DATA_POSE");
        const int health=entityField("LivingEntity.DATA_HEALTH_ID");
        const int hand=entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS");
        const int effect=entityField("LivingEntity.DATA_EFFECT_PARTICLES");
        const int ambient=entityField("LivingEntity.DATA_EFFECT_AMBIENCE_ID");
        const int cloudWaiting=entityField("AreaEffectCloud.DATA_WAITING");
        const int cloudParticle=entityField("AreaEffectCloud.DATA_PARTICLE");
        const int arrowFlags=entityField("AbstractArrow.ID_FLAGS");
        const int ground=entityField("AbstractArrow.IN_GROUND");
        const int color=entityField("Arrow.ID_EFFECT_COLOR");
        const int fuel=entityField("MinecartFurnace.DATA_ID_FUEL");
        const int moving=entityField("Guardian.DATA_ID_MOVING");
        const int target=entityField("Guardian.DATA_ID_ATTACK_TARGET");
        const int bee=entityField("Bee.DATA_FLAGS_ID");
        const int spell=entityField("SpellcasterIllager.DATA_SPELL_CASTING_ID");
        const int sneeze=entityField("Panda.SNEEZE_COUNTER");
        const int eat=entityField("Panda.EAT_COUNTER");
        const int invulnerable=entityField("WitherBoss.DATA_ID_INV");
        const int phase=entityField("EnderDragon.DATA_PHASE");
        const int sniffer=entityField("Sniffer.DATA_STATE");
    } fields;
    Effects& owner;
    Game& g;
    PE& pe;
    Ambience ambient;
    LegacyRandom animation;
    PE::Callbacks original;
    std::vector<EffectType> types;
    std::vector<std::uint8_t> burns, blockKinds;
    std::vector<int> spell;
    std::unordered_map<int,EffectAge> ages;
    std::vector<int> players;
    std::vector<BlockEmitter> emitters;
    std::vector<std::pair<int,Int3>> pending;
    std::optional<EntityModel> guardian;
    bool playerTicked=false;
    std::vector<BiomeTint> tints;
    const EntityModels* models = nullptr;
    EntityCallbacks draw;
    Features* features = nullptr;
    const Camera* camera = nullptr;
    float partial = 0;
    const Entity* current = nullptr;
    int epoch=-1, tickId=0, darken=0, blend=2;
    int seaLevel=63;
    std::vector<unsigned short> soundIndex;
    std::function<int(int,Int3,bool)> baseTint;
    bool animate=false, bubble=false, eventPacket=false;
    int soundPacket=-1;
    int column=-1;

    Binding(Effects& fx, std::int64_t seed, const std::filesystem::path& data)
        : owner(fx), g(fx.game), pe(fx.particles), ambient(g,fx.sound,seed), animation(seed) {
        Rows table(data/"effect_properties.tsv");
        if (!table) throw std::runtime_error("effect_properties.tsv 읽기 실패");
        burns.resize(g.blocks.size());
        int id, n;
        char tag;
        while (table >> tag >> id >> n) {
            if (tag=='F') burns.at(id)=std::uint8_t(n);
            if (tag=='S') {
                if (int(spell.size())<=id) spell.resize(id+1,-1);
                spell[id]=n;
            }
        }
        const int count=g.registries.size("minecraft:entity_type");
        types.reserve(count);
        for (int i=0; i<count; ++i) types.emplace_back(entityType(i));
        column=g.registries.id("minecraft:block","bubble_column");
        blockKinds.resize(g.blocks.types.size());
        for (const char* name:{"campfire","soul_campfire","spawner","trial_spawner","vault","conduit","bell","potent_sulfur"}) {
            const int i=g.registries.id("minecraft:block",name);
            if (i>=0) blockKinds.at(i)=1;
        }
        ambient.levelRandom=&pe.levelRandom();
        ambient.onSound=[this](const SoundRequest& s){ if (owner.onSound) owner.onSound(s); };
        // property 안에 모든 블록 상태의 문자열이 들어 있어 연결할 때 복제하지 않는다.
        original=std::move(pe.cb);
        try {
            if (original.blocks==&g.blocks) pe.cb.property=std::move(original.property);
            PE::Callbacks active=original;
            if (original.blocks==&g.blocks) active.property=std::move(pe.cb.property);
            pe.cb=std::move(active);
            if (pe.cb.blocks!=&g.blocks) pe.bindBlocks(g.blocks,data/"block_states.tsv");
            callbacks();
        } catch (...) {
            restore();
            throw;
        }
    }

    void restore() {
        if (original.blocks==&g.blocks) original.property=std::move(pe.cb.property);
        pe.cb=std::move(original);
    }

    ~Binding() { restore(); }

    void callbacks();
    void particleSound(std::string id, Double3 p, float volume, float pitch, bool delay, std::int64_t seed);
    void refresh(Int3 pos);
    void chunk(int x,int z,bool unload=false);
    void tickBlocks();
    void tickEntity(const Entity& e);
    void special(const Entity& e, PE::Entity& out);
    std::optional<PE::Entity> entity(int id);
    ItemStack equipment(int id,const std::string& slot) const;
    void packet(int packet, Reader r);
    void pickup(EntityView& view, Double3 offset) const;
    int tint(int s, Int3 p, bool falling) const;
    mutable std::tuple<int, int, int, int, int, std::int64_t> tinted{-1, 0, 0, 0, 0, 0};
    mutable int tintedColor = -1;
};

int Effects::Binding::tint(int s, Int3 p, bool falling) const {
    if (s<0 || s>=g.blocks.size()) return -1;
    if (g.world.dyes && !falling)  // 잔디 블록에서 튀는 것은 흙이다 (effect_biome::tint)
        if (const BlockDye dye=(*g.world.dyes)[std::size_t(s)]; dye.color && g.blocks.type(s).name!="minecraft:grass_block") return int(dye.color);
    if (!tints.empty() && !g.blocks.tints(g.blocks[s].tint).empty()) {
        // 블록 하나가 부서지면 같은 자리의 입자 수십 개가 같은 색을 묻는다. 혼합 반경 7이면 한 번에 225칸을 섞는다 (바닐라는 BlockTintCache)
        const std::tuple key{s, p[0], p[1], p[2], blend, g.clocks.gameTime};
        if (key != tinted) tinted = key, tintedColor = effect_biome::tint(g,tints,s,p,blend);
        return tintedColor;
    }
    return baseTint(s,p,falling);
}

void Effects::Binding::pickup(EntityView& view, Double3 offset) const {
    if (!models || !features || !camera) return;
    view.prevPos=view.pos=offset;
    view.camera={};
    if constexpr (MC >= 260400) {  // ItemPickupParticleGroup: 그림자를 날아가는 자리에서 다시 구하므로 세계의 자리가 있어야 한다
        view.camera=camera->position;
        for (int i=0;i<3;++i) view.prevPos[i]=view.pos[i]=offset[i]+camera->position[i];
    }
    view.cameraRotation=camera->rotation;
    view.partialTick=partial;
    renderEntity(*models,view,features,draw);
}

void Effects::Binding::callbacks() {
    auto& cb=pe.cb;
    cb.block=[this](Int3 p){ return g.world.block(p[0],p[1],p[2]); };
    cb.worldSurface=[this](int x,int z){
        const auto& d=g.world.dimension();
        if (g.world.loaded(x>>4,z>>4))
            for (int y=d.minY+d.height-1;y>=d.minY;--y) {
                if (g.world.empty({x>>4,y>>4,z>>4})) y &= ~15;
                else if (!g.blocks[g.world.block(x,y,z)].is(BlockFacts::Air)) return y+1;
            }
        return d.minY;
    };
    cb.rainHeight=[this](int x,int z){
        const int y=g.world.rainHeight(x,z);
        return y>g.world.dimension().minY ? y : -1000000;
    };
    cb.raining=[this](Int3 p) {
        if (animate && (g.weather.seen(g.tweaks).rainLevel()<=.2 || g.world.rainHeight(p[0],p[2])>p[1])) return false;
        return g.world.loaded(p[0]>>4,p[2]>>4) && effect_biome::rain(g,p,seaLevel);
    };
    cb.light=[this](Int3 p) {
        const auto [x,y,z]=p;
        if (!g.world.loaded(x>>4,z>>4)) return 15728640;
        const auto& b=g.blocks[g.world.block(x,y,z)];
        return b.is(BlockFacts::Emissive)? kFullBright :
            (g.world.skyLight(x,y,z)<<20)|(std::max(g.world.blockLight(x,y,z),int(b.lightEmission))<<4);
    };
    cb.brightness=[this](Int3 p){
        return std::max(g.world.skyLight(p[0],p[1],p[2])-darken,g.world.blockLight(p[0],p[1],p[2]));
    };
    cb.tag=[this](int s,std::string tag){ return g.registries.tagged("minecraft:block",tag,g.blocks[s].block); };
    cb.burnable=[this](int s){ return burns[s]!=0; };
    baseTint=std::move(cb.tint);
    cb.tint=[this](int s,Int3 p,bool falling){ return tint(s,p,falling); };
    cb.evaporates=[this](Int3 p){ return ambient.evaporates(p); };
    cb.creaking=[this](Int3 p){ return ambient.creaking(p); };
    cb.fireflySounds=[this](Int3 p){ return ambient.fireflySounds(p); };
    cb.ambient=[this](Int3 p){ return ambient.ambient(p); };
    cb.dripstone=[this](Int3 p){ return ambient.dripstone(p); };
    cb.vault=[this](Int3 p){ return effect_blocks::vault(g,p); };
    cb.entity=[this](int id){ return entity(id); };
    cb.equipment=[this](int id,const std::string& slot){ return equipment(id,slot); };
    cb.nearestPlayer=[this](Double3 p,double range) {
        double best=range<0 ? HUGE_VAL : range*range;
        int id=-1;
        for (int i:players) if (const auto* e=g.entities.find(i)) {
            double d=squared(e->pos,p);
            if (d<best) best=d,id=i;
        }
        return entity(id);
    };
    cb.scoping=[this](Double3 p){
        const auto* a=owner.play;
        return a && a->usingItem() && a->activeItem().item=="minecraft:spyglass" &&
            g.cameraEntity()==g.entities.find(g.playerId) && squared(pe.camera,p)<=9;
    };
    // 기체 통과·충돌·시야는 엔진이 연결된 모양과 현재 카메라로 계산한다.
    cb.soundSeed=[this]() -> std::int64_t {
        if (soundPacket==in::GAME_EVENT) return owner.nextSeed();
        // 원격 소리는 ClientLevel의 재생 조건을 확인한 뒤에만 월드 난수를 쓴다.
        return current && current->id!=g.playerId ? 0 : original.soundSeed ? original.soundSeed() : 0;
    };
    cb.sound=[this](std::string id, Double3 p,float v,float pitch,bool delay,std::int64_t seed) {
        particleSound(std::move(id),p,v,pitch,delay,seed);
    };
    cb.blockSound=[this](int s,Int3 p,bool hit) {
        const auto& b=owner.blockSound(s);
        if (current && entityType(current->type).name=="minecraft:sniffer")
            owner.emit(b.hit,SS::NEUTRAL,current->pos,.5f,.5f);
        else if (hit) {
            SoundRequest req;
            req.id=b.hit; req.position=center(p); req.source=SS::BLOCKS; req.seed=owner.nextSeed();
            req.volume=(b.volume+1)/8; req.pitch=b.pitch*.5f;
            owner.start(std::move(req));
        } else owner.emit(b.destroy,SS::BLOCKS,center(p),(b.volume+1)/2,b.pitch*.8f);
    };
    cb.capturePickup=[this](int id)->PE::DrawPickup {
        if (original.capturePickup) return original.capturePickup(id);
        const Entity* e=g.entities.find(id);
        if (!e || !models) return {};
        const auto look=addons::Controls::look ? std::make_shared<const EntityLook>(addons::Controls::look(g,*e)) : nullptr;  // 감춘 것과 그림자가 주울 때만 나타나지 않게
        if (look && look->has(EntityLook::Hidden)) return {};
        auto v=std::make_shared<EntityView>();
        mc::tick(*v,*e);
        v->look=look.get();
        v->glowing=false;  // ItemPickupParticle: outlineColor = 0
        v->light=pe.cb.light(cell(e->pos));
        if constexpr (MC < 260400) v->shadowFrom={e->pos,camera?squared(e->pos,camera->position):0};  // ItemPickupParticle: 그림자는 줍는 순간의 것이 따라간다
        return [this,v,look](Double3 p){ pickup(*v,p); };
    };
    cb.pickupModel=[this](int id,Double3 p){
        if (original.pickupModel) original.pickupModel(id,p);
        else if (auto f=pe.cb.capturePickup(id)) f(p);
    };
    cb.guardian=[this](const Mat4& m,std::uint32_t color){
        if (original.guardian) return original.guardian(m,color);
        if (!models || !draw.texture || !features || !camera) return;
        RenderType type;
        type.texture=draw.texture("minecraft:textures/entity/guardian/guardian_elder.png");
        type.pipeline="entity_translucent";
        EntityPose pose;
        pose.pose=m;
        pose.normal=Mat4::rotation(camera->rotation);
        for (int i=0;i<3;++i) for (int j=0;j<3;++j) pose.normal.m[i*4+j]=m.m[i*4+j]/.42553192f;
        auto& out=features->submit(Features::TranslucentModels,Features::Model,distanceSqOf(m)).vertices(type);
        if (!guardian) guardian=models->bake("elder_guardian");
        guardian->render(out,pose,kFullBright,kNoOverlay,color);
    };
}

void Effects::Binding::particleSound(std::string id, Double3 p, float volume, float pitch, bool delay, std::int64_t seed) {
    // 음표 블록은 난수와 입자만 로컬에서 처리한다. 소리는 서버의 SOUND 패킷으로 온다.
    if (soundPacket==in::BLOCK_EVENT) return;
    SS src=SS::BLOCKS;
    if (current) {
        src=owner.entitySource(current->type);
        // Entity.playSound(null, ...)은 서버에서만 전달된다. playLocalSound는 여기서 직접 낸다.
        if (current->id!=g.playerId && ((!bubble && id.find(".splash")!=std::string::npos) || id=="minecraft:entity.panda.eat" ||
            id=="minecraft:entity.panda.sneeze" || id=="minecraft:entity.generic.eat" || id=="minecraft:entity.generic.drink")) return;
        if (current->id!=g.playerId && original.soundSeed) seed=original.soundSeed();
    }
    const auto name=std::string_view(id).substr(id.compare(0,10,"minecraft:")==0?10:0);
    if (name=="entity.item.pickup" || name=="entity.experience_orb.pickup" ||
        name=="item.brush.brushing.sand.complete" || name=="item.brush.brushing.gravel.complete") src=SS::PLAYERS;
    else if (name=="weather.rain" || name=="weather.rain.above") src=SS::WEATHER;
    else if (name=="entity.splash_potion.break") src=SS::NEUTRAL;
    else if (name=="entity.elder_guardian.curse" || name=="entity.ender_dragon.growl" ||
             name=="entity.dragon_fireball.explode" || name=="entity.phantom.flap") src=SS::HOSTILE;
    else if (name=="block.firefly_bush.idle" || name=="block.eyeblossom.idle" || name=="block.sand.idle" ||
             name=="block.dry_grass.ambient" || name=="block.deadbush.idle" || name=="block.poplar_leaves.ambient" ||
             name=="block.pale_hanging_moss.idle" || name=="block.potent_sulfur.noxious_gas" ||
             name=="block.ice.ambient" || name=="block.ice_crystal.ambient" ||
             name.substr(0,23)=="entity.firework_rocket.") src=SS::AMBIENT;
    SoundRequest s;
    if (name=="block.dry_grass.ambient") {
        auto* player=g.entities.find(g.playerId);
        if (!player || value<bool>(*player,fields.silent)) return;
        p=player->pos;
        s.entity=[gamePtr=&g,id=player->id,uuid=player->uuid,silent=fields.silent]() -> std::optional<Double3> {
            const auto* e=gamePtr->entities.find(id);
            if (!e || e->uuid!=uuid || value<bool>(*e,silent)) return {};
            return e->pos;
        };
    }
    s.id=std::move(id); s.source=src; s.volume=volume; s.pitch=pitch; s.position=p; s.seed=seed;
    owner.start(std::move(s),delay ? delayOf(p,pe.camera) : 0);
}

ItemStack Effects::Binding::equipment(int id,const std::string& slot) const {
    if (id==g.playerId && owner.play) {
        const auto& inv=owner.play->inventory;
        if (slot=="mainhand" || slot=="offhand") return inv.hand(slot=="offhand");
        constexpr std::string_view armor[]{"feet","legs","chest","head"};
        for (int i=0;i<4;++i) if (slot==armor[i]) return inv.item(36+i);
    }
    if (auto* e=g.entities.find(id)) {
        const auto it=e->equipment.find(slot);
        if (it!=e->equipment.end()) return it->second;
    }
    return {};
}

std::optional<PE::Entity> Effects::Binding::entity(int id) {
    auto* e=g.entities.find(id);
    if (!e) return {};
    const auto& t=types[e->type];
    auto size=motion::size(*e);
    PE::Entity out;
    out.type=entityType(e->type).name;
    out.pos=e->pos; out.prev=e->old; out.vel=e->motion;
    out.width=size.width; out.height=size.height; out.eyeHeight=size.eyeHeight;
    out.scale=e->scale(); out.yaw=e->yRot; out.pitch=e->xRot; out.bodyYaw=e->bodyYRot;
    out.age=e->age; out.gameTime=int(e->gameTime); out.random=&e->random;
    out.inWater=e->inWater; out.inLava=e->inLava; out.onGround=e->onGround; out.passenger=e->rides();
    if (!e->passengers.empty() && motion::controlled(*e,g.entities)) out.controllingPassenger=e->passengers.front();
    const int f=value<int>(*e,fields.shared);
    out.silent=value<bool>(*e,fields.silent); out.sprinting=(f&8)!=0; out.invisible=(f&32)!=0; out.onFire=(f&1)!=0; out.crouching=(f&2)!=0;
    out.baby=t.baby>=0 && value<bool>(*e,t.baby);
    out.raider=t.raider;
    if (t.item>=0) if (const auto* item=e->get<ItemStack>(t.item)) out.item=*item;
    if (t.player) {
        const auto* info=g.infoOf(*e);
        out.spectator=id==g.playerId? g.spectator() : info && info->gameMode==3;
        if (id==g.playerId) {
            owner.localMotion(&out);
            if (!owner.consumingItem().empty()) out.item=owner.consumingItem();
        }
    }
    if (t.living) {
        out.alive=value<float>(*e,fields.health,1)>0;
        out.ambient=value<bool>(*e,fields.ambient);
        if (const auto* effects=e->get<std::vector<Particle>>(fields.effect)) out.effects=*effects;
        const int hand=value<int>(*e,fields.hand);
        if ((hand&1) && id!=g.playerId) {
            out.item=equipment(id,(hand&2)?"offhand":"mainhand");
            if (const auto* c=out.item.component("minecraft:consumable")) {
                out.action="use_item";
                out.state=int(float(c->number("consume_seconds",1.6))*20)-std::max(0,e->useTicks-1);
            }
        }
    }
    if (bubble && t.boat) out.action="above_bubble_column";
    if (t.special) special(*e,out);
    if (const auto it=ages.find(id);it!=ages.end()) {
        const auto& a=it->second;
        out.enteredWater=current==e && id!=g.playerId && e->age>1 && e->inWater && !a.wet;
#if MC >= 260400  // AreaEffectCloud.doWaterSplashEffect 와 ExperienceOrb.onEnterFluid 는 비어 있다
        if (out.type=="minecraft:area_effect_cloud" || out.type=="minecraft:experience_orb") out.enteredWater=false;
        out.waterTop=e->waterTop;
#endif
        out.landed=e->onGround && !a.ground;
    }
    return out;
}

void Effects::Binding::special(const Entity& e, PE::Entity& out) {
    const auto name=std::string_view(out.type).substr(10);
    const auto it=ages.find(e.id);
    const EffectAge* age=it==ages.end()?nullptr:&it->second;
    if (name=="area_effect_cloud") {
        if (value<bool>(e,fields.cloudWaiting)) out.action="waiting";
        if (auto p=e.get<Particle>(fields.cloudParticle)) out.effects.push_back(*p);
    } else if (name=="arrow" || name=="spectral_arrow" || name=="trident") {
        out.critical=(value<int>(e,fields.arrowFlags)&1)!=0;
        out.inGround=value<bool>(e,fields.ground); out.state=e.inGroundTime;
        if (name=="arrow") out.color=value<int>(e,fields.color,-1);
    } else if (name=="firework_rocket") {
        if (eventPacket && current==&e) fireworks(out);
    } else if (name=="furnace_minecart") out.charged=value<bool>(e,fields.fuel);
    else if (name=="evoker_fangs" || name=="tnt_minecart" || name=="ravager") out.state=age?age->counter:0;
    else if (name=="guardian" || name=="elder_guardian") {
        out.charged=value<bool>(e,fields.moving);
        const int target=value<int>(e,fields.target);
        out.target=target ? target : -1;
        out.state=age?age->counter:0;
    } else if (name=="bee") out.charged=(value<int>(e,fields.bee)&8)!=0;
    else if (name=="wolf" && age) {
        out.shaking=age->shake>=0;
        out.shakeAnim=age->shake;
    } else if (name=="evoker" || name=="illusioner") {
        const int index=value<int>(e,fields.spell);
        if (index>0 && index<int(spell.size())) out.color=spell[index];
        if (name=="illusioner" && age) out.state=age->counter;
    } else if (name=="panda") {
        if (value<int>(e,fields.sneeze)>0) out.action="sneezing",out.state=value<int>(e,fields.sneeze);
        else if (value<int>(e,fields.eat)>0) {
            out.action="eating"; out.state=value<int>(e,fields.eat);
            out.item=equipment(e.id,"mainhand");
        }
    } else if (name=="wither") {
        out.state=value<int>(e,fields.invulnerable);
        out.charged=value<float>(e,fields.health)<=e.attribute("minecraft:max_health",300)*.5;
    } else if (age && (name=="sniffer" || name=="warden" || name=="breeze" || name=="ender_dragon")) {
        out.action=age->pose; out.state=age->counter;
    }
}

// 달리기 입자와 지속 효과의 위치·속도는 물에 들어가기 전의 값이다.
void Effects::playerParticles(Entity& e) {
    auto& b=*binding;
    b.playerTicked=true;
    const auto* fx=e.get<std::vector<Particle>>(b.fields.effect);
    if (!localMotion() && (!fx || fx->empty())) return;
    b.current=&e;
    particles.entityTick(e.id,e.random);
    b.current=nullptr;
}

void Effects::Binding::tickEntity(const Entity& e) {
    const auto& type=types[e.type];
    if (type.player) {
        const auto* info=g.infoOf(e);
        const bool spectator=e.id==g.playerId?g.spectator():info && info->gameMode==3;
        if (!spectator && value<float>(e,fields.health)>0) players.push_back(e.id);
    }
    owner.entitySounds(e);
    if (playerTicked && e.id==g.playerId) return;
    // 보트의 기포는 수면에 닿은 칸마다 따로 추첨한다.
    if (type.boat && e.boatStatus!=1 && e.boatStatus!=2) {
        const auto size=motion::size(e);
        const double half=size.width*.5-1e-5;
        const int low=mth::floor(e.pos[1]+1e-5), high=mth::floor(e.pos[1]+size.height-1e-5);
        for (int y=low;y<=high;++y) for (int z=mth::floor(e.pos[2]-half);z<=mth::floor(e.pos[2]+half);++z)
            for (int x=mth::floor(e.pos[0]-half);x<=mth::floor(e.pos[0]+half);++x) {
                if (g.blocks[g.world.block(x,y,z)].block!=column) continue;
                const auto& above=g.blocks[g.world.block(x,y+1,z)];
                if (above.fluid!=Fluid::None || !g.blocks.shape(above.collision).empty()) continue;
                current=&e; bubble=true;
                pe.entityTick(e.id,g.entities.find(e.id)->random);
                current=nullptr; bubble=false;
            }
    }
    // 대다수는 공유 플래그와 효과 목록의 길이만 보면 끝난다.
    const auto* fx=type.living ? e.get<std::vector<Particle>>(fields.effect) : nullptr;
    const bool passive=!type.special && !(value<int>(e,fields.shared)&8) && !(e.id==g.playerId && owner.localMotion()) && (!fx || fx->empty()) &&
        !(type.living && e.id!=g.playerId && (value<int>(e,fields.hand)&1));
    if (passive && (!e.inWater || e.id==g.playerId)) return;
    auto& a=ages[e.id];
    if (a.stamp+1!=tickId) a.wet=false;
    a.stamp=tickId;
    if (passive && a.wet) return;
    const auto name=std::string_view(entityType(e.type).name).substr(10);
    auto& rng=g.entities.find(e.id)->random;
    if (e.bolt && e.age==1 && e.bolt->thunder>0) ambient.lightning(e);
    if (name=="guardian" || name=="elder_guardian") {
        int id=value<int>(e,fields.target);
        if (id!=a.last) a.counter=0,a.last=id;
        if (id && a.counter<(name=="guardian"?80:60)) ++a.counter;
    } else if (name=="wolf" && a.shake>=0) {
        if (a.shake>=2) a.shake=-1;
        else a.shake+=.05f;
    } else if (name=="breeze" || name=="warden" || name=="sniffer" || name=="ender_dragon") {
        std::string_view pose;
        if (name=="ender_dragon") {
            const int phase=value<int>(e,fields.phase);
            if (value<float>(e,fields.health)<=0) pose="dead";
            else if (phase==3) pose="landing";
            else if (phase==5) pose="sitting_flaming";
            else if (phase==9) pose="dying";
        } else if (const auto* v=e.get<std::string>(name=="sniffer"?fields.sniffer:fields.pose)) pose=*v;
        if (pose!=a.pose) a.pose=pose,a.counter=0;
        else if (a.counter<100000) ++a.counter;
    } else if (name=="illusioner" && e.hurtSerial!=a.hurt) {
        a.hurt=e.hurtSerial; a.counter=10;
    } else if ((name=="evoker_fangs" || name=="tnt_minecart" || name=="ravager" || name=="illusioner") && a.counter>0) --a.counter;
    current=&e;
    pe.entityTick(e.id,rng);
    current=nullptr;
    a.ground=e.onGround; a.wet=e.inWater;
}

// 청크가 도착하거나 블록이 바뀔 때만 입자를 낼 수 있는 자리를 등록한다.
void Effects::predictedBlock(Int3 p,int state) {
    auto& b=*binding;
    if (!b.blockKinds[game.blocks[state].block]) return;
    b.refresh(p);
    if (play && game.world.loaded(p[0]>>4,p[2]>>4)) b.pending.emplace_back(play->sequence(),p);
}

void Effects::Binding::refresh(Int3 p) {
    if (!blockKinds[g.blocks[pe.cb.block(p)].block] || !g.world.blockEntity(blockPos(p))) return;
    if (std::none_of(emitters.begin(),emitters.end(),[&](const auto& b){return b.pos==p;}))
        emitters.emplace_back().pos=p;
}

void Effects::Binding::chunk(int x,int z,bool unload) {
    emitters.erase(std::remove_if(emitters.begin(),emitters.end(),[&](const auto& b){
        return (b.pos[0]>>4)==x && (b.pos[2]>>4)==z;
    }),emitters.end());
    if (unload) return;
    if (const auto* all=g.world.blockEntities(x,z)) for (const auto& entry:*all) {
        const auto p=entry.second.pos;
        if (blockKinds[g.blocks[g.world.block(p.x,p.y,p.z)].block]) emitters.emplace_back().pos={p.x,p.y,p.z};
    }
}

void Effects::Binding::tickBlocks() {
    for (const auto& event:g.blockEvents) if (event.block=="minecraft:bell" && event.b0==1)
        for (auto& b:emitters) if (b.pos==event.position) {
            b.ring=0;
            b.tick.resonance=-1;
            if (g.clocks.gameTime-b.lastRing>60) {
                b.lastRing=g.clocks.gameTime;
                b.tick.nearby.clear();
                g.entities.each([&](const Entity& e) {
                    if (!types[e.type].living) return;
                    auto size=motion::size(e);
                    if (e.pos[1]<b.pos[1]+49 && e.pos[1]+size.height>b.pos[1]-48 &&
                        std::abs(e.pos[0]-(b.pos[0]+.5))<48.5+size.width/2 && std::abs(e.pos[2]-(b.pos[2]+.5))<48.5+size.width/2)
                        b.tick.nearby.push_back(e.id);
                });
            }
        }
    emitters.erase(std::remove_if(emitters.begin(),emitters.end(),[this](BlockEmitter& b) {
        const auto* be=g.world.blockEntity(blockPos(b.pos));
        if (!be || !blockKinds[g.blocks[pe.cb.block(b.pos)].block]) return true;
        auto& t=b.tick;
        t.time=g.clocks.gameTime-1;
        ++t.age;
        if (b.ring>=0 && ++b.ring>=50) b.ring=-1;
        if (b.ring>=5 && t.resonance<0) for (int id:t.nearby) {
            const auto* e=g.entities.find(id);
            if (e && types[e->type].raider && value<float>(*e,fields.health)>0 && squared(e->pos,center(b.pos))<1024) {
                t.resonance=0;
                break;
            }
        }
        effect_blocks::update(g,*be,pe,t,b.revision!=be->revision);
        b.revision=be->revision;
        pe.blockEntityTick(b.pos,t);
        if (t.resonance>=0 && t.resonance<=40) ++t.resonance;
        return false;
    }),emitters.end());
}

void Effects::Binding::packet(int packetId, Reader r) {
    switch (packetId) {
    case in::LOGIN: seaLevel=packet::Login::read(r,g.registries).spawn.seaLevel; break;
    case in::RESPAWN: seaLevel=packet::Respawn::read(r,g.registries).spawn.seaLevel; break;
    case in::LEVEL_CHUNK_WITH_LIGHT: {
        const int x=r.i32(), z=r.i32();
        chunk(x,z);
        break;
    }
    case in::FORGET_LEVEL_CHUNK: {
        const auto p=r.i64();
        chunk(int(p),int(p>>32),true);
        break;
    }
    case in::BLOCK_EVENT: {
        const auto p=wire::blockPos(r);
        r.u8(); r.u8();
        const int block=r.varint();
        if (g.registries.name("minecraft:block",block)!="minecraft:note_block") break;
        const int state=pe.cb.block(p);
        if (g.blocks[state].block!=block || pe.cb.property(state,"instrument")!="custom_head") break;
        const auto* skull=g.world.blockEntity({p[0],p[1]+1,p[2]});
        if (skull && !skull->data.string("note_block_sound").empty()) nextLong(pe.levelRandom());
        break;
    }
    case in::BLOCK_CHANGED_ACK: {
        const int ack=r.varint();
        // 예측이 거절돼 되살아난 블록은 승인 패킷을 처리한 뒤에야 보인다.
        pending.erase(std::remove_if(pending.begin(),pending.end(),[&](const auto& entry) {
            refresh(entry.second);
            return entry.first<=ack;
        }),pending.end());
        break;
    }
    case in::BLOCK_ENTITY_DATA: refresh(wire::blockPos(r)); break;
    case in::BLOCK_UPDATE: {
        const auto p=wire::blockPos(r);
        const int state=r.varint();
        if (state>=0 && state<g.blocks.size() && blockKinds[g.blocks[state].block]) {
            if (pe.cb.block(p)!=state) owner.predictedBlock(p,state);
            else refresh(p);
        }
        break;
    }
    case in::SECTION_BLOCKS_UPDATE: {
        const auto section=SectionPos::of(r.i64());
        for (int n=r.varint(); n>0; --n) {
            const auto v=wire::varlong(r);
            if ((v>>12)>=0 && (v>>12)<g.blocks.size() && blockKinds[g.blocks[int(v>>12)].block]) {
                const Int3 p{section.x*16+int(v>>8&15),section.y*16+int(v&15),section.z*16+int(v>>4&15)};
                if (pe.cb.block(p)!=int(v>>12)) owner.predictedBlock(p,int(v>>12));
                else refresh(p);
            }
        }
        break;
    }
    case in::ADD_ENTITY: {
        const int id=r.varint();
        ages.erase(id);
        if (auto* e=g.entities.find(id);e && entityType(e->type).name=="minecraft:llama_spit") pe.entityTick(id,e->random);
        break;
    }
    case in::REMOVE_ENTITIES:
        for (int n=r.varint(); n>0; --n) ages.erase(r.varint());
        break;
    case in::ENTITY_EVENT: {
        const int id=r.i32(), event=r.u8();
        current=g.entities.find(id);
        eventPacket=true;
        if (!current) break;
        if (event==8) ages[id].shake=0;
        else if (event==56) ages[id].shake=-1;
        else if (event==39) ages[id].counter=40;
        else if (event==70) ages[id].counter=80;
        else if (event==4 && entityType(current->type).name=="minecraft:evoker_fangs") ages[id].counter=22;
        break;
    }
    case in::UPDATE_TAGS:
        for (int i=0;i<int(types.size());++i) types[i].raider=g.registries.tagged("minecraft:entity_type","raiders",i);
        break;
    default: break;
    }
}

Effects::Effects(Game& g, PE& p, SoundEngine& s, const Interaction* interactionSource,
                 const std::filesystem::path& data, std::int64_t seed)
    : game(g), sound(s), particles(p), play(interactionSource), soundRandom(seed) {
    const auto read=[&](const char* file,bool byState) {
        Rows input(data/file);
        if (!input) throw ProtocolError(file);
#if MC >= 260400
        for (std::string line;getline(input,line);) {
            Rows row{std::string_view(line)};
            int i=-1;
            row>>i;
#else
        for (int i;input>>i;) {
#endif
            if (!byState && i!=int(blockSounds.size())) throw ProtocolError(file);
            if (byState) binding->soundIndex.at(i)=static_cast<unsigned short>(blockSounds.size());
            auto& b=blockSounds.emplace_back();
#if MC >= 260400
            if (!(row>>b.volume>>b.pitch>>b.destroy>>b.step>>b.place>>b.hit>>b.fall)) throw ProtocolError(file);
            for (auto* s:{&b.destroy,&b.step,&b.place,&b.hit,&b.fall}) if (*s=="minecraft:intentionally_empty") s->clear();
            row>>b.set;  // 아홉째 칸은 없을 수도 있다. 그러면 게임에 든 값 그대로다
#else
            if (!(input>>b.volume>>b.pitch>>b.destroy>>b.step>>b.place>>b.hit>>b.fall)) throw ProtocolError(file);
#endif
        }
    };
    blockSounds.reserve(g.blocks.types.size()+32);
    read("block_sounds.tsv",false);
    if (blockSounds.size()!=g.blocks.types.size()) throw ProtocolError("블록 소리 표 크기 오류");
    initPlayer(data);
    initEntities(data);
    binding=std::make_unique<Binding>(*this,seed,data);
    binding->soundIndex.resize(g.blocks.size());
    for (int i=0;i<g.blocks.size();++i) binding->soundIndex[i]=g.blocks[i].block;
    read("effect_state_sounds.tsv",true);
    sync();
}

Effects::~Effects() {
    resetEntitySounds();
    particles.clear();
}

const Effects::BlockSound& Effects::blockSound(int state) const {
    return blockSounds[binding->soundIndex.at(state)];
}

void Effects::blend(int radius) { if (binding) binding->blend=std::clamp(radius,0,7); }
void Effects::shadows(const EntityCallbacks& of) { binding->draw.shadowBlock=of.shadowBlock,binding->draw.ambientLight=of.ambientLight; }
void Effects::models(const Resources& resources,const EntityModels& modelsIn,const EntityCallbacks& callbacks,int biomeBlend) {
    binding->tints=loadBiomeTints(game.registries,resources);
    binding->models=&modelsIn;
    binding->guardian.reset();
    binding->draw=callbacks;
    binding->blend=std::clamp(biomeBlend,0,7);
}

Ambience& Effects::ambience() { return binding->ambient; }
std::int64_t Effects::nextSeed() { return nextLong(soundRandom); }

SoundHandle Effects::start(SoundRequest request, int delay) {
    if (request.id.empty()) return 0;
    if (onSound) onSound(request);
    return sound.play(std::move(request),delay);
}

void Effects::emit(std::string id, SS source, Double3 pos, float volume, float pitch, bool delay, bool relative) {
    if constexpr (MC >= 260400) if (id.empty()) return;  // BlockSoundSet 에 없는 소리는 난수도 뽑지 않는다
    SoundRequest s;
    s.id=std::move(id); s.source=source; s.position=pos;
    s.volume=volume; s.pitch=pitch; s.relative=relative;
    s.seed=relative? nextSeed() : nextLong(particles.levelRandom());
    if (relative) s.attenuation=Attenuation::NONE;
    start(std::move(s),delay?delayOf(pos,particles.camera):0);
}

void Effects::restart() {
    resetEntitySounds(), resetPlayer(), particles.clear(), ambience().clear();
    binding->epoch = -1;
    sync();
}

void Effects::sync() {
    auto& b=*binding;
    particles.cb.localPlayer=game.playerId;
    if (b.epoch==game.epoch) return;
    if (b.epoch>=0) {
        resetEntitySounds();
        resetPlayer();
        particles.clear();
    }
    b.epoch=game.epoch;
    b.ages.clear(); b.players.clear(); b.emitters.clear(); b.pending.clear();
    b.playerTicked=false;
    particles.camera=game.camera(1).position;
#if MC >= 260400
    for (auto& s:blockSounds) if (!s.set.empty()) {  // BlockStateBase.getSounds: 레지스트리에 없는 이름은 BlockSoundSet.EMPTY
        static const std::string kSets="minecraft:block_sound_set";
        static const Nbt kEmpty;
        const Nbt* set=game.registries.value(kSets,game.registries.id(kSets,s.set));
        if (!set) set=&kEmpty;
        const auto sound=[&](const char* key) {
            const Nbt* n=set->find(key);
            return !n ? std::string() : n->type==Nbt::String ? n->text : n->string("sound_id");
        };
        s.volume=float(set->number("volume",1)); s.pitch=float(set->number("pitch",1));
        s.destroy=sound("break_sound"); s.step=sound("step_sound"); s.place=sound("place_sound");
        s.hit=sound("hit_sound"); s.fall=sound("fall_sound");
    }
#endif
    for (int i=0;i<int(b.types.size());++i) b.types[i].raider=game.registries.tagged("minecraft:entity_type","raiders",i);
    // 팩을 바꿀 때 이미 도착해 있던 청크도 한 번 등록한다.
    if (game.world.dimension().type>=0)
        for (int z=game.world.viewCenterZ-35;z<=game.world.viewCenterZ+35;++z)
            for (int x=game.world.viewCenterX-35;x<=game.world.viewCenterX+35;++x)
                if (game.world.loaded(x,z)) b.chunk(x,z);
}

bool Effects::handle(int packetId, Reader r) {
    sync();
    const bool handled=ambience().handle(packetId,r);
    if (packetId==in::GAME_EVENT) {
        Reader copy=r;
        const auto event=packet::GameEvent::read(copy,game.registries).event;
        const bool arrow=event==packet::GameEvent::ArrowHit;
        if (arrow || event==packet::GameEvent::PufferFishSting) {
            const auto* me=game.entities.find(game.playerId);
            if (!me) return false;
            SoundRequest s;
            s.id=arrow?"minecraft:entity.arrow.hit_player":"minecraft:entity.puffer_fish.sting";
            s.source=arrow?SS::PLAYERS:SS::NEUTRAL;
            s.position=me->pos;
            if (arrow) {
                s.position[1]+=motion::size(*me).eyeHeight;
                s.volume=.18f; s.pitch=.45f;
            }
            s.seed=nextSeed();
            start(std::move(s));
            return true;
        }
    }
    const bool entityEvent=entityPacket(packetId,r);
    if (packetId==in::LEVEL_EVENT && entityEvent) return true;
    binding->packet(packetId,r);
    binding->soundPacket=packetId;
    const bool result=particles.handle(packetId,r,game.registries);
    binding->soundPacket=-1;
    if (packetId==in::ENTITY_EVENT && r.i32()==game.playerId && r.u8()==9) finishedUse();
    binding->current=nullptr;
    binding->eventPacket=false;
    return handled || result || entityEvent;
}

void Effects::tick() {
    sync();
    auto& b=*binding;
    ++b.tickId;
    const auto* me=game.entities.find(game.playerId);
    if (game.cameraEntity()) particles.camera=game.camera(1).position;
    b.players.clear();
    auto visit=[&](auto& self,const Entity& e,int depth)->void {
        if (e.lastTick != game.entities.tickNumber) return;
        b.tickEntity(e);
        if (depth<Entities::kRiders) for (int id:e.passengers) {
            const Entity* passenger=game.entities.find(id);
            if (passenger && passenger->vehicle==e.id) self(self,*passenger,depth+1);
        }
    };
    game.entities.each([&](const Entity& e) {
        if (!e.rides() && (game.running() || b.types[e.type].player || !e.passengers.empty())) visit(visit,e,0);
    });
    b.playerTicked=false;
    finishEntitySounds();
    if (game.running()) b.tickBlocks();
    b.ambient.tick();
    sound.tick();
    const Weather sky=game.weather.seen(game.tweaks);  // 빗방울과 빗소리는 보이는 날씨를 따른다
    if (game.running()) particles.weatherTick(game.clocks.gameTime,sky.rainLevel(),weatherRadius);
    particles.tickExplosions();
    if (!game.running()) return;
    if (me) {
        int marker=-1;
        if (game.gameMode==1 && play) {
            const auto& id=play->inventory.hand().item;
            if (id=="minecraft:barrier" || id=="minecraft:light") marker=game.blocks.defaultState(id);
        }
        b.darken=game.environment ? int(15-game.environment->number("gameplay/sky_light_level",1)) : 0;
        particles.cb.thunderTick=sky.thunderLevel()>.9 ? int(game.clocks.gameTime%200) : -1;
        b.animate=true;
        particles.animateTick(cell(me->pos),b.animation,marker);
        b.animate=false;
    }
    particles.tick();
}

void Effects::submit(Features& out, const Camera& camera, float partial) {
    auto& b=*binding;
    b.ambient.camera(camera.position);
    b.features=&out; b.camera=&camera; b.partial=partial;
    particles.camera=camera.position;
    auto layers=particles.extract(camera,partial);
    b.features=nullptr; b.camera=nullptr;
    for (int pass=0;pass<2;++pass) {
        Features::Submit* batch=nullptr;
        for (int i=pass;i<PE::LayerCount;i+=2) {
            if (layers[i].empty() || !textures[i/2]) continue;
            if (!batch) batch=&out.submit(pass?Features::AfterTerrain:Features::Solid,Features::Particle);
            RenderType type;
            type.pipeline=pass?"translucent_particle":"opaque_particle";
            type.texture=textures[i/2]; type.vertexSize=28;
            auto& dst=batch->vertices(type);
            if (dst.empty()) dst.swap(layers[i]);
            else dst.insert(dst.end(),layers[i].begin(),layers[i].end());
        }
    }
}

}  // namespace mc
