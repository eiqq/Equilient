#include "lamp.glsl"
#include "shadow.glsl"

void amberLight(inout Surface s) {
    vec3 dp = cross(dFdx(s.position), dFdy(s.position));
    vec3 face = dp * inversesqrt(max(dot(dp, dp), 1e-30));
    if (s.material == LUMINOUS) {
        amberLamp(s);
        return;
    }
    // Retain the game's lightmap, including its night brightness and AO.
    float openSky = s.light.y * (1.0 - 0.89 * s.light.x * s.light.x);
    if (openSky < 0.003) return;
    float dayAmount = VALUE_day.x;
    float sunAmount = VALUE_beam.x;
    float moonAmount = VALUE_silver.x;
    vec3 source = frame.sun.y >= frame.moon.y ? frame.sun.xyz : frame.moon.xyz;
    float nl = clamp(dot(s.normal, source), -1.0, 1.0);
    bool leaf = s.material == CANOPY;
    bool plant = leaf || s.material == SPROUT || s.material == STEM || s.material == CROWN;
    float diffuse = max(nl, 0.0);
    float through = 0.0;
    if (plant) {
        diffuse = leaf ? abs(nl) : 0.47 + 0.39 * abs(nl);
        float forward = max(dot(normalize(s.position), frame.sun.xyz), 0.0);
        through = smoothstep(0.64, 0.985, forward) * (leaf ? 0.24 : 0.17);
    }
    float clearLight = sunAmount + moonAmount;
    float direct = 0.0;
    if (clearLight > 0.0 && diffuse + through > 0.0) {
        direct = amberVisibility(s.position, face) * smoothstep(0.16, 0.93, s.light.y);
    }

    vec3 duskShade = vec3(0.56, 0.689, 0.77);
    vec3 noonShade = mix(vec3(0.625, 0.784, 0.83), vec3(0.80, 0.876, 0.91), VALUE_storm.x);
    vec3 gain = mix(duskShade, noonShade, dayAmount);
    gain += direct * diffuse * moonAmount * vec3(0.255, 0.237, 0.204);
    vec3 amber = VALUE_gold.rgb * vec3(1.115, 0.838, 0.709);
    gain += direct * sunAmount * amber * (0.556 * sqrt(diffuse) + through);
    vec3 c = s.color.rgb;
    vec3 result = c * gain;
    if (plant) {
        // Scatter a little warm light into the darker channels of green foliage.
        result += c.g * vec3(0.67, 0.375, 0.055) * through * sunAmount * (0.24 + 0.76 * direct);
    }
    s.color.rgb = mix(c, result, openSky);
}
