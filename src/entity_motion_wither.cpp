#include "entity_motion.h"

#include <algorithm>

namespace mc {
void tickGuardian(Entity& e, const Entities& entities) {
    static const int targetField = entityField("Guardian.DATA_ID_ATTACK_TARGET"), moving = entityField("Guardian.DATA_ID_MOVING");
    static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
    if (e.age == 1) e.guardianTail = LegacyRandom(e.random).nextFloat();
    if (motion::value<float>(e, health, 1) <= 0) return;
    // 울음과 물거품이 가시 길이, 땅에서 튀어 오르는 방향과 같은 난수열을 쓴다.
    e.random.nextInt(1000);
    if (!e.inWater) e.guardianSpikes = e.random.nextFloat();
    else if (motion::value<bool>(e, moving)) for (int i = 0; i < 6; ++i) e.random.nextDouble();
    const int id = motion::value<int>(e, targetField);
    if (e.guardianTarget != id) e.guardianTime = 0, e.guardianTarget = id;
    if (id) {
        const int duration = entityType(e.type).name == "minecraft:elder_guardian" ? 60 : 80;
        e.guardianTime = std::min(e.guardianTime + 1, duration);
        if (const auto* target = entities.find(id); target && target->get<float>(health)) {
            const auto size = motion::size(*target);
            const double dy = target->pos[1] - (e.pos[1] + motion::size(e).eyeHeight);
            const double x = target->pos[0] - e.pos[0], z = target->pos[2] - e.pos[2];
            const double y = dy + (target->eyeBeforeScale < 0 ? size.eyeHeight : target->eyeBeforeScale);
            const double horizontal = std::sqrt(x*x + z*z);
            if (std::abs(z) > 1e-5f || std::abs(x) > 1e-5f) {
                const float yaw = float(motion::atan2(z, x) * 180.f / kPi) - 90;
                e.headYRot += std::clamp(mth::wrapDegrees(yaw - e.headYRot), -90.f, 90.f);
            }
            e.xRot = horizontal > 1e-5f || std::abs(y) > 1e-5f ? float(-motion::atan2(y, horizontal) * 180.f / kPi) : 0;
            const double h = dy + size.height * .5, length = std::sqrt(x*x + h*h + z*z);
            const double charge = float(e.guardianTime) / float(duration);
            for (double d = e.random.nextDouble(); d < length; d += 1.8 - charge + e.random.nextDouble() * (1.7 - charge)) {}
        }
    }
    if (!e.inWater && e.onGround) {
        e.motion[0] += (e.random.nextFloat() * 2 - 1) * .4f;
        e.motion[1] += .5;
        e.motion[2] += (e.random.nextFloat() * 2 - 1) * .4f;
        e.yRot = e.random.nextFloat() * 360;
        e.onGround = false;
    }
    if (id) e.yRot = e.headYRot;
}

void tickWitherHeads(Entity& e, const Entities& entities) {
    static const int kTargets[] = {entityField("WitherBoss.DATA_TARGET_B"), entityField("WitherBoss.DATA_TARGET_C")};
    auto toward = [](float& angle, float target, float limit) {
        angle += std::clamp(mth::wrapDegrees(target - angle), -limit, limit);
    };
    for (int side = 0; side < 2; ++side) {
        const int id = motion::value<int>(e, kTargets[side]);
        const Entity* target = id > 0 ? entities.find(id) : nullptr;
        float yaw = e.bodyYRot;
        if (target) {
            // 옆머리는 각자 다른 위치에서 대상을 본다.
            const float angle = (yaw + 180.f * float(side)) * kDegToRad;
            const float scale = e.scale();
            const double x = target->pos[0] - (e.pos[0] + mth::cos(angle) * 1.3 * scale);
            const float eye = target->eyeBeforeScale < 0 ? motion::size(*target).eyeHeight : target->eyeBeforeScale;
            const double y = target->pos[1] + eye - (e.pos[1] + 2.2f * scale);
            const double z = target->pos[2] - (e.pos[2] + mth::sin(angle) * 1.3 * scale);
            yaw = float(motion::atan2(z, x) * 180.f / kPi) - 90;
            toward(e.witherHeads[side], -float(motion::atan2(y, std::sqrt(x*x + z*z))) * (180.f / kPi), 40);
        }
        toward(e.witherHeads[side + 2], yaw, 10);
    }
}
} // namespace mc
