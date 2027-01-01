#pragma once
// Lua 의 값을 다른 Lua 상태로 옮긴다 (share.call, worker)
#include "script.h"

#include <cstring>

namespace mc::addons::lua {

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
            if (n > (44u << 20) - std::min<std::size_t>(bytes.size(), 44u << 20)) luaL_error(l, "share: too large");
            put(n), bytes.append(p, n);
            break;
        }
        case LUA_TTABLE:
            i = lua_absindex(l, i);
            for (lua_pushnil(l); lua_next(l, i); lua_pop(l, 1)) write(l, -2, depth + 1), write(l, -1, depth + 1);
            put(char(LUA_TNIL));
            break;
        case LUA_TNIL: break;
        default: luaL_error(l, "a %s cannot be passed on", luaL_typename(l, i));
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

}  // namespace mc::addons::lua
