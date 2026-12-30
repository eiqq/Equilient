void screen(vec2 uv) {
    out0 = texture(color, uv);
    vec3 original = max(out0.rgb, 0.0);
    vec3 c = min(original, 1.0);
    // A soft toe, extra separation in the mids and a rounded shoulder.
    c += c * (1.0 - c) * (0.52 * c - 0.218);
    if (frame.cameraBlock.w == 0.0) {
        float y = dot(c, vec3(0.225, 0.685, 0.090));
        vec3 split = mix(vec3(-0.059, 0.032, 0.041), vec3(0.084, 0.013, -0.069), y);
        c += split * c * (1.0 - c);
        float gray = dot(c, vec3(0.225, 0.685, 0.090));
        c = mix(vec3(gray), c, float(SATURATION) * 0.01);
        c = mix(min(original, c), c, VALUE_day.x);
    }
#if BLOOM > 0
    vec3 halo = textureLod(halos, uv, 1.0).rgb * 0.47
              + textureLod(halos, uv, 2.0).rgb * 0.32
              + textureLod(halos, uv, 4.0).rgb * 0.21;
    c += (float(BLOOM) * 0.01) * halo * (1.0 - c);
#endif
    out0.rgb = clamp(c, 0.0, 1.0);
}
