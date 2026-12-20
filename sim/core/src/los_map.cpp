// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CLosMap (Sim/Misc/LosMap.cpp): the per-ally-team count maps, the circle fill
// of the height-blind sensors and the terrain ray cast of LOS and radar, with
// CLosTableHelper's precomputed rays; and CReadMap::UpdateMipHeightmaps, whose
// maps the ray cast reads. Operation for operation: which squares a unit sees
// is decided by float comparisons on these exact values.
#include "barsim/los_handler.h"

#include <cmath>
#include <cstring>
#include <functional>
#include <map>

namespace barsim {

namespace {

constexpr float LOS_BONUS_HEIGHT = 5.0f;

struct int2 {
	int x = 0, y = 0;
	int2() = default;
	int2(int x_, int y_) : x(x_), y(y_) {}
	bool operator==(const int2& o) const { return x == o.x && y == o.y; }
	bool operator!=(const int2& o) const { return x != o.x || y != o.y; }
	int2 operator-() const { return int2(-x, -y); }
	int2 operator+(const int2& o) const { return int2(x + o.x, y + o.y); }
};

// SRectangle::Inside(int2): min inclusive, max exclusive
struct Rect {
	int x1, y1, x2, y2;
	bool Inside(const int2& p) const { return (p.x >= x1 && p.x < x2) && (p.y >= y1 && p.y < y2); }
};

inline int Round(float f) { return int(std::floor(f + 0.5f)); }

// Midpoint circle algorithm; func() only gets called for the lower top right
// octant, the others come by mirroring.
template<typename F>
void MidpointCircleAlgo(int radius, const F& func) {
	int x = radius;
	int y = 0;
	int decisionOver2 = 1 - x;

	while (x >= y) {
		func(x, y);

		y++;
		if (decisionOver2 <= 0) {
			decisionOver2 += 2 * y + 1;
		} else {
			x--;
			decisionOver2 += 2 * (y - x) + 1;
		}
	}
}

// Calls func(half_line_width, y) for each line of the filled circle.
template<typename F>
void MidpointCircleAlgoPerLine(int radius, const F& func) {
	int x = radius;
	int y = 0;
	int decisionOver2 = 1 - x;

	while (x >= y) {
		func(x, y);

		if (y != 0) func(x, -y);

		if (decisionOver2 <= 0) {
			y++;
			decisionOver2 += 2 * y + 1;
		} else {
			if (x != y) {
				func(y, x);

				if (x != 0) func(y, -x);
			}

			y++;
			x--;
			decisionOver2 += 2 * (y - x) + 1;
		}
	}
}

// CLosTableHelper: the rays of the upper right sector per radius, made once
typedef std::vector<int2> LosLine;
typedef std::vector<LosLine> LosTable;

// returns line coords of a ray with zero width to the coords (xf, yf)
LosLine GetRay(int xf, int yf) {
	LosLine losline;
	if (xf > yf) {
		// horizontal line
		const float m = float(yf) / float(xf);
		losline.reserve(size_t(xf));
		for (int x = 1; x <= xf; x++) losline.emplace_back(x, Round(m * float(x)));
	} else {
		// vertical line
		const float m = float(xf) / float(yf);
		losline.reserve(size_t(yf));
		for (int y = 1; y <= yf; y++) losline.emplace_back(Round(m * float(y)), y);
	}
	return losline;
}

// the surface coords of a 2d circle, upper right part only
std::vector<int2> GetCircleSurface(int radius) {
	std::vector<int2> circlePoints;
	circlePoints.reserve(size_t(2 * radius));

	MidpointCircleAlgo(radius, [&](int x, int y) {
		// the upper 1/8th
		circlePoints.emplace_back(x, y);

		// the lower 1/8th, not added when:
		// first check prevents 45deg duplicates
		// second makes sure that only (0,radius) or (radius, 0) is generated
		if (y != x && y != 0) circlePoints.emplace_back(y, x);
	});
	return circlePoints;
}

// makes sure all squares in the radius are checked & adds rays to missing ones
void AddMissing(LosTable& losRays, const std::vector<int2>& circlePoints, int radius) {
	std::vector<char> image(size_t(radius + 1) * size_t(radius + 1), 0);

	const auto setpixel = [&](const int2 p) { image[size_t(p.y * (radius + 1) + p.x)] = true; };
	const auto getpixel = [&](const int2 p) { return image[size_t(p.y * (radius + 1) + p.x)]; };

	for (auto& line : losRays) {
		for (int2& p : line) setpixel(p);
	}

	// start the check from 45deg bisector and go from there to 0deg & 90deg
	// note: we iterate the list in reverse!
	for (auto it = circlePoints.rbegin(); it != circlePoints.rend(); ++it) {
		const int2& p = *it;

		for (int a = p.x; a >= 1 && a >= p.y; --a) {
			const int2 t1(a, p.y);
			const int2 t2(p.y, a);

			if (!getpixel(t1)) {
				losRays.emplace_back(GetRay(t1.x, t1.y));
				for (int2& p_ : losRays.back()) setpixel(p_);
			}
			// (0, radius) is a mirror of (radius, 0) so don't add it
			if (!getpixel(t2) && t2 != int2(0, radius)) {
				losRays.emplace_back(GetRay(t2.x, t2.y));
				for (int2& p_ : losRays.back()) setpixel(p_);
			}
		}
	}
}

LosTable GetLosRays(int radius) {
	const std::vector<int2> circlePoints = GetCircleSurface(radius);

	LosTable losRays;
	losRays.reserve(2 * circlePoints.size());
	for (const int2& p : circlePoints) losRays.emplace_back(GetRay(p.x, p.y));

	AddMissing(losRays, circlePoints, radius);
	return losRays;
}

// (a cache of pure functions of the radius: not simulation state)
const LosTable& GenerateForLosSize(int losSize) {
	static thread_local std::map<int, LosTable> losTables;
	auto it = losTables.find(losSize);
	if (it == losTables.end()) it = losTables.emplace(losSize, GetLosRays(losSize)).first;
	return it->second;
}

inline size_t ToAngleMapIdx(const int2 p, int radius) {
	// [-radius, +radius]^2 -> [0, +2*radius]^2 -> idx
	return size_t((p.y + radius) * (2 * radius + 1) + (p.x + radius));
}

// Each ray has its own horizon. A square hidden on any ray stays hidden.
struct Horizon {
	float previous = -1e7f;
	float highest = -1e7f;

