#pragma once
// 그리기에 쓰는 행렬·쿼터니언(JOML 과 같은 뜻: 열 우선, 뒤에 곱함)과 바닐라 Mth 의 삼각함수 표
#include <array>
#include <cmath>
#include <cstdint>
#include <xmmintrin.h>
#include "version.h"

namespace mc {

using Float3 = std::array<float, 3>;
using Float4 = std::array<float, 4>;

constexpr float kPi = 3.1415927f;  // (float)Math.PI
constexpr float kDegToRad = kPi / 180.0f;

namespace mth {
inline const std::array<float, 65536>& sinTable() {
    static const std::array<float, 65536> table = [] {
        std::array<float, 65536> t;
        for (int i = 0; i < 65536; i++) t[std::size_t(i)] = float(std::sin(i / 10430.378350470453));
#if MC >= 260400
        t[0] = t[32768] = 0, t[16384] = 1, t[49152] = -1;
#endif
        return t;
    }();
    return table;
}
#if MC >= 260400  // 표에서 버리지 않고 반올림해 찾고, 음수는 양수의 것을 뒤집는다 (Mth.sin, Mth.cos)
inline float sin(double v) {
    const float s = sinTable()[std::size_t(std::int64_t(std::abs(v) * 10430.378350470453 + 0.5) & 65535)];
    return v >= 0 ? s : -s;
}
inline float cos(double v) { return sinTable()[std::size_t(std::int64_t(std::abs(v) * 10430.378350470453 + 16384.0 + 0.5) & 65535)]; }
#else
inline float sin(double v) { return sinTable()[std::size_t(std::int64_t(v * 10430.378350470453) & 65535)]; }
inline float cos(double v) { return sinTable()[std::size_t(std::int64_t(v * 10430.378350470453 + 16384.0) & 65535)]; }
#endif
inline float lerp(float a, float from, float to) { return from + a * (to - from); }
inline double lerp(double a, double from, double to) { return from + a * (to - from); }
inline float clampedLerp(float a, float from, float to) { return a < 0 ? from : a > 1 ? to : lerp(a, from, to); }
inline float wrapDegrees(float a) {
    a = std::fmod(a, 360.0f);
    return a >= 180.0f ? a - 360.0f : a < -180.0f ? a + 360.0f : a;
}
inline float rotLerp(float a, float from, float to) { return from + a * wrapDegrees(to - from); }
inline int floor(double v) { return int(std::floor(v)); }
}  // namespace mth

// JOML 은 표가 아니라 진짜 사인을 쓰고, 코사인은 사인에서 구한다. 마지막 비트까지 같아야 픽셀이 같다
namespace joml {
inline float sin(float r) { return float(std::sin(double(r))); }
inline float cosFromSin(float sin, float angle) {
    const float cos = std::sqrt(1.0f - sin * sin), a = angle + kPi / 2, b = a - float(int(a / (kPi * 2))) * (kPi * 2);
    return (b < 0 ? kPi * 2 + b : b) >= kPi ? -cos : cos;
}
}  // namespace joml

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;

