#pragma once
// 통신 규격의 기본 읽기·쓰기 (바닐라 FriendlyByteBuf). 모두 빅 엔디언.
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mc {

using Bytes = std::vector<std::uint8_t>;
using Uuid = std::array<std::uint8_t, 16>;

struct ProtocolError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Reader {
public:
    Reader(const std::uint8_t* data, std::size_t size) : p(data), end(data + size) {}
    explicit Reader(const Bytes& b) : Reader(b.data(), b.size()) {}

    std::size_t remaining() const { return std::size_t(end - p); }
    const std::uint8_t* take(std::size_t n) {
        if (n > remaining()) throw ProtocolError("패킷이 짧음");
        const std::uint8_t* at = p;
        p += n;
        return at;
    }

    std::uint8_t u8() { return *take(1); }
    bool boolean() { return u8() != 0; }
    std::uint16_t u16() { return std::uint16_t(big(2)); }
    std::int32_t i32() { return std::int32_t(big(4)); }
    std::int64_t i64() { return std::int64_t(big(8)); }
    float f32() { return bits<float>(std::uint32_t(big(4))); }
    double f64() { return bits<double>(big(8)); }
    int varint() {
        std::uint32_t out = 0;
        for (int i = 0; i < 5; i++) {
            const std::uint8_t b = u8();
            out |= std::uint32_t(b & 127) << (i * 7);
            if (!(b & 128)) return int(out);
        }
        throw ProtocolError("VarInt 가 너무 김");
    }
    std::string utf(int maxChars = 32767) {
        const int n = varint();
        if (n < 0 || n > maxChars * 3) throw ProtocolError("문자열 길이가 잘못됨");
        const std::uint8_t* s = take(std::size_t(n));
        return {s, s + n};
    }
    Uuid uuid() {
        Uuid u;
        std::memcpy(u.data(), take(16), 16);
        return u;
    }

private:
    const std::uint8_t *p, *end;

    std::uint64_t big(int n) {
        const std::uint8_t* b = take(std::size_t(n));
        std::uint64_t v = 0;
        for (int i = 0; i < n; i++) v = v << 8 | b[i];
        return v;
    }
    template <class F, class I>
    static F bits(I i) {
        static_assert(sizeof(F) == sizeof(I));
        F f;
        std::memcpy(&f, &i, sizeof f);
        return f;
    }
};

class Writer {
public:
    Bytes data;

    Writer& u8(int v) { return data.push_back(std::uint8_t(v)), *this; }
    Writer& boolean(bool v) { return u8(v); }
    Writer& u16(int v) { return big(std::uint64_t(v), 2); }
    Writer& i32(std::int32_t v) { return big(std::uint32_t(v), 4); }
    Writer& i64(std::int64_t v) { return big(std::uint64_t(v), 8); }
    Writer& f32(float v) {
        std::uint32_t i;
        std::memcpy(&i, &v, 4);
        return big(i, 4);
    }
    Writer& f64(double v) {
        std::uint64_t i;
        std::memcpy(&i, &v, 8);
        return big(i, 8);
    }
    Writer& varint(int value) {
        std::uint32_t v = std::uint32_t(value);
        for (; v & ~127u; v >>= 7) u8(int(v & 127) | 128);
        return u8(int(v));
    }
    Writer& utf(std::string_view s) { return varint(int(s.size())).raw(s.data(), s.size()); }
    Writer& uuid(const Uuid& u) { return raw(u.data(), u.size()); }
    Writer& raw(const void* bytes, std::size_t n) {
        const auto* b = static_cast<const std::uint8_t*>(bytes);
        data.insert(data.end(), b, b + n);
        return *this;
    }

private:
    Writer& big(std::uint64_t v, int n) {
        for (int i = n - 1; i >= 0; i--) u8(int(v >> (i * 8) & 255));
        return *this;
    }
};

}  // namespace mc
