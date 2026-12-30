// 매 프레임 한 픽셀씩 번갈아 쓴다.
void screen(vec2 uv) {
    out0 = texture(picture,uv);
    float n = texture(grain,(gl_FragCoord.xy + mod(frame.time.z,2.))/256.).x;
    out0.rgb += (n-.5) * .011;
}
