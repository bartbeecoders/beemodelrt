#version 460
layout(location=0) in vec4 color; layout(location=1) in vec2 at;
layout(location=0) out vec4 o;
void main() { float r = length(at), w = fwidth(r); float a = 1.0 - smoothstep(1.0 - w, 1.0, r); if (a <= 0.0) discard; o = vec4(color.rgb, color.a * a); }
