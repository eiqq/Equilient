#ifdef MC_PARTICLE_ENGINE
// particles.cpp 에서 Impl 정의 뒤에 포함한다.
#include "gen/packet_ids.h"

namespace mc {
namespace {
using EventBox = ParticleEngine::Box;
using EventWorld = ParticleEngine::Callbacks;

static Double3 eventCenter(Int3 p) { return {p[0] + 0.5, p[1] + 0.5, p[2] + 0.5}; }
static Int3 eventStep(Int3 p, int d, int n = 1) {
    for (int j = 0; j < 3; ++j) p[j] += n * kSteps[d][j];
    return p;
}
static int eventFacing(std::string_view name) {
    constexpr std::string_view names[]{"down","up","north","south","west","east"};
    for (int i = 0; i < 6; ++i) if (name == names[i]) return i;
    return 2;
}
static float eventPitch(LegacyRandom& r) {
    const float a = r.nextFloat();
    return a - r.nextFloat();
}
static Double3 eventGaussian(LegacyRandom& r, double speed) {
    return {r.nextGaussian() * speed, r.nextGaussian() * speed, r.nextGaussian() * speed};
}
static Double3 eventOffset(Int3 at, LegacyRandom& r, double start, double size) {
    Double3 p;
    for (int j = 0; j < 3; ++j) p[j] = at[j] + start + r.nextDouble() * size;
    return p;
}
static void eventSound(const EventWorld& world, const char* sound, Double3 pos, float volume, float pitch, bool delay = false) {
    world.play(std::string("minecraft:") + sound, pos, volume, pitch, delay);
}
static int eventState(const EventWorld& world, Int3 pos) {
    const int s = world.block(pos);
    return world.blocks && (s < 0 || s >= world.blocks->size()) ? 0 : s;
}
static bool eventFlag(const EventWorld& world, int state, BlockFacts::Flag f) {
    return world.blocks && (*world.blocks)[state].is(f);
}
static std::string eventProp(const EventWorld& world, int state, const char* prop) {
    return world.property ? world.property(state, prop) : std::string();
}
static std::vector<EventBox> eventShapes(const EventWorld& world, Int3 p, int state, bool outline) {
    if (outline && world.outline) return world.outline(state, p);
    if (world.shapes && (!outline || !world.blocks)) return world.shapes(state, p);
    if (!world.blocks) return state ? std::vector<EventBox>{{{}, {1,1,1}}} : std::vector<EventBox>{};
    const auto& f = (*world.blocks)[state];
    std::vector<EventBox> result;
    for (const auto& shape : world.blocks->shape(outline ? f.outline : f.collision))
        result.push_back({{shape.min[0],shape.min[1],shape.min[2]}, {shape.max[0],shape.max[1],shape.max[2]}});
    return result;
}
static EventBox eventBounds(const std::vector<EventBox>& parts) {
    EventBox b{{1,1,1}, {}};
    if (!parts.empty()) b = parts.front();
    for (const auto& box : parts)
        for (int j = 0; j < 3; ++j) {
            b.min[j] = std::min(b.min[j], box.min[j]);
            b.max[j] = std::max(b.max[j], box.max[j]);
        }
    return b;
}
template<class T, class W> static int eventWeighted(LegacyRandom& r, const T& entries, const W& weight) {
    std::int64_t total = 0;
    for (const auto& entry : entries) total += std::max(weight(entry), 0);
    if (total <= 0 || total > 2147483647) return -1;
    int selection = r.nextInt(int(total));
    for (int i = 0; i < int(entries.size()); ++i)
        if ((selection -= std::max(weight(entries[i]), 0)) < 0) return i;
    return -1;
}
}  // namespace

bool ParticleEngine::handle(int packet, Reader r, const Registries& reg) {
    using namespace packets::play_in;
    switch (packet) {
    case LEVEL_PARTICLES: {
        const Particle option = readParticle(r, reg);
        const bool force = r.boolean(), always = r.boolean();
        const Double3 pos = wire::double3(r);
        const Float3 spread{r.f32(),r.f32(),r.f32()}, speed{r.f32(),r.f32(),r.f32()};
        const int n = r.varint(), mode = r.varint();
        levelParticles(option, pos, spread, speed, n, mode, force, always);
        break;
    }
    case LEVEL_EVENT: {
        const int id = r.i32();
        const Int3 pos = wire::blockPos(r);
        const int data = r.i32();
        if (!r.boolean()) levelEvent(id, pos, data);
        break;
    }
    case BLOCK_EVENT: {
        const Int3 pos = wire::blockPos(r);
        r.u8(); r.u8();
        if (reg.name("minecraft:block",r.varint()) != "minecraft:note_block") return false;
        const int state = eventState(cb,pos);
        if (cb.blocks && cb.blocks->type(state).name != "minecraft:note_block") break;
        const std::string instrument = eventProp(cb,state,"instrument");
        if (instrument.empty() || instrument == "custom_head") break;
        std::string sound = "minecraft:block.note_block."+instrument;
        float pitch = 1;
        // 머리를 흉내 내는 악기에는 자체 음높이 소리가 없다.
        if (reg.id("minecraft:sound_event",sound) >= 0) {
            const int note = std::atoi(eventProp(cb,state,"note").c_str());
            pitch = float(std::pow(2.0,(note-12)/12.0));
            add(particleOption("note"),{pos[0]+0.5,pos[1]+1.2,pos[2]+0.5},{note/24.0,0,0});
        } else sound = "minecraft:block.note_block.imitate."+(instrument == "dragon" ? "ender_dragon" : instrument);
        cb.play(sound,eventCenter(pos),3,pitch,false);
        break;
    }
    case ENTITY_EVENT: {
        const int id = r.i32();
        entityEvent(id, wire::i8(r));
        break;
    }
    case ANIMATE: {
        const int id = r.varint(), action = r.u8();
        if (action != 1 && action != 2) return false;
        if (cb.entity(id)) track(id, particleOption(action == 1 ? "crit" : "enchanted_hit"));
        break;
    }
    case TAKE_ITEM_ENTITY: {
        const int item = r.varint(), target = r.varint();
        r.varint();
        if (const auto e = cb.entity(item)) {
#if MC >= 260400
            const auto to = cb.entity(target);
            if (!e->silent && !(to && to->silent)) {
#else
            if (!e->silent) {
#endif
                const bool xp = e->type == "minecraft:experience_orb";
                const float pitch = eventPitch(impl->packetRandom) * (xp ? 0.35f : 1.4f) + (xp ? 0.9f : 2.0f);
                eventSound(cb, xp ? "entity.experience_orb.pickup" : "entity.item.pickup", e->pos, xp ? 0.1f : 0.2f, pitch);
            }
            if (cb.entity(target)) pickup(item, target);
        }
        break;
    }
    case GAME_EVENT: {
        if (r.u8() != 10) return false;
        const float value = r.f32();
        const auto player = cb.entity(cb.localPlayer);
        const auto pos = player ? player->pos : camera;
        add(particleOption("elder_guardian"), pos);
        if (std::floor(value + 0.5f) == 1) eventSound(cb, "entity.elder_guardian.curse", pos, 1, 1);
        break;
    }
    case EXPLODE: {
#if MC >= 260400
        const auto boom = packet::Explode::read(r, reg);
        Explosion e{boom.center,boom.radius,boom.blockCount,{}};
        for (const auto& b : boom.blockParticles) e.particles.push_back({b.value.particle,b.value.scaling,b.value.speed,b.weight});
        explode(e, boom.particle.value_or(Particle{}), boom.sound ? boom.sound->name : std::string());
#else
        Explosion e{wire::double3(r),r.f32(),r.i32(),{}};
        if (r.boolean()) wire::double3(r);  // 밀림은 플레이어 쪽에서 따로 읽는다.
        const Particle option = readParticle(r, reg);
        const int id = r.varint();
        std::string sound = id ? reg.name("minecraft:sound_event",id - 1) : wire::id(r);
        if (!id && r.boolean()) r.f32();
        for (int n = wire::count(r); n > 0; --n)
            e.particles.push_back({readParticle(r,reg),r.f32(),r.f32(),r.varint()});
        explode(e, option, r.boolean() ? sound : std::string());
#endif
        break;
    }
    default: return false;
    }
    return true;
}

void ParticleEngine::levelParticles(const Particle& option, Double3 pos, Float3 spread, Float3 speed, int n, int mode, bool force, bool always) {
    auto& r = impl->packetRandom;
    // 0개는 난수를 쓰지 않고, 축마다 float 로 곱한다.
    if (!n) {
        add(option, pos, {speed[0]*spread[0], speed[1]*spread[1], speed[2]*spread[2]}, force, always);
        return;
    }
    for (int i = 0; i < n; ++i) {
        Double3 p, v;
        for (int j = 0; j < 3; ++j) p[j] = pos[j] + (mode == 1 || mode == 2 ? r.nextDouble() : r.nextGaussian()) * spread[j];
        for (int j = 0; j < 3; ++j) v[j] = speed[j] * (mode == 1 ? 1.0 : mode == 2 ? r.nextDouble() : r.nextGaussian());
        add(option, p, v, force, always);
    }
}

void ParticleEngine::explode(const Explosion& e, const Particle& option, std::string sound) {
    if (!sound.empty()) {
        const float pitch = (1.0f + eventPitch(levelRandom()) * 0.2f) * 0.7f;
        cb.play(sound, e.pos, 4, pitch, false);
    }
    if (!option.type.empty()) add(option, e.pos, {1,0,0});  // 26.4 부터 입자 없이 올 수 있다
    if (!e.particles.empty()) impl->explosions.push_back(e);
}

void ParticleEngine::tickExplosions() {
    auto& explosions = impl->explosions;
    auto& r = levelRandom();
    int n = 0;
    if (particleSetting() == Setting::All)
        for (const auto& e : explosions) n += std::clamp(e.count, 0, 512 - n);
    for (int i = 0; i < n; ++i) {
        const int index = eventWeighted(r, explosions, [](const Explosion& e){ return e.count; });
        if (index < 0) break;
        const auto& e = explosions[index];
        Double3 v, local, p;
        for (double& x : v) x = r.nextFloat() * 2 - 1;
        const double length = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
        const float radius = float(std::cbrt(double(r.nextFloat()))) * e.radius;
        for (int j = 0; j < 3; ++j) {
            v[j] = length < 1e-5f ? 0 : v[j] / length;
            local[j] = v[j] * radius;
            p[j] = e.pos[j] + local[j];
        }
        if (!cb.air(particleCell(p))) continue;
        const float first = r.nextFloat();
        const float speed = 0.5f / (radius / e.radius + 0.1f) * first * r.nextFloat() + 0.3f;
        const int which = eventWeighted(r, e.particles, [](const Secondary& s){ return s.weight; });
        if (which < 0) continue;
        const auto& s = e.particles[which];
        for (int j = 0; j < 3; ++j) {
            p[j] = e.pos[j] + local[j] * s.scale;
            v[j] *= speed * s.speed;
        }
        add(s.particle, p, v);
    }
    explosions.clear();
}

void ParticleEngine::destroy(Int3 pos, int state) {
    if (state <= 0 || (cb.blocks && state >= cb.blocks->size()) || !cb.terrain(state)) return;
    for (const auto& b : eventShapes(cb, pos, state, true)) {
        Double3 size;
        Int3 n;
        for (int j = 0; j < 3; ++j) {
            size[j] = std::min(1.0, b.max[j] - b.min[j]);
            n[j] = std::max(2, int(std::ceil(size[j]*4)));
        }
        Int3 i{};
        for (i[0] = 0; i[0] < n[0]; ++i[0])
            for (i[1] = 0; i[1] < n[1]; ++i[1])
                for (i[2] = 0; i[2] < n[2]; ++i[2]) {
                    Double3 p, v;
                    for (int j = 0; j < 3; ++j) {
                        const double t = (i[j] + 0.5) / n[j];
                        p[j] = pos[j] + (t * size[j] + b.min[j]);
                        v[j] = t - 0.5;
                    }
                    impl->debris(pos,state,p,v);
                }
    }
}

void ParticleEngine::crack(Int3 pos, int face, bool sound) {
    const int state = eventState(cb,pos);
    if (face < 0 || face > 5 || cb.air(pos)) return;
    if (sound && cb.blockSound) cb.blockSound(state,pos,true);
    if (cb.invisible(state) || !cb.terrain(state)) return;
    const auto shapes = eventShapes(cb,pos,state,true);
    if (shapes.empty()) return;
    const auto b = eventBounds(shapes);
    Double3 p;
    for (int j = 0; j < 3; ++j) {
        p[j] = pos[j] + levelRandom().nextDouble() * (b.max[j] - b.min[j] - 0.2f) + 0.1f + b.min[j];
        if (kSteps[face][j] < 0) p[j] = pos[j] + b.min[j] - 0.1f;
        if (kSteps[face][j] > 0) p[j] = pos[j] + b.max[j] + 0.1f;
    }
    auto& particle = impl->debris(pos,state,p,{});
    particle.power(0.2f);
    particle.scale(0.6f);
}

void ParticleEngine::brush(Int3 block, int face, Double3 hit, Double3 view, bool rightHand) {
    if (face < 0 || face > 5) return;
    const int state = eventState(cb,block);
    if (cb.terrain(state) && !cb.invisible(state)) {
        const auto& d = kSteps[face];
        const int sign = rightHand ? 1 : -1;
        const double dx = face < 2 ? view[2] : d[0]*0.1-d[2], dz = face < 2 ? -view[0] : d[0]+d[2]*0.1;
        if (face == 4) hit[0] -= 1e-6f;
        if (face == 2) hit[2] -= 1e-6f;
        auto& r = levelRandom();
        auto option = particleOption("block");
        option.blockState = state;
        for (int n = 7+r.nextInt(5); n > 0; --n)
            add(option,hit,{dx*sign*3*r.nextDouble(),0,dz*sign*3*r.nextDouble()});
    }
    const auto name = cb.blocks ? std::string_view(cb.blocks->type(state).name) : std::string_view();
    eventSound(cb,name == "minecraft:suspicious_sand" ? "item.brush.brushing.sand" :
                  name == "minecraft:suspicious_gravel" ? "item.brush.brushing.gravel" : "item.brush.brushing.generic",eventCenter(block),1,1);
}

namespace {
static void eventDripstone(ParticleEngine& engine, Int3 pos, float chance) {
    const auto& cb = engine.cb;
    const int state = eventState(cb,pos);
    if (eventProp(cb,state,"vertical_direction") != "down") return;
    Int3 above = pos;
    for (int i = 1; i < 11; ++i) {
        ++above[1];
        const int s = eventState(cb,above);
        if (cb.blocks && cb.blocks->type(state).name == cb.blocks->type(s).name) {
            if (eventProp(cb,s,"vertical_direction") != "down") return;
            continue;
        }
        ++above[1];
        int fluid = cb.fluid(above);
        const bool dry = cb.evaporates && cb.evaporates(above);
        if (!dry && cb.blocks && cb.blocks->type(eventState(cb,above)).name == "minecraft:mud") fluid = 1;
        if (chance >= 0.02f && fluid != 1 && fluid != 2) return;
        const EventBox box = eventBounds(eventShapes(cb,pos,state,true));
        const bool lava = fluid == 2 || fluid == 4 || (!fluid && dry);
        const auto option = !fluid && cb.dripstone ? cb.dripstone(above) : particleOption(lava ? "dripping_dripstone_lava" : "dripping_dripstone_water");
        engine.add(option,{pos[0] + (box.min[0]+box.max[0])/2, pos[1] + 0.25, pos[2] + (box.min[2]+box.max[2])/2});
        return;
    }
}
}  // namespace

void ParticleEngine::levelEvent(int id, Int3 pos, int data) {
    const auto it = impl->levelEvents.find(id);
    if (it == impl->levelEvents.end()) return;
    const std::string& event = it->second;
    const auto is = [&](auto... names) { return ((event == names) || ...); };
    auto& r = levelRandom();
    const auto center = eventCenter(pos);
    const auto [x,y,z] = pos;
    const auto emit = [&](const char* type, Double3 p, Double3 v = {}) { add(particleOption(type),p,v); };
    const auto sound = [&](const char* name, float volume = 1, float pitch = 1, bool delay = false) {
        eventSound(cb,name,center,volume,pitch,delay);
    };
    const auto soundTrial = [&](const char* name, float volume = 1) { sound(name,volume,eventPitch(r)*0.2f+1,true); };
    const auto area = [&](const char* first, const char* second, bool moving) {
        for (int i = 0; i < 20; ++i) {
            Double3 p = center;
            for (double& a : p) a += (r.nextDouble() - 0.5) * 2;
            const auto v = moving ? eventGaussian(r,0.02) : Double3{};
            emit(first,p,v);
            emit(second,p,v);
        }
    };
    const auto faces = [&](Particle option, int min, int max, int mask, bool sculk) {
        for (int d = 0; d < 6; ++d) {
            if (mask && !(mask & (1 << d))) continue;
            const int n = min + r.nextInt(max - min + 1);
            const double radius = !sculk ? 0.55 : mask ? 0.35 : d < 2 ? 0.65 : 0.57;
            const double spread = sculk ? 0.005f : 0.5;
            if (sculk) option.roll = d == (mask ? 1 : 0) ? kPi : 0;
            for (int i = 0; i < n; ++i) {
                Double3 v, p = center;
                for (double& a : v) a = r.nextDouble() * (spread * 2) - spread;
                for (int j = 0; j < 3; ++j) {
                    if (kSteps[d][j]) p[j] += kSteps[d][j] * radius, v[j] = 0;
                    else p[j] += r.nextDouble() - 0.5;
                }
                add(option,p,v);
            }
        }
    };
    if (is("PARTICLES_AND_SOUND_DESTROY_BLOCK","PARTICLES_DESTROY_BLOCK","PARTICLES_AND_SOUND_BRUSH_BLOCK_COMPLETE")) {
        if (data <= 0 || (cb.blocks && data >= cb.blocks->size())) return;
        if (cb.blockSound && is("PARTICLES_AND_SOUND_DESTROY_BLOCK") && !eventFlag(cb,data,BlockFacts::Air)) cb.blockSound(data,pos,false);
        if (is("PARTICLES_AND_SOUND_BRUSH_BLOCK_COMPLETE") && cb.blocks) {
            const auto& block = cb.blocks->type(data).name;
            if (block == "minecraft:suspicious_sand") sound("item.brush.brushing.sand.complete");
            if (block == "minecraft:suspicious_gravel") sound("item.brush.brushing.gravel.complete");
        }
        destroy(pos,data);
    } else if (is("PARTICLES_DESTROY_PROGRESS","PARTICLES_AND_SOUND_DESTROY_PROGRESS")) {
        crack(pos,std::clamp(data,0,5),is("PARTICLES_AND_SOUND_DESTROY_PROGRESS"));
    } else if (is("COMPOSTER_FILL")) {
        sound(data > 0 ? "block.composter.fill_success" : "block.composter.fill");
        double h = 0.03125;
        for (const auto& b : eventShapes(cb,pos,eventState(cb,pos),true))
            if (b.min[0] <= 0.5 && b.min[2] <= 0.5 && b.max[0] > 0.5 && b.max[2] > 0.5) h = std::max(h,b.max[1]+0.03125);
        for (int i = 0; i < 10; ++i) {
            const auto v = eventGaussian(r,0.02);
            emit("composter",{x+0.1875+0.625*r.nextFloat(), y+h+r.nextFloat()*(1-h), z+0.1875+0.625*r.nextFloat()},v);
        }
    } else if (is("LAVA_FIZZ","PARTICLES_WATER_EVAPORATING")) {
        if (is("LAVA_FIZZ")) sound("block.lava.extinguish",0.5f,2.6f+eventPitch(r)*0.8f);
        for (int i = 0; i < 8; ++i) emit(is("LAVA_FIZZ") ? "large_smoke" : "cloud",{x+r.nextDouble(),y+1.2,z+r.nextDouble()});
    } else if (is("REDSTONE_TORCH_BURNOUT")) {
        sound("block.redstone_torch.burnout",0.5f,2.6f+eventPitch(r)*0.8f);
        for (int i = 0; i < 5; ++i) emit("smoke",{x+r.nextDouble()*0.6+0.2,y+r.nextDouble()*0.6+0.2,z+r.nextDouble()*0.6+0.2});
    } else if (is("END_PORTAL_FRAME_FILL")) {
        sound("block.end_portal_frame.fill");
        for (int i = 0; i < 16; ++i) emit("smoke",{x+(5+r.nextDouble()*6)/16,y+0.8125,z+(5+r.nextDouble()*6)/16});
    } else if (is("DRIPSTONE_DRIP")) {
        eventDripstone(*this,pos,0);
    } else if (is("PARTICLES_AND_SOUND_PLANT_GROWTH","PARTICLES_BEE_GROWTH","PARTICLES_TURTLE_EGG_PLACEMENT")) {
        Int3 at = pos;
        bool spread = false, spawn = true;
        if (is("PARTICLES_AND_SOUND_PLANT_GROWTH") && cb.blocks) {
            const auto& name = cb.blocks->type(eventState(cb,pos)).name;
            const auto growth = impl->growth.find(name);
            if (growth != impl->growth.end()) {
                spread = growth->second >= 10;
                at[1] += growth->second % 10;
            } else spawn = spread = name == "minecraft:water";
        }
        const double h = spread || cb.air(at) ? 1 : eventBounds(eventShapes(cb,at,eventState(cb,at),true)).max[1];
        const double width = spread ? 3 : 0.5;
        const int count = spread ? int(std::uint32_t(data) * 3) : data;
        for (int i = 0; spawn && i < count; ++i) {
            const auto v = eventGaussian(r,0.02);
            const Double3 p{at[0]+(0.5-width)+r.nextDouble()*width*2, at[1]+r.nextDouble()*h, at[2]+(0.5-width)+r.nextDouble()*width*2};
            if (!spread || !cb.air(eventStep(particleCell(p),0))) emit("happy_villager",p,v);
        }
        if (is("PARTICLES_AND_SOUND_PLANT_GROWTH")) sound("item.bone_meal.use");
    } else if (is("PARTICLES_SHOOT_SMOKE","PARTICLES_SHOOT_WHITE_SMOKE")) {
        const auto& d = kSteps[std::abs(data % 6)];
        for (int i = 0; i < 10; ++i) {
            const double scale = r.nextDouble()*0.2+0.01;
            Double3 p;
            for (int j = 0; j < 3; ++j) p[j] = pos[j] + d[j]*0.6 + 0.5 + d[j]*0.01 + (r.nextDouble()-0.5)*d[2-j]*0.5;
            auto v = eventGaussian(r,0.01);
            for (int j = 0; j < 3; ++j) v[j] += d[j]*scale;
            emit(is("PARTICLES_SHOOT_SMOKE") ? "smoke" : "white_smoke",p,v);
        }
    } else if (is("PARTICLES_EYE_OF_ENDER_DEATH","PARTICLES_SPELL_POTION_SPLASH","PARTICLES_INSTANT_POTION_SPLASH")) {
        constexpr double pi = 3.141592653589793;
        const bool eye = is("PARTICLES_EYE_OF_ENDER_DEATH");
        Particle option = particleOption("item");
        option.item = newItemStack(eye ? "minecraft:ender_eye" : "minecraft:splash_potion");
        for (int i = 0; i < 8; ++i) add(option,{x+0.5,double(y),z+0.5},{r.nextGaussian()*0.15,r.nextDouble()*0.2,r.nextGaussian()*0.15});
        if (eye) {
            for (double a = 0; a < pi*2; a += pi/20) {
                const double c = std::cos(a), s = std::sin(a);
                for (int speed : {-5,-7}) emit("portal",{x+0.5+c*5,y-0.4,z+0.5+s*5},{c*speed,0,s*speed});
            }
        } else {
            option = particleOption(is("PARTICLES_SPELL_POTION_SPLASH") ? "effect" : "instant_effect");
            for (int i = 0; i < 100; ++i) {
                const double dist = r.nextDouble()*4, angle = r.nextDouble()*pi*2;
                const Double3 v{std::cos(angle)*dist,0.01+r.nextDouble()*0.5,std::sin(angle)*dist};
                const float brightness = 0.75f + r.nextFloat()*0.25f;
                option.power = float(dist);
                option.color = int(0xff000000u);
                for (int j : {0,8,16}) option.color |= int(float(data >> j & 255)/255*brightness*255) << j;
                add(option,{x+0.5+v[0]*0.1,y+0.3,z+0.5+v[2]*0.1},v);
            }
        }
    } else if (is("PARTICLES_DRAGON_FIREBALL_SPLASH")) {
        Particle option = particleOption("dragon_breath");
        for (int i = 0; i < 200; ++i) {
            option.power = r.nextFloat()*4;
            const float angle = r.nextFloat()*(kPi*2);
            const Double3 v{mth::cos(angle)*option.power, 0.01+r.nextDouble()*0.5, mth::sin(angle)*option.power};
            add(option,{x+v[0]*0.1,y+0.3,z+v[2]*0.1},v);
        }
        if (data == 1) sound("entity.dragon_fireball.explode",1,r.nextFloat()*0.1f+0.9f);
    } else if (is("PARTICLES_DRAGON_BLOCK_BREAK")) {
        emit("explosion",center);
    } else if (is("PARTICLES_SMASH_ATTACK")) {
        Particle option = particleOption("dust_pillar");
        option.blockState = eventState(cb,pos);
        for (int ring : {0,1}) {
            const float n = float(data)/(ring ? 1.5f : 3.0f);
            for (int i = 0; float(i) < n; ++i) {
                const double dx = ring ? 3.5*std::cos(i) : 0, dz = ring ? 3.5*std::sin(i) : 0;
                const Double3 p{x+0.5+dx+r.nextGaussian()/2,y+1.0,z+0.5+dz+r.nextGaussian()/2};
                add(option,p,eventGaussian(r,ring ? 0.05f : 0.2f));
            }
        }
    } else if (is("PARTICLES_DRAGON_EGG_TELEPORT","PARTICLES_SHULKER_TELEPORT","PARTICLES_CONSUME_EFFECT_TELEPORT","PARTICLES_ENDERMAN_TELEPORT")) {
        const int radius = is("PARTICLES_DRAGON_EGG_TELEPORT") ? 16 : is("PARTICLES_SHULKER_TELEPORT") ? 8 : 127;
        const bool mob = is("PARTICLES_ENDERMAN_TELEPORT");
        const Double3 target{double(x+(data>>16&255)-radius), double(y+(data>>8&255)-(radius == 127 ? 127 : 8)), double(z+(data&255)-radius)};
        for (int i = 0; i < 128; ++i) {
            const double a = r.nextDouble();
            Double3 v, p;
            for (double& t : v) t = (r.nextFloat()-0.5f)*0.2f;
            for (int j = 0; j < 3; ++j) {
                const double base = mth::lerp(a,target[j],double(pos[j])), u = r.nextDouble();
                if (mob) p[j] = j == 1 ? base+u*2.9f : base+(u-0.5)*0.6f*2;
                else p[j] = j == 1 ? base+u-0.5 : base+(u-0.5)+0.5;
            }
            emit("portal",p,v);
        }
    } else if (is("ANIMATION_END_GATEWAY_SPAWN")) {
        add(particleOption("explosion_emitter"),center,{},true,true);
        sound("block.end_gateway.spawn",10,(1+eventPitch(r)*0.2f)*0.7f);
    } else if (is("PARTICLES_ELECTRIC_SPARK") && data >= 0 && data < 3) {
        for (int n = 10+r.nextInt(10); n > 0; --n) {
            Double3 p = center, v{};
            for (int j = 0; j < 3; ++j) p[j] += (r.nextDouble()*2-1) * (data == j ? 0.5 : 0.125);
            v[data] = r.nextDouble()*2-1;
            emit("electric_spark",p,v);
        }
    } else if (is("PARTICLES_ELECTRIC_SPARK","PARTICLES_WAX_ON","PARTICLES_WAX_OFF","PARTICLES_SCRAPE","PARTICLES_EGG_CRACK")) {
        const char* name = is("PARTICLES_ELECTRIC_SPARK") ? "electric_spark" : is("PARTICLES_WAX_ON") ? "wax_on" :
                           is("PARTICLES_WAX_OFF") ? "wax_off" : is("PARTICLES_SCRAPE") ? "scrape" : "egg_crack";
        faces(particleOption(name),3,is("PARTICLES_EGG_CRACK") ? 6 : 5,0,false);
    } else if (is("PARTICLES_SCULK_CHARGE")) {
        const int n = data >> 6;
        if (n > 0) {
            const float amount = float(n);
            if (r.nextFloat() < 0.3f+amount*0.1f) {
                const float volume = 0.15f+0.02f*amount*amount*r.nextFloat();
                sound("block.sculk.charge",volume,0.4f+0.3f*amount*r.nextFloat());
            }
            faces(particleOption("sculk_charge"),0,n,data & 63,true);
        } else {
            sound("block.sculk.charge");
            const bool solid = eventFlag(cb,eventState(cb,pos),BlockFacts::FullCollision);
            for (int i = 0; i < (solid ? 40 : 20); ++i) {
                Double3 p = center, v;
                for (int j = 0; j < 3; ++j) {
                    const float u = 2*r.nextFloat()-1;
                    p[j] += u * (solid ? 0.45f : 0.25f);
                    v[j] = u * 0.07f;
                }
                emit("sculk_charge_pop",p,v);
            }
        }
    } else if (is("PARTICLES_SCULK_SHRIEK")) {
        Particle option = particleOption("shriek");
        for (int i = 0; i < 10; ++i) {
            option.ticks = i*5;
            add(option,center);
        }
        if (eventProp(cb,eventState(cb,pos),"waterlogged") != "true") sound("block.sculk_shrieker.shriek",2,0.6f+r.nextFloat()*0.4f);
    } else if (is("PARTICLES_MOBBLOCK_SPAWN","PARTICLES_TRIAL_SPAWNER_SPAWN","PARTICLES_TRIAL_SPAWNER_SPAWN_MOB_AT","PARTICLES_TRIAL_SPAWNER_SPAWN_ITEM")) {
        if (is("PARTICLES_TRIAL_SPAWNER_SPAWN_MOB_AT")) soundTrial("block.trial_spawner.spawn_mob");
        if (is("PARTICLES_TRIAL_SPAWNER_SPAWN_ITEM")) soundTrial("block.trial_spawner.spawn_item");
        area("smoke",!is("PARTICLES_MOBBLOCK_SPAWN") && data == 1 ? "soul_fire_flame" : "flame",false);
    } else if (is("PARTICLES_TRIAL_SPAWNER_DETECT_PLAYER","PARTICLES_TRIAL_SPAWNER_DETECT_PLAYER_OMINOUS","PARTICLES_TRIAL_SPAWNER_BECOME_OMINOUS")) {
        const bool activate = is("PARTICLES_TRIAL_SPAWNER_BECOME_OMINOUS");
        if (activate) soundTrial("block.trial_spawner.ominous_activate",data == 0 ? 0.3f : 1.0f);
        else soundTrial("block.trial_spawner.detect_player");
        const int n = 30 + (activate ? 0 : std::clamp(data,-6,10)*5);
        for (int i = 0; i < n; ++i) {
            const double a = (2*r.nextFloat()-1)*0.65, b = (2*r.nextFloat()-1)*0.65;
            emit(is("PARTICLES_TRIAL_SPAWNER_DETECT_PLAYER") ? "trial_spawner_detection" : "trial_spawner_detection_ominous",
                 {x+0.5+a,y+0.1+r.nextFloat()*0.8,z+0.5+b});
        }
        if (activate) area("trial_omen","soul_fire_flame",true);
    } else if (is("ANIMATION_TRIAL_SPAWNER_EJECT_ITEM","ANIMATION_VAULT_EJECT_ITEM")) {
        if (is("ANIMATION_TRIAL_SPAWNER_EJECT_ITEM")) soundTrial("block.trial_spawner.eject_item");
        for (int i = 0; i < 20; ++i) {
            const auto p = eventOffset(pos,r,0.4,0.2), v = eventGaussian(r,0.02);
            emit("small_flame",p,{v[0],v[1],v[2]*0.25});
            emit("smoke",p,v);
        }
    } else if (is("ANIMATION_VAULT_ACTIVATE","ANIMATION_VAULT_DEACTIVATE")) {
        const bool activate = is("ANIMATION_VAULT_ACTIVATE");
        if (activate) {
            const auto players = cb.vault ? cb.vault(pos) : std::nullopt;
            if (!players) return;
            const auto& d = kSteps[eventFacing(eventProp(cb,eventState(cb,pos),"facing"))];
            const Double3 hole{x+0.5+d[0]*0.5,y+1.75,z+0.5+d[2]*0.5};
            for (int player : *players) if (const auto e = cb.entity(player)) {
                auto v = e->pos;
                v[1] += e->height / 2;
                for (int j = 0; j < 3; ++j) v[j] -= hole[j];
                for (int n = 2+r.nextInt(4); n > 0; --n) {
                    auto u = v;
                    for (double& a : u) a += r.nextFloat()-0.5f;
                    emit("vault_connection",hole,u);
                }
            }
        }
        for (int i = 0; i < 20; ++i) {
            Double3 p;
            for (int j = 0; j < 3; ++j) {
                const double a = activate ? (j == 1 ? 0.25 : 0.1) : 0.4, b = activate ? (j == 1 ? 0.75 : 0.9) : 0.6;
                p[j] = pos[j] + (a+r.nextDouble()*(b-a));
            }
            if (activate) emit("smoke",p);
            emit(data == 0 ? "small_flame" : "soul_fire_flame",p,activate ? Double3{} : eventGaussian(r,0.02));
        }
        soundTrial(activate ? "block.vault.activate" : "block.vault.deactivate");
    } else if (is("ANIMATION_SPAWN_COBWEB")) {
        for (int i = 0; i < 10; ++i) {
            const auto v = eventGaussian(r,0.02);
            emit("poof",eventOffset(pos,r,0,1),v);
        }
        soundTrial("block.cobweb.place");
    } else if (is("ANIMATION_DRAGON_SUMMON_ROAR")) {
        sound("entity.ender_dragon.growl",64,0.8f+r.nextFloat()*0.3f);
    } else if (is("SOUND_SPELL_POTION_SPLASH","SOUND_INSTANT_POTION_SPLASH")) {
        sound("entity.splash_potion.break",1,r.nextFloat()*0.1f+0.9f);
    } else if (is("SOUND_EXTINGUISH_FIRE")) {
        if (data == 0 || MC >= 260400) sound("block.fire.extinguish",0.5f,2.6f+eventPitch(r)*0.8f);
        else if (data == 1) sound("entity.generic.extinguish_fire",0.7f,1.6f+eventPitch(r)*0.4f);
    } else if (is("SOUND_GHAST_WARNING","SOUND_GHAST_FIREBALL","SOUND_DRAGON_FIREBALL","SOUND_BLAZE_FIREBALL",
                  "SOUND_ZOMBIE_WOODEN_DOOR","SOUND_ZOMBIE_IRON_DOOR","SOUND_ZOMBIE_DOOR_CRASH","SOUND_WITHER_BLOCK_BREAK",
                  "SOUND_WITHER_BOSS_SHOOT","SOUND_BAT_LIFTOFF","SOUND_ZOMBIE_INFECTED","SOUND_ZOMBIE_CONVERTED",
                  "SOUND_ZOMBIE_TO_DROWNED","SOUND_HUSK_TO_ZOMBIE","SOUND_SKELETON_TO_STRAY","SOUND_DROWNED_TO_ZOMBIE")) {
        // 소리 전용 이벤트도 월드 난수를 쓰므로 뒤따르는 입자의 위치가 바뀐다.
        eventPitch(r);
    } else if (is("SOUND_ANVIL_BROKEN","SOUND_ANVIL_USED","SOUND_ANVIL_LAND","SOUND_PORTAL_TRAVEL","SOUND_PHANTOM_BITE",
                  "SOUND_GRINDSTONE_USED","SOUND_PAGE_TURN","SOUND_SMITHING_TABLE_USED","SOUND_POINTED_DRIPSTONE_LAND",
                  "SOUND_DRIP_LAVA_INTO_CAULDRON","SOUND_DRIP_WATER_INTO_CAULDRON","SOUND_WIND_CHARGE_SHOOT","SOUND_SULFUR_SPIKE_LAND",
                  "SOUND_ICICLE_LAND","SOUND_ZOMBIE_TO_FROSTBITE","SOUND_FROSTBITE_TO_ZOMBIE")) {
        r.nextFloat();
    }
}

void ParticleEngine::animateTick(Int3 center, LegacyRandom& animationRandom, int markerState) {
    for (int i = 0; i < 667; ++i) for (int range : {16,32}) {
        Int3 p = center;
        for (int& a : p) {
            const int first = levelRandom().nextInt(range);
            a = a + first - levelRandom().nextInt(range);
        }
        animateBlock(p, animationRandom, markerState);
    }
}

// rainHeight 는 강수가 멎는 칸 위의 y, raining 은 그 높이에서 눈 대신 비가 오는지 판정한다.
void ParticleEngine::weatherTick(std::int64_t gameTime, float rain, int radius) {
    if (!(rain > 0) || radius < 0 || !cb.rainHeight || !cb.raining) return;
    LegacyRandom random(std::int64_t(std::uint64_t(gameTime)*312987231ull));
    const auto eye = particleCell(camera);
    const int width = 2*radius+1;
    const Setting mode = particleSetting();
    const int n = int(0.225f*float(width*width)*rain*rain)/(mode == Setting::Decreased ? 2 : 1);
    std::optional<Int3> last;
    for (int i = 0; i < n; ++i) {
        const int x = eye[0]+(random.nextInt(width)-radius), z = eye[2]+(random.nextInt(width)-radius);
        const int y = cb.rainHeight(x,z);
        if (y > eye[1]+10 || y < eye[1]-10 || !cb.raining({x,y,z})) continue;
        const Int3 p{x,y-1,z};
        last = p;
        if (mode == Setting::Minimal) break;
        const double u = random.nextDouble(), v = random.nextDouble();
        const int state = eventState(cb,p);
        double height = cb.fluidHeight(p);
        for (const auto& box : eventShapes(cb,p,state,false))
            if (box.min[0] <= u && u < box.max[0] && box.min[2] <= v && v < box.max[2]) height = std::max(height,box.max[1]);
        const auto name = cb.blocks ? std::string_view(cb.blocks->type(state).name) : std::string_view();
        const int fluid = cb.fluid(p);
        const bool hot = fluid == 2 || fluid == 4 || name == "minecraft:magma_block" ||
            ((name == "minecraft:campfire" || name == "minecraft:soul_campfire") && eventProp(cb,state,"lit") == "true");
        add(particleOption(hot ? "smoke" : "rain"),{x+u,p[1]+height,z+v});
    }
    if (last && random.nextInt(3) < impl->rainSoundTime++) {
        impl->rainSoundTime = 0;
        const bool above = (*last)[1] > eye[1]+1 && cb.rainHeight(eye[0],eye[2]) > eye[1];
        eventSound(cb,above ? "weather.rain.above" : "weather.rain",eventCenter(*last),above ? 0.1f : 0.2f,above ? 0.5f : 1.0f);
    }
}

namespace {
static void eventDrip(ParticleEngine& engine, Int3 p, const char* type, bool solid, bool honey = false) {
    const auto& world = engine.cb;
    auto& r = engine.levelRandom();
    if (world.fluid(p) || (honey && r.nextFloat() < 0.3f)) return;
    const int state = eventState(world,p);
    auto b = eventBounds(eventShapes(world,p,state,false));
    if (b.max[1] < 1) {
        if (!solid) return;
        b = {{0,1,0},{1,1,1}};
    } else {
        if (world.tag && world.tag(state,"minecraft:impermeable")) return;
        if (b.min[1] <= 0) {
            const Int3 below = eventStep(p,0);
            const int under = eventState(world,below);
            if (world.fluid(below) || (eventBounds(eventShapes(world,below,under,false)).max[1] >= 1 &&
                (!honey || eventFlag(world,under,BlockFacts::FullCollision)))) return;
            b.min[1] = 0;
        }
    }
    engine.add(particleOption(type),{mth::lerp(r.nextDouble(),p[0]+b.min[0],p[0]+b.max[0]),p[1]+b.min[1]-0.05,
                                     mth::lerp(r.nextDouble(),p[2]+b.min[2],p[2]+b.max[2])});
}
}  // namespace

void ParticleEngine::animateBlock(Int3 pos, LegacyRandom& r, int markerState) {
    const auto [x,y,z] = pos;
    const auto center = eventCenter(pos);
    const int state = eventState(cb,pos);
    const auto below = eventStep(pos,0), above = eventStep(pos,1);
    const auto emit = [&](const char* name, Double3 p, Double3 v = {}) { add(particleOption(name),p,v); };
    auto& level = levelRandom();
    const auto soundFluid = [&](const char* name, Double3 p) {
        const float volume = 0.2f + r.nextFloat()*0.2f;
        eventSound(cb,name,p,volume,0.9f+r.nextFloat()*0.15f);
    };
    const auto sturdy = [&](Int3 p, int d) { return cb.blocks && ((*cb.blocks)[eventState(cb,p)].sturdy & (1 << d)); };
    const auto flag = [&](Int3 p, BlockFacts::Flag bit) { return eventFlag(cb,eventState(cb,p),bit); };
    const auto nameAt = [&](Int3 p) -> std::string_view { return cb.blocks ? cb.blocks->type(eventState(cb,p)).name : std::string_view(); };
    const auto tagged = [&](Int3 p, const char* tag) { return cb.tag && cb.tag(eventState(cb,p),tag); };
    const auto prop = [&](const char* key){ return eventProp(cb,state,key); };
    const auto num = [&](const char* key) { return std::atoi(prop(key).c_str()); };
    const std::string* animated = nullptr;
    if (cb.blocks) {
        auto& known = impl->animateByBlock;  // 틱마다 1,334칸을 보므로 이름으로 찾지 않는다
        if (known.empty()) for (const BlockType& t : cb.blocks->types) {
            const auto it = impl->animateClasses.find(t.name);
            known.push_back(it == impl->animateClasses.end() ? nullptr : &it->second);
        }
        animated = known[std::size_t((*cb.blocks)[state].block)];
    }
    if (animated) {
        const auto name = nameAt(pos);
        const auto& spec = *animated;
        const auto delim = spec.find('/');
        const auto kind = std::string_view(spec).substr(0,delim);
        const auto is = [&](auto... k) { return ((kind == k) || ...); };
        const auto facing = [&] { return eventFacing(prop("facing")); };
        const auto spark = [&](Double3 p, float scale = 1) {
            auto option = particleOption("dust");
            option.color = 0xff0000;
            option.scale = scale;
            add(option,p);
        };
        if (is("TorchBlock","WallTorchBlock")) {
            Double3 p{x+0.5,y+0.7,z+0.5};
            if (is("WallTorchBlock")) {
                const auto& d = kSteps[opposite(facing())];
                p[0] += 0.27*d[0]; p[1] += 0.22; p[2] += 0.27*d[2];
            }
            emit("smoke",p);
            add(particleOption(spec.substr(delim+1)),p);
        } else if (is("RedstoneTorchBlock","RedstoneWallTorchBlock","RepeaterBlock")) {
            const bool repeater = is("RepeaterBlock");
            if (prop(repeater ? "powered" : "lit") == "true") {
                auto p = center;
                p[1] = y + (repeater ? 0.4 : 0.7);
                for (double& a : p) a += (r.nextDouble()-0.5)*0.2;
                if (repeater) {
                    const float t = r.next(1) ? float(num("delay")*2-1)/16 : -5.0f/16;
                    for (int j : {0,2}) p[j] += t*float(kSteps[facing()][j]);
                } else if (is("RedstoneWallTorchBlock")) {
                    for (int j : {0,2}) p[j] += 0.27*kSteps[opposite(facing())][j];
                    p[1] += 0.22;
                }
                spark(p);
            }
        } else if (is("LeverBlock") && prop("powered") == "true" && r.nextFloat() < 0.25f) {
            const int d = opposite(facing()), side = prop("face") == "wall" ? d : prop("face") == "floor" ? 0 : 1;
            auto p = center;
            for (int j = 0; j < 3; ++j) p[j] = p[j]+0.1*kSteps[d][j]+0.2*kSteps[side][j];
            spark(p,0.5f);
        } else if (is("RedStoneOreBlock") && prop("lit") == "true") {
            for (int d = 0; d < 6; ++d) if (!flag(eventStep(pos,d),BlockFacts::SolidRender)) {
                Double3 p;
                for (int j = 0; j < 3; ++j) p[j] = pos[j] + (kSteps[d][j] ? 0.5+0.5625*kSteps[d][j] : level.nextFloat());
                spark(p);
            }
        } else if (is("RedstoneWireBlock") && num("power")) {
            const float f = float(num("power"))/15;
            Particle option = particleOption("dust");
            option.color = int(0xff000000u) | int((f*0.6f+0.4f)*255)<<16 | int(std::max(0.0f,f*f*0.7f-0.5f)*255)<<8;
            const auto wire = [&](int side, int along, float start, float span) {
                if (r.nextFloat() >= 0.2f*span) return;
                const float t = start+span*r.nextFloat();
                Double3 p;
                for (int j = 0; j < 3; ++j) p[j] = pos[j]+(0.5+0.4375*kSteps[side][j]+t*float(kSteps[along][j]));
                add(option,p);
            };
            for (const char* side : {"north","east","south","west"}) {
                const auto connection = prop(side);
                const int d = eventFacing(side);
                if (connection == "up") wire(d,1,-0.5f,1);
                wire(0,d,0,connection == "none" ? 0.3f : 0.5f);
            }
        } else if (is("FurnaceBlock","BlastFurnaceBlock","SmokerBlock") && prop("lit") == "true") {
            const bool blast = is("BlastFurnaceBlock"), smoker = is("SmokerBlock");
            if (r.nextDouble() < 0.1) eventSound(cb,blast ? "block.blastfurnace.fire_crackle" : smoker ? "block.smoker.smoke" :
                                                       "block.furnace.fire_crackle",{x+0.5,double(y),z+0.5},1,1);
            Double3 p{x+0.5,y+1.1,z+0.5};
            if (!smoker) {
                const auto& d = kSteps[facing()];
                const double u = r.nextDouble()*0.6-0.3;
                for (int j : {0,2}) p[j] += d[j] ? d[j]*0.52 : u;
                p[1] = y+r.nextDouble()*(blast ? 9 : 6)/16;
            }
            emit("smoke",p);
            if (is("FurnaceBlock")) emit("flame",p);
        } else if (is("CampfireBlock") && prop("lit") == "true") {
            if (!r.nextInt(10)) {
                const float volume = 0.5f+r.nextFloat();
                eventSound(cb,"block.campfire.crackle",center,volume,r.nextFloat()*0.7f+0.6f);
            }
            if (name == "minecraft:campfire" && !r.nextInt(5))
                for (int i = 0; i < r.nextInt(1)+1; ++i) emit("lava",center,{r.nextFloat()/2,5e-5,r.nextFloat()/2});
        } else if (is("AbstractCandleBlock") && prop("lit") == "true" && delim != std::string::npos) {
            std::istringstream variants(spec.substr(delim+1));
            std::string offsets;
            const int candles = std::max(1,num("candles"));
            for (int i = 0; i < candles; ++i) std::getline(variants,offsets,';');
            std::replace(offsets.begin(),offsets.end(),',',' ');
            std::istringstream points(offsets);
            Double3 p;
            while (points >> p[0] >> p[1] >> p[2]) {
                for (int j = 0; j < 3; ++j) p[j] += pos[j];
                const float chance = r.nextFloat();
                if (chance < 0.3f) emit("smoke",p);
                if (chance < 0.17f) {
                    const float volume = 1+r.nextFloat();
                    eventSound(cb,"block.candle.ambient",{p[0]+0.5,p[1]+0.5,p[2]+0.5},volume,r.nextFloat()*0.7f+0.3f);
                }
                emit("small_flame",p);
            }
        } else if (is("BaseFireBlock")) {
            if (!r.nextInt(24)) {
                const float volume = 1+r.nextFloat();
                eventSound(cb,"block.fire.ambient",center,volume,r.nextFloat()*0.7f+0.3f);
            }
            const auto burns = [&](Int3 p) { return name == "minecraft:soul_fire" || (cb.burnable && cb.burnable(eventState(cb,p))); };
            if (burns(below) || sturdy(below,1)) {
                for (int i = 0; i < 3; ++i) emit("large_smoke",{x+r.nextDouble(),y+r.nextDouble()*0.5+0.5,z+r.nextDouble()});
            } else for (int d : {4,5,2,3,1}) if (burns(eventStep(pos,d)))
                for (int i = 0; i < 2; ++i) {
                    Double3 p;
                    for (int j = 0; j < 3; ++j) {
                        const int side = kSteps[d][j];
                        const double t = r.nextDouble();
                        p[j] = side < 0 ? pos[j]+t*0.1f : side ? pos[j]+1-t*0.1f : pos[j]+t;
                    }
                    emit("large_smoke",p);
                }
        } else if (is("BubbleColumnBlock")) {
            const bool drag = prop("drag") == "true";
            if (drag) {
                auto option = particleOption("current_down");
                if constexpr (MC >= 260400) option.scale = 0.5f;  // WaterCurrentDownParticleOptions.DEFAULT
                add(option,{x+0.5,y+0.8,double(z)},{},false,true);
            } else {
                auto option = particleOption("bubble_column_up");
                if constexpr (MC >= 260400) option.power = 0.5f;  // BubbleColumnUpParticleOptions.HALF_POP
                add(option,{x+0.5,double(y),z+0.5},{0,0.04,0},false,true);
                add(option,{double(x)+r.nextFloat(),double(y)+r.nextFloat(),double(z)+r.nextFloat()},{0,0.04,0},false,true);
            }
            if (!r.nextInt(200)) soundFluid(drag ? "block.bubble_column.whirlpool_ambient" : "block.bubble_column.upwards_ambient",
                                             {double(x),double(y),double(z)});
        } else if (is("PotentSulfurBlock") && prop("potent_sulfur_state") != "dry" && cb.fluid(above) == 1) {
            for (int i = 0; i < 2; ++i)
                add(particleOption("sulfur_bubbles"),{double(x)+r.nextFloat(),y+1.0+r.nextFloat(),double(z)+r.nextFloat()},{},false,true);
            if (!r.nextInt(10)) eventSound(cb,"block.potent_sulfur.noxious_gas",{double(x),double(y),double(z)},1,1);
        } else if (is("BeehiveBlock") && num("honey_level") >= 5) {
            for (int i = 0; i < r.nextInt(1)+1; ++i) eventDrip(*this,pos,"dripping_honey",false,true);
        } else if (is("BrewingStandBlock")) {
            emit("smoke",{x+0.4+r.nextFloat()*0.2,y+0.7+r.nextFloat()*0.3,z+0.4+r.nextFloat()*0.2});
        } else if (is("PointedDripstoneBlock") && prop("vertical_direction") == "down" && prop("thickness") == "tip" && prop("waterlogged") != "true") {
            const float chance = r.nextFloat();
            if (chance <= 0.12f) eventDripstone(*this,pos,chance);
#if MC >= 260400
        } else if (is("IcicleBlock") && prop("vertical_direction") == "down" && prop("thickness") == "tip" && prop("waterlogged") != "true") {
            if (r.nextFloat() <= 0.02f) {
                const EventBox box = eventBounds(eventShapes(cb,pos,state,true));
                auto option = particleOption("falling_dust");
                option.blockState = cb.blocks->defaultState("minecraft:snow");
                add(option,{x+(box.min[0]+box.max[0])/2,y+0.25,z+(box.min[2]+box.max[2])/2});
            }
        } else if (is("IceBlock")) {  // AmbientIceBlockSoundsPlayer
            if (!r.nextInt(10000) && nameAt(below) == "minecraft:water" && cb.air(above)) {
                bool all = true;
                for (int d = 2; d < 6; ++d) for (int i = 1; i <= 8; ++i) all = all && tagged(eventStep(pos,d,i),"minecraft:triggers_ambient_ice_block_sounds");
                if (all) eventSound(cb,"block.ice.ambient",{double(x),double(y),double(z)},1,1);
            }
        } else if (is("IceCrystalBlock")) {
            if (!r.nextInt(250) && tagged(below,"minecraft:triggers_ambient_ice_crystal_sounds"))
                eventSound(cb,"block.ice_crystal.ambient",{double(x),double(y),double(z)},1,1);
#endif
        } else if (is("WetSpongeBlock","CryingObsidianBlock") && (is("WetSpongeBlock") || !r.nextInt(5))) {
            const int d = r.nextInt(6);
            if (d != 1 && !sturdy(eventStep(pos,d),opposite(d))) {
                Double3 p{double(x),double(y),double(z)};
                if (is("CryingObsidianBlock")) {
                    for (int j = 0; j < 3; ++j) p[j] += kSteps[d][j] ? 0.5+kSteps[d][j]*0.6 : r.nextDouble();
                    emit("dripping_obsidian_tear",p);
                } else {
                    if (!d) p[0] += r.nextDouble(), p[1] -= 0.05, p[2] += r.nextDouble();
                    else {
                        p[1] += r.nextDouble()*0.8;
                        p[d >= 4 ? 2 : 0] += r.nextDouble();
                        p[d >= 4 ? 0 : 2] += d%2 ? 1.1 : 0.05;
                    }
                    emit("dripping_water",p);
                }
            }
        } else if (is("SandBlock","BrushableBlock","FallingBlock")) {
            if (!r.nextInt(16) && (cb.air(below) || tagged(below,"minecraft:fire") || flag(below,BlockFacts::Replaceable) ||
                                   nameAt(below) == "minecraft:water" || nameAt(below) == "minecraft:lava")) {
                auto option = particleOption("falling_dust");
                option.blockState = state;
                add(option,{x+r.nextDouble(),y-0.05,z+r.nextDouble()});
            }
            if (is("SandBlock") && nameAt(above) == "minecraft:air" && !r.nextInt(2100) && cb.worldSurface) {
                int count = 0;
                for (int d : {2,5,3,4}) {
                    Int3 at = eventStep(pos,d,8);
                    const int surface = cb.worldSurface(at[0],at[2])-1;
                    const bool far = std::abs(surface-y) > 5;
                    at[1] = far ? y+5 : surface;
                    for (int n = far ? 10 : 1; n > 0; --n,--at[1])
                        if (cb.air(eventStep(at,1)) && tagged(at,"minecraft:triggers_ambient_desert_sand_block_sounds")) { ++count; break; }
                }
                if (count >= (MC >= 260400 ? 3 : 4)) eventSound(cb,"block.sand.idle",{double(x),double(y),double(z)},1,1);
            }
        } else if (is("LeavesBlock","FallingParticlesLeavesBlock")) {
            if (cb.raining && cb.raining(above) && r.nextInt(15) == 1 && (!flag(below,BlockFacts::SolidRender) || !sturdy(below,1)))
                emit("dripping_water",{x+r.nextDouble(),y-0.05,z+r.nextDouble()});
            if (name.find("poplar_leaves") != std::string_view::npos && !r.nextInt(300)) {
                int logs = 0, leaves = 0;
                for (int d : {2,5,3,4}) {
                    const auto at = eventStep(pos,d);
                    if (tagged(at,"minecraft:required_for_poplar_leaf_ambience")) ++logs;
                    if (nameAt(at) == name) ++leaves;
                }
                if (logs == 1 && leaves == 3) eventSound(cb,"block.poplar_leaves.ambient",{double(x),double(y),double(z)},1,1);
            }
            if (delim != std::string::npos && r.nextFloat() < std::stof(spec.substr(delim+1)) && !sturdy(below,1)) {
                const auto type = spec.substr(spec.rfind('/')+1);
                auto option = particleOption(type);
                if (type == "tinted_leaves") option.color = cb.tint(state,pos,false);
                add(option,{x+r.nextDouble(),y-0.05,z+r.nextDouble()});
            }
        } else if (is("SporeBlossomBlock")) {
            emit("falling_spore_blossom",{x+r.nextDouble(),y+0.7,z+r.nextDouble()});
            for (int i = 0; i < 14; ++i) {
                const Int3 p{x+(r.nextInt(21)-10),y-r.nextInt(10),z+(r.nextInt(21)-10)};
                if (!flag(p,BlockFacts::FullCollision)) emit("spore_blossom_air",eventOffset(p,r,0,1));
            }
        } else if (is("DriedGhastBlock")) {
            const bool wet = prop("waterlogged") == "true";
            if (!r.nextInt(40) && (wet || tagged(below,"minecraft:triggers_ambient_dried_ghast_block_sounds")))
                eventSound(cb,wet ? "block.dried_ghast.ambient_water" : "block.dried_ghast.ambient",center,1,1);
            if (!r.nextInt(6)) {
                if (wet) {
                    const Double3 at{x+0.5+(r.nextFloat()*2-1)/3,y+0.5+0.4,z+0.5+(r.nextFloat()*2-1)/3};
                    emit("happy_villager",at,{0,r.nextFloat(),0});
                } else emit("white_smoke",center,{0,0.02,0});
            }
        } else if (is("WitherRoseBlock")) {
            const auto box = eventBounds(eventShapes(cb,pos,state,true));
            for (int i = 0; i < 3; ++i) if (r.next(1))
                emit("smoke",{x+(box.min[0]+box.max[0])/2+r.nextDouble()/5, y+(0.5-r.nextDouble()), z+(box.min[2]+box.max[2])/2+r.nextDouble()/5});
        } else if (is("MyceliumBlock") && !r.nextInt(10)) {
            emit("mycelium",{x+r.nextDouble(),y+1.1,z+r.nextDouble()});
        } else if (is("FireflyBushBlock")) {
            // fireflySounds 는 환경 속성과 잎을 뺀 높이 조건을 함께 본다.
            if (!r.nextInt(30) && cb.fireflySounds && cb.fireflySounds(pos)) eventSound(cb,"block.firefly_bush.idle",center,1,1);
            const int light = cb.light(pos);
            if ((cb.brightness ? cb.brightness(pos) : std::max(light>>20 & 15,light>>4 & 15)) <= 13 && r.nextDouble() <= 0.7)
                emit("firefly",{x+r.nextDouble()*10-5,y+r.nextDouble()*5,z+r.nextDouble()*10-5});
        } else if (is("EnchantingTableBlock")) {
            for (int k = -2; k <= 2; ++k) for (int j = 0; j <= 1; ++j) for (int i = -2; i <= 2; ++i)
                if ((std::abs(i) == 2 || std::abs(k) == 2) && !r.nextInt(16) &&
                    tagged({x+i,y+j,z+k},"minecraft:enchantment_power_provider") &&
                    tagged({x+i/2,y+j,z+k/2},"minecraft:enchantment_power_transmitter"))
                    emit("enchant",{x+0.5,y+2.0,z+0.5},{float(i)+r.nextFloat()-0.5,float(j)-r.nextFloat()-1,float(k)+r.nextFloat()-0.5});
        } else if (is("EndRodBlock")) {
            Double3 p;
            for (int j = 0; j < 3; ++j) p[j] = pos[j]+0.55-r.nextFloat()*0.1f;
            const float a = r.nextFloat();
            const double offset = 0.4f-(a+r.nextFloat())*0.4f;
            if (!r.nextInt(5)) {
                for (int j = 0; j < 3; ++j) p[j] += offset*kSteps[facing()][j];
                emit("end_rod",p,eventGaussian(r,0.005));
            }
        } else if (is("EndPortalBlock")) {
            emit("smoke",{x+r.nextDouble(),y+0.8,z+r.nextDouble()});
        } else if (is("EnderChestBlock")) {
            for (int i = 0; i < 3; ++i) {
                const int a = r.nextInt(2)*2-1, b = r.nextInt(2)*2-1;
                const Double3 p{x+0.5+0.25*a,float(y)+r.nextFloat(),z+0.5+0.25*b};
                emit("portal",p,{r.nextFloat()*float(a),(r.nextFloat()-0.5)*0.125,r.nextFloat()*float(b)});
            }
        } else if (is("NetherPortalBlock","EndGatewayBlock")) {
            const bool gateway = is("EndGatewayBlock");
            int count = gateway ? 0 : 4;
            if (gateway) {
                for (int d = 0; d < 6; ++d)
                    if (cb.blocks->shouldRenderFace((*cb.blocks)[state],(*cb.blocks)[eventState(cb,eventStep(pos,d))],d)) ++count;
            } else if (!r.nextInt(100)) eventSound(cb,"block.portal.ambient",center,0.5f,r.nextFloat()*0.4f+0.8f);
            for (int i = 0; i < count; ++i) {
                auto p = eventOffset(pos,r,0,1);
                Double3 v;
                for (double& a : v) a = ((gateway ? r.nextDouble() : r.nextFloat())-0.5)*0.5;
                const int flip = r.nextInt(2)*2-1;
                const int j = (gateway ? r.next(1) != 0 : nameAt(eventStep(pos,4)) == name || nameAt(eventStep(pos,5)) == name) ? 2 : 0;
                p[j] = pos[j]+0.5+0.25*flip;
                v[j] = r.nextFloat()*2*float(flip);
                emit("portal",p,v);
            }
        } else if (is("RespawnAnchorBlock") && num("charges")) {
            if (!r.nextInt(100)) eventSound(cb,"block.respawn_anchor.ambient",center,1,1);
            const Double3 p{x+0.5+(0.5-r.nextDouble()),y+1.0,z+0.5+(0.5-r.nextDouble())};
            emit("reverse_portal",p,{0,r.nextFloat()*0.04,0});
        } else if (is("SculkSensorBlock") && prop("sculk_sensor_phase") == "active") {
            const int d = r.nextInt(6);
            if (d >= 2) {
                auto p = center;
                for (int j : {0,2}) p[j] += kSteps[d][j] ? kSteps[d][j]*0.6 : 0.5-r.nextDouble();
                p[1] = y+0.25;
                auto option = particleOption("dust_color_transition");
                option.color = 3790560;
                option.toColor = 0xff0000;
                add(option,p,{0,r.nextFloat()*0.04,0});
            }
        } else if (is("LightningRodBlock") && cb.thunderTick >= 0 && level.nextInt(200) <= cb.thunderTick && cb.worldSurface && y == cb.worldSurface(x,z)-1) {
            const int axis = facing() < 2 ? 1 : facing() < 4 ? 2 : 0;
            for (int n = 1+level.nextInt(2); n > 0; --n) {
                Double3 p = center, v{};
                for (int j = 0; j < 3; ++j) p[j] += (level.nextDouble()*2-1) * (axis == j ? 0.5 : 0.125);
                v[axis] = level.nextDouble()*2-1;
                emit("electric_spark",p,v);
            }
        } else if (is("HangingMossBlock") && !r.nextInt(500)) {
            if (tagged(above,"minecraft:pale_oak_logs") || nameAt(above) == "minecraft:pale_oak_leaves")
                eventSound(cb,"block.pale_hanging_moss.idle",{double(x),double(y),double(z)},1,1);
        } else if (is("ShortDryGrassBlock","TallDryGrassBlock","DryVegetationBlock")) {
            const bool dead = is("DryVegetationBlock");
            const char* tag = "minecraft:triggers_ambient_desert_dry_vegetation_block_sounds";
            if (!r.nextInt(dead ? 130 : 200) && !(dead && (nameAt(below) == "minecraft:red_sand" || tagged(below,"minecraft:terracotta")) && r.nextInt(3)) &&
                tagged(below,tag) && tagged(eventStep(below,0),tag))
                eventSound(cb,dead ? "block.deadbush.idle" : "block.dry_grass.ambient",dead ? Double3{double(x),double(y),double(z)} : camera,1,1);
        } else if (is("EyeblossomBlock") && name == "minecraft:open_eyeblossom" && !r.nextInt(700) && nameAt(below) == "minecraft:pale_moss_block") {
            eventSound(cb,"block.eyeblossom.idle",{double(x),double(y),double(z)},1,1);
        } else if (is("CreakingHeartBlock") && cb.creaking && cb.creaking(pos) && prop("creaking_heart_state") != "uprooted" && !r.nextInt(16)) {
            bool enclosed = true;
            for (int d = 0; d < 6; ++d) enclosed = enclosed && tagged(eventStep(pos,d),"minecraft:pale_oak_logs");
            if (enclosed) eventSound(cb,"block.creaking_heart.idle",{double(x),double(y),double(z)},1,1);
        }
    }

    // 유체 애니메이션 뒤의 물방울과 환경 입자는 월드 쪽 난수를 쓴다.
    const int fluid = cb.fluidOf ? cb.fluidOf(state) : cb.fluid(pos);  // 틱마다 1,334칸이라 같은 칸을 또 찾지 않는다
    if (fluid) {
        const bool water = fluid == 1 || fluid == 3;
        if (water) {
            if (fluid == 3 && !eventFlag(cb,state,BlockFacts::FluidFalling)) {
                if (!r.nextInt(64)) {
                    const float volume = r.nextFloat()*0.25f+0.75f;
                    eventSound(cb,"block.water.ambient",center,volume,r.nextFloat()+0.5f);
                }
            } else if (!r.nextInt(10)) emit("underwater",eventOffset(pos,r,0,1));
        } else if (cb.air(above) && !flag(above,BlockFacts::SolidRender)) {
            if (!r.nextInt(100)) {
                const Double3 p{x+r.nextDouble(),y+1.0,z+r.nextDouble()};
                emit("lava",p);
                soundFluid("block.lava.pop",p);
            }
            if (!r.nextInt(200)) soundFluid("block.lava.ambient",{double(x),double(y),double(z)});
        }
        if (!level.nextInt(10)) eventDrip(*this,below,water ? "dripping_water" : "dripping_lava",sturdy(pos,0));
    }
    if (markerState >= 0 && (cb.blocks ? markerState < cb.blocks->size() && (*cb.blocks)[state].block == (*cb.blocks)[markerState].block : state == markerState)) {
        auto option = particleOption("block_marker");
        option.blockState = state;
        add(option,center);
    }
    if (cb.ambient && !eventFlag(cb,state,BlockFacts::FullCollision))
        for (const auto& pair : cb.ambient(pos)) if (level.nextFloat() <= pair.second) add(pair.first,eventOffset(pos,level,0,1));
}

namespace {
using EventEntity = ParticleEngine::Entity;
static Double3 eventEntityPoint(const EventEntity& e, LegacyRandom& r, double spread) {
    return {e.pos[0]+e.width*((r.nextDouble()*2-1)*spread), e.pos[1]+e.height*r.nextDouble(), e.pos[2]+e.width*((r.nextDouble()*2-1)*spread)};
}
static Double3 eventLook(const EventEntity& e) {
    const float a = e.pitch*kDegToRad, b = -e.yaw*kDegToRad;
    return {mth::sin(b)*mth::cos(a),-mth::sin(a),mth::cos(b)*mth::cos(a)};
}
static void eventSprint(ParticleEngine& engine, const EventEntity& e, LegacyRandom& r) {
    Double3 p = e.pos;
    p[1] -= 0.2f;
    const auto at = e.support.value_or(particleCell(p));
    const int block = eventState(engine.cb,at);
    if (!engine.cb.invisible(block)) {
        Particle option = particleOption("block");
        option.blockState = block;
        p[1] = e.pos[1]+0.1;
        const auto feet = particleCell(e.pos);
        for (int j : {0,2}) {
            p[j] += (r.nextDouble()-0.5)*e.width;
            if (at[j] != feet[j]) p[j] = std::clamp(p[j],double(at[j]),at[j]+1.0);
        }
        engine.add(option,p,{e.vel[0]*-4,1.5,e.vel[2]*-4});
    }
}
static void eventItemBreak(ParticleEngine& engine, const EventEntity& e, LegacyRandom& r, const ItemStack& item, bool fox, int eating = 0) {
    if (item.empty()) return;
    if (!eating && !fox && !e.silent) {
        if (const Nbt* sound = item.component("minecraft:break_sound")) {
            const float pitch = 0.8f+r.nextFloat()*0.4f;
            const auto* id = sound->type == Nbt::String ? sound : sound->find("sound_id");
            if (id) engine.cb.play(id->text,e.pos,0.8f,pitch,false);
        }
    }
    const float sx = mth::sin(-e.pitch*kDegToRad), cx = mth::cos(-e.pitch*kDegToRad);
    const float sy = mth::sin(-e.yaw*kDegToRad), cy = mth::cos(-e.yaw*kDegToRad);
    const auto rotate = [&](double x, double y, double z) {
        const double w = z*cx-y*sx;
        return Double3{x*cy+w*sy,y*cx+z*sx,w*cy-x*sy};
    };
    Particle option = particleOption("item");
    option.item = item;
    for (int i = 0; i < (fox ? 8 : eating ? eating : 5); ++i) {
        const double dx = (r.nextFloat()-0.5)*0.1;
        auto v = rotate(dx,r.nextFloat()*0.1+0.1,0), p = e.pos;
        if (fox) {
            const auto look = eventLook(e);
            for (int j : {0,2}) p[j] += look[j]/2;
        } else {
            const double py = -r.nextFloat()*0.6-0.3;
            const auto offset = rotate((r.nextFloat()-0.5)*0.3,py,0.6);
            p[1] += e.eyeHeight;
            for (int j = 0; j < 3; ++j) p[j] += offset[j];
        }
        v[1] += 0.05;
        engine.add(option,p,v);
    }
}
static void eventConsume(ParticleEngine& engine, const EventEntity& e, LegacyRandom& r, bool finish, [[maybe_unused]] int id) {
    const auto* c = e.item.component("minecraft:consumable");
    if (!c) return;
    const int duration = int(std::clamp(float(c->number("consume_seconds",1.6))*20,0.f,2147483520.f));
    if (!finish && (e.state < 0 || e.state%4 || duration-e.state <= int(float(duration)*0.21875f))) return;
    const bool drink = c->string("animation") == "drink";
#if MC >= 260400  // Consumable.emitParticlesAndSounds: 입자가 먼저고, 소리가 없으면 난수도 뽑지 않는다
    if (c->i32("has_consume_particles",1)) eventItemBreak(engine,e,r,e.item,false,finish ? 16 : 5);
    const Nbt* sound = c->find("sound");
    if (!sound) return;
    const float volume = drink ? 0.5f : r.next(1) ? 0.5f : 1.0f, pitch = drink ? r.nextFloat()*(1-0.9f)+0.9f : 1+0.2f*eventPitch(r);
    // 남이 먹는 소리는 서버가 보낸다 (Player.playSound)
    if (!e.silent && (engine.cb.localPlayer < 0 || id == engine.cb.localPlayer)) engine.cb.play(sound->type == Nbt::String ? sound->text : sound->string("sound_id"),e.pos,volume,pitch,false);
#else
    const float volume = r.next(1) ? 0.5f : 1.0f, pitch = 1+0.2f*eventPitch(r);
    const float drinkPitch = r.nextFloat()*(1-0.9f)+0.9f;
    if (c->i32("has_consume_particles",1)) eventItemBreak(engine,e,r,e.item,false,finish ? 16 : 5);
    if (!e.silent && (engine.cb.localPlayer < 0 || id == engine.cb.localPlayer))  // 남이 먹는 소리는 서버가 보낸다 (Player.playSound)
        engine.cb.play(c->string("sound","minecraft:entity.generic.eat"),e.pos,drink ? 0.5f : volume,drink ? drinkPitch : pitch,false);
#endif
}
static void eventPanda(ParticleEngine& engine, const EventEntity& e, LegacyRandom& r, float bodyYaw) {
    const double x = e.pos[0], eye = e.pos[1]+e.eyeHeight, z = e.pos[2];
    if (e.action == "sneezing" && e.state == 21) {
        engine.add(particleOption("sneeze"),{x-(e.width+1)*0.5*mth::sin(bodyYaw),eye-0.1f,z+(e.width+1)*0.5*mth::cos(bodyYaw)},
                   {e.vel[0],0,e.vel[2]});
        if (!e.silent) eventSound(engine.cb,"entity.panda.sneeze",e.pos,1,1);
    }
    if (e.action != "eating" || e.state%5 || e.item.empty()) return;
    const float volume = 0.5f+0.5f*float(r.nextInt(2)), pitch = eventPitch(r)*0.2f+1;
    if (!e.silent) eventSound(engine.cb,"entity.panda.eat",e.pos,volume,pitch);
    const float sx = mth::sin(-e.pitch*kDegToRad), cx = mth::cos(-e.pitch*kDegToRad);
    const float sy = mth::sin(-e.yaw*kDegToRad), cy = mth::cos(-e.yaw*kDegToRad);
    const float sb = mth::sin(-bodyYaw), cb = mth::cos(-bodyYaw);
    Particle option = particleOption("item");
    option.item = e.item;
    for (int i = 0; i < 6; ++i) {
        const double dx = (r.nextFloat()-0.5)*0.1, dy = r.nextFloat()*0.1+0.1, dz = (r.nextFloat()-0.5)*0.1;
        const double w = dz*cx-dy*sx;
        const double px = (r.nextFloat()-0.5)*0.8, py = -r.nextFloat()*0.6-0.3, pz = 1+(r.nextFloat()-0.5)*0.4;
        engine.add(option,{x+(px*cb+pz*sb),eye+1+py,z+(pz*cb-px*sb)},
                   {dx*cy+w*sy,dy*cx+dz*sx+0.05,w*cy-dx*sy});
    }
}
}  // namespace

void ParticleEngine::entityEvent(int id, int event) {
    const auto entity = cb.entity(id);
    if (!entity) return;
    const auto& e = *entity;
    auto& r = e.random ? *e.random : levelRandom();
    const auto [x,y,z] = e.pos;
    if (event == 0 && e.type == "minecraft:arrow" && e.color != -1) {
        auto option = particleOption("entity_effect");
        option.color = e.color | int(0xff000000u);
        for (int i = 0; i < 20; ++i) add(option,eventEntityPoint(e,r,0.5));
        return;
    }
    const auto found = impl->entityEvents.find(event);
    if (found == impl->entityEvents.end()) return;
    const auto& name = found->second;
    const auto is = [&](auto... names) { return ((name == names) || ...); };
    const auto around = [&](const char* type, int n, double dy, double speed) {
        const Particle option = particleOption(type);
        for (int i = 0; i < n; ++i) {
            const auto v = eventGaussian(r,speed);
            auto p = eventEntityPoint(e,r,1);
            p[1] += dy;
            add(option,p,v);
        }
    };
    if (is("PROTECTED_FROM_DEATH")) {
        track(id,particleOption("totem_of_undying"),30);
#if MC >= 260400
        if (!e.silent)
#endif
        eventSound(cb,"item.totem.use",e.pos,1,1);
    } else if (is("FIREWORKS_EXPLODE")) {
        firework(e.pos,e.vel,e.fireworks,!e.silent);
    } else if (is("TELEPORT")) {
        const auto from = e.prev.value_or(e.pos);
        for (int i = 0; i < 128; ++i) {
            Double3 v, p;
            for (double& d : v) d = (r.nextFloat()-0.5f)*0.2f;
            for (int j = 0; j < 3; ++j) {
                const double sample = r.nextDouble();
                p[j] = mth::lerp(i/127.0,from[j],e.pos[j]) + (j == 1 ? sample*e.height : (sample-0.5)*e.width*2);
            }
            add(particleOption("portal"),p,v);
        }
    } else if (is("TAMING_FAILED","TRUSTING_FAILED")) around("smoke",7,0.5,0.02);
    else if (is("TAMING_SUCCEEDED","TRUSTING_SUCCEEDED","IN_LOVE_HEARTS")) around("heart",e.type == "minecraft:allay" ? 3 : 7,0.5,0.02);
    else if (is("LOVE_HEARTS")) around("heart",5,1,0.02);
    else if (is("VILLAGER_ANGRY")) around("angry_villager",5,1,0.02);
    else if (is("VILLAGER_HAPPY")) around("happy_villager",5,1,0.02);
    else if (is("VILLAGER_SWEAT")) around("splash",5,1,0.02);
    else if (is("DOLPHIN_LOOKING_FOR_TREASURE")) around("happy_villager",7,0.2,0.01);
    else if (is("WITCH_HAT_MAGIC")) {
        for (int i = 0; i < r.nextInt(35)+10; ++i) {
            const auto d = eventGaussian(r,0.13f);
            add(particleOption("witch"),{x+d[0],y+e.height+0.5+d[1],z+d[2]});
        }
    } else if (is("POOF","SILVERFISH_MERGE_ANIM")) {
        for (int i = 0; i < 20; ++i) {
            const auto v = eventGaussian(r,0.02);
            auto p = eventEntityPoint(e,r,1);
            for (int j = 0; j < 3; ++j) p[j] -= v[j]*10;
            add(particleOption("poof"),p,v);
        }
    } else if (is("DROWN_PARTICLES")) {
        for (int i = 0; i < 8; ++i) {
            auto p = e.pos;
            if constexpr (MC >= 260400) p[1] += e.eyeHeight;  // 발이 아니라 눈높이에서 (LivingEntity.makeDrownParticles)
            for (double& a : p) a += particleDiffD(r);
            add(particleOption("bubble"),p,e.vel);
        }
    } else if (is("RAVAGER_ROARED")) {
        for (int i = 0; i < 40; ++i) add(particleOption("poof"),{x,y+e.height/2,z},eventGaussian(r,0.2));
    } else if (is("HONEY_SLIDE","HONEY_JUMP") && cb.blocks) {
        Particle option = particleOption("block");
        option.blockState = cb.blocks->defaultState("minecraft:honey_block");
        for (int i = 0; i < (is("HONEY_SLIDE") ? 5 : 10); ++i) add(option,e.pos);
    } else if (is("USE_ITEM_COMPLETE") && e.type == "minecraft:player") {
        eventConsume(*this,e,r,true,id);
    } else if (is("JUMP") && e.type == "minecraft:rabbit") {
        eventSprint(*this,e,r);
    } else if (is("DEATH") && (e.type == "minecraft:egg" || e.type == "minecraft:snowball" || (MC >= 260400 && e.type == "minecraft:ice_ball"))) {
        const bool egg = e.type == "minecraft:egg";
        if ((egg || MC >= 260400) && e.item.empty()) return;  // 26.4 에는 item_snowball 입자가 없다 (ThrowableBallProjectile)
        Particle option = particleOption(e.item.empty() ? "item_snowball" : "item");
        option.item = e.item;
        for (int i = 0; i < 8; ++i) {
            Double3 v{};
            if (egg) for (double& d : v) d = (r.nextFloat()-0.5)*0.08;
            add(option,e.pos,v);
        }
    } else if (is("MAINHAND_BREAK","OFFHAND_BREAK","HEAD_BREAK","CHEST_BREAK","LEGS_BREAK","FEET_BREAK","BODY_BREAK","SADDLE_BREAK","FOX_EAT")) {
        std::string slot = is("FOX_EAT") ? "mainhand" : name.substr(0,name.find('_'));
        for (char& c : slot) if (c >= 'A' && c <= 'Z') c = char(c + ('a'-'A'));
        eventItemBreak(*this,e,r,cb.equipment ? cb.equipment(id,slot) : e.item,is("FOX_EAT"));
    }
}

}  // namespace mc

#include "particle_boss.cpp"

namespace mc {
// state 는 종류마다 다른 클라이언트 카운터다. 화살이 박힌 시간, 송곳니 남은 시간, 광산 수레 심지,
// 가디언 공격 시간, 벌이 자라게 한 작물 수, 약탈수 기절 시간, 환술사 hurtTime 을 받는다.
// charged 는 연료·꿀·움직임 여부, effects 는 구름이면 첫 칸이 구름의 입자다.
void ParticleEngine::entityTick(int id, LegacyRandom& r) {
    const auto found = cb.entity(id);
    if (!found) return;
    const auto& e = *found;
    auto type = std::string_view(e.type);
    if (type.substr(0,10) == "minecraft:") type.remove_prefix(10);
    const auto is = [&](auto... names) { return ((type == names) || ...); };
    const auto emit = [&](const char* name, Double3 p, Double3 v = {}) { add(particleOption(name),p,v); };
    auto& level = levelRandom();
    const double x = e.pos[0], y = e.pos[1], z = e.pos[2];
    const float yaw = e.yaw*kDegToRad, body = std::isnan(e.bodyYaw) ? yaw : e.bodyYaw*kDegToRad;
    const auto& v = e.vel;
    // 발사체는 이동 직전 좌표와 충돌 뒤 좌표를 모두 쓴다.
    const Double3 from = e.prev.value_or(particleDelta(e.pos,v));
    if (e.sprinting && !e.inWater && !e.inLava && !e.crouching && !e.spectator && e.alive) eventSprint(*this,e,r);
    if (e.enteredWater && !is("experience_orb")) {  // ExperienceOrb.doWaterSplashEffect 는 비어 있다
        const auto rider = e.controllingPassenger>=0 ? cb.entity(e.controllingPassenger) : std::optional<Entity>{};
        const auto& motion = rider ? rider->vel : v;
        const float speed = std::min(1.0f,float(std::sqrt(motion[0]*motion[0]*0.2f+motion[1]*motion[1]+motion[2]*motion[2]*0.2f))*(rider?0.9f:0.2f));
        const float pitch = 1+eventPitch(r)*0.4f;
        const char* splashSound = is("player") ? (speed < 0.25f ? "entity.player.splash" : "entity.player.splash.high_speed") :
                                  is("dolphin") ? "entity.dolphin.splash" : is("axolotl") ? "entity.axolotl.splash" : "entity.generic.splash";
        if (!e.silent) eventSound(cb,splashSound,e.pos,speed,pitch);
#if MC >= 260400
        const float surface = e.waterTop;
#else
        const float surface = float(mth::floor(y))+1;
#endif
        for (int splash : {0,1}) for (int i = 0; float(i) < 1+e.width*20; ++i) {
            const Double3 p{x+(r.nextDouble()*2-1)*e.width,surface,z+(r.nextDouble()*2-1)*e.width};
            emit(splash ? "splash" : "bubble",p,{motion[0],splash ? motion[1] : motion[1]-r.nextDouble()*0.2f,motion[2]});
        }
    }
    if (is("area_effect_cloud")) {
        const bool waiting = e.action == "waiting";
        if (waiting && r.next(1)) return;
        auto option = e.effects.empty() ? particleOption("entity_effect") : e.effects.front();
        if (e.effects.empty()) option.color = e.color;
        const bool effect = option.type == "minecraft:entity_effect";
        const float radius = waiting ? 0.2f : e.width/2;
        const int n = waiting ? 2 : int(std::ceil(kPi*radius*radius));
        for (int i = 0; i < n; ++i) {
            const float a = r.nextFloat()*(2*kPi), d = std::sqrt(r.nextFloat())*radius;
            const Double3 p{x+mth::cos(a)*d,y,z+mth::sin(a)*d};
            Double3 delta{};
            if (!effect && !waiting) delta = {(0.5-r.nextDouble())*0.15,0.01f,(0.5-r.nextDouble())*0.15};
            if (effect && waiting && r.next(1)) addAlwaysVisible(particleOption("entity_effect"),p);
            else addAlwaysVisible(option,p,delta);
        }
        return;
    }
    if (!e.effects.empty() && !r.nextInt((e.invisible ? 15 : 4)*(e.ambient ? 5 : 1))) {
        const auto& effect = e.effects[r.nextInt(int(e.effects.size()))];
        add(effect,eventEntityPoint(e,r,0.5),{1,1,1});
    }
    // use_item 은 사용 중 남은 틱, 판다는 재채기·먹기 카운터를 사용한다.
    if (e.action == "use_item") eventConsume(*this,e,r,false,id);
    if (is("panda")) eventPanda(*this,e,r,body);
    if (is("illusioner") && e.invisible && (e.state == 1 || !(e.age%1200))) {
        for (int i = 0; i < 4; ++i) {
            r.nextInt(13); r.nextInt(6); r.nextInt(13);
        }
        for (int i = 0; i < 16; ++i)
            emit("cloud",{x+e.width*((2*r.nextDouble()-1)*0.5),y+e.height*r.nextDouble(),z+e.width*0.5});
        eventSound(cb,"entity.illusioner.mirror_move",e.pos,1,1);
    }
    const bool arrow = is("arrow","spectral_arrow","trident");
    const bool flame = is("fireball","small_fireball","wither_skull","dragon_fireball");
    if (e.inWater && !e.inGround && (arrow || flame || is("wind_charge","breeze_wind_charge","snowball","ice_ball","egg","ender_pearl","experience_bottle","splash_potion","lingering_potion"))) {
        auto motion = v;
        if (arrow) for (double& d : motion) d *= is("trident") ? 0.99f : 0.6f;
        for (int i = 0; i < 4; ++i) emit("bubble",{from[0]-motion[0]*0.25,from[1]-motion[1]*0.25,from[2]-motion[2]*0.25},motion);
    }
    if (arrow) {
        if (e.critical && !e.inGround)
            for (int i = 0; i < 4; ++i) emit("crit",{from[0]+v[0]*i/4,from[1]+v[1]*i/4,from[2]+v[2]*i/4},{-v[0],-v[1]+0.2,-v[2]});
        if (is("arrow") && e.color != -1 && (!e.inGround || e.state%5 == 0)) {
            auto option = particleOption("entity_effect");
            option.color = e.color;
            for (int i = 0; i < (e.inGround ? 1 : 2); ++i) add(option,eventEntityPoint(e,r,0.5));
        }
        if (is("spectral_arrow") && !e.inGround) emit("effect",e.pos);
    } else if (flame) {
        emit(is("dragon_fireball") ? "dragon_breath" : "smoke",{x,y+0.5,z});
    } else if (is("ender_pearl") && e.action == "hit") {
        for (int i = 0; i < 32; ++i) {
            const double h = y+r.nextDouble()*2;
            emit("portal",{x,h,z},{r.nextGaussian(),0,r.nextGaussian()});
        }
    } else if (e.action == "above_bubble_column" && !r.nextInt(100)) {
        eventSound(cb,"entity.generic.splash",e.pos,1,0.8f+0.4f*r.nextFloat());
        emit("splash",{x+r.nextFloat(),y+0.7,z+r.nextFloat()});
    } else if (is("firework_rocket")) {
        emit("firework",e.pos,{r.nextGaussian()*0.05,-v[1]*0.5,r.nextGaussian()*0.05});
    } else if (is("shulker_bullet")) {
        emit("end_rod",{x-v[0],y-v[1]+0.15,z-v[2]});
    } else if (is("eye_of_ender")) {
        const Double3 p{x-v[0]*0.25,y-v[1]*0.25,z-v[2]*0.25};
        if (e.inWater) for (int i = 0; i < 4; ++i) emit("bubble",p,v);
        else emit("portal",{p[0]+r.nextDouble()*0.6-0.3,p[1]-0.5,p[2]+r.nextDouble()*0.6-0.3},v);
    } else if (is("llama_spit") && !e.age) {
        for (int i = 0; i < 7; ++i) {
            const double k = 0.4+0.1*i;
            emit("spit",e.pos,{v[0]*k,v[1],v[2]*k});
        }
    } else if (is("evoker_fangs") && e.state == 14) {
        for (int i = 0; i < 12; ++i) {
            const Double3 p{x+(r.nextDouble()*2-1)*e.width*0.5,y+0.05+r.nextDouble()+1,z+(r.nextDouble()*2-1)*e.width*0.5};
            emit("crit",p,{(r.nextDouble()*2-1)*0.3,0.3+r.nextDouble()*0.3,(r.nextDouble()*2-1)*0.3});
        }
    } else if (is("tnt") || (is("tnt_minecart") && e.state > 0)) {
        emit("smoke",{x,y+0.5,z});
    } else if (is("furnace_minecart") && e.charged && !r.nextInt(4)) {
        emit("large_smoke",{x,y+0.8,z});
    } else if (is("enderman","endermite")) {
        for (int i = 0; i < 2; ++i) {
            auto p = eventEntityPoint(e,r,0.5);
            if (is("enderman")) p[1] -= 0.25;
            emit("portal",p,{(r.nextDouble()-0.5)*2,-r.nextDouble(),(r.nextDouble()-0.5)*2});
        }
    } else if (is("blaze")) {
        if (!r.nextInt(24) && !e.silent) {
            const float volume = 1+r.nextFloat();
            eventSound(cb,"entity.blaze.burn",{x+0.5,y+0.5,z+0.5},volume,r.nextFloat()*0.7f+0.3f);
        }
        for (int i = 0; i < 2; ++i) emit("large_smoke",eventEntityPoint(e,r,0.5));
    } else if (is("glow_squid")) {
        emit("glow",eventEntityPoint(e,r,0.6));
    } else if (is("dolphin") && e.inWater && particleLength2(v) > 0.03) {
        const auto look = eventLook(e);
        const float c = mth::cos(yaw)*0.3f, s = mth::sin(yaw)*0.3f, mul = 1.2f-r.nextFloat()*0.7f;
        for (int i = 0; i < 2; ++i) for (float sign : {1.0f,-1.0f})
            emit("dolphin",{x-look[0]*mul+sign*c,y-look[1],z-look[2]*mul+sign*s});
    } else if (is("guardian","elder_guardian")) {
        if (e.inWater && e.charged) {
            const auto look = eventLook(e);
            for (int i = 0; i < 2; ++i) {
                auto p = eventEntityPoint(e,r,0.5);
                for (int j = 0; j < 3; ++j) p[j] -= look[j]*1.5;
                emit("bubble",p);
            }
        }
        if (e.target >= 0) if (const auto target = cb.entity(e.target)) {
            const double a = std::clamp(float(e.state)/(is("guardian") ? 80.0f : 60.0f),0.0f,1.0f);
            const Double3 eye{x,y+e.eyeHeight,z};
            auto p = target->pos;
            p[1] += target->height*0.5;
            auto dir = particleDelta(p,eye);
            const double length = std::sqrt(particleLength2(dir));
            if (length > 0 && std::isfinite(length)) for (double& t : dir) t /= length;
            double d = r.nextDouble();
            while (d < length && std::isfinite(length)) {
                d += 1.8-a+r.nextDouble()*(1.7-a);
                for (int j = 0; j < 3; ++j) p[j] = eye[j]+dir[j]*d;
                emit("bubble",p);
            }
        }
    } else if (is("phantom")) {
        const auto flap = [&](int n) { return mth::cos(float(int(std::uint32_t(id)*3+std::uint32_t(e.age)+std::uint32_t(n)))*7.448451f*kDegToRad+kPi); };
        const float wave = flap(0);
        if (wave > 0 && flap(1) <= 0) {
            const float volume = 0.95f+r.nextFloat()*0.05f;
            eventSound(cb,"entity.phantom.flap",e.pos,volume,0.95f+r.nextFloat()*0.05f);
        }
        const float w = e.width*1.48f, h = (0.3f+wave*0.45f)*e.height*2.5f;
        for (float sign : {1.0f,-1.0f}) emit("mycelium",{x+sign*mth::cos(yaw)*w,y+h,z+sign*mth::sin(yaw)*w});
    } else if (is("slime","magma_cube","sulfur_cube") && e.landed) {
        for (int i = 0; float(i) < e.width*32; ++i) {
            const float a = r.nextFloat()*(2*kPi), d = r.nextFloat()*0.5f+0.5f;
            emit(is("slime") ? "item_slime" : is("magma_cube") ? "flame" : "sulfur_cube_goo",
                 {x+mth::sin(a)*e.width*d,y,z+mth::cos(a)*e.width*d});
        }
        eventPitch(r);
    } else if (is("ravager") && e.state > 0 && !r.nextInt(6)) {
        auto option = particleOption("entity_effect");
        option.color = int(0xff7f8392u);
        add(option,{x-e.width*std::sin(double(body))+(r.nextDouble()*0.6-0.3),y+e.height-0.3,z+e.width*std::cos(double(body))+(r.nextDouble()*0.6-0.3)});
    } else if (is("bee") && e.charged && e.state < 10 && r.nextFloat() < 0.05f) {
        for (int i = 0; i < r.nextInt(2)+1; ++i)
            emit("falling_nectar",{mth::lerp(level.nextDouble(),x-0.3f,x+0.3f),y+e.height*0.5,mth::lerp(level.nextDouble(),z-0.3f,z+0.3f)});
    } else if (is("wolf") && e.shaking && e.shakeAnim > 0.4f) {
        const int n = int(mth::sin((e.shakeAnim-0.4f)*kPi)*7);
        for (int i = 0; i < n; ++i)
            emit("splash",{x+(r.nextFloat()*2-1)*e.width*0.5f,float(y)+0.8f,z+(r.nextFloat()*2-1)*e.width*0.5f},v);
    } else if (is("evoker","illusioner") && e.color != -1) {
        const float a = body+mth::cos(float(e.age)*0.6662f)*0.25f;
        auto option = particleOption("entity_effect");
        option.color = e.color;
        for (double sign : {1.0,-1.0}) add(option,{x+sign*mth::cos(a)*(0.6*e.scale),y+1.8*e.scale,z+sign*mth::sin(a)*(0.6*e.scale)});
    } else if (is("ominous_item_spawner") && e.gameTime%5 == 0) {
        for (int n = r.nextInt(3)+1; n > 0; --n) {
            Double3 dir;
            for (int j = 0; j < 3; ++j) {
                const double a = r.nextGaussian();
                dir[j] = (e.pos[j]+0.4*(a-r.nextGaussian()))-e.pos[j];
            }
            emit("ominous_spawning",e.pos,dir);
        }
    } else tickParticleBoss(*this,id,e,r);
}

}  // namespace mc
#endif
