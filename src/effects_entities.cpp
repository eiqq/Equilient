#include "effects.h"
#include "gen/packet_ids.h"
#include "rows.h"

#include <algorithm>
#include <cmath>

namespace mc {
namespace {

template<class T>
T effectValue(const Entity& e, int field, T other = {}) {
    const T* p = e.get<T>(field);
    return p ? *p : other;
}

bool quiet(const Entity& e) {
    static const int field = entityField("Entity.DATA_SILENT");
    return effectValue<bool>(e, field);
}

bool angryBee(const Entity& e, std::int64_t time) {
    static const int field = entityField("Bee.DATA_ANGER_END_TIME");
    const auto end = effectValue<std::int64_t>(e, field);
    return end > 0 && end > time;
}

float effectPitch(LegacyRandom& random) {
    const float a = random.nextFloat();
    return (a - random.nextFloat()) * 0.2f + 1;
}

Double3 effectPosition(Double3 p) {
    for (auto& c : p) c = float(c);
    return p;
}

}  // namespace

struct Effects::EntitySounds {
    enum Kind { None, Cart, Bee, Angry, Beam, Dig, Count };
    enum Extra { NoExtra, Pulse, Search, Spin, Whirl, Stare, Flop, Dragon };
    struct Voice {
        int draws = 0;
        std::string sound;
        float volume = 0;
    };
    struct Rule {
        std::string name;
        int source = 0;
        float volume = 1, pitch = 1;
        int mode = 0;
        bool global = false;
    };
    struct Type {
        SoundSource source = SoundSource::NEUTRAL;
        Kind kind = None;
        Voice hurt, death;
        Rule event;
        int duration = 0;
        Extra extra = NoExtra;
        std::vector<std::string> ambient;
    };
    struct Sample {
        std::string name;
        int source = 0;
        bool loop = false, canStartSilent = false, noFalloff = false;
    };
    struct Parameters {
        Double3 pos{};
        float volume = 1, pitch = 1;
    };
    struct Moving {
        Kind kind = None;
        Uuid uuid{};
        std::shared_ptr<Parameters> values;
        SoundHandle handle = 0;
        int target = 0, age = 0;
        bool queued = false, stopped = false;
    };
    struct Timer {
        Uuid uuid{};
        std::int64_t kineticHit = -2147483648LL;
        int next = 0, ambient = 0, growl = 100;
        bool ground = false, stared = false;
        float flap = 0, previous = 0;
    };
    std::unordered_map<int,Timer> timers;
    std::vector<Type> types;
    std::array<Rule,MC >= 260400 ? 59 : 53> level;  // 1000번부터
    std::array<Sample,Count> samples;
    std::map<std::string,std::string> hurt;
    std::unordered_map<int,Moving> moving;
    std::unordered_map<std::int64_t,SoundHandle> songs;
    int silent, baby, target, sniff;

    explicit EntitySounds(const std::filesystem::path& path, int count) :
        types(std::size_t(count)), silent(entityField("Entity.DATA_SILENT")), baby(entityField("AgeableMob.DATA_BABY_ID")),
        target(entityField("Guardian.DATA_ID_ATTACK_TARGET")), sniff(entityField("Sniffer.DATA_STATE")) {
        Rows input(path);
        if (!input) throw std::runtime_error("소리 표를 읽을 수 없음: " + path.u8string());
        for (std::string line; getline(input,line);) {
            Rows row{std::string_view(line)};
            char key;
            int id, src;
            if (!(row >> key)) continue;
            if (key == 'D') {
                std::string effect;
                row >> effect;
                row >> hurt[effect];
            } else if (key == 'L') {
                row >> id;
                Rule& rule = level.at(std::size_t(id-1000));
                row >> rule.name >> rule.source >> rule.volume >> rule.mode >> rule.pitch >> rule.global;
            } else {
                row >> id;
                Type& type = types.at(std::size_t(id));
                if (key == 'T') {
                    row >> src;
                    type.source = SoundSource(src);
                    if (!row.eof())
                        for (auto* v : {&type.hurt, &type.death}) row >> v->draws >> v->sound >> v->volume;
                } else if (key == 'I') {
                    int mode = 0, size = 0;
                    row >> mode >> size;
                    type.extra = Extra(mode);
                    type.ambient.resize(std::size_t(size));
                    for (auto& name : type.ambient) row >> name;
                } else if (key == 'E') {
                    auto& e = type.event;
                    row >> e.mode >> e.name >> e.source >> e.volume >> e.pitch;
                } else if (key == 'K') {
                    int kind;
                    row >> kind;
                    auto& s = samples.at(std::size_t(kind));
                    row >> s.name >> s.source >> s.loop >> s.canStartSilent >> s.noFalloff >> type.duration;
                    if (kind != Angry) type.kind = Kind(kind);
                }
            }
            if (row.fail()) throw std::runtime_error("잘못된 소리 표: " + line);
        }
    }

