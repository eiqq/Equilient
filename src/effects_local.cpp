#include "effects.h"
#include "ambience.h"
#include "rows.h"

#include <algorithm>
#include <tuple>

namespace mc {
namespace {

using Source = SoundSource;
enum StepFlag : unsigned char { Climb = 1, Inside = 2, Both = 4, Crystal = 8, Fence = 16, Column = 32, Portal = 64, Ore = 128 };

float triangle(LegacyRandom& r) {
    const float first = r.nextFloat();
    return first - r.nextFloat();
}

float waterSpeed(const Double3& d, float scale) {
    return std::min(1.f, float(std::sqrt(d[0]*d[0]*0.2f + d[1]*d[1] + d[2]*d[2]*0.2f)) * scale);
}

double horizontal(const Double3& d) { return std::sqrt(d[0]*d[0] + d[2]*d[2]); }
double lengthSquared(const Double3& d) { return d[0]*d[0] + d[1]*d[1] + d[2]*d[2]; }

void redstone(ParticleEngine& engine, Int3 pos) {
    auto& r = engine.levelRandom();
    Particle dust;
    dust.type = "minecraft:dust";
    dust.color = 0xff0000;
    for (const auto& d : kSteps) {
        const int s = engine.cb.block({pos[0]+d[0],pos[1]+d[1],pos[2]+d[2]});
        if ((*engine.cb.blocks)[s].is(BlockFacts::SolidRender)) continue;
        Double3 at;
        for (int i = 0; i < 3; ++i) at[i] = pos[i] + (d[i] ? 0.5 + 0.5625*d[i] : r.nextFloat());
        engine.add(dust, at);
    }
}

void crumbs(ParticleEngine& engine, Entity& user, const ItemStack& item) {
    const float px = -user.xRot*kDegToRad, py = -user.yRot*kDegToRad;
    const float sx = mth::sin(px), cx = mth::cos(px), sy = mth::sin(py), cy = mth::cos(py);
    const auto rotate = [&](double x, double y, double z) {
        const double w = z*cx - y*sx;
        return Double3{x*cy + w*sy, y*cx + z*sx, w*cy - x*sy};
    };
    const auto eye = eyePosition(user);
    LegacyRandom& r = user.random;
    Particle option;
    option.type = "minecraft:item";
    option.item = item;
    for (int i = 0; i < 5; ++i) {
        const double dx = (r.nextFloat()-0.5)*0.1;
        auto vel = rotate(dx,r.nextFloat()*0.1+0.1,0);
        const double y = -r.nextFloat()*0.6-0.3;
        auto pos = rotate((r.nextFloat()-0.5)*0.3,y,0.6);
        for (int j = 0; j < 3; ++j) pos[j] += eye[j];
        vel[1] += 0.05;
        engine.add(option,pos,vel);
    }
}

std::string soundId(const Nbt& component, const char* key, const char* fallback = "") {
    const auto* id = component.find(key);
    if (!id) return fallback;
    return id->type == Nbt::String ? id->text : id->string("sound_id",fallback);
}

struct LocalLoop {
    Double3 pos{};
    float volume = 0, pitch = 1;
    int age = 0;
};

struct BlockUse {
    struct Spray { Particle particle; Double3 offset, velocity; };
    std::vector<Spray> particles;
    std::string sound;
    float volume = 0, pitch = 0;
};

}  // namespace

struct Effects::PlayerSounds {
    std::vector<BlockUse> uses;
    std::vector<unsigned short> useIndex;
    std::vector<unsigned char> flags;
    int registryEpoch = -1, tagRevision = -1, chimeTick = 0, vehicle = Entity::kNobody;
    float moveDist = 0, nextStep = 1, intensity = 0;
    double fall = 0;
    bool first = true, inWater = false, inColumn = false, inPortal = false, gliding = false, scoping = false, noSupport = false;
    bool sprinting = false, crouching = false, inLava = false;
    std::optional<Int3> stepBlock;
    std::shared_ptr<LocalLoop> wings, riding[2];
    ItemStack consume;

