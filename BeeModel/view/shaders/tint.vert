#version 460
#extension GL_GOOGLE_include_directive : require
#include "edit.glsl"
layout(location=0) out vec4 o_color;
void main() { o_color = vec4(1.0, 0.6, 0.15, push.alpha); gl_Position = nearer(clip(words[push.at + gl_VertexIndex]), 0.0005); }
