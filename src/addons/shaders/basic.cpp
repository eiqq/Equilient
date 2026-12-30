#include "pack.h"

#include "../../features.h"
#include "../../options.h"
#include "../../profile.h"
#include "../../scene_look.h"
#include "../../terrain.h"

#include <algorithm>
#include <cmath>

namespace mc::addons::shaders {
Files builtin() {
    return {
        {"shader.json", R"glsl({
  "api": 1,
  "name": {"en": "Basic", "ko": "기본"},
  "description": {"en": "Sun and moon shadows with soft light. Nights stay dark.", "ko": "해와 달의 그림자와 부드러운 빛. 밤은 어둡게 유지합니다."},
  "author": "Equilient",
  "frame": [
    {"light": "resolve.glsl", "palette": "palette.glsl", "surface": "surface.glsl"}
  ]
}
)glsl"},
        {"palette.glsl", R"glsl(uniform sampler2D Original;
layout(std140) uniform Ambient { vec4 shade; };
layout(location = 0) out vec4 surface;
layout(location = 1) out vec4 response;

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 base = texelFetch(Original, at, 0);
    // 낮에는 등불 옆에도 그림자가 진다. 해가 지면 등불 몫을 빼 둔다.
    vec3 lamp = texelFetch(Original, ivec2(at.x, 0), 0).rgb;
    vec3 sky = mix(max(base.rgb - lamp, 0.0), base.rgb * (float(at.y) / 15.0), shade.a);
    surface = vec4(base.rgb - sky * (1.0 - shade.rgb), base.a);
    response = vec4(sky / max(surface.rgb, vec3(1.0 / 255.0)) * shade.rgb, 1.0);
}
)glsl"},
        {"surface.glsl", R"glsl(layout(early_fragment_tests) in;
layout(location = 0) in vec3 p;
layout(location = 1) in vec3 levels;
layout(location = 0) out vec4 surface;

void main() {
    // 깊이가 같은 조각만 남긴다. 면 안에서 미분하므로 경계 너머의 깊이가 섞이지 않는다.
    vec3 n = cross(dFdx(p), dFdy(p));
    n /= max(dot(abs(n), vec3(1.0)), 1e-20);
    vec2 oct = n.xy;
    if (n.z < 0.0) oct = (1.0 - abs(oct.yx)) * mix(vec2(-1.0), vec2(1.0), greaterThanEqual(oct, vec2(0.0)));
    vec2 code = round((oct + 1.0) * vec2(63.0, 127.0));
#ifdef CUTOUT
    code.x += 128.0;
#endif
    surface = vec4(levels.x, levels.y * levels.z, code / 255.0);
}
)glsl"},
        {"resolve.glsl", R"glsl(layout(location = 0) flat in mat4 world;
layout(location = 0) out vec4 result;
uniform sampler2D Scene;
uniform sampler2D Depth;
uniform sampler2D Surface;
uniform sampler2D Response;
uniform sampler2D Shadow;
uniform sampler2D Distant;
layout(std140) uniform Sunlight {
    mat4 localClip;
    mat4 farClip;
    vec4 localScale;
    vec4 farScale;
    vec4 direction;
    vec4 direct;
    vec4 shadowed;
    vec4 restore;
    vec4 sunset;
};
layout(std140) uniform Fog { vec4 fogColor; vec4 range; };

float fog(float d, float start, float end) {
    return clamp((d - start) / max(end - start, 0.001), 0.0, 1.0);
}

// 이웃 중 깊이가 가까운 쪽을 고르고 원근 나눗셈은 외적에서 약분한다.
vec3 tangent(vec4 axis, vec3 p, float d, float a, float b) {
    vec4 step4 = axis + world[2] * (abs(d - a) < abs(b - d) ? d - a : b - d);
    return step4.xyz - p * step4.w;
}

// 수광면의 기울기만큼 비교 깊이도 옮긴다.
float taps(sampler2D map, vec2 uv, float z, vec2 dx, vec2 dy, vec2 wx, vec2 wy) {
    vec4 depths = textureGather(map, uv).wzxy;
    return dot(step(depths, z + dx.xyxy + dy.xxyy), wx.xyxy * wy.xxyy);
}

float visibility(sampler2D map, mat4 lightClip, vec4 scale, vec3 p, vec3 n, float nl) {
    vec3 q = (lightClip * vec4(p + n * scale.x * (1.0 - nl), 1.0)).xyz;
    float z = q.z + scale.y;
    vec2 pixel = vec2(textureSize(map, 0));
    vec2 grid = (q.xy * 0.5 + 0.5) * pixel - 0.5;
    vec2 center = (floor(grid) + 1.0) / pixel;
    vec2 f = fract(grid), h = 1.0 / pixel;
    vec2 slope = -(lightClip * vec4(n, 0.0)).xy * scale.z / max(nl, 0.018);
    vec4 dx = (vec4(-1.0, 0.0, 1.0, 2.0) - f.x) * slope.x;
    vec4 dy = (vec4(-1.0, 0.0, 1.0, 2.0) - f.y) * slope.y;
    // 비스듬히 받는 면에서 필터 폭이 늘어나지 않게 한다.
    float wide = smoothstep(0.14, 0.36, nl);
    vec4 wx = mix(vec4(0.0, 4.0 - 4.0 * f.x, 4.0 * f.x, 0.0), vec4(1.0 - f.x, 2.0 - f.x, 1.0 + f.x, f.x), wide);
    vec4 wy = mix(vec4(0.0, 4.0 - 4.0 * f.y, 4.0 * f.y, 0.0), vec4(1.0 - f.y, 2.0 - f.y, 1.0 + f.y, f.y), wide);
    return (taps(map, center - h, z, dx.xy, dy.xy, wx.xy, wy.xy)
          + taps(map, center + vec2(h.x, -h.y), z, dx.zw, dy.xy, wx.zw, wy.xy)
          + taps(map, center + vec2(-h.x, h.y), z, dx.xy, dy.zw, wx.xy, wy.zw)
          + taps(map, center + h, z, dx.zw, dy.zw, wx.zw, wy.zw)) * (1.0 / 16.0);
}

float sunlight(vec3 p, vec3 n, float nl, float dist) {
    float outer = smoothstep(0.72, 0.95, dist * farScale.w);
    if (outer >= 1.0) return 1.0;
    float blend = smoothstep(0.72, 0.94, dist * localScale.w);
    float v = 1.0;
    if (blend < 1.0) v = visibility(Shadow, localClip, localScale, p, n, nl);
    if (blend > 0.0) {
        float cosine = dot(n, normalize(vec3(farClip[0][2], farClip[1][2], farClip[2][2])));
        float farV = visibility(Distant, farClip, farScale, p, n, max(cosine, 0.0));
        v = mix(v, farV, blend);
    }
    return mix(v, 1.0, outer);
}

vec3 normalAt(vec2 code, vec3 p, float depth) {
    if (code.y < 255.0) {
        vec2 f = code / vec2(63.0, 127.0) - 1.0;
        vec3 n = vec3(f, 1.0 - abs(f.x) - abs(f.y));
        if (n.z < 0.0) n.xy = (1.0 - abs(f.yx)) * mix(vec2(-1.0), vec2(1.0), greaterThanEqual(f, vec2(0.0)));
        return normalize(n);
    }
    // 팩에서 정점을 옮겨 깊이가 달라진 곳은 원래처럼 깊이로 구한다.
    vec2 pixel = 1.0 / vec2(textureSize(Depth, 0));
    vec2 uv = gl_FragCoord.xy * pixel;
    float l = textureLodOffset(Depth, uv, 0.0, ivec2(-1, 0)).r;
    float r = textureLodOffset(Depth, uv, 0.0, ivec2(1, 0)).r;
    float b = textureLodOffset(Depth, uv, 0.0, ivec2(0, -1)).r;
    float t = textureLodOffset(Depth, uv, 0.0, ivec2(0, 1)).r;
    vec3 dx = tangent(world[0] * (2.0 * pixel.x), p, depth, l, r);
    vec3 dy = tangent(world[1] * (2.0 * pixel.y), p, depth, b, t);
    return normalize(cross(dx, dy));
}

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    result = texelFetch(Scene, at, 0);
    float depth = texelFetch(Depth, at, 0).r;
    if (depth <= 0.0) return;
    vec4 data = texelFetch(Surface, at, 0);
    if (data.g <= 0.0) return;
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(Depth, 0));
    vec4 pos = world * vec4(uv * 2.0 - 1.0, depth, 1.0);
    vec3 p = pos.xyz / pos.w;
    float dist = length(p);
    float haze = max(fog(dist, range.x, range.y), fog(max(length(p.xz), abs(p.y)), range.z, range.w)) * fogColor.a;
    if (haze >= 1.0) return;

