#ifndef AMBER_SHADOW
#define AMBER_SHADOW
// Depth increases towards the light. Shift the comparison plane at each
// texel so that widening the filter doesn't shadow a sloping receiver.
float amberGather(sampler2D atlas, vec2 center, float z, vec2 slope, vec2 shift, float pitch) {
    vec2 grid = center + shift;
    vec2 part = fract(grid);
    vec2 delta = shift - part;
    float corner = z + dot(delta, slope);
    // Gather order is upper left, upper right, lower right, lower left.
    vec4 testZ = corner + vec4(slope.y, slope.y + slope.x, slope.x, 0.0);
    vec4 stored = textureGather(atlas, (floor(grid) + 1.0) * pitch);
    vec4 passLight = step(stored, testZ);
    return mix(mix(passLight.w, passLight.z, part.x), mix(passLight.x, passLight.y, part.x), part.y);
}

float amberFilter(sampler2D atlas, mat4 clip, vec3 pos, vec3 face) {
    float side = float(textureSize(atlas, 0).x);
    float pitch = 1.0 / side;
    float xyScale = length(vec3(clip[0].x, clip[1].x, clip[2].x));
    float zScale = length(vec3(clip[0].z, clip[1].z, clip[2].z));
    float cell = 2.0 * pitch / xyScale;
    vec3 normalClip = (clip * vec4(face, 0.0)).xyz;
    float cosine = abs(normalClip.z) / zScale;
    vec3 lifted = pos + face * sign(normalClip.z) * (cell * (0.48 - 0.35 * cosine));
    vec3 q = (clip * vec4(lifted, 1.0)).xyz;
    if (max(abs(q.x), abs(q.y)) > 1.0 - 6.0 * pitch) return 1.0;

    float span = cell * zScale;
    vec2 slope = -(normalClip.xy / xyScale) * (span * sign(normalClip.z) / max(cosine, 0.055));
    float z = q.z + span * 0.21;
    vec2 center = (q.xy * 0.5 + 0.5) * side - 0.5;
#if SOFTNESS == 1
    return amberGather(atlas, center, z, slope, vec2(0.0), pitch);
#else
    float r = (SOFTNESS == 2 ? 0.56 : 0.91) * smoothstep(0.035, 0.21, cosine);
    vec2 a = vec2(r, 0.38 * r);
    vec2 b = vec2(-a.y, a.x);
    return 0.25 * (amberGather(atlas, center, z, slope, a, pitch)
                 + amberGather(atlas, center, z, slope, -a, pitch)
                 + amberGather(atlas, center, z, slope, b, pitch)
                 + amberGather(atlas, center, z, slope, -b, pitch));
#endif
}

float amberVisibility(vec3 pos, vec3 face) {
    // The 102-block outer map gives a 34-block inner reach.
    float d = length(pos);
    if (d >= 100.0) return 1.0;
    float farWeight = smoothstep(23.0, 33.0, d);
    float lit = 1.0;
    if (farWeight < 1.0) lit = amberFilter(shadow, frame.shadowClip, pos, face);
    if (farWeight > 0.0) {
        float distant = amberFilter(farShadow, frame.farShadowClip, pos, face);
        lit = mix(lit, distant, farWeight);
    }
    return mix(lit, 1.0, smoothstep(81.0, 100.0, d));
}
#endif
