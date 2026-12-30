#pragma once
// 월드 경계의 크기와 움직임 (WorldBorder)
#include "bytes.h"

namespace mc {

class WorldBorder {
public:
    double centerX = 0, centerZ = 0;
    int warningBlocks = 5, warningTime = 300;

    bool handle(int packet, Reader r);  // 게임 단계 패킷. 경계에 관한 것이 아니면 거짓
    void tick();
    float warning(double x, double z) const;
    std::array<double, 4> edges(float partial) const;  // 서, 동, 북, 남
    double width() const { return size; }
    double nextWidth() const { return to; }             // 움직이는 중이면 닿을 크기, 아니면 지금 크기
    std::int64_t ticksLeft() const { return left; }
    int color() const { return duration == 0 ? 2138367 : to < from ? 16724016 : 4259712; }  // 멈춤, 줄어듦, 커짐

private:
    double from = 5.999997E7, to = 5.999997E7, size = 5.999997E7, previous = 5.999997E7, maxSize = 2.9999984E7;
    std::int64_t duration = 0, left = 0;  // 틱

    void resize(double value) { from = to = size = previous = value, duration = left = 0; }
    void resize(double oldSize, double newSize, std::int64_t ticks);
};

}  // namespace mc
