#include "common.glsl"
// What edit mode draws over a mesh: points (x, y, z, 1 if chosen), then lines, triangles and dots that name them.
layout(set=0, binding=5, std430) readonly buffer Words { uint words[]; };
layout(push_constant, std430) uniform Push { vec4 row0, row1, row2; uint at; float size, alpha, level; } push;
bool on(uint p) { return words[p * 4 + 3] != 0u; }
vec4 clip(uint p) {
    vec4 q = vec4(uintBitsToFloat(words[p * 4]), uintBitsToFloat(words[p * 4 + 1]), uintBitsToFloat(words[p * 4 + 2]), 1);
    return cam.vp * vec4(dot(push.row0, q), dot(push.row1, q), dot(push.row2, q), 1);
}
// A little toward the eye, so that the mesh itself doesn't hide it.
vec4 nearer(vec4 c, float k) { if (cam.lens.x > 0.5) c.z += k * cam.lens.z / (2.0 * cam.lens.y); else c.z *= 1.0 + k; return c; }
const vec3 PLAIN = vec3(0.03), CHOSEN = vec3(1.0, 0.55, 0.05), SEAM = vec3(0.9, 0.12, 0.1), SHARP = vec3(0.0, 0.75, 0.85), CREASE = vec3(0.75, 0.2, 0.75);
