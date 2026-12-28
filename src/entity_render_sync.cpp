#include "entity_extract.h"
#include "entity_motion.h"

namespace mc {
namespace {
Nbt number(std::int64_t x) { Nbt n; n.type = Nbt::Long; n.integer = x; return n; }
Nbt real(double x) { Nbt n; n.type = Nbt::Double; n.real = x; return n; }
Nbt text(const std::string& x) { Nbt n; n.type = Nbt::String; n.text = x; return n; }

Nbt visualData(const EntityValue& value) {
    if (auto x = std::get_if<bool>(&value)) return number(*x);
    if (auto x = std::get_if<int>(&value)) return number(*x);
    if (auto x = std::get_if<std::int64_t>(&value)) return number(*x);
    if (auto x = std::get_if<float>(&value)) return real(*x);
    if (auto x = std::get_if<std::string>(&value)) return text(*x);
    if (auto x = std::get_if<Nbt>(&value)) return *x;
    Nbt n;
    if (auto x = std::get_if<Float3>(&value)) {
        n.type = Nbt::List;
        for (float c : *x) n.list.push_back(real(c));
    }
    if (auto x = std::get_if<Int3>(&value)) {
        n.type = Nbt::List;
        for (int c : *x) n.list.push_back(number(c));
    }
    if (auto x = std::get_if<VillagerData>(&value)) {
        n.type = Nbt::Compound;
        n.fields = {{"type",text(x->type)}, {"profession",text(x->profession)}, {"level",number(x->level)}};
    }
    return n;
}

void metadata(EntityView& v, const Entity& e, const EntityType& type) {
    if (v.revision == e.revision) return;
    if (e.data.size() != type.fields.size()) throw ProtocolError("엔티티 메타데이터 개수 오류");
    for (std::size_t i = 0; i < e.data.size(); ++i) {
        const auto& name = type.fields[i].name;
        auto key = name.substr(name.find('.') + 1);
        if (auto item = std::get_if<ItemStack>(&e.data[i])) {
            v.equipment["item"] = *item;
            continue;
        }
        auto n = visualData(e.data[i]);
        if (n) v.data[std::move(key)] = std::move(n);
        else v.data.erase(key);
    }
    v.revision = e.revision;
}

// 이동 방향과 시선이 어긋날 때 뒷걸음질을 거꾸로 돌리지 않는다.
void headTurn(EntityView& v) {
    if (!v.data.count("DATA_HEALTH_ID") || v.type == "squid" || v.type == "glow_squid") return;
    const double x = v.pos[0] - v.prevPos[0], z = v.pos[2] - v.prevPos[2];
    float goal = v.bodyYaw;
    if (float(x*x + z*z) > .0025000002f) {
        goal = entity::atan2Mth(z, x) * (180 / kPi) - 90;
        const float diff = std::abs(mth::wrapDegrees(v.yaw) - goal);
        if (diff > 95 && diff < 265) goal -= 180;
    }
    if (v.attack > 0) goal = v.yaw;
    v.bodyYaw += mth::wrapDegrees(goal - v.bodyYaw) * .3f;
    const float diff = mth::wrapDegrees(v.yaw - v.bodyYaw);
    const float limit = v.f("maxHeadRotationRelativeToBody", 50);
    if (std::abs(diff) > limit) v.bodyYaw += diff - std::copysign(limit, diff);
}
}  // namespace

void tick(EntityView& v, const Entity& e) {
    const auto& type = entityType(e.type);
    static const int kHealth = entityField("LivingEntity.DATA_HEALTH_ID");
    const bool first = v.revision < 0, advance = e.age != v.tickCount;
    const bool changed = first || e.revision != v.revision || e.looks != v.looks;
    v.id = e.id;
    if (first) v.type.assign(type.name,type.name.compare(0,10,"minecraft:") == 0 ? 10 : 0);
    v.inWater = e.inWater;
    v.gameTime = int(e.gameTime);
    v.prevPos = e.old;
    v.pos = e.pos;
    if (advance || first) {
        v.prevVelocity = first ? e.motion : v.velocity;
        v.prevBodyYaw = first ? e.oldYRot : v.bodyYaw;
    }
    if (first) v.bodyYaw = v.prevBodyYaw = e.get<float>(kHealth) ? e.headYRot : e.yRot;  // 살아 있는 것의 몸은 머리 방향으로 시작한다 (LivingEntity.recreateFromPacket)
    if (first && v.type == "axolotl") v.data.set("inWaterTicks", 0);  // 첫 틱 전에는 아무 자세도 아니다
    const bool forcedLook = e.lookAtSerial != v.lookAtSerial;
    if (!e.local || forcedLook) v.prevBodyYaw = e.oldBodyYRot, v.bodyYaw = e.bodyYRot;
    v.lookAtSerial = e.lookAtSerial;
    v.velocity = e.motion;
    v.prevYaw = e.oldYRot; v.yaw = e.yRot;
    v.prevPitch = e.oldXRot; v.pitch = e.xRot;
    v.prevHeadYaw = e.oldHeadYRot; v.headYaw = e.headYRot;
    v.riding = e.vehicle >= 0;
    v.data.set("isVehicle", !e.passengers.empty());
    v.data.set("onGround", e.onGround);
    v.data.set("spawnData", e.spawnData);
    if (first || v.looks != e.looks) {  // 장비와 속성은 바뀌었을 때만 베낀다
        v.looks = e.looks;
        for (const auto& [key, value] : e.attributes) v.data[key] = real(value);
        if (e.attributes.count("minecraft:max_health")) v.data["maxHealth"] = Nbt(v.data["minecraft:max_health"]);
        for (auto it = v.equipment.begin(); it != v.equipment.end();) {
            if (it->first == "item") ++it;
            else it = v.equipment.erase(it);
        }
        v.equipment.insert(e.equipment.begin(), e.equipment.end());
    }
    metadata(v, e, type);
    const auto* health = e.get<float>(kHealth);
    if (changed) {
        v.pose = v.str("DATA_POSE","standing");
        const int flags = v.i("DATA_SHARED_FLAGS_ID");
        v.invisible = (flags & 32) != 0;
        v.glowing = (flags & 64) != 0;
        v.frozen = v.i("DATA_TICKS_FROZEN") >= v.i("ticksRequiredToFreeze", 140);
        v.spin = (v.i("DATA_LIVING_ENTITY_FLAGS") & 4) != 0;
        v.baby = v.type != "camel_husk" && (v.i("DATA_BABY_ID") || v.i("DATA_BABY") || (v.type == "armor_stand" && (v.i("DATA_CLIENT_FLAGS") & 1)));
        if (!e.local) v.crouching = v.pose == "crouching";
        v.scale = e.scale();
        const auto size = motion::size(e);
        v.width = size.width;
        v.height = size.height;
        v.eyeHeight = size.eyeHeight;
        if (v.type != "player") {
            const auto it = v.data.find("DATA_CUSTOM_NAME");
            v.name.clear();
            if (it != v.data.end()) {
                const auto& n = it->second;
                v.name = n.type == Nbt::String ? n.text : n.string("text");
            }
        }
    }
    if (health) {
        if (v.lastSwing != e.swing.serial) {
            if (e.swingTicks >= 0) v.startSwing(e.swing.offhand,e.swing.type,e.swing.duration);
            v.lastSwing = e.swing.serial;
        }
        if (v.lastHurt != e.hurtSerial) {
            v.lastHurt = e.hurtSerial;
            v.hurtTime = 10;
            if (v.lastDamage != e.damageSerial) v.walkSpeed = 1.5f;
            v.lastDamage = e.damageSerial;
        }
        if (*health > 0) v.deathTime = 0;
        if (v.type == "parrot") v.data.set("party", e.jukebox.has_value());
        entity::syncHumanoid(v,e,changed);
        entity::syncMobs(v,e,changed);
    }
    if (advance) {
        v.tickCount = e.age - 1;
        tick(v);
        if (health && *health <= 0) {
            v.deathTime = e.deathTime;
            if (e.dragon) v.data.set("dragonDeathTime", e.deathTime);
        }
        if (e.local && !forcedLook) headTurn(v);
    }
    if (!health) entity::syncObjects(v,e,changed);
}
}  // namespace mc
