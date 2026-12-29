#include "ambience.h"

#include "gen/packet_ids.h"

#include <algorithm>
#include <limits>

namespace mc {
namespace {

using Music = Ambience::Music;
using Cloud = std::vector<std::pair<Particle, float>>;
const Music credits{"minecraft:music.credits", 0, 0, true};

struct Soundscape {
    struct Extra { std::string id; double chance; };
    std::string loop, mood;
    int delay = 0, extent = 0;
    double offset = 0;
    std::vector<Extra> additions;
};

struct BiomeEffects {
    Soundscape sounds;
    Music normal, creative, underwater;
    float volume = 1;
    Cloud particles;
    Particle drip;
    bool evaporate = false, firefly = false, creaking = false;
};

std::string soundId(const Nbt* n) {
    if (!n) return {};
    const std::string id = n->type == Nbt::String ? n->text : n->string("sound_id");
    return id.empty() ? id : fullId(id);
}

Music musicOf(const Nbt* n) {
    if (!n) return {};
    return {soundId(n->find("sound")), n->i32("min_delay"), n->i32("max_delay"), n->i32("replace_current_music") != 0};
}

Soundscape soundsOf(const Nbt& n) {
    Soundscape s;
    s.loop = soundId(n.find("loop"));
    if (const Nbt* mood = n.find("mood")) {
        s.mood = soundId(mood->find("sound"));
        s.delay = mood->i32("tick_delay");
        s.extent = mood->i32("block_search_extent");
        s.offset = mood->number("offset");
    }
    if (const Nbt* list = n.find("additions")) {
        auto add = [&](const Nbt& item) {
            auto id = soundId(item.find("sound"));
            if (!id.empty()) s.additions.push_back({std::move(id), item.number("tick_chance")});
        };
        if (list->type == Nbt::List) for (const Nbt& item : list->list) add(item);
        else add(*list);
    }
    return s;
}

int colorOf(const Nbt* n, int fallback) {
    if (!n) return fallback;
    if (n->list.size() != 3 && n->list.size() != 4) return n->i32();
    auto channel = [&](std::size_t i) { return std::uint32_t(mth::floor(float(n->list[i].number()) * 255.0f)) & 255u; };
    return int((n->list.size() == 4 ? channel(3) : 255u) << 24 | channel(0) << 16 | channel(1) << 8 | channel(2));
}

Particle particleOf(const Nbt& n, const Blocks& blocks) {
    Particle p;
    const auto name = n.type == Nbt::String ? n.text : n.string("type");
    if (name.empty()) return p;
    p.type = fullId(name);
    p.color = colorOf(n.find("color"), colorOf(n.find("from_color"), -1));
    p.toColor = colorOf(n.find("to_color"), 0);
    p.scale = std::clamp(float(n.number("scale", 1)), 0.01f, 4.f);
    p.power = float(n.number("power", n.number("burst_impulse_base", 1)));
    p.roll = float(n.number("roll"));
#if MC >= 260400  // readParticle 과 같은 칸에 담는다
    if (p.type == "minecraft:current_down") p.scale = float(n.number("radius"));
    if (p.type == "minecraft:bubble_column_up") p.power = float(n.number("pop_chance"));
#endif
    p.waterBlocks = n.i32("water_blocks");
    p.ticks = n.i32("duration", n.i32("delay", n.i32("arrival_in_ticks")));
    if (const Nbt* t = n.find("target"); t && t->list.size() == 3)
        for (std::size_t i = 0; i < 3; ++i) p.target[i] = t->list[i].number();
    if (const Nbt* d = n.find("destination")) {
        if (const Nbt* t = d->find("pos")) {
            for (std::size_t i = 0; i < 3; ++i) {
                if (t->numbers.size() == 3) p.target[i] = double(t->numbers[i]) + 0.5;
                else if (t->list.size() == 3) p.target[i] = t->list[i].number() + 0.5;
            }
        }
    }
    if (const Nbt* item = n.find("item"))
        p.item = item->type == Nbt::String ? newItemStack(fullId(item->text)) : itemFromNbt(*item);
    if (const Nbt* b = n.find("block_state")) {
        const auto id = fullId(b->type == Nbt::String ? b->text : b->string("Name"));
        for (const auto& block : blocks.types) if (block.name == id) { p.blockState = block.defaultState; break; }
    }
    return p;
}

bool combine(bool a, bool b, std::string_view op) {
    if (op == "and") return a && b;
    if (op == "or") return a || b;
    if (op == "xor") return a != b;
    if (op == "nand") return !a || !b;
    if (op == "nor") return !a && !b;
    if (op == "xnor") return a == b;
    return b;
}

float adjust(float a, float b, float alpha, std::string_view op) {
    if (op == "alpha_blend") return mth::lerp(alpha, a, b);
    if (op == "add") return a + b;
    if (op == "subtract") return a - b;
    if (op == "multiply") return a * b;
    if (op == "minimum") return std::min(a, b);
    if (op == "maximum") return std::max(a, b);
    return b;
}

enum class Key { Unknown, Sounds, MusicList, Volume, Particles, Dripstone, Evaporate, Creaking, Firefly };

Key keyOf(std::string_view id) {
    if (id.substr(0, 10) == "minecraft:") id.remove_prefix(10);
    if (id == "audio/ambient_sounds") return Key::Sounds;
    if (id == "audio/background_music") return Key::MusicList;
    if (id == "audio/music_volume") return Key::Volume;
    if (id == "visual/ambient_particles") return Key::Particles;
    if (id == "visual/default_dripstone_particle") return Key::Dripstone;
    if (id == "gameplay/water_evaporates") return Key::Evaporate;
    if (id == "gameplay/creaking_active") return Key::Creaking;
    if (id == "audio/firefly_bush_sounds") return Key::Firefly;
    return Key::Unknown;
}

void applyLayer(BiomeEffects& out, const Blocks& blocks, Key key, std::string_view op, const Nbt& a, const Nbt* b = nullptr, float weight = 0) {
    switch (key) {
        case Key::Sounds: out.sounds = soundsOf(a); break;
        case Key::MusicList:
            out.normal = musicOf(a.find("default"));
            out.creative = musicOf(a.find("creative"));
            out.underwater = musicOf(a.find("underwater"));
            break;
        case Key::Volume: {
            auto value = [](const Nbt& t) { return float(t.isNumber() ? t.number() : t.number("value")); };
            const float v = b ? mth::lerp(weight, value(a), value(*b)) : value(a);
            const float alpha = float(a.number("alpha", 1));
            out.volume = adjust(out.volume, v, b ? mth::lerp(weight, alpha, float(b->number("alpha", 1))) : alpha, op);
            break;
        }
        case Key::Particles: {
            if (op != "append") out.particles.clear();
            auto add = [&](const Nbt& list, float scale) {
                for (const auto& item : list.list) if (const auto* p = item.find("particle")) {
                    auto particle = particleOf(*p, blocks);
                    if (!particle.type.empty()) out.particles.emplace_back(std::move(particle), float(item.number("probability")) * scale);
                }
            };
            add(a, 1 - weight);
            if (b && weight > 0) add(*b, weight);
            break;
        }
        case Key::Dripstone: out.drip = particleOf(a, blocks); break;
        case Key::Evaporate: out.evaporate = combine(out.evaporate, a.i32() != 0, op); break;
        case Key::Creaking: out.creaking = combine(out.creaking, a.i32() != 0, op); break;
        case Key::Firefly: out.firefly = combine(out.firefly, a.i32() != 0, op); break;
        default: break;
    }
}

void applyMap(BiomeEffects& out, const Blocks& blocks, const Nbt* entry) {
    if (const Nbt* attrs = entry ? entry->find("attributes") : nullptr) {
        for (const auto& [id, n] : attrs->fields) {
            const Key key = keyOf(id);
            if (key == Key::Unknown) continue;
            const auto* argument = n.find("argument");
            applyLayer(out, blocks, key, n.string("modifier"), argument ? *argument : n);
        }
    }
}

struct AmbienceTrack {
    Key key = Key::Unknown;
    std::string op;
    int clock = 0, period = 0;
    bool interpolate = false;
    std::vector<std::pair<int, Nbt>> frames;
    std::size_t from = 0, to = 0;
    float weight = 0;

