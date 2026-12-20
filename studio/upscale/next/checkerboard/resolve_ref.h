// CPU reference of checker_resolve.frag. Same steps, same constants, same order,
// so the Vulkan run can compare its output to this one pixel by pixel.
//
// Three inputs, the fewest reads a hole needs (W x H output; packed = W/2 x H):
//   cur (packed, rgb + linear depth in alpha): this frame's shaded half. Full-res pixel
//     (x, y) is packed texel (x >> 1, y) when it was shaded this frame.
//   cur_motion (packed): 1080p pixels, previous position = current + motion.
//   prev (W x H, rgb + depth in alpha): last frame's output, which is the history.
// The output carries depth in alpha too (a hole gets the depth of the surface it
// followed), so no separate depth history is kept.
// Pattern 0 = checkerboard: (x + y + frame) even is shaded.
// Pattern 1 = alternating columns: (x + frame) even is shaded.
#pragma once
#include "scene.h"

namespace cb {

struct Vec2 {
	float x = 0, y = 0;
};

struct Settings {
	int pattern = 0;        // 0 checkerboard, 1 columns
	bool history = true;    // false on the first frame or a camera cut
	int hist_filter = 1;    // moving history: 0 bilinear (1 read), 1 Catmull-Rom (9 reads)
	float depth_tol = 0.05f; // relative linear-depth difference that counts as disocclusion
	float still = 0.01f;    // motion below this many pixels counts as not moving
	float clamp_pad = 0.5f; // widen the neighbourhood colour box by this fraction of its size
	// Experiments only (cb_test --sweep); the shader has neither.
	float moving_mix = 0;   // moving pixels: weight of the spatial estimate
	bool clamp_moving = true;
};

struct Frame {
	int w = 0, h = 0, frame = 0;
	std::vector<Vec3> cur_color;   // w/2 * h
	std::vector<float> cur_depth;  // w/2 * h (alpha of cur)
	std::vector<Vec2> cur_motion;  // w/2 * h
	std::vector<Vec3> prev_color;  // w * h
	std::vector<float> prev_depth; // w * h (alpha of prev)
};

struct Output {
	std::vector<Vec3> color;
	std::vector<float> depth;
};

inline bool shaded(int x, int y, int f, int pattern) {
	return pattern == 0 ? ((x + y + f) & 1) == 0 : ((x + f) & 1) == 0;
}
// Mirror about the edge pixel: keeps parity, so a shaded neighbour stays shaded.
inline int fold(int v, int n) { return v < 0 ? -v : (v >= n ? 2 * n - 2 - v : v); }
inline float luma(Vec3 c) { return 0.25f * c.r + 0.5f * c.g + 0.25f * c.b; }
inline Vec3 min3(Vec3 a, Vec3 b) { return {std::min(a.r, b.r), std::min(a.g, b.g), std::min(a.b, b.b)}; }
inline Vec3 max3(Vec3 a, Vec3 b) { return {std::max(a.r, b.r), std::max(a.g, b.g), std::max(a.b, b.b)}; }
inline Vec3 clamp3(Vec3 v, Vec3 lo, Vec3 hi) { return min3(max3(v, lo), hi); }

inline size_t prev_at(const Frame &in, int x, int y) {
	return size_t(std::clamp(y, 0, in.h - 1)) * in.w + std::clamp(x, 0, in.w - 1);
}

// Same as textureLod(prev, q / size, 0) with a linear, clamp-to-edge sampler.
inline Vec3 bilinear_prev(const Frame &in, float qx, float qy) {
	const float tx = qx - 0.5f, ty = qy - 0.5f;
	const float fx = std::floor(tx), fy = std::floor(ty);
	const int x0 = int(fx), y0 = int(fy);
	const float ax = tx - fx, ay = ty - fy;
	const Vec3 a = in.prev_color[prev_at(in, x0, y0)], b = in.prev_color[prev_at(in, x0 + 1, y0)];
	const Vec3 c = in.prev_color[prev_at(in, x0, y0 + 1)], d = in.prev_color[prev_at(in, x0 + 1, y0 + 1)];
	return lerp3(lerp3(a, b, ax), lerp3(c, d, ax), ay);
}

// Catmull-Rom in 9 bilinear taps (the usual TAA form): the 16-tap weights, given
// an exact bilinear sampler.
inline Vec3 catmull_prev(const Frame &in, float qx, float qy) {
	const float px = qx - 0.5f, py = qy - 0.5f;
	const float cx = std::floor(px), cy = std::floor(py);
	const float fx = px - cx, fy = py - cy;
	auto weights = [](float f, float w[4]) {
		w[0] = f * (-0.5f + f * (1.0f - 0.5f * f));
		w[1] = 1.0f + f * f * (-2.5f + 1.5f * f);
		w[2] = f * (0.5f + f * (2.0f - 1.5f * f));
		w[3] = f * f * (-0.5f + 0.5f * f);
	};
	float wx[4], wy[4];
	weights(fx, wx);
	weights(fy, wy);
	const float wx12 = wx[1] + wx[2], wy12 = wy[1] + wy[2];
	const float ox[3] = {cx - 1 + 0.5f, cx + wx[2] / wx12 + 0.5f, cx + 2 + 0.5f};
	const float oy[3] = {cy - 1 + 0.5f, cy + wy[2] / wy12 + 0.5f, cy + 2 + 0.5f};
	const float sx[3] = {wx[0], wx12, wx[3]}, sy[3] = {wy[0], wy12, wy[3]};
	Vec3 sum;
	float total = 0;
	for (int j = 0; j < 3; j++)
		for (int i = 0; i < 3; i++) {
			const float w = sx[i] * sy[j];
			sum = sum + bilinear_prev(in, ox[i], oy[j]) * w;
			total += w;
		}
	return sum * (1.0f / total);
}

inline Vec3 resolve_pixel(const Frame &in, const Settings &s, int x, int y, float &depth) {
	const int W = in.w, H = in.h, HW = in.w / 2, f = in.frame & 1;
	auto at = [&](int px, int py) { return size_t(fold(py, H)) * HW + (fold(px, W) >> 1); };
	if (shaded(x, y, f, s.pattern)) {
		depth = in.cur_depth[at(x, y)];
		return in.cur_color[at(x, y)];
	}

	// Shaded neighbours this frame, paired opposite each other. Checkerboard: left,
	// right, up, down. Columns: left, right and the four diagonals.
	int nx[6], ny[6], count;
	if (s.pattern == 0) {
		const int ox[4] = {-1, 1, 0, 0}, oy[4] = {0, 0, -1, 1};
		for (int i = 0; i < 4; i++) nx[i] = x + ox[i], ny[i] = y + oy[i];
		count = 4;
	} else {
		const int ox[6] = {-1, 1, -1, 1, 1, -1}, oy[6] = {0, 0, -1, 1, -1, 1};
		for (int i = 0; i < 6; i++) nx[i] = x + ox[i], ny[i] = y + oy[i];
		count = 6;
	}
	Vec3 c[6];
	float z[6];
	Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
	int near = 0, far = 0;
	for (int i = 0; i < count; i++) {
		const size_t k = at(nx[i], ny[i]);
		c[i] = in.cur_color[k];
		z[i] = in.cur_depth[k];
		lo = min3(lo, c[i]);
		hi = max3(hi, c[i]);
		if (z[i] < z[near]) near = i;
		if (z[i] > z[far]) far = i;
	}
	// Edge-directed spatial estimate: average each opposite pair, weight pairs that
	// agree (along an edge) far more than pairs that cross it.
	Vec3 est;
	float wsum = 0;
	for (int i = 0; i < count; i += 2) {
		const float w = 1.0f / (0.004f + std::fabs(luma(c[i]) - luma(c[i + 1])));
		est = est + (c[i] + c[i + 1]) * (0.5f * w);
		wsum += w;
	}
	est = est * (1.0f / wsum);
	depth = z[near];
	if (!s.history) return est;

	// The hole belongs to the nearest or the farthest surface around it. Follow the
	// nearest one's motion first (as TAA does), then the farthest; keep the first whose
	// landing point in the previous frame has that surface's depth (else: disoccluded).
	Vec2 m;
	float qx = 0, qy = 0;
	bool found = false;
	for (int pass = 0; pass < 2 && !found; pass++) {
		const int n = pass == 0 ? near : far;
		if (pass == 1 && (far == near || z[far] - z[near] <= s.depth_tol * z[near])) break;
		m = in.cur_motion[at(nx[n], ny[n])];
		qx = x + 0.5f + m.x, qy = y + 0.5f + m.y;
		if (qx < 0 || qy < 0 || qx >= W || qy >= H) continue;
		const float pd = in.prev_depth[prev_at(in, int(std::floor(qx)), int(std::floor(qy)))];
		found = std::fabs(pd - z[n]) <= s.depth_tol * z[n];
		if (found) depth = z[n];
	}
	if (!found) return est;

	if (m.x * m.x + m.y * m.y < s.still * s.still) return in.prev_color[prev_at(in, x, y)]; // static: exact
	Vec3 hist = s.hist_filter == 1 ? catmull_prev(in, qx, qy) : bilinear_prev(in, qx, qy);
	if (s.clamp_moving) {
		const Vec3 pad = (hi - lo) * s.clamp_pad;
		hist = clamp3(hist, lo - pad, hi + pad);
	}
	return s.moving_mix > 0 ? lerp3(hist, est, s.moving_mix) : hist;
}

inline Output resolve(const Frame &in, const Settings &s) {
	Output out;
	out.color.resize(size_t(in.w) * in.h);
	out.depth.resize(size_t(in.w) * in.h);
	Scene::parallel_rows(in.h, [&](int y) {
		for (int x = 0; x < in.w; x++) {
			const size_t i = size_t(y) * in.w + x;
			out.color[i] = resolve_pixel(in, s, x, y, out.depth[i]);
		}
	});
	return out;
}

// This frame's packed inputs from a full-resolution render: shading only the
// pattern's pixels at their exact centres gives the same values as picking them out.
inline void pack(const std::vector<Shot> &full, int w, int h, int frame, int pattern, Frame &out) {
	const int hw = w / 2;
	out.w = w, out.h = h, out.frame = frame;
	out.cur_color.assign(size_t(hw) * h, {});
	out.cur_depth.assign(size_t(hw) * h, 0);
	out.cur_motion.assign(size_t(hw) * h, {});
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			if (shaded(x, y, frame & 1, pattern)) {
				const Shot &s = full[size_t(y) * w + x];
				const size_t k = size_t(y) * hw + (x >> 1);
				out.cur_color[k] = s.color;
				out.cur_depth[k] = s.depth;
				out.cur_motion[k] = {s.mx, s.my};
			}
}

} // namespace cb
