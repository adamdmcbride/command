#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) flat in int rect;
layout(location = 1) in vec2 local;
layout(location = 0) out vec4 color; // premultiplied
float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
void main() {
	ivec2 px = ivec2(gl_FragCoord.xy);
	vec3 c = vec3(0.05, 0.07, 0.09); float a = 0.86;
	// One-pixel frame and pixel "text": 5x7 glyph cells with one-pixel strokes. Sharp only at 1:1.
	vec2 fw = fwidth(local);
	bool edge = any(lessThan(local, fw)) || any(greaterThan(local, 1.0 - fw));
	ivec2 cell = px / ivec2(6, 9), in_cell = px % ivec2(6, 9);
	bool row = (cell.y % 3) == 1;
	bool glyph = row && in_cell.x < 5 && in_cell.y < 7 && hash(vec2(cell) + vec2(in_cell)) > 0.55 && hash(vec2(cell)) > 0.2;
	if (rect == 1) { vec2 g = fract(local * 24.0); c = mix(vec3(0.10, 0.20, 0.10), vec3(0.3, 0.5, 0.3), step(0.92, max(g.x, g.y))); a = 0.95; }
	if (rect == 4) { c = vec3(1.0, 0.85, 0.1); a = 1.0; }
	if (glyph && rect != 1 && rect != 4) c = vec3(0.92, 0.95, 0.98);
	if ((px.x + px.y) % 2 == 0 && rect == 5 && local.y > 0.8) c = vec3(1.0); // one-pixel checker: the sharpest test
	if (edge) c = vec3(0.6, 0.7, 0.8);
	color = vec4(c * a, a);
}
