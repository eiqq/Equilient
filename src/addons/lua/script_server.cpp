// Lua 의 server 가운데 서버가 화면에 보이는 것: 점수판, 팀, 보스 막대, 접속자 목록 (docs/ADDONS.md 의 What the server shows). 읽기만 한다
#include "script.h"

#include "../../hud_feed.h"
#include "../../screen.h"

#include <climits>

namespace mc::addons::lua {
namespace {

constexpr std::size_t kSidebar = 15, kRows = 4096;  // 옆 점수판에 보이는 줄 · 나머지 목록에서 한 번에 내주는 수

struct Here {  // 월드 밖이면 거짓
    const View* view;
    explicit Here(lua_State* l) : view(script(l).owner.joined ? script(l).owner.view() : nullptr) { script(l).check(l); }
    explicit operator bool() const { return view != nullptr; }
    const Game& game() const { return view->at.ui.game; }
    const Language* words() const { return view->at.ui.language; }
    const HudInput* hud() const { return view->at.feed ? &view->at.feed->seen() : nullptr; }
};
void field(lua_State* l, const char* key, const std::string& value) { lua_pushlstring(l, value.data(), value.size()), lua_setfield(l, -2, key); }
void field(lua_State* l, const char* key, lua_Integer value) { lua_pushinteger(l, value), lua_setfield(l, -2, key); }
std::u16string folded(const std::string& name) {  // 이름의 차례는 대소문자를 가리지 않는다. 본체의 화면(hud_players.cpp)과 같이 영문자만 본다
    auto out = utf16(name);
    for (auto& c : out) if (c >= u'A' && c <= u'Z') c = char16_t(c + 32);
    return out;
}

int reducedDebug(lua_State* l) {  // 서버가 F3 의 좌표를 감추게 했나 (reducedDebugInfo)
    const Here here(l);
    return lua_pushboolean(l, here && here.game().reducedDebug), 1;
}
int scoreboard(lua_State* l) {
    enum { List, Sidebar, BelowName };
    static const char* const places[] = {"list", "sidebar", "below_name", nullptr};  // DisplaySlot 의 차례와 이름
    const int place = luaL_checkoption(l, 1, "sidebar", places);
    const Here at(l);
    if (!at) return lua_pushnil(l), 1;
    const Scoreboard& board = at.game().scoreboard;
    const std::string* id = &board.slots[std::size_t(place)];
    if (const auto* me = at.game().myInfo(); place == Sidebar && me) {
        const auto* mine = board.teamOf(me->profile.string("name"));  // 내 팀의 색에 따로 건 것이 먼저다 (Hud.extractScoreboardSidebar)
        if (mine && mine->color && !board.slots[std::size_t(3 + *mine->color)].empty()) id = &board.slots[std::size_t(3 + *mine->color)];
    }
    const auto objective = board.objectives.find(*id);
    if (objective == board.objectives.end()) return lua_pushnil(l), 1;

    struct Line { std::u16string order; const std::pair<const std::string, Scoreboard::Score>* of; };
    std::vector<Line> lines;
    if (const auto all = board.scores.find(*id); all != board.scores.end())
        for (const auto& one : all->second) if (one.first.empty() || one.first.front() != '#') lines.push_back({folded(one.first), &one});  // # 으로 시작하면 감춘 것
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) {
        const int x = a.of->second.value, y = b.of->second.value;
        return x != y ? x > y : a.order < b.order;
    });
    lines.resize(std::min(lines.size(), place == Sidebar ? kSidebar : kRows));

    lua_createtable(l, 0, 4);
    field(l, "name", *id), textField(l, "title", "title_parts", readText(objective->second.displayName), at.words());
    lua_createtable(l, int(lines.size()), 0);
    for (std::size_t i = 0; i < lines.size(); i++) {
        if (!(i & 15)) script(l).check(l);
        const auto& [owner, score] = *lines[i].of;
        lua_createtable(l, 0, 6);
        field(l, "owner", owner), field(l, "score", lua_Integer(score.value));
        textField(l, "text", "parts", Scoreboard::decorate(board.teamOf(owner), score.display ? readText(score.display) : Component::literal(owner)), at.words());
        auto value = score.formatted(objective->second);
        if (!value) {
            value = Component::literal(std::to_string(score.value));
            if (place != BelowName) value->style.color = Scoreboard::rgb(place == Sidebar ? 12 : 14);  // 빨강과 노랑 (StyledFormat.SIDEBAR_DEFAULT, PLAYER_LIST_DEFAULT)
        }
        textField(l, "value", "value_parts", *value, at.words());
        lua_rawseti(l, -2, lua_Integer(i + 1));
    }
    return lua_setfield(l, -2, "lines"), 1;
}

int team(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING);
    const std::string name = str(l, 1);
    const Here at(l);
    if (!at || !at.game().scoreboard.teams.count(name)) return lua_pushnil(l), 1;
    const Scoreboard::Team& team = at.game().scoreboard.teams.at(name);
    lua_createtable(l, 0, 9);
    field(l, "name", name), textField(l, "text", "parts", readText(team.displayName), at.words());
    textField(l, "prefix", "prefix_parts", readText(team.prefix), at.words()), textField(l, "suffix", "suffix_parts", readText(team.suffix), at.words());
    if (team.color) field(l, "color", lua_Integer(Scoreboard::rgb(*team.color)));
    lua_createtable(l, int(std::min(team.members.size(), kRows)), 0);
    std::size_t n = 0;
    for (const std::string& member : team.members) {
        if (n == kRows) break;
        lua_pushlstring(l, member.data(), member.size()), lua_rawseti(l, -2, lua_Integer(++n));
    }
    return lua_setfield(l, -2, "members"), 1;
}

