#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "seen.glsl"
layout(location=0) in vec3 pos; layout(location=1) in uint packed_n; layout(location=2) in vec2 uv; // the last says something only of meshes with a map
layout(location=0) out vec3 o_n; layout(location=1) flat out vec3 o_color; layout(location=2) flat out uint o_mirror; layout(location=3) out vec3 o_at; layout(location=4) flat out vec4 o_surface; layout(location=5) out vec3 o_own; layout(location=6) flat out vec4 o_cover;
layout(location=7) out vec2 o_uv; layout(location=8) flat out uint o_which;
invariant gl_Position; // drawn twice, it is in the same place
void main() {
    Object o = objects[seen[gl_InstanceIndex]];
    vec3 n = unfolded(packed_n), r0 = o.row0.xyz, r1 = o.row1.xyz, r2 = o.row2.xyz;
    // Normals turn by the cofactors, which exist even for something squashed flat.
    vec3 c0 = cross(r1, r2), c1 = cross(r2, r0), c2 = cross(r0, r1);
    float det = dot(r0, c0);
    o_mirror = det < 0.0 ? 1u : 0u;
    o_n = vec3(dot(c0, n), dot(c1, n), dot(c2, n)) * (det < 0.0 ? -1.0 : 1.0);
    // The interpolator loses what is very small or large.
    o_n /= max(max(abs(o_n.x), max(abs(o_n.y), abs(o_n.z))), 1e-30);
    o_color = o.color;
    o_surface = o.surface;
    o_cover = o.cover;
    uint wear = floatBitsToUint(o.wear.x);
    o_uv = floatBitsToUint(o.cover.x) >> 16 == 3u || wear != 0u && nets[wear + 6] != 0u ? uv : vec2(0);
    o_which = seen[gl_InstanceIndex];
    // In metres along its own axes.
    o_own = pos * vec3(length(vec3(r0.x, r1.x, r2.x)), length(vec3(r0.y, r1.y, r2.y)), length(vec3(r0.z, r1.z, r2.z)));
    o_at = placed(o, pos);
    gl_Position = cam.vp * vec4(o_at, 1);
}
