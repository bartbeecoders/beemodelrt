#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location=0) out vec4 near_p; layout(location=1) out vec4 far_p;
void main() {
    vec2 c = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0;
    near_p = cam.inv * vec4(c, 1, 1); far_p = cam.inv * vec4(c, 0.0001, 1); // reversed depth
    gl_Position = vec4(c, 0, 1);
}
