#include "entity_extract.h"
#include "entity_motion.h"
#include "maps.h"
#include "model_drawer.h"

#include <algorithm>

namespace mc::entity {
namespace {
void real(EntityView& v, std::string_view key, double x) {
    auto& n = v.data[key];
    n.type = Nbt::Double, n.real = x;
}

void point(EntityView& v, std::string_view key, const Double3& p) {
    auto& n = v.data[key];
    n.type = Nbt::List;
    n.list.resize(3);
    for (int i = 0; i < 3; ++i) n.list[i].type = Nbt::Double, n.list[i].real = p[i];
}

void picture(EntityView& v, const Entity& e, const EntityExtract& c, bool changed) {
    if (changed) {
        static const int field = entityField("Painting.DATA_PAINTING_VARIANT_ID");
        const auto* variant = e.get<Nbt>(field);
        const auto* id = e.get<std::string>(field);
        if (id && c.registries) variant = c.registries->value("minecraft:painting_variant", c.registries->id("minecraft:painting_variant", *id));
        v.data.set("width", variant ? variant->i32("width", 1) : 1);
        v.data.set("height", variant ? variant->i32("height", 1) : 1);
        auto& asset = v.data["assetId"];
        asset.type = Nbt::String;
        asset.text = variant ? variant->string("asset_id") : id ? *id : std::string();
    }
    if (!c.world && !c.light) return;
    const int w = v.i("width"), h = v.i("height");
    if (w <= 0 || h <= 0 || w > 256 || h > 256) return;
    auto& lights = v.data["lightCoordsPerBlock"];
    lights.type = Nbt::IntArray;
    lights.numbers.resize(std::size_t(w * h));
    const auto& normal = kSteps[std::clamp(e.spawnData, 0, 5)];
    for (int j = 0; j < h; ++j) {
        const int y = mth::floor(e.pos[1] + (j + 0.5 - h * 0.5));
        for (int i = 0; i < w; ++i) {
            const double d = i + 0.5 - w * 0.5;
            const int x = mth::floor(e.pos[0] - normal[2] * d), z = mth::floor(e.pos[2] + normal[0] * d);
            if (c.light) {
                lights.numbers[std::size_t(i + j*w)] = c.light(x,y,z);
                continue;
            }
            const auto* facts = c.blocks ? &(*c.blocks)[c.world->block(x,y,z)] : nullptr;
            int light = kFullBright;
            if (!facts || !facts->is(BlockFacts::Emissive))
                light = std::max(c.world->blockLight(x,y,z), facts ? int(facts->lightEmission) : 0) << 4 | c.world->skyLight(x,y,z) << 20;
            lights.numbers[std::size_t(i + j*w)] = light;
        }
    }
}

void frame(EntityView& v, const EntityExtract& c, bool changed) {
    const bool glow = v.type == "glow_item_frame";
    if (glow) v.light = (v.light & ~255) | std::max(v.light & 255, 5 << 4);
    if (changed) {
        const auto& item = v.item("item");
        const auto* map = item.empty() ? nullptr : item.component("minecraft:map_id");
        v.data.set("framedMap", map ? map->i32() : kNoMap);
    }
    // 지도가 액자보다 늦게 오는 경우가 있다.
    const int requested = v.i("framedMap", kNoMap);
    const int map = requested != kNoMap && c.maps && c.maps->info(requested) ? requested : kNoMap;
    if (changed || v.i("mapId", kNoMap) != map) {
        v.data.set("mapId", map);
        if (c.blockModels) v.data.set("frameModel", c.blockModels->itemFrame(glow, map != kNoMap));
    }
}

void itemBounds(EntityView& v, const EntityExtract& c, bool changed) {
    if (!changed && !v.i("contextItem")) return;
    const auto& item = v.item("item");
    if (item.empty()) return;
    if (changed && c.registries) v.data.set("itemId", c.registries->id("minecraft:item", item.item));
    Box box{{-.5,-.5,-.5}, {.5,.5,.5}};
    if (c.drawer && c.itemModels && c.holder) {
        thread_local ItemRender model;
        c.itemModels->resolve(item, ItemDisplayContext::Ground, *c.holder, model);
        box = c.drawer->bounds(model);
        v.data.set("contextItem", model.contextual);
    }
    real(v, "minY", box.min[1]);
    real(v, "modelDepth", box.max[2] - box.min[2]);
}

void hook(EntityView& v, const Entity& e, const EntityExtract& c) {
    const Entity* owner = c.entities ? c.entities->find(e.spawnData) : nullptr;
    if (!owner || entityType(owner->type).name != "minecraft:player") {
        v.data.erase("ownerEye");
        return;
    }
    static const int arm = entityField("Avatar.DATA_PLAYER_MAIN_HAND"), pose = entityField("Entity.DATA_POSE");
    const auto* main = owner->get<std::string>(arm);
    const auto rod = owner->equipment.find("mainhand");
    const bool left = (main && *main == "left") != (rod == owner->equipment.end() || rod->second.item != "minecraft:fishing_rod");
    auto eye = owner->at(v.partialTick);
    eye[1] += motion::size(*owner).eyeHeight;
    point(v, "ownerEye", eye);
    v.data.set("leftRod", left);
    real(v, "appropriateLineWidth", c.lineWidth);
    if (c.firstPerson && c.camera && owner->id == c.entities->playerId) {
        const auto& q = c.camera->rotation;
        const auto f = q.rotate({0,0,-1}), u = q.rotate({0,1,0}), l = q.rotate({-1,0,0});
        const double height = std::tan(double(c.fov * kDegToRad) / 2) * .05f;
        Double3 line;
        for (int i = 0; i < 3; ++i) line[i] = double(f[i]) * .05f + u[i] * height * -.1f - l[i] * (height * c.aspect) * (left ? -.525f : .525f);
        point(v, "nearPlanePoint", line);
        const int elapsed = owner->swingTicks, duration = owner->swing.duration;
        const auto swing = [&](int t) { return duration > 0 ? float(std::clamp(t, 0, duration)) / float(duration) : 0.f; };
        real(v, "ownerSwing", mth::lerp(v.partialTick, swing(elapsed - 2), swing(elapsed - 1)));
        real(v, "fov", c.fov);
    } else {
        v.data.erase("nearPlanePoint");
        const auto* posture = owner->get<std::string>(pose);
        v.data.set("ownerCrouching", posture && *posture == "crouching");
        real(v, "ownerBodyYawO", owner->oldBodyYRot);
        real(v, "ownerBodyYaw", owner->bodyYRot);
        real(v, "ownerScale", owner->scale());
    }
}

// 구형 수레는 중심과 앞뒤 0.3칸을 각각 레일에 투영한다.
struct Rail {
    int x, y, z;
    Double3 a, b;
    bool find(const EntityExtract& c, const Double3& p) {
        x = mth::floor(p[0]), y = mth::floor(p[1]), z = mth::floor(p[2]);
        for (int below : {1, 0}) {
            const int state = c.world->block(x,y-below,z);
            const auto& type = c.blocks->type(state);
            const bool straight = type.name == "minecraft:powered_rail" || type.name == "minecraft:detector_rail" || type.name == "minecraft:activator_rail";
            if (!straight && type.name != "minecraft:rail") continue;
            y -= below;
            // block_states.tsv의 shape 순서. 마지막 비트는 waterlogged다.
            const int s = (state - type.firstState) / 2 % (straight ? 6 : 10);
            if (s >= 6) {
                a = {0, 0, s < 8 ? 1. : -1.};
                b = {s == 7 || s == 8 ? -1. : 1., 0, 0};
            } else {
                const int axis = s == 0 || s >= 4 ? 2 : 0;
                a = {}, b = {};
                a[axis] = -1, b[axis] = 1;
                if (s >= 2) (s == 2 || s == 5 ? a : b)[1] = -1;
            }
            return true;
        }
        return false;
    }
    Double3 at(const Double3& p) const {
        const double x0 = x + .5 + a[0]*.5, y0 = y + .0625 + a[1]*.5, z0 = z + .5 + a[2]*.5;
        const double dx = (b[0]-a[0])*.5, dy = b[1]-a[1], dz = (b[2]-a[2])*.5;
        const double t = dx == 0 ? p[2]-z : dz == 0 ? p[0]-x : ((p[0]-x0)*dx + (p[2]-z0)*dz) * 2;
        return {x0 + dx*t, y0 + dy*t + (dy < 0 ? 1 : dy > 0 ? .5 : 0), z0 + dz*t};
    }
    Double3 offset(const EntityExtract& c, Double3 p, double d) const {
        const double dx = b[0]-a[0], dz = b[2]-a[2], length = std::sqrt(dx*dx + dz*dz);
        p[0] += dx / length * d, p[2] += dz / length * d;
        p[1] = y + (a[1] != b[1]);
        for (const auto* side : {&a,&b})
            if ((*side)[1] != 0 && mth::floor(p[0])-x == (*side)[0] && mth::floor(p[2])-z == (*side)[2]) p[1] += (*side)[1];
        Rail next;
        return next.find(c,p) ? next.at(p) : Double3{};
    }
};

void cart(EntityView& v, const Entity& e, const EntityExtract& c, bool changed) {
    if (changed && c.blocks && !v.data.count("DATA_ID_CUSTOM_DISPLAY_BLOCK")) {
        const auto name = std::string_view(entityType(e.type).name);
        const int block = c.blocks->defaultState(v.type == "minecart" ? "minecraft:air" : name.substr(0, name.size()-9));
        v.data.set("blockState", v.type == "furnace_minecart" && v.i("DATA_ID_FUEL") ? c.blocks->type(block).firstState : block);
    }
    if (c.entities && c.entities->context.newMinecarts) {
        v.data.set("isNewRender", 1);
        if (e.cart->current.empty()) return void(v.data.erase("renderPos"));
        const auto s = motion::minecartAt(e, v.partialTick);
        point(v, "renderPos", s.position);
        real(v, "cartLerpYRot", s.yRot);
        real(v, "cartLerpXRot", s.xRot);
    } else if (c.world && c.blocks) {
        const auto p = e.at(v.partialTick);
        Rail rail;
        if (!rail.find(c,p)) return void(v.data.erase("posOnRail"));
        const auto mid = rail.at(p);
        point(v, "posOnRail", mid);
        for (bool front : {true, false}) {
            const auto end = rail.offset(c,p,front ? .3f : -.3f);
            point(v, front ? "frontPos" : "backPos", end == Double3{} ? mid : end);
        }
    }
}
}  // namespace

void syncObjects(EntityView& v, const Entity& e, bool changed) {
    const std::string_view t = v.type;
    if (e.cart) {
        v.extractObjects = true;
        if (t == "tnt_minecart" && e.lastEvent == 70) v.data.set("fuse", std::max(0, 80 - (e.age - e.eventAge)));
    } else if (e.boatStatus >= 0 || (e.age == 0 && t.size() > 5 && (t.substr(t.size()-5) == "_boat" || t.substr(t.size()-5) == "_raft"))) {
        if (v.variant.empty()) {
            const bool chest = t.find("_chest_") != t.npos;
            v.variant = (chest ? "chest_boat/" : "boat/") + v.type.substr(0,v.type.size() - (chest ? 11 : 5));
            auto& texture = v.data["hullTexture"];
            texture.type = Nbt::String, texture.text = "textures/entity/" + v.variant + ".png";
        }
        v.data.set("isUnderWater", e.boatStatus == 1 || e.boatStatus == 2);
        v.data.set("hasControllingPassenger", e.paddlePositions[0] != 0 || e.paddlePositions[1] != 0);
        real(v, "bubbleAngleO", e.oldBubbleAngle);
        real(v, "currentBubbleAngle", e.bubbleAngle);
        real(v, "leftPaddle", e.paddlePositions[0]);
        real(v, "rightPaddle", e.paddlePositions[1]);
    } else if (e.bolt) v.data.set("seed", e.bolt->seed);
    else if (t == "arrow" || t == "spectral_arrow") {
        static const int field = entityField("AbstractArrow.IN_GROUND");
        const bool ground = motion::value<bool>(e,field);
        // 블록 충돌은 메타데이터가 오기 전에 이 틱의 마지막에 일어날 수 있다.
        if (ground != bool(v.i("IN_GROUND"))) {
            if (ground && e.inGroundTime == 0) v.data.set("shakeTime", 7);
            else if (ground && e.age > 1 && !v.i("shakeTime")) v.data.set("shakeTime", 6);
            v.data.set("IN_GROUND", ground);
            v.data.set("wasInGround", ground);
        }
    } else if (t == "end_crystal") v.data.set("time", e.crystalTime);
    else if (t == "evoker_fangs" && e.lastEvent == 4) {
        v.data.set("clientSideAttackStarted", 1);
        v.data.set("lifeTicks", 22 - (e.age - e.eventAge));
    } else if (t == "tnt") {
        static const int fuse = entityField("PrimedTnt.DATA_FUSE_ID");
        v.data.set("DATA_FUSE_ID", motion::value<int>(e, fuse));
    } else if (t == "fireball" || t == "small_fireball") {
        // AbstractHurtingProjectile.tick이 클라이언트에서도 매 틱 불을 붙인다.
        v.extractObjects = true;
        if (changed || e.age == 1) v.data.set("displayFireAnimation", e.age > 0 || (v.i("DATA_SHARED_FLAGS_ID") & 1));
    } else if (changed) {
        if (t == "item") real(v,"bobOffset",e.bobOffset);
        if (t == "cushion") v.variant = "textures/entity/cushion/" + v.str("DATA_COLOR", "white") + "_cushion.png";
        v.extractObjects = t == "item_frame" || t == "glow_item_frame" || t == "painting" || t == "fishing_bobber" ||
            t == "falling_block" || t == "item" || t == "ominous_item_spawner" || t == "experience_orb" || t == "wither_skull" ||
            t == "dragon_fireball" || t == "eye_of_ender" || t == "shulker_bullet";
    }
}

void extractObjects(EntityView& v, const Entity& e, const EntityExtract& c) {
    const std::string_view t = v.type;
    const bool changed = v.extractedRevision != v.revision || v.extractedEpoch != c.registryEpoch;
    if (e.cart) cart(v, e, c, changed);
    else if (t == "painting") picture(v, e, c, changed);
    else if (t == "item_frame" || t == "glow_item_frame") frame(v, c, changed);
    else if (t == "fishing_bobber") hook(v, e, c);
    else if (t == "item" || t == "ominous_item_spawner") itemBounds(v, c, changed);
    else if (t == "falling_block") {
        const int state = e.spawnData;
        const bool hidden = c.blocks && (state < 0 || state >= c.blocks->size() || !(*c.blocks)[state].is(BlockFacts::HasModel));
        v.data.set("levelBlockState", hidden ? state : c.world ? c.world->block(mth::floor(e.pos[0]), mth::floor(e.pos[1]), mth::floor(e.pos[2])) : -1);
    } else if (t == "experience_orb") v.light = (v.light & ~255) | std::min((v.light & 255) + (7 << 4), 15 << 4);
    else v.light |= 15 << 4;
}
}  // namespace mc::entity
