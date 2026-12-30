// Lua 의 sound 와 particles.spawn (docs/ADDONS.md 의 Sounds, Particles). 내고 섞고 그리는 것은 본체(src/sound.cpp, src/particles.cpp)가 하고 여기서는 시키기만 한다
#include "script.h"

#include "../../particles.h"
#include "../../screen.h"
#include "../../sound.h"

#include <climits>
#include <cmath>
#include <cstdio>

namespace mc::addons::lua {

struct Tone {  // sound.play 한 번
    int number = 0;                       // Lua 가 쥔 s 와 짝짓는다
    std::string id;
    std::shared_ptr<const SoundGuest> guest;
    SoundSource category = SoundSource::UI;
    Transition volume;
    float pitch = 1;
    bool loop = false, paused = false;
    bool over = false;                    // 멈추라고 했거나 따라가던 것이 사라졌다
    std::optional<SoundPosition> at;      // 없으면 어디서나 똑같이 들린다
    int entity = -1;
    Uuid uuid{};
    double end = HUGE_VAL;                // 서서히 작아져 멈추는 때
    SoundHandle handle = 0;               // 0 이면 아직 내지 못했다
};

namespace {

constexpr const char* kTone = "equilient.sound";
constexpr const char* kCategories[] = {"master", "music", "records", "weather", "blocks", "hostile", "neutral", "players", "ambient", "voice", "ui", nullptr};
static_assert(std::size(kCategories) == std::size_t(SoundSource::UI) + 2);
constexpr int kTones = 64;       // 한꺼번에 나는 것도, 1초에 내는 것도
constexpr int kSpawned = 4096;   // 한 틱에 뿌리는 입자

// ---- 옵션 표에서 하나씩. 틀리면 그 이름을 말한다 ----
bool given(lua_State* l, int table, const char* name, int type, const char* expected) {
    if (!option(l, table, name)) return false;
    if (lua_type(l, -1) != type) luaL_error(l, "%s: %s expected, got %s", name, expected, luaL_typename(l, -1));
    return true;
}
void within(lua_State* l, const char* name, double v, double least, double most) {
    if (v >= least && v <= most) return;
    char text[128];
    std::snprintf(text, sizeof text, "%s: from %.10g to %.10g expected", name, least, most);
    luaL_error(l, "%s", text);
}
double number(lua_State* l, int table, const char* name, double least, double most, double otherwise) {
    if (!given(l, table, name, LUA_TNUMBER, "a number")) return otherwise;
    const double v = lua_tonumber(l, -1);
    return within(l, name, v, least, most), lua_pop(l, 1), v;
}
bool flag(lua_State* l, int table, const char* name) {
    if (!given(l, table, name, LUA_TBOOLEAN, "true or false")) return false;
    const bool on = lua_toboolean(l, -1) != 0;
    return lua_pop(l, 1), on;
}
template <class F> std::size_t list(lua_State* l, int table, const char* name, std::size_t most, double least, double greatest, F&& each) {  // 수의 목록. most 개까지만 읽고 모두 몇 개인지 준다
    if (!given(l, table, name, LUA_TTABLE, "a list of numbers")) return 0;
    const std::size_t all = lua_rawlen(l, -1);
    for (std::size_t i = 1, n = std::min(all, most); i <= n; i++) {
        if (lua_rawgeti(l, -1, lua_Integer(i)) != LUA_TNUMBER) luaL_error(l, "%s: a list of numbers expected", name);
        const double v = lua_tonumber(l, -1);
        within(l, name, v, least, greatest), each(v), lua_pop(l, 1);
    }
    return lua_pop(l, 1), all;
}
std::optional<Double3> spot(lua_State* l, int table) {  // x, y, z
    constexpr const char* names[] = {"x", "y", "z"};
    Double3 p;
    int n = 0;
    for (std::size_t i = 0; i < 3; i++) p[i] = number(l, table, names[i], -3e7, 3e7, HUGE_VAL), n += p[i] != HUGE_VAL;
    if (n % 3) luaL_error(l, "x, y and z go together");
    return n ? std::optional(p) : std::nullopt;
}

// ---- sound ----
SoundEngine* engineOf(const Running& on) {
    const View* v = on.view();
    return v && v->at.sound ? v->at.sound() : nullptr;
}
const Game& gameOf(const Running& on) { return on.view()->at.ui.game; }
const Entity* entityAt(const Game& game, int id) {
    const Entity* e = game.entities.find(id);
    return e && !e->removed ? e : nullptr;
}
int categoryOf(const std::string& name) {
    for (int i = 0; kCategories[i]; i++) if (name == kCategories[i]) return i;
    return -1;
}

// 소리를 지금의 모습으로 적는다. 서서히 바뀌거나 무엇을 따라다니거나 되풀이하는(자막도 되풀이된다) 것만 엔진이 틱마다 다시 묻는다
void shape(SoundRequest& r, const std::shared_ptr<Tone>& t, const Game& game) {
    const double now = seconds();
    r.volume = float(t->volume.at(now)), r.pitch = t->pitch, r.position = t->at.value_or(SoundPosition{});
    r.volumeSampler = nullptr, r.entity = nullptr;
    if (!t->loop && t->entity < 0 && t->end == HUGE_VAL && t->volume.resting(t->volume.to, now)) return;
    r.volumeSampler = [t](SoundRandom&) { return float(t->volume.at(seconds())); };
    r.entity = [t, &game]() -> std::optional<SoundPosition> {
        if (t->entity >= 0) {
            const Entity* e = entityAt(game, t->entity);
            if (e && e->uuid == t->uuid) t->at = e->pos;
            else t->over = true;
        }
        t->over |= seconds() >= t->end;
        return t->over ? std::nullopt : std::optional(t->at.value_or(SoundPosition{}));
    };
}
void change(const Running& on, const std::shared_ptr<Tone>& t) {
    if (SoundEngine* engine = engineOf(on)) engine->change(t->handle, [&](SoundRequest& r, bool& paused) { shape(r, t, gameOf(on)), paused = t->paused; });
}
bool begin(const Running& on, const std::shared_ptr<Tone>& t, SoundEngine& engine) {
    if (!t->handle) t->volume.start = seconds();  // 기다리는 동안에는 커지지 않는다
    SoundRequest r;
    r.id = t->id, r.guest = t->guest, r.source = t->category, r.looping = t->loop, r.canStartSilent = true;
    r.relative = !t->at, r.attenuation = t->at ? Attenuation::LINEAR : Attenuation::NONE;
    r.seed = Clock::now().time_since_epoch().count();
    shape(r, t, gameOf(on));
    Controls::Action acting;
    t->handle = engine.play(std::move(r));
    if (t->paused) change(on, t);
    return t->handle != 0;
}
// 나고 있거나 차례를 기다린다. 되풀이하는 것은 팩을 다시 읽거나 소리 장치가 바뀌어 사라져도 곧 다시 난다
bool alive(const Running& on, const Tone& t) {
    if (t.over || seconds() >= t.end) return false;
    if (!t.handle) return true;
    const SoundEngine* engine = engineOf(on);
    const auto state = engine ? engine->state(t.handle) : SoundEngine::State::Lost;
    return state == SoundEngine::State::Playing || (state == SoundEngine::State::Lost && t.loop);
}
// 낼 차례인 것을 낸다. 거짓이면 끝났다
bool carry(const Running& on, const std::shared_ptr<Tone>& t) {
    if (!alive(on, *t)) return false;
    SoundEngine* engine = engineOf(on);
    if (engine && t->handle && engine->state(t->handle) == SoundEngine::State::Playing) return true;
    if (!engine || (!engine->ready() && (t->handle || engine->error().empty()))) return on.joined;  // 장면이나 장치를 여는 중이다. 나고 있던 되풀이는 장치가 돌아올 때까지도 기다린다
    return begin(on, t, *engine);  // 장치가 없으면 나지 않는다. 26.4 부터는 그래도 자막은 나온다
}
void mix(SoundEngine& engine, double now) {  // 애드온들이 줄여 둔 것을 곱한다
    std::array<double, std::size(kCategories) - 1> factors;
    factors.fill(1);
    for (const Running* r = runningHead; r; r = r->next) for (const auto& [source, factor] : r->ducks) factors[std::size_t(source)] *= factor.at(now);
    for (std::size_t i = 0; i < factors.size(); i++) engine.duck(SoundSource(i), float(factors[i]));
}

bool offer(lua_State* l, const View& view, std::string& name) {  // 꾸러미의 것은 소리 장치에 한 번 맡겨 두고 그 이름으로 낸다
    if (name.rfind("sounds/", 0) != 0) return name = fullId(name), true;
    Running& on = script(l).owner;
    std::string id = "equilient:addon/" + std::string(on.package.addon.id) + "/" + std::to_string(on.generation) + "/" + name;
    if (!on.sounds.count(id)) {
        if (!view.at.offer) return false;
        if (on.sounds.size() >= 64) luaL_error(l, "too many different sounds");
        view.at.offer(id, script(l).file(name, 4u << 20));
        on.sounds.insert(id);
    }
    return name = std::move(id), true;
}
double fade(lua_State* l, int table) {  // {fade = 초}
    if (lua_isnoneornil(l, table)) return 0;
    luaL_checktype(l, table, LUA_TTABLE);
    return number(l, table, "fade", 0, 60, 0);
}

int play(lua_State* l) {
    static int made = 0;
    lua_settop(l, 2);
    Script& s = script(l);
    Running& on = s.owner;
    auto t = std::make_shared<Tone>();
    auto guest = std::make_shared<SoundGuest>();
    t->id = str(l, 1, 128);
    if (t->id.empty() || t->id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.:/-") != t->id.npos) return luaL_argerror(l, 1, "not a sound name");
    if (!lua_isnil(l, 2)) {
        luaL_checktype(l, 2, LUA_TTABLE);
        const double volume = number(l, 2, "volume", 0, 1, 1), rise = fade(l, 2);
        t->volume = {rise ? 0 : volume, volume, seconds(), rise};
        t->pitch = float(number(l, 2, "pitch", .5, 2, 1)), t->loop = flag(l, 2, "loop");
        if (given(l, 2, "category", LUA_TSTRING, "a text")) {
            const std::string name = str(l, -1, 32);
            if (categoryOf(name) < 0) return luaL_error(l, "category: unknown category '%s'", name.c_str());
            t->category = SoundSource(categoryOf(name)), lua_pop(l, 1);
        }
        if (given(l, 2, "subtitle", LUA_TSTRING, "a text")) {  // 번역의 열쇠로도 쓰인다. 그냥 글이면 % 가 꾸밈으로 읽히지 않게
            for (const char c : str(l, -1, 256)) guest->caption.append(c == '%' ? 2 : 1, c);
            lua_pop(l, 1);
        }
        t->at = spot(l, 2), t->entity = int(number(l, 2, "entity", 0, INT_MAX, -1));
        if (t->entity >= 0 && t->at) return luaL_error(l, "give either x, y and z or an entity");
        guest->reach = float(number(l, 2, "distance", 1, 1024, 0));
        if (guest->reach > 0 && !t->at && t->entity < 0) return luaL_error(l, "distance: only for a sound with a position");
    }
    t->guest = std::move(guest);
    const View* v = on.view();
    if (t->entity >= 0) {
        const Entity* e = on.joined && v ? entityAt(v->at.ui.game, t->entity) : nullptr;
        if (!e) return lua_pushnil(l), 1;
        t->uuid = e->uuid, t->at = e->pos;
    }
    if (const auto now = Clock::now(); now - on.since > std::chrono::seconds(1)) on.since = now, on.played = 0;
    if (on.tones.size() >= kTones) on.tones.erase(std::remove_if(on.tones.begin(), on.tones.end(), [&](const auto& one) { return !alive(on, *one); }), on.tones.end());
    if (!v || !v->at.sound || on.played >= kTones || on.tones.size() >= kTones || !offer(l, *v, t->id)) return lua_pushnil(l), 1;
    on.played++;
    const bool waits = on.script.get() != &s || on.arriving;  // main.lua 와 "join" 에서 낸 것은 월드의 첫 틱을 기다린다. 그 앞의 장면은 곧 사라진다
    if (!waits && !carry(on, t)) return lua_pushnil(l), 1;
    t->number = ++made, on.tones.push_back(t);
    *static_cast<int*>(lua_newuserdatauv(l, sizeof(int), 0)) = t->number;
    return luaL_setmetatable(l, kTone), 1;
}

std::shared_ptr<Tone> mine(lua_State* l) {  // 끝난 것이면 비어 있다
    const int number = *static_cast<int*>(luaL_checkudata(l, 1, kTone));
    const Running& on = script(l).owner;
    for (const auto& t : on.tones) if (t->number == number) return alive(on, *t) ? t : nullptr;
    return nullptr;
}
int stop(lua_State* l) {
    const double fall = fade(l, 2), now = seconds();
    const auto t = mine(l);
    if (!t) return 0;
    const Running& on = script(l).owner;
    if (fall && t->handle) return t->volume = {t->volume.at(now), 0, now, fall}, t->end = std::min(t->end, now + fall), change(on, t), 0;
    t->over = true;
    if (SoundEngine* engine = engineOf(on)) engine->stop(t->handle);
    return 0;
}
int playing(lua_State* l) { return lua_pushboolean(l, mine(l) != nullptr), 1; }
int volume(lua_State* l) {
    const auto t = mine(l);
    const double now = seconds();
    if (lua_gettop(l) < 2) return t ? lua_pushnumber(l, t->volume.at(now)) : lua_pushnil(l), 1;
    const double to = range(l, 2, 0, 1), time = fade(l, 3);
    if (t && t->end == HUGE_VAL) t->volume = {t->volume.at(now), to, now, time}, change(script(l).owner, t);
    return 0;
}
int pitch(lua_State* l) {
    const auto t = mine(l);
    if (lua_gettop(l) < 2) return t ? lua_pushnumber(l, double(t->pitch)) : lua_pushnil(l), 1;
    const float to = float(range(l, 2, .5, 2));
    if (t) t->pitch = to, change(script(l).owner, t);
    return 0;
}
int pause(lua_State* l) {
    luaL_checktype(l, 2, LUA_TBOOLEAN);
    if (const auto t = mine(l)) t->paused = lua_toboolean(l, 2) != 0, change(script(l).owner, t);
    return 0;
}
std::shared_ptr<Tone> placed(lua_State* l) {
    auto t = mine(l);
    if (t && !t->at) luaL_error(l, "this sound has no position. Give x, y and z or an entity to sound.play");
    return t;
}
int place(lua_State* l) {
    Double3 p;
    for (int i = 0; i < 3; i++) p[std::size_t(i)] = range(l, i + 2, -3e7, 3e7);
    if (const auto t = placed(l)) t->at = p, t->entity = -1, change(script(l).owner, t);
    return 0;
}
int follow(lua_State* l) {
    luaL_checkany(l, 2);
    const int id = lua_isnil(l, 2) ? -1 : whole(l, 2, 0, INT_MAX);
    const auto t = placed(l);
    const Running& on = script(l).owner;
    const Entity* e = t && id >= 0 ? entityAt(gameOf(on), id) : nullptr;
    const bool done = t && (e || id < 0);
    if (e) t->uuid = e->uuid, t->at = e->pos;
    if (done) t->entity = id, change(on, t);
    return lua_pushboolean(l, done), 1;
}

// ---- 게임의 소리 ----
int stopAll(lua_State* l) {  // 이름, 분류, 둘 다. sound.stop("music") 처럼 이름 자리에 분류를 적어도 된다
    std::string id = lua_isnoneornil(l, 1) ? std::string() : str(l, 1, 256);
    int source = lua_isnoneornil(l, 2) ? categoryOf(id) : luaL_checkoption(l, 2, nullptr, kCategories);
    if (lua_isnoneornil(l, 2) && source >= 0) id.clear();
    if (!id.empty()) id = fullId(id);
    SoundEngine* engine = engineOf(script(l).owner);
    int n = 0;
    if (engine) engine->each([&](SoundHandle handle, const SoundRequest& r) {
        if ((id.empty() || fullId(r.id) == id) && (source <= 0 || int(r.source) == source)) engine->stop(handle), n++;  // "master" 는 모두다
    });
    return lua_pushinteger(l, n), 1;
}
int now(lua_State* l) {
    script(l).check(l);
    lua_newtable(l);
    int n = 0;
    if (const SoundEngine* engine = engineOf(script(l).owner)) engine->each([&](SoundHandle, const SoundRequest& r) { pushSound(l, r), lua_rawseti(l, -2, ++n); });
    return 1;
}
int level(lua_State* l) {  // 분류의 크기. 애드온마다 적어 둔 것을 mix 가 곱한다
    Running& on = script(l).owner;
    const int source = luaL_checkoption(l, 1, nullptr, kCategories);
    const auto it = on.ducks.find(source);
    const double now = seconds(), was = it == on.ducks.end() ? 1 : it->second.at(now);
    if (lua_gettop(l) < 2) return lua_pushnumber(l, was), 1;
    const double to = range(l, 2, 0, 1), time = fade(l, 3);
    if (!on.joined) return 0;
    on.ducks[source] = {was, to, now, time};
    if (SoundEngine* engine = engineOf(on)) mix(*engine, now);
    return 0;
}
int listed(lua_State* l, const std::vector<std::string>& names) {
    lua_createtable(l, int(names.size()), 0);
    lua_Integer n = 0;
    for (const auto& name : names) lua_pushlstring(l, name.data(), name.size()), lua_rawseti(l, -2, ++n);
    return 1;
}
int names(lua_State* l) {
    script(l).check(l);
    const SoundEngine* engine = engineOf(script(l).owner);
    return engine ? listed(l, engine->names()) : (lua_pushnil(l), 1);
}

// ---- particles ----
struct Spray {  // particles.spawn 한 번
    Particle what;
    ParticleEngine::Tune tune;
    Double3 at{}, way{}, spread{};
    std::vector<double> points;       // x, y, z 가 이어진 것. at 에서 센다
    std::vector<double> colors;       // 점마다의 색
    std::string sprite;               // 제 그림 대신 쓸 것
    double speed = 0;
    int count = 1, left = 0;          // 점마다 몇 개, 모두 해서 몇 개까지
    bool dye = false, force = false;  // dye: 스스로 색을 받는 종류

    static std::uint32_t argb(double color) { return std::uint32_t(color) | (color > 0xffffff ? 0 : 0xff000000); }
    void paint(double color) {
        (dye ? what.color : tune.color.emplace()) = int(argb(color));
        tune.alpha = float(argb(color) >> 24) / 255;
    }
    void operator()(ParticleEngine& engine) {
        Controls::Action acting;
        auto& random = engine.engineRandom();
        if (!sprite.empty()) tune.sprite = engine.picture(sprite);
        const std::size_t places = std::max<std::size_t>(1, points.size() / 3);
        for (std::size_t i = 0; i < places; i++) {
            if (i < colors.size()) paint(colors[i]);
            Double3 from = at;
            if (!points.empty()) for (std::size_t k = 0; k < 3; k++) from[k] += points[i * 3 + k];
            for (int n = 0; n < count; n++) {
                if (left-- <= 0) return;
                Double3 pos = from, vel = way;
                for (std::size_t k = 0; k < 3; k++) if (spread[k] > 0) pos[k] += random.nextGaussian() * spread[k];  // /particle 과 같은 퍼짐
                if (speed > 0) for (double& v : vel) v += random.nextGaussian() * speed;
                engine.add(what, pos, vel, force, tune);
            }
        }
    }
};

int blockState(lua_State* l, const Blocks& blocks, const std::string& name) {
    const std::string id = fullId(name);
    for (const BlockType& b : blocks.types) if (b.name == id) return b.defaultState;
    return luaL_error(l, "block: unknown block '%s'", name.c_str());
}
std::optional<Double3> triple(lua_State* l, int table, const char* name, double least, double greatest) {
    Double3 p{};
    std::size_t k = 0;
    const std::size_t n = list(l, table, name, 3, least, greatest, [&](double v) { p[k++] = v; });
    if (n && n != 3) luaL_error(l, "%s: three numbers expected", name);
    return n ? std::optional(p) : std::nullopt;
}

int spawn(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING), luaL_checktype(l, 2, LUA_TTABLE), lua_settop(l, 2);
    Running& on = script(l).owner;
    if (!on.view()) return lua_pushinteger(l, 0), 1;
    const Game& game = gameOf(on);
    Spray s;
    s.what.type = fullId(str(l, 1, 128));
    const std::string_view type = std::string_view(s.what.type).substr(s.what.type.find(':') + 1);
    const auto is = [&](auto... names) { return ((type == names) || ...); };
    if (game.registries.id("minecraft:particle_type", s.what.type) < 0) return luaL_error(l, "unknown particle '%s'", s.what.type.c_str());
#if MC >= 260400  // 바닐라의 기본값 (WaterCurrentDownParticleOptions, BubbleColumnUpParticleOptions)
    if (is("current_down")) s.what.scale = .5f;
    if (is("bubble_column_up")) s.what.power = 0;
#endif

    const auto at = spot(l, 2);
    s.at = at.value_or(Double3{});
    s.way = {number(l, 2, "vx", -100, 100, 0), number(l, 2, "vy", -100, 100, 0), number(l, 2, "vz", -100, 100, 0)};
    s.speed = number(l, 2, "speed", 0, 100, 0), s.count = int(number(l, 2, "count", 1, kSpawned, 1)), s.force = flag(l, 2, "force");
    if (option(l, 2, "spread")) {
        const bool each = lua_istable(l, -1);
        lua_pop(l, 1);
        if (each) s.spread = triple(l, 2, "spread", 0, 256).value_or(Double3{});
        else s.spread.fill(number(l, 2, "spread", 0, 256, 0));
    }
    s.dye = is("dust", "dust_color_transition", "entity_effect", "tinted_leaves", "flash", "effect", "instant_effect", "trail");
    constexpr double kWhite = 0xffffffff;
    if (const double color = number(l, 2, "color", 0, kWhite, -1); color >= 0) s.paint(color);
    s.what.toColor = s.what.color;
    if (const double color = number(l, 2, "to_color", 0, kWhite, -1); color >= 0) s.what.toColor = int(Spray::argb(color)), s.tune.toColor = s.what.toColor;
    (is("dust", "dust_color_transition") ? s.what.scale : s.tune.size) *= float(number(l, 2, "size", .01, 16, 1));
    s.tune.life = int(number(l, 2, "life", 1, 1200, 0));
    if (given(l, 2, "sprite", LUA_TSTRING, "a text")) s.sprite = fullId(str(l, -1, 128)), lua_pop(l, 1);
    if (is("trail", "vibration")) {  // 이 둘은 어딘가로 날아가고, 걸리는 시간이 곧 수명이다
        s.what.ticks = s.tune.life ? s.tune.life : 20;
        s.what.target = triple(l, 2, "target", -3e7, 3e7).value_or(s.at);
    }
    if (given(l, 2, "block", LUA_TSTRING, "the id of a block")) s.what.blockState = blockState(l, game.blocks, str(l, -1, 128)), lua_pop(l, 1);
    else if (is("block", "block_marker", "falling_dust", "dust_pillar", "block_crumble")) return luaL_error(l, "%s needs a block, for example block = \"minecraft:stone\"", s.what.type.c_str());
    int weight = 0;  // 아이템은 속이 클 수 있다. 1 KB 를 입자 하나로 쳐서 메모리를 채우지 못하게
    if (option(l, 2, "item")) s.what.item = stackAt(l, -1), weight = int(stackBytes(s.what.item) >> 10), lua_pop(l, 1);
    else if (is("item")) return luaL_error(l, "minecraft:item needs an item, for example item = \"minecraft:apple\"");

    const bool many = option(l, 2, "points");
    if (!many && !at) return luaL_error(l, "particles.spawn needs x, y and z or points");
    const auto room = std::size_t(on.joined ? std::max(0, kSpawned - on.spawned - weight) : 0);  // 넘치는 것은 읽지도 않는다
    const std::size_t n = list(l, 2, "points", room * 3, -3e7, 3e7, [&](double v) { s.points.push_back(v); });
    if (n % 3 || n > std::size_t(kSpawned) * 3) return luaL_error(l, "points: x, y and z for each of at most %d points expected", kSpawned);
    if (const auto c = list(l, 2, "colors", s.points.size() / 3, 0, kWhite, [&](double v) { s.colors.push_back(v); }); c && c != n / 3) return luaL_error(l, "colors: one for each of the points expected");
    const int taken = s.left = int(std::min(room, (many ? s.points.size() / 3 : 1) * std::size_t(s.count)));
    if (taken) on.spawned += taken + weight, on.puffs.push_back(std::move(s));
    return lua_pushinteger(l, taken), 1;
}
int kinds(lua_State* l) {
    script(l).check(l);
    if (!script(l).owner.view()) return lua_pushnil(l), 1;
    const Registries& all = gameOf(script(l).owner).registries;
    std::vector<std::string> names;
    for (int i = 0, n = all.size("minecraft:particle_type"); i < n; i++) names.push_back(all.name("minecraft:particle_type", i));
    std::sort(names.begin(), names.end());
    return listed(l, names);
}

}  // namespace

void pushSound(lua_State* l, const SoundRequest& r) {
    lua_createtable(l, 0, 8);
    lua_pushstring(l, r.id.c_str()), lua_setfield(l, -2, "id");
    lua_pushstring(l, kCategories[unsigned(r.source)]), lua_setfield(l, -2, "category");
    const auto number = [&](const char* key, double v) { lua_pushnumber(l, v), lua_setfield(l, -2, key); };
    number("x", r.position[0]), number("y", r.position[1]), number("z", r.position[2]);
    number("volume", r.volume), number("pitch", r.pitch);
    lua_pushboolean(l, r.relative), lua_setfield(l, -2, "relative");
}

void Running::tuneSounds() {
    if (!tones.empty()) tones.erase(std::remove_if(tones.begin(), tones.end(), [&](const auto& t) { return !carry(*this, t); }), tones.end());
    if (ducks.empty()) return;
    const double now = seconds();
    const Running* first = runningHead;
    while (first->ducks.empty()) first = first->next;
    if (SoundEngine* engine = first == this ? engineOf(*this) : nullptr) mix(*engine, now);  // 여럿이 줄여 두었어도 틱마다 한 번이면 된다
    for (auto it = ducks.begin(); it != ducks.end();) it = it->second.resting(1, now) ? ducks.erase(it) : std::next(it);
}
void Running::silence(bool placed) {
    SoundEngine* engine = engineOf(*this);
    for (const auto& t : tones) if (!placed || t->at) {
        t->over = true;
        if (engine) engine->stop(t->handle);
    }
    if (placed) return;
    tones.clear();
    if (ducks.empty()) return;
    ducks.clear();
    if (engine) mix(*engine, seconds());
}

void openSound(lua_State* l) {
    library(l, "sound", {{"play", safe<play>}, {"stop", safe<stopAll>}, {"list", safe<now>}, {"volume", safe<level>}, {"names", safe<names>}});
    library(l, "particles", {{"spawn", safe<spawn>}, {"names", safe<kinds>}});
    luaL_newmetatable(l, kTone);
    lua_newtable(l);
    for (const Entry& e : std::initializer_list<Entry>{{"stop", safe<stop>}, {"playing", safe<playing>}, {"volume", safe<volume>}, {"pitch", safe<pitch>}, {"pause", safe<pause>}, {"place", safe<place>}, {"follow", safe<follow>}})
        lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
    lua_pop(l, 1);
}

}  // namespace mc::addons::lua
