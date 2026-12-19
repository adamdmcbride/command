#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) out vec4 color;
// Stand-in for the 3D world: a panning terrain from value-noise octaves (cost set by
// pc.load), lit, with unit-like dots and a fine grid so scaling blur is visible.
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float noise(vec2 p) {
	vec2 i = floor(p), f = fract(p); vec2 u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
float height(vec2 p) { float h = 0.0, a = 0.5; for (int o = 0; o < pc.load; o++) { h += a * noise(p); p = p * 2.03 + 17.0; a *= 0.5; } return h; }
void main() {
	vec2 uv = gl_FragCoord.xy / pc.size;            // same world framing at any size
	vec2 p = uv * vec2(16.0 * pc.size.x / pc.size.y, 16.0) * 0.5 + vec2(pc.time * 0.6, pc.time * 0.15);
	float e = 0.02, h = height(p), hx = height(p + vec2(e, 0)), hy = height(p + vec2(0, e));
	vec3 n = normalize(vec3((h - hx) / e, (h - hy) / e, 2.0));
	float light = clamp(dot(n, normalize(vec3(0.5, 0.4, 0.8))), 0.0, 1.0);
	vec3 base = mix(vec3(0.16, 0.30, 0.12), vec3(0.45, 0.40, 0.28), smoothstep(0.35, 0.65, h));
	base = mix(vec3(0.08, 0.18, 0.35), base, smoothstep(0.28, 0.31, h));
	vec2 cell = fract(p * 2.0); float grid = step(0.97, max(cell.x, cell.y));
	vec2 unit = fract(p * 0.5 + vec2(pc.time * 0.2, 0.0)) - 0.5; float dot_ = 1.0 - smoothstep(0.03, 0.04, length(unit));
	vec3 c = base * (0.35 + 0.75 * light) + grid * 0.06 + dot_ * vec3(0.8, 0.1, 0.1);
	color = vec4(c, 1.0);
}
