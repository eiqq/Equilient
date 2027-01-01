#pragma once
// 맥의 빌드에서만: 인텔의 SSE 가운데 우리가 쓰는 것을 ARM 의 NEON 으로. 인텔 맥이면 진짜 헤더를 쓴다
#if defined(__x86_64__)
#include_next <xmmintrin.h>
#include_next <smmintrin.h>
#else
#include <arm_neon.h>
#include <cstdint>
using __m128 = float32x4_t;
using __m128i = int32x4_t;
#define _MM_SHUFFLE(d, c, b, a) (((d) << 6) | ((c) << 4) | ((b) << 2) | (a))
#define _mm_shuffle_ps(a, b, i) __builtin_shufflevector((a), (b), (i) & 3, ((i) >> 2) & 3, (((i) >> 4) & 3) + 4, (((i) >> 6) & 3) + 4)
#define _mm_alignr_epi8(a, b, n) vreinterpretq_s32_u8(vextq_u8(vreinterpretq_u8_s32(b), vreinterpretq_u8_s32(a), (n)))
#define _MM_TRANSPOSE4_PS(a, b, c, d) macSse::transpose((a), (b), (c), (d))
#define _mm_insert_ps(a, b, i) macSse::insert<(i)>((a), (b))
inline __m128 _mm_add_ps(__m128 a, __m128 b) { return vaddq_f32(a, b); }
inline __m128 _mm_mul_ps(__m128 a, __m128 b) { return vmulq_f32(a, b); }
inline __m128 _mm_loadu_ps(const float* p) { return vld1q_f32(p); }
inline void _mm_storeu_ps(float* p, __m128 a) { vst1q_f32(p, a); }
inline void _mm_stream_ps(float* p, __m128 a) { vst1q_f32(p, a); }
inline __m128 _mm_set1_ps(float v) { return vdupq_n_f32(v); }
inline __m128i _mm_set1_epi32(int v) { return vdupq_n_s32(v); }
inline __m128i _mm_setr_epi32(int a, int b, int c, int d) { const int v[4]{a, b, c, d}; return vld1q_s32(v); }
inline __m128 _mm_castsi128_ps(__m128i a) { return vreinterpretq_f32_s32(a); }
inline __m128i _mm_castps_si128(__m128 a) { return vreinterpretq_s32_f32(a); }
inline __m128 _mm_movelh_ps(__m128 a, __m128 b) { return __builtin_shufflevector(a, b, 0, 1, 4, 5); }
inline __m128 _mm_movehl_ps(__m128 a, __m128 b) { return __builtin_shufflevector(a, b, 6, 7, 2, 3); }
inline __m128i _mm_cvtsi64_si128(std::int64_t v) { return vreinterpretq_s32_s64(vsetq_lane_s64(v, vdupq_n_s64(0), 0)); }
inline __m128i _mm_unpacklo_epi8(__m128i a, __m128i b) { return vreinterpretq_s32_u8(vzip1q_u8(vreinterpretq_u8_s32(a), vreinterpretq_u8_s32(b))); }
inline __m128i _mm_loadu_si128(const __m128i* p) { return vreinterpretq_s32_u8(vld1q_u8(reinterpret_cast<const std::uint8_t*>(p))); }
inline void _mm_storeu_si128(__m128i* p, __m128i a) { vst1q_u8(reinterpret_cast<std::uint8_t*>(p), vreinterpretq_u8_s32(a)); }
inline __m128i _mm_cmpeq_epi32(__m128i a, __m128i b) { return vreinterpretq_s32_u32(vceqq_s32(a, b)); }
inline int _mm_movemask_ps(__m128 a) {
    const uint32x4_t top = vshrq_n_u32(vreinterpretq_u32_f32(a), 31);
    return int(vgetq_lane_u32(top, 0) | vgetq_lane_u32(top, 1) << 1 | vgetq_lane_u32(top, 2) << 2 | vgetq_lane_u32(top, 3) << 3);
}
inline void _mm_sfence() { __sync_synchronize(); }
namespace macSse {
inline void transpose(__m128& a, __m128& b, __m128& c, __m128& d) {
    const float32x4x2_t x = vtrnq_f32(a, b), y = vtrnq_f32(c, d);
    a = vcombine_f32(vget_low_f32(x.val[0]), vget_low_f32(y.val[0])), b = vcombine_f32(vget_low_f32(x.val[1]), vget_low_f32(y.val[1]));
    c = vcombine_f32(vget_high_f32(x.val[0]), vget_high_f32(y.val[0])), d = vcombine_f32(vget_high_f32(x.val[1]), vget_high_f32(y.val[1]));
}
template <int I> __m128 insert(__m128 a, __m128 b) {  // _mm_insert_ps: b 의 한 칸을 a 의 한 칸에, 그리고 지울 칸들
    float to[4], from[4];
    vst1q_f32(to, a), vst1q_f32(from, b), to[(I >> 4) & 3] = from[(I >> 6) & 3];
    for (int i = 0; i < 4; i++) if (I >> i & 1) to[i] = 0;
    return vld1q_f32(to);
}
}
#endif
