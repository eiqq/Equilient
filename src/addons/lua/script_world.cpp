// Lua 에 내주는 것 가운데 게임 세계: player, world, server
#include "script.h"

#include "../../entity_data.h"
#include "../../container_screen.h"
#include "../../entity_motion.h"
#include "../../hud_feed.h"
#include "../../item_tooltip.h"
#include "../../physics.h"
#include "../../raycast.h"
#include "../../screen.h"
#include "../../teams.h"
#include "../../world_options.h"

#include <algorithm>
#include <cmath>
#include <climits>
#include <deque>

namespace mc::addons::lua {
namespace {

struct Here {  // 지금 보이는 세계. 월드에 없으면 me 가 없다
    View& view;
    Game& game;
    const Entity* me;
    const HudInput* in;
    explicit Here(lua_State* l) : view(*need(l)), game(view.at.ui.game), me(script(l).owner.joined ? game.entities.find(game.playerId) : nullptr), in(view.at.feed ? &view.at.feed->seen() : nullptr) {}
    static View* need(lua_State* l) {
        if (View* v = script(l).owner.view()) return v;
        throw std::runtime_error("not available now");
    }
};
int text(lua_State* l, const std::string& s) { return lua_pushlstring(l, s.data(), s.size()), 1; }
void field(lua_State* l, const char* name, const std::string& value) { lua_pushlstring(l, value.data(), value.size()), lua_setfield(l, -2, name); }
void field(lua_State* l, const char* name, lua_Integer value) { lua_pushinteger(l, value), lua_setfield(l, -2, name); }
int truth(lua_State* l, bool value) { return lua_pushboolean(l, value), 1; }
int place(lua_State* l, const std::optional<GlobalPos>& at) {  // x, y, z, 차원
    if (!at) return 0;
    for (const int v : at->pos) lua_pushinteger(l, v);
    return text(l, at->dimension), 4;
}

// ---- player ----
int name(lua_State* l) {
    const Here at(l);
    if (!at.me) return 0;
    const auto* mine = at.game.infoOf(*at.me);  // 막 들어왔을 때는 접속자 목록이 아직 비어 있다
    return text(l, mine ? mine->profile.string("name") : at.game.myName);
}
int uuid(lua_State* l) {
    const Here at(l);
    return at.me ? text(l, uuidText(at.game.myUuid)) : 0;
}
int myTeam(lua_State* l) {
    const Here at(l);
    const auto* mine = at.me ? at.game.infoOf(*at.me) : nullptr;
    const std::string* team = mine ? at.game.scoreboard.teamName(mine->profile.string("name")) : nullptr;
    return team ? text(l, *team) : 0;
}
int pos(lua_State* l) {
    const Here at(l);
    if (!at.me) return 0;
    const float partial = script(l).partial;
    for (const double v : partial == 1 ? at.me->pos : at.me->at(partial)) lua_pushnumber(l, v);
    return 3;
}
int rotation(lua_State* l) {
    const Here at(l);
    if (!at.me) return 0;
    const float partial = script(l).partial;
    const double yaw = std::fmod(std::fmod(double(at.me->yaw(partial)) + 180, 360) + 360, 360) - 180;
    return lua_pushnumber(l, yaw), lua_pushnumber(l, at.me->pitch(partial)), 2;
}
int velocity(lua_State* l) {
    const Here at(l);
    if (!at.me) return 0;
    for (std::size_t i = 0; i < 3; i++) lua_pushnumber(l, at.me->pos[i] - at.me->old[i]);
    return 3;
}
int health(lua_State* l) {
    const Here at(l);
    if (!at.me || !at.in) return 0;
    return lua_pushnumber(l, at.in->health), lua_pushnumber(l, at.in->maxHealth), lua_pushnumber(l, at.in->absorption), 3;
}
int food(lua_State* l) {
    const Here at(l);
    return at.me && at.in ? (lua_pushinteger(l, at.in->food), lua_pushnumber(l, at.in->saturation), 2) : 0;
}
int xp(lua_State* l) {
    const Here at(l);
    return at.me && at.in ? (lua_pushinteger(l, at.in->level), lua_pushnumber(l, at.in->experience), 2) : 0;
}
int armor(lua_State* l) {
    const Here at(l);
    return at.me && at.in ? (lua_pushinteger(l, at.in->armor), 1) : 0;
}
int air(lua_State* l) {
    const Here at(l);
    return at.me && at.in ? (lua_pushinteger(l, at.in->air), lua_pushinteger(l, at.in->maxAir), 2) : 0;
}
int gamemode(lua_State* l) {
    const Here at(l);
    return at.me && at.game.gameMode >= 0 && at.game.gameMode < 4 ? (lua_pushstring(l, kGameModes[at.game.gameMode]), 1) : 0;
}
template <bool PlayerPhysics::*Is> int moving(lua_State* l) {
    const Here at(l);
    return at.me ? truth(l, at.game.playerPhysics && at.game.playerPhysics->*Is) : 0;
}
template <bool Game::*Is> int able(lua_State* l) {
    const Here at(l);
    return at.me ? truth(l, at.game.*Is) : 0;
}
int grounded(lua_State* l) {
    const Here at(l);
    return at.me ? truth(l, at.me->onGround) : 0;
}
int lastDeath(lua_State* l) {
    const Here at(l);
    return at.me ? place(l, at.game.lastDeath) : 0;
}
int cooldown(lua_State* l) {
    luaL_checkany(l, 1);
    const Here at(l);
    if (!at.me || lua_isnil(l, 1)) return 0;  // 빈손(player.item 이 nil)을 그대로 넘겨도 되게
    const auto [left, total] = at.view.at.ui.play.inventory.cooldownTicks(stackAt(l, 1));
    return lua_pushinteger(l, left), lua_pushinteger(l, total), 2;
}
int attack(lua_State* l) {
    if (lua_gettop(l)) return luaL_error(l, "player.attack_charge takes no arguments");
    const Here at(l);
    if (!at.me || at.game.spectator() || at.game.health <= 0) return 0;
    const auto [strength, ticks] = at.view.at.ui.play.attackGauge(*at.me);
    if (!(ticks > 0) || !std::isfinite(ticks)) return 0;
    lua_pushnumber(l, strength), lua_pushnumber(l, ticks);
    return 2;
}
int selected(lua_State* l) {
    const Here at(l);
    return at.me ? (lua_pushinteger(l, at.view.at.ui.play.inventory.selected() + 1), 1) : 0;
}
int slotIndex(lua_State* l, bool writing) {
    static const char* const kNames[] = {"mainhand", "offhand", "head", "chest", "legs", "feet", nullptr};
    static const int kSlots[] = {-1, 40, 39, 38, 37, 36};
    if (lua_type(l, 1) == LUA_TNUMBER) return (writing ? integer(l, 1, 1, 36) : whole(l, 1, 1, 36)) - 1;
    const int which = luaL_checkoption(l, 1, nullptr, kNames);
    if (writing && (!which || str(l, 1, 16) != kNames[which])) return luaL_error(l, "player.set_slot: invalid slot");
    return kSlots[which];
}
int item(lua_State* l) {
    const Here at(l);
    const auto& inventory = at.view.at.ui.play.inventory;
    const int index = slotIndex(l, false);
    return at.me && pushItem(l, index < 0 ? inventory.hand() : inventory.item(index), at.view.at.ui.language);
}
int setSlot(lua_State* l) {
    if (lua_gettop(l) != 2) return luaL_error(l, "player.set_slot expects a slot and a stack or nil");
    const int index = slotIndex(l, true);
    const Here at(l);
    auto& r = script(l).owner;
    auto& ui = at.view.at.ui;
    // 그리거나 묻는 도중에는 그 아이템을 쥐고 있다
    if (!at.me || !ui.play.infiniteItems() || r.placements >= 40 || ScreenLock::depth || script(l).canvas) return lua_pushboolean(l, 0), 1;
    auto stack = lua_isnil(l, 2) ? ItemStack{} : stackAt(l, 2);
    if (stack.item == "minecraft:air") stack = {};
    const bool ok = setCreativeSlot(ui, index, std::move(stack));
    if (ok) ++r.placements;
    return lua_pushboolean(l, ok), 1;
}
int effects(lua_State* l) {
    const Here at(l);
    if (!at.me || !at.in) return 0;
    lua_createtable(l, int(at.in->effects.size()), 0);
    for (std::size_t i = 0; i < at.in->effects.size(); i++) {
        const HudInput::Effect& e = at.in->effects[i];
        lua_createtable(l, 0, 3);
        field(l, "id", e.id), field(l, "duration", e.duration), lua_pushboolean(l, e.beneficial), lua_setfield(l, -2, "beneficial");
        lua_rawseti(l, -2, lua_Integer(i + 1));
    }
    return 1;
}
std::string displayName(const ScreenHost& ui, const Entity& e, bool custom) {
    const auto& id = entityType(e.type).name;
    static const int nameId = entityField("Entity.DATA_CUSTOM_NAME");
    if (const Nbt* tag = custom ? e.get<Nbt>(nameId) : nullptr; tag && *tag)
        return plain(Component::fromNbt(*tag), ui.language);
    if (const auto* info = ui.game.infoOf(e)) return info->profile.string("name");
    if (ui.language) {
        std::string key = "entity." + id;
        std::replace(key.begin(), key.end(), ':', '.');
        if (auto i = ui.language->entries.find(key); i != ui.language->entries.end()) return i->second;
    }
    return id;
}
void describe(lua_State* l, const Here& at, const Entity& e, bool custom) {
    field(l, "id", entityType(e.type).name);
    field(l, "name", displayName(at.view.at.ui, e, custom));
}
int vehicle(lua_State* l) {
    if (lua_gettop(l)) return luaL_error(l, "vehicle takes no arguments");
    const Here at(l);
    const Entity* e = at.me && at.me->rides() ? at.game.entities.find(at.me->vehicle) : nullptr;
    if (!e || e->removed) return 0;
    lua_createtable(l, 0, 7);
    field(l, "number", e->id), describe(l, at, *e, true);
    static const int hp = entityField("LivingEntity.DATA_HEALTH_ID");
    const auto& fields = entityType(e->type).fields;
    const float* h = unsigned(hp) < fields.size() && fields[hp].name == "LivingEntity.DATA_HEALTH_ID" ? e->get<float>(hp) : nullptr;
    lua_pushnumber(l, h ? *h : 0), lua_setfield(l, -2, "health");
    lua_pushnumber(l, e->attribute("minecraft:max_health", h ? 20 : 0)), lua_setfield(l, -2, "max_health");
    const bool jump = at.view.at.feed && at.view.at.feed->canJump();
    lua_pushboolean(l, jump), lua_setfield(l, -2, "can_jump");
    lua_pushnumber(l, jump ? std::clamp(e->jumpScale, 0.f, 1.f) : 0.f), lua_setfield(l, -2, "jump");
    return 1;
}
int usingItem(lua_State* l) {
    if (lua_gettop(l)) return luaL_error(l, "using takes no arguments");
    const Here at(l);
    const auto& play = at.view.at.ui.play;
    if (!at.me || !play.usingItem() || !pushItem(l, play.activeItem(), at.view.at.ui.language)) return 0;
    return lua_pushinteger(l, std::max(0, play.useDuration() - play.useRemaining())), 2;
}
int target(lua_State* l) {  // 조준점이 가리키는 것, 손이 닿는 거리 안에서. 본체가 이미 고른 그것만 알려 준다
    const Here at(l);
    const HitResult* hit = at.me && at.view.at.feed ? at.view.at.feed->hit : nullptr;
    if (!hit) return 0;
    return pushTarget(l,*hit), 1;
}

// ---- world ----
int worldTime(lua_State* l) {  // 하루 안의 시각과 날 수. 하루의 길이는 서버가 준 시간표(timeline day)에 있다
    const Here at(l);
    const Registries& reg = at.game.registries;
    const Nbt* day = at.me ? reg.value("minecraft:timeline", reg.id("minecraft:timeline", "day")) : nullptr;
    const int period = day ? day->i32("period_ticks") : 0;
    if (period <= 0) return 0;
    const std::int64_t total = at.game.clocks.total(reg.id("minecraft:world_clock", day->string("clock")));
    return lua_pushinteger(l, total % period), lua_pushinteger(l, total / period), 2;
}
int weather(lua_State* l) {  // Level.isThundering, isRaining
    const Here at(l);
    return at.me ? (lua_pushstring(l, at.game.weather.thunderLevel() > 0.9f ? "thunder" : at.game.weather.rainLevel() > 0.2f ? "rain" : "clear"), 1) : 0;
}
int dimension(lua_State* l) {
    const Here at(l);
    return at.me && at.game.world.dimension().type >= 0 ? text(l, at.game.world.dimension().name) : 0;
}
int coordinate(lua_State* l, int index) {
    const double v = luaL_checknumber(l, index);
    if (!(v >= -32000000 && v <= 32000000)) luaL_argerror(l, index, "coordinate out of range");
    return int(std::floor(v));
}
BlockPos point(lua_State* l, int index = 1) { return {coordinate(l, index), coordinate(l, index + 1), coordinate(l, index + 2)}; }
const Section* section(const World& world, BlockPos p) { return world.section({p.x >> 4, p.y >> 4, p.z >> 4}); }
int stateAt(const Section& s, BlockPos p) { return s.onlyAir() ? 0 : s.blocks.get(cellIndex(p.x, p.y, p.z)); }
void blockName(lua_State* l, const Blocks& blocks, int state) {
    Script& s = script(l);
    const auto i = blocks[state].block + 1;
    lua_rawgeti(l, LUA_REGISTRYINDEX, s.names);
    if (lua_rawgeti(l, -1, i) == LUA_TNIL) {
        lua_pop(l, 1);
        text(l, blocks.types[i - 1].name), lua_pushvalue(l, -1), lua_rawseti(l, -3, i);
    }
    lua_remove(l, -2);
}
int block(lua_State* l) {
    const BlockPos p = point(l);
    const Running& on = script(l).owner;
    const View* v = on.view();
    if (!on.joined || !v) return 0;
    const Game& game = v->at.ui.game;
    const Section* s = section(game.world, p);
    if (!s) return 0;
    return blockName(l, game.blocks, stateAt(*s, p)), 1;
}
int pushState(lua_State* l, const Here& at, int state) {
    auto props = at.view.at.ui.play.blockProperties(state);
    lua_newtable(l);
    while (!props.empty()) {
        const auto end = props.find(',');
        const auto pair = props.substr(0, end);
        const auto split = pair.find('=');
        if (split != pair.npos) {
            lua_pushlstring(l, pair.data(), split), lua_pushlstring(l, pair.data() + split + 1, pair.size() - split - 1);
            lua_rawset(l, -3);
        }
        if (end == props.npos) break;
        props.remove_prefix(end + 1);
    }
    return 1;
}
int state(lua_State* l) {
    const Here at(l);
    const BlockPos p = point(l);
    const Section* s = at.me ? section(at.game.world, p) : nullptr;
    return s ? pushState(l, at, stateAt(*s, p)) : 0;
}
int blockData(lua_State* l) {
    const Here at(l);
    const BlockPos p = point(l);
    script(l).check(l);
    const BlockEntity* e = at.me ? at.game.world.blockEntity(p) : nullptr;
    return e ? (pushData(l, e->data, at.view.at.ui.language), 1) : 0;
}
int top(lua_State* l) {
    const Here at(l);
    const World& w = at.game.world;
    const int x = coordinate(l, 1), z = coordinate(l, 2);
    if (!at.me) return 0;
    const int y = w.heightAt(World::Surface, x, z) - 1;
    if (y < w.dimension().minY) return 0;
    return lua_pushinteger(l, y), blockName(l, at.game.blocks, w.block(x, y, z)), 2;
}
int color(lua_State* l) {
    const Here at(l);
    const BlockPos p = point(l);
    const Section* s = at.me ? section(at.game.world, p) : nullptr;
    if (!s) return 0;
    script(l).check(l);
    const auto rgb = at.view.color(stateAt(*s, p), p.x, p.y, p.z);
    return rgb <= 0xffffff ? (lua_pushinteger(l, rgb), 1) : 0;
}
int light(lua_State* l) {
    const Here at(l);
    const BlockPos p = point(l);
    const World& w = at.game.world;
    if (!at.me || !section(w, p)) return 0;
    return lua_pushinteger(l, w.blockLight(p.x, p.y, p.z)), lua_pushinteger(l, w.skyLight(p.x, p.y, p.z)), 2;
}
int biome(lua_State* l) {
    const Here at(l);
    const bool here = !lua_gettop(l);
    BlockPos p = here ? BlockPos{} : point(l);
    if (!at.me) return 0;
    if (here) {
        for (double v : at.me->pos) if (!(v >= -32000000 && v <= 32000000)) return 0;
        p = {int(std::floor(at.me->pos[0])), int(std::floor(at.me->pos[1])), int(std::floor(at.me->pos[2]))};
    }
    if (!section(at.game.world, p)) return 0;
    const std::string found = at.game.registries.name("minecraft:worldgen/biome", at.game.world.biome(p.x, p.y, p.z));
    return found.empty() ? 0 : text(l, found);
}

// ---- 태그: 서버가 준 것 ----
std::string named(lua_State* l, int index) {
    luaL_checktype(l, index, LUA_TSTRING);
    const auto id = str(l, index, 256);
    const auto [space, path] = splitId(id);
    if (path.empty() || !validNamespace(space) || !validPath(path)) luaL_argerror(l, index, "expected an id such as \"minecraft:stone\", without #");
    return space + ":" + path;
}
std::pair<const char*, int> thing(lua_State* l, const Here& at) {  // 앞의 두 인자: 종류와 이름 -> 등록부와 번호
    static const char* const kinds[] = {"block", "item", "entity", "fluid", "biome", "enchantment", nullptr};
    static const char* const registries[] = {"minecraft:block", "minecraft:item", "minecraft:entity_type", "minecraft:fluid", "minecraft:worldgen/biome", "minecraft:enchantment"};
    const char* const registry = registries[luaL_checkoption(l, 1, nullptr, kinds)];
    const auto id = named(l, 2);
    return {registry, at.me ? at.game.registries.id(registry, id) : -1};
}
int tagged(lua_State* l) {
    const Here at(l);
    const auto [registry, id] = thing(l, at);
    const auto tag = named(l, 3);
    return id >= 0 ? truth(l, at.game.registries.tagged(registry, tag, id)) : 0;
}
int tags(lua_State* l) {
    const Here at(l);
    const auto [registry, id] = thing(l, at);
    script(l).check(l);
    if (id < 0) return 0;
    lua_newtable(l);
    lua_Integer n = 0;
    for (const std::string& tag : at.game.registries.tagsOf(registry, id)) text(l, tag), lua_rawseti(l, -2, ++n);
    return 1;
}

int difficulty(lua_State* l) {
    static const char* const names[] = {"peaceful", "easy", "normal", "hard"};
    const Here at(l);
    return at.me ? (lua_pushstring(l, names[worldDifficulty(at.view.at.ui) & 3]), 1) : 0;
}
int hardcore(lua_State* l) {
    const Here at(l);
    return at.me && at.view.at.feed ? truth(l, at.view.at.feed->hardcore) : 0;
}
int border(lua_State* l) {
    const Here at(l);
    if (!at.me) return 0;
    const WorldBorder& b = at.game.border;
    lua_createtable(l, 0, 5);
    const std::pair<const char*, double> numbers[] = {{"x", b.centerX}, {"z", b.centerZ}, {"size", b.width()}, {"target", b.nextWidth()}};
    for (const auto& [key, v] : numbers) lua_pushnumber(l, v), lua_setfield(l, -2, key);
    return field(l, "ticks", b.ticksLeft()), 1;
}
int spawn(lua_State* l) {
    const Here at(l);
    return at.me ? place(l, at.game.spawn) : 0;
}

int scan(lua_State* l) {
    const Here at(l);
    BlockPos a = point(l), b = point(l, 4);
    if (a.x > b.x) std::swap(a.x, b.x);
    if (a.y > b.y) std::swap(a.y, b.y);
    if (a.z > b.z) std::swap(a.z, b.z);
    if (b.x - a.x >= kScanSide || b.y - a.y >= kScanSide || b.z - a.z >= kScanSide) return luaL_error(l, "scan: at most %d blocks per side", kScanSide);
    luaL_checktype(l, 7, LUA_TTABLE);
    const auto count = lua_rawlen(l, 7);
    if (!count || count > kIds) return luaL_argerror(l, 7, "expected 1 to 64 block ids");
    const lua_Integer limit = luaL_optinteger(l, 8, kFound);
    if (limit < 1 || limit > kFound) return luaL_argerror(l, 8, "expected 1 to 4096");
    if (!at.me) return 0;
    const Blocks& blocks = at.game.blocks;
    std::vector<std::uint8_t> wanted(blocks.types.size());
    for (std::size_t i = 1; i <= count; i++) {
        if (lua_rawgeti(l, 7, lua_Integer(i)) != LUA_TSTRING) return luaL_argerror(l, 7, "expected a list of block ids");
        const auto id = str(l, -1, 256);
        lua_pop(l, 1);
        for (std::size_t j = 0; j < wanted.size(); j++) if (blocks.types[j].name == id) { wanted[j] = 1; break; }
    }
    lua_newtable(l);
    int n = 0;
    const auto match = [&](int state) { return wanted[blocks[state].block] != 0; };
    for (int sy = a.y >> 4; sy <= b.y >> 4; sy++) for (int sz = a.z >> 4; sz <= b.z >> 4; sz++) for (int sx = a.x >> 4; sx <= b.x >> 4; sx++) {
        script(l).check(l);
        const Section* s = at.game.world.section({sx, sy, sz});
        if (!s) continue;
        const auto& palette = s->blocks.states();
        if (s->onlyAir() ? !match(0) : !palette.empty() && std::none_of(palette.begin(), palette.end(), match)) continue;
        for (int y = std::max(a.y, sy * 16); y <= std::min(b.y, sy * 16 + 15); y++)
            for (int z = std::max(a.z, sz * 16); z <= std::min(b.z, sz * 16 + 15); z++)
                for (int x = std::max(a.x, sx * 16); x <= std::min(b.x, sx * 16 + 15); x++) {
                    const int id = stateAt(*s, {x, y, z});
                    if (!match(id)) continue;
                    if (!(n & 127)) script(l).check(l);
                    lua_createtable(l, 0, 4);
                    field(l, "x", x), field(l, "y", y), field(l, "z", z);
                    blockName(l, blocks, id), lua_setfield(l, -2, "id");
                    lua_rawseti(l, -2, ++n);
                    if (n == limit) return 1;
                }
    }
    return 1;
}

void details(lua_State* l, const Here& at, const Entity& e) {  // world.entity 에만 있는 것. 표는 스택의 맨 위
    static const int flags = entityField("Entity.DATA_SHARED_FLAGS_ID"), custom = entityField("Entity.DATA_CUSTOM_NAME");
    const Language* const words = at.view.at.ui.language;
    const auto number = [&](const char* key, double v) { lua_pushnumber(l, v), lua_setfield(l, -2, key); };
    const auto yes = [&](const char* key, bool v) { lua_pushboolean(l, v), lua_setfield(l, -2, key); };
    field(l, "uuid", uuidText(e.uuid));
    number("vx", e.pos[0] - e.old[0]), number("vy", e.pos[1] - e.old[1]), number("vz", e.pos[2] - e.old[2]);
    const EntitySize size = motion::size(e);
    number("width", size.width), number("height", size.height);
    yes("on_ground", e.onGround);
    if (const int* bits = e.get<int>(flags)) yes("glowing", *bits & 64);
    if (const Nbt* tag = e.get<Nbt>(custom); tag && *tag) parts(l, readText(*tag), words), lua_setfield(l, -2, "name_parts");
    if (const auto* mine = teams::teamOf(at.game, e))  // 길들인 것은 주인의 팀이다
        for (const auto& [id, team] : at.game.scoreboard.teams) if (&team == mine) field(l, "team", id);
    if (e.rides()) field(l, "vehicle", e.vehicle);
    lua_createtable(l, int(e.passengers.size()), 0);
    for (std::size_t i = 0; i < e.passengers.size(); i++) lua_pushinteger(l, e.passengers[i]), lua_rawseti(l, -2, lua_Integer(i + 1));
    lua_setfield(l, -2, "passengers");
    for (const auto& [key, stack] : e.equipment) if (pushItem(l, stack, words)) lua_setfield(l, -2, key.c_str());

    // 종류마다 이름이 다른 칸들: 아이템(떨어진 것, 디스플레이, 액자, 던진 것), 블록(디스플레이, TNT, 엔더맨이 든 것, 광산 수레에 얹은 것), 새끼인가, 글
    int block = entityType(e.type).name == "minecraft:falling_block" ? e.spawnData : -1;
    const auto& fields = entityType(e.type).fields;
    for (std::size_t i = 0; i < std::min(fields.size(), e.data.size()); i++) {
        const std::string &name = fields[i].name, &codec = entitySerializers()[std::size_t(fields[i].serializer)];
        const EntityValue& v = e.data[i];
        if (const auto* stack = std::get_if<ItemStack>(&v)) {
            if (pushItem(l, *stack, words)) lua_setfield(l, -2, "item");
        } else if (const int* state = std::get_if<int>(&v); state && (codec == "BLOCK_STATE" || codec == "OPTIONAL_BLOCK_STATE")) block = *state;
        else if (const bool* baby = std::get_if<bool>(&v); baby && name.find(".DATA_BABY_ID") != name.npos) yes("baby", *baby);
        else if (const Nbt* said = std::get_if<Nbt>(&v); said && name == "TextDisplay.DATA_TEXT_ID") textField(l, "text", "parts", readText(*said), words);
    }
    if (block >= 0 && block < at.game.blocks.size()) blockName(l, at.game.blocks, block), lua_setfield(l, -2, "block"), pushState(l, at, block), lua_setfield(l, -2, "state");
}
void pushEntity(lua_State* l, const Here& at, const Entity& e, bool detailed) {
    static const int flags = entityField("Entity.DATA_SHARED_FLAGS_ID"), healthId = entityField("LivingEntity.DATA_HEALTH_ID");
    const float t = script(l).partial;
    const Double3 p = t == 1 ? e.pos : e.at(t);
    lua_createtable(l, 0, 11);
    describe(l, at, e, true), field(l, "number", e.id);
    const auto number = [&](const char* key, double v) { lua_pushnumber(l, v), lua_setfield(l, -2, key); };
    number("x", p[0]), number("y", p[1]), number("z", p[2]), number("yaw", e.yaw(t)), number("pitch", e.pitch(t));
    if (const auto* bits = e.get<int>(flags)) {
        lua_pushboolean(l, *bits & 32), lua_setfield(l, -2, "invisible");
        lua_pushboolean(l, *bits & 2), lua_setfield(l, -2, "sneaking");
    }
    const auto& fields = entityType(e.type).fields;
    if (unsigned(healthId) < fields.size() && fields[healthId].name == "LivingEntity.DATA_HEALTH_ID") {
        if (const float* hp = e.get<float>(healthId)) number("health", *hp);
        if (const auto it = e.attributes.find("minecraft:max_health"); it != e.attributes.end()) number("max_health", it->second);
    }
    if (detailed) details(l, at, e);
}
int entities(lua_State* l) {
    const Here at(l);
    if (!at.me) return 0;
    lua_createtable(l, int(std::min<std::size_t>(at.game.entities.size(), 4096)), 0);
    int n = 0;
    at.game.entities.each([&](const Entity& e) {
        if (!(n & 31)) script(l).check(l);
        if (&e != at.me && !e.removed) pushEntity(l, at, e, false), lua_rawseti(l, -2, ++n);
    });
    return 1;
}
int entity(lua_State* l) {
    const Here at(l);
    const auto id = luaL_checkinteger(l, 1);
    if (id < INT_MIN || id > INT_MAX) return luaL_argerror(l, 1, "entity number out of range");
    const Entity* e = at.me ? at.game.entities.find(int(id)) : nullptr;
    if (!e || e == at.me || e->removed) return 0;
    return pushEntity(l, at, *e, true), 1;
}

// ---- server ----
int address(lua_State* l) {
    const Here at(l);
    return at.me && !at.view.at.ui.address.empty() ? text(l, at.view.at.ui.address) : 0;
}
int ping(lua_State* l) {
    const Here at(l);
    const auto mine = at.game.players.find(at.game.myUuid);
    return at.me && mine != at.game.players.end() ? (lua_pushinteger(l, mine->second.latency), 1) : 0;
}

int ray(lua_State* l) {  // 어디서 어디로든. 겨눈 것(player.target)과 달리 손이 닿는 거리를 따지지 않는다
    const Here at(l);
    Double3 from, way;
    for (int i = 0; i < 3; i++) from[std::size_t(i)] = range(l, i + 1, -3e7, 3e7), way[std::size_t(i)] = range(l, i + 4, -1e6, 1e6);
    const double length = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), far = range(l, 7, 0, kRay);
    if (!(length > 0)) return luaL_argerror(l, 4, "a direction is expected");
    bool collision = false, fluids = false, entities = false;
    if (!lua_isnoneornil(l, 8)) {
        luaL_checktype(l, 8, LUA_TTABLE);
        if (option(l, 8, "collision")) luaL_checktype(l, -1, LUA_TBOOLEAN), collision = lua_toboolean(l, -1) != 0, lua_pop(l, 1);
        if (option(l, 8, "fluids")) luaL_checktype(l, -1, LUA_TBOOLEAN), fluids = lua_toboolean(l, -1) != 0, lua_pop(l, 1);
        if (option(l, 8, "entities")) luaL_checktype(l, -1, LUA_TBOOLEAN), entities = lua_toboolean(l, -1) != 0, lua_pop(l, 1);
    }
    script(l).check(l);
    if (!at.me) return 0;
    Double3 to;
    for (std::size_t i = 0; i < 3; i++) to[i] = from[i] + way[i] * far / length;
    HitResult hit = clip(at.game, from, to, collision ? RayBlock::Collider : RayBlock::Outline, fluids ? RayFluid::Any : RayFluid::None);
    if (entities) if (const HitResult met = across(at.game, from, hit.type == HitResult::Miss ? to : hit.location); met.type == HitResult::Entity) hit = met;
    pushTarget(l, hit);
    for (const double v : hit.type == HitResult::Miss ? to : hit.location) lua_pushnumber(l, v);
    return 4;
}

}  // namespace

