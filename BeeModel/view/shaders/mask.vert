#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "seen.glsl"
layout(location=0) in vec3 pos;
layout(location=0) flat out uint o_id;
void main() {
    Object o = objects[seen[gl_InstanceIndex]];
    o_id = (seen[gl_InstanceIndex] + 1) << 1 | (o.state > 1.5 ? 1u : 0u);
    gl_Position = cam.vp * vec4(placed(o, pos), 1);
}
