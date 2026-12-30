// Fog for solid particles is applied by the air pass.
void surface(inout Surface s) {
    s.color.rgb *= mix(vec3(1.0), vec3(1.0, 0.965, 0.896), s.light.y * VALUE_beam.x);
}
