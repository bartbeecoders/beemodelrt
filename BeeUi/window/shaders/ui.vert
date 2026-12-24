#version 460
layout(location=0) in vec4 rect; layout(location=1) in vec4 uv; layout(location=2) in vec4 color;
layout(location=3) in vec4 clip; layout(location=4) in vec4 shape; // radius, mode (0 box, 1 glyph, 2 line, 3 image, 4 tones, 5 hues, 6 from one colour to another, 7 triangle: its third corner is in x and z), border or which image, softness
layout(push_constant) uniform P { vec2 size; } p;
layout(location=0) out vec2 o_uv; layout(location=1) out vec2 o_local; layout(location=2) flat out vec4 o_color;
layout(location=3) flat out vec4 o_clip; layout(location=4) flat out vec4 o_shape; layout(location=5) flat out vec2 o_half; layout(location=6) flat out vec4 o_ends;
void main() {
    vec2 c = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    float grow = shape.y == 1.0 || shape.y >= 3.0 && shape.y < 7.0 ? 0.0 : 1.0 + shape.w;
    vec2 at = mix(rect.xy - grow, rect.xy + rect.zw + grow, c);
    o_half = rect.zw * 0.5; o_local = at - rect.xy - o_half;
    o_uv = shape.y == 2.0 || shape.y == 7.0 ? at : mix(uv.xy, uv.zw, c); o_ends = uv; o_color = color; o_clip = clip; o_shape = shape;
    gl_Position = vec4(at / p.size * 2.0 - 1.0, 0, 1);
}