    void bound(Effects& owner, const Entity& e, const std::string& name, float volume = 1, float pitch = 1,
               std::optional<SoundSource> source = {}) {
        SoundRequest r;
        r.id = name;
        r.source = source.value_or(types[std::size_t(e.type)].source);
        r.position = effectPosition(e.pos);
        r.volume = volume;
        r.pitch = pitch;
        if (source) r.seed = owner.nextSeed();
        else {
            auto& rng = owner.particles.levelRandom();
            const auto hi = std::uint64_t(rng.nextInt()) << 32;
            r.seed = std::int64_t(hi + std::uint64_t(rng.nextInt()));
        }
        if (quiet(e)) return;
        r.entity = [worldGame=&owner.game,id=e.id,uuid=e.uuid]() -> std::optional<Double3> {
            const auto* current = worldGame->entities.find(id);
            if (!current || current->uuid != uuid || current->removed || quiet(*current)) return {};
            return effectPosition(current->pos);
        };
        owner.start(std::move(r));
    }

    void enderman(Effects& owner, const Entity& e, Reader r) {
        static const int stared = entityField("Enderman.DATA_STARED_AT"), creepy = entityField("Enderman.DATA_CREEPY");
        auto& t = timers[e.id];
        if (t.uuid != e.uuid) t = {}, t.uuid = e.uuid;
        // 한 패킷에 두 칸이 같이 와도 앞칸 처리 시점에는 뒤의 값이 바뀌지 않았다.
        for (const auto& item : readEntityData(r,owner.game.registries)) {
            if (item.index == stared) t.stared = std::get<bool>(item.value);
            if (item.index != creepy || !t.stared || e.age < t.next) continue;
            t.next = e.age+400;
            auto pos = e.pos;
            pos[1] += entityType(e.type).eyeHeight*e.scale();
            const auto& type = types[std::size_t(e.type)];
            if (!quiet(e)) owner.emit(type.ambient[0],type.source,pos,2.5f,1);
        }
    }

