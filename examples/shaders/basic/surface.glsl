layout(early_fragment_tests) in;
layout(location = 0) in vec3 p;
layout(location = 1) in vec3 levels;
layout(location = 0) out vec4 surface;

void main() {
    // 깊이가 같은 조각만 남긴다. 면 안에서 미분하므로 경계 너머의 깊이가 섞이지 않는다.
    vec3 n = cross(dFdx(p), dFdy(p));
    n /= max(dot(abs(n), vec3(1.0)), 1e-20);
    vec2 oct = n.xy;
    if (n.z < 0.0) oct = (1.0 - abs(oct.yx)) * mix(vec2(-1.0), vec2(1.0), greaterThanEqual(oct, vec2(0.0)));
    vec2 code = round((oct + 1.0) * vec2(63.0, 127.0));
#ifdef CUTOUT
    code.x += 128.0;
#endif
    surface = vec4(levels.x, levels.y * levels.z, code / 255.0);
}
