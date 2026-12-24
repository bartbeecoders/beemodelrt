#version 460
#extension GL_GOOGLE_include_directive : require
#include "trace.glsl"
// What was traced so far, made fit for a screen: as film.rt does it.
layout(push_constant) uniform Push { uvec2 grains; vec2 corner; uint wide, high, step_, film; float exposure; uint cleaned; } go;
layout(location=0) out vec4 o;
const float GREY[65] = float[](0.0000, 0.0000, 0.0000, 0.0001, 0.0003, 0.0005, 0.0008, 0.0012, 0.0018, 0.0026, 0.0036, 0.0049, 0.0065, 0.0086, 0.0112, 0.0144, 0.0184, 0.0233, 0.0294, 0.0367, 0.0458, 0.0553, 0.0659, 0.0772, 0.0893, 0.1029, 0.1170, 0.1333, 0.1503, 0.1693, 0.1899, 0.2120, 0.2369, 0.2629, 0.2924, 0.3235, 0.3571, 0.3932, 0.4306, 0.4697, 0.5086, 0.5461, 0.5824, 0.6170, 0.6493, 0.6805, 0.7089, 0.7363, 0.7613, 0.7850, 0.8072, 0.8275, 0.8472, 0.8647, 0.8816, 0.8972, 0.9117, 0.9256, 0.9381, 0.9503, 0.9613, 0.9719, 0.9818, 0.9908, 0.9994);
// Row by row, so the vector goes in front.
const mat3 WIDER = mat3(0.6274, 0.3293, 0.0433, 0.0691, 0.9195, 0.0113, 0.0164, 0.0880, 0.8956), NARROWER = mat3(1.6605, -0.5876, -0.0728, -0.1246, 1.1329, -0.0083, -0.0182, -0.1006, 1.1187),
    IN = mat3(0.89664, 0.05876, 0.04460, 0.08931, 0.80843, 0.10225, 0.10654, 0.07077, 0.82269), OUT = mat3(1.07809, -0.08168, 0.00359, -0.04057, 1.04728, -0.00671, -0.10997, -0.08689, 1.19686);
float grey(float x) { float k = x * 64.0; int i = min(int(k), 63); return mix(GREY[i], GREY[i + 1], k - float(i)); }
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
    c *= go.exposure;
    if (go.film == 0u) {
        c = clamp((log2(max(c * WIDER * IN, 1e-10)) + 12.47393) / 16.5, 0.0, 1.0);
        float a = min(c.r, min(c.g, c.b)), b = max(c.r, max(c.g, c.b));
        vec3 d = vec3(grey(c.r), grey(c.g), grey(c.b));
        float x = min(d.r, min(d.g, d.b)), y = max(d.r, max(d.g, d.b));
        d = pow(clamp(d + (x + (y - x) * (c - a) / max(b - a, 1e-6) - d) * 1.136, 0.0, 1.0), vec3(2.4));
        o = vec4(pow(clamp(max(d * OUT, 0.0) * NARROWER, 0.0, 1.0), vec3(1.0 / 2.4)), 1);
        return;
    }
    c = clamp(c, 0.0, 1.0);
    o = vec4(mix(1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, c * 12.92, lessThanEqual(c, vec3(0.0031308))), 1);
}
