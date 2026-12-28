#include "sight.h"
#include "entity_packets.h"

#include <algorithm>
#include <climits>

namespace mc {

void Sight::Timing::resetLevel() {
    // 차원을 바꿔도 클라이언트 시계와 부분 틱은 이어진다.
    target = 50;
    steps = 0;
    frozen = false;
    normal = true;
}

void Sight::Timing::set(const packet::TickingState& state) {
    // 정수 나노초를 거쳐야 소수 속도에서 틱 경계가 맞는다.
    const float rate = std::max(state.tickRate, 1.0f);
    const auto ns = rate >= 1 ? static_cast<std::int64_t>(1e9 / rate) : 0;
    target = std::max(50.0f, static_cast<float>(ns) / 1e6f);
    frozen = state.frozen;
}

void Sight::Timing::set(const packet::TickingStep& step) {
    steps = step.steps;
}

int Sight::Timing::advance(std::int64_t ms, bool gameTime) {
    if (!gameTime) return 0;
    deltaTicks = static_cast<float>(ms - last) / (normal ? target : 50.0f);
    last = ms;
    residual += deltaTicks;
    const int ticks = residual >= 2147483648.0f ? INT_MAX : static_cast<int>(residual);
    residual -= static_cast<float>(ticks);
    return std::min(ticks, 10); // 밀린 틱은 다음 프레임으로 넘기지 않는다.
}

bool Sight::Timing::tick() {
    normal = !frozen || steps > 0;
    if (steps > 0) --steps;
    return normal;
}

Sight::Timing::Result Sight::Timing::frame(std::int64_t ms) {
    const float real = static_cast<float>(ms - lastUi) / 50.0f;
    lastUi = ms;
    // DeltaTracker는 그린 뒤에 정지를 반영하지만 개체 판정은 이번 틱을 본다.
    const float world = frozenFrame ? 1.0f : residual;
    frozenFrame = !normal;
    return {residual, normal ? residual : world, world, deltaTicks, real > 7 ? 0.5f : real, normal ? residual : 1.0f};
}

}  // namespace mc
