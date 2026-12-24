#extension GL_EXT_nonuniform_qualifier : require
#ifndef PICTURE_SET
#define PICTURE_SET 1
#endif
layout(set=PICTURE_SET, binding=0) uniform sampler2D pictures[256];
// Where in its picture a place of an object is: as Cover::place in cover.rt. `p`: in metres along the object's own axes; `n`: where the face looks.
// Not for 3: that is by the mesh's own map.
vec2 cover_place(vec4 cover, vec3 p, vec3 n) {
    uint wrap = floatBitsToUint(cover.x) >> 16;
    float s = sin(cover.w), c = cos(cover.w);
    if (wrap == 2u) { vec3 d = normalize(p); return vec2((atan(d.y, d.x) / 6.2831853 + 0.5) * cover.y + cover.w / 6.2831853, asin(clamp(d.z, -1.0, 1.0)) / 3.1415927 + 0.5); }
    vec3 a = abs(n);
    vec2 q = wrap == 1u ? p.xy : a.z >= a.x && a.z >= a.y ? vec2(p.x, n.z < 0.0 ? -p.y : p.y) : a.x >= a.y ? vec2(n.x < 0.0 ? -p.y : p.y, p.z) : vec2(n.y > 0.0 ? -p.x : p.x, p.z);
    return vec2(q.x * c + q.y * s, q.y * c - q.x * s) * cover.yz + 0.5;
}
uint cover_picture(vec4 cover) { return floatBitsToUint(cover.x) & 0xffffu; } // + 1, or 0 for none