// 세계가 바뀌는 동안에는 값만 모으고, 틱에서 한꺼번에 알린다.
namespace {
using Column = std::pair<int,int>;
struct At { BlockPos pos; int type; };
struct Seen {
    int number, type;
    Double3 pos{};
    std::string name;
    bool gone = false, shortLife = false;
    float yaw = 0, pitch = 0;
    int flags = 0;
    std::optional<float> health;
    std::optional<double> maximum;
};
constexpr std::size_t kBatch = 4096, kPending = 65536;
template<class T> void enqueue(std::deque<T>& q, T v) { if (q.size() < kPending) q.push_back(std::move(v)); }

template<class T, class F> void listOf(lua_State* l, const std::deque<T>& q, F push) {
    const auto n = std::min(kBatch, q.size());
    lua_createtable(l, int(n), 0);
    for (std::size_t i = 0; i < n; ++i) {
        if (!(i & 63)) script(l).check(l);
        push(q[i]), lua_rawseti(l, -2, int(i+1));
    }
}
template<class T> void consume(std::deque<T>& q) { q.erase(q.begin(),q.begin()+std::min(kBatch,q.size())); }
void xyz(lua_State* l, BlockPos p) {
    field(l,"x",p.x), field(l,"y",p.y), field(l,"z",p.z);
}
void column(lua_State* l, Column c) {
    lua_createtable(l,0,2);
    field(l,"x",c.first), field(l,"z",c.second);
}
}
struct Changes {
    bool entities = false, blocks = false, chunks = false;
    std::deque<Seen> added, removed;
    std::map<int,std::size_t> pending;
    std::size_t first = 0;
    std::deque<At> placed, erased;
    std::deque<Column> loaded, unloaded, changed;
    std::set<Column> dirty, visible;
    std::map<Column,std::map<std::int64_t,int>> known;
    std::size_t count = 0;
    void touch(Column c) {
        if (chunks && dirty.size() < kPending && dirty.insert(c).second) changed.push_back(c);
    }
    void appear(const Entity& e) {
        if (added.size() >= kPending) return;
        pending[e.id] = first + added.size();
        added.push_back({e.id,e.type});
    }
    void tiles(const World& w, Column c, bool add) {
        if (!blocks) return;
        auto& before = known[c];
        count -= before.size();
        std::map<std::int64_t,int> now;
        if (add) if (const auto* cells = w.blockEntities(c.first,c.second))
            for (const auto& [i, e] : *cells) {
                if (count>=kPending) break;
                const auto key = World::packed(e.pos);
                auto it = before.find(key);
                if (it==before.end() || it->second!=e.type) enqueue(placed,At{e.pos,e.type});
                else before.erase(it);
                now.emplace(key,e.type), ++count;
            }
        for (auto [key,type] : before) enqueue(erased,At{World::unpacked(key),type});
        if (now.empty()) known.erase(c);
        else before = std::move(now);
    }
};
namespace {
template<class F> void watching(F f) {
    for (auto* r = runningHead; r; r = r->next)
        if (active(*r) && r->script->changes) f(*r->script->changes, r->view()->at.ui);
}
void entityChange(const Entities& source, const Entity& e, bool add) {
    watching([&](Changes& c, const ScreenHost& ui) {
        const auto& g = ui.game;
        if (!c.entities || &g.entities != &source || e.id == g.playerId) return;
        if (add) return c.appear(e);
        Seen value{e.id,e.type,e.pos,{},true};
        try { value.name = displayName(ui,e,true); } catch (const std::exception&) {}
        if (value.name.size() > 512) value.name.clear();
        if (auto it = c.pending.find(e.id); it != c.pending.end()) {
            // 한 틱 안에 생겼다 사라져도 추가 목록은 같은 모양이다.
            auto& added = c.added[it->second-c.first];
            added = value;
            added.shortLife = true, added.yaw = e.yaw(1), added.pitch = e.pitch(1);
            static const int bits = entityField("Entity.DATA_SHARED_FLAGS_ID"), hp = entityField("LivingEntity.DATA_HEALTH_ID");
            if (auto f = e.get<int>(bits)) added.flags = *f;
            const auto& fields = entityType(e.type).fields;
            if (unsigned(hp)<fields.size() && fields[hp].name=="LivingEntity.DATA_HEALTH_ID") {
                if (auto health=e.get<float>(hp)) added.health = *health;
                if (auto m=e.attributes.find("minecraft:max_health"); m!=e.attributes.end()) added.maximum = m->second;
            }
            c.pending.erase(it);
        }
        enqueue(c.removed,std::move(value));
    });
}
void chunkChange(const World& w, ChunkEvent event, int x, int z) {
    watching([&](Changes& c, const ScreenHost& ui) {
        if (&ui.game.world != &w) return;
        const Column at{x,z};
        if (event == ChunkEvent::Unload) {
            if (!c.visible.erase(at)) return;
            if (c.chunks) enqueue(c.unloaded,at);
        } else if (c.visible.insert(at).second) {
            if (c.chunks) enqueue(c.loaded,at);
        } else c.touch(at);
        c.tiles(w,at,event != ChunkEvent::Unload);
    });
}
void blockChange(const World& w, const BlockPos& pos, int old, int now) {
    watching([&](Changes& c, const ScreenHost& ui) {
        if (&ui.game.world != &w) return;
        c.touch({pos.x>>4,pos.z>>4});
        if (c.blocks && old != now) {
            const Column at{pos.x>>4,pos.z>>4};
            auto& entries = c.known[at];
            auto key = World::packed(pos);
            if (auto it = entries.find(key); it!=entries.end()) {
                enqueue(c.erased,At{pos,it->second});
                entries.erase(it), --c.count;
            }
            if (now>=0 && c.count<kPending) {
                entries.emplace(key,now), ++c.count;
                enqueue(c.placed,At{pos,now});
            }
            if (entries.empty()) c.known.erase(at);
        }
    });
}
void seed(Script& s) {
    bool entities = s.wants(Script::Entities), blocks = s.wants(Script::BlockEntities), chunks = s.wants(Script::Chunks);
    if (!entities && !blocks && !chunks) return;
    if (!s.changes) s.changes = std::make_shared<Changes>();
    auto& c = *s.changes;
    const auto& g = s.owner.view()->at.ui.game;
    if (entities && !std::exchange(c.entities,true))
        g.entities.each([&](const Entity& e) { if (!e.removed && e.id != g.playerId) c.appear(e); });
    const bool initBlocks = blocks && !std::exchange(c.blocks,true), initChunks = chunks && !std::exchange(c.chunks,true);
    if (initBlocks || initChunks) g.world.eachChunk([&](int x,int z) {
        c.visible.emplace(x,z);
        if (initChunks) enqueue(c.loaded,Column{x,z});
        if (initBlocks) c.tiles(g.world,{x,z},true);
    });
}
}
void batches(Script& s) {
    auto keep = s.changes;
    if (!keep) return;
    auto& c = *keep;
    if (!c.added.empty() || !c.removed.empty()) {
        s.fire(Script::Entities,[&](lua_State* l) {
            Here here(l);
            auto push = [&](const Seen& v) {
                if (!v.gone) if (auto* e = here.game.entities.find(v.number)) return pushEntity(l,here,*e,false);
                const auto& id = entityType(v.type).name;
                lua_createtable(l,0,6);
                field(l,"id",id), field(l,"number",v.number), field(l,"name",v.name.empty()?id:v.name);
                for (int i=0;i<3;i++) lua_pushnumber(l,v.pos[i]),lua_setfield(l,-2,i==0?"x":i==1?"y":"z");
                if (v.shortLife) {
                    lua_pushnumber(l,v.yaw),lua_setfield(l,-2,"yaw");
                    lua_pushnumber(l,v.pitch),lua_setfield(l,-2,"pitch");
                    lua_pushboolean(l,v.flags & 2),lua_setfield(l,-2,"sneaking");
                    lua_pushboolean(l,v.flags & 32),lua_setfield(l,-2,"invisible");
                    if (v.health) lua_pushnumber(l,*v.health),lua_setfield(l,-2,"health");
                    if (v.maximum) lua_pushnumber(l,*v.maximum),lua_setfield(l,-2,"max_health");
                }
            };
            listOf(l,c.added,push), listOf(l,c.removed,push);
            return 2;
        });
        for (std::size_t i=0;i<std::min(kBatch,c.added.size());i++) if (!c.added[i].gone) c.pending.erase(c.added[i].number);
        c.first += std::min(kBatch,c.added.size());
        consume(c.added), consume(c.removed);
    }
    if (!c.placed.empty() || !c.erased.empty()) {
        s.fire(Script::BlockEntities,[&](lua_State* l) {
            const auto& reg = Here(l).game.registries;
            auto push = [&](const At& v) {
                lua_createtable(l,0,4), xyz(l,v.pos);
                field(l,"id",reg.name("minecraft:block_entity_type",v.type));
            };
            listOf(l,c.placed,push), listOf(l,c.erased,push);
            return 2;
        });
        consume(c.placed), consume(c.erased);
    }
    if (!c.unloaded.empty() && !c.changed.empty())
        c.changed.erase(std::remove_if(c.changed.begin(),c.changed.end(),[&](Column v) {
            return !c.visible.count(v) && c.dirty.erase(v);
        }),c.changed.end());
    if (!c.loaded.empty() || !c.unloaded.empty() || !c.changed.empty()) {
        s.fire(Script::Chunks,[&](lua_State* l) {
            auto push = [&](Column v) { column(l,v); };
            listOf(l,c.loaded,push), listOf(l,c.unloaded,push), listOf(l,c.changed,push);
            return 3;
        });
        for (std::size_t i=0;i<std::min(kBatch,c.changed.size());i++) c.dirty.erase(c.changed[i]);
        consume(c.loaded), consume(c.unloaded), consume(c.changed);
    }
}

