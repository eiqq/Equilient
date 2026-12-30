// Lua 의 crypto: 서버의 플러그인과 둘만 읽을 것을 주고받을 때 쓰는 계산 (docs/ADDONS.md 의 Encryption)
// 넣은 것만 셈하므로 파일, 계정, 접속에 새로 닿는 것이 없다. 로그인 토큰과 채팅 서명 열쇠는 여기서 볼 수도 쓸 수도 없다
#include "script.h"

#include "../../crypto.h"
#include "../../x25519.h"

namespace mc::addons::lua {
namespace {

constexpr int kRandom = 64 << 10;

Data exactly(lua_State* l, int index, std::size_t size) {  // 길이가 정해진 것
    const Data d = data(l, index);
    if (d.size != size) luaL_argerror(l, index, (std::to_string(size) + " bytes expected").c_str());
    return d;
}
Data aesKey(lua_State* l) {
    const Data d = data(l, 1);
    if (d.size != 16 && d.size != 24 && d.size != 32) luaL_argerror(l, 1, "a key of 16, 24 or 32 bytes expected");
    return d;
}
Digest kind(lua_State* l) {
    static const char* const names[] = {"md5", "sha1", "sha256", "sha384", "sha512", nullptr};  // Digest 의 차례
    luaL_checktype(l, 1, LUA_TSTRING);
    return Digest(luaL_checkoption(l, 1, nullptr, names));
}
Bytes copy(Data d) { return Bytes(d.at, d.at + d.size); }
Key25519 curve(Data d) {
    Key25519 out;
    std::copy_n(d.at, out.size(), out.begin());
    return out;
}
template <class Raw> int give(lua_State* l, const Raw& b) { return lua_pushlstring(l, reinterpret_cast<const char*>(b.data()), b.size()), 1; }
int give(lua_State* l, const std::optional<Bytes>& b) { return b ? give(l, *b) : (lua_pushnil(l), 1); }

int random(lua_State* l) { return give(l, randomBytes(std::size_t(integer(l, 1, 1, kRandom)))); }
int hash(lua_State* l) { return give(l, digest(kind(l), data(l, 2))); }
int keyedHash(lua_State* l) { return give(l, hmac(kind(l), data(l, 2), data(l, 3))); }

int keypair(lua_State* l) {
    const Key25519 secret = curve(randomBytes(32));
    return give(l, secret), give(l, publicKeyOf(secret)), 2;
}
int agree(lua_State* l) {
    const Key25519 shared = x25519(curve(exactly(l, 1, 32)), curve(exactly(l, 2, 32)));
    return shared == Key25519{} ? (lua_pushnil(l), 1) : give(l, shared);  // 모두 0 이면 누구나 아는 값이 나오는 공개 키다
}

int sealed(lua_State* l) { return give(l, seal(aesKey(l), exactly(l, 2, kSealNonce), data(l, 3), lua_isnoneornil(l, 4) ? Data() : data(l, 4))); }
int opened(lua_State* l) { return give(l, unseal(aesKey(l), exactly(l, 2, kSealNonce), data(l, 3), lua_isnoneornil(l, 4) ? Data() : data(l, 4))); }
int encrypted(lua_State* l) { return give(l, encrypt(aesKey(l), exactly(l, 2, kBlockSize), data(l, 3))); }
int decrypted(lua_State* l) { return give(l, decrypt(aesKey(l), exactly(l, 2, kBlockSize), data(l, 3))); }

template <class F> int withPublicKey(lua_State* l, F&& use) try {
    return use(copy(data(l, 1)));
} catch (const std::runtime_error&) {
    return luaL_argerror(l, 1, "not an RSA public key (X.509, DER), or the data does not fit it");
}
int rsa(lua_State* l) {
    return withPublicKey(l, [l](const Bytes& key) { return give(l, rsaEncrypt(key, copy(data(l, 2)))); });
}
int verify(lua_State* l) {
    return withPublicKey(l, [l](const Bytes& key) { return lua_pushboolean(l, rsaVerify(key, data(l, 2), data(l, 3))), 1; });
}

template <lua_CFunction F> int timed(lua_State* l) {  // 되풀이해 부르면 Lua 의 명령 수로는 시간을 알 수 없다
    script(l).check(l);
    return F(l);
}

}  // namespace

void openCrypto(lua_State* l) {
    library(l, "crypto", {{"random", safe<timed<random>>}, {"hash", safe<timed<hash>>}, {"hmac", safe<timed<keyedHash>>}, {"keypair", safe<timed<keypair>>}, {"agree", safe<timed<agree>>},
                          {"seal", safe<timed<sealed>>}, {"open", safe<timed<opened>>}, {"encrypt", safe<timed<encrypted>>}, {"decrypt", safe<timed<decrypted>>},
                          {"rsa", safe<timed<rsa>>}, {"verify", safe<timed<verify>>}});
}

}  // namespace mc::addons::lua