int bossbars(lua_State* l) {
    const Here at(l);
    if (!at || !at.hud()) return lua_pushnil(l), 1;
    const auto& all = at.hud()->bosses;
    lua_createtable(l, int(std::min(all.size(), kRows)), 0);
    for (std::size_t i = 0; i < std::min(all.size(), kRows); i++) {
        if (!(i & 15)) script(l).check(l);
        lua_createtable(l, 0, 5);
        textField(l, "text", "parts", all[i].name, at.words());
        lua_pushnumber(l, all[i].progress), lua_setfield(l, -2, "progress");
        field(l, "color", all[i].color), field(l, "notches", lua_Integer(all[i].notches));
        lua_rawseti(l, -2, lua_Integer(i + 1));
    }
    return 1;
}

int players(lua_State* l) {  // 접속자 목록(Tab)에 보이는 것을 보이는 차례로 (PlayerTabOverlay). 보이는 글은 달라고 할 때만: 수백 명이면 이것이 거의 다다
    bool styled = false;
    if (!lua_isnoneornil(l, 1)) {
        luaL_checktype(l, 1, LUA_TTABLE);
        if (option(l, 1, "text")) styled = lua_toboolean(l, -1), lua_pop(l, 1);
    }
    const Here at(l);
    if (!at) return lua_pushnil(l), 1;
    const Scoreboard& board = at.game().scoreboard;
    struct Row { const std::pair<const Uuid, packet::PlayerInfo>* of; std::string name; const std::string* team; std::u16string group, order; };
    std::vector<Row> rows;
    for (const auto& one : at.game().players) if (one.second.listed) {
        Row row{&one, one.second.profile.string("name"), nullptr, {}, {}};
        row.team = board.teamName(row.name), row.order = folded(row.name);
        if (row.team) row.group = utf16(*row.team);
        rows.push_back(std::move(row));
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        const auto &x = a.of->second, &y = b.of->second;
        if (x.listOrder != y.listOrder) return x.listOrder > y.listOrder;
        if ((x.gameMode == 3) != (y.gameMode == 3)) return y.gameMode == 3;
        return a.group != b.group ? a.group < b.group : a.order < b.order;
    });
    rows.resize(std::min(rows.size(), kRows));
    const auto scores = board.scores.find(board.slots[0]);
    lua_createtable(l, int(rows.size()), 0);
    for (std::size_t i = 0; i < rows.size(); i++) {
        if (!(i & 15)) script(l).check(l);
        const Row& row = rows[i];
        const packet::PlayerInfo& p = row.of->second;
        lua_createtable(l, 0, 8);
        field(l, "name", row.name), field(l, "uuid", uuidText(row.of->first)), field(l, "ping", lua_Integer(p.latency));
        if (unsigned(p.gameMode) < std::size(kGameModes)) field(l, "gamemode", std::string(kGameModes[p.gameMode]));
        if (row.team) field(l, "team", *row.team);
        if (scores != board.scores.end())
            if (const auto score = scores->second.find(row.name); score != scores->second.end()) field(l, "score", lua_Integer(score->second.value));
        if (styled) {
            Component shown = p.displayName ? readText(p.displayName) : Scoreboard::decorate(board.teamOf(row.name), Component::literal(row.name));
            if (p.gameMode == 3) shown.style.italic = true;
            textField(l, "text", "parts", shown, at.words());
        }
        lua_rawseti(l, -2, lua_Integer(i + 1));
    }
    return 1;
}
int tabList(lua_State* l) {
    const Here at(l);
    if (!at || !at.hud()) return lua_pushnil(l), 1;
    lua_createtable(l, 0, 4);
    if (const auto& text = at.hud()->header) textField(l, "header", "header_parts", *text, at.words());
    if (const auto& text = at.hud()->footer) textField(l, "footer", "footer_parts", *text, at.words());
    return 1;
}

int distance(lua_State* l, int chunks) { return chunks > 0 && chunks < INT_MAX ? lua_pushinteger(l, chunks) : lua_pushnil(l), 1; }
int viewDistance(lua_State* l) {
    const Here at(l);
    return distance(l, at ? at.game().world.effectiveDistance(INT_MAX) : 0);
}
int simulationDistance(lua_State* l) {
    const Here at(l);
    return distance(l, at ? at.game().simulationDistance : 0);
}

}  // namespace

void openServer(lua_State* l) {
    library(l, "server", {{"scoreboard", safe<scoreboard>}, {"team", safe<team>}, {"bossbars", safe<bossbars>}, {"players", safe<players>}, {"tab_list", safe<tabList>},
                          {"view_distance", safe<viewDistance>}, {"simulation_distance", safe<simulationDistance>}, {"reduced_debug", safe<reducedDebug>}});
}

}  // namespace mc::addons::lua