    bool sample(const Clocks& clocks) {
        const auto time = clocks.total(clock);
        const auto now = period > 0 ? (time % period + period) % period : time;
        std::size_t i = 0;
        while (i < frames.size() && now >= frames[i].first) ++i;
        const auto count = frames.size();
        const std::size_t start = i ? i - 1 : period > 0 ? count - 1 : 0;
        const std::size_t end = i < count ? i : period > 0 ? 0 : count - 1;
        float f = 0;
        if (interpolate && start != end) {
            const auto t0 = std::int64_t(frames[start].first) - (i == 0 ? period : 0);
            const auto t1 = std::int64_t(frames[end].first) + (i == count ? period : 0);
            if (t1 > t0) f = float(now - t0) / float(t1 - t0);
        }
        if (from == start && to == end && weight == f) return false;
        from = start, to = end, weight = f;
        return true;
    }
};

std::int64_t nextSeed(LegacyRandom& r) {
    const auto hi = std::uint64_t(r.nextInt()) << 32;
    return std::int64_t(hi + std::uint64_t(r.nextInt()));
}

Int3 cell(const Double3& p) { return {mth::floor(p[0]), mth::floor(p[1]), mth::floor(p[2])}; }

struct Loop {
    std::string id;
    SoundHandle handle = 0;
    std::shared_ptr<float> volume;
    int fade = 0;
    bool water = false, fading = false;
};

}  // namespace

struct Ambience::Impl {
    Ambience& owner;
    const Game& game;
    SoundEngine& engine;
    LegacyRandom ambientRandom, choices, musicRandom;
    int epoch = -1, registryEpoch = -1;
    std::string dimensionName;
    std::int64_t sampled = -1;
    std::vector<BiomeEffects> base, layers;
    std::vector<AmbienceTrack> tracks;
    bool hasParticles = false;
    std::vector<Loop> loops;
    std::vector<SoundHandle> extras;
    std::string previousLoop;
    float mood = 0;
    bool submerged = false;
    std::optional<bool> wet, instabuild;
    std::set<Uuid> bossMusic;
    Frequency frequency = Frequency::Default;
    bool started = false, rendered = false, wasCredits = false;
    std::optional<float> previousVolume;
    SoundHandle playing = 0;
    std::string current;
    int delay = 100;
    int previousMin = -1, previousMax = 0;
    float gain = 1;
    int flashClock = -1, flashOffset = 0, flashDuration = 0;
    std::int64_t flashSeed = 0;
    float flashX = 0, flashY = 0, intensity = 0;
    std::shared_ptr<Double3> probe = std::make_shared<Double3>();

