#if CLOUDS
// Smooth interpolation works even if the noise picture uses point sampling.
float amberField(vec2 p) {
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec4 n = textureGather(noise, (floor(p) + 1.0) / frame.settings.y);
    return mix(mix(n.w, n.z, f.x), mix(n.x, n.y, f.x), f.y);
}

vec3 amberClouds(vec3 skyColor, vec3 dir, float alignment) {
    if (dir.y <= 0.043) return skyColor;
    // A horizontal sheet. 65536 blocks span exactly seven 256-texel tiles.
    vec2 p = (frame.cameraOffset.xz + dir.xz * (93.0 / dir.y)) * 0.02734375;
    p += mod(frame.cameraBlock.xz, 65536.0) * 0.02734375 - VALUE_drift.xy;
    vec2 fold = vec2(p.x + 2.0 * p.y, p.y - 2.0 * p.x);
    float mass = amberField(p);
    float density = mass * 0.57 + amberField(fold) * 0.29
                  + amberField(p * 5.0 + VALUE_drift.yx) * 0.14;
    float cover = smoothstep(0.463, 0.698, density + VALUE_storm.x * 0.112);
    cover *= smoothstep(0.043, 0.285, dir.y);
    float sunward = amberField(p + frame.sun.xz * 0.51);
    float edge = clamp(0.49 + (mass - sunward) * 1.57 - 0.32 * cover, 0.0, 1.0);
    float backlight = smoothstep(0.74, 1.0, alignment) * (1.0 - cover);
    vec3 shade = mix(VALUE_zenith.rgb, VALUE_rim.rgb, 0.68) * (0.94 - 0.21 * VALUE_storm.x);
    vec3 lit = shade + VALUE_gold.rgb * (edge * 0.456 + backlight * 0.535) * VALUE_beam.x;
    return mix(skyColor, lit, cover * 0.925);
}
#endif

// The original night layer carries the game's stars and moon phase.
vec3 amberSky(vec3 dir, vec3 nightLayer) {
    float alignment = clamp(dot(dir, frame.sun.xyz), 0.0, 1.0);
    float halo = exp2(18.5 * (alignment - 1.0));
    float corona = exp2(243.0 * (alignment - 1.0));
    float disc = smoothstep(0.99846, 0.99871, alignment);
    vec3 skyColor = amberDome(dir);
    float stars = smoothstep(0.069, 0.285, max(nightLayer.r, max(nightLayer.g, nightLayer.b)));
    stars *= 1.0 - smoothstep(0.975, 0.988, alignment);  // The game's sun is square. Leave it out.
    vec3 dark = mix(min(skyColor, nightLayer), nightLayer, stars);
    skyColor = mix(dark, skyColor, VALUE_day.x);
    skyColor += VALUE_beam.x * (VALUE_gold.rgb * (0.229 * halo + 0.39 * corona) + vec3(0.98, 0.76, 0.43) * disc);
#if CLOUDS
    skyColor = amberClouds(skyColor, dir, alignment);
#endif
    return skyColor;
}
