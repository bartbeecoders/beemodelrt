#version 460
layout(location=0) in vec3 n; layout(location=1) flat in vec3 color; layout(location=2) flat in uint mirror;
layout(location=0) out vec4 o;
void main() {
    vec3 m = normalize(n);
    if (gl_FrontFacing == (mirror == 1u)) m = -m; // the inside of an open mesh
    float key = max(dot(m, normalize(vec3(-0.4, -0.55, 0.75))), 0.0);
    float fill = max(dot(m, normalize(vec3(0.7, 0.3, 0.2))), 0.0);
    float sky = 0.5 + 0.5 * m.z;
    o = vec4(color * (0.22 + 0.62 * key + 0.16 * fill + 0.16 * sky), 1);
}
