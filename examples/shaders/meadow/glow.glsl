// 흰 부분은 그대로 두고 주변에만 번진다.
void screen(vec2 uv) {
    out0 = texture(picture,uv);
    vec3 soft = textureLod(glow,uv,2.).rgb + textureLod(glow,uv,4.).rgb;
    out0.rgb += .31 * soft * (1. - out0.rgb);
}
