// 반 크기로 밝은 부분만 모은다.
void screen(vec2 uv) {
    vec3 c = texture(picture,uv).rgb;
    out0 = vec4(c * smoothstep(.58,.91,dot(c,vec3(.35,.52,.13))),1.);
}