    void incidental(Effects& owner, const Entity& e, const Type& type) {
        static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
        const auto& sounds = type.ambient;
        if (!owner.game.running()) return;
        if (type.extra == Search) {
            const auto* state = e.get<std::string>(sniff);
            if (state && *state == "searching" && e.age%20 == 0) bound(owner,e,sounds[0]);
            return;
        }
        if (type.extra == Pulse) {
            static const int field = entityField("Warden.CLIENT_ANGER_LEVEL");
            const float anger = std::clamp(float(effectValue<int>(e,field))/80,0.f,1.f);
            if (e.age%(40-int(anger*30)) == 0 && !quiet(e))
                owner.emit(sounds[0],type.source,e.pos,5,effectPitch(owner.game.entities.find(e.id)->random));
            return;
        }
        auto& t = timers[e.id];
        if (t.uuid != e.uuid) t = {}, t.uuid = e.uuid;
        if (type.extra == Flop) {
            if (e.inWater || effectValue<float>(e,health) <= 0) return;
            if (e.motion[1] > 0 && t.ground && !quiet(e)) owner.emit(sounds[0],type.source,e.pos,1,1);
            t.ground = false;
            if (e.motion[1] < 0) {
                const auto& g = owner.game;
                const int below = g.world.block(mth::floor(e.pos[0]),mth::floor(e.pos[1])-1,mth::floor(e.pos[2]));
                t.ground = (g.blocks[below].sturdy & 2) != 0;
            }
        } else if (type.extra == Spin) {
            static const int state = entityField("CopperGolem.COPPER_GOLEM_STATE"), weather = entityField("CopperGolem.DATA_WEATHER_STATE");
            const auto* action = e.get<std::string>(state);
            if (!action || *action != "idle") t.next = 0;
            else if (!t.next) t.next = e.age+210+owner.game.entities.find(e.id)->random.nextInt(40);
            else if (e.age == t.next) {
                const auto* w = e.get<std::string>(weather);
                if (!quiet(e)) owner.emit(sounds[w && *w == "oxidized" ? 3 : w && *w == "weathered" ? 2 : 0],type.source,e.pos,1,1);
                t.next = 0;
            }
        } else if (type.extra == Whirl) {
            auto& r = owner.game.entities.find(e.id)->random;
            if (!t.next) t.next = r.nextInt(80)+1;
            else if (!--t.next) {
                const float pitch = 0.7f+0.4f*r.nextFloat();
                bound(owner,e,sounds[0],0.8f+0.2f*r.nextFloat(),pitch);
            }
            if (effectValue<float>(e,health) > 0 && r.nextInt(1000) < t.ambient++) {
                t.ambient = -80;
                bound(owner,e,sounds[e.onGround ? 1 : 2]);
            }
        } else if (type.extra == Dragon) {
            static const int phase = entityField("EnderDragon.DATA_PHASE"), mob = entityField("Mob.DATA_MOB_FLAGS_ID");
            const int stage = effectValue<int>(e,phase);
            const bool sit = stage == 10 || (stage >= 5 && stage <= 7);
            auto& r = owner.game.entities.find(e.id)->random;
            const auto call = [&](int index, float volume) {
                owner.emit(sounds[std::size_t(index)],type.source,e.pos,volume,0.8f+r.nextFloat()*0.3f);
            };
            if (!quiet(e)) {
                if (mth::cos(t.previous*2*kPi) <= -0.3f && mth::cos(t.flap*2*kPi) >= -0.3f) call(0,5);
                if (!sit && --t.growl < 0) call(1,2.5f), t.growl = 200+r.nextInt(200);
            }
            t.previous = t.flap;
            if (effectValue<float>(e,health) <= 0) return;
            const float speed = float(std::sqrt(e.motion[0]*e.motion[0]+e.motion[2]*e.motion[2]));
            t.flap += sit ? 0.1f : 0.2f/(speed*10+1)*float(std::pow(2.0,e.motion[1]));
            if (effectValue<int>(e,mob)&1) t.flap = 0.5f;
            else if (stage == 7) call(1,2.5f);
        }
    }