    static Quat axis(float ax, float ay, float az, float radians) {
        const float s = joml::sin(radians * 0.5f);
        return {ax * s, ay * s, az * s, joml::cosFromSin(s, radians * 0.5f)};
    }
    static Quat yxz(float ay, float ax, float az) {  // rotationYXZ
        const float sx = joml::sin(ax * 0.5f), cx = joml::cosFromSin(sx, ax * 0.5f), sy = joml::sin(ay * 0.5f), cy = joml::cosFromSin(sy, ay * 0.5f), sz = joml::sin(az * 0.5f), cz = joml::cosFromSin(sz, az * 0.5f);
        const float x = cy * sx, y = sy * cx, z = sy * sx, w = cy * cx;
        return {x * cz + y * sz, y * cz - x * sz, w * sz - z * cz, w * cz + z * sz};
    }
    Quat operator*(const Quat& q) const {  // 더하는 순서도 JOML 그대로다
        return {w * q.x + (x * q.w + (y * q.z + -z * q.y)), w * q.y + (-x * q.z + (y * q.w + z * q.x)), w * q.z + (x * q.y + (-y * q.x + z * q.w)), w * q.w + (-x * q.x + (-y * q.y + -z * q.z))};
    }
    Quat conjugate() const { return {-x, -y, -z, w}; }
    struct Arc { float omega = 0, sinom = 0; bool bent = false, near = true; };  // 두 회전 사이의 각. t 와 상관없어서 두 끝이 그대로인 동안 또 쓴다
    Arc arc(const Quat& to) const {
        const float cosom = x * to.x + (y * to.y + (z * to.z + w * to.w)), abs = std::fabs(cosom);
        Arc r;
        r.near = cosom >= 0, r.bent = 1 - abs > 1e-6f;
        if (r.bent) {
            const float sinSqr = 1 - abs * abs;
            r.sinom = 1.0f / std::sqrt(sinSqr), r.omega = float(std::atan2(double(sinSqr * r.sinom), double(abs)));
        }
        return r;
    }
    Quat slerp(const Quat& to, float t) const { return slerp(to, t, arc(to)); }
    Quat slerp(const Quat& to, float t, const Arc& r) const {
        float a = 1 - t, b = t;
        if (r.bent) a = joml::sin((1 - t) * r.omega) * r.sinom, b = joml::sin(t * r.omega) * r.sinom;
        b = r.near ? b : -b;
        return {a * x + b * to.x, a * y + b * to.y, a * z + b * to.z, a * w + b * to.w};
    }
    Float3 rotate(const Float3& v) const {  // Quaternionf.transform
        const float xx = x * x, yy = y * y, zz = z * z, ww = w * w, xy = x * y, xz = x * z, yz = y * z, xw = x * w, zw = z * w, yw = y * w, k = 1 / (xx + yy + zz + ww);
        return {(xx - yy - zz + ww) * k * v[0] + (2 * (xy - zw) * k * v[1] + (2 * (xz + yw) * k) * v[2]), 2 * (xy + zw) * k * v[0] + ((yy - xx - zz + ww) * k * v[1] + (2 * (yz - xw) * k) * v[2]),
                2 * (xz - yw) * k * v[0] + (2 * (yz + xw) * k * v[1] + ((zz - xx - yy + ww) * k) * v[2])};
    }
};

