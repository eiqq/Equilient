#pragma once
// 맥의 빌드에서만: intrin.h 에서 쓰는 셋
#include "xmmintrin.h"
#include <ctime>
#include <sys/sysctl.h>
#include <cstring>
inline unsigned long long __rdtsc() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
inline unsigned char _BitScanForward64(unsigned long* at, unsigned long long v) { return v ? (*at = (unsigned long)__builtin_ctzll(v), 1) : 0; }
inline void __cpuid(int out[4], int leaf) {  // F3 에 적는 CPU 의 이름만 (0x80000002 부터 셋)
    char name[48]{};
    size_t n = sizeof name - 1;
    sysctlbyname("machdep.cpu.brand_string", name, &n, nullptr, 0);
    const unsigned i = unsigned(leaf) - 0x80000002u;
    i < 3 ? (void)std::memcpy(out, name + i * 16, 16) : (void)std::memset(out, 0, 16);
}
