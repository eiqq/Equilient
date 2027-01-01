#include "player.h"

#include "gen/packet_ids.h"
#include "entity_motion.h"
#include "recorded_body.h"
#include "teams.h"

#include <algorithm>

namespace mc {
namespace {

namespace out = packets::play_out;

PhysicsBox lid(const Entity& e, PhysicsVec* push = nullptr) {
    static const int face = entityField("Shulker.DATA_ATTACH_FACE_ID");
    const auto& d = kSteps[motion::value<int>(e, face) ^ 1];
    auto peek = [](float t) { return 0.5f - mth::sin((0.5f + t) * kPi) * 0.5f; };
    const float scale = e.scale(), current = peek(e.standAnim), old = push ? peek(e.oldStandAnim) : -1.f;
    const double half = scale * 0.5;
    Double3 lo{-half, 0, -half}, hi{half, scale, half};
    for (int i = 0; i < 3; ++i) {
        if (d[i] > 0) lo[i] += (1.0 + old) * scale, hi[i] += double(current) * scale;
        if (d[i] < 0) hi[i] -= (1.0 + old) * scale, lo[i] -= double(current) * scale;
        lo[i] += e.pos[i], hi[i] += e.pos[i];
    }
    if (push) {
        const float amount = (current - old) * scale;
        *push = {amount * d[0], amount * d[1], amount * d[2]};
    }
    return {{lo[0], lo[1], lo[2]}, {hi[0], hi[1], hi[2]}};
}

PhysicsBox boxOf(const Entity& e, bool shulker) {
    if (shulker) return lid(e);
    const EntitySize t = motion::size(e);
    const double w = t.width * 0.5, h = t.height;
    return {{e.pos[0] - w, e.pos[1], e.pos[2] - w}, {e.pos[0] + w, e.pos[1] + h, e.pos[2] + w}};
}

bool overlap(const PhysicsBox& a, const PhysicsBox& b) {
    return a.min.x < b.max.x && a.max.x > b.min.x && a.min.y < b.max.y && a.max.y > b.min.y && a.min.z < b.max.z && a.max.z > b.min.z;
}

bool ends(const std::string& s, std::string_view tail) { return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0; }

}  // namespace

PlayerControl::PlayerControl(Game& g, const std::filesystem::path& data) : game(g), table(data / "block_physics.tsv"), physics(table) {
    const int health = entityField("LivingEntity.DATA_HEALTH_ID");
    const int count = g.registries.size("minecraft:entity_type");
    for (int i = 0; i < count; ++i) {
        const auto& t = entityType(i);
        int flags = int(t.fields.size()) > health && t.fields[health].name == "LivingEntity.DATA_HEALTH_ID" ? Living : 0;
        if (ends(t.name, "boat") || ends(t.name, "raft")) flags |= Boat;
        if (t.name == "minecraft:shulker") flags |= Shulker;
        if (t.name == "minecraft:happy_ghast") flags |= Ghast;
        if ((flags & Boat) || ends(t.name, "minecart") || t.name == "minecraft:player" ||
            t.name == "minecraft:end_crystal" || t.name == "minecraft:shulker_bullet") flags |= HurtClient;
        contacts.push_back(static_cast<unsigned char>(flags));
    }
}

double PlayerControl::mouseScale(double sensitivity) {
    const double s = sensitivity * 0.6f + 0.2f;
    return s * s * s * 8.0;
}

void PlayerControl::turn(double dx, double dy) {
    Entity* me = game.entities.find(game.playerId);
    if (!me) return;
    const float pitch = float(dy) * kTurn, yaw = float(dx) * kTurn;
    me->xRot = std::clamp(me->xRot + pitch, -90.0f, 90.0f), me->yRot += yaw;
    me->oldXRot = std::clamp(me->oldXRot + pitch, -90.0f, 90.0f), me->oldYRot += yaw;
    if (!me->rides()) return;
    const Entity* vehicle = game.entities.find(me->vehicle);
    if (!vehicle || !(contacts[vehicle->type] & Boat)) return;
    me->bodyYRot = vehicle->yRot;
    const float d = mth::wrapDegrees(me->yRot - me->bodyYRot), target = std::clamp(d, -105.0f, 105.0f);
    me->yRot = me->yRot + target - d;
    me->oldYRot += target - d;  // 이전 각도도 맞춰 틱 사이에 튀지 않게 한다
}

bool PlayerControl::struck(Entity& target, int attackTicks) {
    Entity* me = game.entities.find(game.playerId);
    const int flags = contacts[target.type];
    if (!me || me == &target || target.removed || !(flags & HurtClient) ||
        (!physics.autoSpinAttack && me->attribute("minecraft:attack_damage", 1) <= 0)) return false;
    const float delay = float(1.0 / me->attribute("minecraft:attack_speed", 4) * 20);
    const bool full = (float(attackTicks) + 0.5f) / delay > 0.9f;
    const bool critical = full && (flags & Living) && !physics.sprinting && physics.fallDistance > 0 &&
        !me->onGround && !me->inWater && !me->rides() && !physics.climbing(*this) && !game.effects.count("minecraft:blindness");
    const float push = float(me->attribute("minecraft:attack_knockback", 0)) / 2 + (physics.sprinting && full ? 0.5f : 0.0f);
    if (push <= 0) return critical;
    const float x = -mth::sin(me->yRot * kDegToRad), z = mth::cos(me->yRot * kDegToRad);
    auto& v = target.motion;
    if (flags & Living) {
        const double power = push * (1 - target.attribute("minecraft:knockback_resistance", 0));
        if (power > 0) {
            const double length = std::sqrt(double(x) * x + double(z) * z);
            v[0] = v[0] / 2 + x / length * power, v[2] = v[2] / 2 + z / length * power;
            if (target.onGround) v[1] = std::min(0.4, v[1] / 2 + power);
        }
    } else {
        v[0] += x * push, v[1] += 0.1, v[2] += z * push;
    }
    me->motion[0] *= 0.6, me->motion[2] *= 0.6;
    physics.sprinting = false;
    show(*me);
    return critical;
}

void PlayerControl::riptide(float strength) {
    Entity* me = game.entities.find(game.playerId);
    if (!me) return;
    physics.position = {me->pos[0], me->pos[1], me->pos[2]}, physics.velocity = {me->motion[0], me->motion[1], me->motion[2]};
    physics.yaw = me->yRot, physics.pitch = me->xRot;
    physics.riptide(*this, strength);
    me->pos = {physics.position.x, physics.position.y, physics.position.z}, me->motion = {physics.velocity.x, physics.velocity.y, physics.velocity.z};
}

void PlayerControl::beforeSend(PlayerPhysics& player) const {
    if (!player.spectator) game.entities.eachActor([&](const Entity& e) {
        if (!(contacts[e.type] & Shulker) || e.lastTick != game.entities.tickNumber || e.standAnim <= e.oldStandAnim) return;
        if (game.entities.root(e) == game.playerId) return;
        PhysicsVec push;
        if (overlap(lid(e, &push), player.bounds())) player.displace(*this, push);
    });
    if (game.running()) game.world.tickPistons(&player, this);
}

PhysicsBox PlayerControl::border() const {
    const auto [west, east, north, south] = game.border.edges(1);
    return {{west, -1e30, north}, {east, 1e30, south}};
}

std::vector<Box> PlayerControl::obstacles() const {
    std::vector<Box> out;
    for (const PhysicsBox& b : physics.around(*this, 6)) out.push_back({{b.min.x, b.min.y, b.min.z}, {b.max.x, b.max.y, b.max.z}});
    return out;
}

std::vector<PhysicsBox> PlayerControl::entities(const PhysicsBox& near) const {  // Entity.canBeCollidedWith
    std::vector<PhysicsBox> found;
    const Entity* me = game.entities.find(game.playerId);
    const int mine = me ? game.entities.root(*me) : -1;
    game.entities.eachActor([&](const Entity& e) {
        const int flags = contacts[e.type];
        if (!(flags & (Boat | Shulker | Ghast)) || e.removed || game.entities.root(e) == mine) return;
        const PhysicsBox b = boxOf(e, flags & Shulker);
        if (!overlap(b, near)) return;
        if (flags & Ghast) {
            static const int baby = entityField("AgeableMob.DATA_BABY_ID"), still = entityField("HappyGhast.STAYS_STILL"), hp = entityField("LivingEntity.DATA_HEALTH_ID");
            if (motion::value<bool>(e, baby) || motion::value<float>(e, hp) <= 0) return;
            if (physics.position.y < b.max.y && !motion::value<bool>(e, still)) return;
        }
        found.push_back(b);
    });
    return found;
}

bool PlayerControl::spinHit(const PhysicsBox& near) const {
    bool hit = false;
    game.entities.eachActor([&](const Entity& e) {
        if (!hit && e.id != game.playerId && !e.removed && (contacts[e.type] & Living)) hit = overlap(boxOf(e, contacts[e.type] & Shulker), near);
    });
    return hit;
}

std::vector<PhysicsVec> PlayerControl::pushers(const PhysicsBox& near) const {  // LivingEntity.pushEntities
    std::vector<PhysicsVec> found;
    game.entities.eachActor([&](const Entity& e) {
        if (e.id == game.playerId || e.lastTick != game.entities.tickNumber || !(contacts[e.type] & Living)) return;
        if (overlap(boxOf(e, contacts[e.type] & Shulker), near) && teams::pushesPlayer(game, e)) found.push_back({e.pos[0], e.pos[1], e.pos[2]});
    });
    return found;
}

void PlayerControl::send(Connection& net, const PhysicsEvent& e) const {
    using E = PhysicsEvent;
    const int flags = (e.onGround ? 1 : 0) | (e.horizontalCollision ? 2 : 0);
    auto command = [&](int action) { net.send(out::PLAYER_COMMAND, Writer().varint(game.playerId).varint(action).varint(0)); };
    switch (e.kind) {
        case E::Input: net.send(out::PLAYER_INPUT, Writer().u8(e.input)); break;
        case E::StartSprint: command(1); break;
        case E::StopSprint: command(2); break;
        case E::StartFallFlying: command(6); break;
        case E::Abilities: net.send(out::PLAYER_ABILITIES, Writer().u8(e.flying ? 2 : 0)); break;
        case E::Status: net.send(out::MOVE_PLAYER_STATUS_ONLY, Writer().u8(flags)); break;
        case E::Pos: net.send(out::MOVE_PLAYER_POS, Writer().f64(e.position.x).f64(e.position.y).f64(e.position.z).u8(flags)); break;
        case E::Rot: net.send(out::MOVE_PLAYER_ROT, Writer().f32(e.yaw).f32(e.pitch).u8(flags)); break;
        case E::PosRot: net.send(out::MOVE_PLAYER_POS_ROT, Writer().f64(e.position.x).f64(e.position.y).f64(e.position.z).f32(e.yaw).f32(e.pitch).u8(flags)); break;
    }
}

void PlayerControl::heed(const Entity& me) {
    static const int kFlags = entityField("Entity.DATA_SHARED_FLAGS_ID"), kLiving = entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS");
    if (const int* now = me.get<int>(kFlags)) physics.sprinting = *now & 8, physics.swimming = *now & 16, physics.fallFlying = *now & 128;
    if (const int* now = me.get<int>(kLiving)) physics.autoSpinAttack = *now & 4;
}

void PlayerControl::show(Entity& me) const {
    static const int kPose = entityField("Entity.DATA_POSE"), kFlags = entityField("Entity.DATA_SHARED_FLAGS_ID");
    static const std::string kNames[] = {"standing", "fall_flying", "sleeping", "swimming", "spin_attack", "crouching"};
    auto set = [&](int field, auto value) {
        if (const auto* now = me.get<decltype(value)>(field); now && *now == value) return;
        me.data[std::size_t(field)] = std::move(value);
        me.revision++;
    };
    if (const std::string* now = me.get<std::string>(kPose); now && *now != "sleeping") set(kPose, kNames[physics.pose]);
    if (const int* now = me.get<int>(kFlags)) {
        const int mine = (lastKeys & PlayerPhysics::Shift ? 2 : 0) | (physics.sprinting ? 8 : 0) | (physics.swimming ? 16 : 0) | (physics.fallFlying ? 128 : 0);
        set(kFlags, (*now & ~(2 | 8 | 16 | 128)) | mine);
    }
    me.inWater = physics.inWater, me.inLava = physics.inLava, me.eyeInWater = physics.eyeInWater();
}

void PlayerControl::mirror(const RecordedBody& b) {
    using B = RecordedBody;
    riding.clear();
    Entity* me = game.entities.find(game.playerId);
    if (!me || me->removed) return;
    if (Entity* mount = b.mount ? game.entities.find(b.mount->id) : nullptr) mount->pos = b.mount->position, mount->yRot = b.mount->yRot, mount->xRot = b.mount->xRot;
    const Double3 before = std::exchange(me->pos, b.position);
    motion::updateFluids(*me, game.entities.context);
    me->pos = before;  // 발소리는 옮기기 전의 자리와 견준다
    if (std::exchange(life, game.lives) != game.lives) physics.~PlayerPhysics(), new (&physics) PlayerPhysics(table);
    physics.ridingFluids(me->inWater, me->inLava, me->eyeInWater);
    physics.position = {b.position[0], b.position[1], b.position[2]}, physics.velocity = {b.motion[0], b.motion[1], b.motion[2]};
    physics.yaw = b.yRot, physics.pitch = b.xRot, physics.pose = b.pose, physics.attributes.scale = me->scale();
    physics.onGround = b.is(B::OnGround), physics.sprinting = b.is(B::Sprinting), physics.crouching = b.is(B::Crouching), physics.swimming = b.is(B::Swimming);
    physics.fallFlying = b.is(B::FallFlying), physics.autoSpinAttack = b.is(B::Spinning), physics.flying = b.is(B::Flying);
    physics.spectator = game.ghost(), physics.alwaysFlies = game.spectator(), physics.mayFly = game.mayFly, physics.passenger = me->rides(), physics.driver = b.mount.has_value();
    lastKeys = std::uint8_t(b.keys), physics.hold(lastKeys);
    if (moved) moved(physics);
    me->pos = b.position, me->motion = b.motion, me->yRot = b.yRot, me->xRot = b.xRot, me->onGround = physics.onGround;
    game.flying = physics.flying;
    show(*me);
    game.entities.carry(*me);
}

void PlayerControl::tick(Connection& net, std::uint8_t keys, const Interaction& play) {
    Entity* me = game.entities.find(game.playerId);
    if (!me || me->removed) { riding.clear(); return; }
    if (life != game.lives) {  // 새 몸으로 시작한다
        life = game.lives;
        const auto kept = physics.attributes;
        const auto sent = physics.sentKeys();
        const bool sprint = physics.sprinting;
        physics.~PlayerPhysics();
        new (&physics) PlayerPhysics(table);
        physics.attributes = kept;
        if (game.keepInput) physics.restoreReports(sent, sprint);
        lastKeys = 0;
    }
    physics.controlledCamera = game.cameraEntity() == me;
    const auto ride = [&](bool moved) {
        for (auto& [id, body] : riding) {
            if ((id == out::MOVE_VEHICLE) != moved) continue;
            Writer w;
            w.data = body;
            net.send(id, w);
        }
    };
    ride(false);
    const Entity* mount = me->rides() ? game.entities.find(me->vehicle) : nullptr;
    physics.passenger = mount != nullptr;
    physics.driver = mount && motion::controlled(*mount, game.entities);
    physics.vehicleSprint = physics.driver && motion::canSprint(*mount);
    if (mount) {
        motion::updateFluids(*me, game.entities.context);
        physics.ridingFluids(me->inWater, me->inLava, me->eyeInWater);
        physics.horizontalCollision = me->horizontalCollision;
    }

    if (std::exchange(tagRevision, game.registries.tagRevision) != game.registries.tagRevision) table.retag(game.registries, game.blocks);
    physics.position = {me->pos[0], me->pos[1], me->pos[2]};
    physics.velocity = {me->motion[0], me->motion[1], me->motion[2]};
    physics.yaw = me->yRot, physics.pitch = me->xRot;
    physics.spectator = game.ghost(), physics.alwaysFlies = game.spectator(), physics.flying = game.flying, physics.mayFly = game.mayFly, physics.flySpeed = game.flySpeed, physics.food = game.food;
    auto value = [&](const char* name, double otherwise) { return me->attribute(std::string("minecraft:") + name, otherwise); };
    auto& a = physics.attributes;
    a.movementSpeed = value("movement_speed", 0.1f), a.sneakingSpeed = value("sneaking_speed", 0.3), a.jumpStrength = value("jump_strength", 0.42f), a.stepHeight = value("step_height", 0.6);
    a.gravity = motion::noGravity(*me) ? 0 : value("gravity", 0.08), a.scale = me->scale(), a.waterMovementEfficiency = value("water_movement_efficiency", 0), a.movementEfficiency = value("movement_efficiency", 0);
    a.airDragModifier = value("air_drag_modifier", 1), a.frictionModifier = value("friction_modifier", 1), a.bounciness = value("bounciness", 0);
    physics.autoJump = autoJump, physics.sprintWindow = sprintWindow;
    auto level = [&](const char* name) { const auto it = game.effects.find(std::string("minecraft:") + name); return it == game.effects.end() ? 0 : it->second + 1; };
    auto& f = physics.effects;
    f.jumpBoost = level("jump_boost"), f.levitation = level("levitation");
    f.slowFalling = level("slow_falling") > 0, f.blindness = level("blindness") > 0, f.dolphinsGrace = level("dolphins_grace") > 0, f.weaving = level("weaving") > 0;

    physics.usingItem = play.usingItem(), physics.canSprintUsingItem = play.canSprint(), physics.useSpeed = play.speedMultiplier();
    physics.leatherBoots = play.inventory.item(36).item == "minecraft:leather_boots";
    physics.glider = play.inventory.anyEquipped([](const ItemStack& s) { return s.component("minecraft:glider") && !s.nextDamageWillBreak(); });

    heed(*me);
    for (const PhysicsEvent& e : physics.tick(*this, keys)) {
        send(net, e);
        if (mount && e.kind == PhysicsEvent::Rot) ride(true);  // 탈것 좌표 뒤에 달리기 변경이 온다
    }
    riding.clear();
    if (moved) moved(physics);

    me->pos = {physics.position.x, physics.position.y, physics.position.z};
    me->motion = {physics.velocity.x, physics.velocity.y, physics.velocity.z};
    me->onGround = physics.onGround;
    me->horizontalCollision = physics.horizontalCollision;
    game.flying = physics.flying;
    lastKeys = keys;
    show(*me);
    game.entities.carry(*me);
}

}  // namespace mc