    Impl(Ambience& self, const Game& g, SoundEngine& sound, std::int64_t seed)
        : owner(self), game(g), engine(sound), ambientRandom(seed), choices(seed), musicRandom(seed) {}

    LegacyRandom& level() { return owner.levelRandom ? *owner.levelRandom : ambientRandom; }

    void stopLoops() {
        for (const auto& loop : loops) engine.stop(loop.handle);
        for (const auto h : extras) engine.stop(h);
        loops.clear();
        extras.clear();
        previousLoop.clear();
        mood = 0;
        submerged = false;
        wet.reset();
    }

    void loadTracks(const Nbt* timelines) {
        if (!timelines) return;
        const auto& reg = game.registries;
        auto load = [&](int id) {
            const auto* line = reg.value("minecraft:timeline", id);
            const auto* map = line ? line->find("tracks") : nullptr;
            if (!map) return;
            for (const auto& [name, entry] : map->fields) {
                AmbienceTrack track;
                track.key = keyOf(name);
                const auto* frames = entry.find("keyframes");
                if (track.key == Key::Unknown || !frames) continue;
                track.clock = reg.id("minecraft:world_clock", line->string("clock"));
                track.period = line->i32("period_ticks");
                track.op = entry.string("modifier");
                track.interpolate = (track.key == Key::Volume || track.key == Key::Particles) && entry.string("ease") != "constant";
                for (const auto& k : frames->list) if (const auto* v = k.find("value")) track.frames.emplace_back(k.i32("ticks"), *v);
                if (!track.frames.empty()) tracks.push_back(std::move(track));
            }
        };
        auto add = [&](const std::string& name) {
            if (name.empty()) return;
            if (name.front() != '#') load(reg.id("minecraft:timeline", name));
            else if (const auto* set = reg.tag("minecraft:timeline", name.substr(1))) for (const int id : *set) load(id);
        };
        add(timelines->text);
        for (const auto& n : timelines->list) add(n.text);
    }

