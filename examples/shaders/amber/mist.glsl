#include "lib/horizon.glsl"

void surface(inout Surface s) {
    s.color.rgb = amberFog(s.color.rgb, s.position);
}
