#include "entity_motion.h"
#include "gen/packet_ids.h"
#include "inventory.h"
#include "physics.h"

#include <algorithm>
#include <climits>
#include <cmath>

float mc::Entity::paddle(int i, float t) const {
    static const int fields[] = {entityField("AbstractBoat.DATA_ID_PADDLE_LEFT"), entityField("AbstractBoat.DATA_ID_PADDLE_RIGHT")};
    if (i < 0 || i >= 2 || passengers.empty() || !mc::motion::value<bool>(*this, fields[i])) return 0;
    return mth::clampedLerp(t, paddlePositions[i] - kPi / 8, paddlePositions[i]);
}

float mc::Entity::bubble(float t) const {
    return mth::lerp(t, oldBubbleAngle, bubbleAngle);
}

namespace mc::motion {

packet::MoveMinecart::Step minecartAt(const Entity& e, float partial) {
    if (!e.cart || e.cart->current.empty()) return {e.at(partial), e.motion, e.yaw(partial), e.pitch(partial), 0};
    const CartMotion& cart = *e.cart;
    // 구간 누적은 float, 전체 가중치는 double이다.
    const double target = ((float(3 - cart.delay) + partial) / 3.0f) * cart.weight;
    float sum = 0, t = 1;
    std::size_t i = 0;
    for (; i < cart.current.size(); ++i) {
        const float w = cart.current[i].weight;
        if (w <= 0) continue;
        sum += w;
        if (sum >= target) {
            t = float((target - (sum - w)) / w);
            break;
        }
    }
    if (i == cart.current.size()) --i;
    const auto& a = i ? cart.current[i - 1] : cart.old;
    const auto& b = cart.current[i];
    packet::MoveMinecart::Step s;
    for (std::size_t k = 0; k < 3; ++k) {
        s.position[k] = mth::lerp(double(t), a.position[k], b.position[k]);
        s.movement[k] = mth::lerp(double(t), a.movement[k], b.movement[k]);
    }
    s.yRot = mth::rotLerp(t, a.yRot, b.yRot);
    s.xRot = mth::rotLerp(t, a.xRot, b.xRot);
    return s;
}

namespace {

bool boatType(std::string_view name) {
    return name.find("_boat") != name.npos || name.find("_raft") != name.npos;
}

bool camelType(std::string_view name) {
    return name == "minecraft:camel" || name == "minecraft:camel_husk";
}

bool nautilusType(std::string_view name) {
    return name == "minecraft:nautilus" || name == "minecraft:zombie_nautilus";
}

struct MountDefaults {
    std::string_view name;
    double speed, jump, step;
    bool floats;
};

// EntityMotion.VehicleTests.defaults에서 서버가 보내지 않은 능력치의 기본값을 뽑았다.
constexpr MountDefaults mounts[] = {
    {"minecraft:horse", 0.22499999403953552, 0.7, 1.0, true},
    {"minecraft:skeleton_horse", 0.20000000298023224, 0.7, 1.0, false},
    {"minecraft:zombie_horse", 0.22499999403953552, 0.7, 1.0, true},
    {"minecraft:donkey", 0.17499999701976776, 0.5, 1.0, true},
    {"minecraft:mule", 0.17499999701976776, 0.5, 1.0, true},
    {"minecraft:pig", 0.25, 0.41999998688697815, 0.6, false},
    {"minecraft:strider", 0.17499999701976776, 0.41999998688697815, 0.6, false},
    {"minecraft:camel", 0.09000000357627869, 0.41999998688697815, 1.5, true},
    {"minecraft:camel_husk", 0.09000000357627869, 0.41999998688697815, 1.5, true},
    {"minecraft:nautilus", 1.0, 0.41999998688697815, 0.6, false},
    {"minecraft:zombie_nautilus", 1.100000023841858, 0.41999998688697815, 0.6, false},
};
constexpr double ghastSpeed = 0.05, ghastStep = 0.6;

const MountDefaults* mountDefaults(std::string_view name) {
    for (const auto& m : mounts) if (m.name == name) return &m;
    return nullptr;
}

bool steered(std::string_view name) {
    return name == "minecraft:pig" || name == "minecraft:strider";
}

bool holding(const Entity& driver, const Entities& entities, std::string_view item) {
    if (driver.id == entities.playerId && entities.context.inventory) {
        const auto& inv = *entities.context.inventory;
        return (!inv.hand().empty() && inv.hand().item == item) || (!inv.hand(1).empty() && inv.hand(1).item == item);
    }
    for (const char* hand : {"mainhand", "offhand"}) {
        const auto i = driver.equipment.find(hand);
        if (i != driver.equipment.end() && !i->second.empty() && i->second.item == item) return true;
    }
    return false;
}

bool validGear(const Entity& e, const Registries& reg, std::string_view name) {
    const bool ghast = name == "minecraft:happy_ghast";
    const char* slot = ghast ? "body" : "saddle";
    const auto it = e.equipment.find(slot);
    if (it == e.equipment.end() || it->second.empty()) return false;
    const Nbt* eq = it->second.component("minecraft:equippable");
    if (!eq || eq->string("slot") != slot) return false;
    if (const Nbt* allowed = eq->find("allowed_entities")) {
        if (allowed->type == Nbt::String && allowed->text != name) {
            if (allowed->text.empty() || allowed->text[0] != '#') return false;
            const auto* tag = reg.tag("minecraft:entity_type", std::string_view(allowed->text).substr(1));
            if (tag ? !tag->count(e.type) : allowed->text != (ghast ? "#minecraft:can_equip_harness" : "#minecraft:can_equip_saddle")) return false;
        }
        if (allowed->type == Nbt::List && std::none_of(allowed->list.begin(), allowed->list.end(), [&](const Nbt& v) { return v.text == name; })) return false;
    }
    return true;
}

bool canDrive(const Entity& e, const Entity& driver, const Entities& entities, std::string_view name) {
    // 충돌과 패킷에서도 검사하므로 안장·마구의 유효성만 기억한다.
    const auto& reg = entities.registry();
    if (e.mountLooks != e.looks || e.mountTags != reg.tagRevision) {
        e.canEquipMount = validGear(e, reg, name);
        e.mountLooks = e.looks, e.mountTags = reg.tagRevision;
    }
    if (!e.canEquipMount) return false;
    if (name == "minecraft:horse" || name == "minecraft:skeleton_horse" || name == "minecraft:zombie_horse") return true;
    static const int baby = entityField("AgeableMob.DATA_BABY_ID"), flags = entityField("AbstractHorse.DATA_ID_FLAGS");
    static const int health = entityField("LivingEntity.DATA_HEALTH_ID"), still = entityField("HappyGhast.STAYS_STILL");
    if (value<bool>(e, baby) || value<float>(e, health) <= 0) return false;
    if (name == "minecraft:happy_ghast") return !value<bool>(e, still);
    if (steered(name)) return holding(driver, entities, name == "minecraft:pig" ? "minecraft:carrot_on_a_stick" : "minecraft:warped_fungus_on_a_stick");
    if (nautilusType(name)) return (value<int>(e, entityField("TamableAnimal.DATA_FLAGS_ID")) & 4) != 0;
    return camelType(name) || (value<int>(e, flags) & 2);
}

template<class T> void update(Entity& e, int field, T v) {
    if (const T* p = e.get<T>(field); p && *p != v) {
        e.data[std::size_t(field)] = std::move(v);
        ++e.revision;
    }
}

void tickDamage(Entity& e) {
    static const int hurt = entityField("VehicleEntity.DATA_ID_HURT"), damage = entityField("VehicleEntity.DATA_ID_DAMAGE");
    if (const int h = value<int>(e, hurt); h > 0) update(e, hurt, h - 1);
    if (const float d = value<float>(e, damage); d > 0) update(e, damage, d - 1);
}

void tickCart(Entity& e, const MotionContext& c) {
    tickDamage(e);
    e.rotateWithCart = c.newMinecarts && c.rotateWithMinecart;
    if (!c.newMinecarts) {
        if (!e.glide.active()) {
            e.xRot = std::fmod(e.xRot, 360.0f);
            e.yRot = std::fmod(e.yRot, 360.0f);
        }
        return;
    }
    CartMotion& cart = *e.cart;
    if (--cart.delay <= 0) {
        cart.old = {e.pos, e.motion, e.yRot, e.xRot, 0};
        cart.current.clear();
        cart.current.swap(cart.pending);
        cart.weight = 0;
        for (const auto& s : cart.current) cart.weight += s.weight;
        cart.delay = cart.weight == 0 ? 0 : 3;
    }
    if (!cart.current.empty()) {
        const auto s = minecartAt(e, 1);
        e.pos = s.position, e.motion = s.movement, e.yRot = s.yRot, e.xRot = s.xRot;
        const double x = e.pos[0] - e.old[0], y = e.pos[1] - e.old[1], z = e.pos[2] - e.old[2];
        if (std::sqrt(x*x + y*y + z*z) > 0.01 && entityType(e.type).name == "minecraft:minecart")
            e.cartRotation = std::fmod(e.cartRotation + float(std::fmod(double(e.yRot) - e.oldYRot, 360.0)), 360.0f);
    }
    if (c.blocks) {
        auto rail = [&](int y) {
            const auto& name = c.blocks->type(c.block(mth::floor(e.pos[0]), y, mth::floor(e.pos[2]))).name;
            return name == "minecraft:rail" || name == "minecraft:powered_rail" || name == "minecraft:activator_rail" || name == "minecraft:detector_rail";
        };
        e.onRails = rail(mth::floor(e.pos[1] - 0.1 - 1e-5f)) || rail(mth::floor(e.pos[1]));
    }
}

enum BoatStatus { InWater, UnderWater, UnderFlowing, OnLand, InAir };

struct Hull {
    const MotionContext& c;
    double y, top, x0, x1, z0, z1;
    float height;
    int minX, maxX, minZ, maxZ;
    double waterLevel = -1e300;
    float friction = 0;

