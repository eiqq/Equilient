#include "script.h"
#include "../../screen.h"

#include <cstring>

namespace mc::addons::lua {

bool validId(const std::string& id) {
    return !id.empty() && id.size() <= 32 && id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == id.npos;
}
Script* peer(const std::string& id) {
    for (auto* r = runningHead; r; r = r->next)
        if (id == r->package.addon.id) return r->script.get();
    return nullptr;
}

int module(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING);
    auto path = str(l, 1, 256);
    const auto split = path.find(':');
    auto id = split == path.npos ? std::string(lua_tostring(l, lua_upvalueindex(2))) : path.substr(0, split);
    if (split != path.npos) path.erase(0, split + 1);
    if (!validId(id) || path.empty() || path.front() == '.' || path.back() == '.' || path.find("..") != path.npos ||
        path.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") != path.npos)
        return luaL_error(l, "require: invalid module name (use folder.file or id:folder.file)");
    auto& s = script(l);
    const std::string key = id + ":" + path;
    const bool own = id == s.owner.package.addon.id;
    std::shared_ptr<Loaded> other;
    if (!own) {
        for (const auto& entry : s.owner.package.peers)
            if (auto p = entry.lock(); p && p->enabled && id == p->addon.id) { other = std::move(p); break; }
        if (!other || (other->running && other->running->script && !other->running->stale &&
                (other->running->script->off || other->running->script->stopping)))
            return luaL_error(l, "require: add-on '%s' is unavailable", id.c_str());
    }
    lua_pushstring(l, key.c_str());
    if (lua_rawget(l, lua_upvalueindex(1)) != LUA_TNIL) return 1;
    if (s.requiring.size() >= 32 || !s.requiring.insert(key).second) return luaL_error(l, "require: circular or too deep: %s", key.c_str());
    struct Pop { Script& s; const std::string& key; ~Pop() { s.requiring.erase(key); } } pop{s, key};
    const auto name = path;
    std::replace(path.begin(), path.end(), '.', '/');
    path += ".lua";
    auto files = own ? s.files : other->running && other->running->script && !other->running->stale ?
        other->running->script->files : other->open();
    if (!files->has(path) || files->size(path) > kScriptBytes) return luaL_error(l, "require: missing or oversized module '%s'", key.c_str());
    auto code = files->read(path);
    if (!code) return luaL_error(l, "require: cannot read '%s'", key.c_str());
    // 나중에 부르는 함수에도 이 꾸러미의 require가 남는다.
    const auto source = "return function(require, ...) " + *code + "\nend";
    if (luaL_loadbufferx(l, source.data(), source.size(), ("@" + id + ":" + path).c_str(), "t") != LUA_OK) return lua_error(l);
    lua_call(l, 0, 1);
    lua_pushvalue(l, lua_upvalueindex(1)), lua_pushstring(l, id.c_str()), lua_pushcclosure(l, safe<module>, 2);
    lua_pushstring(l, name.c_str()), lua_call(l, 2, 1);
    if (lua_isnil(l, -1)) lua_pop(l, 1), lua_pushboolean(l, 1);
    lua_pushstring(l, key.c_str()), lua_pushvalue(l, -2), lua_rawset(l, lua_upvalueindex(1));
    return 1;
}

namespace {
std::string name(lua_State* l, int i) {
    luaL_checktype(l, i, LUA_TSTRING);
    auto id = str(l, i, 64);
    if (id.empty() || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != id.npos)
        luaL_argerror(l, i, "invalid function name");
    return id;
}
int offer(lua_State* l) {
    const auto key = name(l, 1);
    auto& s = script(l);
    auto it = s.offers.find(key);
    if (lua_isnil(l, 2)) {
        if (it != s.offers.end()) s.forget(it->second), s.offers.erase(it);
        return 0;
    }
    luaL_checktype(l, 2, LUA_TFUNCTION);
    if (it == s.offers.end() && s.offers.size() >= kHandlers) return luaL_error(l, "too many shared functions");
    lua_settop(l, 2);
    const int ref = luaL_ref(l, LUA_REGISTRYINDEX);
    if (it != s.offers.end()) s.forget(it->second);
    s.offers[key] = ref;
    return 0;
}

// 두 상태의 스택을 함께 만지지 않는다. 정수와 이진 문자열은 그대로 옮긴다.
struct ValuesCopy {
    std::string bytes;
    std::size_t at = 0;
    int count = 0, steps = 0;
    template<class T> void put(T v) { bytes.append(reinterpret_cast<const char*>(&v), sizeof v); }
    template<class T> T get() {
        T v;
        std::memcpy(&v, bytes.data() + at, sizeof v);
        at += sizeof v;
        return v;
    }
    void write(lua_State* l, int i, int depth = 0) {
        if (!(++steps % 1024)) script(l).check(l);
        luaL_checkstack(l, 4, "share");
        if (depth > 65 || bytes.size() > (44u << 20)) luaL_error(l, "share: too large");
        const auto type = lua_type(l, i);
        put(char(type));
        switch (type) {
        case LUA_TBOOLEAN: put(bool(lua_toboolean(l, i))); break;
        case LUA_TNUMBER:
            put(bool(lua_isinteger(l, i)));
            if (lua_isinteger(l, i)) put(lua_tointeger(l, i));
            else put(lua_tonumber(l, i));
            break;
        case LUA_TSTRING: {
            std::size_t n;
            const char* p = lua_tolstring(l, i, &n);
            put(n), bytes.append(p, n);
            break;
        }
        case LUA_TTABLE:
            i = lua_absindex(l, i);
            for (lua_pushnil(l); lua_next(l, i); lua_pop(l, 1)) write(l, -2, depth + 1), write(l, -1, depth + 1);
            put(char(LUA_TNIL));
            break;
        }
    }
    void read(lua_State* l) {
        if (!(++steps % 1024)) script(l).check(l);
        luaL_checkstack(l, 4, "share");
        switch (get<char>()) {
        case LUA_TBOOLEAN: lua_pushboolean(l, get<bool>()); break;
        case LUA_TNUMBER:
            if (get<bool>()) lua_pushinteger(l, get<lua_Integer>());
            else lua_pushnumber(l, get<lua_Number>());
            break;
        case LUA_TSTRING: {
            const auto n = get<std::size_t>();
            lua_pushlstring(l, bytes.data() + at, n), at += n;
            break;
        }
        case LUA_TTABLE:
            lua_newtable(l);
            while (bytes[at] != LUA_TNIL) read(l), read(l), lua_rawset(l, -3);
            ++at;
            break;
        default: lua_pushnil(l);
        }
    }
    void take(lua_State* l, int first) {
        count = lua_gettop(l) - first + 1;
        if (count > 1024) luaL_error(l, "share: too many values");
        std::string check;
        for (int i = first; i < first + count; ++i) {
            json(l, i, check);
            if (check.size() > 4 * kSaved) luaL_error(l, "share: too large");
            write(l, i);
        }
    }
    void push(lua_State* l) {
        luaL_checkstack(l, count, "share");
        for (int i = 0; i < count; ++i) read(l);
    }
};

int shared(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING);
    const auto id = str(l, 1, 32), key = name(l, 2);
    if (!validId(id)) return luaL_argerror(l, 1, "invalid add-on id");
    Script* to = id == script(l).owner.package.addon.id ? &script(l) : peer(id);
    if (to && to->stopping) return luaL_error(l, "share.call: '%s' is stopping", id.c_str());
    if (to && to->busy) return luaL_error(l, "share.call: circular call to '%s'", id.c_str());
    if (!to || to->off || to->owner.stale || !to->owner.view() || !to->offers.count(key)) return lua_pushnil(l), 1;
    int depth = 0;
    for (auto* r = runningHead; r; r = r->next) if (r->script && r->script->busy) ++depth;
    if (depth > 12) return luaL_error(l, "share.call: too deep");
    ValuesCopy args, results;
    args.take(l, 3);
    script(l).check(l);
    std::string error;
    to->borrowed = &error;
    const bool ok = to->call([&](lua_State* target) {
        const int base = lua_gettop(target);
        lua_rawgeti(target, LUA_REGISTRYINDEX, to->offers.at(key));
        args.push(target);
        lua_call(target, args.count, LUA_MULTRET);
        results.take(target, base + 1);
    });
    to->borrowed = nullptr;
    script(l).check(l);
    if (!ok) return luaL_error(l, "share.call %s:%s: %s", id.c_str(), key.c_str(), error.c_str());
    results.push(l);
    return results.count;
}
}
void openShare(lua_State* l) { library(l, "share", {{"offer", safe<offer>}, {"call", safe<shared>}}); }

}  // namespace mc::addons::lua
