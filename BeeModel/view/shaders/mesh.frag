#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "pictures.glsl"
#define NET(i) nets[i]
#define NET_SMALL
#include "net.glsl"
layout(location=0) in vec3 n; layout(location=1) flat in vec3 color; layout(location=2) flat in uint mirror; layout(location=3) in vec3 at; layout(location=4) flat in vec4 surface; layout(location=5) in vec3 own; layout(location=6) flat in vec4 cover;
layout(location=7) in vec2 mapped; layout(location=8) flat in uint which;
layout(location=0) out vec4 o;
layout(constant_id=0) const bool only_holes = false; // it is only for how far everything is
layout(constant_id=1) const bool all_detail = false; // every layer of noise, however little of the screen it gets
// A studio: a bright ceiling, a dark floor, and three lamps, which are softer in what is rough.
float lamp(vec3 d, vec3 to, float size, float rough) { float w = mix(0.03, 0.75, rough); return smoothstep(size - w, size + w * 0.3, dot(d, normalize(to))) / (1.0 + 1.5 * rough * rough); }
vec3 studio(vec3 d, float rough) {
    float up = smoothstep(-0.15 - rough, 0.5 + rough, d.z);
    vec3 c = mix(vec3(0.15, 0.143, 0.135), vec3(0.50, 0.53, 0.58), up);
    // Upright soft lights all round at the horizon, so that a wall mirrors more than one colour.
    float s = 0.5 + 0.5 * sin(atan(d.y, d.x) * 5.0 + 0.6), w = mix(0.04, 0.6, rough);
    c += vec3(0.42, 0.43, 0.45) * mix(smoothstep(0.62 - w, 0.62 + w, s), 0.4, rough * rough) * smoothstep(0.75, 0.1, abs(d.z - 0.05)) * min(1.0, 6.0 * length(d.xy));
    return c + vec3(1.0, 0.96, 0.9) * 3.8 * lamp(d, vec3(-0.55, -0.6, 0.75), 0.93, rough) + vec3(0.8, 0.9, 1.0) * 2.4 * lamp(d, vec3(0.85, -0.15, 0.35), 0.95, rough) + vec3(1.0) * 2.5 * lamp(d, vec3(0.1, 0.9, 0.5), 0.95, rough);
}
// A flat picture to model after: as it is, without light. What is faint of it leaves pixels out.
bool model_after() { return objects[which].wear.y > 0.5; }
void faint() { if (surface.w > 0.0 && fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715)))) < surface.w) discard; }
vec3 covered(vec3 base) {
    uint i = cover_picture(cover);
    if (i == 0u) return base;
    // The face itself, not what it seems to be if it is smooth. Which side is out the triangle doesn't say, but the normal does.
    vec3 dx = dFdx(own), dy = dFdy(own), f = cross(dx, dy);
    vec3 world = cross(dFdx(at), dFdy(at));
    if (dot(world, n) * (mirror == 1u ? -1.0 : 1.0) < 0.0) f = -f;
    uint wrap = floatBitsToUint(cover.x) >> 16;
    vec2 uv = wrap == 3u ? mapped : cover_place(cover, own, f), a = dFdx(uv), b = dFdy(uv);
    // Where a map of the world begins again there is no step.
    if (wrap == 2u) { a.x -= round(a.x); b.x -= round(b.x); }
    vec4 t = textureGrad(pictures[nonuniformEXT(i - 1u)], vec2(uv.x, 1.0 - uv.y), vec2(a.x, -a.y), vec2(b.x, -b.y));
    if (t.a < 0.5) discard; // a hole
    return base * t.rgb;
}
vec3 material(vec3 m, vec3 view, bool behind) {
    vec3 base = pow(color, vec3(2.2));
    float metal = surface.x, rough = surface.y;
    uint wear = floatBitsToUint(objects[which].wear.x);
    if (wear != 0u) {
        mat3 to = transpose(mat3(objects[which].row0.xyz, objects[which].row1.xyz, objects[which].row2.xyz)); // its columns: the object's axes
        vec3 size = vec3(length(to[0]), length(to[1]), length(to[2])), safe = max(size, vec3(1e-30)), on = n * to, u, v;
        lean_of(dFdx(own), dFdy(own), dFdx(mapped), dFdy(mapped), u, v);
        // How much of the surface a pixel shows, the narrow way, however the view is rolled: the low layers of noise
        // that is finer than that aren't worked out.
        const vec3 dx = dFdx(at), dy = dFdy(at); const float broad = max(length(dx), length(dy)); const vec3 across = broad > 0.0 ? cross(dx / broad, dy) : vec3(0);
        Feel f = net_run(wear, own / safe, mapped, dot(on, on) > 0.0 ? normalize(on) : vec3(0, 0, 1), across * to, size, u, v, all_detail ? 0.0 : length(across), 0.0);
        if (f.bent) { vec3 w = to * (f.normal / safe) * (behind ? -1.0 : 1.0); if (dot(w, w) > 0.0) { w = normalize(w); float c = dot(w, view); m = c < 0.01 ? normalize(w + view * (0.01 - c)) : w; } }
        base = f.color; metal = f.metallic; rough = f.roughness;
    }
    base = covered(base);
    rough = clamp(rough, 0.02, 1.0);
    float facing = max(dot(m, view), 1e-3);
    vec3 light = mix(vec3(0.17, 0.165, 0.16), vec3(0.46, 0.48, 0.52), 0.5 + 0.5 * m.z)
        + vec3(1.0, 0.96, 0.9) * 0.62 * max(dot(m, normalize(vec3(-0.55, -0.6, 0.75))), 0.0) + vec3(0.8, 0.9, 1.0) * 0.18 * max(dot(m, normalize(vec3(0.85, -0.15, 0.35))), 0.0) + 0.14 * max(dot(m, normalize(vec3(0.1, 0.9, 0.5))), 0.0);
    // How much of what is around it a surface mirrors: Karis' fit for GGX.
    vec4 r = rough * vec4(-1, -0.0275, -0.572, 0.022) + vec4(1, 0.0425, 1.04, -0.04);
    float a = min(r.x * r.x, exp2(-9.28 * facing)) * r.x + r.y;
    vec2 ab = vec2(-1.04, 1.04) * a + r.zw;
    // What bounces between the bumps of something rough comes out too, and in its colour.
    vec3 f0 = mix(vec3(0.04), base, metal), spec = (f0 * ab.x + ab.y) * (1.0 + f0 * (1.0 / (ab.x + ab.y) - 1.0));
    vec3 body = base * (1.0 - metal) * light;
    // Through something clear the studio is seen, bent and in its colour.
    float clear = surface.w * (1.0 - metal);
    if (clear > 0.0) body = mix(body, studio(normalize(refract(-view, m, 0.75) - 0.2 * m), max(rough, 0.25)) * sqrt(base), clear * 0.85);
    vec3 c = body + studio(reflect(-view, m), rough) * spec;
    uint glow = floatBitsToUint(surface.z);
    c += vec3(glow & 1023u, glow >> 10 & 1023u, glow >> 20 & 1023u) * 0.003;
    // What is brighter than the screen can show goes to white slowly.
    c = mix(c, 1.0 - 0.36 / (c + 0.2), step(0.4, c));
    return pow(max(c, 0.0), vec3(1.0 / 2.2));
}
void main() {
    if (only_holes) { covered(vec3(1)); if (model_after()) faint(); o = vec4(0); return; }
    if (model_after()) { vec3 c = covered(pow(color, vec3(2.2))); faint(); o = vec4(pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2)), 1); return; }
    vec3 m = normalize(n);
    const bool behind = gl_FrontFacing == (mirror == 1u);
    if (behind) m = -m; // the inside of an open mesh
    if (cam.eye.w > 1.5) {
        vec3 view = cam.eye.xyz - at;
        if (cam.lens.x > 0.5) {
            // Without perspective a flat face would mirror one point: it is lit as if seen from nearer.
            vec4 p = cam.vp * vec4(at, 1);
            vec3 right = normalize(vec3(cam.vp[0][0], cam.vp[1][0], cam.vp[2][0])), up = normalize(vec3(cam.vp[0][1], cam.vp[1][1], cam.vp[2][1]));
            view = cam.eye.xyz - 0.35 * (p.x * right + p.y * up);
        }
        o = vec4(material(m, normalize(view), behind), 1); return;
    }
    float key = max(dot(m, normalize(vec3(-0.4, -0.55, 0.75))), 0.0);
    float fill = max(dot(m, normalize(vec3(0.7, 0.3, 0.2))), 0.0);
    float sky = 0.5 + 0.5 * m.z;
    o = vec4(color * (0.22 + 0.62 * key + 0.16 * fill + 0.16 * sky), 1);
}