	void Cast(size_t i, float bonus, char* visible, const float* angles) {
		const float angle = angles[i];
		// Only the first descending step past a visible peak updates the horizon.
		if (!(angle < highest) && angle < previous) highest = previous - bonus;
		const bool hidden = angle < highest;
		visible[i] &= !hidden;
		previous = hidden ? previous : angle;
	}
};

}  // namespace

void CLosMap::Init(int sizeX_, int sizeY_, int mapx_, int mapy_, const std::vector<float>* ctrHeightMap_,
                   const std::vector<float>* mipHeightMap_) {
	sizeX = sizeX_;
	sizeY = sizeY_;
	mapx = mapx_;
	mapy = mapy_;
	losmap.clear();
	losmap.resize(size_t(sizeX) * size_t(sizeY), 0);
	ctrHeightMap = ctrHeightMap_;
	mipHeightMap = mipHeightMap_;
}

void CLosMap::AddCircle(const SLosInstance& instance, int amount) {
	MidpointCircleAlgoPerLine(instance.radius, [&](int width, int y) {
		const int y_ = instance.basePosY + y;

		if (y_ >= 0 && y_ < sizeY) {
			const int sx = std::clamp(instance.basePosX - width, 0, sizeX);
			const int ex = std::clamp(instance.basePosX + width + 1, 0, sizeX);

			for (int x_ = sx; x_ < ex; ++x_) {
				losmap[size_t(y_ * sizeX + x_)] = uint16_t(losmap[size_t(y_ * sizeX + x_)] + amount);
			}
		}
	});
}

void CLosMap::AddRaycast(const SLosInstance& instance, int amount) {
	const auto& losSquares = instance.squares;

	if (losSquares.empty() || losSquares[0].length == 0) return;

	for (const SLosInstance::RLE rle : losSquares) {
		for (int idx = rle.start, len = int(rle.length); len > 0; --len, ++idx) {
			losmap[size_t(idx)] = uint16_t(losmap[size_t(idx)] + amount);
		}
	}
}

void CLosMap::PrepareRaycast(SLosInstance& instance) const {
	if (!instance.squares.empty()) return;

	LosAdd(instance);

	if (!instance.squares.empty()) return;

	instance.squares.push_back(SLosInstance::RLE{0, 0});
}

void CLosMap::LosAdd(SLosInstance& li) const {
	const auto MAP_SQUARE_FULLRES = [&](int px, int py) {
		float fx = float(px), fy = float(py);
		fx += 0.5f; fy += 0.5f;
		fx /= float(sizeX); fy /= float(sizeY);
		const int ix = ToInt(fx * float(mapx));
		const int iy = ToInt(fy * float(mapy));
		return size_t(iy * mapx + ix);
	};

	const int2 pos(li.basePosX, li.basePosY);
	const Rect bounds{0, 0, sizeX, sizeY};
	const bool inside = bounds.Inside(pos);
	if (inside && li.baseHeight <= (*ctrHeightMap)[MAP_SQUARE_FULLRES(pos.x, pos.y)]) return;

	// Independent matches can cast at the same time. Keep the working set local to the calling thread.
	static thread_local std::vector<float> inverse, angles;
	static thread_local std::vector<char> visible;
	const int radius = li.radius;
	const int stride = 2 * radius + 1;
	const size_t count = size_t(stride) * stride;
	angles.assign(count, -1e8f);
	visible.assign(count, false);
	const unsigned limit = unsigned((radius + 1) * (radius + 1));
	for (unsigned i = unsigned(inverse.size()); i <= limit; ++i)
		inverse.push_back(ISqrt(float(std::max(i, 1u))));

	// Clip once per scanline, including when the observer is outside the map.
	const auto* inv = inverse.data();
	auto* seen = visible.data();
	auto* slope = angles.data();
	bool level = true;
	float ground = -1.0f;
	MidpointCircleAlgoPerLine(radius, [&](int width, int y) {
		const int row = pos.y + y;
		if (row < 0 || row >= sizeY) return;
		const int left = std::max(-width, -pos.x);
		const int right = std::min(width, sizeX - pos.x - 1);
		if (left > right) return;
		size_t i = ToAngleMapIdx(int2(left, y), radius);
		size_t cell = size_t(row * sizeX + pos.x + left);
		if (ground < 0.0f) ground = std::max(0.0f, (*mipHeightMap)[cell]);
		for (int x = left; x <= right; ++x, ++i, ++cell) {
			if (x == 0 && y == 0) continue;
			const float h = std::max(0.0f, (*mipHeightMap)[cell]);
			level &= (h == ground);
			const float dh = h - li.baseHeight;
			slope[i] = (dh + LOS_BONUS_HEIGHT) * inv[x * x + y * y];
			seen[i] = true;
		}
	});

	const int center = radius * stride + radius;
	if (inside) seen[center] = true;
	// With one nonpositive height difference, every ray's angles rise or stay equal.
	// Check the actual inverse table (including its rounding) and the initial horizon.
	const float delta = (ground - li.baseHeight) + LOS_BONUS_HEIGHT;
	if (level && delta <= 0 && delta * inv[0] >= -1e7f &&
	    std::is_sorted(inv, inv + limit + 1, std::greater<float>{})) {
		AddSquaresToInstance(li, visible);
		return;
	}

	const auto& table = GenerateForLosSize(radius);
	const Rect interior{radius, radius, sizeX - radius, sizeY - radius};
	if (interior.Inside(pos)) {
		// Four rotations share the distance. Opposite squares are symmetric about the center.
		for (const auto& ray : table) {
			Horizon a, b, c, d;
			for (const auto& p : ray) {
				const float bonus = LOS_BONUS_HEIGHT * inv[p.x * p.x + p.y * p.y];
				const int offset = p.y * stride + p.x;
				const int rotated = p.y - p.x * stride;
				a.Cast(center + offset, bonus, seen, slope);
				b.Cast(center - offset, bonus, seen, slope);
				c.Cast(center + rotated, bonus, seen, slope);
				d.Cast(center - rotated, bonus, seen, slope);
			}
		}
	} else {
		for (const auto& ray : table) {
			const auto cast = [&](auto rotate) {
				Horizon horizon;
				for (const auto& square : ray) {
					const int2 p = rotate(square);
					if (!bounds.Inside(pos + p)) {
						if (inside) break;
						continue;
					}
					const float bonus = LOS_BONUS_HEIGHT * inv[p.x * p.x + p.y * p.y];
					horizon.Cast(ToAngleMapIdx(p, radius), bonus, seen, slope);
				}
			};
			cast([](int2 p) { return p; });
			cast([](int2 p) { return -p; });
			cast([](int2 p) { return int2(p.y, -p.x); });
			cast([](int2 p) { return int2(-p.y, p.x); });
		}
	}
	AddSquaresToInstance(li, visible);
}

void CLosMap::AddSquaresToInstance(SLosInstance& li, const std::vector<char>& losRaySquares) const {
	const int radius = li.radius;
	const int stride = radius * 2 + 1;
	const char* row = losRaySquares.data();
	for (int y = -radius; y <= radius; ++y, row += stride) {
		const int base = (li.basePosY + y) * sizeX + li.basePosX - radius;
		const char* end = row + stride;
		const char* p = row;
		while (p < end) {
			const auto* first = static_cast<const char*>(std::memchr(p, 1, end - p));
			if (!first) break;
			const auto* next = static_cast<const char*>(std::memchr(first, 0, end - first));
			p = next ? next : end;
			li.squares.push_back({base + int(first - row), unsigned(p - first)});
		}
	}
}

// CReadMap::UpdateMipHeightmaps. As in Recoil a level is only redone where
// the rectangle spans a whole 2x2 block of the level above (x < ex, not <=).
void UpdateMipHeightmaps(const std::vector<float>& centerHeightMap, std::array<std::vector<float>, 6>& mips, int mapx, int mapy,
                         int x1, int z1, int x2, int z2) {
	for (int i = 0; i < 6; i++) {
		const size_t want = size_t(mapx >> (i + 1)) * size_t(mapy >> (i + 1));
		if (mips[size_t(i)].size() != want) mips[size_t(i)].assign(want, 0.0f);
	}
	for (int i = 0; i < 6; i++) {
		const int hmapx = mapx >> i;

		const int sx = (x1 >> i) & (~1);
		const int ex = (x2 >> i);
		const int sy = (z1 >> i) & (~1);
		const int ey = (z2 >> i);

		const std::vector<float>& topMipMap = (i == 0) ? centerHeightMap : mips[size_t(i - 1)];
		std::vector<float>& subMipMap = mips[size_t(i)];

		for (int y = sy; y < ey; y += 2) {
			for (int x = sx; x < ex; x += 2) {
				const size_t dst = size_t((x / 2) + (y / 2) * hmapx / 2);
				if (dst >= subMipMap.size()) continue;
				const float height =
					topMipMap[size_t((x) + (y) * hmapx)] +
					topMipMap[size_t((x) + (y + 1) * hmapx)] +
					topMipMap[size_t((x + 1) + (y) * hmapx)] +
					topMipMap[size_t((x + 1) + (y + 1) * hmapx)];
				subMipMap[dst] = height * 0.25f;
			}
		}
	}
}

}  // namespace barsim