    Hull(const Entity& e, const MotionContext& context) : c(context) {
        const auto dim = size(e);
        const double w = dim.width / 2;
        y = e.pos[1], height = dim.height, top = y + height;
        x0 = e.pos[0] - w, x1 = e.pos[0] + w;
        z0 = e.pos[2] - w, z1 = e.pos[2] + w;
        minX = mth::floor(x0), maxX = int(std::ceil(x1));
        minZ = mth::floor(z0), maxZ = int(std::ceil(z1));
    }

    float depth(int x, int h, int z, const BlockFacts& state) const {
        return (*c.blocks)[c.block(x, h + 1, z)].fluid == Fluid::Water ? 1.0f : state.fluidHeight;
    }

    float surface(double lastYd) const {
        const int end = int(std::ceil(top - lastYd));
        for (int h = mth::floor(top); h < end; ++h) {
            float level = 0;
            for (int x = minX; x < maxX && level < 1; ++x)
                for (int z = minZ; z < maxZ && level < 1; ++z) {
                    const auto& f = (*c.blocks)[c.block(x, h, z)];
                    if (f.fluid == Fluid::Water) level = std::max(level, depth(x, h, z, f));
                }
            if (level < 1) return float(h) + level;
        }
        return float(end + 1);
    }

    float groundFriction() const {
        float total = 0;
        int count = 0;
        const int begin = mth::floor(y - 0.001) - 1, end = int(std::ceil(y)) + 1;
        for (int x = minX - 1; x <= maxX; ++x)
            for (int z = minZ - 1; z <= maxZ; ++z) {
                const int edges = int(x < minX || x == maxX) + int(z < minZ || z == maxZ);
                if (edges == 2) continue;
                for (int h = begin + edges; h < end - edges; ++h) {
                    const int id = c.block(x, h, z);
                    if (c.blocks->type(id).name == "minecraft:lily_pad") continue;
                    for (const auto& box : c.blocks->shape((*c.blocks)[id].collision)) {
                        if (box.min[0]+x >= x1-1e-7 || box.max[0]+x <= x0+1e-7 || box.min[2]+z >= z1-1e-7 || box.max[2]+z <= z0+1e-7 ||
                            box.min[1]+h >= y-1e-7 || box.max[1]+h <= y-0.001+1e-7) continue;
                        total += c.blocks->type(id).friction;
                        ++count;
                        break;
                    }
                }
            }
        return count ? total / float(count) : 0;
    }

