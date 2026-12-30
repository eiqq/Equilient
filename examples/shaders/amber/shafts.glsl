#include "lib/position.glsl"

void screen(vec2 uv) {
    out0 = vec4(0.0);
    if (VALUE_beam.x <= 0.0 || frame.weather.x > 0.0 || frame.weather.y > 0.0 ||
        frame.weather.w != 0.0 || frame.effects.x > 0.0) return;

    // Stop at the nearest opaque surface in this 2 by 2 footprint.
    vec4 depths = textureGather(depth, uv);
    float z = max(max(depths.x, depths.y), max(depths.z, depths.w));
    vec4 viewPoint = amberUnproject(uv, z);
    vec3 dir = normalize(viewPoint.xyz);
    float cone = smoothstep(0.665, 0.994, dot(dir, frame.sun.xyz));
    if (cone <= 0.0) return;

    // Stay inside the 34-block inner cascade, even on an empty sky pixel.
    float reach = min(31.0, length(viewPoint.xyz) / max(viewPoint.w, 0.000001));
    float path = max(0.0, reach - 0.32);
    float jitter = texelFetch(noise, ivec2(gl_FragCoord.xy) % textureSize(noise, 0), 0).g;
    vec3 stride = (frame.shadowClip * vec4(dir * (path / 7.0), 0.0)).xyz;
    vec3 q = frame.shadowClip[3].xyz + stride * jitter;
    float visible = 0.0;
    for (int i = 0; i < 7; ++i) {
        float blocker = textureLod(shadow, q.xy * 0.5 + 0.5, 0.0).r;
        visible += step(blocker, q.z);
        q += stride;
    }
    out0.r = cone * VALUE_beam.x * (visible / 7.0) * (1.0 - exp2(-path * 0.091));
}
