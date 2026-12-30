layout(location = 0) flat in mat4 world;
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
