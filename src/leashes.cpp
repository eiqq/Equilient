#include "leashes.h"
#include "camera.h"
#include "entity_motion.h"
#include "entity_render.h"
#include "gen/packet_ids.h"
#include "world.h"
#include "rows.h"

#include <algorithm>

namespace mc {
namespace {
using motion::value;
enum LeashFlags { Attachable = 1, AtEye = 2, Living = 4, Precise = 8 };

Double3 add(Double3 a, const Double3& b) {
    for (int i = 0; i < 3; ++i) a[i] += b[i];
    return a;
}
Double3 turn(Double3 p, float angle, int i = 0, int j = 2) {
    const double c = mth::cos(angle), s = mth::sin(angle);
    const double a = p[i], b = p[j];
    p[i] = a*c + b*s;
    p[j] = b*c - a*s;
    return p;
}
float body(const Entity& e, float t) { return -mth::lerp(t, e.oldBodyYRot, e.bodyYRot) * kDegToRad; }

Double3 anchor(const Double3& pos) {
    // 패킷은 울타리 블록의 정수 좌표를 준다.
    return {std::floor(pos[0])+0.5,std::floor(pos[1])+0.375,std::floor(pos[2])+0.5};
}
Double3 knotPos(const Entity& e, float t) {
    auto a = e.age == 0 ? e.old : anchor(e.old);
    const auto b = anchor(e.pos);
    for (int i = 0; i < 3; ++i) a[i] = mth::lerp(double(t),a[i],b[i]);
    return a;
}

int flags(const Entity& e) {
    static const int field = entityField("Entity.DATA_SHARED_FLAGS_ID");
    return value<int>(e, field);
}

Double3 playerHand(const Entity& e, const EntitySize& size, float t, bool local) {
    static const int arm = entityField("Avatar.DATA_PLAYER_MAIN_HAND"), poseId = entityField("Entity.DATA_POSE"),
                     living = entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS");
    const auto* hand = e.get<std::string>(arm);
    const double sign = hand && *hand == "left" ? 1 : -1;
    const float pitch = -mth::lerp(t * 0.5f, e.xRot, e.oldXRot) * kDegToRad;
    auto p = e.at(t);
    if (local) {
        const float yaw = -mth::lerp(t * 0.5f, e.yRot, e.oldYRot) * kDegToRad;
        p[1] += size.eyeHeight;
        return add(p, turn(turn({0.39*sign, -0.6, 0.3}, pitch, 1, 2), yaw));
    }
    const auto* pose = e.get<std::string>(poseId);
    const double x = 0.22 * sign;
    Double3 offset;
    if ((flags(e) & 128) || (value<int>(e, living) & 4)) {
        const float yaw = -(t == 1 ? e.headYRot : mth::rotLerp(t, e.oldHeadYRot, e.headYRot)) * kDegToRad;
        const float c = mth::cos(e.pitch(t) * kDegToRad);
        const double dx = mth::sin(yaw) * c, dz = mth::cos(yaw) * c;
        const double vx = e.motion[0], vz = e.motion[2];
        const double len = vx*vx + vz*vz, look = dx*dx + dz*dz;
        float roll = 0;
        if (len > 0 && look > 0) {
            const double dot = (vx*dx + vz*dz) / std::sqrt(len * look), cross = vx*dz - vz*dx;
            roll = float((cross > 0 ? 1 : cross < 0 ? -1 : 0) * std::acos(dot));
        }
        offset = turn(turn({x, -0.11, 0.85}, -roll, 0, 1), pitch, 1, 2);
    } else if (pose && (*pose == "swimming" || *pose == "fall_flying")) {
        offset = turn({x, 0.2, -0.15}, pitch, 1, 2);
    } else {
        offset = {x, (e.pos[1] + size.height) - e.pos[1] - 1, pose && *pose == "crouching" ? -0.2 : 0.07};
    }
    return add(p, turn(offset, body(e,t)));
}

// 타는 자리와 달리 고삐는 앞자리의 틱 사이 높이를 double로 쓴다.
Double3 camel(const Entity& e, const EntitySize& size, float t) {
    static const int pose = entityField("Camel.LAST_POSE_CHANGE_TICK"), age = entityField("AgeableMob.DATA_BABY_ID");
    const auto changed = value<std::int64_t>(e, pose);
    const bool sit = changed < 0, baby = value<bool>(e, age);
    const auto elapsed = std::int64_t(std::uint64_t(e.gameTime) - (sit ? 0 - std::uint64_t(changed) : std::uint64_t(changed)));
    const float scale = baby ? 0.6f : 1.f;
    const float span = scale*1.43f, drop = span - scale*0.2f, bottom = span - drop;
    const int duration = sit ? 40 : 52;
    double y = size.height - (baby ? 0.09375 : 0.375);
    if (elapsed < duration) {
        const float time = std::clamp(float(elapsed)+t, 0.f, float(duration)), split = sit ? 28.f : 24.f;
        const float bend = span - (sit ? 0.5f : 0.6f)*drop;
        if (time < split) y += mth::lerp(time/split, sit ? span : bottom-span, sit ? bend : bottom-bend);
        else y += mth::lerp((time-split)/(float(duration)-split), sit ? bend : bottom-bend, sit ? bottom : 0.f);
    } else if (sit) y += bottom;
    return {0, y-0.2f*scale, size.width*0.56f};
}
}  // namespace

Leashes::Leashes(const std::filesystem::path& table) {
    Rows file(table);
    for (std::string line; getline(file,line);) {
        if (line.empty() || line[0] != 'T') continue;
        Rows in(std::string_view(line).substr(2));
        int id = -1;
        std::string name;
        Rule r;
        auto& a = r.attach;
        auto& h = r.hold;
        if (!(in >> id >> name >> r.fireproof >> r.flags >> r.y >> r.z >> a.shift >> a.depth >> a.side >> a.height
                 >> h.shift >> h.depth >> h.side >> h.height) || id != int(rules.size()))
            throw std::runtime_error("고삐 종류표 오류: " + line);
        if (name == "minecraft:player") r.hand = Rule::Player;
        else if (name == "minecraft:villager" || name == "minecraft:wandering_trader") r.hand = Rule::Villager;
        else if (name == "minecraft:leash_knot") r.hand = Rule::Knot, knot = id;
        if (name == "minecraft:happy_ghast") happy = id;
        if (name == "minecraft:sniffer") r.extraWidth = r.extraHeight = 0.6f;
        else if (name == "minecraft:illusioner") r.extraWidth = 3.f;
        else if (name == "minecraft:trident") r.extraWidth = r.extraHeight = 1.5f;
        r.camel = name == "minecraft:camel" || name == "minecraft:camel_husk";
        if (name == "minecraft:glow_squid") r.light = Rule::GlowSquid;
        else if (name == "minecraft:glow_item_frame") r.light = Rule::GlowFrame;
        else if (name == "minecraft:experience_orb") r.light = Rule::Orb;
        else if (name == "minecraft:allay" || name == "minecraft:blaze" || name == "minecraft:dragon_fireball" ||
                 name == "minecraft:eye_of_ender" || name == "minecraft:fireball" || name == "minecraft:magma_cube" ||
                 name == "minecraft:shulker_bullet" || name == "minecraft:small_fireball" || name == "minecraft:vex" ||
                 name == "minecraft:wither" || name == "minecraft:wither_skull") r.light = Rule::Full;
        rules.push_back(r);
    }
    if (rules.empty()) throw std::runtime_error("고삐 종류표를 읽을 수 없음: " + table.u8string());
}

void Leashes::unlink(int id) {
    if (!buckets[bucket(id)]) return;
    for (auto it = links.begin(); it != links.end(); ++it) if (it->id == id) {
        --buckets[bucket(id)];
        links.erase(it);
        return;
    }
}

void Leashes::remove(int id, const Entities& entities) {
    unlink(id);
    // 이미 찾은 주인은 시야에서 사라져도 자바 쪽 참조가 남는다. 같은 번호가 새로 와도 바뀌지 않는다.
    std::shared_ptr<Entity> kept;
    for (auto& link : links) if (link.dest == id && link.resolved && !link.removed) {
        if (!kept) {
            const auto* e = entities.find(id);
            if (!e) return;
            kept = std::make_shared<Entity>();
            auto& k = *kept;
            k.id = id; k.type = e->type; k.age = e->age; k.data = e->data; k.attributes = e->attributes;
            if (const auto head = e->equipment.find("head"); head != e->equipment.end()) k.equipment.insert(*head);
            k.old = e->old; k.pos = e->pos; k.motion = e->motion; k.local = e->local;
            k.oldYRot = e->oldYRot; k.yRot = e->yRot; k.oldXRot = e->oldXRot; k.xRot = e->xRot;
            k.oldBodyYRot = e->oldBodyYRot; k.bodyYRot = e->bodyYRot; k.standAnim = e->standAnim;
            k.oldHeadYRot = e->oldHeadYRot; k.headYRot = e->headYRot;
            if (e->display) {
                k.display = std::make_unique<DisplayState>();
                k.display->brightness = e->display->brightness;
                k.display->width = e->display->width;
                k.display->height = e->display->height;
            }
        }
        link.removed = kept;
    }
}

bool Leashes::handle(int packet, Reader r, const Entities& entities) {
    namespace in = packets::play_in;
    if (packet == in::SET_ENTITY_LINK) {
        const int id = r.i32(), dest = r.i32();
        unlink(id);
        const auto* e = entities.find(id);
        if (dest && e && (rules.at(std::size_t(e->type)).flags & Attachable)) {
            const auto it = std::lower_bound(links.begin(), links.end(), id, [](const Link& l,int i){ return l.id < i; });
            links.insert(it, Link{id,dest,false,{}});
            ++buckets[bucket(id)];
        }
        return true;
    }
    if (links.empty()) return false;
    if (packet == in::REMOVE_ENTITIES) {
        for (int n = r.varint(); n > 0; --n) remove(r.varint(), entities);
    } else if (packet == in::ADD_ENTITY) {
        remove(r.varint(), entities);
    } else if (packet == in::SET_PASSENGERS && entities.find(r.varint())) {
        for (int n = r.varint(); n > 0; --n) {
            const int id = r.varint();
            if (!buckets[bucket(id)]) continue;
            for (const auto& l : links) if (l.id == id && l.resolved) {
                const auto* e = entities.find(id);
                if (e && (rules[std::size_t(e->type)].flags & Living)) unlink(id);
                break;
            }
        }
    }
    return false;
}

const Entity* Leashes::holder(int id, const Entities& entities) const {
    const auto it = std::lower_bound(links.begin(),links.end(),id,[](const Link& l,int i){ return l.id < i; });
    if (it == links.end() || it->id != id) return nullptr;
    if (it->removed) return it->removed.get();
    const auto* h = entities.find(it->dest);
    if (h) it->resolved = true;
    return h;
}

bool Leashes::visible(const Entity& e, const Entities& entities, const Camera& camera, float t) const {
    if (!buckets[bucket(e.id)]) return false;
    const auto* h = holder(e.id, entities);
    if (!h) return false;
    auto bounds = [&](const Entity& obj, double margin) {
        const auto& rule = rules[std::size_t(obj.type)];
        const auto at = obj.type == knot ? knotPos(obj,t) : obj.at(t);
        const auto size = motion::size(obj);
        if (const auto head = obj.equipment.find("head"); head != obj.equipment.end() && head->second.item == "minecraft:dragon_head") margin += 0.5;
        const double w = (obj.display ? std::abs(obj.display->width) : size.width)*0.5 + rule.extraWidth + margin;
        const double y = rule.extraHeight + margin, height = obj.display ? obj.display->height : size.height;
        return Box{{at[0]-w,at[1]-y-(obj.type == happy ? height*0.5 : 0)+std::min(height,0.0),at[2]-w},  // 디스플레이의 크기는 음수이기도 하다
                   {at[0]+w,at[1]+y+std::max(height,0.0),at[2]+w}};
    };
    const auto a = bounds(e,0.5), b = bounds(*h,0);
    Float3 lo,hi;
    for (int i = 0; i < 3; ++i) {
        lo[i] = float(std::min(a.min[i],b.min[i])-camera.position[i]);
        hi[i] = float(std::max(a.max[i],b.max[i])-camera.position[i]);
    }
    return camera.sees(lo[0],lo[1],lo[2],hi[0],hi[1],hi[2]);
}

void Leashes::fill(EntityView& view, const Entity& e, const Entities& entities, const World& world, bool firstPerson) const {
    if (e.type == knot) {
        view.pos = anchor(e.pos);
        view.prevPos = e.age == 0 ? e.old : anchor(e.old);
    } else if (e.type == happy) {
        static const int field = entityField("HappyGhast.IS_LEASH_HOLDER");
        view.data.set("isLeashHolder",value<bool>(e,field));
        view.data.set("isRidden",!e.passengers.empty());
    }
    const auto* h = buckets[bucket(e.id)] ? holder(e.id,entities) : nullptr;
    if (!h) return view.leashes.clear();
    extract(view,e,*h,firstPerson,&world,[](const World* w,int x,int y,int z) {
        return (w->skyLight(x,y,z)<<20) | (w->blockLight(x,y,z)<<4);
    });
}

void Leashes::extract(EntityView& v, const Entity& e, const Entity& h, bool firstPerson, const World* world, Light sample) const {
    const auto& src = rules[std::size_t(e.type)];
    const auto& dst = rules[std::size_t(h.type)];
    const auto size = motion::size(e), held = motion::size(h);
    const float t = v.partialTick;
    // 갓 온 몹은 absSnapTo가 눈의 이전 위치(xo)만 맞춘다. 본체 행렬의 xOld는 아직 0이다.
    const auto fresh = [](const Entity& ent, const Rule& r) {
        return !ent.age && (r.flags & Living) && ent.old == Double3{};
    };
    const auto at = dst.hand == Rule::Knot ? knotPos(h,t) : fresh(h,dst) ? h.pos : h.at(t);
    // 디스플레이가 빛을 덮어써도 하늘빛은 눈 위치의 월드 값이다.
    auto light = [&](const Entity& ent, const Rule& r, Double3 p, float eye) {
        const int packed = sample(world,mth::floor(p[0]),mth::floor(p[1]+eye),mth::floor(p[2]));
        int block = (packed >> 4) & 15;
        if (r.light == Rule::Full || (!r.fireproof && (flags(ent)&1))) block = 15;
        if (r.light == Rule::GlowSquid) {
            static const int dark = entityField("GlowSquid.DATA_DARK_TICKS_REMAINING");
            block = std::max(block, int(mth::clampedLerp(1.f - float(value<int>(ent,dark))/10.f, 0.f, 15.f)));
        } else if (r.light == Rule::GlowFrame) block = std::max(block,5);
        else if (r.light == Rule::Orb) block = std::min(block+7,15);
        else if (ent.display && ent.display->brightness != -1) block = (ent.display->brightness >> 4) & 15;
        return (packed & 0xf00000) | (block << 4);
    };
    const auto origin = e.at(t);
    const bool snapped = fresh(e,src);
    const int startLight = light(e,src,snapped ? e.pos : origin,size.eyeHeight), endLight = light(h,dst,at,held.eyeHeight);
    const auto line = [&](const Double3& start, Double3 end, bool slack) {
        if (snapped) for (int j = 0; j < 3; ++j)
            end[j] = (origin[j]+start[j]) + (end[j]-(e.pos[j]+start[j]));
        return EntityLeash{start,end,startLight,endLight,slack};
    };
    const float angle = (src.flags & Living) ? body(e,t) : -mth::lerp(t,e.oldYRot,e.yRot) * kDegToRad;
    if (src.attach.depth && dst.hold.depth) {
        v.leashes.resize(4);
        const float yaw = body(h,t);
        for (int i = 0; i < 4; ++i) {
            auto corner = [i](const Quad& q, const EntitySize& d) -> Double3 {
                return {(i<2 ? -q.side : q.side)*d.width, q.height*d.height,
                        (i==0 || i==3 ? q.depth : -q.depth)*d.width + q.shift*d.width};
            };
            v.leashes[i] = line(turn(corner(src.attach,size),angle),add(at,turn(corner(dst.hold,held),yaw)),false);
        }
        return;
    }
    Double3 offset;
    if (src.camel) offset = camel(e,size,t);
    else {
        const float base = (src.flags & AtEye) ? size.eyeHeight : size.height;
        if (src.flags & Precise) offset = {0,src.y*base,src.z*size.width};
        else offset = {0,float(src.y)*base,float(src.z)*size.width};
    }
    Double3 end = at;
    switch (dst.hand) {
        case Rule::Knot: end[1] += 0.2; break;
        case Rule::Villager: end = add(at,turn({0,(h.pos[1]+held.height)-h.pos[1]-1,0.2},body(h,t))); break;
        case Rule::Player: end = playerHand(h,held,t,firstPerson && h.local); break;
        case Rule::Ordinary: end[1] += held.eyeHeight*0.7; break;
    }
    v.leashes.resize(1);
    v.leashes[0] = line(turn(offset,angle),end,true);
}
}  // namespace mc