    void sync() {
        const auto time = game.clocks.gameTime;
        const bool reload = epoch != game.epoch || registryEpoch != game.registryEpoch;
        if (!reload && sampled == time) return;
        sampled = time;
        if (reload) {
            const bool changed = epoch < 0 || dimensionName != game.world.dimension().name;
            if (changed) {
                rendered = false;
                previousVolume.reset();
                probe = std::make_shared<Double3>(game.camera(1).position);
                flashSeed = flashOffset = flashDuration = 0;
                intensity = 0;
            }
            if (epoch >= 0 && epoch != game.epoch) {
                stopLoops();
                // 같은 차원의 부활은 연주를 유지하고 차원 이동 때만 이전 곡의 간격을 적용한다.
                if (!dimensionName.empty() && changed) {
                    engine.stop(playing);
                    current.clear();
                    playing = 0;
                    const Music previous{{}, previousMin, previousMax};
                    delay = nextDelay(previousMin < 0 ? nullptr : &previous) + 100;
                }
            }
            dimensionName = game.world.dimension().name;
            epoch = game.epoch;
            registryEpoch = game.registryEpoch;
            const auto& reg = game.registries;
            const Nbt* type = reg.value("minecraft:dimension_type", game.world.dimension().type);
            flashClock = type && type->string("skybox") == "end" ? reg.id("minecraft:world_clock", type->string("default_clock")) : -1;
            BiomeEffects dimension;
            dimension.drip.type = "minecraft:dripping_dripstone_water";
            applyMap(dimension, game.blocks, type);
            const int count = reg.size("minecraft:worldgen/biome");
            base.assign(std::size_t(count) + 1, dimension);
            for (int i = 0; i < count; ++i) applyMap(base[std::size_t(i)], game.blocks, reg.value("minecraft:worldgen/biome", i));
            tracks.clear();
            if (type) loadTracks(type->find("timelines"));
        }
        // 바닐라의 반딧불과 크리킹 시간표는 하루에 두 번만 바뀐다.
        bool dirty = reload;
        for (auto& track : tracks) dirty |= track.sample(game.clocks);
        if (!dirty) return;
        layers = base;
        hasParticles = false;
        for (auto& layer : layers) {
            for (const auto& t : tracks)
                applyLayer(layer, game.blocks, t.key, t.op, t.frames[t.from].second, t.weight > 0 ? &t.frames[t.to].second : nullptr, t.weight);
            layer.volume = std::clamp(layer.volume, 0.f, 1.f);
            hasParticles |= !layer.particles.empty();
        }
    }

