#include "sight.h"

#include <algorithm>

namespace mc {

void Sight::PlayerState::respawn() {
    // 차원을 건너면 화면을 덮던 차원문 농도 두 값만 새 몸에 넘긴다.
    PlayerState next;
    next.portalOld = portalOld;
    next.portal = portal;
    *this = next;
}

bool Sight::PlayerState::updatePortal(const PlayerInput& in) {
    // 직전 이동 때 닿은 블록을 aiStep의 전환·대기 시간 처리보다 먼저 반영한다.
    if (in.inPortal) {
        if (portalCooldown > 0) portalCooldown = 10;
        else pendingPortal = true;
    }
    // 월드 로딩 화면에서는 이전 농도까지 유지한다. 회전은 계속된다.
    portalPitch = 0;
    trigger = false;
    const bool touching = !in.loading && pendingPortal;
    if (!in.loading) {
        portalOld = portal;
        if (pendingPortal) {
            trigger = portal == 0;
            if (trigger && in.random) portalPitch = in.random->nextFloat() * 0.4f + 0.8f;
            portal = std::min(1.0f, portal + 0.0125f);
            pendingPortal = false;
        } else if (portal > 0) portal = std::max(0.0f, portal - 0.05f);
        if (portalCooldown > 0) --portalCooldown;
    }
    return touching;
}

void Sight::PlayerState::tick(const PlayerInput& in, float nausea) {
    if (in.sleeping) sleepTimer = std::min(100, sleepTimer + 1);
    else if (sleepTimer > 0 && ++sleepTimer >= 110) sleepTimer = 0;
    if (!in.portalProcessed) updatePortal(in);
    if (portal > 0 || nausea > 0) {
        spinSpeed = (portal * 20 + nausea * 7) / (portal + nausea);
        spinTime += spinSpeed;
    } else spinSpeed = 0;

    // 눈이 물 밖으로 나오면 시야만 즉시 초기화하고 적응 시간은 서서히 줄인다.
    if (in.eyeInWater) {
        waterTicks = std::min(600, waterTicks + (in.spectator ? 10 : 1));
        const float a = std::min(1.0f, float(waterTicks) / 100);
        const float b = float(std::max(0, waterTicks - 100)) / 500;
        waterVision = a * 0.6f + b * 0.39999998f;
    } else {
        waterTicks = std::max(0, waterTicks - 10);
        waterVision = 0;
    }
    invisible = in.invisible;
    frozen = float(std::min(in.frozenTicks, 140)) / 140;
    // 비네트의 시간 보간은 Hud::tick에서 한 번만 한다.
    const float v = float(std::max(in.blockLight, in.skyLight - in.skyDarken)) / 15;
    brightness = mth::lerp(in.ambientLight, v / (4 - 3 * v), 1.0f);
}

}  // namespace mc
