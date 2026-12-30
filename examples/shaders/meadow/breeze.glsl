// 그림자도 같은 바람에 맞춘다. 땅에 붙은 풀 아래쪽은 덜 흔든다.
void vertex(inout Vertex v) {
    if (v.material != PLANT) return;
    vec3 p = v.position + frame.cameraOffset.xyz + mod(frame.cameraBlock.xyz, 1024.);
    float phase = dot(p.xz, vec2(.392699, .785398)) + frame.time.x * 1.7;
    float tip = .26 + .74 * smoothstep(.0, .85, fract(p.y + .02));
    v.position.xz += WIND * .009 * tip * vec2(sin(phase), .55 * sin(phase + 1.2));
}
