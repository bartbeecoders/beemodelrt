#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require
#include "common.glsl"
layout(set=0, binding=2) uniform utexture2D ids; layout(set=0, binding=3) uniform texture2D id_depth; layout(set=0, binding=4) uniform texture2D depth;
layout(location=0) out vec4 o;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy), low = ivec2(cam.rect.xy), high = low + ivec2(cam.rect.zw) - 1;
    uint here = texelFetch(ids, p, 0).r;
    float a = 0.0, active_ = 0.0;
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
        ivec2 q = clamp(p + ivec2(x, y), low, high);
        uint id = texelFetch(ids, q, 0).r;
        if (id == here) continue;
        float c = clamp(2.0 - length(vec2(x, y)), 0.0, 1.0);
        if (c <= 0.0) continue;
        ivec2 s = id != 0u ? q : p; // a pixel of what is outlined
        float mine = away(texelFetch(id_depth, s, 0).r), first = away(texelFetch(depth, s, 0).r);
        if (first < mine - 0.01 * cam.lens.z) c *= 0.35; // it is behind something
        a = max(a, c);
        if (((id | here) & 1u) == 1u) active_ = 1.0;
    }
    if (a <= 0.0) discard;
    o = vec4(mix(vec3(0.93, 0.34, 0.0), vec3(1.0, 0.66, 0.20), active_), a);
}
