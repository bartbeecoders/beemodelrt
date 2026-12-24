// A direction from 32 bits: `folded` in mesh.rt.
vec3 unfolded(uint b) { vec2 q = vec2(ivec2(b << 16, b) >> 16) / 32767.0; vec3 n = vec3(q, 1.0 - abs(q.x) - abs(q.y)); if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * mix(vec2(1), vec2(-1), lessThan(n.xy, vec2(0))); return normalize(n); }