void watchWorld(Script* s) {
    if (!s) {
        Controls::entity = nullptr, Controls::chunk = nullptr, Controls::block = nullptr;
        return;
    }
    seed(*s);
    if (s->wants(Script::Entities)) Controls::entity = entityChange;
    if (s->wants(Script::Chunks) || s->wants(Script::BlockEntities)) Controls::chunk = chunkChange, Controls::block = blockChange;
}

void pushTarget(lua_State* l, const HitResult& hit) {
    const Here at(l);
    if (hit.type == HitResult::Miss) return lua_pushnil(l);
    if (hit.type == HitResult::Block) {
        static const char* const sides[] = {"down","up","north","south","west","east"};
        const auto p = hit.pos;
        lua_createtable(l,0,6);
        field(l,"type",std::string("block")), xyz(l,p);
        field(l,"id",at.game.blocks.type(at.game.world.block(p.x,p.y,p.z)).name);
        if (unsigned(hit.face)<6) field(l,"side",std::string(sides[hit.face]));
        return;
    }
    const auto* e = at.game.entities.find(hit.entity);
    if (!e) return lua_pushnil(l);
    lua_createtable(l,0,5);
    field(l,"type",std::string("entity")), describe(l,at,*e,true), field(l,"number",e->id);
    static const int custom = entityField("Entity.DATA_CUSTOM_NAME");
    const auto* name = e->get<Nbt>(custom);
    lua_pushboolean(l,name && *name), lua_setfield(l,-2,"named");
}

