#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location=0) in vec3 pos; layout(location=1) in uint packed_n;
layout(location=0) out vec3 o_n; layout(location=1) flat out vec3 o_color; layout(location=2) flat out uint o_mirror;
void main() {
    Object o = objects[gl_InstanceIndex];
    ivec3 b = ivec3(packed_n << 22, packed_n << 12, packed_n << 2) >> 22; // 10 bits each, with their signs
    vec3 n = vec3(b) / 511.0, r0 = o.row0.xyz, r1 = o.row1.xyz, r2 = o.row2.xyz;
    // Normals turn by the cofactors, which exist even for something squashed flat.
    vec3 c0 = cross(r1, r2), c1 = cross(r2, r0), c2 = cross(r0, r1);
    float det = dot(r0, c0);
    o_mirror = det < 0.0 ? 1u : 0u;
    o_n = vec3(dot(c0, n), dot(c1, n), dot(c2, n)) * (det < 0.0 ? -1.0 : 1.0);
    // The interpolator loses what is very small or large.
    o_n /= max(max(abs(o_n.x), max(abs(o_n.y), abs(o_n.z))), 1e-30);
    o_color = o.color;
    gl_Position = cam.vp * vec4(placed(o, pos), 1);
}
