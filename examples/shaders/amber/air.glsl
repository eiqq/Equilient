#include "lib/position.glsl"
#include "lib/horizon.glsl"
#include "lib/sky.glsl"

void screen(vec2 uv) {
    out0 = texture(color, uv);
    float z = texelFetch(depth, ivec2(gl_FragCoord.xy), 0).r;
    vec4 h = amberUnproject(uv, z);
    if (z > 0.0) {
        out0.rgb = amberFog(out0.rgb, h.xyz / max(h.w, 0.000001));
    } else if (frame.weather.w == 1.0) {
        out0.rgb = amberDeep();
    } else if (frame.weather.w == 0.0 && frame.effects.x == 0.0) {
        vec3 dome = amberSky(normalize(h.xyz), out0.rgb);
        out0.rgb = mix(min(dome, out0.rgb), dome, VALUE_day.x);
    }
#if SHAFTS
    float volume = texture(veil, uv).r;
    out0.rgb += VALUE_gold.rgb * volume * 0.193 * max(vec3(0.0), 1.0 - out0.rgb);
#endif
}