struct Mat4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // m[열*4 + 행]

    // 열 하나(네 줄)를 한꺼번에 셈한다. 더하고 곱하는 차례는 JOML 그대로라 마지막 비트까지 같다
    __m128 column(int c) const { return _mm_loadu_ps(m + c * 4); }
    void set(int c, __m128 v) { _mm_storeu_ps(m + c * 4, v); }
    static __m128 times(__m128 column, float k) { return _mm_mul_ps(column, _mm_set1_ps(k)); }

    Mat4 operator*(const Mat4& r) const {
        const __m128 a = column(0), b = column(1), c = column(2), d = column(3);
        Mat4 o;
        for (int i = 0; i < 4; i++) o.set(i, _mm_add_ps(times(a, r.m[i * 4]), _mm_add_ps(times(b, r.m[i * 4 + 1]), _mm_add_ps(times(c, r.m[i * 4 + 2]), times(d, r.m[i * 4 + 3])))));
        return o;
    }
    Mat4& mul(const Mat4& r) { return *this = *this * r; }
    Mat4& translate(float x, float y, float z) {
        set(3, _mm_add_ps(times(column(0), x), _mm_add_ps(times(column(1), y), _mm_add_ps(times(column(2), z), column(3)))));
        return *this;
    }
    Mat4& scale(float x, float y, float z) {
        set(0, times(column(0), x)), set(1, times(column(1), y)), set(2, times(column(2), z));
        return *this;
    }
    Mat4& rotate(const Quat& q) { return turnBy(rotation(q)); }  // 아핀 행렬일 때의 순서
    Mat4& turnBy(const Mat4& r) {
        const __m128 a = column(0), b = column(1), c = column(2);
        for (int i = 0; i < 3; i++) set(i, _mm_add_ps(_mm_add_ps(times(a, r.m[i * 4]), times(b, r.m[i * 4 + 1])), times(c, r.m[i * 4 + 2])));
        return *this;
    }
    Mat4& rotateX(float r) { return turn(4, 8, r); }
    Mat4& rotateY(float r) { return turn(8, 0, r); }
    Mat4& rotateZ(float r) { return turn(0, 4, r); }

    Float3 point(const Float3& v) const {
        return {m[0] * v[0] + (m[4] * v[1] + (m[8] * v[2] + m[12])), m[1] * v[0] + (m[5] * v[1] + (m[9] * v[2] + m[13])), m[2] * v[0] + (m[6] * v[1] + (m[10] * v[2] + m[14]))};
    }
    Float3 direction(const Float3& v) const {
        return {m[0] * v[0] + (m[4] * v[1] + m[8] * v[2]), m[1] * v[0] + (m[5] * v[1] + m[9] * v[2]), m[2] * v[0] + (m[6] * v[1] + m[10] * v[2])};
    }

    static Mat4 rotation(const Quat& q) {
        const float w2 = q.w * q.w, x2 = q.x * q.x, y2 = q.y * q.y, z2 = q.z * q.z;
        const float zw = q.z * q.w, dzw = zw + zw, xy = q.x * q.y, dxy = xy + xy, xz = q.x * q.z, dxz = xz + xz;
        const float yw = q.y * q.w, dyw = yw + yw, yz = q.y * q.z, dyz = yz + yz, xw = q.x * q.w, dxw = xw + xw;
        Mat4 o;
        o.m[0] = w2 + x2 - z2 - y2, o.m[1] = dxy + dzw, o.m[2] = dxz - dyw;
        o.m[4] = -dzw + dxy, o.m[5] = y2 - z2 + w2 - x2, o.m[6] = dyz + dxw;
        o.m[8] = dyw + dxz, o.m[9] = dyz - dxw, o.m[10] = z2 - y2 - x2 + w2;
        return o;
    }
    // 바닐라 Projection: 깊이를 거꾸로 쓴다 (가까운 것이 1). near, far 는 보통 뜻으로 준다
    static Mat4 perspective(float fovDegrees, float aspect, float zNear, float zFar) {
        const float h = float(std::tan(double(fovDegrees * kDegToRad * 0.5f))), n = zFar, f = zNear;
        Mat4 o;
        o.m[0] = 1 / (h * aspect), o.m[5] = 1 / h, o.m[10] = f / (n - f), o.m[11] = -1, o.m[14] = f * n / (n - f), o.m[15] = 0;
        return o;
    }
    static Mat4 ortho(float width, float height, float zNear, float zFar, bool invertY) {
        const float l = 0, r = width, b = invertY ? height : 0, t = invertY ? 0 : height, n = zFar, f = zNear;
        Mat4 o;
        o.m[0] = 2 / (r - l), o.m[5] = 2 / (t - b), o.m[10] = 1 / (n - f), o.m[12] = (r + l) / (l - r), o.m[13] = (t + b) / (b - t), o.m[14] = n / (n - f);
        return o;
    }

private:
    Mat4& turn(int a, int b, float angle) {  // 두 축이 이루는 평면에서 돌린다
        const float s = joml::sin(angle), c = joml::cosFromSin(s, angle);
        const __m128 p = _mm_loadu_ps(m + a), q = _mm_loadu_ps(m + b);
        _mm_storeu_ps(m + a, _mm_add_ps(times(p, c), times(q, s))), _mm_storeu_ps(m + b, _mm_add_ps(times(p, -s), times(q, c)));
        return *this;
    }
};

}  // namespace mc
