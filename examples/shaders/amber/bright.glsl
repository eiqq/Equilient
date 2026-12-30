vec3 amberBright(vec2 uv) {
    vec3 c = textureLod(color, uv, 0.0).rgb;
    float intensity = dot(c, vec3(0.264, 0.615, 0.121));
    float peak = max(max(c.r, c.g), c.b);
    return c * smoothstep(0.752, 1.005, mix(intensity, peak, 0.39));
}

void screen(vec2 uv) {
    // Test each source pixel first to retain distant torches.
    vec2 h = frame.screen.zw * 0.5;
    vec2 p = clamp(uv, h, 1.0 - h);
    vec3 glow = amberBright(p + h) + amberBright(p - h)
              + amberBright(p + vec2(h.x, -h.y)) + amberBright(p + vec2(-h.x, h.y));
    out0 = vec4(glow * 0.25, 1.0);
}
