#include "block_entity_render.h"
#include "block_models.h"
#include <limits>

namespace mc::ber {
namespace {
#if MC >= 260400
Quat decalRotation(const Float3& n) {
#else
JomlMatrix decalRotation(const Float3& n) {
#endif
    // 압축 전 법선을 쓴다. 동점이면 Direction 순서에서 앞선 면이 이긴다.
    const float dot[] = {-n[1], n[1], -n[2], n[2], -n[0], n[0]};
    float best = MC >= 260400 ? -1e38f : std::numeric_limits<float>::denorm_min();  // Direction.getApproximateNearest: 26.4 는 -무한대
    auto d = Direction::North;
    for (int i = 0; i < 6; ++i) if (dot[i] > best) {
        best = dot[i];
        d = Direction(i);
    }
    constexpr float h = kPi / 2;
    const float x = d == Direction::Down ? kPi : d == Direction::Up ? 0 : h;
    const float z = d == Direction::North ? kPi : d == Direction::West ? h : d == Direction::East ? -h : 0;
#if MC >= 260400
    return d == Direction::Up ? Quat{} : z == 0 ? Quat::axis(1, 0, 0, x) : JomlMatrix::rotationXYZ(x, 0, z);  // Direction.getRotation. 0 의 부호까지
#else
    const Quat q = JomlMatrix::rotationXYZ(x, 0, z);
    const float s = 1 / (q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w);
    return JomlMatrix::rotation(q).scale(s, s, s);
#endif
}

#if MC >= 260400
// Vector3f.rotateY(PI).rotateX(-PI/2).rotate(q). 행렬로 곱하면 0 의 부호가 달라질 때가 있어 JOML 의 식 그대로 셈한다
std::array<float, 2> decalUv(const Float3& p, const Quat& q) {
    const float sy = joml::sin(kPi), cy = joml::cosFromSin(sy, kPi), sx = joml::sin(-kPi / 2), cx = joml::cosFromSin(sx, -kPi / 2);
    const float x = p[0]*cy + p[2]*sy, side = -p[0]*sy + p[2]*cy, y = p[1]*cx - side*sx, z = p[1]*sx + side*cx;
    const float xx = q.x*q.x, yy = q.y*q.y, zz = q.z*q.z, ww = q.w*q.w, xy = q.x*q.y, xz = q.x*q.z, yz = q.y*q.z, xw = q.x*q.w, zw = q.z*q.w, yw = q.y*q.w;
    const float k = 1 / (xx + yy + zz + ww);
    return {(xx - yy - zz + ww)*k*x + (2*(xy - zw)*k*y + 2*(xz + yw)*k*z), 2*(xy + zw)*k*x + ((yy - xx - zz + ww)*k*y + 2*(yz - xw)*k*z)};
}
#endif
}  // namespace

void Render::crumbling(const EntityModel& model, const EntityPose& p, int layer, bool translucent) const {
    struct Vertex { Float3 pos; std::uint32_t color; float u, v; int light; };
    static_assert(sizeof(Vertex) == 28);
    Bytes out;
#if MC < 260400
    const auto ry = JomlMatrix::rotation(1, kPi), rx = JomlMatrix::rotation(0, -kPi / 2);
#endif
    const auto visit = [&](auto&& self, int id, EntityPose partPose) -> void {
        const auto& part = model.parts[id];
        if (!part.visible) return;
        part.apply(partPose);
        const auto& node = model.layer->nodes[id];
        if (!part.skipDraw) for (const auto& cube : node.cubes) for (const auto& face : cube.faces) {
            const auto r = decalRotation(partPose.transformNormal(face.normal));
            for (const auto& vert : face.vertices) {
                const auto pos = partPose.point(vert.pos);
                // 균열은 모델이 움직여도 블록 좌표에 고정된다.
                const Float3 local{pos[0]-v.origin[0], pos[1]-v.origin[1], pos[2]-v.origin[2]};
#if MC >= 260400
                const auto uv = decalUv(local, r);
#else
                const auto uv = r.direction(rx.direction(ry.direction(local)));
#endif
                const Vertex vertex{pos, 0xffffffff, -uv[0], -uv[1], light};
                const auto* data = reinterpret_cast<const std::uint8_t*>(&vertex);
                out.insert(out.end(), data, data + sizeof vertex);
            }
        }
        for (int i = id+1; i < node.end; i = model.layer->nodes[i].end) self(self, i, partPose);
    };
    visit(visit, 0, p);
    RenderType rt;
    rt.pipeline = "crumbling";
    rt.sort = true;
    rt.vertexSize = sizeof(Vertex);
    const std::string path = translucent && v.improvedTransparency ? "destroy_oit_stage_" : "destroy_stage_";
    auto ordered = *this;
    ordered.order = layer;
    ordered.submit(translucent ? Features::BreakingOverlay : Features::Solid, Features::Model, rt,
                   "minecraft:textures/block/" + path + std::to_string(v.breakStage) + ".png", std::move(out));
}
}  // namespace mc::ber
