// Synthetic RTS-like scene for the checkerboard prototype. Deterministic, no files.
// A tilted ground with texture detail near the 1080p limit (noise down to a 3 px
// period, 1 px roads, small rocks) and units with hard, aliased edges that move.
// Textures are box-filtered over the pixel footprint (like mip-mapping); unit edges
// are point-sampled at the pixel centre (like rasterisation without MSAA).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <thread>
#include <vector>

namespace cb {

struct Vec3 {
	float r = 0, g = 0, b = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.r - b.r, a.g - b.g, a.b - b.b}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.r * s, a.g * s, a.b * s}; }
inline Vec3 lerp3(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }

inline uint32_t hash2(int32_t x, int32_t y, uint32_t seed) {
	uint32_t h = uint32_t(x) * 0x8da6b343u ^ uint32_t(y) * 0xd8163841u ^ seed * 0xcb1ab31fu;
	h ^= h >> 13;
	h *= 0x5bd1e995u;
	h ^= h >> 15;
	return h;
}
inline float hashf(int32_t x, int32_t y, uint32_t seed) { return float(hash2(x, y, seed) & 0xffffff) / float(0x1000000); }

inline float value_noise(float x, float y, uint32_t seed) {
	const float fx = std::floor(x), fy = std::floor(y);
	const int32_t ix = int32_t(fx), iy = int32_t(fy);
	float tx = x - fx, ty = y - fy;
	tx = tx * tx * (3 - 2 * tx);
	ty = ty * ty * (3 - 2 * ty);
	const float a = hashf(ix, iy, seed), b = hashf(ix + 1, iy, seed);
	const float c = hashf(ix, iy + 1, seed), d = hashf(ix + 1, iy + 1, seed);
	return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

// Ground albedo at a world point (world units = 1080p pixels).
inline Vec3 ground(float wx, float wy) {
	const float n = 0.5f * value_noise(wx / 40, wy / 40, 1) + 0.3f * value_noise(wx / 9, wy / 9, 2) +
			0.2f * value_noise(wx / 3, wy / 3, 3);
	Vec3 c = lerp3(Vec3{0.20f, 0.36f, 0.12f}, Vec3{0.48f, 0.40f, 0.26f}, n);
	// 1.2 px wide roads every 64 units, diagonal tracks every 90.
	const float rx = std::fabs(wx - 64 * std::round(wx / 64)), ry = std::fabs(wy - 64 * std::round(wy / 64));
	if (std::min(rx, ry) < 0.6f) c = Vec3{0.12f, 0.11f, 0.10f};
	const float d = (wx + wy) * 0.70710678f;
	if (std::fabs(d - 90 * std::round(d / 90)) < 0.5f) c = Vec3{0.70f, 0.66f, 0.55f};
	// Small bright rocks, one chance per 8x8 cell.
	const int32_t cx = int32_t(std::floor(wx / 8)), cy = int32_t(std::floor(wy / 8));
	if (hashf(cx, cy, 7) < 0.35f) {
		const float ox = cx * 8 + 1.5f + 5 * hashf(cx, cy, 8), oy = cy * 8 + 1.5f + 5 * hashf(cx, cy, 9);
		if ((wx - ox) * (wx - ox) + (wy - oy) * (wy - oy) < 1.6f * 1.6f) c = Vec3{0.85f, 0.84f, 0.80f};
	}
	return c;
}

struct Unit {
	float x, y, vx, vy, radius;
	bool square;
	Vec3 team;
};

struct Shot {
	Vec3 color;
	float depth; // linear view depth, larger is farther
	float mx, my; // motion in 1080p pixels: previous position = current + motion
};

struct Scene {
	int width = 1920, height = 1080;
	float pan_x = 0, pan_y = 0; // camera motion per frame, 1080p pixels
	bool units_move = true;
	std::vector<Unit> units;

	explicit Scene(uint32_t seed = 11) {
		for (int i = 0; i < 48; i++) {
			Unit u;
			u.x = 60 + 1800 * hashf(i, 0, seed);
			u.y = 60 + 960 * hashf(i, 1, seed);
			const float speed = hashf(i, 2, seed) < 0.3f ? 0.0f : 0.4f + 2.2f * hashf(i, 3, seed);
			const float a = 6.2831853f * hashf(i, 4, seed);
			u.vx = speed * std::cos(a);
			u.vy = speed * std::sin(a);
			u.radius = 5 + 10 * hashf(i, 5, seed);
			u.square = hashf(i, 6, seed) < 0.5f;
			u.team = (i & 1) ? Vec3{0.15f, 0.35f, 0.95f} : Vec3{0.95f, 0.20f, 0.12f};
			units.push_back(u);
		}
	}

	float cam_x(int frame) const { return pan_x * frame; }
	float cam_y(int frame) const { return pan_y * frame; }
	float ground_depth(float sy) const { return 800 + 400 * (1 - sy / height); }

	// Unit body: team colour, 2 px light rim, a dark 3 px stripe pattern.
	static Vec3 unit_color(const Unit &u, float lx, float ly) {
		const float r = u.square ? std::max(std::fabs(lx), std::fabs(ly)) : std::sqrt(lx * lx + ly * ly);
		if (r > u.radius - 2) return Vec3{0.95f, 0.95f, 0.90f};
		const float s = lx - 3 * std::floor(lx / 3);
		return s < 1.2f ? u.team * 0.45f : u.team;
	}

	// Shade one sample. s is in 1080p pixel coordinates (continuous); foot is the
	// pixel footprint in 1080p pixels (1 at 1080p, 1.5 at 720p).
	Shot shade(float sx, float sy, float foot, int frame) const {
		const float cx = cam_x(frame), cy = cam_y(frame);
		const float dcx = cx - cam_x(frame - 1), dcy = cy - cam_y(frame - 1);
		const float t = units_move ? float(frame) : 0.0f;
		const Unit *hit = nullptr;
		float hx = 0, hy = 0;
		for (const Unit &u : units) { // later units are drawn on top
			const float ux = u.x + u.vx * t - cx, uy = u.y + u.vy * t - cy;
			const float lx = sx - ux, ly = sy - uy;
			const bool in = u.square ? std::max(std::fabs(lx), std::fabs(ly)) < u.radius : lx * lx + ly * ly < u.radius * u.radius;
			if (in) hit = &u, hx = ux, hy = uy;
		}
		Shot o;
		Vec3 sum;
		const int n = 3;
		for (int j = 0; j < n; j++)
			for (int i = 0; i < n; i++) {
				const float ox = ((i + 0.5f) / n - 0.5f) * foot, oy = ((j + 0.5f) / n - 0.5f) * foot;
				sum = sum + (hit ? unit_color(*hit, sx + ox - hx, sy + oy - hy) : ground(sx + ox + cx, sy + oy + cy));
			}
		o.color = sum * (1.0f / (n * n));
		if (hit) {
			o.depth = ground_depth(sy) - 150;
			o.mx = dcx - (units_move ? hit->vx : 0);
			o.my = dcy - (units_move ? hit->vy : 0);
		} else {
			o.depth = ground_depth(sy);
			o.mx = dcx;
			o.my = dcy;
		}
		// Light: a fixed sun term so units are not flat.
		const float light = hit ? 1.0f : 0.92f + 0.08f * value_noise((sx + cx) / 200, (sy + cy) / 200, 5);
		o.color = o.color * light;
		return o;
	}

	// Render a w x h image whose pixel centres map onto 1080p coordinates.
	// foot <= 0 picks the footprint of the render's own pixel.
	std::vector<Shot> render(int w, int h, int frame, float foot = 0) const {
		std::vector<Shot> out(size_t(w) * h);
		const float sx = float(width) / w, sy = float(height) / h;
		if (foot <= 0) foot = std::max(sx, sy);
		parallel_rows(h, [&](int y) {
			for (int x = 0; x < w; x++) out[size_t(y) * w + x] = shade((x + 0.5f) * sx, (y + 0.5f) * sy, foot, frame);
		});
		return out;
	}

	template <class F>
	static void parallel_rows(int h, F &&f) {
		const int n = std::max(1u, std::thread::hardware_concurrency());
		std::vector<std::thread> pool;
		for (int t = 0; t < n; t++)
			pool.emplace_back([&, t] {
				for (int y = t; y < h; y += n) f(y);
			});
		for (auto &th : pool) th.join();
	}
};

} // namespace cb
