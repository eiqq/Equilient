#ifndef AMBER_HORIZON
#define AMBER_HORIZON
vec3 amberDome(vec3 dir) {
    float height = max(dir.y, 0.0);
    float gradient = height * 3.7 / (1.0 + height * 2.7);
    vec3 base = mix(VALUE_rim.rgb, VALUE_zenith.rgb, gradient);
    float toward = max(dot(dir, frame.sun.xyz), 0.0);
    float belt = (1.0 - smoothstep(0.0, 0.53, height)) * VALUE_low.x;
    float sunset = belt * smoothstep(-0.13, 0.035, frame.sun.y);
    return mix(base, vec3(0.995, 0.576, 0.329), sunset * (0.24 + 0.56 * toward * toward));
}

vec3 amberDeep() {
    float skylight = clamp(frame.eye.y / 15.0, 0.0, 1.0);
    return vec3(0.029, 0.245, 0.268) * (0.085 + skylight * (0.12 + 0.795 * VALUE_day.x));
}

vec3 amberFog(vec3 c, vec3 p) {
    float dist = length(p);
    vec2 ranges = vec2(dist, max(length(p.xz), abs(p.y)));
    vec2 start = frame.fogRange.xz;
    vec2 width = max(frame.fogRange.yw - start, vec2(0.0001));
    vec2 amounts = clamp((ranges - start) / width, 0.0, 1.0);
    float limit = max(amounts.x, amounts.y) * frame.fogColor.a;
    vec3 gameColor = mix(c, frame.fogColor.rgb, limit);
    if (frame.weather.w > 1.5 || frame.effects.x > 0.0) return gameColor;
    if (frame.weather.w == 1.0) {
        float murk = max(limit, 1.0 - exp2(-0.178 * dist));
        vec3 submerged = mix(c * vec3(0.66, 0.94, 0.944), amberDeep(), murk);
        return mix(min(submerged, gameColor), submerged, VALUE_day.x);
    }
    vec3 dir = p / max(dist, 0.001);
    float mist = 1.0 - exp2(-max(dist - 6.0, 0.0) * (0.00225 + VALUE_storm.x * 0.008));
    vec3 hazy = mix(c, amberDome(dir), max(limit, mist));
    return mix(min(hazy, gameColor), hazy, VALUE_day.x);
}
#endif
