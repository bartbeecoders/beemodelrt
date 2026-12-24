#version 460
layout(location=0) in vec2 uv; layout(location=1) in vec2 local; layout(location=2) flat in vec4 color;
layout(location=3) flat in vec4 clip; layout(location=4) flat in vec4 shape; layout(location=5) flat in vec2 half_size; layout(location=6) flat in vec4 ends;
layout(set=0, binding=0) uniform sampler2D atlas; layout(set=0, binding=1) uniform sampler2D image0; layout(set=0, binding=2) uniform sampler2D image1;
layout(location=0) out vec4 o;
vec3 hue(float h) { return clamp(abs(mod(h * 6.0 + vec3(0, 4, 2), 6.0) - 3.0) - 1.0, 0.0, 1.0); }
// One of the app's images: whole pixels when it is enlarged, the mean of what one covers when it isn't.
vec3 shown(sampler2D image, vec2 dx, vec2 dy) {
    vec2 size = vec2(textureSize(image, 0));
    vec3 c = vec3(0);
    if (length(dx * size) <= 1.0) c = texelFetch(image, clamp(ivec2(uv * size), ivec2(0), ivec2(size) - 1), 0).rgb;
    else { int n = int(clamp(ceil(length(dx * size)), 2.0, 8.0)); for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) c += texture(image, uv + dx * ((float(i) + 0.5) / float(n) - 0.5) + dy * ((float(j) + 0.5) / float(n) - 0.5)).rgb; c /= float(n * n); }
    return c;
}
// Which side of a line p is on, 1 or -1: the same for both triangles that share it, so that no pixel has both or none.
float side(vec2 a, vec2 b, vec2 p) {
    bool turned = a.x > b.x || a.x == b.x && a.y > b.y; vec2 u = turned ? b : a, v = turned ? a : b;
    return ((v.x - u.x) * (p.y - u.y) - (v.y - u.y) * (p.x - u.x) >= 0.0) == turned ? -1.0 : 1.0;
}
void main() {
    vec2 at = gl_FragCoord.xy;
    if (at.x < clip.x || at.y < clip.y || at.x > clip.z || at.y > clip.w) discard;
    if (shape.y == 3.0) { vec2 dx = dFdx(uv), dy = dFdy(uv); o = vec4((shape.z < 0.5 ? shown(image0, dx, dy) : shown(image1, dx, dy)) * color.rgb, color.a); return; }
    if (shape.y == 4.0) { o = vec4(mix(vec3(1), hue(color.r), uv.x) * (1.0 - uv.y), color.a); return; } // the tones of a hue
    if (shape.y == 5.0) { o = vec4(hue(uv.x), color.a); return; }
    if (shape.y == 6.0) { o = mix(color, ends, clamp(local.y / max(half_size.y * 2.0, 1.0) + 0.5, 0.0, 1.0)); return; }
    if (shape.y == 7.0) { // inside of ends.xy, ends.zw and the third corner, either way round
        float n = side(ends.xy, ends.zw, uv) + side(ends.zw, shape.xz, uv) + side(shape.xz, ends.xy, uv);
        if (abs(n) < 2.5) discard;
        o = color; return;
    }
    float a;
    if (shape.y == 1.0) a = texture(atlas, uv).r;
    else if (shape.y == 2.0) { // from ends.xy to ends.zw, 2 * radius wide
        vec2 d = ends.zw - ends.xy, p = uv - ends.xy;
        a = clamp(shape.x + 0.5 - length(p - d * clamp(dot(p, d) / max(dot(d, d), 1e-6), 0.0, 1.0)), 0.0, 1.0);
    }
    else {
        float r = min(shape.x, min(half_size.x, half_size.y));
        vec2 q = abs(local) - half_size + r;
        float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
        a = clamp(0.5 - d / (1.0 + shape.w), 0.0, 1.0);
        if (shape.z > 0.0) a *= clamp(d + shape.z + 0.5, 0.0, 1.0);
    }
    o = vec4(color.rgb, color.a * a);
}
