#include "waypoints.h"

#include "entity_motion.h"
#include "gen/packet_ids.h"
#include "hud.h"

#include <algorithm>
#include <limits>

namespace mc {
namespace {

std::uint32_t idHash(const Uuid& id) {
    std::uint32_t hash = 0;
    for (int i = 0; i < 4; ++i) hash = (hash << 8) | unsigned(id[i] ^ id[i+4] ^ id[i+8] ^ id[i+12]);
    return hash;
}

bool hasPlayer(const Entity& e, const Entities& entities, int depth = 0) {
    if (entityType(e.type).name == "minecraft:player") return true;
    if (depth < Entities::kRiders) for (int id : e.passengers)
        if (const Entity* p = entities.find(id); p && hasPlayer(*p, entities, depth + 1)) return true;
    return false;
}

// 벡터는 가까이 있는 엔티티만 눈높이로 보간한다. 정렬에 쓰는 거리는 여전히 블록 가운데까지다.
Double3 aim(const Entity* e, const Double3& center, const Entities& entities, float partial, bool running) {
    if (!e) return center;
    double distance = 0;
    for (int i = 0; i < 3; ++i) distance += std::abs(std::floor(e->pos[i]) - (center[i] - 0.5));
    if (distance > 3) return center;
    if (!running && !hasPlayer(*e, entities)) partial = 1;
    Double3 eye{};
    for (int i = 0; i < 3; ++i) eye[i] = mth::lerp(double(partial), e->old[i], e->pos[i]);
    eye[1] += motion::size(*e).eyeHeight;
    return eye;
}

int horizon(float pitch, float fov) {
    if (pitch <= -90) return -1;
    if (pitch >= 90) return 1;
    const double y = std::tan(double(pitch * kDegToRad)) / std::tan(double(fov * 0.5f * kDegToRad));
    return (y > 1) - (y < -1);
}

int projected(const Mat4& m, const Double3& point, const Double3& camera) {
    const float x = float(point[0] - camera[0]), y = float(point[1] - camera[1]), z = float(point[2] - camera[2]);
    const auto mul = [&](int r) { return m.m[r]*x + (m.m[r+4]*y + (m.m[r+8]*z + m.m[r+12])); };
    const float inv = 1 / mul(3), screen = mul(1) * inv;
    const bool behind = mul(2) * inv > 1;
    const float height = behind ? -screen : screen;
    if (height < -1) return -1;
    if (height > 1) return 1;
    return behind ? (screen > 0) - (screen < 0) : 0;
}

}  // namespace

void Waypoints::link(const Uuid& id, int entity) {
    const auto hash = idHash(id), slot = (hash ^ (hash >> 16)) & mask;
    auto it = std::lower_bound(points.begin(), points.end(), slot, [&](const Target& t, unsigned s) { return t.slot(mask) < s; });
    for (; it != points.end() && it->slot(mask) == slot; ++it)
        if (!it->named && it->uuid == id) { it->entity = entity; return; }
}

// 같은 거리(특히 방위각끼리)는 ConcurrentHashMap 순서다. 확장 때 마지막 연속 구간 앞만 뒤집힌다.
void Waypoints::grow() {
    const unsigned bit = mask + 1;
    for (auto first = points.begin(); first != points.end();) {
        auto end = first + 1, last = first;
        for (; end != points.end() && end->slot(mask) == first->slot(mask); ++end)
            if (end->slot(bit) != last->slot(bit)) last = end;
        if (!first->tree) std::reverse(first, last);
        first = end;
    }
    mask += bit;
    std::stable_sort(points.begin(), points.end(), [&](const Target& a, const Target& b) { return a.slot(mask) < b.slot(mask); });
    for (auto first = points.begin(); first != points.end();) {
        auto end = first + 1;
        while (end != points.end() && end->slot(mask) == first->slot(mask)) ++end;
        if (first->tree && end - first <= 6) for (auto p = first; p != end; ++p) p->tree = false;
        first = end;
    }
}

void Waypoints::change(int op, Target t) {
    const auto slot = t.slot(mask);
    auto begin = std::lower_bound(points.begin(), points.end(), slot, [&](const Target& p, unsigned s) { return p.slot(mask) < s; });
    auto it = begin;
    for (; it != points.end() && it->slot(mask) == slot; ++it) {
        if (it->named != t.named || it->uuid != t.uuid || it->name != t.name) continue;
        if (op == 1) {
            points.erase(it);
        } else if (!op) {
            t.tree = it->tree;
            if (t.kind == Vec3i && !t.named) bind = true;
            *it = std::move(t);
        } else {
            // UPDATE는 그림과 색을 그대로 두며 종류가 바뀐 갱신도 무시한다.
            if (it->kind != t.kind) return;
            it->angle = t.angle;
            if (it->center == t.center) return;
            it->center = t.center;
        }
        order.clear();
        return;
    }
    if (op) return;
    const auto count = it - begin;
    if (t.kind == Vec3i && !t.named) bind = true;
    if (count && begin->tree) {
        t.tree = true;
        points.insert(begin, std::move(t));
    } else {
        if (count >= 8 && mask >= 63) {
            for (auto p = begin; p != it; ++p) p->tree = true;
            t.tree = true;
        }
        points.insert(it, std::move(t));
        if (count >= 8 && mask < 63) {
            const unsigned capacity = (mask + 1) * 8;
            while (mask + 1 < capacity) grow();
        }
    }
    if (points.size() >= (mask + 1) / 4 * 3) grow();
    order.clear();
}

bool Waypoints::handle(int packet, Reader r) {
    namespace in = packets::play_in;
    switch (packet) {
        case in::LOGIN: *this = {}; seenXp = true; return false;
        case in::RESPAWN:
            bind = seenXp = true;
            changedXp = jumpable = false;
            xpAge = 100;
            level = 0;
            experience = 0;
            return false;
        case in::ADD_ENTITY:
            if (!empty()) {
                const int id = r.varint();
                link(r.uuid(), id);
            }
            return false;
        case in::SET_EXPERIENCE: {
            const float progress = r.f32();
            const int nextLevel = r.varint();
            r.varint();  // 총 경험치
            // 첫 변화는 접속 직후의 동기화라서 위치 표시줄을 가리지 않는다.
            if (progress != experience) {
                if (changedXp) xpAge = 0;
                changedXp = true;
                experience = progress;
            }
            level = nextLevel;
            seenXp = true;
            return false;
        }
        case in::WAYPOINT: break;
        default: return false;
    }
    const int op = (r.varint() % 3 + 3) % 3;
    Target t;
    t.named = !r.boolean();
    if (t.named) {
        t.name = r.utf();
        for (char16_t c : utf16(t.name)) t.hash = t.hash * 31 + c;
    } else {
        t.uuid = r.uuid();
        t.hash = idHash(t.uuid);
    }
    t.style = wire::id(r);
    if (r.boolean()) {
        const auto* c = r.take(3);
        t.color = 0xff000000u | (unsigned(c[0]) << 16) | (unsigned(c[1]) << 8) | c[2];
    }
    t.kind = r.varint();
    switch (t.kind) {
        case Empty: break;
        case Vec3i: for (auto& v : t.center) v = r.varint() + 0.5; break;
        case Chunk:
            t.center[0] = int(unsigned(r.varint()) * 16 + 8) + 0.5;
            t.center[2] = int(unsigned(r.varint()) * 16 + 8) + 0.5;
            break;
        case Azimuth: t.angle = r.f32(); break;
        default: throw ProtocolError("위치 표시 종류가 잘못됨");
    }
    change(op, std::move(t));
    return true;
}

void Waypoints::tick(const Entities& entities) {
    if (xpAge < 100) ++xpAge;
    jumpable = false;
    const auto* player = entities.find(entities.playerId);
    if (!player || player->vehicle < 0) return;
    const auto* mount = entities.find(player->vehicle);
    if (!mount || !motion::controlled(*mount, entities)) return;
    const auto& type = entityType(mount->type).name;
    if (type.find("_boat") != type.npos || type.find("_raft") != type.npos) return;
    if (type == "minecraft:camel" || type == "minecraft:camel_husk") {
        static const int pose = entityField("Camel.LAST_POSE_CHANGE_TICK");
        const auto start = motion::value<std::int64_t>(*mount, pose);
        if (start < 0 || mount->gameTime - start < 52) return;
    }
    jumpable = true;
    jump = mount->jumpScale;
    cooldown = mount->dashCooldown;
}

Waypoints::Bar Waypoints::bar(const HudInput& in) const {
    const bool xp = in.survival && !in.spectator;
    if (in.jumpable && (empty() || in.jump > 0 || in.jumpCooldown > 0)) return Bar::Jump;
    if (!empty() && !(xp && in.ticksSinceExperience < 100)) return Bar::Locator;
    return xp ? Bar::Experience : Bar::Empty;
}

void Waypoints::sort(const Double3& pos) {
    if (!order.empty() && from == pos) return;
    from = pos;
    order.resize(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        order[i] = i;
        Target& p = points[i];
        if (p.kind == Chunk || p.kind == Vec3i) {
            const double x = pos[0] - p.center[0], z = pos[2] - p.center[2];
            const double y = pos[1] - (p.kind == Chunk ? std::floor(pos[1]) + 0.5 : p.center[1]);
            p.distance = x*x + y*y + z*z;
        } else p.distance = std::numeric_limits<double>::infinity();
    }
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const double x = points[a].distance, y = points[b].distance;
        return x == y ? a < b : x > y;
    });
}