    vec3 share = textureLod(Response, (data.rg * 15.0 + 0.5) / 16.0, 0.0).rgb;
    vec3 c = max(result.rgb - fogColor.rgb * haze, 0.0);
    // 눈앞에서는 빛 지도로 줄였던 몫만 되돌린다.
    vec3 original = c * (1.0 + share * restore.rgb);
    if (dist <= restore.w) {
        result.rgb += original - c;
        return;
    }

    vec2 code = round(data.ba * 255.0);
    bool cutout = code.x >= 128.0 && code.y < 255.0;
    if (cutout) code.x -= 128.0;
    vec3 n = normalAt(code, p, depth);
    if (cutout) {
        // 엇갈린 풀잎의 두 면은 같은 방향으로 받는다.
        float card = (1.0 - smoothstep(0.76, 0.95, max(abs(n.x), abs(n.z)))) * (1.0 - smoothstep(0.10, 0.30, abs(n.y)));
        n = normalize(mix(n, vec3(0.0, 1.0, 0.0), card));
    }
    float nl = clamp(dot(n.xy, direction.xy), 0.0, 1.0);
    float light = smoothstep(0.01, 0.08, nl) * (1.0 - direction.z * (1.0 - nl));
    if (direct.a > 0.0 && light > 0.0) light *= sunlight(p, n, nl, dist);
    // 잎 속의 작은 빛샘은 누르고 겉의 밝은 면은 살린다.
    if (cutout) light *= mix(0.20, 1.0, smoothstep(0.60, 0.98, data.g));

