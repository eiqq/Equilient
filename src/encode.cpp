#include "encode.h"
#include "image.h"

#include <algorithm>
#include <array>

namespace mc {
namespace {

constexpr std::string_view kAlphabets[] = {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"};

std::uint32_t crc32(const std::uint8_t* data, std::size_t n) {
    static const auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; i++) {
            t[i] = i;
            for (int bit = 0; bit < 8; bit++) t[i] = t[i] >> 1 ^ (t[i] & 1 ? 0xedb88320u : 0);
        }
        return t;
    }();
    std::uint32_t crc = ~0u;
    for (std::size_t i = 0; i < n; i++) crc = crc >> 8 ^ table[(crc ^ data[i]) & 255];
    return ~crc;
}
std::uint32_t adler32(const std::uint8_t* data, std::size_t n) {
    std::uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < n; i++) a = (a + data[i]) % 65521, b = (b + a) % 65521;
    return b << 16 | a;
}
std::uint32_t little(const std::uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | std::uint32_t(p[3]) << 24; }

std::size_t gzipHead(const std::uint8_t* data, std::size_t n) {  // 머리의 길이. gzip 이 아니면 0
    if (n < 18 || data[0] != 0x1f || data[1] != 0x8b || data[2] != 8) return 0;
    const int flags = data[3];
    std::size_t at = 10;
    if (flags & 4) at += 2 + std::size_t(data[10] | data[11] << 8);
    for (const int name : {8, 16}) if (flags & name) at = std::size_t(std::find(data + std::min(at, n), data + n, 0) - data) + 1;
    if (flags & 2) at += 2;
    return at + 8 <= n ? at : 0;
}

}  // namespace

std::string base64(const std::uint8_t* data, std::size_t n, Base64 kind) {
    const auto letters = kAlphabets[int(kind)];
    std::string out;
    out.reserve((n + 2) / 3 * 4);
    unsigned bits = 0;
    int left = 0;
    for (std::size_t i = 0; i < n; i++)
        for (bits = bits << 8 | data[i], left += 8; left >= 6;) out += letters[bits >> (left -= 6) & 63];
    if (left) out += letters[bits << (6 - left) & 63];
    if (kind == Base64::Plain) while (out.size() % 4) out += '=';
    return out;
}

std::optional<Bytes> unbase64(std::string_view s, Base64 kind) {
    const auto pad = s.find('=');
    if (pad != s.npos) {
        if (s.size() % 4 || s.size() - pad > 2 || s.find_first_not_of('=', pad) != s.npos) return {};
        s = s.substr(0, pad);
    }
    if (s.size() % 4 == 1) return {};
    Bytes out;
    out.reserve(s.size() * 3 / 4);
    unsigned bits = 0;
    int left = 0;
    for (const char c : s) {
        const auto v = kAlphabets[int(kind)].find(c);
        if (v == s.npos) return {};
        bits = bits << 6 | unsigned(v), left += 6;
        if (left >= 8) out.push_back(std::uint8_t(bits >> (left -= 8)));
    }
    return out;
}

Bytes compress(Packing kind, const std::uint8_t* data, std::size_t n) {
    Bytes out;
    if (kind == Packing::Zlib) out = {0x78, 0x9c};
    if (kind == Packing::Gzip) out = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff};
    const Bytes body = deflateRaw(data, n);
    if (body.empty()) return {};
    out.insert(out.end(), body.begin(), body.end());
    if (kind == Packing::Zlib) for (int shift = 24; shift >= 0; shift -= 8) out.push_back(std::uint8_t(adler32(data, n) >> shift));
    if (kind == Packing::Gzip) for (const std::uint32_t v : {crc32(data, n), std::uint32_t(n)}) for (int shift = 0; shift < 32; shift += 8) out.push_back(std::uint8_t(v >> shift));
    return out;
}

std::optional<Bytes> decompress(Packing kind, const std::uint8_t* data, std::size_t n, std::size_t most) {
    const std::size_t head = kind == Packing::Gzip ? gzipHead(data, n) : 0;
    if (!n || (kind == Packing::Gzip && !head)) return std::nullopt;
    const std::uint8_t* const tail = data + n;
    if (kind == Packing::Gzip) data += head, n -= head + 8;
    const std::size_t guess = kind == Packing::Gzip ? little(tail - 4) : n * 4;  // gzip 은 끝에 푼 크기가 적혀 있다
    for (std::size_t room = std::min(most, std::max<std::size_t>(guess, 4096));; room = std::min(most, room * 4)) {  // 푼 크기를 모르니 모자라면 넓힌다
        Bytes out(room);
        if (const auto size = inflateUpTo(data, n, out, kind == Packing::Zlib)) {
            out.resize(*size);
            if (kind == Packing::Gzip && (little(tail - 8) != crc32(out.data(), out.size()) || little(tail - 4) != std::uint32_t(out.size()))) return std::nullopt;
            return out;
        }
        if (room == most) return std::nullopt;
    }
}

}  // namespace mc
