// 글로 적은 블록("minecraft:oak_stairs[facing=east]")과 Lua 의 world.tint (docs/ADDONS.md 의 Colours of blocks). 색은 ViewTweaks::dyes 로 본체에 간다
#include "script.h"

#include "../../screen.h"

namespace mc::addons::lua {
namespace {

// 적은 속성이 모두 맞는 상태들. 그런 블록이나 상태가 없으면 어느 인자인지 말하는 오류
std::vector<int> statesAt(lua_State* l, int index, bool one) {
    const View* v = script(l).owner.view();
    if (!v) throw std::runtime_error("not available now");
    luaL_checktype(l, index, LUA_TSTRING);
    std::string text = str(l, index, 512);
    text.erase(std::remove(text.begin(), text.end(), ' '), text.end());
    const auto open = text.find('[');
    const std::string id = fullId(text.substr(0, open));
    const Blocks& blocks = v->at.ui.game.blocks;
    const auto type = std::find_if(blocks.types.begin(), blocks.types.end(), [&](const BlockType& t) { return t.name == id; });
    if (type == blocks.types.end()) luaL_argerror(l, index, lua_pushfstring(l, "there is no block '%s'", id.c_str()));
    std::vector<std::string_view> wanted;
    if (open != text.npos) {
        if (text.back() != ']') luaL_argerror(l, index, "a ] is missing");
        for (std::string_view rest = std::string_view(text).substr(open + 1, text.size() - open - 2); !rest.empty();) {
            const auto end = std::min(rest.find(','), rest.size());
            if (end) wanted.push_back(rest.substr(0, end));
            rest.remove_prefix(std::min(end + 1, rest.size()));
        }
    }
    const auto has = [](std::string_view all, std::string_view pair) {
        for (;;) {
            const auto end = std::min(all.find(','), all.size());
            if (all.substr(0, end) == pair) return true;
            if (end == all.size()) return false;
            all.remove_prefix(end + 1);
        }
    };
    const auto& play = v->at.ui.play;
    const std::string_view usual = play.blockProperties(type->defaultState);
    std::vector<int> found;
    for (int state = type->firstState; state < type->firstState + type->states; state++) {
        const std::string_view props = play.blockProperties(state);
        if (!std::all_of(wanted.begin(), wanted.end(), [&](std::string_view w) { return has(props, w); })) continue;
        bool plain = true;  // 적지 않은 속성은 모두 처음 값이다
        if (one) for (std::string_view rest = props; plain && !rest.empty();) {
            const auto end = std::min(rest.find(','), rest.size());
            const std::string_view pair = rest.substr(0, end), key = pair.substr(0, pair.find('='));
            plain = has(usual, pair) || std::any_of(wanted.begin(), wanted.end(), [&](std::string_view w) { return w.substr(0, w.find('=')) == key; });
            rest.remove_prefix(std::min(end + 1, rest.size()));
        }
        if (plain) found.push_back(state);
    }
    if (found.empty()) luaL_argerror(l, index, lua_pushfstring(l, "'%s' has no such state", id.c_str()));
    return found;
}

int tintBlock(lua_State* l) {
    static std::uint64_t order = 0;
    luaL_checkany(l, 2);
    const auto states = statesAt(l, 1, false);
    const std::uint32_t color = lua_isnil(l, 2) ? 0 : tint(l, 2) | 0xff000000u;
    auto& r = script(l).owner;
    auto& c = r.changes.camera;
    const auto same = [&](int state) {  // 이미 이 색이고, 그 뒤에 칠한 애드온이 없다
        const auto it = c.tints.find(state);
        if (it == c.tints.end() || it->second.color != color) return it == c.tints.end() && !color;
        for (const auto* o = runningHead; o; o = o->next)
            if (const auto other = o->changes.camera.tints.find(state); o->joined && other != o->changes.camera.tints.end() && other->second.order > it->second.order) return false;
        return true;
    };
    if (!r.joined || std::all_of(states.begin(), states.end(), same)) return 0;  // 틱마다 같은 색을 다시 부르는 애드온이 있어도 할 일이 없다
    c.tinted = ++order;
    for (const int state : states) if (color) c.tints[state] = {color, order}; else c.tints.erase(state);
    Controls::lens = lens;  // 다음 프레임에 모은다. 물릴 것도 없으면 스스로 물러난다
    return 0;
}

}  // namespace

int blockState(lua_State* l, int index) {
    luaL_checktype(l, index, LUA_TSTRING);
    lua_rawgeti(l, LUA_REGISTRYINDEX, script(l).states);
    lua_pushvalue(l, index);
    if (lua_rawget(l, -2) == LUA_TNUMBER) {
        const int known = int(lua_tointeger(l, -1));
        return lua_pop(l, 2), known;
    }
    lua_pop(l, 1);
    const int state = statesAt(l, index, true).front();
    return lua_pushvalue(l, index), lua_pushinteger(l, state), lua_rawset(l, -3), lua_pop(l, 1), state;
}

std::shared_ptr<const Dyes> dyes() {
    static std::shared_ptr<const Dyes> made;
    static std::pair<int, std::uint64_t> from;
    std::pair<int, std::uint64_t> now{};  // 바꿀 때마다 번호가 커지므로, 수와 합이 같으면 그대로다
    const View* view = nullptr;
    for (const auto* r = runningHead; r; r = r->next)
        if (const auto& c = r->changes.camera; r->joined && !c.tints.empty() && r->view()) now.first++, now.second += c.tinted, view = r->view();
    if (!view) return nullptr;
    if (made && now == from) return made;
    from = now;
    const Blocks& blocks = view->at.ui.game.blocks;
    auto next = std::make_shared<Dyes>(std::size_t(blocks.size()));
    std::vector<std::uint64_t> last(next->size());
    for (const auto* r = runningHead; r; r = r->next) if (r->joined)
        for (const auto& [state, one] : r->changes.camera.tints) {
            if (one.order <= last[std::size_t(state)]) continue;
            last[std::size_t(state)] = one.order;
            const BlockFacts& f = blocks[state];
            bool own = false;  // 게임이 물들이는 칸이 있다
            for (std::size_t i = 0; i < blocks.tints(f.tint).size(); i++) own |= blocks.tinted(f, int(i));
            (*next)[std::size_t(state)] = {one.color, !own};
        }
    if (!made || *made != *next) made = std::move(next);  // 두 애드온이 틱마다 번갈아 칠해도 결과가 같으면 다시 만들 것이 없다
    return made;
}

void openBlocks(lua_State* l) {
    lua_newtable(l), script(l).states = luaL_ref(l, LUA_REGISTRYINDEX);
    library(l, "world", {{"tint", safe<tintBlock>}});
}

}  // namespace mc::addons::lua
