// 물에 비칠 하늘과 얕은 저녁 안개를 먼저 그린다.
void screen(vec2 uv) {
    out0 = texture(picture,uv);
    if (frame.cameraBlock.w!=0. || frame.weather.w!=0.) return;
    float depth = texture(distanceMap,uv).r;
    vec4 p = frame.inverseProjection*vec4(uv*2.-1.,depth,1.);
    vec3 ray = mat3(frame.inverseView)*normalize(p.xyz);
    float sun = max(0.,dot(ray,frame.sun.xyz));
    float warm = VALUE_warm.x;
    float horizon = exp(-4.*abs(ray.y));
    float haze = smoothstep(4.,54.,length(p.xyz)/max(.0001,p.w));
    vec3 gold = vec3(1.,.54,.23);
    if (depth==0.) {
        vec3 sky = out0.rgb*mix(vec3(.62,.69,.87),vec3(1.),VALUE_day.x);
        sky = mix(sky,gold,warm*horizon*(.55+.4*sun));
        out0.rgb = sky + gold*(.28*pow(sun,12.)+.8*pow(sun,170.))*VALUE_day.x;
    }
    out0.rgb += warm*haze*(.25+.5*sun)*gold*(1.-out0.rgb);
}
