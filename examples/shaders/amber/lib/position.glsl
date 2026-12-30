// The game uses reversed depth in [0, 1]. Leave the homogeneous
// coordinate intact for directions at infinity.
vec4 amberUnproject(vec2 uv, float z) {
    return frame.inverseView * (frame.inverseProjection * vec4(uv * 2.0 - 1.0, z, 1.0));
}
