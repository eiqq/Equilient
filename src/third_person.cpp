#include "third_person.h"
#include "entity_motion.h"

#include <algorithm>
#include <limits>

namespace mc {
namespace camera_data {
int shape(int state);
float distance(int type);
}
namespace {

bool living(const Entity& e) {
    static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
    const auto& fields = entityType(e.type).fields;
    return std::size_t(health) < fields.size() && fields[health].name == "LivingEntity.DATA_HEALTH_ID";
}

const Int3* sleeping(const Entity& e) {
    static const int bed = entityField("LivingEntity.SLEEPING_POS_ID");
    return living(e) ? e.get<Int3>(bed) : nullptr;
}

int bedDirection(const Game& game, const Int3& pos) {
    const int dir = camera_data::shape(game.world.block(pos[0], pos[1], pos[2])) >> 4;
    return dir ? dir : -1;
}

const std::string& localPose(const Entity& e, int physical) {
    static const std::string poses[] = {"standing", "fall_flying", "sleeping", "swimming", "spin_attack", "crouching"};
    static const int pose = entityField("Entity.DATA_POSE");
    if (const auto* name = e.get<std::string>(pose); name && (physical < 0 || *name == "sleeping" || *name == "dying")) return *name;
    if (sleeping(e)) return poses[2];
    static const int flags = entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS");
    if (!e.rides() && physical != PlayerPhysics::Swimming && physical != PlayerPhysics::FallFlying &&
        (motion::value<int>(e,flags) & 4)) return poses[PlayerPhysics::SpinAttack];
    return poses[!e.rides() && physical >= 0 && physical <= PlayerPhysics::Crouching ? physical : 0];
}

EntitySize playerSize(const Entity& e, const std::string& pose) {
    EntitySize d = entityType(e.type).size(pose);
    if (pose != "sleeping" && pose != "dying") {
        const float s = e.scale();
        d = {d.width*s, d.height*s, d.eyeHeight*s};
    }
    return d;
}

float zoom(const Entity& e) {
    static const std::string distance = "minecraft:camera_distance";
    if (!living(e)) return 4;
    const float value = float(e.attribute(distance, camera_data::distance(e.type)));
    return e.scale() * (std::isnan(value) ? 0.0f : std::clamp(value, 0.0f, 32.0f));
}

bool playerOnBoard(const Entities& entities, const Entity& e, std::size_t& budget) {
    if (entityType(e.type).name == "minecraft:player") return true;
    for (int id : e.passengers) {
        if (!budget) break;
        --budget;
        if (const auto* rider = entities.find(id); rider && playerOnBoard(entities,*rider,budget)) return true;
    }
    return false;
}

double lengthSquared(const Double3& d) { return d[0]*d[0] + d[1]*d[1] + d[2]*d[2]; }

// 조준선과 달리 VISUAL은 유리를 통과하고 울타리의 윗부분에 막히지 않는다.
double intersectVisual(const Blocks& blocks, int state, const Int3& cell, const Double3& from,
                       const Double3& delta, double bottom, bool descending) {
    const auto& f = blocks[state];
    int id = f.collision;
    const int kind = camera_data::shape(state) & 15;
    if (kind == 1) return 1;
    if (kind == 2) id = 1;
    else if (kind == 3) id = f.outline;
    const bool lower = kind >= 4 && (descending || bottom <= cell[1] + 1.0 - 1e-5f);
    if (lower && (kind != 5 || bottom <= double(cell[1]) - 1e-5f)) return 1;
    constexpr Box scaffold{{0,0,0},{1,.125,1}};
    const auto& shape = blocks.shape(id);
    const Box* list = lower ? &scaffold : shape.data();
    const std::size_t n = lower ? 1 : shape.size();
    if (!n) return 1;
    constexpr double eps = 1e-7;
    const auto offset = f.shapeOffset ? motion::shapeOffset(f,cell) : Double3{};
    double t = 1;
    for (std::size_t j=0; j<n; ++j) {
        Box box = list[j];
        bool inside = true;
        for (int k=0; k<3; ++k) {
            box.min[k] += offset[k], box.max[k] += offset[k];
            const double pos = from[k] + .001*delta[k] - cell[k];
            inside &= box.min[k] <= pos && pos < box.max[k];
            box.min[k] += cell[k], box.max[k] += cell[k];
        }
        if (inside) return .001;
        const auto within = [&](int k, double u) {
            const double x = from[k] + u*delta[k];
            return box.min[k]-eps < x && x < box.max[k]+eps;
        };
        for (int k=0; k<3; ++k) {
            if (std::abs(delta[k]) <= eps) continue;
            const double u = ((delta[k] > 0 ? box.min[k] : box.max[k]) - from[k]) / delta[k];
            if (0 < u && u < t && within((k+1)%3,u) && within((k+2)%3,u)) t = u;
        }
    }
    return t;
}

// 먼저 맞은 면의 번호와 유체는 필요 없다. 모서리를 지날 때는 Z, Y, X 순서다.
float clipped(const Game& game, const Double3& eye, const Float3& forward, int corner, float jitter,
              float distance, double bottom, bool descending) {
    Double3 from, delta, next, step;
    Int3 cell, sign;
    for (int i=0; i<3; ++i) {
        from[i] = eye[i] + ((corner >> i & 1) ? jitter : -jitter);
        const double to = from[i] + double(forward[i]) * -distance;
        delta[i] = to - from[i];
        const double a = mth::lerp(-1e-7,from[i],to), d = mth::lerp(-1e-7,to,from[i]) - a;
        cell[i] = mth::floor(a);
        sign[i] = (d>0) - (d<0);
        step[i] = d == 0 ? std::numeric_limits<double>::max() : sign[i] / d;
        const double fraction = a-cell[i];
        next[i] = step[i] * (sign[i] > 0 ? 1-fraction : fraction);
    }
    if (lengthSquared(delta) < 1e-7) return distance;
    for (;;) {
        const int state = game.world.block(cell[0],cell[1],cell[2]);
        if (state) {
            const double t = intersectVisual(game.blocks,state,cell,from,delta,bottom,descending);
            if (t < 1) {
                const Double3& start = MC >= 260400 ? from : eye;  // 26.4 는 쏜 자리에서 잰다
                for (int i=0; i<3; ++i) delta[i] = from[i] + t*delta[i] - start[i];
                const float d = float(lengthSquared(delta));
                return d < distance*distance ? std::sqrt(d) : distance;
            }
        }
        const int i = next[0] < next[1] ? (next[0] < next[2] ? 0 : 2) : (next[1] < next[2] ? 1 : 2);
        if (next[i] > 1) return distance;
        cell[i] += sign[i], next[i] += step[i];
    }
}

}  // namespace

void ThirdPerson::tick(const Game& game, const PlayerPhysics* physics, bool atOnce) {
    const auto* e = game.cameraEntity();
    if (!e) return;
    const bool local = e->id == game.playerId && physics && !e->rides();
    const auto d = local ? playerSize(*e,localPose(*e,physics->pose)) : motion::size(*e);
    oldEye = eye;
    eye += (d.eyeHeight - eye) * .5f;
    if (atOnce) eye = oldEye = d.eyeHeight;
}

void ThirdPerson::move(Camera& camera, float forward, float up, float right) {
    const Float3 offset = camera.rotation.rotate({right,up,-forward});
    for (int i=0; i<3; ++i) camera.position[i] += offset[i];
}

float ThirdPerson::getMaxZoom(const Game& game, const Camera& camera, float distance, bool descending, float corner) {
    const auto* e = game.cameraEntity();
    const double bottom = e ? e->pos[1] : camera.position[1];
    const auto forward = camera.rotation.rotate({0,0,-1});
    for (int i=0; i<8 && distance > 0; ++i)
        distance = clipped(game,camera.position,forward,i,corner,distance,bottom,descending);
    return distance;
}

Camera ThirdPerson::setup(const Game& game, float partial) const {
    if (game.tweaks.place) return game.tweaks.place->at(partial);
    Camera c;
    const auto* followed = game.tweaks.follow == ViewTweaks::kNobody ? nullptr : game.entities.find(game.tweaks.follow);
    const auto* e = followed ? followed : game.cameraEntity();
    if (!e) return c;
    const CameraType kind = followed ? CameraType::FirstPerson : type;
    const auto* mount = !e->rides() ? nullptr : game.entities.find(e->vehicle);
    if (!game.running()) {
        std::size_t budget = game.entities.size();
        if (!playerOnBoard(game.entities,*e,budget)) partial = 1;
    }
    const bool head = e->id != game.playerId && living(*e);
    float yaw = head ? (partial == 1 ? e->headYRot : mth::rotLerp(partial,e->oldHeadYRot,e->headYRot)) : e->yaw(partial);
    float pitch = e->pitch(partial);
    Double3 pos = e->at(partial);
    const float height = followed ? motion::size(*e).eyeHeight : mth::lerp(partial,oldEye,eye);
    if (mount && mount->cart && !mount->cart->current.empty()) {
        const Double3 cart = motion::minecartAt(*mount,partial).position;
        pos = riderPosition(*mount,*e,0);
        for (int i=0; i<3; ++i) pos[i] = cart[i] + (pos[i] - mount->pos[i] + (i == 1 ? height : 0));
    } else pos[1] += height;
    if (kind == CameraType::Front) yaw += 180, pitch = -pitch;
    if (kind != CameraType::FirstPerson) {
        c.look(pos,yaw,pitch);
        static const int flags = entityField("Entity.DATA_SHARED_FLAGS_ID");
        const bool shift = e->id == game.playerId ? (game.entities.context.keys & PlayerPhysics::Shift) != 0 : (motion::value<int>(*e,flags) & 2) != 0;
        float d = zoom(*e);
        if (mount && living(*mount)) d = std::max(d,zoom(*mount));
        move(c,-getMaxZoom(game,c,d,shift,corner),0,0);
    } else if (const auto* bed = sleeping(*e)) {
        const int dir = bedDirection(game,*bed);
        c.look(pos,dir == 3 ? -180.0f : dir == 4 ? -90.0f : dir == 5 ? 90.0f : 0.0f,0);
        move(c,0,.15f,0);
    } else c.look(pos,yaw,pitch);
    return c;
}

bool ThirdPerson::shouldRender(const Game& game, const Entity& e, const Camera& camera, double viewScale) const {
    if (game.tweaks.follow == e.id && e.id != ViewTweaks::kNobody) return false;  // 그 눈 안에 카메라가 있다
    if (game.cameraEntity() != &e) return e.id != game.playerId;
    if (firstPerson(game) && !sleeping(e)) return false;
    if (e.id != game.playerId) return true;
    const auto d = size.height > 0 ? size : motion::size(e);
    const auto extent = [&](int i) { return (e.pos[i]+d.width*.5) - (e.pos[i]-d.width*.5); };
    const double range = (extent(0) + ((e.pos[1]+d.height)-e.pos[1]) + extent(2)) / 3 * (64*viewScale);
    return lengthSquared({e.pos[0]-camera.position[0],e.pos[1]-camera.position[1],e.pos[2]-camera.position[2]}) < range*range;
}

namespace {

bool sameTag(const Nbt& a, const Nbt& b) {
    if (a.type != b.type || a.integer != b.integer || a.real != b.real || a.text != b.text || a.numbers != b.numbers ||
        a.list.size() != b.list.size() || a.fields.size() != b.fields.size()) return false;
    for (std::size_t i=0; i<a.list.size(); ++i) if (!sameTag(a.list[i],b.list[i])) return false;
    for (std::size_t i=0; i<a.fields.size(); ++i)
        if (a.fields[i].first != b.fields[i].first || !sameTag(a.fields[i].second,b.fields[i].second)) return false;
    return true;
}

bool sameStack(const ItemStack& a, const ItemStack& b) {
    return a.item == b.item && a.count == b.count && a.components.size() == b.components.size() &&
        std::equal(a.components.begin(),a.components.end(),b.components.begin(),
            [](const auto& x, const auto& y) { return x.first == y.first && sameTag(x.second,y.second); });
}

void setPose(EntityView& v, const std::string& pose) {
    v.pose = pose;
    auto it = v.data.find("DATA_POSE");
    if (it != v.data.end() && it->second.text == pose) return;
    auto& n = v.data["DATA_POSE"];
    n.type = Nbt::String, n.text = pose;
}

void setFloat(EntityView& v, std::string_view key, float value) {
    const auto it = v.data.find(key);
    if (it != v.data.end() && it->second.real == value) return;
    auto& n = v.data[key];
    n.type = Nbt::Float, n.real = value;
}

}  // namespace

void ThirdPerson::moved(const PlayerPhysics& p) {
    body = {p.pose,p.crouching,p.swimming,p.sprinting,p.fallFlying,p.autoSpinAttack,p.inWater};
}

void ThirdPerson::tickBody(EntityView& v, const Game& game, const Interaction& play) {
    const Entity* e = game.entities.find(game.playerId);
    if (!e) return;
    const bool fresh = v.revision < 0;
    if (fresh) sourceLooks = dressedTick = -1;
    Body p = body;
    const auto& pose = localPose(*e,p.pose);
    if (p.pose < 0) {
        static const int flags = entityField("Entity.DATA_SHARED_FLAGS_ID");
        const int bits = motion::value<int>(*e,flags);
        p = {-1,pose=="crouching",(bits&16)!=0,(bits&8)!=0,(bits&128)!=0,pose=="spin_attack",e->inWater};
    }
    const bool riding = e->rides(), flying = !riding && p.fallFlying;
    const float previousHead = fresh ? e->oldYRot : v.headYaw;
    // 수영 보간은 이동 전 자세로, 날개와 장비는 이동 후 값으로 갱신한다.
    const bool swimming = v.pose == "swimming" || (v.pose == "fall_flying" && !v.flying());
    v.crouching = !riding && p.crouching;
    v.inWater = riding ? e->inWater : p.inWater;
    v.spin = !riding && (p.autoSpinAttack || pose == "spin_attack");
    v.data.set("localPlayer",1);
    v.data.set("isVisuallySwimming",swimming);
    v.data.set("isFallFlying",flying);
    v.data.set("isUsingItem",play.usingItem());
    if (sourceLooks != e->looks) ++bodyLooks, dressedTick = -1;
    v.looks = sourceLooks;
    // Shift 첫 틱은 충돌 상자가 먼저 낮아지고, 날개·몸은 다음 틱에 숙여진다.
    static const std::string standing = "standing";
    const bool delayed = pose == "crouching" && !v.crouching;
    if (delayed && v.revision != e->revision) {
        const int before = v.tickCount;
        v.tickCount = e->age;
        mc::tick(v,*e);
        v.tickCount = before;
    }
    setPose(v,delayed ? standing : pose);
    mc::tick(v,*e);
    sourceLooks = e->looks;
    v.looks = bodyLooks;
    if (delayed) v.pose = pose;
    else setPose(v,pose);
    size = playerSize(*e,pose);
    v.width = size.width, v.height = size.height, v.eyeHeight = size.eyeHeight;
    v.prevHeadYaw = previousHead, v.headYaw = e->yRot;
    v.data.set("isVisuallySwimming",pose == "swimming" || (pose == "fall_flying" && !flying));
    v.data.set("DATA_SHARED_FLAGS_ID",(v.i("DATA_SHARED_FLAGS_ID") & ~(8|16|128)) |
               (p.sprinting?8:0) | (p.swimming?16:0) | (flying?128:0));
    v.data.set("DATA_LIVING_ENTITY_FLAGS",(v.spin?4:0) | (play.usingItem() ? (play.usedHand() ? 3 : 1) : 0));
    if (play.usingItem()) v.animations["useItem"] = v.tickCount - (play.useDuration()-play.useRemaining());
    v.invisible = (v.i("DATA_SHARED_FLAGS_ID") & 32) != 0;
    if (const auto* mount = riding ? game.entities.find(e->vehicle) : nullptr; mount && living(*mount)) {
        setFloat(v,"vehiclePrevBodyYaw",mount->oldBodyYRot);
        setFloat(v,"vehicleBodyYaw",mount->bodyYRot);
    } else v.data.erase("vehicleBodyYaw");
}

void ThirdPerson::frame(EntityView& v, const Game& game, const Interaction& play, const Camera& camera,
                        float partial, int modelParts, bool hideHud) {
    v.partialTick = partial, v.camera = camera.position, v.cameraRotation = camera.rotation;
    const auto* e = game.cameraEntity();
    v.data.set("hideHud",hideHud);
    v.data.set("cameraEntity",e && e->id == v.id);
    if (!e || v.id != e->id) return;
    if (const auto* bed = sleeping(*e)) v.data.set("bedOrientation",bedDirection(game,*bed));
    if (e->id != game.playerId) return;
    // 내 이름은 팀 규칙보다 카메라 제외가 우선이다. 이름 아래 점수는 별도로 판정한다.
    v.data.set("showName",0);
    v.data.set("isSpectator",game.spectator());
    v.seeInvisible = game.spectator() || (v.i("allied") && v.i("friendlyInvisibles"));
    if (modelParts >= 0) v.data.set("DATA_PLAYER_MODE_CUSTOMISATION",modelParts);
    v.pitch = e->xRot, v.prevPitch = e->oldXRot, v.yaw = e->yRot, v.prevYaw = e->oldYRot;
    if (v.tickCount == dressedTick) return;
    dressedTick = v.tickCount;
    const auto& inv = play.inventory;
    const auto equip = [&](const char* slot, const ItemStack& stack) {
        if (sameStack(v.item(slot),stack)) return;
        v.equipment[slot] = stack;
        v.looks = ++bodyLooks;
    };
    equip("mainhand",inv.hand());
    equip("offhand",inv.hand(1));
    equip("feet",inv.item(36));
    equip("legs",inv.item(37));
    equip("chest",inv.item(38));
    equip("head",inv.item(39));
}

}  // namespace mc
