struct Object { vec4 row0, row1, row2; vec3 color; float state; vec4 surface, cover, wear; }; // state: 0, 1 selected, 2 active too, + 4 times which object it is; surface: metallic, roughness, what it glows in (packed), how much is seen through it; cover: its picture + 1 and how it lies (packed), how often that fits into a m; wear: where in `nets` the net of nodes is that it wears, or 0; whether it is a picture to model after, or 0etre across and up, its turn
layout(set=0, binding=0, std430) readonly buffer Objects { Object objects[]; };
layout(set=0, binding=9, std430) readonly buffer Nets { uint nets[]; };
layout(set=0, binding=1, std140) uniform Camera {
    mat4 vp, inv;
    vec4 rect;  // of the view, in pixels
    vec4 lens;  // 1 without perspective; its reach, or what is nearest; how far the target is; the grid's normal: 0 X, 1 Y, 2 Z
    vec4 eye;   // where it is, or which way it is without perspective; below 0 wireframe, by how wide a line is, 1 solid, 2 materials
} cam;
vec3 placed(Object o, vec3 p) { vec4 q = vec4(p, 1); return vec3(dot(o.row0, q), dot(o.row1, q), dot(o.row2, q)); }
float away(float depth) { return cam.lens.x > 0.5 ? (0.5 - depth) * 2.0 * cam.lens.y : cam.lens.y / max(depth, 1e-9); }
#include "unfold.glsl"