    vec3 gain = mix(shadowed.rgb, direct.rgb, light);
    vec3 lit = c * (1.0 + share * gain);
    if (sunset.a > 0.0) {
        // 노을에 잔디만 형광빛으로 튀지 않게 초록이 강한 만큼 채도를 줄인다.
        float y = dot(original, vec3(0.2126, 0.7152, 0.0722));
        float green = smoothstep(0.0, max(0.05 * y, 1.0 / 255.0), original.g - y);
        lit += (y - original) * sunset.rgb * share * (sunset.a * light * green);
    }
    // 흰색으로 가까워지는 구간만 완만하게 누른다. 안개색은 그대로 둔다.
    float air = 1.0 - haze;
    vec3 excess = max(lit - 0.70 * air, 0.0);
    vec3 bend = min(excess, 0.16 * air);
    vec3 rolled = lit - 0.72 * (excess - bend + bend * bend / (0.32 * air));
    vec3 top = max(rolled - 0.95 * air, 0.0);
    rolled -= top * top / (0.05 * air + top);
    lit = min(lit, max(c, rolled));
    float grey = dot(lit, vec3(0.2126, 0.7152, 0.0722));
    lit += min(vec3(grey) - lit, 0.0) * direction.w * share;
    result.rgb += mix(original, lit, smoothstep(restore.w, restore.w + 0.12, dist)) - c;
}
)glsl"}
    };
}

namespace {

constexpr int kSize = 2048;
constexpr float kNear = 64, kFar = 168;
constexpr float kEye = 0.35f;

constexpr const char* kSolidFragment = R"(#version 450
void main() {}
)";

