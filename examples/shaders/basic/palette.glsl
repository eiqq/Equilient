uniform sampler2D Original;
layout(std140) uniform Ambient { vec4 shade; };
layout(location = 0) out vec4 surface;
layout(location = 1) out vec4 response;

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 base = texelFetch(Original, at, 0);
    // 낮에는 등불 옆에도 그림자가 진다. 해가 지면 등불 몫을 빼 둔다.
    vec3 lamp = texelFetch(Original, ivec2(at.x, 0), 0).rgb;
    vec3 sky = mix(max(base.rgb - lamp, 0.0), base.rgb * (float(at.y) / 15.0), shade.a);
    surface = vec4(base.rgb - sky * (1.0 - shade.rgb), base.a);
    response = vec4(sky / max(surface.rgb, vec3(1.0 / 255.0)) * shade.rgb, 1.0);
}
