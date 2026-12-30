// Lua 의 entity: 엔티티를 어떻게 그릴지 (docs/ADDONS.md 의 How entities look). 여기서는 규칙을 모아 두기만 한다. 그리는 쪽(EntityScene::submit)이 엔티티마다 물어 간다
#include "script.h"

#include "../../entities.h"
#include "../../screen.h"

#include <climits>
#include <unordered_map>

namespace mc::addons::lua {
namespace {

using Look = EntityLook;
using Target = std::variant<int, std::string>;

std::string lower(std::string s) {  // 플레이어의 이름은 대소문자만 다른 것이 없다
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
    return s;
}

// ---- 합치기 ----
void under(Look& to, const Look& wide) {  // 같은 애드온의 더 넓은 규칙: 정하지 않은 칸만 채운다
    const unsigned fresh = wide.known & ~to.known;
    const auto take = [&](Look::Field f) { return fresh >> f & 1; };
    to.on |= wide.on & fresh;
    if (take(Look::NoName)) to.name = wide.name;
    if (take(Look::Outline)) to.outline = wide.outline;
    if (take(Look::NameScale)) to.nameScale = wide.nameScale;
    if (take(Look::Scale)) to.scale = wide.scale;
    if (take(Look::Color)) to.color = wide.color;
    if (take(Look::Opacity)) to.opacity = wide.opacity;
    to.known |= wide.known;
}
void beside(Look& to, const Look& next) {  // 다음 애드온의 것
    to.on |= next.on;
    if (next.knows(Look::NoName)) to.name = next.name;  // name=true 는 앞의 애드온이 적은 것도 게임의 이름으로 되돌린다
    if (next.knows(Look::Outline)) to.outline = next.outline;
    to.nameScale *= next.nameScale, to.scale *= next.scale;
    to.color = multiply(to.color, next.color), to.opacity *= next.opacity;
    to.known |= next.known;
}
Look combined(const Game& game, const Entity& e) {
    const bool self = e.id == game.playerId;  // 나는 world.entities() 에 없다. 이름을 적은 것만 따른다
    const auto player = game.players.find(e.uuid);
    const std::string name = player == game.players.end() ? "" : lower(player->second.profile.string("name"));
    Look out;
    for (const Running* r = runningHead; r; r = r->next) {
        if (!active(*r) || r->looks.empty()) continue;
        Look one;
        const auto add = [&](const Target& key) { if (const auto i = r->looks.find(key); i != r->looks.end() && (key.index() || i->second.uuid == e.uuid)) under(one, i->second.look); };  // 좁은 것부터
        if (!self) add(e.id);
        if (!name.empty()) add(name);
        if (!self) add(entityType(e.type).name), add("*");
        beside(out, one);
    }
    for (float* size : {&out.nameScale, &out.scale}) *size = std::clamp(*size, .1f, 16.f);  // 다 곱한 다음에. 중간에 자르면 애드온의 차례에 따라 달라진다
    return out;
}

// 엔티티마다 합쳐 둔 것. 아래 가운데 하나라도 바뀌면 다시 합치고, 합친 것이 앞의 것과 같으면 stamp 도 그대로라 이름표와 갑옷을 다시 만들지 않는다
struct Known { Uuid uuid{}; int type = -1, players = -1; unsigned epoch = 0; Look look; };
std::unordered_map<int, Known> known;
unsigned epoch = 1;  // 번호가 아닌 것에 건 규칙이 바뀔 때마다

const Look& lookOf(const Game& game, const Entity& e) {
    static std::uint64_t made = 0;
    if (known.size() > 2 * game.entities.size() + 256) known.clear();
    Known& k = known[e.id];
    if (k.epoch == epoch && k.players == game.playersRevision && k.type == e.type && k.uuid == e.uuid) return k.look;
    Look next = combined(game, e);
    const auto facts = [](const Look& l) { return std::tie(l.known, l.on, l.outline, l.color, l.nameScale, l.scale, l.opacity, l.name); };
    next.stamp = !next.known ? 0 : facts(next) == facts(k.look) ? k.look.stamp : ++made;
    k = {e.uuid, e.type, game.playersRevision, epoch, std::move(next)};
    return k.look;
}
void changed(const Target& key) {
    if (key.index()) ++epoch;
    else if (const auto i = known.find(std::get<int>(key)); i != known.end()) i->second.epoch = 0;
    lookHooks();
}

bool same(const Look& a, const Look& b, const Language* language) {
    if (a.known != b.known || a.on != b.on || a.outline != b.outline || a.color != b.color || a.nameScale != b.nameScale || a.scale != b.scale || a.opacity != b.opacity || !a.name != !b.name) return false;
    static const Language none;
    const auto parts = [&](const Look& look) { return look.name ? flatten(*look.name, language ? *language : none) : std::vector<TextPart>(); };
    const auto x = parts(a), y = parts(b);
    return std::equal(x.begin(), x.end(), y.begin(), y.end(), [](const TextPart& p, const TextPart& q) { return p.text == q.text && p.style == q.style; });
}

// ---- entity.look 의 둘째 인자 ----
constexpr struct Word { const char* name; Look::Field field; bool on; } kWords[] = {  // on: 게임과 달라지는 쪽
    {"hidden", Look::Hidden, true}, {"name_always", Look::NameAlways, true}, {"name_through", Look::NameThrough, true}, {"cape", Look::NoCape, false}, {"elytra", Look::NoElytra, false},
    {"armor", Look::NoArmor, false}, {"held_items", Look::NoItems, false}, {"arrows", Look::NoArrows, false}, {"shadow", Look::NoShadow, false}, {"fire", Look::NoFire, false}};

Look read(lua_State* l) {
    Look out;
    const char* name = "";
    const auto wrong = [&](const char* expected) { luaL_argerror(l, 2, lua_pushfstring(l, "%s: %s expected", name, expected)); };
    const auto number = [&](double least, double most, const char* expected) {
        const double v = lua_type(l, -1) == LUA_TNUMBER ? lua_tonumber(l, -1) : least - 1;
        if (!(v >= least && v <= most)) wrong(expected);
        return v;
    };
    const auto know = [&](Look::Field f, bool on = false) { out.known |= 1u << f, out.on |= unsigned(on) << f; };
    for (lua_pushnil(l); lua_next(l, 2); lua_pop(l, 1)) {
        if (lua_type(l, -2) != LUA_TSTRING) luaL_argerror(l, 2, "named fields expected");
        name = lua_tostring(l, -2);
        const std::string_view key = name;
        const int kind = lua_type(l, -1);
        const bool flag = kind == LUA_TBOOLEAN, yes = flag && lua_toboolean(l, -1);
        if (const auto* w = std::find_if(std::begin(kWords), std::end(kWords), [&](const Word& one) { return key == one.name; }); w != std::end(kWords)) {
            if (!flag) wrong("true or false");
            know(w->field, yes == w->on);
        } else if (key == "outline") {
            out.outline = flag ? yes ? Look::kTeam : 0 : 0xff000000 | std::uint32_t(number(0, 0xffffffff, "a color, true or false")), know(Look::Outline);
        } else if (key == "name") {
            if (!flag && kind != LUA_TSTRING && kind != LUA_TTABLE) wrong("text, true or false");
            if (!flag) out.name = std::make_shared<const Component>(styled(l, -1, kName));
            know(Look::NoName, flag && !yes);
        } else if (key == "name_scale") out.nameScale = float(number(.1, 16, "a number from 0.1 to 16")), know(Look::NameScale);
        else if (key == "scale") out.scale = float(number(.1, 16, "a number from 0.1 to 16")), know(Look::Scale);
        else if (key == "color") out.color = 0xff000000 | std::uint32_t(number(0, 0xffffffff, "a color")), know(Look::Color);
        else if (key == "opacity") out.opacity = float(number(0, 1, "a number from 0 to 1")), know(Look::Opacity);
        else luaL_argerror(l, 2, lua_pushfstring(l, "unknown field '%s'", name));
    }
    return out;
}

int look(lua_State* l) {
    Script& s = script(l);
    Running& r = s.owner;
    const bool number = lua_type(l, 1) == LUA_TNUMBER;
    if (!number && lua_type(l, 1) != LUA_TSTRING) return luaL_argerror(l, 1, "an entity number, a type, a player name or \"*\" expected");
    const std::string who = number ? "" : str(l, 1, 256);
    if (!number && who.empty()) return luaL_argerror(l, 1, "empty text");
    const bool type = who.find(':') != who.npos;
    const Target key = number ? Target(integer(l, 1, INT_MIN, INT_MAX)) : Target(type ? who : lower(who));
    luaL_checkany(l, 2);
    Running::Styled next;
    if (!lua_isnil(l, 2)) {
        luaL_checktype(l, 2, LUA_TTABLE);
        const View* v = r.joined && r.script.get() == &s ? r.view() : nullptr;  // main.lua 를 읽는 동안은 월드 안에서 다시 읽을 때도 아니다. 늘 같게 해야 처음 켤 때만 틀리는 일이 없다
        if (!v) return luaL_error(l, "entity.look works in a world. Call it from an event such as \"join\"");
        const Game& game = v->at.ui.game;
        if (type && game.registries.id("minecraft:entity_type", who) < 0) return luaL_argerror(l, 1, "unknown entity type");
        next.look = read(l);
        const Entity* e = number ? game.entities.find(std::get<int>(key)) : nullptr;
        if (number && (!e || e->removed || e->id == game.playerId)) return lua_pushboolean(l, false), 1;
        if (e) next.uuid = e->uuid;
        const auto old = r.looks.find(key);
        if (old != r.looks.end() && old->second.uuid == next.uuid && same(old->second.look, next.look, v->at.ui.language)) return lua_pushboolean(l, true), 1;  // 틱마다 같은 것을 다시 걸어도 합친 것과 그린 것은 그대로다
        if (next.look.known && old == r.looks.end() && r.looks.size() >= kLooks) return luaL_error(l, "entity.look: at most %d targets", int(kLooks));
    }
    if (next.look.known) r.looks[key] = std::move(next), changed(key);
    else if (r.looks.erase(key)) changed(key);
    return lua_pushboolean(l, true), 1;
}

}  // namespace

void lookHooks() {  // 다른 일로도 자주 불린다. 규칙이 있는 애드온이 그대로면 합쳐 둔 것도 그대로 쓴다
    static std::vector<const Running*> before;
    std::vector<const Running*> now;
    for (const Running* r = runningHead; r; r = r->next) if (active(*r) && !r->looks.empty()) now.push_back(r);
    if (now != before) before = std::move(now), ++epoch;
    Controls::look = before.empty() ? nullptr : lookOf;
}

void Running::dropLooks() {
    for (auto i = looks.begin(); view() && i != looks.end() && !i->first.index();) {  // 번호가 글보다 앞에 모여 있다
        const Entity* e = view()->at.ui.game.entities.find(std::get<int>(i->first));
        if (e && e->uuid == i->second.uuid) { ++i; continue; }
        const Target gone = i->first;
        i = looks.erase(i), changed(gone);
    }
}

void openEntity(lua_State* l) { library(l, "entity", {{"look", safe<look>}}); }

}  // namespace mc::addons::lua