    void start(Effects& owner, Moving& m, const Entity& e) {
        m.queued = false;
        if (effectValue<bool>(e,silent)) {
            m.stopped = true;
            return;
        }
        const auto& s = samples[m.kind];
        SoundRequest r;
        r.id = s.name;
        r.source = SoundSource(s.source);
        r.seed = owner.nextSeed();
        r.looping = s.loop;
        r.canStartSilent = s.canStartSilent;
        if (s.noFalloff) r.attenuation = Attenuation::NONE;
        const auto values = m.values = std::make_shared<Parameters>();
        if (m.kind <= Angry) {
            values->pos = r.position = effectPosition(e.pos);
            values->volume = r.volume = 0;
        }
        r.entity = [values] { return std::optional<Double3>(values->pos); };
        r.volumeSampler = [values](SoundRandom&) { return values->volume; };
        r.pitchSampler = [values](SoundRandom&) { return values->pitch; };
        m.handle = owner.start(std::move(r));
    }
    void begin(Effects& owner, const Entity& e, Kind kind) {
        auto& m = moving[e.id];
        if (m.handle) owner.sound.stop(m.handle);
        m = {};
        m.uuid = e.uuid;
        m.kind = kind;
        if (kind == Bee) {
            if (angryBee(e,owner.game.clocks.gameTime)) m.kind = Angry;
            m.queued = true;
        } else start(owner,m,e);
    }
    void update(Effects& owner, const Entity& e) {
        const auto& type = types[std::size_t(e.type)];
        if (type.extra != NoExtra && type.extra != Stare) incidental(owner,e,type);
        if (type.kind == None) return;
        const auto it = moving.find(e.id);
        if (it == moving.end() || it->second.uuid != e.uuid) {
            if (type.kind > Bee) return;
            begin(owner,e,type.kind);
        }
        auto& m = moving.at(e.id);
        if (m.stopped) return;
        if (m.queued) start(owner,m,e);
        if (m.stopped) return;
        auto& p = *m.values;
        p.pos = effectPosition(e.pos);
        if (effectValue<bool>(e,silent)) m.stopped = true;
        else if (m.kind == Beam) {
            const int victim = effectValue<int>(e,target);
            if (victim != m.target) m.age = 0, m.target = victim;
            if (victim && owner.game.running() && m.age < type.duration) ++m.age;
            const float f = float(m.age)/float(type.duration);
            p.volume = f*f;
            p.pitch = 0.7f + 0.5f*f;
        } else if (m.kind == Dig) {
            const auto* state = e.get<std::string>(sniff);
            m.stopped = !state || (*state != "digging" && *state != "searching");
        } else {
            const float speed = float(std::sqrt(e.motion[0]*e.motion[0] + e.motion[2]*e.motion[2]));
            if (m.kind == Cart) {
                // 수레의 pitch 필드는 상위 클래스와 다른 변수라 실제 재생 음높이는 바뀌지 않는다.
                const bool offRail = !e.onRails && owner.game.entities.context.newMinecarts;
                p.volume = speed >= 0.01f && owner.game.running() && !offRail ? std::min(speed,0.5f)*0.7f : 0;
            } else if (angryBee(e,owner.game.clocks.gameTime) != (m.kind == Angry)) {
                m.kind = m.kind == Angry ? Bee : Angry;
                m.queued = true;
            } else if (speed >= 0.01f) {
                const bool small = effectValue<bool>(e,baby);
                const float lo = small ? 1.1f : 0.7f, hi = small ? 1.5f : 1.1f;
                p.pitch = mth::lerp(std::clamp(speed,lo,hi),lo,hi);
                p.volume = std::min(speed,0.5f)*1.2f;
            } else p.volume = p.pitch = 0;
        }
        if ((m.stopped || m.queued) && m.handle) owner.sound.stop(m.handle), m.handle = 0;
    }

