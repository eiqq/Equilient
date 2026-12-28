#pragma once
#include <cstdint>
#include <cstring>
#include <string_view>

namespace mc {

// 짧은 이름 찾기용 해시: 앞뒤 여덟 글자와 길이만 섞는다. 겹칠 수 있으므로 찾은 뒤 글자까지 견준다
inline std::uint32_t quickHash(std::string_view s) {
    std::uint64_t a = 0, b = 0;
    const std::size_t n = s.size();
    if (n >= 8) std::memcpy(&a, s.data(), 8), std::memcpy(&b, s.data() + n - 8, 8);
    else if (n >= 4) std::memcpy(&a, s.data(), 4), std::memcpy(&b, s.data() + n - 4, 4);
    else for (const char c : s) a = a << 8 | std::uint8_t(c);
    a = (a ^ n) * 0x9E3779B97F4A7C15ull ^ b * 0xC2B2AE3D27D4EB4Full;
    return std::uint32_t(a >> 32) ^ std::uint32_t(a);
}

}  // namespace mc
