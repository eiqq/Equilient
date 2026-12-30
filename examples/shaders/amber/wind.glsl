void vertex(inout Vertex v) {
    bool tree = v.material == CANOPY;
    if (!tree && v.material != SPROUT && v.material != STEM && v.material != CROWN) return;

    // All wavelengths fit the 1024-block camera grid. Both halves of a
    // tall plant have identical weights and phases at their common edge.
    vec3 p = (v.position + frame.cameraOffset.xyz) * (6.283185307 / 1024.0);
    float tip = v.uv.y < v.midUV.y ? 1.0 : 0.0;
    float bend = 0.083 * tip;
    if (v.material == STEM) bend = 0.051 * tip;
    if (v.material == CROWN) bend = 0.051 + 0.089 * tip;
    if (tree) bend = 0.032;

    float t = frame.time.x;
    float sweep = dot(p, vec3(42.0, 7.0, -19.0)) - t * 1.34;
    float flutter = dot(p, vec3(95.0, 56.0, 104.0)) - t * 3.15;
    vec2 motion = vec2(sin(sweep) + 0.29 * sin(flutter), 0.46 * cos(sweep + 0.37 * sin(flutter)));
    v.position.xz += motion * bend * (1.0 + 0.65 * frame.weather.x);
}
