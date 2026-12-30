// 화면 안의 물가를 따라가다가 화면 밖에서는 하늘로 부드럽게 잇는다.
void surface(inout Surface s) {
    vec2 p = s.position.xz+frame.cameraOffset.xz;
    vec2 wave = sin(p*vec2(2.7,1.3)+frame.time.x*vec2(1.,-.7));
    vec3 n = normalize(s.normal+.027*vec3(wave.x,0.,wave.y));
    vec3 eye = normalize(s.position), ray = reflect(eye,n);
    vec3 mirror = mix(mix(frame.fogColor.rgb,frame.sky.rgb,clamp(ray.y*1.6,0.,1.)),vec3(1.,.65,.34),VALUE_warm.x*.7);  // 지평선 쪽은 안개색
    for (int i=1;i<=18;i++) {
        vec4 q = frame.projection*frame.view*vec4(s.position+ray*(.18*i+.073*i*i),1.);
        vec3 hit = q.xyz/max(.001,q.w);
        if (max(abs(hit.x),abs(hit.y))>=1. || q.w<=0.) break;
        vec2 uv = hit.xy*.5+.5;
        float z = textureLod(ground,uv,0.).r;
        if (z>=hit.z || i==18) {
            float edge = 1.-smoothstep(.8,1.,max(abs(hit.x),abs(hit.y)));
            mirror = mix(mirror,textureLod(viewColor,uv,0.).rgb,edge);
            break;
        }
    }
    float strength = .39+.54*pow(1.-abs(dot(eye,n)),2.);
    vec3 water = mix(s.color.rgb*vec3(.56,.89,.9),mirror,strength);
    water += vec3(1.,.83,.52)*pow(max(0.,dot(ray,frame.sun.xyz)),180.)*VALUE_day.x;
    s.color = vec4(gameFog(water,s.position),.76+.23*strength);
}