    void prepare(const Game& g);
    void loops(Effects& fx, const Entity& me, const PlayerPhysics& p, Double3 pos);
    void movement(Effects& fx, Entity& me, const PlayerPhysics& p, Double3 pos);
};

void Effects::initPlayer(const std::filesystem::path& data) {
    ps = std::make_shared<PlayerSounds>();
    ps->useIndex.resize(game.blocks.size());
    ps->uses.emplace_back();
    Rows input(data / "effect_uses.tsv");
    if (!input) throw ProtocolError("effect_uses.tsv 열기 실패");
    for (std::string row; getline(input,row);) {
        Rows in{std::string_view(row)};
        auto& use = ps->uses.emplace_back();
        char code;
        while (in >> code) {
            if (code == 'S') in >> use.sound >> use.volume >> use.pitch;
            else if (code == 'P') {
                auto& spray = use.particles.emplace_back();
                in >> spray.particle.type >> spray.particle.color;
                for (double& x : spray.offset) in >> x;
                for (double& x : spray.velocity) in >> x;
            } else if (code == 'B') {
                for (int id; in >> id;) ps->useIndex.at(id) = static_cast<unsigned short>(ps->uses.size()-1);
                break;
            } else throw ProtocolError("effect_uses.tsv 형식 오류");
        }
    }
}

void Effects::resetPlayer() {
    auto fresh = std::make_shared<PlayerSounds>();
    if (ps) {
        fresh->uses = std::move(ps->uses);
        fresh->useIndex = std::move(ps->useIndex);
    }
    ps = std::move(fresh);
}

void Effects::PlayerSounds::prepare(const Game& g) {
    if (!flags.empty() && registryEpoch == g.registryEpoch && tagRevision == g.registries.tagRevision) return;
    registryEpoch = g.registryEpoch, tagRevision = g.registries.tagRevision;
    flags.assign(g.blocks.types.size(),0);
    auto mark = [&](const char* name, StepFlag mask) {
        if (auto ids = g.registries.tag("minecraft:block",name))
            for (int id : *ids) if (id >= 0 && id < int(flags.size())) flags[id] |= mask;
    };
    mark("climbable",Climb);
    mark("inside_step_sound_blocks",Inside);
    mark("combination_step_sound_blocks",Both);
    mark("crystal_sound_blocks",Crystal);
    mark("fences",Fence);
    mark("walls",Fence);
    mark("fence_gates",Fence);
    for (std::size_t i = 0; i < flags.size(); ++i) {
        const auto& name = g.blocks.types[i].name;
        if (name == "minecraft:powder_snow") flags[i] |= Climb;
        if (name == "minecraft:bubble_column") flags[i] |= Column;
        if (name == "minecraft:nether_portal") flags[i] |= Portal;
        if (name == "minecraft:redstone_ore" || name == "minecraft:deepslate_redstone_ore") flags[i] |= Ore;
    }
}

const ItemStack& Effects::consumingItem() const {
    if (play && play->usingItem()) return play->activeItem();
    return ps->consume;
}

void Effects::finishedUse() {
    // FoodProperties의 추가 섭취음과 트림은 서버에서 오지만 음높이 난수는 양쪽에서 쓴다. 26.4 부터는 먹은 사람의 소리를 클라이언트가 낸다.
    const auto& item = consumingItem();
    if (!item.empty() && item.component("minecraft:food") && item.component("minecraft:consumable")) {
        if (auto* me = game.entities.find(game.playerId)) {
#if MC >= 260400
            auto& r = me->random;
            if (const auto id = soundId(*item.component("minecraft:consumable"),"sound"); !id.empty()) emit(id,Source::PLAYERS,me->pos,1,1+0.4f*triangle(r));
            emit("minecraft:entity.player.burp",Source::PLAYERS,me->pos,0.5f,r.nextFloat()*(1-0.9f)+0.9f);
#else
            for (int i=0; i<3; ++i) me->random.nextFloat();
#endif
        }
    }
    ps->consume = {};
}

bool Effects::localMotion(ParticleEngine::Entity* out) const {
    if (ps->first) return false;
    if (out) {
        out->sprinting = ps->sprinting;
        out->crouching = ps->crouching;
        out->inWater = ps->inWater;
        out->inLava = ps->inLava;
        out->support = ps->stepBlock;
    }
    return ps->sprinting;
}

void Effects::inventorySound(Inventory::Feedback action) {
    using F = Inventory::Feedback;
    const auto* me = game.entities.find(game.playerId);
    if (!me) return;
    if (action == F::EnableSlot || action == F::DisableSlot)
        emit("minecraft:ui.button.click",Source::PLAYERS,me->pos,0.4f,action == F::EnableSlot ? 1.f : 0.75f);
    else if (action == F::InsertFail) emit("minecraft:item.bundle.insert_fail",Source::PLAYERS,me->pos,1,1);
    else emit(action == F::Insert ? "minecraft:item.bundle.insert" : "minecraft:item.bundle.remove_one",
              Source::PLAYERS,me->pos,0.8f,0.8f + particles.levelRandom().nextFloat()*0.4f);
}

void Effects::interaction(const InteractionEvent& e) {
    using E = InteractionEvent;
    if (e.kind == E::Swing || e.kind == E::Crack || e.kind == E::ItemUsed) return;
    sync();
    if (e.state < 0 || e.state >= game.blocks.size()) return;
    const Int3 cell{e.pos.x,e.pos.y,e.pos.z};
    const Double3 center{e.pos.x+0.5,e.pos.y+0.5,e.pos.z+0.5};
    const auto& s = blockSound(e.state);
    if (e.kind == E::PlaceSound || e.kind == E::BreakSound) predictedBlock(cell,e.state);
    // Level.playSound의 씨앗은 playLocalSound가 쓰는 월드 난수와 별개다.
    const auto seeded = [&](std::string id, Source source, Double3 at, float volume, float pitch) {
        SoundRequest req;
        req.id = std::move(id);
        req.source = source;
        req.position = at;
        req.volume = volume;
        req.pitch = pitch;
        req.seed = nextSeed();
        start(std::move(req));
    };
    switch (e.kind) {
        case E::HitSound:
        case E::BreakSound:
            if (!game.blocks[e.state].is(BlockFacts::Air)) particles.cb.blockSound(e.state,cell,e.kind == E::HitSound);
            return;
        case E::HitParticles: particles.crack(cell,e.face); return;
        case E::OreDust: redstone(particles,cell); return;
        case E::BreakParticles: particles.destroy(cell,e.state); return;
        case E::PlaceSound: {
            const bool bucket = play && play->inventory.hand(e.hand).item == "minecraft:powder_snow_bucket";
            seeded(bucket ? "minecraft:item.bucket.empty_powder_snow" : s.place,Source::BLOCKS,center,(s.volume+1)*0.5f,s.pitch*0.8f);
            return;
        }
        default: break;
    }
    using U = E::Use;
    if (e.transform) {  // BlockTransformer.transformBlock
        auto id = soundId(*e.transform,"sound");
        if (!id.empty()) seeded(std::move(id),Source::BLOCKS,center,1,1);
        const auto particle = e.transform->string("particle");
        const int event = particle == "scrape" ? 3005 : particle == "wax_on" ? 3003 : particle == "wax_off" ? 3004 : 0;
        if (!event) return;
        particles.levelEvent(event,cell,0);
        if (e.face >= 0 && e.transform->string("transform_type") == "copper_chest")
            particles.levelEvent(event,{cell[0]+kSteps[e.face][0],cell[1]+kSteps[e.face][1],cell[2]+kSteps[e.face][2]},0);
        return;
    }
    if (e.use != U::Default) {
        const auto* player = game.entities.find(game.playerId);
        if (!player) return;
        switch (e.use) {
            case U::CowMilk: case U::GoatMilk: case U::ScreamingGoatMilk:
                emit(e.use == U::CowMilk ? "minecraft:entity.cow.milk" :
                     e.use == U::GoatMilk ? "minecraft:entity.goat.milk" : "minecraft:entity.goat.screaming.milk",
                     Source::PLAYERS,player->pos,1,1);
                return;
            case U::Dye: case U::AllayCopy: case U::AllayGive: case U::AllayTake:
                boundUseSound(e);
                return;
            case U::CreeperCharge: case U::CreeperFlint:
                if (auto* target = game.entities.find(e.entity))
                    seeded(e.use == U::CreeperCharge ? "minecraft:item.firecharge.use" : "minecraft:item.flintandsteel.use",
                           entitySource(target->type),target->pos,1,target->random.nextFloat()*0.4f+0.8f);
                return;
            case U::Ignite:
                if constexpr (MC >= 260400) return;  // 서버가 쓴 사람에게도 들려준다 (FlintAndSteelItem.playSound)
                seeded("minecraft:item.flintandsteel.use",Source::BLOCKS,center,1,particles.levelRandom().nextFloat()*0.4f+0.8f);
                return;
            case U::Crop: seeded("minecraft:block.growing_plant.crop",Source::BLOCKS,center,1,1); return;
            case U::Wax:
                particles.levelEvent(3003,cell,0);
                seeded("minecraft:item.honeycomb.wax_on",Source::BLOCKS,center,1,1);
                if (e.face >= 0) {  // 큰 상자는 두 번째 소리도 처음 누른 자리에 난다.
                    const auto& d = kSteps[e.face];
                    particles.levelEvent(3003,{cell[0]+d[0],cell[1]+d[1],cell[2]+d[2]},0);
                    seeded("minecraft:item.honeycomb.wax_on",Source::BLOCKS,center,1,1);
                }
                return;
            case U::BottleWater: case U::BottleHoney:
                seeded("minecraft:item.bottle.fill",e.use == U::BottleWater ? Source::NEUTRAL : Source::BLOCKS,player->pos,1,1);
                return;
            case U::BucketFill:
                if (e.sound >= 0) emit(game.registries.name("minecraft:sound_event",e.sound),Source::PLAYERS,player->pos,1,1);
                return;
            case U::BucketMob:
                seeded(game.registries.name("minecraft:sound_event",e.sound),Source::NEUTRAL,center,1,1);
                return;
            case U::BucketWater: case U::BucketLava:
                seeded(e.use == U::BucketLava ? "minecraft:item.bucket.empty_lava" : "minecraft:item.bucket.empty",Source::BLOCKS,center,1,1);
                return;
            case U::Evaporate:
                seeded("minecraft:block.fire.extinguish",Source::BLOCKS,center,0.5f,2.6f+triangle(particles.levelRandom())*0.8f);
                return;
            default: break;
        }
    }
    if (e.kind == E::UseSound && e.state) {
        const auto& use = ps->uses[ps->useIndex[e.state]];
        if (!use.sound.empty() || !use.particles.empty()) {
            for (const auto& t : use.particles)
                particles.add(t.particle,{cell[0]+t.offset[0],cell[1]+t.offset[1],cell[2]+t.offset[2]},t.velocity);
            if (!use.sound.empty()) seeded(use.sound,Source::BLOCKS,center,use.volume,
                use.pitch < 0 ? particles.levelRandom().nextFloat()*0.1f+0.9f : use.pitch);
            return;
        }
        ps->prepare(game);
        if (ps->flags[game.blocks[e.state].block] & Ore) {
            redstone(particles,cell);
            return;
        }
    }
    auto* me = game.entities.find(game.playerId);
    if (!play || !me) return;
    const auto& held = play->inventory.hand(e.hand);
    if (held.empty()) return;
    if (e.kind == E::UseParticles) {
        if (held.component("minecraft:consumable")) crumbs(particles,*me,held);
        return;
    }
    if (e.state) return;
    if (const auto* c = held.component("minecraft:consumable"); c && play->usingItem()) {
        auto& r = me->random;
#if MC >= 260400  // 소리가 없으면 난수도 뽑지 않고, 먹기와 마시기가 쓰는 난수가 다르다
        const auto id = soundId(*c,"sound");
        if (id.empty()) return;
        const bool drink = c->string("animation") == "drink";
        const float volume = drink ? 0.5f : r.next(1) ? 0.5f : 1.f, pitch = drink ? r.nextFloat()*(1.f-0.9f)+0.9f : 1.f+0.2f*triangle(r);
        emit(id,Source::PLAYERS,me->pos,volume,pitch);
#else
        // 먹기와 마시기 모두 네 난수를 먼저 쓴다.
        const float volume = r.next(1) ? 0.5f : 1.f;
        const float pitch = 1.f + 0.2f*triangle(r);
        const float drinkPitch = r.nextFloat()*(1.f-0.9f)+0.9f;
        const bool drink = c->string("animation") == "drink";
        emit(soundId(*c,"sound","minecraft:entity.generic.eat"),Source::PLAYERS,me->pos,drink ? 0.5f : volume,drink ? drinkPitch : pitch);
#endif
    } else if (held.item == "minecraft:spyglass") {
        emit("minecraft:item.spyglass.use",Source::PLAYERS,me->pos,1,1);
        ps->scoping = true;
    } else if (const auto* instrument = held.component("minecraft:instrument")) {
        const auto& reg = game.registries;
        const auto* def = instrument->type == Nbt::String ? reg.value("minecraft:instrument",reg.id("minecraft:instrument",instrument->text)) : instrument;
        if (!def) return;
        SoundRequest req;
        req.id = soundId(*def,"sound_event");
        if (req.id.empty()) return;
        req.position = me->pos;
        req.source = Source::RECORDS;
        req.volume = float(def->number("range")) / 16;
        req.seed = nextSeed();
        const std::weak_ptr<PlayerSounds> lifetime = ps;
        req.entity = [g=&game,id=me->id,lifetime]() -> std::optional<Double3> {
            if (lifetime.expired()) return {};
            const auto* e2 = g->entities.find(id);
            if (!e2) return {};
            return e2->pos;
        };
        start(std::move(req));
    } else if (const auto* weapon = held.component(play->usingItem() ? "minecraft:kinetic_weapon" : "minecraft:piercing_weapon")) {
        auto id = soundId(*weapon,"sound");
        if (!id.empty()) seeded(std::move(id),Source::PLAYERS,me->pos,1,1);
    }
}

void Effects::PlayerSounds::loops(Effects& fx, const Entity& me, const PlayerPhysics& p, Double3 pos) {
    const auto begin = [&](const char* id, Source source, Double3 origin, bool flying) {
        auto loop = std::make_shared<LocalLoop>();
        loop->pos = origin;
        loop->volume = flying ? 0.1f : 0.f;
        SoundRequest req;
        req.id = id;
        req.source = source;
        req.position = origin;
        req.volume = loop->volume;
        req.seed = fx.nextSeed();
        req.looping = true;
        req.canStartSilent = !flying;
        if (!flying) req.attenuation = Attenuation::NONE;
        const std::weak_ptr<LocalLoop> weak = loop;
        req.entity = [weak]() -> std::optional<Double3> {
            if (const auto l = weak.lock()) return l->pos;
            return {};
        };
        req.volumeSampler = [weak](SoundRandom&) { auto l = weak.lock(); return l ? l->volume : 0.f; };
        req.pitchSampler = [weak](SoundRandom&) { auto l = weak.lock(); return l ? l->pitch : 1.f; };
        fx.start(std::move(req));
        return loop;
    };
    const bool flying = p.fallFlying && !me.rides();
    if (!gliding && flying) wings = begin("minecraft:item.elytra.flying",Source::PLAYERS,{},true);
    gliding = flying;
    if (wings && ++wings->age > 20 && !flying) wings.reset();
    if (wings) {
        auto& l = *wings;
        for (int i = 0; i < 3; ++i) l.pos[i] = float(pos[i]);
        const float speed = float(lengthSquared({p.velocity.x,p.velocity.y,p.velocity.z}));
        l.volume = speed >= 1e-7 ? std::min(speed*0.25f,1.f) : 0;
        if (l.age < 20) l.volume = 0;
        else if (l.age < 40) l.volume *= float(l.age-20)/20;
        l.pitch = l.volume > 0.8f ? 1.f+(l.volume-0.8f) : 1.f;
    }
    const auto* ride = !me.rides() ? nullptr : fx.game.entities.find(me.vehicle);
    static const int silent = entityField("Entity.DATA_SILENT");
    const auto* quiet = ride ? ride->get<bool>(silent) : nullptr;
    if (vehicle != me.vehicle || !ride || (quiet && *quiet)) {
        vehicle = ride ? me.vehicle : Entity::kNobody;
        riding[0].reset();
        riding[1].reset();
        if (!ride || (quiet && *quiet)) return;
        const auto& type = entityType(ride->type).name;
        if (type.find("minecart") != std::string::npos) {
            riding[1] = begin("minecraft:entity.minecart.inside.underwater",Source::NEUTRAL,ride->pos,false);
            riding[0] = begin("minecraft:entity.minecart.inside",Source::NEUTRAL,ride->pos,false);
        } else if (type == "minecraft:happy_ghast")
            riding[0] = begin("minecraft:entity.happy_ghast.riding",fx.entitySource(ride->type),ride->pos,false);
        else if (type == "minecraft:nautilus" || type == "minecraft:zombie_nautilus")
            riding[1] = begin(MC >= 260400 && type == "minecraft:zombie_nautilus" ? "minecraft:entity.zombie_nautilus.riding" : "minecraft:entity.nautilus.riding",
                              fx.entitySource(ride->type),ride->pos,false);
    }
    const bool cart = riding[0] && riding[1];
    const bool wet = cart ? me.eyeInWater && me.inWater : ride->eyeInWater && ride->inWater;
    for (int i = 0; i < 2; ++i) if (auto& loop = riding[i]) {
        loop->volume = 0;
        if (i != int(wet)) continue;
        loop->pos = ride->pos;
        const float speed = float(cart ? horizontal(ride->motion) : std::sqrt(lengthSquared(ride->motion)));
        if (speed >= 0.01f && (!cart || ride->onRails || !fx.game.entities.context.newMinecarts))
            loop->volume = (cart ? 0.75f : 5.f)*std::min(speed,1.f);
    }
}

void Effects::PlayerSounds::movement(Effects& fx, Entity& me, const PlayerPhysics& p, Double3 pos) {
    const auto& blocks = fx.game.blocks;
    const auto& world = fx.game.world;
    const auto at = [&](Int3 a) { return world.block(a[0],a[1],a[2]); };
    const auto mask = [&](int s) { return flags[blocks[s].block]; };
    const auto local = [&](const std::string& id, float v = 1, float pitch = 1) {
        fx.emit(id,Source::PLAYERS,pos,v,pitch);
    };
    const Double3 delta{pos[0]-me.pos[0],pos[1]-me.pos[1],pos[2]-me.pos[2]};
    const auto box = p.bounds();
    const int x = mth::floor(pos[0]), y = mth::floor(pos[1]-0.2f), z = mth::floor(pos[2]);
    if (p.inWater && !inWater && !first) {
        // 이동 전에 이미 물에 닿았으면 물살을 받기 전의 속도와 위치를 쓴다.
        // 26.4 는 언제나 이동 전에 보고(Entity.updateFluidInteraction), 거품은 그 물의 윗면에서 난다.
        const int start = world.block(mth::floor(me.pos[0]),mth::floor(me.pos[1]),mth::floor(me.pos[2]));
        const bool early = MC >= 260400 || blocks[start].fluid == Fluid::Water;
        const auto& v = early ? me.motion : delta;
        const auto& origin = early ? me.pos : pos;
        const float speed = waterSpeed(v,0.2f);
        auto& r = me.random;
        fx.emit(speed < 0.25f ? "minecraft:entity.player.splash" : "minecraft:entity.player.splash.high_speed",
                Source::PLAYERS,origin,speed,1.f+triangle(r)*0.4f);
        const float width = 0.6f*float(p.attributes.scale);
#if MC >= 260400
        const float surface = p.waterTop;
#else
        const float surface = float(mth::floor(origin[1]))+1;
#endif
        Particle option;
        for (int pass = 0; pass < 2; ++pass) {
            option.type = pass ? "minecraft:splash" : "minecraft:bubble";
            for (int i = 0; float(i) < 1+width*20; ++i) {
                const double dx = (r.nextDouble()*2-1)*width;
                const double dz = (r.nextDouble()*2-1)*width;
                const double dy = pass ? v[1] : v[1]-r.nextDouble()*0.2f;
                fx.particles.add(option,{origin[0]+dx,surface,origin[2]+dz},{v[0],dy,v[2]});
            }
        }
    }
    Int3 support{x,mth::floor(pos[1]-1e-5f),z};
    int below = at(support);
    // 발 중심이 블록 밖이거나 울타리 위라면 발판의 가장 가까운 충돌 면을 찾는다.
    if (p.onGround && !blocks[below].is(BlockFacts::FullCollision)) {
        auto find = [&](double ox, double oz) {
            double best = 1e100;
            const auto lo = box.min, hi = box.max;
            for (int sx = mth::floor(lo.x+ox); sx <= mth::floor(hi.x+ox); ++sx)
            for (int sz = mth::floor(lo.z+oz); sz <= mth::floor(hi.z+oz); ++sz)
            for (int sy = mth::floor(lo.y-1e-6)-1; sy <= mth::floor(lo.y); ++sy) {
                const int state = world.block(sx,sy,sz);
                for (const auto& b : blocks.shape(blocks[state].collision)) {
                    if (sx+b.max[0] <= lo.x+ox || sx+b.min[0] >= hi.x+ox || sz+b.max[2] <= lo.z+oz || sz+b.min[2] >= hi.z+oz ||
                        sy+b.max[1] <= lo.y-1e-6 || sy+b.min[1] >= lo.y) continue;
                    const double dist = lengthSquared({sx+0.5-pos[0],sy+0.5-pos[1],sz+0.5-pos[2]});
                    if (dist < best || (dist == best && std::tie(sy,sz,sx) > std::tie(support[1],support[2],support[0]))) {
                        best = dist;
                        support = {sx,sy,sz};
                        below = state;
                    }
                }
            }
            return best < 1e100;
        };
        noSupport = !find(0,0) && (noSupport || !p.verticalCollision || !find(-delta[0],-delta[2]));
    } else noSupport = false;
    const Int3 effect{support[0],mask(below)&Fence ? support[1] : y,support[2]};
    stepBlock = effect;
    const int state = effect == support ? below : at(effect);
    const auto& surface = blocks.type(state);
    if (p.inWater || p.effects.slowFalling || p.effects.levitation || p.flying) fall = 0;
    if (p.onGround && !p.inWater) {
#if MC >= 260400
        const double distance = p.landed;
#else
        const double distance = fall - std::min(0.f,float(delta[1]));
#endif
        if (distance > 0 && surface.name == "minecraft:powder_snow") {
            if (distance >= 4) local(distance < 7 ? "minecraft:entity.player.small_fall" : "minecraft:entity.player.big_fall");
        } else if (distance > 0 && surface.name != "minecraft:slime_block") {
            const bool honey = surface.name == "minecraft:honey_block";
            if (honey) local("minecraft:block.honey_block.slide");
            if (!p.mayFly) {
                double height = distance*(1.f-surface.fallDistanceReduction), factor = 1;
                if (honey || surface.name == "minecraft:hay_block") height = distance, factor = 0.2f;
                if ((surface.name == "minecraft:pointed_dripstone" || (MC >= 260400 && surface.name == "minecraft:icicle")) && fx.particles.cb.property(state,"vertical_direction") == "up" &&
                    fx.particles.cb.property(state,"thickness") == "tip") height = distance+2.5, factor = 2;
                const double damage = std::floor((height+1e-6-me.attribute("minecraft:safe_fall_distance",3))*factor*
                                                  me.attribute("minecraft:fall_damage_multiplier",1));
                if (damage > 0) {
                    local(damage > 4 ? "minecraft:entity.player.big_fall" : "minecraft:entity.player.small_fall");
                    auto playFall = [&](int id) {
                        const auto& b = fx.blockSound(id);
                        local(b.fall,b.volume*0.5f,b.pitch*0.75f);
                    };
                    static const int silent = entityField("Entity.DATA_SILENT");
                    const auto* quiet = me.get<bool>(silent);
                    const int block = world.block(x,y,z);
                    if (!blocks[block].is(BlockFacts::Air) && (!quiet || !*quiet)) playFall(block);
                    if (honey) playFall(state);
                }
            }
        }
    }
    fall = p.fallDistance;
    if (!p.flying && !(p.onGround && p.shiftDown())) {
        moveDist += float((mask(below)&Climb ? std::sqrt(lengthSquared(delta)) : horizontal(delta))*0.6f);
        if (moveDist > nextStep && !blocks[below].is(BlockFacts::Air)) {
            const auto produces = [&](int id) {
                return !blocks[id].is(BlockFacts::Air) && !p.swimming &&
                    (p.onGround || (mask(id)&Climb) || (p.crouching && delta[1] == 0));
            };
            const auto swim = [&] {
                local("minecraft:entity.player.swim",waterSpeed(delta,0.35f),1.f+triangle(me.random)*0.4f);
            };
            const auto step = [&](int id, bool muffled) {
                const auto& b = fx.blockSound(id);
                local(b.step,b.volume*(muffled ? 0.05f : 0.15f),muffled ? b.pitch*0.8f : b.pitch);
            };
            const bool walk = produces(state);
            if (walk || produces(below) || p.inWater) nextStep = float(int(moveDist)+1);
            if (walk) {
                if (p.inWater) {
                    swim();
                    step(state,true);
                } else {
                    const int above = world.block(effect[0],effect[1]+1,effect[2]);
                    const int cover = mask(above);
                    step(cover&(Inside|Both) ? above : state,false);
                    if (cover&Both) step(state,true);
                }
                if ((mask(state)&Crystal) && me.age >= chimeTick+20) {
                    intensity *= float(std::pow(0.997,me.age-chimeTick));
                    intensity = std::min(1.f,intensity+0.07f);
                    local("minecraft:block.amethyst_block.chime",0.1f+intensity*1.2f,0.5f+intensity*me.random.nextFloat()*1.2f);
                    chimeTick = me.age;
                }
            } else if (!produces(below) && p.inWater) swim();
        }
    }
    if (p.fallFlying && p.horizontalCollision) {
        const float damage = float((horizontal(me.motion)-horizontal({p.velocity.x,p.velocity.y,p.velocity.z}))*10-3);
        if (damage > 0) local(damage >= 5 ? "minecraft:entity.player.big_fall" : "minecraft:entity.player.small_fall");
    }
    if (p.onGround && !p.shiftDown() && (mask(state)&Ore)) redstone(fx.particles,effect);
}

bool Effects::inPortal() const { return ps && ps->inPortal; }

void Effects::triggerPortal(float pitch) {
    emit("minecraft:block.portal.trigger", Source::AMBIENT, {}, 0.25f, pitch, false, true);
}

void Effects::popBubble(int empty) {
    if (const Entity* me = game.entities.find(game.playerId))
        emit("minecraft:ui.hud.bubble_pop", Source::PLAYERS, me->pos, 0.5f + 0.1f * std::max(0, empty - 2), 1.f + 0.1f * std::max(0, empty - 4));
}

void Effects::playerTick(const PlayerPhysics& p) {
    sync();
    auto* me = game.entities.find(game.playerId);
    if (!me) return;
    ps->prepare(game);
    playerParticles(*me);
    const bool mounted = me->rides();
    const bool spectator = game.spectator() || (!mounted && p.spectator);
    const Double3 pos = mounted ? me->pos : Double3{p.position.x,p.position.y,p.position.z};
    ambience().underwater(p.underWater);
    if (play) {
        const auto& item = play->activeItem();
        if (play->usingItem()) {
            if (ps->consume.item != item.item || ps->consume.count != item.count) ps->consume = item;
            if (item.item == "minecraft:brush" && (play->useDuration()-play->useRemaining())%10 == 5) {
                const auto& h = play->brushed();
                if (h.type == HitResult::Block) {
                    static const int mainArm = entityField("Avatar.DATA_PLAYER_MAIN_HAND");
                    const auto* side = me->get<std::string>(mainArm);
                    const bool rightHand = (!side || *side == "right") != (play->usedHand() != 0);
                    particles.brush({h.pos.x,h.pos.y,h.pos.z},h.face,h.location,viewVector(me->oldYRot,me->oldXRot),rightHand);
                }
            }
        } else if (!ps->consume.empty()) ps->consume = {};
        if (ps->scoping && (!play->usingItem() || item.item != "minecraft:spyglass")) {
            emit("minecraft:item.spyglass.stop_using",Source::PLAYERS,me->pos,1,1);
            ps->scoping = false;
        }
    }
    // 블록 내부 효과를 기록한 다음 틱에 차원문 전환을 시작한다.
    if (!mounted && !spectator) ps->movement(*this,*me,p,pos);
    else ps->stepBlock.reset();
    ps->loops(*this,*me,p,pos);
    ps->sprinting = !mounted && p.sprinting;
    ps->crouching = !mounted && p.crouching;
    ps->inWater = mounted ? me->inWater : p.inWater;
    ps->inLava = mounted ? me->inLava : p.inLava;
    ps->inPortal = false;
    auto box = p.bounds();
    if (mounted) {
        const auto& playerType = entityType(me->type);
        const double w = playerType.width*me->scale()*0.5;
        box = {{pos[0]-w,pos[1],pos[2]-w},{pos[0]+w,pos[1]+playerType.height*me->scale(),pos[2]+w}};
    }
    int column = 0;
    // 미끄러지는 동안 물리가 정한 낙하 속도다. 두 면에 동시에 닿아도 처음 한 번만 센다.
    bool sliding = !mounted && !spectator && !p.onGround && p.velocity.y == (-0.05-0.08)*0.98f;
    for (int z = mth::floor(box.min.z+1e-6); z <= mth::floor(box.max.z-1e-6); ++z)
    for (int y = mth::floor(box.min.y+1e-6); y <= mth::floor(box.max.y-1e-6); ++y)
    for (int x = mth::floor(box.min.x+1e-6); x <= mth::floor(box.max.x-1e-6); ++x) {
        const int state = game.world.block(x,y,z);
        const int mark = ps->flags[game.blocks[state].block];
        if (sliding && pos[1] <= y+0.9375-1e-7 && game.blocks.type(state).name == "minecraft:honey_block" &&
            std::max(std::abs(x+0.5-pos[0]),std::abs(z+0.5-pos[2]))+1e-7 > 0.4375+(box.max.x-box.min.x)*0.5) {
            sliding = false;
            if (!particles.levelRandom().nextInt(5)) emit("minecraft:block.honey_block.slide",Source::PLAYERS,pos,1,1);
        }
        if ((mark&Portal) && !mounted && !spectator && game.health > 0) ps->inPortal = true;
        if ((mark&Column) && !column && y+1 > box.min.y+0.4f+1e-6 && y < box.max.y-0.4f-1e-6) column = state;
    }
    if (column && !ps->inColumn && !ps->first && !spectator) {
        const bool down = particles.cb.property(column,"drag") == "true";
        emit(down ? "minecraft:block.bubble_column.whirlpool_inside" : "minecraft:block.bubble_column.upwards_inside",Source::PLAYERS,pos,1,1);
    }
    ps->inColumn = column != 0;
    ps->first = false;
}

}  // namespace mc
