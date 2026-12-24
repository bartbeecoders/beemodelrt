#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "seen.glsl"
layout(location=0) in vec3 pos;
layout(location=0) flat out uint o_id;
void main() {
    Object o = objects[seen[gl_InstanceIndex]];
    // The same for all parts of one object.
    uint s = uint(o.state);
    o_id = ((s >> 2) + 1) << 1 | ((s & 3u) == 2u ? 1u : 0u);
    gl_Position = cam.vp * vec4(placed(o, pos), 1);
}
