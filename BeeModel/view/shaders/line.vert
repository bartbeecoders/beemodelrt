#version 460
#extension GL_GOOGLE_include_directive : require
#include "edit.glsl"
layout(location=0) out vec4 o_color;
void main() {
    uint a = words[push.at + gl_VertexIndex / 6 * 2], b = words[push.at + gl_VertexIndex / 6 * 2 + 1];
    bool seam = (a & 0x80000000u) != 0u, sharp = (a & 0x40000000u) != 0u; a &= 0x3fffffffu;
    bool whole = (b & 0x80000000u) != 0u, crease = (b & 0x40000000u) != 0u; b &= 0x3fffffffu;
    vec3 told = seam ? SEAM : sharp ? SHARP : CREASE;
    seam = seam || sharp || crease;
    vec4 p = clip(a), q = clip(b);
    // Without what is nearer than the nearest that is drawn.
    float dp = p.w - p.z, dq = q.w - q.z;
    if (dp < 0.0 && dq < 0.0) { gl_Position = vec4(0, 0, -1, 1); o_color = vec4(0); return; }
    if (dp < 0.0) p = mix(p, q, dp / (dp - dq)); else if (dq < 0.0) q = mix(q, p, dq / (dq - dp));
    int k = gl_VertexIndex % 6;
    bool end = k == 1 || k == 2 || k == 4; float side = k == 0 || k == 1 || k == 3 ? 1.0 : -1.0;
    vec2 d = (q.xy / q.w - p.xy / p.w) * cam.rect.zw;
    vec2 n = length(d) > 1e-6 ? normalize(vec2(-d.y, d.x)) : vec2(0, 1);
    vec4 c = end ? q : p;
    bool lit = push.level < 0.5 ? on(end ? b : a) : whole;
    c.xy += n * side * push.size * (seam && !lit ? 1.8 : 1.0) / cam.rect.zw * c.w;
    o_color = vec4(lit ? CHOSEN : seam ? told : PLAIN, push.alpha);
    gl_Position = nearer(c, lit ? 0.0015 : seam ? 0.0012 : 0.001);
}
