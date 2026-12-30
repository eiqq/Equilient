#include "x25519.h"

#include <cstddef>

namespace mc {
namespace {

// 걸리는 시간이 열쇠에 따라 달라지지 않게, 갈라지는 곳 없이 센다. 수 하나는 16비트씩 열여섯 칸
using Number = std::array<std::int64_t, 16>;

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
Key25519 pack(Number t) {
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
    Key25519 o;
    for (std::size_t i = 0; i < 16; i++) o[2 * i] = std::uint8_t(t[i]), o[2 * i + 1] = std::uint8_t(t[i] >> 8);
    return o;
}

}  // namespace

Key25519 x25519(const Key25519& secret, const Key25519& p) {
    Key25519 z = secret;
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

}  // namespace mc
