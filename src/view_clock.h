#pragma once
// 화면과 카메라의 시계 (초). 영상을 뽑는 동안에는 멈춰 있다가 한 장을 적을 때마다 그 장의 길이만큼만 간다 (film.h)
//   뒤로 가지 않는다: 놓은 뒤에는 섰던 데서 이어서 간다
#include <chrono>
#include <optional>

namespace mc {

struct ViewClock {
    static double real() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    static double now() { return held ? *held : real() + shift; }
    static void hold() { held = now(); }
    static void release() { if (held) shift = *held - real(), held.reset(); }
    static void step(double seconds) { if (held) *held += seconds; }

private:
    static inline std::optional<double> held;
    static inline double shift = 0;
};

}  // namespace mc
