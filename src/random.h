#pragma once
// 자바 java.util.Random 과 같은 수열 (바닐라 LegacyRandomSource, SingleThreadedRandomSource)
#include <cmath>
#include <cstdint>

namespace mc {

class LegacyRandom {
public:
    explicit LegacyRandom(std::int64_t seed) { setSeed(seed); }
    void setSeed(std::int64_t seed) { s = (std::uint64_t(seed) ^ 0x5DEECE66Dull) & kMask, spare = false; }
    int next(int bits) {
        s = (s * 0x5DEECE66Dull + 11) & kMask;
        return int(std::int32_t(std::int64_t(s) >> (48 - bits)));
    }
    int nextInt() { return next(32); }
    int nextInt(int bound) {
        if ((bound & (bound - 1)) == 0) return int(std::int64_t(bound) * next(31) >> 31);
        for (;;) {
            const int sample = next(31), v = sample % bound;
            if (std::int32_t(std::uint32_t(sample) - std::uint32_t(v) + std::uint32_t(bound - 1)) >= 0) return v;
        }
    }
    float nextFloat() { return float(next(24)) * 5.9604645e-8f; }
    double nextDouble() {
        const std::int64_t high = std::int64_t(next(26)) << 27;
        return double(high + next(27)) * 1.1102230246251565e-16;
    }
    double nextGaussian() {
        if (spare) return spare = false, next2;
        double x, y, r;
        do {
            x = 2 * nextDouble() - 1, y = 2 * nextDouble() - 1;
            r = x * x + y * y;
        } while (r >= 1 || r == 0);
        const double k = std::sqrt(-2 * std::log(r) / r);
        next2 = y * k, spare = true;
        return x * k;
    }

private:
    static constexpr std::uint64_t kMask = (1ull << 48) - 1;
    std::uint64_t s = 0;
    double next2 = 0;
    bool spare = false;
};

}  // namespace mc