Waypoints::Bar Waypoints::fill(HudInput& in, const Entities& entities, const Entity* viewer, const Camera& camera, float fov, bool running) {
    in.jumpable = jumpable;
    in.jump = jumpable ? jump : 0;
    in.jumpCooldown = jumpable ? cooldown : 0;
    if (seenXp) {
        in.ticksSinceExperience = xpAge;
        in.level = level;
        in.experience = experience;
        const unsigned n = unsigned(level);
        in.needsExperience = int(level >= 30 ? 112 + (n-30)*9 : level >= 15 ? 37 + (n-15)*5 : 7 + n*2) > 0;
    }
    const Bar result = bar(in);
    auto& out = in.waypoints;
    if (in.hidden || in.loading || empty() || (result != Bar::Locator && !(result == Bar::Experience && jumpable))) {
        out.clear();
        return result;
    }
    std::size_t used = 0;
    if (result == Bar::Locator && viewer) {
        if (bind) {
            entities.each([&](const Entity& e) { link(e.uuid, e.id); });
            bind = false;
        }
        sort(viewer->pos);
        const float yaw = mth::wrapDegrees(camera.yaw);
        const auto& eye = camera.position;
        Mat4 m;
        bool matrix = false;
        int pitch = 2;
        for (const auto i : order) {
            const Target& p = points[i];
            if (!p.named && p.uuid == viewer->uuid) continue;
            in.moving();  // 시선을 돌리면 가려져 있던 점도 다시 들어온다.
            Double3 target = p.center;
            if (p.kind == Vec3i && p.entity != -1) {
                if (const Entity* e = entities.find(p.entity); e && e->uuid == p.uuid)
                    target = aim(e, p.center, entities, in.partial, running);
            }
            const float angle = p.kind == Azimuth ? p.angle : float(motion::atan2(eye[0] - target[0], -(eye[2] - target[2])));
            float offset = mth::wrapDegrees(angle * (180 / kPi) - yaw);
            if (p.kind == Empty || std::isnan(offset)) offset = 0;
            if (offset <= -60 || offset > 60) continue;
            if (used == out.size()) out.emplace_back();
            auto& point = out[used++];
            point.camera = false;
            point.idHash = int(p.hash);
            point.distanceSq = p.distance;
            point.yaw = offset;
            point.style = p.style;
            if (p.color) point.color = p.color;
            else point.color.reset();
            if (p.kind == Vec3i) {
                if (!matrix) m = camera.projection * camera.view, matrix = true;
                point.pitch = projected(m, target, eye);
            } else {
                if (pitch == 2) pitch = horizon(camera.pitch, fov);
                point.pitch = p.kind == Empty ? 0 : pitch;
            }
        }
    }
    // Hud::bars는 목록이 비었는지로 배경을 고른다. 자신만 남거나 모두 시야 밖이어도 배경은 필요하다.
    out.resize(used ? used : 1);
    if (!used) out[0].camera = true;
    return result;
}

}  // namespace mc
