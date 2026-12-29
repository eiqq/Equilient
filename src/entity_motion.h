#pragma once

#include "entities.h"
#include "blocks.h"

namespace mc {

void simulate(Entity& entity, const MotionContext& context);
Double3 riderPosition(const Entity& vehicle, const Entity& rider, std::size_t seat);

namespace motion {
template <class T> T value(const Entity& e, int field, T fallback = {}) {
    const auto* v = e.get<T>(field);
    return v ? *v : fallback;
}

bool noGravity(const Entity&);
Double3 shapeOffset(const BlockFacts&, Int3 cell);
void move(Entity&, const MotionContext&, Double3 amount, double stepHeight = 0);
int under(const Entity&, const MotionContext&, float offset);
void checkSupport(Entity&, const MotionContext&, const Double3* moved = nullptr);
void inside(Entity&, const MotionContext&, Double3 from, const Double3& wanted);
inline void inside(Entity& e, const MotionContext& c) { inside(e, c, e.pos, {}); }
bool noCollision(const Entity&, const MotionContext&, const Double3& position);
bool isFree(const Entity&, const MotionContext&, const Double3& position);  // 막힌 것도 액체도 없다
void updateFluids(Entity&, const MotionContext&);
double atan2(double y, double x);

bool isMob(const Entity&);
bool pickable(const Entity&);
bool pushedByFluid(const Entity&);
float maxHeadYaw(const Entity&);
EntitySize size(const Entity&);
void mountRider(Entity& rider, const Entity& vehicle);
void placeRider(Entity& rider, const Entity& vehicle, std::size_t seat);
void tickRiding(Entity&);
void turnBody(Entity&, const MotionContext&);
bool vehicle(Entity&, const MotionContext&);
bool canSprint(const Entity&);
void striderCold(Entity&, const MotionContext&);
bool controlled(const Entity&, const Entities&);
void vehicleMotion(Entity&, const Double3&);
void sendVehicle(const Entity&, const MotionContext&);
void rideInput(Entity&, const MotionContext&);
packet::MoveMinecart::Step minecartAt(const Entity&, float partial);
bool projectile(Entity&, const MotionContext&);
void syncRandom(LegacyRandom&, const Entity&, const MotionContext&);
void projectileVelocity(Entity&);
void projectileData(Entity&, int field);
}  // namespace motion
}  // namespace mc
