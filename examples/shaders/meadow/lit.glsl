// 가까운 곳은 작은 그림자 지도를 쓴다.
float shadowAt(sampler2D map, vec3 q) {
    vec2 p = (q.xy*.5+.5)*textureSize(map,0)-.5;
    float shade = 0.;
    for (int y=0;y<2;y++) for (int x=0;x<2;x++) {
        vec2 w = 1.-abs(fract(p)-vec2(x,y));
        vec2 uv = (floor(p)+vec2(x,y)+.5)/textureSize(map,0);
        shade += w.x*w.y*step(q.z+.0008,texture(map,uv).r);
    }
    return shade;
}
void surface(inout Surface s) {
    float d = length(s.position);
    vec4 p = vec4(s.position+.06*s.normal,1.);
    float shade = d<28. ? shadowAt(sunMap,(frame.shadowClip*p).xyz)
                        : shadowAt(farMap,(frame.farShadowClip*p).xyz);
    float light = (1.-shade*(1.-smoothstep(72.,94.,d)))*(.62+.38*max(0.,dot(s.normal,frame.sun.xyz)));
    vec3 sun = mix(vec3(.48,.38,.24),vec3(1.,.44,.09),VALUE_warm.x);
    vec3 day = vec3(.82,.87,.96)+light*sun*(1.-frame.weather.x);
    s.color.rgb *= mix(vec3(1.),mix(vec3(.83,.90,1.06),day,VALUE_day.x),s.light.y);
    if (s.material==LAMP) s.color.rgb = max(s.color.rgb,s.texel.rgb*vec3(1.5,1.26,.98));
    s.color.rgb = gameFog(s.color.rgb,s.position);
}
