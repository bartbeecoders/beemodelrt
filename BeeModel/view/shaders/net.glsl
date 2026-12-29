// A net of nodes for one place of a surface: net.rt of the scene, line by line where that is possible, so that both give the same.
// Who includes this says what NET(i) is, a word of what worn.rt makes, and has pictures.glsl. With NET_SMALL a picture is taken as small as it is seen.
const uint HELD = 24, STEPS = 2048;
struct Feel { vec3 color; float metallic, roughness; bool bent; vec3 normal; }; // the last only if it is bent: in metres along the object's axes
const uint N_VALUE = 1, N_COLOR = 2, N_PLACE = 3, N_MAPPING = 4, N_NOISE = 5, N_VORONOI = 6, N_WAVE = 7, N_CHECKER = 8, N_GRADIENT = 9, N_BRICK = 10, N_MAGIC = 11, N_RAMP = 12, N_MIX = 13, N_MATH = 14, N_RANGE = 15, N_HUE = 16, N_BRIGHT = 17, N_INVERT = 18, N_GAMMA = 19, N_SPLIT = 20, N_JOIN = 21, N_PICTURE = 22, N_BUMP = 23, N_RELIEF = 24, N_VECTORS = 25;
vec3 net_held[HELD];
vec3 net_whole, net_looks; vec2 net_map; // at the place where the order at hand is run
float net_wide, net_blur; // how many metres across what is seen at once there is, or 0, and how much of that is by scattered light: `wide` and `blur` of a Point in net.rt
uint net_numbers;
float unit_(float v) { return clamp(v, 0.0, 1.0); }
float even_(float t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
float ease_(float t) { return t * t * (3.0 - 2.0 * t); }
vec3 net_number(uint i) { uint k = net_numbers + i * 3; return uintBitsToFloat(uvec3(NET(k), NET(k + 1), NET(k + 2))); }
vec3 net_read(uint a) {
    uint i = a & 0xffffu;
    vec3 v = (a & 1u << 17) != 0u ? net_whole : (a & 1u << 20) != 0u ? net_looks : (a & 1u << 21) != 0u ? vec3(net_map, 0) : (a & 1u << 16) != 0u ? net_number(i) : net_held[min(i, HELD - 1)];
    return (a & 1u << 18) != 0u ? vec3(dot(v, vec3(0.2126, 0.7152, 0.0722))) : (a & 1u << 19) != 0u ? vec3((v.x + v.y + v.z) / 3.0) : v;
}
uint left_(uint v, int k) { return v << k | v >> (32 - k); }
uint hash_(uvec3 k) {
    const uint s = 0xdeadbeefu + (3u << 2) + 13u;
    uint a = s + k.x, b = s + k.y, c = s + k.z;
    c ^= b; c -= left_(b, 14); a ^= c; a -= left_(c, 11); b ^= a; b -= left_(a, 25); c ^= b; c -= left_(b, 16);
    a ^= c; a -= left_(c, 4); b ^= a; b -= left_(a, 14); c ^= b; return c - left_(b, 24);
}
vec3 dots_(vec3 c) {
    uvec3 v = uvec3(ivec3(c)) * 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v = uvec3(ivec3(v) ^ ivec3(v) >> 16);
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return vec3(v & 0x7fffffffu) / 2147483647.0;
}
float bricks_(int n) {
    uint m = uint(n + 1013) & 0x7fffffffu;
    m = m >> 13 ^ m;
    return 0.5 * float(m * (m * m * 60493u + 19990303u) + 1376312589u & 0x7fffffffu) / 1073741824.0;
}
float noise_(vec3 p) {
    p = p - trunc(p / 100000.0) * 100000.0 + mix(vec3(0), vec3(0.5), greaterThanEqual(abs(p), vec3(1000000.0)));
    vec3 c = floor(p), f = p - c, w = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    ivec3 i = ivec3(c);
    float r[8];
    for (int k = 0; k < 8; k++) {
        ivec3 o = ivec3(k & 1, k >> 1 & 1, k >> 2);
        uint h = hash_(uvec3(i + o)) & 15u;
        vec3 d = f - vec3(o);
        float a = h < 8u ? d.x : d.y, b = h < 4u ? d.y : h == 12u || h == 14u ? d.x : d.z;
        r[k] = ((h & 1u) != 0u ? -a : a) + ((h & 2u) != 0u ? -b : b);
    }
    vec4 x = mix(vec4(r[0], r[2], r[4], r[6]), vec4(r[1], r[3], r[5], r[7]), w.x);
    vec2 y = mix(x.xz, x.yw, w.y);
    return mix(y.x, y.y, w.z) * 0.982;
}
// `grain`: how many cells of the first layer what is seen at once is across, or 0: a layer that is too fine to be seen
// there isn't worked out, unless it is one of the high ones. `cloud` in net.rt.
float cloud_(vec3 p, float detail, float rough, float gaps, float grain) {
    float size = 1.0, much = 1.0, most = 0.0, sum = 0.0, rest = detail - floor(detail);
    uint many = uint(detail) + 1;
    float one = 0.0;
    for (uint i = 0; i < many + (rest > 0.0 ? 1u : 0u); i++) {
        if (i == many) one = 0.5 * sum / most + 0.5;
        // In one place, so that threads beside each other that take different amounts of a layer work it out together.
        const float k = grain * abs(size), part = max(k <= 2.0 / 3.0 ? 1.0 : k < 2.0 ? 1.0 / k - 0.5 : 0.0, unit_((much - 0.15) * 10.0));
        if (part > 0.0) sum += noise_(p * size) * part * much;
        most += much; much *= rough; size *= gaps;
    }
    float all = 0.5 * sum / most + 0.5;
    return rest > 0.0 ? mix(one, all, rest) : all;
}
// `shift` in net.rt, of 0 to 4.
const vec3 SHIFT[5] = vec3[5](vec3(186.03128051757812, 114.9559555053711, 154.44749450683594), vec3(199.83999633789062, 162.29258728027344, 154.04823303222656), vec3(111.63384246826172, 157.36940002441406, 199.08810424804688), vec3(165.44528198242188, 162.76821899414062, 193.4084014892578), vec3(155.58091735839844, 177.15463256835938, 138.14002990722656));
vec3 hsv_(vec3 c) {
    float high = max(c.x, max(c.y, c.z)), d = high - min(c.x, min(c.y, c.z));
    if (high == 0.0 || d == 0.0) return vec3(0, 0, high);
    float h = (c.x == high ? (c.y - c.z) / d : c.y == high ? 2.0 + (c.z - c.x) / d : 4.0 + (c.x - c.y) / d) / 6.0;
    return vec3(h < 0.0 ? h + 1.0 : h, d / high, high);
}
vec3 rgb_(vec3 c) { return c.z * (1.0 - c.y + c.y * clamp(abs(mod(c.x * 6.0 + vec3(0, 4, 2), 6.0) - 3.0) - 1.0, 0.0, 1.0)); }
float power_(float a, float b) { if (b == 0.0) return 1.0; if (a == 0.0) return b > 0.0 ? 0.0 : 0.0; float r = pow(abs(a), b); return a < 0.0 && mod(b, 2.0) == 1.0 ? -r : r; }
float snap_(float a, float b) { return b != 0.0 ? floor(a / b) * b : 0.0; }
float wrapped_(float a, float most, float least) { float r = most - least; return r != 0.0 ? a - r * floor((a - least) / r) : least; }
float softer_(float a, float b, float k) { if (k == 0.0) return min(a, b); float h = max(k - abs(a - b), 0.0) / k; return min(a, b) - h * h * h * k / 6.0; }
float sum_(uint way, float a, float b, float c) {
    float r = 0.0;
    switch (way) {
        case 0u: r = a + b; break; case 1u: r = a - b; break; case 2u: r = a * b; break; case 3u: r = b != 0.0 ? a / b : 0.0; break; case 4u: r = a * b + c; break;
        case 5u: r = a < 0.0 && b != floor(b) ? 0.0 : power_(a, b); break;
        case 6u: r = a > 0.0 && b > 0.0 && b != 1.0 ? log(a) / log(b) : 0.0; break;
        case 7u: r = sqrt(max(a, 0.0)); break; case 8u: r = abs(a); break; case 9u: r = min(a, b); break; case 10u: r = max(a, b); break; case 11u: r = a < b ? 1.0 : 0.0; break; case 12u: r = a > b ? 1.0 : 0.0; break;
        case 13u: r = floor(a + 0.5); break; case 14u: r = floor(a); break; case 15u: r = ceil(a); break; case 16u: r = a - floor(a); break; case 17u: r = b != 0.0 ? a - trunc(a / b) * b : 0.0; break;
        case 18u: r = sin(a); break; case 19u: r = cos(a); break; case 20u: r = tan(a); break; case 21u: r = atan(a); break;
        case 22u: r = asin(clamp(a, -1.0, 1.0)); break; case 23u: r = acos(clamp(a, -1.0, 1.0)); break; case 24u: r = a == 0.0 && b == 0.0 ? 0.0 : atan(a, b); break; case 25u: r = a > 0.0 ? 1.0 / sqrt(a) : 0.0; break; case 26u: r = sign(a); break; case 27u: r = exp(a); break;
        case 28u: r = a * 0.017453292; break; case 29u: r = a * 57.29578; break; case 30u: r = sinh(a); break; case 31u: r = cosh(a); break; case 32u: r = tanh(clamp(a, -20.0, 20.0)); break; case 33u: r = trunc(a); break; case 34u: r = snap_(a, b); break; case 35u: r = wrapped_(a, b, c); break;
        case 36u: r = abs(a - b) <= max(c, 1.1920929e-7) ? 1.0 : 0.0; break;
        case 37u: { float k = b != 0.0 ? (a - b) / (b * 2.0) : 0.0; r = b != 0.0 ? abs((k - floor(k)) * b * 2.0 - b) : 0.0; break; }
        case 38u: r = softer_(a, b, c); break; case 39u: r = -softer_(-a, -b, c); break;
        default: r = b != 0.0 ? a - floor(a / b) * b : 0.0;
    }
    return abs(r) <= 3.4e38 ? r : 0.0;
}
vec3 vectors_(uint way, vec3 a, vec3 b, vec3 c, float k) {
    const vec3 none = vec3(0); const bvec3 zero = equal(b, none);
    vec3 r = none;
    switch (way) {
        case 0u: r = a + b; break; case 1u: r = a - b; break; case 2u: r = a * b; break; case 3u: r = mix(a / b, none, zero); break; case 4u: r = cross(a, b); break;
        case 5u: { float l = dot(b, b); r = l != 0.0 ? b * (dot(a, b) / l) : none; break; }
        case 6u: { float l = length(b); vec3 n = l > 0.0 ? b / l : none; r = a - n * (2.0 * dot(a, n)); break; }
        case 7u: r = vec3(dot(a, b)); break; case 8u: r = vec3(length(a - b)); break; case 9u: r = vec3(length(a)); break; case 10u: r = a * k; break; case 11u: { float l = length(a); r = l > 0.0 ? a / l : none; break; }
        case 12u: r = mix(floor(a / b) * b, none, zero); break; case 13u: r = floor(a); break; case 14u: r = ceil(a); break; case 15u: r = mix(a - trunc(a / b) * b, none, zero); break; case 16u: r = a - floor(a); break; case 17u: r = abs(a); break; case 18u: r = min(a, b); break; case 19u: r = max(a, b); break;
        case 20u: r = vec3(wrapped_(a.x, b.x, c.x), wrapped_(a.y, b.y, c.y), wrapped_(a.z, b.z, c.z)); break; case 21u: r = sin(a); break; case 22u: r = cos(a); break; case 23u: r = tan(a); break; case 24u: r = a * b + c; break;
        case 25u: r = vec3(sum_(5u, a.x, b.x, 0.0), sum_(5u, a.y, b.y, 0.0), sum_(5u, a.z, b.z, 0.0)); break; case 26u: r = sign(a); break; default: r = floor(a + 0.5);
    }
    return mix(none, r, lessThanEqual(abs(r), vec3(3.4e38)));
}
vec3 blend_(uint way, float k, vec3 a, vec3 b) {
    float r = 1.0 - k;
    if (way >= 15u) {
        vec3 x = hsv_(a), y = hsv_(b), c;
        if (way == 18u) return rgb_(vec3(x.xy, r * x.z + k * y.z));
        if (way == 16u) return x.y != 0.0 ? rgb_(vec3(x.x, r * x.y + k * y.y, x.z)) : a;
        if (y.y == 0.0) return a;
        return mix(a, rgb_(way == 15u ? vec3(y.x, x.yz) : vec3(y.xy, x.z)), k);
    }
    switch (way) {
        case 0u: return a * r + b * k;
        case 1u: return min(a, b) * k + a * r;
        case 2u: return a * (r + k * b);
        case 3u: { vec3 t = r + k * b; return mix(clamp(1.0 - (1.0 - a) / t, 0.0, 1.0), vec3(0), lessThanEqual(t, vec3(0))); }
        case 4u: return max(a, b) * k + a * r;
        case 5u: return 1.0 - (r + k * (1.0 - b)) * (1.0 - a);
        case 6u: { vec3 t = 1.0 - k * b; return mix(mix(min(a / t, 1.0), vec3(1), lessThanEqual(t, vec3(0))), vec3(0), equal(a, vec3(0))); }
        case 7u: return a + k * b;
        case 8u: return mix(1.0 - (r + 2.0 * k * (1.0 - b)) * (1.0 - a), a * (r + 2.0 * k * b), lessThan(a, vec3(0.5)));
        case 9u: { vec3 s = 1.0 - (1.0 - b) * (1.0 - a); return r * a + k * ((1.0 - a) * b * a + a * s); }
        case 10u: return a + k * (2.0 * b - 1.0);
        case 11u: return mix(a, abs(a - b), k);
        case 12u: return max(mix(a, a + b - 2.0 * a * b, k), 0.0);
        case 13u: return a - k * b;
        default: return mix(r * a + k * a / b, a, equal(b, vec3(0)));
    }
}
vec3 turned_(vec3 v, vec3 r) {
    vec3 s = sin(r), c = cos(r);
    v.yz = vec2(v.y * c.x - v.z * s.x, v.y * s.x + v.z * c.x);
    v.zx = vec2(v.z * c.y - v.x * s.y, v.z * s.y + v.x * c.y);
    v.xy = vec2(v.x * c.z - v.y * s.z, v.x * s.z + v.y * c.z);
    return v;
}
void along_(vec3 n, out vec3 t, out vec3 b) { t = normalize(cross(abs(n.z) < 0.9 ? vec3(0, 0, 1) : vec3(1, 0, 0), n)); b = cross(n, t); }
// How a map goes on over a triangle: `e` and `g` are two of its edges in metres, and `a` and `b` how far those go in the map.
void lean_of(vec3 e, vec3 g, vec2 a, vec2 b, out vec3 u, out vec3 v) {
    vec3 n = cross(e, g); float far = dot(n, n);
    if (!(far > 0.0)) { u = vec3(0); v = vec3(0); return; }
    vec3 p = cross(g, n) / far, q = cross(n, e) / far;
    u = p * a.x + q * b.x; v = p * a.y + q * b.y;
}
vec2 lies_(uint wrap, vec3 p, vec3 n) {
    if (wrap == 0u) return p.xy;
    if (wrap == 1u) { vec3 a = abs(n); return a.x >= a.y && a.x >= a.z ? vec2(n.x < 0.0 ? 1.0 - p.y : p.y, p.z) : a.y >= a.z ? vec2(n.y > 0.0 ? 1.0 - p.x : p.x, p.z) : vec2(n.z > 0.0 ? 1.0 - p.y : p.y, p.x); }
    vec3 q = p * 2.0 - 1.0; float l = length(q);
    if (!(l > 0.0)) return vec2(0);
    return vec2(q.x == 0.0 && q.y == 0.0 ? 0.0 : (1.0 - atan(q.x, q.y) / 3.1415927) * 0.5, 1.0 - acos(clamp(q.z / l, -1.0, 1.0)) / 3.1415927);
}
// Between its pixels by hand: the GPU itself knows only 256 steps there, and a bump looks closer than that.
vec4 fine_(uint i, vec2 at, int level) {
    const ivec2 s = textureSize(pictures[nonuniformEXT(i)], level);
    const vec2 q = fract(at) * vec2(s) - 0.5, f = q - floor(q);
    const ivec2 a = (ivec2(floor(q)) + s) % s, b = (a + 1) % s;
    return mix(mix(texelFetch(pictures[nonuniformEXT(i)], a, level), texelFetch(pictures[nonuniformEXT(i)], ivec2(b.x, a.y), level), f.x), mix(texelFetch(pictures[nonuniformEXT(i)], ivec2(a.x, b.y), level), texelFetch(pictures[nonuniformEXT(i)], b, level), f.x), f.y);
}
vec4 net_picture(uint i, uint wrap, vec3 p, vec3 n, bool fine) {
    vec2 uv = lies_(wrap, p, n);
#ifdef NET_SMALL
    vec2 a, b;
    if (wrap == 1u) { vec3 dx = dFdx(p), dy = dFdy(p), m = abs(n); a = m.x >= m.y && m.x >= m.z ? dx.yz : m.y >= m.z ? dx.xz : dx.yx; b = m.x >= m.y && m.x >= m.z ? dy.yz : m.y >= m.z ? dy.xz : dy.yx; }
    else { a = dFdx(uv); b = dFdy(uv); }
    // Around a ball there is no step where it begins again.
    if (wrap == 2u) { a.x -= round(a.x); b.x -= round(b.x); }
    if (!(abs(uv.x) < 1e9 && abs(uv.y) < 1e9)) return vec4(0);
    if (fine) {
        const vec2 s = vec2(textureSize(pictures[nonuniformEXT(i)], 0));
        const float l = clamp(log2(max(max(length(a * s), length(b * s)), 1e-9)), 0.0, float(textureQueryLevels(pictures[nonuniformEXT(i)]) - 1)), k = floor(l);
        const vec4 c = fine_(i, vec2(uv.x, 1.0 - uv.y), int(k));
        return l > k ? mix(c, fine_(i, vec2(uv.x, 1.0 - uv.y), int(k) + 1), l - k) : c;
    }
    return textureGrad(pictures[nonuniformEXT(i)], vec2(uv.x, 1.0 - uv.y), vec2(a.x, -a.y), vec2(b.x, -b.y));
#else
    if (!(abs(uv.x) < 1e9 && abs(uv.y) < 1e9)) return vec4(0);
    if (fine) return fine_(i, vec2(uv.x, 1.0 - uv.y), 0);
    return textureLod(pictures[nonuniformEXT(i)], vec2(uv.x, 1.0 - uv.y), 0.0);
#endif
}
vec3 dark_(vec3 c) { return mix(1.055 * pow(max(c, vec3(1e-9)), vec3(1.0 / 2.4)) - 0.055, c * 12.92, lessThanEqual(c, vec3(0.0031308))); }
// `own`: in the object's space, before its scale; `normal` too, and `flat_`, which is that of the triangle
// itself, of any length. `size`: how many metres a step along each axis is. `u` and
// `v`: how the map goes on, for each metre.
// `wide` and `blur`: see `net_wide`.
Feel net_run(uint wear, vec3 own_, vec2 map, vec3 normal, vec3 flat_, vec3 size, vec3 u, vec3 v, float wide, float blur) {
    net_wide = wide; net_blur = blur;
    const vec3 part = uintBitsToFloat(uvec3(NET(wear), NET(wear + 1), NET(wear + 2)));
    const vec3 whole = own_ * part + uintBitsToFloat(uvec3(NET(wear + 3), NET(wear + 4), NET(wear + 5)));
    const uint tape = NET(wear + 7), first = tape + 6, last = first + NET(tape);
    net_looks = normal / max(size, vec3(1e-12)); net_looks /= max(length(net_looks), 1e-30);
    // What a bump looks at besides this place: a little further on, two ways.
    vec3 sides[4]; sides[0] = sides[3] = vec3(0); along_(net_looks, sides[1], sides[2]);
    const vec3 extent = uintBitsToFloat(uvec3(NET(wear + 8), NET(wear + 9), NET(wear + 10))) * size, out_ = abs(own_ * size);
    const float far = max(extent.x, max(extent.y, extent.z)), near = max(max(min(max(0.002, far / 32768.0), far / 8192.0), max(out_.x, max(out_.y, out_.z)) / 262144.0), 1e-12);
    net_numbers = NET(tape + 1);
    vec3 a[14];
    uint at = first;
    for (uint step_ = 0; step_ < STEPS && at + 1 < last; step_++) {
        const uint head = NET(at), to = min(NET(at + 1), HELD - 1), n = head >> 24, kind = head & 63u, way = head >> 8 & 255u, o = head >> 16 & 255u;
        const uint args = at + 2;
        const vec3 d = sides[head >> 6 & 3u] * near, o_ = mix(vec3(0), d / max(size, vec3(1e-12)), greaterThan(size, vec3(1e-12))), own = own_ + o_;
        net_whole = whole + o_ * part; net_map = map + vec2(dot(u, d), dot(v, d));
        for (uint i = 0; i < min(n, 14u); i++) a[i] = (kind == N_RAMP || kind == N_PICTURE) && i > 0 ? vec3(0) : net_read(NET(args + i));
        at = args + n;
        vec3 p = a[0], r = vec3(0);
        // Noise in steps is what takes long: it is asked for here, and worked out in one place.
        uint clouds = 0; vec3 cp = p; float detail = a[2].x, rough = a[3].x, gaps = 2.0, grain = 0.0;
        vec3 cloud = vec3(0);
        if (kind == N_NOISE) {
            cp = p * a[1].x; gaps = a[4].x; clouds = o == 0u ? 1u : 3u;
            // How fine it is here along the surface: `rate` of a Point in net.rt.
            // What bends the surface (4) leaves out only what scattered light doesn't show.
            const uint from_ = way & 3u; const float seen = (way & 4u) != 0u ? net_blur : net_wide;
            if (from_ != 0u && n > 8u && seen > 0.0) {
                // How far a metre along it, two ways, goes where the noise takes its place from, and from there in the noise.
                const vec3 per = mix(vec3(0), (from_ == 2u ? part : vec3(1)) / max(size, vec3(1e-12)), greaterThan(size, vec3(1e-12)));
                // Along the triangle itself: `rate` tells why.
                vec3 lies = flat_ / max(size, vec3(1e-12)), l1, l2; const float long_ = max(abs(lies.x), max(abs(lies.y), abs(lies.z)));
                along_(long_ > 0.0 ? normalize(lies / long_) : vec3(0, 0, 1), l1, l2);
                const vec3 q1 = from_ == 3u ? vec3(dot(u, l1), dot(v, l1), 0) : l1 * per;
                const vec3 q2 = from_ == 3u ? vec3(dot(u, l2), dot(v, l2), 0) : l2 * per;
                const vec3 e = a[6] * q1.x + a[7] * q1.y + a[8] * q1.z, f = a[6] * q2.x + a[7] * q2.y + a[8] * q2.z;
                // The longest that it gets, whichever way along the surface the metre goes.
                const float ee = dot(e, e), ff = dot(f, f), ef = dot(e, f), half_ = (ee - ff) * 0.5;
                grain = sqrt(max((ee + ff) * 0.5 + sqrt(half_ * half_ + ef * ef), 0.0)) * abs(a[1].x) * seen;
            }
            if (a[5].x != 0.0) { vec3 d; for (int i = 0; i < 3; i++) d[i] = noise_(cp + SHIFT[i]); cp += d * a[5].x; }
        } else if (kind == N_WAVE) {
            p = (p * a[1].x + 1e-6) * 0.999999;
            cp = p * a[4].x; detail = a[3].x; rough = a[5].x; clouds = a[2].x != 0.0 ? 1u : 0u;
        }
        for (uint i = 0; i < clouds; i++) cloud[i] = cloud_(i == 0u ? cp : cp + SHIFT[i + 2], clamp(detail, 0.0, 15.0), max(rough, 0.0), gaps, grain);
        switch (kind) {
            case N_VALUE: case N_COLOR: r = p; break;
            case N_PLACE: r = o == 0u ? net_whole : o == 1u ? own : o == 2u ? vec3(net_map, 0) : normal; break;
            case N_MAPPING: r = turned_(p * a[3], a[2]) + a[1]; break;
            case N_NOISE: r = o == 0u ? cloud.xxx : cloud; break;
            case N_VORONOI: {
                p *= a[1].x;
                vec3 c = floor(p), f = p - c, cell = c, other = c, near_ = vec3(0); float best = 1e30, next = 1e30, w = unit_(a[2].x);
                for (int k = 0; k < 27; k++) { vec3 q = vec3(k % 3, k / 3 % 3, k / 9) - 1.0, v = q + dots_(c + q) * w - f; float d = length(v); if (d < best) { next = best; other = cell; best = d; cell = c + q; near_ = v; } else if (d < next) { next = d; other = c + q; } }
                if (way == 1u) { best = next; cell = other; }
                if (way == 2u && o == 0u) {
                    best = 1e30;
                    for (int k = 0; k < 27; k++) { vec3 q = vec3(k % 3, k / 3 % 3, k / 9) - 1.0, v = q + dots_(c + q) * w - f, e = v - near_; if (dot(e, e) > 0.0001) best = min(best, dot((near_ + v) * 0.5, normalize(e))); }
                }
                r = o == 0u ? vec3(best) : dots_(cell);
                break;
            }
            case N_WAVE: {
                float v;
                switch (way & 7u) { case 0u: v = p.x * 20.0; break; case 1u: v = p.y * 20.0; break; case 2u: v = p.z * 20.0; break; case 3u: v = (p.x + p.y + p.z) * 10.0; break; case 4u: v = length(p.yz) * 20.0; break; case 5u: v = length(p.xz) * 20.0; break; case 6u: v = length(p.xy) * 20.0; break; default: v = length(p) * 20.0; }
                v += a[6].x;
                if (clouds > 0u) v += a[2].x * (cloud.x * 2.0 - 1.0);
                float t = v / 6.2831855;
                r = vec3(way < 8u ? 0.5 + 0.5 * sin(v - 1.5707964) : way < 16u ? t - floor(t) : abs(t - floor(t + 0.5)) * 2.0);
                break;
            }
            case N_CHECKER: {
                ivec3 c = ivec3(mod(abs(floor((p * a[3].x + 1e-6) * 0.999999)), 2.0));
                bool one = (c.x == c.y) == (c.z == 1);
                r = o == 1u ? vec3(one ? 1 : 0) : one ? a[1] : a[2];
                break;
            }
            case N_GRADIENT: {
                float k = max(0.999999 - length(p), 0.0), x = max(p.x, 0.0);
                r = vec3(unit_(way == 0u ? p.x : way == 1u ? x * x : way == 2u ? ease_(unit_(p.x)) : way == 3u ? (p.x + p.y) * 0.5 : way == 4u ? (p.x == 0.0 && p.y == 0.0 ? 0.0 : atan(p.y, p.x)) / 6.2831855 + 0.5 : way == 5u ? k * k : k));
                break;
            }
            case N_BRICK: {
                vec3 q = p * a[4].x;
                float wide = max(a[8].x, 0.0001), high = max(a[9].x, 0.0001), row = floor(q.y / high), every = floor(max(a[11].x, 0.0) + 0.5), squash = floor(max(a[13].x, 0.0) + 0.5), off = 0.0;
                if (every > 0.0 && squash > 0.0) { if (mod(row, squash) == 0.0) wide *= a[12].x; if (mod(row, every) == 0.0) off = wide * a[10].x; }
                float col = floor((q.x + off) / wide), x = q.x + off - wide * col, y = q.y - high * row;
                float tint = unit_(bricks_((int(row) << 16) + (int(col) & 0xffff)) + a[7].x), d = min(min(x, y), min(wide - x, high - y)), size = a[5].x, smooth_ = a[6].x, k = 1.0 - d / size;
                float m = d >= size ? 0.0 : smooth_ <= 0.0 ? 1.0 : k < smooth_ ? ease_(unit_(k / smooth_)) : 1.0;
                r = o == 1u ? vec3(m) : mix(mix(a[1], a[2], tint), a[3], m);
                break;
            }
            case N_MAGIC: {
                p = mod(p * a[1].x, 6.2831855);
                float x = sin((p.x + p.y + p.z) * 5.0), y = cos((-p.x + p.y - p.z) * 5.0), z = -cos((-p.x - p.y + p.z) * 5.0), d = a[2].x;
                int depth = int(clamp(a[3].x, 0.0, 10.0));
                if (depth > 0) { x *= d; y *= d; z *= d; }
                for (int k = 0; k < depth; k++) switch (k) {
                    case 0: y = -cos(x - y + z) * d; break; case 1: x = cos(x - y - z) * d; break; case 2: z = sin(-x - y - z) * d; break; case 3: x = -cos(-x + y - z) * d; break; case 4: y = -sin(-x + y + z) * d; break;
                    case 5: y = -cos(-x + y + z) * d; break; case 6: x = cos(x + y + z) * d; break; case 7: z = sin(x + y - z) * d; break; case 8: x = -cos(-x - y + z) * d; break; default: y = -sin(x - y + z) * d;
                }
                r = 0.5 - vec3(x, y, z) / (d != 0.0 ? d * 2.0 : 1.0);
                if (o == 1u) r = vec3((r.x + r.y + r.z) / 3.0);
                break;
            }
            case N_RAMP: {
                float k = unit_(a[0].x);
                const uint from = NET(args + 1) & 0xffffu, many = NET(args + 2);
                uint i = 0;
                while (i < many && net_number(from + 2 * i).x <= k) i++;
                if (i == 0u) { r = net_number(from + 1); break; }
                vec3 had = net_number(from + 2 * i - 1);
                if (i == many || way == 1u) { r = had; break; }
                float b = net_number(from + 2 * i - 2).x, e = net_number(from + 2 * i).x, t = e > b ? (k - b) / (e - b) : 0.0;
                r = mix(had, net_number(from + 2 * i + 1), way == 2u ? ease_(t) : t);
                break;
            }
            case N_MIX: r = blend_(way, unit_(a[0].x), a[1], a[2]); break;
            case N_MATH: r = vec3(sum_(way, a[0].x, a[1].x, a[2].x)); break;
            case N_RANGE: { float t = a[2].x != a[1].x ? (a[0].x - a[1].x) / (a[2].x - a[1].x) : 0.0; r = vec3(mix(a[3].x, a[4].x, way == 0u ? unit_(t) : way == 1u ? t : way == 2u ? ease_(unit_(t)) : even_(unit_(t)))); break; }
            case N_HUE: { vec3 c = hsv_(p); r = max(mix(p, rgb_(vec3(fract(c.x + a[1].x + 0.5), unit_(c.y * a[2].x), c.z * a[3].x)), a[4].x), 0.0); break; }
            case N_BRIGHT: r = max(p * (1.0 + a[2].x) + a[1].x - a[2].x * 0.5, 0.0); break;
            case N_INVERT: r = mix(p, 1.0 - p, a[1].x); break;
            case N_GAMMA: r = mix(p, pow(max(p, vec3(1e-30)), a[1].xxx), greaterThan(p, vec3(0))); break;
            case N_SPLIT: if (way == 1u) p = hsv_(p); r = vec3(p[min(o, 2u)]); break;
            case N_JOIN: r = vec3(a[0].x, a[1].x, a[2].x); if (way == 1u) r = rgb_(r); break;
            case N_VECTORS: r = vectors_(way, a[0], a[1], a[2], a[3].x); break;
            case N_PICTURE: {
                const uint i = NET(args + 1);
                if (i == 0u) break;
                vec4 c = net_picture(i - 1u, way >> 1, p, normal, (head >> 6 & 3u) != 0u);
                r = o == 1u ? c.aaa : (way & 1u) != 0u ? dark_(c.rgb) : c.rgb;
                break;
            }
            case N_BUMP: {
                const vec3 n0 = a[3], up = sides[1] * ((a[4].x - a[2].x) / near) + sides[2] * ((a[5].x - a[2].x) / near), bent = n0 - up * (way == 1u ? -a[1].x : a[1].x);
                const float k = max(a[0].x, 0.0), l = length(bent);
                r = l > 0.0 ? bent / l * k + n0 * (1.0 - k) : n0;
                const float m = length(r);
                r = m > 0.0 && !isinf(m) ? r / m : n0;
                break;
            }
            case N_RELIEF: {
                const vec3 n0 = net_looks;
                const float side = dot(cross(u, v), n0) < 0.0 ? -1.0 : 1.0, k = max(a[0].x, 0.0);
                vec3 t = cross(v, n0) * side; const float l = length(t);
                r = n0;
                if (a[1] == vec3(0)) break; // no picture there
                if (!(l > 0.0) || isinf(l)) break;
                t /= l;
                const vec3 c = a[1] * 2.0 - 1.0, w = t * (c.x * k) + cross(n0, t) * (side * c.y * k) + n0 * mix(1.0, c.z, min(k, 1.0));
                const float m = length(w);
                if (m > 0.0 && !isinf(m)) r = w / m;
                break;
            }
        }
        net_held[to] = r;
    }
    // Not `clamp`: what isn't a number is 0.
    vec3 c = net_read(NET(tape + 2)); float m = net_read(NET(tape + 3)).x, r = net_read(NET(tape + 4)).x;
    const uint bend = NET(tape + 5);
    vec3 look = net_looks; bool bent = false;
    if ((bend & 1u << 20) == 0u) { look = net_read(bend); const float l = length(look); bent = l > 1e-12 && !isinf(l); if (bent) look /= l; }
    return Feel(mix(vec3(0), min(c, 1.0), greaterThan(c, vec3(0))), m > 0.0 ? min(m, 1.0) : 0.0, r > 0.0 ? min(r, 1.0) : 0.0, bent, look);
}
