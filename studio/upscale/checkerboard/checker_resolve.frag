#version 450
// Checkerboard / alternating-column reconstruction, one full-screen fragment pass.
// resolve_ref.h is the CPU copy of this shader: change both together.
//
// Three inputs (W x H output; "packed" = W/2 x H, full-res pixel (x, y) is packed
// texel (x >> 1, y) when it was shaded this frame):
//   cur:        packed, rgb + linear view depth in alpha
//   cur_motion: packed, 1080p pixels, previous position = current + motion
//   prev:       W x H, last frame's output (rgb + depth), the history
// The output is rgb + depth in the same layout as prev, so it becomes the next
// frame's history with no copy. Read cur and cur_motion with texelFetch; prev is
// bound with a linear clamp-to-edge sampler for the moving-history filter.

layout(set = 0, binding = 0) uniform sampler2D cur;
layout(set = 0, binding = 1) uniform sampler2D cur_motion;
layout(set = 0, binding = 2) uniform sampler2D prev;

layout(push_constant) uniform Params {
	ivec2 size;      // output W, H
	int frame;       // parity picks this frame's half
	int pattern;     // 0 checkerboard, 1 alternating columns
	int history;     // 0 on the first frame or a camera cut
	int hist_filter; // moving history: 0 bilinear (1 read), 1 Catmull-Rom (9 reads)
	float depth_tol; // relative depth difference that counts as disocclusion (0.05)
	float still;     // motion below this many pixels is not moving (0.01)
	float clamp_pad; // widen the neighbourhood colour box by this fraction (0.5)
} pc;

layout(location = 0) out vec4 out_color;

bool shaded(ivec2 p, int f) {
	return pc.pattern == 0 ? ((p.x + p.y + f) & 1) == 0 : ((p.x + f) & 1) == 0;
}

// Mirror about the edge pixel: keeps parity, so a shaded neighbour stays shaded.
int fold(int v, int n) { return v < 0 ? -v : (v >= n ? 2 * n - 2 - v : v); }
ivec2 packed_at(ivec2 p) { return ivec2(fold(p.x, pc.size.x) >> 1, fold(p.y, pc.size.y)); }
float luma(vec3 c) { return dot(c, vec3(0.25, 0.5, 0.25)); }

vec3 bilinear_prev(vec2 q) { return textureLod(prev, q / vec2(pc.size), 0.0).rgb; }

// Catmull-Rom in 9 bilinear taps.
vec3 catmull_prev(vec2 q) {
	vec2 p = q - 0.5;
	vec2 c = floor(p);
	vec2 f = p - c;
	vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
	vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
	vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
	vec2 w3 = f * f * (-0.5 + 0.5 * f);
	vec2 w12 = w1 + w2;
	vec2 o0 = c - 0.5, o12 = c + w2 / w12 + 0.5, o3 = c + 2.5;
	vec3 sum = vec3(0.0);
	float total = 0.0;
	for (int j = 0; j < 3; j++) {
		float wy = j == 0 ? w0.y : (j == 1 ? w12.y : w3.y);
		float oy = j == 0 ? o0.y : (j == 1 ? o12.y : o3.y);
		for (int i = 0; i < 3; i++) {
			float w = (i == 0 ? w0.x : (i == 1 ? w12.x : w3.x)) * wy;
			sum += bilinear_prev(vec2(i == 0 ? o0.x : (i == 1 ? o12.x : o3.x), oy)) * w;
			total += w;
		}
	}
	return sum / total;
}

void main() {
	ivec2 p = ivec2(gl_FragCoord.xy);
	int f = pc.frame & 1;
	if (shaded(p, f)) {
		out_color = texelFetch(cur, packed_at(p), 0);
		return;
	}

	// Shaded neighbours, paired opposite each other. Checkerboard: left, right, up,
	// down. Columns: left, right and the four diagonals.
	ivec2 n[6];
	int count;
	if (pc.pattern == 0) {
		n[0] = p + ivec2(-1, 0); n[1] = p + ivec2(1, 0); n[2] = p + ivec2(0, -1); n[3] = p + ivec2(0, 1);
		count = 4;
	} else {
		n[0] = p + ivec2(-1, 0); n[1] = p + ivec2(1, 0); n[2] = p + ivec2(-1, -1);
		n[3] = p + ivec2(1, 1); n[4] = p + ivec2(1, -1); n[5] = p + ivec2(-1, 1);
		count = 6;
	}
	vec3 c[6];
	float z[6];
	vec3 lo = vec3(1e9), hi = vec3(-1e9);
	int near = 0, far = 0;
	for (int i = 0; i < count; i++) {
		vec4 t = texelFetch(cur, packed_at(n[i]), 0);
		c[i] = t.rgb;
		z[i] = t.a;
		lo = min(lo, c[i]);
		hi = max(hi, c[i]);
		if (z[i] < z[near]) near = i;
		if (z[i] > z[far]) far = i;
	}
	// Edge-directed spatial estimate: pairs that agree (along an edge) weigh most.
	vec3 est = vec3(0.0);
	float wsum = 0.0;
	for (int i = 0; i < count; i += 2) {
		float w = 1.0 / (0.004 + abs(luma(c[i]) - luma(c[i + 1])));
		est += (c[i] + c[i + 1]) * (0.5 * w);
		wsum += w;
	}
	est /= wsum;
	float depth = z[near];
	if (pc.history == 0) {
		out_color = vec4(est, depth);
		return;
	}

	// Follow the nearest surface's motion, then the farthest's; keep the first whose
	// landing point in the previous frame has that surface's depth.
	vec2 m = vec2(0.0), q = vec2(0.0);
	bool found = false;
	for (int pass = 0; pass < 2 && !found; pass++) {
		int i = pass == 0 ? near : far;
		if (pass == 1 && (far == near || z[far] - z[near] <= pc.depth_tol * z[near])) break;
		m = texelFetch(cur_motion, packed_at(n[i]), 0).rg;
		q = vec2(p) + 0.5 + m;
		if (q.x < 0.0 || q.y < 0.0 || q.x >= float(pc.size.x) || q.y >= float(pc.size.y)) continue;
		float pd = texelFetch(prev, ivec2(floor(q)), 0).a;
		found = abs(pd - z[i]) <= pc.depth_tol * z[i];
		if (found) depth = z[i];
	}
	if (!found) {
		out_color = vec4(est, depth);
		return;
	}
	if (dot(m, m) < pc.still * pc.still) {
		out_color = vec4(texelFetch(prev, p, 0).rgb, depth); // static: exact
		return;
	}
	vec3 hist = pc.hist_filter == 1 ? catmull_prev(q) : bilinear_prev(q);
	vec3 pad = (hi - lo) * pc.clamp_pad;
	out_color = vec4(clamp(hist, lo - pad, hi + pad), depth);
}
