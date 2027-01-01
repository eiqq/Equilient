#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>
#include "version.h"

namespace mc {

struct PhysicsVec { double x = 0, y = 0, z = 0; };
struct PhysicsBox { PhysicsVec min, max; };
class PlayerPhysics;
class Blocks;
class Registries;

struct PhysicsWorld {
    virtual ~PhysicsWorld() = default;
    virtual int block(int x, int y, int z) const = 0;
    virtual std::vector<PhysicsBox> entities(const PhysicsBox&) const { return {}; }
    // 블록 엔티티의 진행률에 따라 달라지는 월드 좌표 상자
    virtual std::vector<PhysicsBox> movingPiston(int, int, int) const { return {}; }
    virtual void beforeSend(PlayerPhysics&) const {}  // 엔티티와 좌표 송신 사이에 블록 엔티티도 움직인다
    virtual PhysicsBox border() const { return {{-29999984, -1e30, -29999984}, {29999984, 1e30, 29999984}}; }
    virtual bool loaded(int, int) const { return true; }  // 블록 x,z
    virtual int minY() const { return -64; }
    virtual bool fastLava() const { return false; }
#if MC >= 260400
    virtual bool swimmable(int fluid) const { return fluid == 1; }  // FluidTags.SWIMMABLE. 1 물, 2 용암
#endif
    virtual bool spinHit(const PhysicsBox&) const { return false; }
    virtual std::vector<PhysicsVec> pushers(const PhysicsBox&) const { return {}; }
};

class BlockPhysics {
public:
    explicit BlockPhysics(const std::filesystem::path& path = "data/block_physics.tsv");
    int size() const { return int(states.size()); }
    bool soulSpeed(int id) const;
    void retag(const Registries& registries, const Blocks& blocks);  // 서버가 준 태그로 바꾼다. 데이터팩이 오를 수 있는 블록을 더하기도 한다

private:
    friend struct PhysicsTick;
    struct State {
        int shape, alternate, flags;
        float friction, speed, jump;
        double bounce;
        int fluid;
        float height;
        int faces, facing;
        double stuckXZ, stuckY;
    };
    std::vector<State> states;
    std::vector<std::vector<PhysicsBox>> shapes;
    std::vector<std::vector<double>> stepPlanes;
};

struct PhysicsEvent {
    enum Kind { Input, StartSprint, StopSprint, StartFallFlying, Abilities, Status, Pos, Rot, PosRot };
    Kind kind;
    std::uint8_t input;
    bool flying;
    PhysicsVec position;
    float yaw, pitch;
    bool onGround, horizontalCollision;
};

class PlayerPhysics {
public:
    explicit PlayerPhysics(const BlockPhysics& table) : blocks(table) {}
    enum Key { Forward = 1, Backward = 2, Left = 4, Right = 8, Jump = 16, Shift = 32, Sprint = 64 };
    enum Pose { Standing = 0, FallFlying = 1, Swimming = 3, SpinAttack = 4, Crouching = 5 };

    // 달리기 보정만 내부에서 적용한다. 마법 부여·상태 효과에 의한 속도 변화는 반영해서 전달한다.
    struct Attributes {
        double movementSpeed = 0.1F, sneakingSpeed = 0.3, jumpStrength = 0.42F, stepHeight = 0.6;
        double gravity = 0.08, scale = 1, waterMovementEfficiency = 0, movementEfficiency = 0;
        double airDragModifier = 1, frictionModifier = 1, bounciness = 0;
    } attributes;
    struct Effects {
        int jumpBoost = 0, levitation = 0;  // 0 없음, 1부터 효과 레벨
        bool slowFalling = false, blindness = false, dolphinsGrace = false, weaving = false;
    } effects;

    PhysicsVec position, velocity;
    float yaw = 0, pitch = 0, flySpeed = 0.05F, useSpeed = 0.2F;
    int food = 20, sprintWindow = 7, pose = Standing, spinTicks = 0;
    bool mayFly = false, flying = false, spectator = false, alwaysFlies = false, autoJump = false;
    bool controlledCamera = true;
    bool passenger = false, driver = false, vehicleSprint = false;
    bool usingItem = false, canSprintUsingItem = false, glider = false, leatherBoots = false;
    bool onGround = false, horizontalCollision = false, verticalCollision = false, minorHorizontalCollision = false;
    bool sprinting = false, crouching = false, swimming = false, fallFlying = false, autoSpinAttack = false;
    bool inWater = false, inLava = false, underWater = false, inPowderSnow = false;
    double fallDistance = 0;
#if MC >= 260400
    double landed = 0;    // 이번 틱에 Block.fallOn 에 넘긴 낙하 거리
    float waterTop = 0;   // 몸이 닿은 물의 윗면 (Entity.doWaterSplashEffect)
#endif

    PhysicsBox bounds() const;
    bool eyeInWater() const { return eyesWet; }
    bool shiftDown() const { return (input & Shift) != 0; }
    void hold(std::uint8_t keys) { input = keys; }  // 셈하지 않고 누른 것만 (다시 보기)
    void addVelocity(PhysicsVec delta);
    void fireworkBoost();
    // 아이템 사용이 성립한 순간에 호출한다. 회전 자세 플래그는 서버 동기화 값이다.
    void riptide(const PhysicsWorld& world, float strength);
    bool climbing(const PhysicsWorld& world);
    void push(const PhysicsWorld& world, double otherX, double otherZ);
    void displace(const PhysicsWorld& world, PhysicsVec delta, bool piston = false);
    bool supportedBy(int x, int y, int z) const { return supported && supportX == x && supportY == y && supportZ == z; }
    bool supportingBlock(int& x, int& y, int& z) const {
        if (!supported) return false;
        x = supportX, y = supportY, z = supportZ;
        return true;
    }
    std::vector<PhysicsBox> around(const PhysicsWorld& world, double reach) const;  // 이만큼 안에서 부딪히는 상자 (CollisionGetter.getCollisions)
    std::vector<PhysicsEvent> tick(const PhysicsWorld& world, std::uint8_t keys);

    std::uint8_t sentKeys() const { return lastInput; }
    void restoreReports(std::uint8_t keys, bool sprint) { lastInput = keys, lastSprint = sprint; }
    void ridingFluids(bool water, bool lava, bool wet) {
        underWater = eyesWet, eyesWet = wet, inWater = water, inLava = lava;
    }

private:
    friend struct PhysicsTick;
    const BlockPhysics& blocks;
    PhysicsVec stuck, lastPosition, spinStart;
    bool spinLift = false;
    float lastYaw = 0, lastPitch = 0;
    int reminder = 0, jumpDelay = 0, sprintTrigger = 0, flightTrigger = 0, autoJumpTime = 0;
    std::uint8_t input = 0, lastInput = 0;
    bool lastGround = false, lastCollision = false, lastSprint = false, autoJumpEnabled = true;
    bool eyesWet = false, firstTick = true, supported = false, groundWithoutBlock = false;
#if MC >= 260400
    bool eyesHot = false;  // 눈이 용암에 잠겼다
    double lifted = 0;     // 틱 밖에서 밀려 움직인 높이 (급류, 셜커). 다음 틱의 낙하 거리에 함께 센다
#endif
    int supportX = 0, supportY = 0, supportZ = 0;
};

}  // namespace mc