bool pushItem(lua_State* l, const ItemStack& stack, const Language* language) {
    if (stack.empty()) return false;
    lua_createtable(l, 0, 5);
    remember(l, stack);
    field(l, "id", stack.item), field(l, "name", plain(itemName(stack), language)), field(l, "count", stack.count);
    if (const Nbt* most = stack.component("minecraft:max_damage")) {
        const Nbt* damage = stack.component("minecraft:damage");
        field(l, "damage", damage ? damage->i32() : 0), field(l, "max_damage", most->i32());
    }
    return true;
}

std::string plain(const Component& c, const Language* language) { return language ? plainText(c, *language) : std::string(); }

template <lua_CFunction F> int known(lua_State* l) {  // 모르는 것(월드 밖, 빈 칸)은 nil 하나로 준다. tostring(player.name()) 도 되게
    const int n = F(l);
    return n ? n : (lua_pushnil(l), 1);
}
template <lua_CFunction F> constexpr lua_CFunction ask = safe<known<F>>;

void openWorld(lua_State* l) {
    const View* v = script(l).owner.view();
    lua_createtable(l, v ? int(v->at.ui.game.blocks.types.size()) : 0, 0);
    script(l).names = luaL_ref(l, LUA_REGISTRYINDEX);
    library(l, "player", {{"vehicle", ask<vehicle>}, {"using", ask<usingItem>}, {"set_slot", safe<setSlot>}});
    library(l, "player", {{"uuid", ask<uuid>}, {"team", ask<myTeam>}, {"cooldown", ask<cooldown>}, {"flying", ask<able<&Game::flying>>}, {"can_fly", ask<able<&Game::mayFly>>},
                          {"swimming", ask<moving<&PlayerPhysics::swimming>>}, {"gliding", ask<moving<&PlayerPhysics::fallFlying>>}, {"last_death", ask<lastDeath>}});
    library(l, "player", {{"name", ask<name>}, {"pos", ask<pos>}, {"rotation", ask<rotation>}, {"velocity", ask<velocity>}, {"health", ask<health>}, {"food", ask<food>},
                          {"xp", ask<xp>}, {"armor", ask<armor>}, {"air", ask<air>}, {"gamemode", ask<gamemode>}, {"sneaking", ask<moving<&PlayerPhysics::crouching>>}, {"sprinting", ask<moving<&PlayerPhysics::sprinting>>},
                          {"on_ground", ask<grounded>}, {"attack_charge", ask<attack>}, {"selected", ask<selected>}, {"item", ask<item>}, {"effects", ask<effects>}, {"target", ask<target>}});
    library(l, "world", {{"time", ask<worldTime>}, {"weather", ask<weather>}, {"dimension", ask<dimension>}, {"biome", ask<biome>},
                         {"block", ask<block>}, {"state", ask<state>}, {"top", ask<top>}, {"color", ask<color>}, {"light", ask<light>},
                         {"scan", ask<scan>}, {"entities", ask<entities>}, {"entity", ask<entity>}, {"ray", ask<ray>}});
    library(l, "world", {{"data", ask<blockData>}, {"tagged", ask<tagged>}, {"tags", ask<tags>}, {"difficulty", ask<difficulty>}, {"hardcore", ask<hardcore>}, {"border", ask<border>},
                         {"spawn", ask<spawn>}});
    library(l, "server", {{"address", ask<address>}, {"ping", ask<ping>}});
    openServer(l);
}

}  // namespace mc::addons::lua