    const BiomeEffects& at(Int3 p) const {
        // 환경음과 입자는 경계 흔들림과 공간 보간을 적용하지 않는다. 26.4 부터는 바로 그 칸의 바이옴을 본다 (EnvironmentAttributeSystem.BiomeLayer).
#if MC >= 260400
        const int id = game.world.biome(p[0], p[1], p[2]);
#else
        const int id = game.world.noiseBiome(p[0] >> 2, p[1] >> 2, p[2] >> 2);
#endif
        return std::size_t(id) < layers.size() ? layers[std::size_t(id)] : layers.back();
    }

    SoundHandle play(SoundRequest r, int wait = 0) {
        if (owner.onSound) owner.onSound(r);
        return engine.play(std::move(r), wait);
    }

    void positional(const char* id, SoundSource src, Double3 pos, float volume, float pitch) {
        SoundRequest r;
        r.id = id;
        r.position = pos;
        r.source = src;
        r.volume = volume;
        r.pitch = pitch;
        r.seed = nextSeed(level());
        play(std::move(r));
    }

    SoundRequest ambientSound(const std::string& id) {
        SoundRequest r;
        r.id = id;
        r.source = SoundSource::AMBIENT;
        r.seed = nextSeed(choices);
        r.relative = true;
        return r;
    }

    void startLoop(const std::string& id, bool water) {
        auto volume = std::make_shared<float>(1.f);
        auto r = ambientSound(id);
        r.looping = true;
        r.entity = [] { return Double3{}; };
        r.volumeSampler = [volume](SoundRandom&) { return *volume; };
        loops.push_back({id, play(std::move(r)), std::move(volume), 0, water, false});
    }

    void fadeLoops() {
        for (auto it = loops.begin(); it != loops.end();) {
            if (it->fade < 0) {
                engine.stop(it->handle);
                it = loops.erase(it);
                continue;
            }
            it->fade = std::min(40, it->fade + (it->water ? (submerged ? 1 : -2) : it->fading ? -1 : 1));
            *it->volume = float(std::max(it->fade, 0)) / 40.f;
            ++it;
        }
    }

    void transition(const Entity& player, bool now) {
        if (submerged != now && !game.spectator()) {
            positional(now ? "minecraft:ambient.underwater.enter" : "minecraft:ambient.underwater.exit", SoundSource::AMBIENT, player.pos, 1, 1);
            if (now) startLoop("minecraft:ambient.underwater.loop", true);
        }
        submerged = now;
    }

    void waterTick(const Entity& player) {
        transition(player, wet.value_or(player.eyeInWater));
        wet.reset();
        for (auto it = extras.begin(); it != extras.end();) {
            if (!submerged) engine.stop(*it);
            if (!submerged || !engine.active(*it)) it = extras.erase(it);
            else ++it;
        }
        if (!submerged) return;
        const float p = level().nextFloat();
        if (p < 0.01f) {
            const char* id = p < 0.0001f ? "minecraft:ambient.underwater.loop.additions.ultra_rare" :
                             p < 0.001f ? "minecraft:ambient.underwater.loop.additions.rare" : "minecraft:ambient.underwater.loop.additions";
            if (const auto h = play(ambientSound(id))) extras.push_back(h);
        }
    }

