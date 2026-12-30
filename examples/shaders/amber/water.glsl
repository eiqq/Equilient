#include "lib/position.glsl"
#include "lib/horizon.glsl"
#include "lib/shadow.glsl"
#if REFLECTIONS
#include "lib/sky.glsl"
#endif

vec3 amberRipple(vec3 pos, vec3 normal) {
    // Three crossing wave trains. Integer frequencies repeat across camera blocks.
    vec2 p = (pos.xz + frame.cameraOffset.xz) * (6.283185307 / 1024.0);
    float t = frame.time.x;
    vec3 wave = cos(vec3(dot(p, vec2(274.0, -106.0)) - 1.53 * t,
                         dot(p, vec2(193.0, 467.0)) + 2.06 * t,
                         dot(p, vec2(-761.0, 308.0)) - 2.88 * t));
    vec2 tilt = wave.x * vec2(0.048, -0.018) + wave.y * vec2(0.016, 0.039)
              + wave.z * vec2(-0.025, 0.010);
    tilt *= (1.0 + frame.weather.x * 0.63) / (1.0 + 0.019 * length(pos));
    return normalize(normal + vec3(tilt.x, 0.0, tilt.y));
}

#if REFLECTIONS
float amberGround(vec2 uv) {
    ivec2 dim = textureSize(opaqueDepth, 0);
    ivec2 at = clamp(ivec2(uv * vec2(dim)), ivec2(0), dim - 1);
    return texelFetch(opaqueDepth, at, 0).r;
}

// Return RGB and confidence. A zero confidence leaves the sky in place.
vec4 amberTrace(vec3 pos, vec3 ray) {
    vec4 startClip = frame.projection * (frame.view * vec4(pos, 1.0));
    vec4 deltaClip = frame.projection * (frame.view * vec4(ray, 0.0));
    float last = 0.0;
    for (int i = 0; i < 10; ++i) {
        float k = float(i);
        float travel = 0.138 + k * (0.213 + 0.317 * k);
        vec4 q = startClip + travel * deltaClip;
        if (q.w <= 0.0 || max(abs(q.x), abs(q.y)) >= q.w || q.z > q.w || q.z <= 0.0) break;
        vec3 ndc = q.xyz / q.w;
        vec2 uv = ndc.xy * 0.5 + 0.5;
        float z = amberGround(uv);
        if (z >= ndc.z) {
            // Bisect the crossing in homogeneous clip space. Increasing
            // sampled depth means that the march has gone behind a surface.
            float high = travel;
            for (int j = 0; j < 3; ++j) {
                float mid = (last + high) * 0.5;
                vec4 m = startClip + deltaClip * mid;
                vec2 trial = m.xy * (0.5 / m.w) + 0.5;
                float test = amberGround(trial);
                if (test * m.w >= m.z) {
                    high = mid;
                    uv = trial;
                    z = test;
                } else {
                    last = mid;
                }
            }
            vec4 h = amberUnproject(uv, z);
            vec3 point = h.xyz / max(h.w, 0.000001);
            float gap = length(point - (pos + high * ray));
            float margin = 0.22 + 0.046 * high;
            float confidence = 1.0 - smoothstep(margin, margin * 2.0, gap);
            vec2 edge = min(uv, 1.0 - uv);
            confidence *= smoothstep(0.0, 0.063, min(edge.x, edge.y));
            confidence *= smoothstep(-0.06, 0.045, point.y - pos.y);
            return vec4(textureLod(color, uv, 0.0).rgb, confidence);
        }
        last = travel;
    }
    return vec4(0.0);
}
#endif

void surface(inout Surface s) {
    if (frame.weather.w != 0.0) {
        s.color.rgb = amberFog(s.color.rgb, s.position);
        return;
    }
    vec2 uv = gl_FragCoord.xy * frame.screen.zw;
    float z = texelFetch(opaqueDepth, ivec2(gl_FragCoord.xy), 0).r;
    vec3 sight = normalize(s.position);
    float column = 28.0;
    if (z > 0.0) {
        vec4 bottom = amberUnproject(uv, z);
        column = max(dot(bottom.xyz / max(bottom.w, 0.000001) - s.position, sight), 0.0);
    }
    float deep = 1.0 - exp2(-column * 0.276);
    vec3 base = s.color.rgb;
    float strength = max(base.r, max(base.g, base.b));
    vec3 body = mix(base * vec3(0.66, 0.92, 0.92), strength * vec3(0.043, 0.278, 0.365), deep);
    float opacity = mix(0.196, 0.92, deep);

    if (s.normal.y > 0.42) {
        vec3 n = amberRipple(s.position, s.normal);
        vec3 ray = reflect(sight, n);
        float skyAccess = smoothstep(0.19, 0.93, s.light.y);
        float facing = clamp(-dot(sight, n), 0.0, 1.0);
        float rim = 1.0 - facing;
        body *= 0.968 + 0.057 * rim;
#if REFLECTIONS
        vec4 hit = amberTrace(s.position, ray);
        vec3 reflection = hit.rgb;
        if (hit.a < 1.0) {
            vec3 skyColor = amberSky(ray, VALUE_rim.rgb);
            vec3 fallback = mix(body, skyColor, skyAccess * smoothstep(-0.16, 0.015, ray.y));
            reflection = mix(fallback, reflection, hit.a);
        }
        float fresnel = 0.079 + 0.858 * rim * rim * rim * rim;
        // Premix the reflected share to keep the same Fresnel response
        // over a shallow sandbar and over deep water with normal blending.
        opacity += (1.0 - opacity) * fresnel;
        body = mix(body, reflection, fresnel / opacity);
#endif
        float sunDot = dot(ray, frame.sun.xyz);
        if (sunDot > 0.958 && VALUE_beam.x > 0.0 && skyAccess > 0.0) {
            float sparkle = exp2((sunDot - 1.0) * 635.0);
            float direct = amberVisibility(s.position, s.normal) * VALUE_beam.x * skyAccess;
            body += VALUE_gold.rgb * sparkle * (1.37 * direct / opacity);
        }
    }
    body = mix(min(body, base), body, VALUE_day.x);
    s.color = vec4(amberFog(body, s.position), opacity);
}