namespace pulled {
// 지형의 면과 모양은 각각 두 텍셀, 여덟 텍셀이다 (mesher.h)
const std::string kTerrain = R"(#version 450
layout(location = 0) in ivec3 ChunkPosition;
layout(location = 1) in float ChunkVisibility;
layout(location = 2) in ivec2 BufferStartOffsets;
uniform usamplerBuffer TerrainVertexBuffer;
layout(std140) uniform Globals { ivec3 CameraBlockPos; vec3 CameraOffset; };

vec3 position(out vec2 uv, out vec2 light) {
    int face = BufferStartOffsets.x + (gl_VertexIndex / 4) * 2;
    int i = gl_VertexIndex & 3;
    uvec4 a = texelFetch(TerrainVertexBuffer, face);
    uvec4 b = texelFetch(TerrainVertexBuffer, face + 1);
    int corner = BufferStartOffsets.y + int(b.y) * 8 + i * 2;
    vec4 v = uintBitsToFloat(texelFetch(TerrainVertexBuffer, corner));
    uv = vec2(v.w, uintBitsToFloat(texelFetch(TerrainVertexBuffer, corner + 1).x));
    uint levels = (i < 2 ? a.w : b.x) >> ((i & 1) * 16);
    light = vec2(levels & 255u, (levels >> 8) & 255u);
    ivec3 at = ivec3((a.xxx >> uvec3(0, 8, 16)) & 255u);
    return v.xyz + vec3(at - 7) / 15.0 + (ChunkPosition - CameraBlockPos) + CameraOffset;
}
)";

const std::string kSolidVertex = kTerrain + R"(
layout(std140) uniform LightView { mat4 lightClip; };

void main() {
    vec2 uv, light;
    gl_Position = lightClip * vec4(position(uv, light), 1.0);
}
)";

const std::string kCutoutVertex = kTerrain + R"(
layout(std140) uniform LightView { mat4 lightClip; };
layout(location = 0) out vec4 mask;

void main() {
    vec2 uv, light;
    gl_Position = lightClip * vec4(position(uv, light), 1.0);
    mask = vec4(uv, 1.0, 1.0);
}
)";

const std::string kGroundVertex = kTerrain + R"(
layout(std140) uniform CameraView { mat4 proj; mat4 view; };
layout(location = 0) out vec3 p;
layout(location = 1) out vec3 levels;

void main() {
    vec2 uv, light;
    p = position(uv, light);
    gl_Position = proj * view * vec4(p, 1.0);
    float fade = mix(1.0, ChunkVisibility, clamp((length(p) - 16.0) / 16.0, 0.0, 1.0));
    levels = vec3(light / 240.0, fade);
}
)";
}
namespace direct {
constexpr const char* kSolidVertex = R"(#version 450
layout(location = 0) in vec3 Position;
layout(location = 4) in ivec3 ChunkPosition;
layout(std140) uniform Globals { ivec3 CameraBlockPos; vec3 CameraOffset; };
layout(std140) uniform LightView { mat4 lightClip; };

void main() {
    vec3 p = Position + (ChunkPosition - CameraBlockPos) + CameraOffset;
    gl_Position = lightClip * vec4(p, 1.0);
}
)";

constexpr const char* kCutoutVertex = R"(#version 450
layout(location = 0) in vec3 Position;
layout(location = 1) in vec4 Color;
layout(location = 2) in vec2 UV0;
layout(location = 4) in ivec3 ChunkPosition;
layout(std140) uniform Globals { ivec3 CameraBlockPos; vec3 CameraOffset; };
layout(std140) uniform LightView { mat4 lightClip; };
layout(location = 0) out vec4 mask;

void main() {
    vec3 p = Position + (ChunkPosition - CameraBlockPos) + CameraOffset;
    gl_Position = lightClip * vec4(p, 1.0);
    mask = vec4(UV0, Color.a, 1.0);
}
)";
}

constexpr const char* kModelVertex = R"(#version 450
layout(location = 0) in vec3 Position;
layout(location = 1) in vec4 Color;
layout(location = 2) in vec2 UV0;
layout(std140) uniform LightView { mat4 lightClip; };
layout(location = 0) out vec4 mask;

void main() {
    gl_Position = lightClip * vec4(Position, 1.0);
    mask = vec4(UV0, Color.a, length(Position));
}
)";

constexpr const char* kCutoutFragment = R"(#version 450
layout(location = 0) in vec4 mask;
uniform sampler2D Sampler0;

void main() {
    if (texture(Sampler0, mask.xy).a * mask.z < 0.5 || mask.w < 0.35) discard;
}
)";

