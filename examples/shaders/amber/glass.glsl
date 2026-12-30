#include "lib/light.glsl"
#include "lib/horizon.glsl"

void surface(inout Surface s) {
    amberLight(s);
    s.color.rgb = amberFog(s.color.rgb, s.position);
}
