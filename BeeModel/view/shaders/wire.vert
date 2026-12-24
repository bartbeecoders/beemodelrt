#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "seen.glsl"
layout(location=0) in vec3 pos;
layout(location=0) out vec4 o_color;
void main() {
    Object o = objects[seen[gl_InstanceIndex]];
    uint s = uint(o.state) & 3u;
    o_color = vec4(s == 2u ? vec3(1.0, 0.66, 0.20) : s == 1u ? vec3(0.93, 0.34, 0.0) : vec3(0.60), 1);
    gl_Position = cam.vp * vec4(placed(o, pos), 1);
}
