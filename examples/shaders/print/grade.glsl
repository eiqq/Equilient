// 중간 밝기에서만 색조를 바꾼다.
void screen(vec2 uv) {
    out0 = texture(picture,uv);
    vec3 c = out0.rgb;
    float y = dot(c,vec3(.2126,.7152,.0722));
    vec3 ink = STOCK == 1 ? vec3(1.,.27,-.55) : vec3(-.37,.31,.66);
    vec3 tone = c + c*(1.-c)*(.41*(y-.43)+.235*ink*(2.*y-.62));
    if (STOCK == 3) tone = vec3(y + .52*y*(1.-y)*(y-.5));
    out0.rgb = mix(c,tone,float(AMOUNT)*.01);
}
