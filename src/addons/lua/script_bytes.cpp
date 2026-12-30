// Lua 의 bytes: 바이트를 글로 바꾸고, 누르고, 마인크래프트의 통신 모양으로 묶고 푼다 (docs/ADDONS.md 의 Bytes)
#include "script.h"

#include "../../encode.h"
#include "../../nbt.h"

#include <climits>

namespace mc::addons::lua {
namespace {

constexpr int kUnpacked = 1 << 20, kUnpackedMost = 16 << 20;  // 누른 것을 풀 때 크기를 적지 않으면 · 적어도 여기까지
constexpr int kDepth = 32;

int give(lua_State* l, const Bytes& b) { return lua_pushlstring(l, reinterpret_cast<const char*>(b.data()), b.size()), 1; }
int give(lua_State* l, const std::optional<Bytes>& b) { return b ? give(l, *b) : (lua_pushnil(l), 1); }
std::string_view chars(Data d) { return {reinterpret_cast<const char*>(d.at), d.size}; }

int hex(lua_State* l) {
    const Data d = data(l, 1);
    std::string out;
    for (std::size_t i = 0; i < d.size; i++) for (const int n : {d.at[i] >> 4, d.at[i] & 15}) out += "0123456789abcdef"[n];
    return lua_pushlstring(l, out.data(), out.size()), 1;
}
int unhex(lua_State* l) {
    const auto value = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    const auto text = chars(data(l, 1));
    Bytes out;
    bool fine = text.size() % 2 == 0;
    for (std::size_t i = 0; fine && i < text.size(); i += 2) {
        const int high = value(text[i]), low = value(text[i + 1]);
        fine = high >= 0 && low >= 0, out.push_back(std::uint8_t(high << 4 | low));
    }
    return fine ? give(l, out) : (lua_pushnil(l), 1);
}
int toBase64(lua_State* l) {
    const Data d = data(l, 1);
    const std::string out = base64(d.at, d.size, lua_toboolean(l, 2) ? Base64::Url : Base64::Plain);
    return lua_pushlstring(l, out.data(), out.size()), 1;
}
int fromBase64(lua_State* l) {
    const auto text = chars(data(l, 1));
    const auto plain = unbase64(text);
    return give(l, plain ? plain : unbase64(text, Base64::Url));
}

Packing packing(lua_State* l) {
    static const char* const names[] = {"raw", "zlib", "gzip", nullptr};  // Packing 의 차례
    return Packing(luaL_checkoption(l, 2, "zlib", names));
}
int squeeze(lua_State* l) {
    const Data d = data(l, 1);
    script(l).check(l);
    return give(l, compress(packing(l), d.at, d.size));
}
int expand(lua_State* l) {
    const Data d = data(l, 1, kUnpackedMost);
    const int most = lua_isnoneornil(l, 3) ? kUnpacked : integer(l, 3, 1, kUnpackedMost);
    script(l).check(l);
    return give(l, decompress(packing(l), d.at, d.size, std::size_t(most)));
}

// ---- 마인크래프트의 통신 모양 (FriendlyByteBuf) ----
void push(lua_State* l, const Nbt& n, int depth = 0) {
    if (depth > kDepth) throw ProtocolError("NBT 가 너무 깊음");
    luaL_checkstack(l, 4, nullptr);
    const auto many = [&](const auto& all) {
        lua_createtable(l, int(std::min<std::size_t>(all.size(), 4096)), 0);
        lua_Integer i = 0;
        for (const auto& v : all) {
            if constexpr (std::is_same_v<std::decay_t<decltype(v)>, Nbt>) push(l, v, depth + 1);
            else lua_pushinteger(l, lua_Integer(v));
            lua_rawseti(l, -2, ++i);
        }
    };
    switch (n.type) {
        case Nbt::End: return lua_pushnil(l);
        case Nbt::Byte: case Nbt::Short: case Nbt::Int: case Nbt::Long: return lua_pushinteger(l, n.integer);
        case Nbt::Float: case Nbt::Double: return lua_pushnumber(l, n.real);
        case Nbt::String: return (void)lua_pushlstring(l, n.text.data(), n.text.size());
        case Nbt::List: return many(n.list);
        case Nbt::ByteArray: case Nbt::IntArray: case Nbt::LongArray: return many(n.numbers);
        case Nbt::Compound:
            lua_createtable(l, 0, int(std::min<std::size_t>(n.fields.size(), 4096)));
            for (const auto& [name, v] : n.fields) push(l, v, depth + 1), lua_setfield(l, -2, name.c_str());
    }
}

struct Pack {    // Lua 의 인자를 차례로 꺼내 적는다
    lua_State* l;
    int at = 2;  // 첫째 인자는 모양이다
    Writer out;
    lua_Integer whole(lua_Integer least, lua_Integer most) {
        const lua_Integer v = luaL_checkinteger(l, at);
        if (v < least || v > most) luaL_argerror(l, at, "number out of range");
        return at++, v;
    }
    double number() { return luaL_checknumber(l, at++); }
    std::string text(std::size_t most = kData) { return str(l, at++, most); }
};
struct Unpack {  // 읽은 것을 Lua 에 쌓는다
    lua_State* l;
    Reader in;
    void whole(lua_Integer v) { lua_pushinteger(l, v); }
    void number(double v) { lua_pushnumber(l, v); }
    void text(const std::uint8_t* at, std::size_t n) { lua_pushlstring(l, reinterpret_cast<const char*>(at), n); }
    void sized() {  // 길이가 앞에 적힌 것
        const int n = in.varint();
        if (n < 0) throw ProtocolError("길이가 음수");
        text(in.take(std::size_t(n)), std::size_t(n));
    }
};
lua_Integer varlong(Reader& in) {
    std::uint64_t out = 0;
    for (int i = 0; i < 10; i++) {
        const std::uint8_t b = in.u8();
        out |= std::uint64_t(b & 127) << (i * 7);
        if (!(b & 128)) return lua_Integer(out);
    }
    throw ProtocolError("VarLong 이 너무 김");
}
void varlong(Writer& out, std::uint64_t v) {
    for (; v & ~std::uint64_t(127); v >>= 7) out.u8(int(v & 127) | 128);
    out.u8(int(v));
}

struct Shape {
    const char* name;
    void (*pack)(Pack&);
    void (*unpack)(Unpack&);
};
constexpr Shape kShapes[] = {
    {"bool", [](Pack& p) { luaL_checktype(p.l, p.at, LUA_TBOOLEAN), p.out.boolean(lua_toboolean(p.l, p.at++) != 0); }, [](Unpack& u) { lua_pushboolean(u.l, u.in.boolean()); }},
    {"byte", [](Pack& p) { p.out.u8(int(p.whole(-128, 127))); }, [](Unpack& u) { u.whole(std::int8_t(u.in.u8())); }},
    {"ubyte", [](Pack& p) { p.out.u8(int(p.whole(0, 255))); }, [](Unpack& u) { u.whole(u.in.u8()); }},
    {"short", [](Pack& p) { p.out.u16(int(p.whole(-32768, 32767))); }, [](Unpack& u) { u.whole(std::int16_t(u.in.u16())); }},
    {"ushort", [](Pack& p) { p.out.u16(int(p.whole(0, 65535))); }, [](Unpack& u) { u.whole(u.in.u16()); }},
    {"int", [](Pack& p) { p.out.i32(std::int32_t(p.whole(INT_MIN, INT_MAX))); }, [](Unpack& u) { u.whole(u.in.i32()); }},
    {"long", [](Pack& p) { p.out.i64(p.whole(LLONG_MIN, LLONG_MAX)); }, [](Unpack& u) { u.whole(u.in.i64()); }},
    {"float", [](Pack& p) { p.out.f32(float(p.number())); }, [](Unpack& u) { u.number(double(u.in.f32())); }},
    {"double", [](Pack& p) { p.out.f64(p.number()); }, [](Unpack& u) { u.number(u.in.f64()); }},
    {"varint", [](Pack& p) { p.out.varint(int(p.whole(INT_MIN, INT_MAX))); }, [](Unpack& u) { u.whole(u.in.varint()); }},
    {"varlong", [](Pack& p) { varlong(p.out, std::uint64_t(p.whole(LLONG_MIN, LLONG_MAX))); }, [](Unpack& u) { u.whole(varlong(u.in)); }},
    {"text", [](Pack& p) { p.out.utf(p.text(32767 * 3)); }, [](Unpack& u) { u.sized(); }},
    {"bytes", [](Pack& p) { p.out.utf(p.text()); }, [](Unpack& u) { u.sized(); }},
    {"rest", [](Pack& p) { const std::string t = p.text(); p.out.raw(t.data(), t.size()); }, [](Unpack& u) { const std::size_t n = u.in.remaining(); u.text(u.in.take(n), n); }},
    {"uuid", [](Pack& p) {
         const auto id = uuidFrom(p.text(36));
         if (!id) luaL_argerror(p.l, p.at - 1, "a UUID is expected");
         p.out.uuid(*id);
     }, [](Unpack& u) { const std::string t = uuidText(u.in.uuid()); lua_pushlstring(u.l, t.data(), t.size()); }},
    {"pos", [](Pack& p) {  // BlockPos.asLong: x 26비트, z 26비트, y 12비트
         const auto x = std::uint64_t(p.whole(-(1 << 25), (1 << 25) - 1)), y = std::uint64_t(p.whole(-2048, 2047)), z = std::uint64_t(p.whole(-(1 << 25), (1 << 25) - 1));
         p.out.i64(std::int64_t((x & 0x3ffffff) << 38 | (z & 0x3ffffff) << 12 | (y & 0xfff)));
     }, [](Unpack& u) { const std::int64_t v = u.in.i64(); u.whole(v >> 38), u.whole(std::int64_t(std::uint64_t(v) << 52) >> 52), u.whole(std::int64_t(std::uint64_t(v) << 26) >> 38); }},
    {"nbt", nullptr, [](Unpack& u) { push(u.l, Nbt::read(u.in)); }},
};
template <class F> void shapes(lua_State* l, F&& each) {  // 첫째 인자: 빈칸으로 나눈 이름들
    const std::string all = str(l, 1, 4096);
    for (std::size_t at = 0; (at = all.find_first_not_of(' ', at)) != all.npos;) {
        const std::size_t end = std::min(all.find(' ', at), all.size());
        const auto word = std::string_view(all).substr(at, end - at);
        const auto it = std::find_if(std::begin(kShapes), std::end(kShapes), [&](const Shape& s) { return word == s.name; });
        if (it == std::end(kShapes)) luaL_argerror(l, 1, ("unknown type '" + std::string(word) + "'").c_str());
        each(*it), at = end;
    }
}
int pack(lua_State* l) {
    Pack p{l};
    shapes(l, [&](const Shape& s) {
        if (!s.pack) luaL_argerror(l, 1, "nbt can only be unpacked");
        s.pack(p);
        if (p.out.data.size() > kData) luaL_error(l, "more than 1 MB");
    });
    return give(l, p.out.data);
}
int unpack(lua_State* l) {
    const Data d = data(l, 2, kUnpackedMost);  // 푼 것(decompress)을 그대로 받을 수 있게
    const std::size_t start = lua_isnoneornil(l, 3) ? 0 : std::size_t(integer(l, 3, 1, int(d.size) + 1)) - 1;
    const int before = lua_gettop(l);
    Unpack u{l, Reader(d.at + start, d.size - start)};
    try {
        shapes(l, [&](const Shape& s) { luaL_checkstack(l, 8, "too many values"), s.unpack(u); });
    } catch (const ProtocolError&) {
        return luaL_argerror(l, 2, "the data ends too early or does not match");
    }
    return lua_pushinteger(l, lua_Integer(d.size - u.in.remaining()) + 1), lua_gettop(l) - before;
}

}  // namespace

Data data(lua_State* l, int index, std::size_t most) {
    luaL_checktype(l, index, LUA_TSTRING);
    Data d;
    d.at = reinterpret_cast<const std::uint8_t*>(lua_tolstring(l, index, &d.size));
    if (d.size > most) luaL_argerror(l, index, lua_pushfstring(l, "more than %d MB", int(most >> 20)));
    return d;
}

void openBytes(lua_State* l) {
    library(l, "bytes", {{"hex", safe<hex>}, {"unhex", safe<unhex>}, {"base64", safe<toBase64>}, {"unbase64", safe<fromBase64>}, {"compress", safe<squeeze>}, {"decompress", safe<expand>},
                         {"pack", safe<pack>}, {"unpack", safe<unpack>}});
}

}  // namespace mc::addons::lua