    BoatStatus status() {
        if (!c.blocks) return InAir;
        bool submerged = false;
        for (int x = minX; x < maxX; ++x)
            for (int h = mth::floor(top); h < top + 0.001; ++h)
                for (int z = minZ; z < maxZ; ++z) {
                    const auto& f = (*c.blocks)[c.block(x, h, z)];
                    if (f.fluid == Fluid::Water && top + 0.001 < float(h) + depth(x, h, z, f)) {
                        if (!f.is(BlockFacts::FluidSource)) return UnderFlowing;
                        submerged = true;
                    }
                }
        if (submerged) return UnderWater;
        for (int x = minX; x < maxX; ++x)
            for (int h = mth::floor(y); h < y + 0.001; ++h)
                for (int z = minZ; z < maxZ; ++z) {
                    const auto& f = (*c.blocks)[c.block(x, h, z)];
                    if (f.fluid == Fluid::Water) waterLevel = std::max(waterLevel, double(float(h) + depth(x, h, z, f)));
                }
        if (y < waterLevel) return InWater;
        friction = groundFriction();
        return friction > 0 ? OnLand : InAir;
    }
};

void floatBoat(Entity& e, Hull& hull, int previous) {
    const int status = e.boatStatus;
    if (previous == InAir && status != InAir && status != OnLand) {
        const double target = hull.surface(e.lastYd) - hull.height + 0.101;
        if (noCollision(e, hull.c, {e.pos[0], target, e.pos[2]})) {
            e.pos[1] = target;
            e.motion[1] *= 0;
            e.lastYd = 0;
        }
        e.boatStatus = InWater;
        return;
    }
    double gravity = noGravity(e) ? -0.0 : -0.04;
    double lift = 0;
    float drag = 0.9f;
    if (status == InWater) lift = (hull.waterLevel - hull.y) / hull.height;
    else if (status == UnderFlowing) gravity = -7e-4;
    else if (status == UnderWater) lift = 0.01f, drag = 0.45f;
    else if (status == OnLand) drag = hull.friction;
    e.motion[0] *= drag, e.motion[1] += gravity, e.motion[2] *= drag;
    e.deltaRotation *= drag;
    if (lift > 0) e.motion[1] = (e.motion[1] + lift * (0.04 / 0.65)) * 0.75;
}

void tickBoat(Entity& e, const MotionContext& c, const Entity* player) {
    static const int paddle[] = {entityField("AbstractBoat.DATA_ID_PADDLE_LEFT"), entityField("AbstractBoat.DATA_ID_PADDLE_RIGHT")};
    static const int bubble = entityField("AbstractBoat.DATA_ID_BUBBLE_TIME");
    const int previous = e.boatStatus;
    Hull hull(e, c);
    e.boatStatus = hull.status();
    tickDamage(e);
    updateFluids(e, c);
    if (player && player->id == c.entities.playerId) {
        floatBoat(e, hull, previous);
        // 입력은 배가 움직인 다음 승객의 rideTick에서 읽는다.
        const bool left = (e.ridingKeys & PlayerPhysics::Left) != 0, right = (e.ridingKeys & PlayerPhysics::Right) != 0;
        const bool forward = (e.ridingKeys & PlayerPhysics::Forward) != 0, back = (e.ridingKeys & PlayerPhysics::Backward) != 0;
        if (left) --e.deltaRotation;
        if (right) ++e.deltaRotation;
        float a = right != left && !forward && !back ? 0.005f : 0;
        e.yRot += e.deltaRotation;
        if (forward) a += 0.04f;
        if (back) a -= 0.005f;
        e.motion[0] += mth::sin(-e.yRot * kDegToRad) * a;
        e.motion[1] += 0.0;  // Vec3.add가 수면 진입 때 생긴 -0을 +0으로 바꾼다.
        e.motion[2] += mth::cos(e.yRot * kDegToRad) * a;
        const bool l = (right && !left) || forward, r = (left && !right) || forward;
        update(e, paddle[0], l);
        update(e, paddle[1], r);
        if (c.send) c.send(packets::play_out::PADDLE_BOAT, Writer().boolean(l).boolean(r).data);
        if constexpr (MC < 260400) e.lastYd = e.stuck == Double3{} ? e.motion[1] : 0;  // 거미줄에서는 move 가 먼저 속도를 지운다
        const Double3 from = e.pos, wanted = e.motion;
        move(e, c, e.motion);
        if constexpr (MC >= 260400) e.lastYd = e.motion[1];  // 26.4 부터 부딪힌 뒤의 속도를 적는다
        inside(e, c, from, wanted);
    } else {
        e.motion = {};
        e.deltaRotation = 0;
        inside(e, c, e.old, {});
    }
    inside(e, c, e.old, {});  // AbstractBoat.tick 은 두 번 부른다
    e.bubbleMultiplier = std::clamp(e.bubbleMultiplier + (value<int>(e, bubble) > 0 ? 0.05f : -0.1f), 0.0f, 1.0f);
    e.oldBubbleAngle = e.bubbleAngle;
    e.bubbleAngle = 10 * float(std::sin(0.5 * e.age)) * e.bubbleMultiplier;
    for (int i = 0; i < 2; ++i)
        e.paddlePositions[i] = player && value<bool>(e, paddle[i]) ? e.paddlePositions[i] + kPi / 8 : 0;
}

int horseFlags() {
    static const int flags = entityField("AbstractHorse.DATA_ID_FLAGS");
    return flags;
}

bool restingCamel(const Entity& e) {
    const auto start = value<std::int64_t>(e, entityField("Camel.LAST_POSE_CHANGE_TICK"));
    return start < 0 || e.gameTime - start < 52;
}

void chargeJump(Entity& e, const MotionContext& c, std::string_view name) {
    const bool camel = camelType(name), nautilus = nautilusType(name);
    const bool jump = (c.keys & PlayerPhysics::Jump) != 0;
    if (e.dashCooldown || (camel && restingCamel(e))) {
        e.jumpScale = 0;
    } else {
        if (e.jumpTicks < 0 && ++e.jumpTicks == 0) e.jumpScale = 0;
        if (e.jumpDown && !jump) {
            e.jumpTicks = -10;
            const int amount = mth::floor(e.jumpScale * 100);
            if (!camel || e.onGround) {
                e.allowStandSliding = !nautilus;
                static const int mobFlags = entityField("Mob.DATA_MOB_FLAGS_ID");
                if (!camel && !nautilus && !(value<int>(e, mobFlags) & 1)) {
                    e.standCounter = 20;
                    update(e, horseFlags(), (value<int>(e, horseFlags()) & ~16) | 32);
                }
                e.pendingJump = amount >= 90 ? 1.0f : 0.4f + 0.4f * float(amount) / 90;
            }
            if (c.send) c.send(packets::play_out::PLAYER_COMMAND, Writer().varint(c.entities.playerId).varint(3).varint(amount).data);
        } else if (!e.jumpDown && jump) {
            e.jumpTicks = 0, e.jumpScale = 0;
        } else if (e.jumpDown) {
            ++e.jumpTicks;
            e.jumpScale = e.jumpTicks < 10 ? float(e.jumpTicks) * 0.1f : 0.8f + 2.0f / float(e.jumpTicks - 9) * 0.1f;
        }
    }
    e.jumpDown = jump;
}

// 키 입력은 정규화한 뒤 정사각형 범위까지 넓힌다.
void riderInput(std::uint8_t keys, float& x, float& z) {
    x = float((keys & PlayerPhysics::Left) != 0) - float((keys & PlayerPhysics::Right) != 0);
    z = float((keys & PlayerPhysics::Forward) != 0) - float((keys & PlayerPhysics::Backward) != 0);
    const float d = std::sqrt(x*x + z*z);
    if (d == 0) return;
    x = x / d * 0.98f, z = z / d * 0.98f;
    const float len = std::sqrt(x*x + z*z), inv = 1 / len;
    x *= inv, z *= inv;
    const float slope = std::min(std::abs(x), std::abs(z)) / std::max(std::abs(x), std::abs(z));
    const float gain = std::min(len * std::sqrt(1 + slope*slope), 1.0f);
    x *= gain, z *= gain;
}

float friction(float factor, float modifier) {
    return std::clamp(1 - (1 - factor) * modifier, 0.0f, 1.0f);
}

void lookInput(float pitch, float& y, float& z) {
    if (z == 0) return;
    const float direction = z < 0 ? -0.5f : 1.0f;
    y = -mth::sin(pitch * kDegToRad) * direction;
    z = mth::cos(pitch * kDegToRad) * direction;
}

void accelerate(Entity& e, double x, double y, double z, float speed, float s, float co) {
    const double d = x*x + y*y + z*z;
    if (d < 1e-7) return;
    const double len = d > 1 ? std::sqrt(d) : 1;
    const double ax = x / len * speed, az = z / len * speed;
    e.motion[0] += ax * co - az * s;
    e.motion[1] += y / len * speed;
    e.motion[2] += az * co + ax * s;
}

void tickGhast(Entity& e, const MotionContext& c, const Entity& driver) {
    const float yaw = e.yRot + mth::wrapDegrees(driver.yRot - e.yRot) * 0.08f;
    e.oldYRot = e.bodyYRot = e.headYRot = yaw;
    e.yRot = std::fmod(yaw, 360.0f);
    e.xRot = std::fmod(driver.xRot * 0.5f, 360.0f);
    if (driver.id != c.entities.playerId) { e.motion = {}; return; }
    float x = 0, y = 0, z = 0;
    riderInput(e.ridingKeys, x, z);
    lookInput(driver.xRot, y, z);
    if (e.ridingKeys & PlayerPhysics::Jump) y += 0.5f;
    static const std::string flying = "minecraft:flying_speed", step = "minecraft:step_height";
    const double speed = e.attribute(flying, ghastSpeed), factor = 3.9f * speed;
    accelerate(e, x * factor, y * factor, z * factor, float(speed) * 5 / 3, mth::sin(e.yRot * kDegToRad), mth::cos(e.yRot * kDegToRad));
    const Double3 from = e.pos, wanted = e.motion;
    move(e, c, e.motion, float(e.attribute(step, ghastStep)));
    const float wet = MC >= 260400 && e.inLava ? 0.5f : 0.8f;  // 물과 용암에 함께 잠기면 26.4 는 더 뻑뻑한 쪽 (EntityFluidInteraction.getDrag)
    for (auto& v : e.motion) v *= e.inWater ? wet : e.inLava ? 0.5f : 0.91f;
    inside(e, c, from, wanted);
}

float steeringSpeed(const Entity& e, bool strider, double speed) {
    static const int pigTime = entityField("Pig.DATA_BOOST_TIME"), striderTime = entityField("Strider.DATA_BOOST_TIME");
    static const int cold = entityField("Strider.DATA_SUFFOCATING");
    const int total = value<int>(e, strider ? striderTime : pigTime);
    const float boost = e.boostTicks >= 0 && total > 0 ? 1 + 1.15f * mth::sin(float(e.boostTicks) / float(total) * kPi) : 1;
    if (!strider) return float(speed * 0.225 * boost);
    const bool slow = value<bool>(e, cold);
    static const int flags = entityField("Mob.DATA_MOB_FLAGS_ID");
    if (slow && !(value<int>(e, flags) & 1)) speed = e.coldSpeed >= 0 ? e.coldSpeed : speed + speed * -0.34f;
    return float(speed * (slow ? 0.35f : 0.55f) * boost);
}

void travelRidden(Entity& e, const MotionContext& c, const Entity& driver, const MountDefaults& mount, bool resting) {
    float x = 0, y = 0, z = 0;
    const bool stick = steered(mount.name), strider = mount.name == "minecraft:strider";
    if (stick) z = 1;
    else riderInput(e.ridingKeys, x, z);
    const bool camel = camelType(mount.name), nautilus = nautilusType(mount.name);
    const double base = e.attribute("minecraft:movement_speed", mount.speed);
    const int bx = mth::floor(e.pos[0]), by = mth::floor(e.pos[1]), bz = mth::floor(e.pos[2]);
    const BlockType* below = c.blocks ? &c.blocks->type(under(e, c, 0.500001f)) : nullptr;
    const float yaw = e.yRot * kDegToRad, s = mth::sin(yaw), co = mth::cos(yaw);
    auto speedFactor = [&](const BlockType* here) {
        const float speed = here && (here->speedFactor != 1 || here->name == "minecraft:water" || here->name == "minecraft:bubble_column")
                          ? here->speedFactor : below ? below->speedFactor : 1.0f;
        return mth::lerp(float(e.attribute("minecraft:movement_efficiency", 0)), speed, 1.0f);
    };
    if (nautilus) lookInput(driver.xRot, y, z);
    else if (!stick) {
        x *= 0.5f;
        if (z <= 0) z *= 0.25f;
        if (resting || (e.onGround && e.pendingJump == 0 && (value<int>(e, horseFlags()) & 32) && !e.allowStandSliding)) x = z = 0;
    }
    if (e.onGround || nautilus) {
        if (e.pendingJump > 0 && !e.horseJumping) {
            const BlockType* here = c.blocks ? &c.blocks->type(c.block(bx, by, bz)) : nullptr;
            const float jump = float(e.attribute("minecraft:jump_strength", mount.jump));
            const float factor = here && here->jumpFactor != 1 ? here->jumpFactor : below ? below->jumpFactor : 1.0f;
            if (nautilus) {
                const float pitch = driver.xRot * kDegToRad, rotation = -driver.yRot * kDegToRad;
                const double dash = (e.inWater ? 1.2f : 0.5f) * e.pendingJump * base * speedFactor(here);
                e.motion[0] += mth::sin(rotation) * mth::cos(pitch) * dash;
                e.motion[1] += -mth::sin(pitch) * dash;
                e.motion[2] += mth::cos(rotation) * mth::cos(pitch) * dash;
                e.dashCooldown = 40;
                update(e, entityField("AbstractNautilus.DASH"), true);
            } else if (camel) {
                const float h = mth::cos(e.xRot * kDegToRad);
                const double dx = mth::sin(-yaw) * h, dz = mth::cos(-yaw) * h, len = std::sqrt(dx*dx + dz*dz);
                const double dash = 22.2222f * e.pendingJump * base * speedFactor(here);
                if (len >= 1e-5f) e.motion[0] += dx / len * dash, e.motion[2] += dz / len * dash;
                e.motion[1] += 1.4285f * e.pendingJump * double(jump * factor);
                e.dashCooldown = 55;
                update(e, entityField("Camel.DASH"), true);
            } else {
                e.motion[1] = jump * e.pendingJump * factor;
                if (z > 0) e.motion[0] += -0.4f * s * e.pendingJump, e.motion[2] += 0.4f * co * e.pendingJump;
            }
        }
        e.pendingJump = 0;
        if (resting) e.motion[0] *= 0, e.motion[2] *= 0;
    }
    const bool lavaFloor = strider && c.blocks && (*c.blocks)[c.block(bx, by, bz)].fluid == Fluid::Lava;
    const bool liquid = (e.inWater || e.inLava) && !lavaFloor, falling = e.motion[1] <= 0;
    static const int flags = entityField("Entity.DATA_SHARED_FLAGS_ID");
    const float speed = stick ? steeringSpeed(e, strider, base)
                      : nautilus ? float(base) * (e.inWater ? 0.0325f : 0.02f)
                      : float(base) + (camel && !e.dashCooldown && (value<int>(driver, flags) & 8) ? 0.1f : 0.0f);
    const float f = e.onGround && below ? friction(below->friction, float(e.attribute("minecraft:friction_modifier", 1))) : 1.0f;
    float acceleration = e.onGround ? (f > 0.6 ? speed * (0.21600002f / (f*f*f)) : speed) : speed * 0.1f;
    float drag = mount.name == "minecraft:skeleton_horse" ? 0.96f : 0.8f;
    if (nautilus && e.inWater) acceleration = speed;
    else if (liquid) {
        acceleration = 0.02f;
        const float efficiency = float(e.attribute("minecraft:water_movement_efficiency", 0)) * (e.onGround ? 1.0f : 0.5f);
        if (e.inWater && efficiency > 0) {
            drag += (0.54600006f - drag) * efficiency;
            acceleration += (speed - acceleration) * efficiency;
        }
    }
    accelerate(e, x, y, z, acceleration, s, co);
    const double gravity = noGravity(e) ? 0 : e.attribute("minecraft:gravity", 0.08);
    const double oldY = e.pos[1];
    const Double3 from = e.pos, wanted = e.motion;
    const bool wet = e.inWater;  // move 가 유체를 다시 본다
    move(e, c, e.motion, float(e.attribute("minecraft:step_height", mount.step)));
    auto& v = e.motion;
    if (nautilus && wet) {
        for (double& component : v) component *= 0.9;
    } else if (liquid) {
        const double threshold = size(e).eyeHeight < 0.4 ? 0 : 0.4;
        const bool shallow = wet || e.lavaDepth <= threshold;
        v[0] *= wet ? drag : 0.5, v[2] *= wet ? drag : 0.5;
        v[1] *= shallow ? 0.8f : 0.5;
        if (shallow && gravity != 0) {
            if (falling && std::abs(v[1] - 0.005) >= 0.003 && std::abs(v[1] - gravity / 16) < 0.003) v[1] = -0.003;
            else v[1] -= gravity / 16;
        }
        if (!wet) v[0] += 0.0, v[1] -= gravity / 4, v[2] += 0.0;  // Vec3.add 가 -0 을 +0 으로 바꾼다
        if (e.horizontalCollision && isFree(e, c, {e.pos[0]+v[0], e.pos[1]+(v[1]+0.6f-e.pos[1]+oldY), e.pos[2]+v[2]})) v[1] = 0.3f;
        if (mount.floats && e.waterDepth > threshold) v[0] += 0.0, v[1] += 0.04f, v[2] += 0.0;
    } else {
        v[1] -= gravity;
        const float air = float(e.attribute("minecraft:air_drag_modifier", 1)), horizontal = f * friction(0.91f, air);
        v[0] *= horizontal, v[2] *= horizontal, v[1] *= friction(0.98f, air);
    }
    inside(e, c, from, wanted);
}

bool tickMount(Entity& e, const MotionContext& c, const Entity* player, const MountDefaults& mount) {
    const bool ridden = player && canDrive(e, *player, c.entities, mount.name);
    const bool camel = camelType(mount.name), nautilus = nautilusType(mount.name);
    static const int poseTime = entityField("Camel.LAST_POSE_CHANGE_TICK"), dash = entityField("Camel.DASH");
    if (ridden) {
        const auto start = camel ? value<std::int64_t>(e, poseTime) : 0;
        const bool resting = camel && restingCamel(e);
        const float yaw = nautilus ? e.yRot + mth::wrapDegrees(player->yRot - e.yRot) * 0.5f : player->yRot;
        if (!resting) {
            e.yRot = std::fmod(yaw, 360.0f);
            e.xRot = std::fmod(player->xRot * 0.5f, 360.0f);
        }
        e.oldYRot = e.bodyYRot = e.headYRot = nautilus ? yaw : e.yRot;
        if (e.boostTicks >= 0) {
            static const int pigTime = entityField("Pig.DATA_BOOST_TIME"), striderTime = entityField("Strider.DATA_BOOST_TIME");
            const int duration = value<int>(e, mount.name == "minecraft:pig" ? pigTime : striderTime);
            e.boostTicks = e.boostTicks > duration || e.boostTicks == INT_MAX ? -1 : e.boostTicks + 1;
        }
        if (player->id == c.entities.playerId) {
            if (start < 0 && e.gameTime + start >= 40 && (e.ridingKeys & PlayerPhysics::Forward)) {
                update(e, entityField("Entity.DATA_POSE"), std::string("standing"));
                update(e, poseTime, e.gameTime);
            }
            travelRidden(e, c, *player, mount, resting);
        } else e.motion = {};
    }
    if (steered(mount.name)) {
        if (mount.name == "minecraft:strider" && e.inLava && c.blocks) {
            const int x = mth::floor(e.pos[0]), y = mth::floor(e.pos[1]), z = mth::floor(e.pos[2]);
            if (e.pos[1] > y + 0.5 - 1e-5f && (*c.blocks)[c.block(x, y+1, z)].fluid != Fluid::Lava) {
                e.onGround = true;
                if (controlled(e, c.entities)) checkSupport(e, c);
            }
            else {
                for (double& v : e.motion) v *= 0.5;
                e.motion[1] += 0.05;
            }
        }
        return ridden;
    }
    if (nautilus) {
        if (e.dashCooldown < 35) update(e, entityField("AbstractNautilus.DASH"), false);
        if (e.dashCooldown > 0) --e.dashCooldown;
        return ridden;
    }
    if (e.standCounter > 0 && --e.standCounter == 0) update(e, horseFlags(), value<int>(e, horseFlags()) & ~32);
    if (!(value<int>(e, horseFlags()) & 32)) e.allowStandSliding = false;
    if (camel) {
        if (value<bool>(e, dash) && e.dashCooldown < 50 && (e.onGround || e.inWater || e.inLava || e.vehicle >= 0)) update(e, dash, false);
        if (e.dashCooldown > 0) --e.dashCooldown;
        if (e.inWater && value<std::int64_t>(e, poseTime) < 0) {
            update(e, entityField("Entity.DATA_POSE"), std::string("standing"));
            update(e, poseTime, std::max<std::int64_t>(0, e.gameTime - 53));
        }
    }
    return ridden;
}

}  // namespace

void striderCold(Entity& e, const MotionContext& c) {
    static const int flags = entityField("Mob.DATA_MOB_FLAGS_ID"), cold = entityField("Strider.DATA_SUFFOCATING");
    if (!c.blocks || (value<int>(e, flags) & 1)) return;
    const Entity* below = e.vehicle >= 0 ? c.entities.find(e.vehicle) : nullptr;
    bool warm = e.lavaDepth > 0 || (below && below->type == e.type && !value<bool>(*below, cold));
    if (!warm) {
        const auto& reg = c.entities.registry();
        if (c.warmTags != reg.tagRevision) {
            const auto* tag = reg.tag("minecraft:block", "minecraft:strider_warm_blocks");
            c.striderWarm.assign(tag ? c.blocks->types.size() : 0, 0);
            if (tag) for (int id : *tag) if (unsigned(id) < c.striderWarm.size()) c.striderWarm[id] = 1;
            c.warmTags = reg.tagRevision;
        }
        for (const int state : {c.block(mth::floor(e.pos[0]), mth::floor(e.pos[1]), mth::floor(e.pos[2])), under(e, c, 0.2f)}) {
            const auto& b = (*c.blocks)[state];
            if (c.striderWarm.empty() ? b.fluid == Fluid::Lava : c.striderWarm[b.block] != 0) { warm = true; break; }
        }
    }
    update(e, cold, !warm);
}

bool canSprint(const Entity& e) {
    return camelType(entityType(e.type).name);
}

void vehicleMotion(Entity& e, const Double3& velocity) {
    e.motion = velocity;
    if (e.cart) e.cart->targetMotion = velocity;
}

bool controlled(const Entity& e, const Entities& entities) {
    if (e.id == entities.playerId) return true;
    if (e.passengers.empty() || e.passengers.front() != entities.playerId) return false;
    const auto& name = entityType(e.type).name;
    if (boatType(name)) return true;
    const Entity* driver = entities.find(entities.playerId);
    return driver && (name == "minecraft:happy_ghast" || mountDefaults(name)) && canDrive(e, *driver, entities, name);
}

void sendVehicle(const Entity& e, const MotionContext& c) {
    if (!c.send) return;
    const Glide::Point p = e.glide.active() ? e.glide.target : Glide::Point{e.pos, e.yRot, e.xRot};
    Writer w;
    for (double v : p.pos) w.f64(v);
    w.f32(p.yRot).f32(p.xRot).boolean(e.onGround);
    c.send(packets::play_out::MOVE_VEHICLE, w.data);
}

void rideInput(Entity& e, const MotionContext& c) {
    // 행복한 가스트가 잠시 정지한 동안에도 앞자리의 입력은 바뀐다.
    e.ridingKeys = c.keys;
    if (!controlled(e, c.entities)) return;
    const auto& name = entityType(e.type).name;
    if (!steered(name) && mountDefaults(name)) chargeJump(e, c, name);
    if (e.vehicle < 0) sendVehicle(e, c);
}

bool vehicle(Entity& e, const MotionContext& c) {
    if (e.cart) {
        tickCart(e, c);
        updateFluids(e, c);
        return true;
    }
    const auto& name = entityType(e.type).name;
    const auto* mount = mountDefaults(name);
    if (!mount && !boatType(name) && name != "minecraft:happy_ghast") return false;
    const Entity* driver = e.passengers.empty() ? nullptr : c.entities.find(e.passengers.front());
    if (driver && entityType(driver->type).name != "minecraft:player") driver = nullptr;
    if (mount) return tickMount(e, c, driver, *mount);
    if (name == "minecraft:happy_ghast") {
        if (!driver || !canDrive(e, *driver, c.entities, name)) return false;
        tickGhast(e, c, *driver);
        return true;
    }
    tickBoat(e, c, driver);
    return true;
}

}  // namespace mc::motion
