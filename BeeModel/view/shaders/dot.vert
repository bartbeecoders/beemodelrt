#version 460
#extension GL_GOOGLE_include_directive : require
#include "edit.glsl"
layout(location=0) out vec4 o_color; layout(location=1) out vec2 o_at;
void main() {
    uint p = words[push.at + gl_VertexIndex / 6];
    int k = gl_VertexIndex % 6;
    o_at = vec2(k == 1 || k == 2 || k == 4 ? 1.0 : -1.0, k == 0 || k == 1 || k == 3 ? 1.0 : -1.0);
    vec4 c = clip(p);
    c.xy += o_at * push.size / cam.rect.zw * c.w;
    o_color = vec4(on(p) ? CHOSEN : PLAIN, push.alpha);
    gl_Position = nearer(c, on(p) ? 0.003 : 0.0025);
}