    void biomeTick(const Entity& player) {
        const auto& s = at(cell(player.pos)).sounds;
        if (s.loop != previousLoop) {
            previousLoop = s.loop;
            bool start = !s.loop.empty();
            for (auto& loop : loops) if (!loop.water) {
                loop.fading = loop.id != s.loop;
                if (!loop.fading) loop.fade = std::max(loop.fade, 0), start = false;
            }
            if (start) startLoop(s.loop, false);
        }
        auto& random = level();
        for (const auto& extra : s.additions) if (random.nextDouble() < extra.chance) {
            auto r = ambientSound(extra.id);
            r.attenuation = Attenuation::NONE;
            play(std::move(r));
        }
        if (s.mood.empty() || s.delay <= 0 || s.extent < 0 || s.extent > 1073741823) return;
        static const int poseField = entityField("Entity.DATA_POSE");
        const auto* pose = player.get<std::string>(poseField);
        const auto& type = entityType(player.type);
        Double3 eye = player.pos;
        eye[1] += (pose ? type.size(*pose).eyeHeight : type.eyeHeight) * player.scale();
        Int3 block;
        for (int i = 0; i < 3; ++i) block[i] = mth::floor(eye[i] + random.nextInt(2 * s.extent + 1) - s.extent);
        const int sky = game.world.skyLight(block[0], block[1], block[2]);
        if (sky > 0) mood -= float(sky) / 15.f * 0.001f;
        else mood -= float(game.world.blockLight(block[0], block[1], block[2]) - 1) / float(s.delay);
        mood = std::max(0.f, mood);
        if (mood < 1) return;
        mood = 0;
        Double3 dir;
        for (int i = 0; i < 3; ++i) dir[i] = block[i] + 0.5 - eye[i];
        const double length = std::sqrt(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
        auto r = ambientSound(s.mood);
        r.relative = false;
        for (int i = 0; i < 3; ++i) r.position[i] = eye[i] + dir[i] / length * (length + s.offset);
        play(std::move(r));
    }

    const Music* select() const {
        static const Music menu{"minecraft:music.menu", 20, 600, true}, dragon{"minecraft:music.dragon", 0, 0, true};
        if (owner.screenMusic) return &*owner.screenMusic;
        if (!game.entities.find(game.playerId)) return &menu;
        if (!bossMusic.empty() && game.world.dimension().name == "minecraft:the_end") return &dragon;
        const auto& b = at(cell(*probe));
        if (submerged && !b.underwater.id.empty()) return &b.underwater;
        const bool creative = instabuild ? *instabuild && game.mayFly : game.gameMode == 1;
        if (creative && !b.creative.id.empty()) return &b.creative;
        return b.normal.id.empty() ? nullptr : &b.normal;
    }

    int between(int low, int high) { return low >= high ? low : low + musicRandom.nextInt(high - low + 1); }

    int nextDelay(const Music* song) {
        const int cap = frequency == Frequency::Default ? 24000 : frequency == Frequency::Frequent ? 12000 : 0;
        if (!song) return cap;
        if (cap == 0) return 100;
        return between(std::min(song->minDelay, cap), std::min(song->maxDelay, cap));
    }

    void stopMusic(const Music* song) {
        engine.stop(playing);
        playing = 0;
        current.clear();
        delay = nextDelay(song) + 100;
    }

    void musicTick() {
        started = true;
        const bool inCredits = owner.screenMusic && owner.screenMusic->id == credits.id;
        // WinScreen.removed는 다음 화면이 등록되기 전에 호출된다.
        if (wasCredits && !inCredits && current == credits.id) stopMusic(&credits);
        wasCredits = inCredits;
        float target = 1.f;
        if (owner.screenMusic || !game.entities.find(game.playerId)) previousVolume.reset();
        else {
            const float now = at(cell(*probe)).volume;
            target = mth::lerp(1.f, previousVolume.value_or(now), now);
            previousVolume = now;
        }
        if (!current.empty() && gain != target) {
            if (gain < target) gain = std::min(target, gain + std::clamp(gain, 0.0005f, 0.005f));
            else {
                gain = 0.03f * target + 0.97f * gain;
                if (std::abs(gain - target) < 0.0001f || gain < target) gain = target;
            }
            gain = std::clamp(gain, 0.f, 1.f);
            if (gain <= 0.0001f) { stopMusic(select()); return; }
            engine.updateCategoryVolume(SoundSource::MUSIC, gain);
        }
        const Music* song = select();
        previousMin = song ? song->minDelay : -1;
        previousMax = song ? song->maxDelay : 0;
        if (!song) { delay = std::max(delay, 100); return; }
        if (!current.empty()) {
            if (song->replace && song->id != current) {
                engine.stop(playing);
                delay = between(0, song->minDelay / 2);
            }
            if (!engine.active(playing)) {
                current.clear();
                playing = 0;
                delay = std::min(delay, nextDelay(song));
            }
        }
        delay = std::min(delay, song->maxDelay);
        if (current.empty() && !owner.loading && --delay <= 0) {
            auto r = ambientSound(song->id);
            r.source = SoundSource::MUSIC;
            r.attenuation = Attenuation::NONE;
            current = song->id;
            playing = play(std::move(r));
            if constexpr (MC >= 260400) if (!playing) current.clear();  // MusicManager.startPlaying 의 NOT_STARTED
            delay = std::numeric_limits<int>::max();
        }
    }

    void endFlash() {
        if (flashClock < 0) return;
        const auto time = game.clocks.total(flashClock);
        if (time / 600 != flashSeed) {
            flashSeed = time / 600;
            LegacyRandom random(flashSeed);
            random.nextFloat();
            flashOffset = random.nextInt(201);
            flashDuration = 100 + random.nextInt(281);
            flashX = random.nextFloat() * 70.f - 60.f;
            flashY = random.nextFloat() * 360.f - 180.f;
        }
        const int t = int(time % 600) - flashOffset;
        const float last = intensity;
        intensity = t >= 0 && t <= flashDuration && flashDuration > 0 ? mth::sin(float(t) * kPi / float(flashDuration)) : 0.f;
        if (intensity <= 0 || last > 0 || wasCredits) return;
        const float yaw = -flashY * kDegToRad - kPi, pitch = -flashX * kDegToRad;
        const Double3 dir{mth::sin(yaw) * -mth::cos(pitch), mth::sin(pitch), mth::cos(yaw) * -mth::cos(pitch)};
        SoundRequest r;
        r.id = "minecraft:weather.end_flash";
        r.source = SoundSource::WEATHER;
        r.attenuation = Attenuation::NONE;
        r.seed = nextSeed(choices);
        r.entity = [eye = std::weak_ptr<Double3>(probe), dir]() -> std::optional<Double3> {
            const auto pos = eye.lock();
            if (!pos) return {};
            Double3 out = *pos;
            for (int i = 0; i < 3; ++i) out[i] += 10 * dir[i];
            return out;
        };
        r.position = *r.entity();
        play(std::move(r), 31);  // 이번 소리 틱이 끝난 뒤부터 30틱
    }
};

Ambience::Ambience(const Game& game, SoundEngine& sound, std::int64_t seed)
    : impl(std::make_unique<Impl>(*this, game, sound, seed)) {}

Ambience::~Ambience() { clear(); }

void Ambience::clear() {
    impl->stopLoops();
    impl->epoch = -1;
    impl->bossMusic.clear();
    impl->instabuild.reset();
    impl->wet.reset();
    impl->engine.stop(impl->playing);
    impl->current.clear();
    impl->playing = 0;
    impl->delay = 100;
    impl->previousMin = -1;
    if (impl->gain != 1) impl->engine.updateCategoryVolume(SoundSource::MUSIC, 1);
    impl->gain = 1;
    impl->probe.reset();
    impl->started = impl->wasCredits = false;
    if (screenMusic && screenMusic->id == credits.id) screenMusic.reset();
}

bool Ambience::handle(int id, Reader r) {
    namespace in = packets::play_in;
    if (id == in::PLAYER_ABILITIES) {
        impl->instabuild = packet::PlayerAbilities::read(r, impl->game.registries).instabuild;
    } else if (id == in::BOSS_EVENT) {
        using Boss = packet::BossEvent;
        auto b = Boss::read(r, impl->game.registries);
        if (b.operation == Boss::Remove) impl->bossMusic.erase(b.id);
        else if (b.operation == Boss::Add || b.operation == Boss::Properties) {
            if (b.playMusic) impl->bossMusic.insert(b.id);
            else impl->bossMusic.erase(b.id);
        }
    } else if (id == in::LOGIN || id == in::RESPAWN) {
        if (id == in::LOGIN) impl->bossMusic.clear();
        if (screenMusic && screenMusic->id == credits.id) screenMusic.reset();
        impl->instabuild.reset();
    } else if (id == in::GAME_EVENT) {
        const int event = r.u8();
        if (event == packet::GameEvent::ChangeGameMode) impl->instabuild.reset();
        else if (event == packet::GameEvent::WinGame) screenMusic = credits;
        else return false;
    } else return false;
    return true;
}

void Ambience::underwater(bool wet) {
    // 눈이 물에 들어간 소리만 이동 전 위치에서, 추가음은 이동 뒤에 낸다.
    impl->sync();
    impl->wet = wet;
    if (const auto* me = impl->game.entities.find(impl->game.playerId)) impl->transition(*me, wet);
}

void Ambience::camera(Double3 position) {
    if (impl->epoch != impl->game.epoch) impl->sync();
    *impl->probe = position;
    impl->rendered = true;
}

void Ambience::tick() {
    auto& s = *impl;
    s.sync();
    if (!s.rendered) *s.probe = s.game.camera(1).position;
    if (const auto* me = s.game.entities.find(s.game.playerId); me && !me->removed) {
        s.waterTick(*me);
        s.biomeTick(*me);
    } else s.stopLoops();
    s.musicTick();
    s.fadeLoops();
    s.endFlash();
}

void Ambience::lightning(const Entity& e) {
    impl->positional("minecraft:entity.lightning_bolt.thunder", SoundSource::WEATHER, e.pos, 10000.f, e.bolt->thunder);
    impl->positional("minecraft:entity.lightning_bolt.impact", SoundSource::WEATHER, e.pos, 2.f, e.bolt->impact);
}

void Ambience::setFrequency(Frequency f) {
    impl->frequency = f;
    if (!impl->started) return;
    impl->sync();
    impl->delay = impl->nextDelay(impl->select());
}

void Ambience::stopMusic() { impl->sync(); impl->stopMusic(impl->select()); }
void Ambience::setVolume(SoundSource source, float slider) { impl->engine.setVolume(source, slider); }
float Ambience::moodiness() const { return impl->mood; }
float Ambience::loopVolume(std::string_view id) const {
    for (const auto& loop : impl->loops) if (loop.id == id) return *loop.volume;
    return 0;
}
float Ambience::musicGain() const { return impl->gain; }
int Ambience::musicDelay() const { return impl->delay; }
std::string_view Ambience::currentMusic() const { return impl->current; }
SoundHandle Ambience::currentHandle() const { return impl->playing; }
std::string Ambience::currentFile() const {
    if (impl->current.empty()) return {};
    std::string file(impl->engine.selectedFile(impl->playing));  // 디코드가 끝나기 전에도 곡명은 정해져 있다.
    if (const auto at = file.find(":sounds/"); at != std::string::npos) file.erase(at + 1, 7);
    if (const auto dot = file.rfind('.'); dot != std::string::npos) file.resize(dot);
    return file;
}

Cloud Ambience::ambient(Int3 p) const {
    impl->sync();
    if (!impl->hasParticles) return {};
    return impl->at(p).particles;
}
Particle Ambience::dripstone(Int3 p) const { impl->sync(); return impl->at(p).drip; }
bool Ambience::evaporates(Int3 p) const { impl->sync(); return impl->at(p).evaporate; }
bool Ambience::creaking(Int3 p) const { impl->sync(); return impl->at(p).creaking; }
bool Ambience::fireflySounds(Int3 p) const {
    impl->sync();
    if (!impl->at(p).firefly) return false;
    const auto& game = impl->game;
    // 잎을 제외한 높이 지도가 필요할 때만 강수가 멈춘 높이에서 내려온다.
    for (int y = game.world.rainHeight(p[0], p[2]) - 1; y >= p[1]; --y) {
        const auto& f = game.blocks[game.world.block(p[0], y, p[2])];
        if (f.is(BlockFacts::MotionBlocking) && !f.is(BlockFacts::Leaves)) return false;
    }
    return true;
}

}  // namespace mc
