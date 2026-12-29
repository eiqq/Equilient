// Lua 에 내주는 것 가운데 게임 세계: player, world, server. 읽기만 한다
// 일부러 없는 것 (서버가 부정행위로 본다): 보고 있지 않은 블록, 다른 엔티티의 자리, 시선 돌리기, 키나 마우스 누르기, 채팅과 명령 보내기
#include "script.h"

#include "../../entity_data.h"
#include "../../hud_feed.h"
#include "../../item_tooltip.h"
#include "../../physics.h"
#include "../../raycast.h"
#include "../../screen.h"

#include <algorithm>
#include <cmath>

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

// ---- player ----
int name(lua_State* l) {
    const Here at(l);
    const auto mine = at.game.players.find(at.game.myUuid);
    return at.me && mine != at.game.players.end() ? text(l, mine->second.profile.string("name")) : 0;
}
int pos(lua_State* l) {
    const Here at(l);
    if (!at.me) return 0;
    for (const double v : at.me->pos) lua_pushnumber(l, v);
    return 3;
}
int rotation(lua_State* l) {
    const Here at(l);
    if (!at.me) return 0;
    const double yaw = std::fmod(std::fmod(double(at.me->yRot) + 180, 360) + 360, 360) - 180;  // -180..180, 남쪽이 0
    return lua_pushnumber(l, yaw), lua_pushnumber(l, at.me->xRot), 2;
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
    static const char* const kModes[] = {"survival", "creative", "adventure", "spectator"};
    const Here at(l);
    return at.me && at.game.gameMode >= 0 && at.game.gameMode < 4 ? (lua_pushstring(l, kModes[at.game.gameMode]), 1) : 0;
}
int sneaking(lua_State* l) {
    const Here at(l);
    return at.me ? (lua_pushboolean(l, at.game.playerPhysics && at.game.playerPhysics->crouching), 1) : 0;
}
int sprinting(lua_State* l) {
    const Here at(l);
    return at.me ? (lua_pushboolean(l, at.game.playerPhysics && at.game.playerPhysics->sprinting), 1) : 0;
}
int grounded(lua_State* l) {
    const Here at(l);
    return at.me ? (lua_pushboolean(l, at.me->onGround), 1) : 0;
}
int selected(lua_State* l) {
    const Here at(l);
    return at.me ? (lua_pushinteger(l, at.view.at.ui.play.inventory.selected() + 1), 1) : 0;
}
const ItemStack* slot(lua_State* l, const Inventory& all) {  // "mainhand" ... 나 1..36 (1..9 단축 칸)
    static const char* const kNames[] = {"mainhand", "offhand", "head", "chest", "legs", "feet", nullptr};
    static const int kSlots[] = {-1, 40, 39, 38, 37, 36};
    if (lua_type(l, 1) == LUA_TNUMBER) return &all.item(whole(l, 1, 1, 36) - 1);
    const int which = luaL_checkoption(l, 1, nullptr, kNames);
    return which ? &all.item(kSlots[which]) : &all.hand();
}
int item(lua_State* l) {
    const Here at(l);
    const ItemStack* stack = slot(l, at.view.at.ui.play.inventory);
    if (!at.me || stack->empty()) return 0;
    lua_createtable(l, 0, 5);
    field(l, "id", stack->item), field(l, "name", plain(itemName(*stack), at.view.at.ui.language)), field(l, "count", stack->count);
    if (const Nbt* most = stack->component("minecraft:max_damage")) {
        const Nbt* damage = stack->component("minecraft:damage");
        field(l, "damage", damage ? damage->i32() : 0), field(l, "maxDamage", most->i32());
    }
    return 1;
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
int target(lua_State* l) {  // 조준점이 가리키는 것, 손이 닿는 거리 안에서. 본체가 이미 고른 그것만 알려 준다
    const Here at(l);
    const HitResult* hit = at.me && at.view.at.feed ? at.view.at.feed->hit : nullptr;
    if (!hit || hit->type == HitResult::Miss) return 0;
    lua_createtable(l, 0, 5);
    if (hit->type == HitResult::Block) {
        field(l, "type", std::string("block")), field(l, "id", at.game.blocks.type(at.game.world.block(hit->pos.x, hit->pos.y, hit->pos.z)).name);
        field(l, "x", hit->pos.x), field(l, "y", hit->pos.y), field(l, "z", hit->pos.z);
        return 1;
    }
    const Entity* e = at.game.entities.find(hit->entity);
    if (!e) return lua_pop(l, 1), 0;
    const std::string& id = entityType(e->type).name;
    const auto player = at.game.players.find(e->uuid);
    const Language* language = at.view.at.ui.language;
    std::string key = "entity." + id, shown = id;
    std::replace(key.begin(), key.end(), ':', '.');
    if (player != at.game.players.end()) shown = player->second.profile.string("name");
    else if (const auto word = language ? language->entries.find(key) : decltype(language->entries.end())(); language && word != language->entries.end()) shown = word->second;
    return field(l, "type", std::string("entity")), field(l, "id", id), field(l, "name", shown), 1;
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
int biome(lua_State* l) {
    const Here at(l);
    if (!at.me) return 0;
    const auto& d = at.game.world.dimension();
    const int x = int(std::floor(at.me->pos[0])), y = int(std::floor(at.me->pos[1])), z = int(std::floor(at.me->pos[2]));
    const std::string found = y >= d.minY && y < d.minY + d.height ? at.game.registries.name("minecraft:worldgen/biome", at.game.world.biome(x, y, z)) : std::string();
    return found.empty() ? 0 : text(l, found);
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
int players(lua_State* l) {  // 접속자 목록(Tab)에 보이는 그대로
    const Here at(l);
    if (!at.me) return 0;
    lua_newtable(l);
    lua_Integer n = 0;
    for (const auto& [id, p] : at.game.players) {
        if (!p.listed) continue;
        lua_createtable(l, 0, 2);
        field(l, "name", p.profile.string("name")), field(l, "ping", p.latency);
        lua_rawseti(l, -2, ++n);
    }
    return 1;
}

}  // namespace

std::string plain(const Component& c, const Language* language) {
    std::string out;
    if (!language) return out;
    for (const TextPart& part : flatten(c, *language)) {
        for (std::size_t i = 0; i < part.text.size(); i++) {  // UTF-16 을 UTF-8 로
            char32_t code = part.text[i];
            if (code >= 0xd800 && code < 0xdc00 && i + 1 < part.text.size()) code = 0x10000 + ((code - 0xd800) << 10) + (part.text[++i] - 0xdc00);
            if (code < 0x80) out += char(code);
            else if (code < 0x800) out += char(0xc0 | code >> 6), out += char(0x80 | (code & 63));
            else if (code < 0x10000) out += char(0xe0 | code >> 12), out += char(0x80 | (code >> 6 & 63)), out += char(0x80 | (code & 63));
            else out += char(0xf0 | code >> 18), out += char(0x80 | (code >> 12 & 63)), out += char(0x80 | (code >> 6 & 63)), out += char(0x80 | (code & 63));
        }
    }
    return out;
}

template <lua_CFunction F> int known(lua_State* l) {  // 모르는 것(월드 밖, 빈 칸)은 nil 하나로 준다. tostring(player.name()) 도 되게
    const int n = F(l);
    return n ? n : (lua_pushnil(l), 1);
}
template <lua_CFunction F> constexpr lua_CFunction ask = safe<known<F>>;

void openWorld(lua_State* l) {
    library(l, "player", {{"name", ask<name>}, {"pos", ask<pos>}, {"rotation", ask<rotation>}, {"velocity", ask<velocity>}, {"health", ask<health>}, {"food", ask<food>},
                          {"xp", ask<xp>}, {"armor", ask<armor>}, {"air", ask<air>}, {"gamemode", ask<gamemode>}, {"sneaking", ask<sneaking>}, {"sprinting", ask<sprinting>},
                          {"grounded", ask<grounded>}, {"selected", ask<selected>}, {"item", ask<item>}, {"effects", ask<effects>}, {"target", ask<target>}});
    library(l, "world", {{"time", ask<worldTime>}, {"weather", ask<weather>}, {"dimension", ask<dimension>}, {"biome", ask<biome>}});
    library(l, "server", {{"address", ask<address>}, {"ping", ask<ping>}, {"players", ask<players>}});
}

}  // namespace mc::addons::lua
