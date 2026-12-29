#include "crypto_exchange.h"
#include "random.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>

#pragma comment(lib, "bcrypt")

namespace mc {
namespace {

// X25519 (RFC 7748). 걸리는 시간이 열쇠에 따라 달라지지 않게, 갈라지는 곳 없이 센다. 수 하나는 16비트씩 열여섯 칸
using Number = std::array<std::int64_t, 16>;
using Point = std::array<std::uint8_t, 32>;

void carry(Number& o) {
    for (std::size_t i = 0; i < 16; i++) {
        o[i] += 1 << 16;
        const std::int64_t c = o[i] >> 16;
        o[i < 15 ? i + 1 : 0] += i < 15 ? c - 1 : 38 * (c - 1);
        o[i] -= c * 65536;
    }
}
void swapIf(Number& p, Number& q, std::int64_t bit) {
    for (std::size_t i = 0; i < 16; i++) {
        const std::int64_t t = -bit & (p[i] ^ q[i]);
        p[i] ^= t, q[i] ^= t;
    }
}
Number operator+(const Number& a, const Number& b) { Number o; for (std::size_t i = 0; i < 16; i++) o[i] = a[i] + b[i]; return o; }
Number operator-(const Number& a, const Number& b) { Number o; for (std::size_t i = 0; i < 16; i++) o[i] = a[i] - b[i]; return o; }
Number operator*(const Number& a, const Number& b) {
    std::int64_t t[31]{};
    for (std::size_t i = 0; i < 16; i++) for (std::size_t j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    Number o;
    for (std::size_t i = 0; i < 16; i++) o[i] = t[i] + (i < 15 ? 38 * t[i + 16] : 0);
    carry(o), carry(o);
    return o;
}
Number inverse(const Number& i) {  // i^(p-2)
    Number c = i;
    for (int a = 253; a >= 0; a--) {
        c = c * c;
        if (a != 2 && a != 4) c = c * i;
    }
    return c;
}
Point pack(Number t) {
    carry(t), carry(t), carry(t);
    for (int twice = 0; twice < 2; twice++) {
        Number m;
        m[0] = t[0] - 0xffed;
        for (std::size_t i = 1; i < 15; i++) m[i] = t[i] - 0xffff - (m[i - 1] >> 16 & 1), m[i - 1] &= 0xffff;
        m[15] = t[15] - 0x7fff - (m[14] >> 16 & 1);
        const std::int64_t borrowed = m[15] >> 16 & 1;
        m[14] &= 0xffff;
        swapIf(t, m, 1 - borrowed);
    }
    Point o;
    for (std::size_t i = 0; i < 16; i++) o[2 * i] = std::uint8_t(t[i]), o[2 * i + 1] = std::uint8_t(t[i] >> 8);
    return o;
}
Point multiply(Point z, const Point& p) {
    z[31] = std::uint8_t((z[31] & 127) | 64), z[0] &= 248;
    Number x, a{1}, b, c{}, d{1};
    for (std::size_t i = 0; i < 16; i++) x[i] = p[2 * i] + (std::int64_t(p[2 * i + 1]) << 8);
    x[15] &= 0x7fff, b = x;
    const Number k121665{0xDB41, 1};
    for (int i = 254; i >= 0; i--) {
        const std::int64_t bit = z[std::size_t(i >> 3)] >> (i & 7) & 1;
        swapIf(a, b, bit), swapIf(c, d, bit);
        const Number e = a + c, g = a - c, h = b + d, j = b - d, ee = e * e, gg = g * g, left = h * g, right = j * e, sum = left + right, gap = left - right, f = ee - gg;
        a = ee * gg, c = f * (f * k121665 + ee), b = sum * sum, d = gap * gap * x;
        swapIf(a, b, bit), swapIf(c, d, bit);
    }
    return pack(a * inverse(c));
}

Bytes hmac(const Bytes& key, const Bytes& data) {
    Bytes out(32);
    if (BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE, const_cast<PUCHAR>(key.data()), ULONG(key.size()), const_cast<PUCHAR>(data.data()), ULONG(data.size()), out.data(), 32) < 0) throw std::runtime_error("암호 처리 실패: HMAC");
    return out;
}
constexpr std::uint8_t kX509[]{0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x6e, 0x03, 0x21, 0x00};  // X25519 공개 키를 적는 틀. 뒤에 32바이트
Bytes encoded(const Point& p) {
    Bytes out(std::begin(kX509), std::end(kX509));
    out.insert(out.end(), p.begin(), p.end());
    return out;
}

}  // namespace

SessionKeys exchangeKeys(const Bytes& secret, const Bytes& serverKey, const std::string& serverId, const std::string& name, int protocol, std::int64_t salt, bool authenticate) {
    if (secret.size() != 32 || serverKey.size() != 44 || !std::equal(std::begin(kX509), std::end(kX509), serverKey.begin())) throw std::runtime_error("서버의 공개 키를 읽을 수 없음");
    Point mine, theirs;
    std::copy(secret.begin(), secret.end(), mine.begin()), std::copy(serverKey.begin() + 12, serverKey.end(), theirs.begin());
    SessionKeys out;
    out.publicKey = encoded(multiply(mine, Point{9}));
    const Point shared = multiply(mine, theirs);
    if (std::all_of(shared.begin(), shared.end(), [](std::uint8_t b) { return b == 0; })) throw std::runtime_error("서버의 공개 키를 쓸 수 없음");  // 자바도 거절한다

    const Bytes seed = hmac(Writer().i64(salt).i64(3195254534265565831).i64(8302438179253405948).i64(6794457759077931664).data, Bytes(shared.begin(), shared.end()));  // HKDF-SHA256
    const std::string both = "a=" + serverId + ";b=" + name, link = both + ";protocol=" + std::to_string(protocol);  // 서버가 A, 내가 B
    const auto derive = [&](const std::string& what, std::size_t n) {
        Bytes info(what.begin(), what.end());
        info.push_back(1);
        Bytes key = hmac(seed, info);
        return key.resize(n), key;
    };
    out.inbound = derive("a_to_b;" + link, 16), out.outbound = derive("b_to_a;" + link, 16);

    const Bytes proof = hmac(derive("authenticate;" + both, 32), Writer().raw(serverKey.data(), serverKey.size()).u8('+').raw(out.publicKey.data(), out.publicKey.size()).data);
    for (int bit = 0; bit < 200; bit += 5) {  // 앞의 25바이트를 32진수로 (Base32, 0-9A-V)
        const int at = bit / 8, two = proof[std::size_t(at)] << 8 | proof[std::size_t(at) + 1];
        out.digest += "0123456789ABCDEFGHIJKLMNOPQRSTUV"[two >> (11 - bit % 8) & 31];
    }
    const auto text = [](Writer& w, const std::string& s) -> Writer& { return w.raw(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()); };
    Writer all;
    text(all.i32(protocol).u8('+').i64(salt).u8('+').u8(authenticate ? 1 : 2).u8('+'), serverId).u8('+').raw(serverKey.data(), serverKey.size()).u8('+');
    text(all, name).u8('+').raw(out.publicKey.data(), out.publicKey.size());
    out.signature = hmac(derive("verify;" + both, 32), all.data);

    std::uint32_t h = 1;  // Arrays.hashCode(byte[])
    for (const std::uint8_t b : out.signature) h = h * 31 + std::uint32_t(std::int32_t(std::int8_t(b)));
    LegacyRandom random{std::int64_t(std::int32_t(h))};
    for (Bytes* v : {&out.inboundVector, &out.outboundVector})
        for (int i = 0; i < 4; i++) for (std::uint32_t n = std::uint32_t(random.nextInt()), k = 0; k < 4; k++, n >>= 8) v->push_back(std::uint8_t(n));
    return out;
}

}  // namespace mc