constexpr const char* kMapVertex = R"(#version 450
void main() {
    gl_Position = vec4(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
)";

namespace direct {
constexpr const char* kGroundVertex = R"(#version 450
layout(location = 0) in vec3 Position;
layout(location = 3) in ivec2 UV2;
layout(location = 4) in ivec3 ChunkPosition;
layout(location = 5) in float ChunkVisibility;
layout(std140) uniform Globals { ivec3 CameraBlockPos; vec3 CameraOffset; };
layout(std140) uniform CameraView { mat4 proj; mat4 view; };
layout(location = 0) out vec3 p;
layout(location = 1) out vec3 levels;

void main() {
    p = Position + (ChunkPosition - CameraBlockPos) + CameraOffset;
    gl_Position = proj * view * vec4(p, 1.0);
    float fade = mix(1.0, ChunkVisibility, clamp((length(p) - 16.0) / 16.0, 0.0, 1.0));
    levels = vec3(vec2(UV2) / 240.0, fade);
}
)";
}

constexpr const char* kObjectVertex = R"(#version 450
layout(location = 0) in vec3 Position;
layout(location = 3) in ivec2 UV2;
layout(std140) uniform CameraView { mat4 proj; mat4 view; };
layout(location = 0) out vec3 p;
layout(location = 1) out vec3 levels;

void main() {
    p = Position;
    gl_Position = proj * view * vec4(p, 1.0);
    levels = vec3(vec2(UV2) / 240.0, 1.0);
}
)";

constexpr const char* kScreenVertex = R"(#version 450
layout(std140) uniform CameraClip { mat4 clip; };
layout(location = 0) flat out mat4 world;

void main() {
    gl_Position = vec4(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0, 0.0, 1.0);
    world = inverse(clip);
}
)";

constexpr gpu::SamplerInfo kNearest{false, false, false, false, 1, 0};
constexpr gpu::SamplerInfo kLinear{true, true, false, false, 1, 0};
constexpr gpu::SamplerInfo kLeaves{true, false, false, false, 1, 2};

enum class Lighting { Shadow, Surface, Leaves, Map, Screen };

void build(Build& compiled, const char* key, const char* base, const std::string& vertex, const std::string& fragment, Lighting pass) {
    gpu::PipelineInfo info = gpu::PipelineInfo::get(base);
    info.kind = "external";
    info.name = info.vertexShader = info.fragmentShader = "shaders/" + std::to_string(int(pass)) + "/" + base;
    info.defines.clear();
    if (pass==Lighting::Screen || pass==Lighting::Map) info.uniforms.clear();
    if (pass==Lighting::Surface || pass==Lighting::Leaves)
        info.uniforms.erase(std::remove_if(info.uniforms.begin(),info.uniforms.end(),[](auto& u){
            return u.name!="Globals" && u.name!="TerrainVertexBuffer";
        }),info.uniforms.end());
    if (pass == Lighting::Shadow) {
        info.targets.clear();
        info.uniforms.push_back({"LightView"});
    } else if (pass == Lighting::Surface || pass == Lighting::Leaves) {
        info.depthWrite = false;
        info.depthCompare = VK_COMPARE_OP_EQUAL;
        info.uniforms.push_back({"CameraView"});
        if (pass == Lighting::Leaves) info.defines.push_back({"CUTOUT", ""});
    } else if (pass == Lighting::Map) {
        info.cull = false;
        info.targets.push_back(info.targets.front());
        info.uniforms.push_back({"Ambient"});
        info.uniforms.push_back({"Original", VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER});
    } else {
        info.cull = false;
        info.uniforms.push_back({"CameraClip"});
        info.uniforms.push_back({"Sunlight"});
        info.uniforms.push_back({"Fog"});
        for (const char* name : {"Scene", "Depth", "Surface", "Response", "Shadow", "Distant"})
            info.uniforms.push_back({name, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER});
    }
    ShaderFiles files;
    files.sources[0][info.name] = vertex;
    files.sources[1][info.name] = fragment;
    info.defines.insert(info.defines.end(), compiled.pack.defines.begin(), compiled.pack.defines.end());
    compiled.programs.push_back({key,std::move(info),std::move(files),{}});
}

