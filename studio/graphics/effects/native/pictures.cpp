// The two pictures the effects share, worked out from noise when first needed: there are no art files.
#include "base.h"

namespace fx {
namespace {

float ease(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }

// Gradient noise that repeats after `wrap` cells (Perlin 2002), about -1..1
float perlin(float x, float y, float z, int wrap, uint32_t seed) {
	int xi = int(std::floor(x)), yi = int(std::floor(y)), zi = int(std::floor(z));
	float xf = x - xi, yf = y - yi, zf = z - zi;
	auto corner = [&](int i, int j, int k) {
		int a = ((xi + i) % wrap + wrap) % wrap, b = ((yi + j) % wrap + wrap) % wrap, c = ((zi + k) % wrap + wrap) % wrap;
		uint32_t h = uint32_t(scramble(uint64_t(a) | uint64_t(b) << 10 | uint64_t(c) << 20 | uint64_t(seed) << 32));
		static const float g[12][3] = { { 1, 1, 0 }, { -1, 1, 0 }, { 1, -1, 0 }, { -1, -1, 0 }, { 1, 0, 1 }, { -1, 0, 1 }, { 1, 0, -1 }, { -1, 0, -1 },
			{ 0, 1, 1 }, { 0, -1, 1 }, { 0, 1, -1 }, { 0, -1, -1 } };
		const float *v = g[h % 12];
		return v[0] * (xf - i) + v[1] * (yf - j) + v[2] * (zf - k);
	};
	float u = ease(xf), v = ease(yf), w = ease(zf);
	auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
	return mix(mix(mix(corner(0, 0, 0), corner(1, 0, 0), u), mix(corner(0, 1, 0), corner(1, 1, 0), u), v),
			mix(mix(corner(0, 0, 1), corner(1, 0, 1), u), mix(corner(0, 1, 1), corner(1, 1, 1), u), v), w);
}

float octaves(float x, float y, float z, int wrap, int count, uint32_t seed, bool billow) {
	float sum = 0, size = 1, total = 0;
	int w = wrap;
	for (int i = 0; i < count; i++) {
		float n = perlin(x * w, y * w, z * w, w, seed + i);
		sum += size * (billow ? 1 - 2 * std::abs(n) : n);
		total += size;
		size *= 0.55f;
		w *= 2;
	}
	return sum / total;
}

float cells(float x, float y, int wrap, uint32_t seed) { // Worley: how near the nearest point is
	float px = x * wrap, py = y * wrap, best = 9;
	int xi = int(px), yi = int(py);
	for (int j = -1; j <= 1; j++) {
		for (int i = -1; i <= 1; i++) {
			uint64_t h = scramble(uint64_t((xi + i + wrap) % wrap) | uint64_t((yi + j + wrap) % wrap) << 16 | uint64_t(seed) << 32);
			float dx = xi + i + float(h & 0xffff) / 65536 - px, dy = yi + j + float(h >> 16 & 0xffff) / 65536 - py;
			best = std::min(best, dx * dx + dy * dy);
		}
	}
	return std::max(0.0f, 1 - std::sqrt(best));
}

uint8_t byte(float v) { return uint8_t(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); }

// spread values so they fill 0..1 evenly, whatever the noise did
void even_out(std::vector<float> &v) {
	std::vector<float> s = v;
	std::sort(s.begin(), s.end());
	float a = s[s.size() / 100], b = s[s.size() - s.size() / 100 - 1];
	for (float &x : v) {
		x = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
	}
}

} // namespace

std::vector<uint8_t> make_noise(int size) {
	std::vector<float> c[4];
	for (auto &v : c) {
		v.resize(size * size);
	}
	for (int y = 0; y < size; y++) {
		for (int x = 0; x < size; x++) {
			float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
			int i = y * size + x;
			c[0][i] = octaves(u, v, 0.31f, 4, 5, 11, false);
			c[1][i] = octaves(u, v, 0.73f, 4, 5, 23, true);
			c[2][i] = cells(u, v, 10, 5);
			c[3][i] = octaves(u, v, 0.5f, 16, 4, 47, false);
		}
	}
	std::vector<uint8_t> out(size * size * 4);
	for (int k = 0; k < 4; k++) {
		even_out(c[k]);
		for (int i = 0; i < size * size; i++) {
			out[i * 4 + k] = byte(c[k][i]);
		}
	}
	return out;
}

// 16 puffs of smoke, 4 by 4: each a lumpy ball of cloud looked through from the front.
// red: how thick; green, blue: the slope of its surface; alpha: light and dark lumps
std::vector<uint8_t> make_puffs(int size) {
	const int side = size / 4, G = 64, steps = 28;
	std::vector<float> grid(G * G * G);
	for (int z = 0; z < G; z++) {
		for (int y = 0; y < G; y++) {
			for (int x = 0; x < G; x++) {
				grid[(z * G + y) * G + x] = octaves(x / float(G), y / float(G), z / float(G), 4, 4, 71, true);
			}
		}
	}
	even_out(grid);
	auto cloud = [&](float x, float y, float z) {
		x *= G, y *= G, z *= G;
		float fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
		int xi = int(fx) & (G - 1), yi = int(fy) & (G - 1), zi = int(fz) & (G - 1);
		float u = x - fx, v = y - fy, w = z - fz;
		auto at = [&](int i, int j, int k) { return grid[(((zi + k) & (G - 1)) * G + ((yi + j) & (G - 1))) * G + ((xi + i) & (G - 1))]; };
		auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
		return mix(mix(mix(at(0, 0, 0), at(1, 0, 0), u), mix(at(0, 1, 0), at(1, 1, 0), u), v),
				mix(mix(at(0, 0, 1), at(1, 0, 1), u), mix(at(0, 1, 1), at(1, 1, 1), u), v), w);
	};
	std::vector<uint8_t> out(size * size * 4);
	std::vector<float> thick(side * side), face(side * side), lump(side * side);
	for (int p = 0; p < 16; p++) {
		Chance c(900 + p);
		float ox = c.unit(), oy = c.unit(), oz = c.unit(), scale = c.between(0.2f, 0.3f);
		for (int y = 0; y < side; y++) {
			for (int x = 0; x < side; x++) {
				float u = (x + 0.5f) / side * 2 - 1, v = 1 - (y + 0.5f) / side * 2, through = 0, seen = 1, front = 0, total = 0, bright = 0;
				for (int s = 0; s < steps; s++) {
					float w = 1 - (s + 0.5f) / steps * 2; // from the eye's side to the far one
					float r = std::sqrt(u * u + v * v + w * w);
					if (r > 1) {
						continue;
					}
					float n = cloud(ox + u * scale, oy + v * scale, oz + w * scale), fine = cloud(oy + u * scale * 2.7f, oz + v * scale * 2.7f, ox + w * scale * 2.7f);
					float shape = n * 0.72f + fine * 0.28f;
					float d = std::clamp((0.5f - r + shape * 0.5f) * 5.5f, 0.0f, 1.0f);
					float part = d * 2.0f / steps;
					float gone = seen * (1 - std::exp(-part * 5));
					seen -= gone;
					front += gone * w;
					bright += gone * (0.25f + 0.95f * shape * (0.6f + 0.4f * v * 0.5f + 0.2f));
					total += gone;
					through += part;
				}
				int i = y * side + x;
				thick[i] = std::clamp(through * 1.15f, 0.0f, 1.0f);
				face[i] = total > 1e-4f ? front / total * total + -1 * (1 - total) * 0.4f : -0.4f;
				lump[i] = total > 1e-4f ? bright / total : 0;
			}
		}
		for (int y = 0; y < side; y++) {
			for (int x = 0; x < side; x++) {
				auto at = [&](int i, int j) { return face[std::clamp(y + j, 0, side - 1) * side + std::clamp(x + i, 0, side - 1)]; };
				float dx = (at(2, 0) - at(-2, 0)) * side / 8, dy = (at(0, 2) - at(0, -2)) * side / 8;
				Vector3 n = Vector3(-dx, dy, 1.0f).normalized();
				int i = y * side + x;
				uint8_t *o = &out[(((p / 4) * side + y) * size + (p % 4) * side + x) * 4];
				o[0] = byte(thick[i]);
				o[1] = byte(n.x * 0.5f + 0.5f);
				o[2] = byte(n.y * 0.5f + 0.5f);
				o[3] = byte(lump[i]);
			}
		}
	}
	return out;
}

} // namespace fx
