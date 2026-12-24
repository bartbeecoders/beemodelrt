#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "seen.glsl"
layout(location=0) in vec3 pos;
layout(location=0) out vec4 o_color;
void main() {
    Object o = objects[seen[gl_InstanceIndex]];
    o_color = vec4(o.state > 1.5 ? vec3(1.0, 0.66, 0.20) : o.state > 0.5 ? vec3(0.93, 0.34, 0.0) : vec3(0.60), 1);
    gl_Position = cam.vp * vec4(placed(o, pos), 1);
}