float smooth(float low, float high, float v) {
    const float t = std::clamp((v - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

struct Cascade {
    gpu::TexturePtr image;
    Camera camera;
    std::array<double, 2> anchor{};
    Float4 scale;

    Cascade(gpu::Device& device, float half, float depth)
        : image(device.createTexture(VK_FORMAT_D32_SFLOAT, kSize, kSize, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        const float texel = 2 * half / kSize;
        scale = {texel, 0.19f * texel / depth, half * texel / depth, 1 / half};
        camera.projection.m[0] = camera.projection.m[5] = 1 / half;
        camera.projection.m[10] = 1 / depth;
        camera.projection.m[14] = half / depth;
    }

    void place(const Double3& eye, float x, float y) {
        const auto remainder = [&](double v) { return float(v - std::round(v / scale[0]) * scale[0]); };
        const float offset = remainder(y * (eye[0] - anchor[0]) - x * (eye[1] - anchor[1]));
        // 먼 좌표에서도 해가 움직일 때 격자가 튀지 않도록 가까운 기준점을 쓴다.
        anchor = {eye[0] - y * offset, eye[1] + x * offset};
        camera.position = eye;
        camera.view = Mat4{{0, y, x, 0, 0, -x, y, 0, 1, 0, 0, 0, remainder(eye[2]), offset, 0, 1}};
        camera.updateFrustum();
    }

    Mat4 clip(const Double3& eye) const {
        // 지난 그림을 쓸 때도 그때의 눈 기준으로 되돌린다.
        const Double3& old = camera.position;
        Mat4 m = camera.projection * camera.view;
        return m.translate(float(eye[0] - old[0]), float(eye[1] - old[1]), float(eye[2] - old[2]));
    }
};

class Shaders final : public SceneLook {
public:
    explicit Shaders(RenderContext& gfx, const Build& programs)
        : deviceRef(gfx.device),
          solid(programs.get("solid")),
          cutout(programs.get("cutout")),
          model(programs.get("model")),
          block(programs.get("block")),
          ground(programs.get("ground")),
          leaves(programs.get("leaves")),
          object(programs.get("object")),
          moving(programs.get("moving")),
          palette(programs.get("palette")),
          screen(programs.get("screen")),
          local(gfx.device, kNear, 224), distant(gfx.device, kFar, 392),
          ambient(gfx.device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 16, 16, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)),
          response(gfx.device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 16, 16, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
        gfx.device.sampler(kNearest);
        gfx.device.sampler(kLinear);
        gfx.device.sampler(kLeaves);
        params.localScale = local.scale;
        params.farScale = distant.scale;
        params.restore[3] = foregroundRadius = kEye;
    }

    bool prepare(const SceneFrame& f) override {
        view = inner = nullptr;
        if (!f.options.extra("shaders") || !f.sky || f.sky->box != SkyState::Box::Overworld) return fade = -1, reuse = 0, false;
        const SkyState& s = *f.sky;
        const bool open = f.fog.renderSky && f.fluid == Sight::Fluid::None;
        const float step = std::max(0.0f, f.deltaTicks) / 3;
        const float goal = open ? 1.0f : 0.0f;
        fade = fade < 0 ? goal : std::clamp(goal, fade - step, fade + step);
        const float sun = std::cos(s.sunAngle), moon = std::cos(s.moonAngle);
        const bool day = sun >= moon;
        const float x = -std::sin(day ? s.sunAngle : s.moonAngle), y = day ? sun : moon;
        const float clear = s.rainBrightness * (1 - f.thunder);
        power = fade * clear * clear * smooth(0.01745f, 0.08716f, y);
        const float grey = fade * (0.055f * (1 - s.rainBrightness) + 0.035f * f.thunder);
        if (power <= 0 && grey <= 0) return reuse = 0, false;

        const float gold = 1 - smooth(0.14f, 0.36f, sun);
        const float fullness = 0.25f * float(std::abs(s.moonPhase - 4));
        const Float3 cool{0.77f - 0.01f * gold, 0.805f - 0.055f * gold, 0.84f + 0.02f * gold};
        const Float3 warm{1.38f + 0.12f * gold, 1.33f - 0.18f * gold, 1.25f - 0.45f * gold};
        const Float3 night{0.855f - 0.035f * fullness, 0.87f - 0.03f * fullness, 0.88f - 0.02f * fullness};
        const Float3 lit{0.97f, 0.985f, 1.0f};
        params.direction = {x, y, day ? 0.10f * (1 - gold) : 0.0f, grey};
        params.direct[3] = power;
        params.sunset = {warm[0], warm[1], warm[2], day ? 0.28f * gold * power : 0.0f};
        shade[3] = day ? smooth(0.01745f, 0.25882f, sun) : 0.0f;
        for (int i = 0; i < 3; i++) {
            shade[i] = day ? mth::lerp(power, 1.0f, cool[i]) : 1.0f;
            params.restore[i] = 1 / shade[i] - 1;
            params.shadowed[i] = day ? 0 : power * (night[i] - 1);
            params.direct[i] = day ? power * (warm[i] - cool[i]) / shade[i] : power * (lit[i] - 1);
        }
        if (power <= 0) return reuse = 0, true;

        const Double3& eye = f.camera.position;
        local.place(eye, x, y);
        view = &local.camera;
        const auto& old = distant.camera;
        const double dx = eye[0] - old.position[0], dy = eye[1] - old.position[1], dz = eye[2] - old.position[2];
        if (!reuse || epoch != f.epoch || dx * dx + dy * dy + dz * dz > 4 || x * old.view.m[2] + y * old.view.m[6] < 0.9999995f) {
            distant.place(eye, x, y);
            view = &distant.camera;
            inner = &local.camera;
            epoch = f.epoch;
            reuse = 2;
        } else --reuse;
        params.localClip = local.clip(eye);
        params.farClip = distant.clip(eye);
        return true;
    }

    float shadowOpacity(int skyLight) const override {
        return 1 - 0.62f * power * smooth(0, 4, float(skyLight));
    }

    const gpu::Texture& light(const SceneFrame& f) override {
        auto& device = f.gfx.device;
        gpu::RenderPass pass(device, {{ambient.get(), {}}, {response.get(), {}}});
        pass.setPipeline(palette);
        pass.setUniform("Ambient", device.transient(&shade, sizeof shade));
        pass.setTexture("Original", f.lightmap, kNearest);
        pass.draw(3);
        return shade[0] == 1 ? f.lightmap : *ambient;
    }

    void resize(int w, int h) override {
        if (target && target->width == w && target->height == h) return;
        target = deviceRef.createTexture(VK_FORMAT_R8G8B8A8_UNORM,w,h,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        surface = deviceRef.createTexture(VK_FORMAT_R8G8B8A8_UNORM,w,h,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    }

    void before(const SceneFrame& f) override {
        PROFILE("그림자 기록");
        auto& device = f.gfx.device;
        if (!view) return;
        cast(f, local, params.localClip, Terrain::View::Secondary);
        device.mark("가까운 그림자");
        if (inner) {
            cast(f, distant, params.farClip, Terrain::View::Outer);
            device.mark("먼 그림자");
        }
    }

    void after(const SceneFrame& f) override {
        PROFILE("표면과 빛 합성 기록");
        auto& device = f.gfx.device;
        device.mark("불투명한 물체");
        {
            // 팩이 정점을 옮긴 곳에는 눈의 하늘빛과 깊이 법선을 쓴다.
            const Float4 initial{0, float(f.skyLight) / 15, 1, 1};
            gpu::RenderPass pass(device, {{surface.get(), initial}}, {&f.depth, {}});
            pass.setUniform("Globals", f.gfx.globals);
            pass.setUniform("CameraView", cameraView(f, 0));
            f.terrain.drawView(pass, Terrain::View::Main, ground, leaves);
            models(f, pass, false);
        }
        device.mark("표면의 빛과 방향");
        const Mat4 clip = f.camera.projection * f.camera.view;
        {
            gpu::RenderPass pass(device, {{target.get(), {}}});
            pass.setPipeline(screen);
            pass.setUniform("CameraClip", device.transient(&clip, sizeof clip));
            pass.setUniform("Sunlight", device.transient(&params, sizeof params));
            pass.setUniform("Fog", f.gfx.fog);
            pass.setTexture("Scene", f.color, kNearest);
            pass.setTexture("Depth", f.depth, kNearest);
            pass.setTexture("Surface", *surface, kNearest);
            pass.setTexture("Response", *response, kLinear);
            pass.setTexture("Shadow", *local.image, kNearest);
            pass.setTexture("Distant", *distant.image, kNearest);
            pass.draw(3);
        }
        std::swap(f.color, *target);
        std::swap(f.color.sampler, target->sampler);
        device.mark("빛 합성");
    }

private:
    gpu::Device& deviceRef;
    gpu::PipelinePtr solid, cutout, model, block, ground, leaves, object, moving, palette, screen;
    Cascade local, distant;
    gpu::TexturePtr ambient, response, surface, target;
    int epoch = -1, reuse = 0;
    float fade = -1, power = 0;
    Float4 shade{};
    struct Params {
        Mat4 localClip, farClip;
        Float4 localScale, farScale, direction, direct, shadowed, restore, sunset;
    } params{};
    static_assert(sizeof(Params) == 240);

    static gpu::Slice cameraView(const SceneFrame& f, float pull) {
        Mat4 matrices[]{f.camera.projection, f.camera.view};
        if (pull != 0) matrices[1].scale(1 - pull / 4096, 1 - pull / 4096, 1 - pull / 4096);
        return f.gfx.device.transient(matrices, sizeof matrices);
    }

    void models(const SceneFrame& f, gpu::RenderPass& pass, bool casting) const {
        float last = 0;
        f.features.visitModels([&](const RenderType& type, float pull, const gpu::Slice& vertices, const gpu::Slice& indices, int count) {
            if (!type.texture) return;
            const std::string& name = type.pipeline.str();
            const bool isBlock = name == "cutout_block" || name == "solid_block";
            if (!isBlock && (type.vertexSize != 36 || (type.sort && name != "entity_translucent" && name != "entity_translucent_cull"))) return;
            if (casting) {
                pass.setPipeline(isBlock ? block : model);
                pass.setTexture("Sampler0", *type.texture, kNearest);
            } else {
                pass.setPipeline(isBlock ? moving : object);
                if (pull != last) pass.setUniform("CameraView", cameraView(f, last = pull));
            }
            pass.setVertexBuffer(0, vertices);
            pass.setIndexBuffer(indices);
            pass.drawIndexed(count);
        });
    }

    void cast(const SceneFrame& f, const Cascade& cascade, const Mat4& clip, Terrain::View which) const {
        auto& device = f.gfx.device;
        gpu::RenderPass pass(device, {}, {cascade.image.get(), 0.0f});
        pass.setUniform("LightView", device.transient(&clip, sizeof clip));
        pass.setUniform("Globals", f.gfx.globals);
        pass.setTexture("Sampler0", f.blocks, kLeaves);
        f.terrain.drawView(pass, which, solid, cutout);
        models(f, pass, true);
    }
};

}  // namespace

void basicPrograms(Build& compiled, bool usePull) {
    auto source = [&](const char* id) { return "#version 450\n" + compiled.pack.expand(compiled.pack.lighting.at(id)); };
    const auto palette = source("palette"), surface = source("surface"), resolve = source("resolve");
    build(compiled,"solid", "minecraft:pipeline/solid_terrain_multidraw", (usePull ? pulled::kSolidVertex : direct::kSolidVertex), kSolidFragment, Lighting::Shadow);
    build(compiled,"cutout", "minecraft:pipeline/cutout_terrain_multidraw", (usePull ? pulled::kCutoutVertex : direct::kCutoutVertex), kCutoutFragment, Lighting::Shadow);
    build(compiled,"model", "minecraft:pipeline/entity_cutout", kModelVertex, kCutoutFragment, Lighting::Shadow);
    build(compiled,"block", "minecraft:pipeline/cutout_block", kModelVertex, kCutoutFragment, Lighting::Shadow);
    build(compiled,"ground", "minecraft:pipeline/solid_terrain_multidraw", (usePull ? pulled::kGroundVertex : direct::kGroundVertex), surface, Lighting::Surface);
    build(compiled,"leaves", "minecraft:pipeline/cutout_terrain_multidraw", (usePull ? pulled::kGroundVertex : direct::kGroundVertex), surface, Lighting::Leaves);
    build(compiled,"object", "minecraft:pipeline/entity_cutout", kObjectVertex, surface, Lighting::Surface);
    build(compiled,"moving", "minecraft:pipeline/cutout_block", kObjectVertex, surface, Lighting::Surface);
    build(compiled,"palette", "minecraft:post_template", kMapVertex, palette, Lighting::Map);
    build(compiled,"screen", "minecraft:post_template", kScreenVertex, resolve, Lighting::Screen);
}

std::unique_ptr<SceneLook> basic(RenderContext& gfx, const Build& b) { return std::make_unique<Shaders>(gfx,b); }
}  // namespace mc::addons::shaders
