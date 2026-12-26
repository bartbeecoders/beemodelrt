#version 460
#extension GL_GOOGLE_include_directive : require
#include "trace.glsl"
// What was traced so far, made fit for a screen: as bath.rt does it.
layout(push_constant) uniform Push { uvec2 grains; vec2 corner; uint wide, high, step_, cleaned; uvec2 bath; } go;
layout(location=0) out vec4 o;
// Row by row, so the vector goes in front.
const mat3 WIDER = mat3(0.6274, 0.3293, 0.0433, 0.0691, 0.9195, 0.0113, 0.0164, 0.0880, 0.8956), NARROWER = mat3(1.6605, -0.5876, -0.0728, -0.1246, 1.1329, -0.0083, -0.0182, -0.1006, 1.1187),
    IN = mat3(0.89664, 0.05876, 0.04460, 0.08931, 0.80843, 0.10225, 0.10654, 0.07077, 0.82269), OUT = mat3(1.07809, -0.08168, 0.00359, -0.04057, 1.04728, -0.00671, -0.10997, -0.08689, 1.19686);
const mat3 INSET = mat3(0.856627, 0.095121, 0.048252, 0.137319, 0.761242, 0.101439, 0.111898, 0.076799, 0.811302), OUTSET = mat3(1.197441, -0.144262, -0.053180, -0.196475, 1.354095, -0.157621, -0.146557, -0.108284, 1.254841);
// Where in the numbers from bath.rt: eight about all of it, four tables of 65, the fading, and the curves.
const int GREY = 8, PUNCHY = 73, USUAL = 138, LOOK = 203, FADES = 268, BLACK = 281, BY = 284, LINES = 287, PLACES = 1024;
#define N(i) Numbers(go.bath).v[i]
float on(int t, float x) { float k = x * 64.0; int i = min(int(k), 63); return mix(N(t + i), N(t + i + 1), k - float(i)); }
vec3 on3(int t, vec3 x) { return vec3(on(t, x.r), on(t, x.g), on(t, x.b)); }
float back(int t, float y) {
    int a = 0, b = 64;
    while (b - a > 1) { int m = (a + b) / 2; if (N(t + m) <= y) a = m; else b = m; }
    float w = N(t + b) - N(t + a);
    return (float(a) + (w > 0.0 ? clamp((y - N(t + a)) / w, 0.0, 1.0) : 0.0)) / 64.0;
}
float line(int k, float x) {
    int t = LINES + k * (6 + PLACES);
    if (x < N(t)) return N(t + 5) - (N(t) - x) * N(t + 3);
    if (x >= N(t + 1)) return N(t + 5 + PLACES) + (x - N(t + 1)) * N(t + 4);
    float p = (x - N(t)) * N(t + 2); int i = clamp(int(p), 0, PLACES - 1);
    return mix(N(t + 5 + i), N(t + 6 + i), p - float(i));
}
vec3 steps(vec3 c, float wide) { return clamp((log2(max(c, 1e-10)) + 12.47393) / wide, 0.0, 1.0); }
vec3 light(vec3 x, float wide) { return exp2(x * wide - 12.47393); }
vec3 screen(vec3 c) { return mix(1.055 * pow(max(c, 1e-9), vec3(1.0 / 2.4)) - 0.055, c * 12.92, lessThanEqual(c, vec3(0.0031308))); }
vec3 faded(vec3 c) {
    c = clamp(c, 1.0 / 5688.0, 5898.5);
    float most = max(c.r, max(c.g, c.b)), k = steps(vec3(most), 25.0).x * 32.0 - 20.0;
    if (k <= 0.0) return c;
    int i = min(int(k), 11);
    float f = N(FADES + i) * pow(N(FADES + i + 1) / N(FADES + i), k - float(i));
    return mix(c, vec3(most), f);
}
vec3 filmic(vec3 c, int look) {
    c = faded(c);
    if (look > 0) { vec3 x = steps(c, 16.5); if (look != 4) { x = on3(LOOK, x); x = vec3(back(USUAL, x.r), back(USUAL, x.g), back(USUAL, x.b)); } c = faded(light(x, 16.5)); }
    return on3(USUAL, steps(c, 16.5));
}
vec3 tinted(vec3 c, int look) {
    c = c * WIDER * INSET;
    if (look == 9) return vec3(dot(max(c, 0.0), vec3(0.258924, 0.610499, 0.130578)));
    c = steps(c, 25.0);
    if (look == 8) c = on3(PUNCHY, c);
    else { c = (c - 0.4) * N(4) + 0.4; c = mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, N(5)); }
    return light(c, 25.0) * OUTSET * NARROWER;
}
vec3 agx(vec3 c) {
    c = steps(c * WIDER * IN, 16.5);
    float a = min(c.r, min(c.g, c.b)), b = max(c.r, max(c.g, c.b));
    vec3 d = on3(GREY, c);
    float x = min(d.r, min(d.g, d.b)), y = max(d.r, max(d.g, d.b));
    d = pow(clamp(d + (x + (y - x) * (c - a) / max(b - a, 1e-6) - d) * 1.136, 0.0, 1.0), vec3(2.4));
    return pow(clamp(max(d * OUT, 0.0) * NARROWER, 0.0, 1.0), vec3(1.0 / 2.4));
}
vec3 neutral(vec3 c) {
    c = clamp(c, 0.0, 1.0e10);
    float least = min(c.r, min(c.g, c.b));
    c -= least < 0.08 ? least - 6.25 * least * least : 0.04;
    float most = max(c.r, max(c.g, c.b)), from = 0.76, left = 0.24;
    if (most < from) return screen(max(c, 0.0));
    float now = 1.0 - left * left / (most + left - from), k = 1.0 - 1.0 / (0.15 * (most - now) + 1.0);
    return screen(max(mix(c * now / most, vec3(now), k), 0.0));
}
vec3 at(ivec2 p) {
    p = clamp(p, ivec2(0), ivec2(go.wide, go.high) - 1);
    const uint k = uint(p.y) * go.wide + uint(p.x);
    if (go.cleaned != 0u) { uvec2 b = Cleans(go.grains).v[k]; return vec3(unpackHalf2x16(b.x), unpackHalf2x16(b.y).x); }
    vec4 l = Grains(go.grains).v[k].light;
    return l.rgb / max(l.w, 1.0);
}
void main() {
    vec2 p = (gl_FragCoord.xy - go.corner) / float(go.step_);
    vec3 c;
    if (go.step_ == 1u) c = at(ivec2(p));
    else { p -= 0.5; ivec2 i = ivec2(floor(p)); vec2 f = p - vec2(i); c = mix(mix(at(i), at(i + ivec2(1, 0)), f.x), mix(at(i + ivec2(0, 1)), at(i + 1), f.x), f.y); }
    if (N(6) != 0.0) for (int i = 0; i < 3; i++) c[i] = line(i + 1, line(0, (c[i] - N(BLACK + i)) * N(BY + i)));
    c *= N(0);
    const int film = int(N(1)), look = int(N(2));
    c = film == 0 ? agx(look > 0 ? tinted(c, look) : c) : film == 1 ? screen(clamp(c, 0.0, 1.0)) : film == 2 ? filmic(c, look) : neutral(c);
    c = clamp(c, 0.0, 1.0);
    if (N(3) != 1.0) c = pow(c, vec3(N(3)));
    o = vec4(c, 1);
}