    bool event(Effects& owner, const packet::LevelEvent& p) {
        const auto [x,y,z] = p.position;
        Double3 pos{x+0.5,y+0.5,z+0.5};
        if (!p.global && (p.type == 1010 || p.type == 1011)) {
            const Nbt* song = p.type == 1010 ? owner.game.registries.value("minecraft:jukebox_song",p.data) : nullptr;
            if (p.type == 1010 && !song) return true;
            const auto key = World::packed({x,y,z});
            const auto it = songs.find(key);
            if (it != songs.end()) owner.sound.stop(it->second), songs.erase(it);
            if (const auto* s = song ? song->find("sound_event") : nullptr) {
                SoundRequest r;
                r.id = s->type == Nbt::String ? s->text : s->string("sound_id");
                if (const auto* range = s->find("range")) r.fixedRange = float(range->number());
                r.source = SoundSource::RECORDS;
                r.volume = 4;
                r.position = pos;
                r.seed = owner.nextSeed();
                if (!r.id.empty()) songs.emplace(key,owner.start(std::move(r)));
            }
            if (song && owner.onRecord)
                if (const auto* title = song->find("description")) owner.onRecord(*title);
            owner.game.entities.recordPlaying(p.position, song != nullptr);
            return true;
        }
        if (p.type < 1000 || p.type >= 1000+int(level.size())) return false;
        const auto& rule = level[std::size_t(p.type-1000)];
        if (rule.name.empty() || p.global != rule.global) return false;
        if (p.global) {
            const auto& eye = owner.particles.camera;
            const double dx = pos[0]-eye[0], dy = pos[1]-eye[1], dz = pos[2]-eye[2];
            const double length = std::sqrt(dx*dx + dy*dy + dz*dz);
            for (int i=0; i<3; ++i) pos[i] = eye[i] + (length < 1.0e-5f ? 0 : (pos[i]-eye[i])/length*2);
        }
        auto& random = owner.particles.levelRandom();
        float pitch = rule.pitch;
        if (rule.mode == 1) pitch = effectPitch(random);
        else if (rule.mode == 2) pitch = random.nextFloat()*0.1f+0.9f;
        else if (rule.mode == 3) pitch = 0.4f/(random.nextFloat()*0.4f+0.8f);
        else if (rule.mode == 4) pitch = random.nextFloat()*0.4f+0.8f, pos = {};
        owner.emit(rule.name,SoundSource(rule.source),pos,rule.volume,pitch,false,rule.mode == 4);
        return true;
    }
};

void Effects::initEntities(const std::filesystem::path& data) {
    es = std::make_shared<EntitySounds>(data/"effect_entities.tsv",game.registries.size("minecraft:entity_type"));
}

void Effects::resetEntitySounds() {
    for (const auto& entry : es->moving) if (entry.second.handle) sound.stop(entry.second.handle);
    for (const auto& entry : es->songs) if (entry.second) sound.stop(entry.second);
    es->moving.clear();
    es->songs.clear();
    es->timers.clear();
}

SoundSource Effects::entitySource(int type) const {
    return std::size_t(type) < es->types.size() ? es->types[std::size_t(type)].source : SoundSource::NEUTRAL;
}

void Effects::boundUseSound(const InteractionEvent& event) {
    using U = InteractionEvent::Use;
    const auto* e = game.entities.find(event.entity);
    if (!e) return;
    if (event.use == U::Dye) es->bound(*this,*e,"minecraft:item.dye.use",1,1,SoundSource::PLAYERS);
    else {
        const auto id = event.use == U::AllayCopy ? "minecraft:block.amethyst_block.chime" :
                        event.use == U::AllayGive ? "minecraft:entity.allay.item_given" : "minecraft:entity.allay.item_taken";
        es->bound(*this,*e,id,2,1,SoundSource::NEUTRAL);
    }
}

bool Effects::entityPacket(int packetId, Reader r) {
    namespace in = packets::play_in;
    if (packetId == in::LEVEL_EVENT) return es->event(*this,packet::LevelEvent::read(r,game.registries));
    if (packetId == in::SET_ENTITY_DATA) {
        const auto* e = game.entities.find(r.varint());
        if (!e || es->types[std::size_t(e->type)].extra != EntitySounds::Stare) return false;
        es->enderman(*this,*e,r);
        return true;
    }
    if (packetId == in::ADD_ENTITY) {
        if (const auto* e = game.entities.find(r.varint())) {
            const auto kind = es->types[std::size_t(e->type)].kind;
            if (kind == EntitySounds::Cart || kind == EntitySounds::Bee) {
                es->begin(*this,*e,kind);
                return true;
            }
        }
        return false;
    }
    const bool damage = packetId == in::DAMAGE_EVENT;
    if (!damage && packetId != in::ENTITY_EVENT) return false;
    Entity* e = game.entities.find(damage ? r.varint() : r.i32());
    if (!e) return false;
    const auto& type = es->types[std::size_t(e->type)];
    const int event = damage ? -1 : r.u8();
    if (event == 2 && !type.hurt.sound.empty()) {
        auto& t = es->timers[e->id];
        if (t.uuid != e->uuid) t = {}, t.uuid = e->uuid;
        // 무기가 바뀌어도 마지막 피드백에서 10틱이 지나야 다음 소리가 난다.
        if (game.clocks.gameTime-t.kineticHit <= 10) return true;
        t.kineticHit = game.clocks.gameTime;
        static const int field = entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS");
        const auto flags = effectValue<int>(*e,field);
        const bool local = e->id == game.playerId && play;
        if (local ? !play->usingItem() : !(flags&1)) return true;
        const auto held = local ? play->activeItem() : particles.cb.equipment(e->id,(flags&2) ? "offhand" : "mainhand");
        const auto* weapon = held.component("minecraft:kinetic_weapon");
        if (const auto* hit = weapon ? weapon->find("hit_sound") : nullptr) {
            const auto id = hit->type == Nbt::String ? hit->text : hit->string("sound_id");
            if (!id.empty()) es->bound(*this,*e,id);
        }
        return true;
    }
    if (damage || event == 3) {
        const auto& voice = damage ? type.hurt : type.death;
        if (voice.draws == 0) return false;
#if MC >= 260400  // LivingEntity.getHurtSoundForDamage
        if (damage && game.registries.tagged("minecraft:damage_type","no_hurt_sound",Reader(r).varint())) return true;
#endif
        // 원격 개체는 서버 패킷으로 듣는다. ClientLevel도 난수는 이미 소비한 뒤 걸러낸다.
        if (e->id != game.playerId) {
            for (int i=0; i<voice.draws; ++i) e->random.nextFloat();
            return true;
        }
        const auto* value = damage ? game.registries.value("minecraft:damage_type",r.varint()) : nullptr;
        const auto found = value ? es->hurt.find(value->string("effects","hurt")) : es->hurt.end();
        emit(found == es->hurt.end() ? voice.sound : found->second,type.source,e->pos,voice.volume,effectPitch(e->random));
        return true;
    }
    if ((event == 21 && type.kind == EntitySounds::Beam) || (event == 63 && type.kind == EntitySounds::Dig)) {
        es->begin(*this,*e,type.kind);
        return true;
    }
    const auto& rule = type.event;
    if (event != rule.mode || rule.name.empty()) return false;
    if ((event == 16 || event == 4) && quiet(*e)) return true;
    auto pos = e->pos;
    float volume = rule.volume, pitch = rule.pitch;
    if (event == 16) {
        pos[1] += entityType(e->type).eyeHeight*e->scale();
        volume = 1+e->random.nextFloat();
        pitch = e->random.nextFloat()*0.7f+0.3f;
    } else if (event == 4) pitch = e->random.nextFloat()*0.2f+0.85f;
    emit(rule.name,SoundSource(rule.source),pos,volume,pitch);
    return true;
}

void Effects::entitySounds(const Entity& e) {
    es->update(*this,e);
}

void Effects::finishEntitySounds() {
    for (auto it = es->timers.begin(); it != es->timers.end();) {
        const Entity* e = game.entities.find(it->first);
        if (!e || e->removed || e->uuid != it->second.uuid) it = es->timers.erase(it);
        else ++it;
    }
    for (auto it = es->moving.begin(); it != es->moving.end();) {
        const Entity* e = game.entities.find(it->first);
        if (!e || e->removed || e->uuid != it->second.uuid) {
            if (it->second.handle) sound.stop(it->second.handle);
            it = es->moving.erase(it);
        } else ++it;
    }
}

}  // namespace mc
