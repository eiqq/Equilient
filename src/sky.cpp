#include "sky.h"
#include "scene_look.h"

#include "random.h"
#include "vertices.h"

#include <algorithm>
#include <iterator>

namespace mc {
namespace {

Float3 normalize(const Float3& v, float length = 1) {
    const float k = length / std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return {v[0] * k, v[1] * k, v[2] * k};
}
Float3 cross(const Float3& a, const Float3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

#if MC >= 260400
constexpr const char* kPipelines[] = {"sky", "sunrise_sunset", "celestial", "stars", "end_sky", "sky_occluder"};
#else
constexpr const char* kPipelines[] = {"sky", "sunrise_sunset", "celestial", "stars", "end_sky"};
#endif
bool touchesDepth(const RenderContext& gfx) {
    return std::any_of(std::begin(kPipelines), std::end(kPipelines), [&](const char* n) { return gfx.pipeline(n)->writesDepth; });
}

}  // namespace

Sky::Sky(RenderContext& context, const std::function<Float4(const std::string&)>& uv, gpu::TexturePtr atlas, gpu::TexturePtr end)
    : canFollow(!touchesDepth(context)), gfx(context), celestials(std::move(atlas)), endSkyTexture(std::move(end)) {
    gpu::Device& device = gfx.device;
    for (const std::string n : kPipelines)  // 깊이가 비어 있는 곳만 통과한다. 조각의 깊이는 setDepthRange 로 0 이 된다
        gfx.derive(n + "_behind", "minecraft:pipeline/" + n, [](gpu::PipelineInfo& i) { i.hasDepth = true, i.depthWrite = false, i.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL; });
    auto disc = [&](float y) {
        Vertices v;
        const float x = (y > 0 ? 1.0f : -1.0f) * 512.0f;
        v.at(0, y, 0);
        for (int i = -180; i <= 180; i += 45) v.at(x * mth::cos(float(i) * kDegToRad), y, 512.0f * mth::sin(float(i) * kDegToRad));
        return v.store(device);
    };
    top = disc(16);
    bottom = disc(-16);
    Vertices cone;  // 발밑에서 지평선 위까지. 위는 top 이 덮는다
    cone.at(0, -16, 0);
    for (int i = -180; i <= 180; i += 45) cone.at(-512.0f * mth::cos(float(i) * kDegToRad), 16, 512.0f * mth::sin(float(i) * kDegToRad));
    around = cone.store(device);

    Vertices fan;
    fan.at(0, 100, 0).color(0xFFFFFFFF);
    for (int i = 0; i <= 16; i++) {
        const float angle = float(i) * (kPi * 2) / 16.0f, s = mth::sin(angle), c = mth::cos(angle);
        fan.at(s * 120.0f, c * 120.0f, -c * 40.0f).color(0x00FFFFFF);
    }
    sunrise = fan.store(device);

    auto celestial = [&](const std::string& name) {
        const Float4 t = uv(name);
        Vertices v;
        v.at(-1, 0, -1).uv(t[0], t[1]).at(1, 0, -1).uv(t[2], t[1]).at(1, 0, 1).uv(t[2], t[3]).at(-1, 0, 1).uv(t[0], t[3]);
        return v.store(device);
    };
    sun = celestial("minecraft:sun");
    flash = celestial("minecraft:end_flash");
    Vertices moons;
    for (const char* phase : {"full_moon", "waning_gibbous", "third_quarter", "waning_crescent", "new_moon", "waxing_crescent", "first_quarter", "waxing_gibbous"}) {
        const Float4 t = uv(std::string("minecraft:moon/") + phase);
        moons.at(-1, 0, -1).uv(t[2], t[3]).at(1, 0, -1).uv(t[0], t[3]).at(1, 0, 1).uv(t[0], t[1]).at(-1, 0, 1).uv(t[2], t[1]);
    }
    moon = moons.store(device);

    LegacyRandom random(10842);
    Vertices points;
    for (int i = 0; i < 1500; i++) {
        const float x = random.nextFloat() * 2 - 1, y = random.nextFloat() * 2 - 1, z = random.nextFloat() * 2 - 1, size = 0.15f + random.nextFloat() * 0.1f;
        const float lengthSq = x * x + y * y + z * z;
        if (lengthSq <= 0.010000001f || lengthSq >= 1.0f) continue;
        const Float3 center = normalize({x, y, z}, 100);
        const float spin = -float(random.nextDouble() * kPi * 2.0);
        // JOML Matrix3f.rotateTowards(-center, (0,1,0)).rotateZ(spin)
        const Float3 dir = normalize({-center[0], -center[1], -center[2]}), left = normalize(cross({0, 1, 0}, dir)), up = cross(dir, left);
        const float c = std::cos(spin), s = std::sin(spin);
        for (const auto& [px, py] : {std::pair{size, -size}, {size, size}, {-size, size}, {-size, -size}}) {
            const float rx = px * c - py * s, ry = px * s + py * c;
            points.at(left[0] * rx + up[0] * ry + center[0], left[1] * rx + up[1] * ry + center[1], left[2] * rx + up[2] * ry + center[2]);
        }
        starQuads++;
    }
    stars = points.store(device);

    Vertices box;
    for (int i = 0; i < 6; i++) {
        Mat4 pose;
        if (i == 1) pose.rotateX(kPi / 2);
        if (i == 2) pose.rotateX(-kPi / 2);
        if (i == 3) pose.rotateX(kPi);
        if (i == 4) pose.rotateZ(kPi / 2);
        if (i == 5) pose.rotateZ(-kPi / 2);
        constexpr std::uint32_t kColor = std::uint32_t(-14145496);
        box.at(pose.point({-100, -100, -100})).uv(0, 0).color(kColor).at(pose.point({-100, -100, 100})).uv(0, 16).color(kColor);
        box.at(pose.point({100, -100, 100})).uv(16, 16).color(kColor).at(pose.point({100, -100, -100})).uv(16, 0).color(kColor);
    }
    endSky = box.store(device);
}

void Sky::draw(gpu::RenderPass& pass, std::string_view pipeline, const gpu::BufferPtr& vertices, const Mat4& modelView, const Float4& color, int count, bool quads, int base) const {
    if (!gfx.scene || !gfx.scene->bind(pass,"sky",pipeline))
        pass.setPipeline(gfx.pipeline(std::string(pipeline) + suffix));
    pass.setUniform("DynamicTransforms", gfx.transforms(modelView, color));
    pass.setVertexBuffer(0, {vertices->handle, 0, vertices->size});
    if (!quads) return pass.draw(count);
    pass.setIndexBuffer(gfx.device.quadIndices(count));
    pass.drawIndexed(count * 6, 1, 0, base);
}

void Sky::render(gpu::RenderPass& pass, const Mat4& view, const SkyState& s, bool behind, const Float4* horizon) const {
    if (s.box == SkyState::Box::None) return;
    suffix = behind ? "_behind" : "";
    gfx.bindDefaults(pass);
    auto body = [&](const Mat4& pose, float height, float scale) { return (view * pose).translate(0, height, 0).scale(scale, 1, scale); };
    if (s.box == SkyState::Box::End) {
        pass.setTexture("Sampler0", *endSkyTexture, {false, false, true, true, 1, 0});
        draw(pass, "end_sky", endSky, view, {1, 1, 1, 1}, 6, true);
        if (s.endFlash > 1.0e-5f) {
            pass.setTexture("Sampler0", *celestials, {false, false, false, false, 1, 0});
            Mat4 pose;
            pose.rotateY((180.0f - s.endFlashY) * kDegToRad).rotateX((-90.0f - s.endFlashX) * kDegToRad);
            draw(pass, "celestial", flash, body(pose, 100, 60), {s.endFlash, s.endFlash, s.endFlash, s.endFlash}, 1, true);
        }
        return;
    }
    if (horizon) draw(pass, "sky", around, view, *horizon, 10, false);
    draw(pass, "sky", top, view, {s.color[0], s.color[1], s.color[2], 1}, 10, false);
    if (s.sunrise[3] > 0.001f) {
        Mat4 pose = view;
        pose.rotateX(kPi / 2).rotateZ(((mth::sin(s.sunAngle) < 0 ? 180.0f : 0.0f) + 90.0f) * kDegToRad).scale(1, 1, s.sunrise[3]);
        draw(pass, "sunrise_sunset", sunrise, pose, s.sunrise, 18, false);
    }
    Mat4 east;
    east.rotateY(-kPi / 2);
    pass.setTexture("Sampler0", *celestials, {false, false, false, false, 1, 0});
    const Float4 dim{1, 1, 1, s.rainBrightness};
    draw(pass, "celestial", sun, body(Mat4(east).rotateX(s.sunAngle), 100, 30), dim, 1, true);
    draw(pass, "celestial", moon, body(Mat4(east).rotateX(s.moonAngle), 100, 20), dim, 1, true, s.moonPhase * 4);
    if (s.starBrightness > 0) {
        const float b = s.starBrightness;
        draw(pass, "stars", stars, view * Mat4(east).rotateX(s.starAngle), {b, b, b, b}, starQuads, true);
    }
#if MC >= 260400
    if (s.occluder) {  // renderSkyOccluder: 화면을 덮는 세모 하나
        pass.setPipeline(gfx.pipeline(std::string("sky_occluder") + suffix));
        pass.setUniform("DynamicTransforms", gfx.transforms(view, s.fog));
        pass.setUniform("SkyOccluderInfo", gfx.uniform(Std140().f(s.occluderStart).f(s.occluderEnd)));
        pass.draw(3);
    }
#else
    if (s.darkDisc) draw(pass, "sky", bottom, Mat4(view).translate(0, 12, 0), {0, 0, 0, 1}, 10, false);
#endif
}

}  // namespace mc
