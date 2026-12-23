#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location=0) in vec4 near_p; layout(location=1) in vec4 far_p;
layout(location=0) out vec4 o;
// `w` is how much of the ground a pixel covers; taken before `step_` differs between pixels.
float lines(vec2 at, vec2 w, float step_) {
    vec2 q = at / step_; w /= step_;
    vec2 g = abs(fract(q - 0.5) - 0.5) / max(w, 1e-6);
    return (1.0 - min(min(g.x, g.y), 1.0)) * (1.0 - smoothstep(0.2, 0.6, max(w.x, w.y)));
}
const vec3 AXIS[3] = vec3[3](vec3(0.78, 0.25, 0.30), vec3(0.45, 0.68, 0.22), vec3(0.25, 0.47, 0.80));
void main() {
    int n = int(cam.lens.w + 0.5), u = n == 0 ? 1 : 0, v = n == 2 ? 1 : 2;
    vec3 a = near_p.xyz / near_p.w, b = far_p.xyz / far_p.w;
    float t = -a[n] / (b[n] - a[n]);
    vec3 p = a + t * (b - a);
    vec2 at = vec2(p[u], p[v]), w = fwidth(at);
    // Lines a power of ten apart, chosen for each pixel so that they are never closer than about 8
    // pixels; the finest fade as they get there, so zooming never makes them jump.
    float lod = log(max(length(w) * 8.0, 1e-6)) / log(10.0), level = floor(lod) + 1.0, fade = 1.0 - fract(lod);
    float step_ = pow(10.0, level);
    float fine = lines(at, w, step_) * 0.5 * fade, coarse = lines(at, w, step_ * 10.0) * mix(0.6, 0.5, fade), most = lines(at, w, step_ * 100.0) * 0.7;
    vec4 c = vec4(vec3(0.42), max(max(fine, coarse), most));
    if (abs(at.y) < w.y) c = vec4(AXIS[u], 0.9 * (1.0 - abs(at.y) / w.y) + 0.1);
    if (abs(at.x) < w.x) c = vec4(AXIS[v], 0.9 * (1.0 - abs(at.x) / w.x) + 0.1);
    c.a *= smoothstep(0.01, 0.12, abs(normalize(b - a)[n])); // seen edge on, it goes
    if (t <= 0.0 || t >= 1.0 || c.a <= 0.003) discard;
    vec4 clip = cam.vp * vec4(p, 1);
    // Behind everything when it is only graph paper, seen straight on.
    gl_FragDepth = cam.lens.x > 0.5 && abs(normalize(b - a)[n]) > 0.9999 ? 1e-7 : clip.z / clip.w;
    o = c;
}
