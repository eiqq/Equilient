void amberLamp(inout Surface s) {
    if (s.material != LUMINOUS) return;
    // Keep the dark frame and handle of a lantern.
    vec3 hot = s.texel.rgb * s.tint.rgb;
    float peak = max(hot.r, max(hot.g, hot.b));
    vec3 core = hot * 1.24 + smoothstep(0.49, 0.94, peak) * vec3(0.22, 0.168, 0.095);
    s.color.rgb = max(s.color.rgb, core);
}
