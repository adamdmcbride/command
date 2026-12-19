#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) flat out int rect;
layout(location = 1) out vec2 local;
// Command-like HUD layout in output fractions: resource bar, minimap, build menu,
// selection panel, a moving minimap blip and a small tooltip.
const vec4 R[6] = vec4[](vec4(0.0, 0.0, 1.0, 0.035), vec4(0.0, 0.74, 0.20, 1.0), vec4(0.82, 0.45, 1.0, 1.0),
	vec4(0.25, 0.86, 0.75, 1.0), vec4(0.0, 0.0, 0.006, 0.0106), vec4(0.40, 0.40, 0.58, 0.47));
void main() {
	int r = gl_VertexIndex / 6, k = gl_VertexIndex % 6;
	vec2 c = vec2[](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(1, 0), vec2(1, 1), vec2(0, 1))[k];
	vec4 b = R[r];
	if (r == 4) { vec2 o = vec2(0.02 + 0.16 * (0.5 + 0.5 * sin(pc.time)), 0.76 + 0.2 * (0.5 + 0.5 * cos(pc.time * 0.7))); b = vec4(o, o + b.zw); }
	vec2 p = mix(b.xy, b.zw, c);
	rect = r; local = c;
	gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
