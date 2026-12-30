void screen(vec2 uv) {
    out0 = vec4(0.0);
    if (VALUE_beam.x <= 0.0 || frame.weather.x > 0.0 || frame.weather.y > 0.0 ||
        frame.weather.w != 0.0 || frame.effects.x > 0.0) return;
    vec2 h = 1.0 / vec2(textureSize(rays, 0));
    vec2 lo = h * 0.5;
    vec2 hi = vec2(1.0) - lo;
    float total = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 tap = clamp(uv + vec2(x, y) * h, lo, hi);
            float weight = float((2 - abs(x)) * (2 - abs(y)));
            total += weight * textureLod(rays, tap, 0.0).r;
        }
    }
    out0.r = total * 0.0625;
}
