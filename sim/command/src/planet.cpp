// Command native simulation core (GPL v2 or later).
#include "commandsim/planet.h"

#include <set>
#include <map>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>

namespace commandsim {
namespace {

struct Axes { int u, v, w; int sign; };   // u cross v = the outward normal (tools/mapbundle/sphere.py)
constexpr Axes AXES[6] = {{1, 2, 0, 1}, {2, 1, 0, -1}, {2, 0, 1, 1}, {0, 2, 1, -1}, {0, 1, 2, 1}, {1, 0, 2, -1}};

double Warp(double t) {
	const double a = std::fabs(t);
	const double w = ((1.0 + a) * (1.0 + a) - 1.0) / 3.0;
	return t < 0.0 ? -w : w;
}
double Unwarp(double u) {
	const double w = std::sqrt(1.0 + 3.0 * std::fabs(u)) - 1.0;
	return u < 0.0 ? -w : w;
}
double Dot(const DVec3& a, const DVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
DVec3 Sub(const DVec3& a, const DVec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
DVec3 Mul(const DVec3& a, double k) { return {a.x * k, a.y * k, a.z * k}; }
DVec3 Cross(const DVec3& a, const DVec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
DVec3 Add(const DVec3& a, const DVec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
DVec3 Unit(const DVec3& a) { return Mul(a, 1.0 / std::sqrt(Dot(a, a))); }
double Distance(const DVec3& a, const DVec3& b) { const DVec3 d = Sub(a, b); return std::sqrt(Dot(d, d)); }

struct Fnv {
	uint64_t h = 1469598103934665603ull;
	void Bytes(const void* p, size_t size) {
		const uint8_t* b = static_cast<const uint8_t*>(p);
		for (size_t k = 0; k < size; ++k) { h ^= b[k]; h *= 1099511628211ull; }
	}
	void Int(int64_t v) { for (int k = 0; k < 8; ++k) { h ^= uint8_t(uint64_t(v) >> (8 * k)); h *= 1099511628211ull; } }
};

}  // namespace

bool Planet::LoadRaw(const uint8_t* data, size_t size, std::string& error) {
	size_t at = 0;
	const auto take = [&](void* out, size_t bytes) {
		if (bytes > size - at) return false;
		std::memcpy(out, data + at, bytes);
		at += bytes;
		return true;
	};
	char magic[8];
	int32_t cells = 0, bridgeCount = 0;
	error = "truncated planet dump";
	if (!take(magic, 8) || std::memcmp(magic, "COMMANDPLAN1", 8) != 0) { error = "not a planet dump"; return false; }
	if (!take(&cells, 4) || !take(&bridgeCount, 4) || !take(&radius, 8) || !take(&water, 8) || !take(&metalScale, 4) || !take(classBlocked.data(), 256)) return false;
	if (cells < 32 || cells > 8192 || (cells & (cells - 1)) != 0 || !(radius > 0.0) || bridgeCount < 0 || bridgeCount > 4096) { error = "planet dump out of range"; return false; }
	n = cells;
	for (auto& face : height) { face.resize(size_t(n + 1) * size_t(n + 1)); if (!take(face.data(), face.size() * 4)) return false; }
	for (auto& face : metal) { face.resize(size_t(n / 2) * size_t(n / 2)); if (!take(face.data(), face.size())) return false; }
	for (auto& face : terrainClass) { face.resize(size_t(n / 2) * size_t(n / 2)); if (!take(face.data(), face.size())) return false; }
	bridges.assign(size_t(bridgeCount), {});
	for (auto& bridge : bridges) {
		char id[64];
		int32_t points = 0;
		if (!take(id, 64) || !take(&bridge.width, 8) || !take(&points, 4) || points < 2 || points > 4096) return false;
		bridge.id.assign(id, strnlen(id, 64));
		for (int k = 0; k < points; ++k) {
			double v[4];
			if (!take(v, 32)) return false;
			bridge.points.push_back({v[0], v[1], v[2]});
			bridge.altitude.push_back(v[3]);
		}
	}
	for (const auto& face : height)
		for (float h : face)
			if (!std::isfinite(h)) { error = "planet height is not finite"; return false; }
	if (at != size) { error = "planet dump has trailing bytes"; return false; }
	if (!SeamsAgree()) { error = "planet seams disagree"; return false; }
	error.clear();
	return true;
}

DVec3 Planet::Direction(int face, double i, double j) const {
	const Axes& a = AXES[face];
	DVec3 d;
	d[a.u] = Warp((2.0 * i - n) / n);
	d[a.v] = Warp((2.0 * j - n) / n);
	d[a.w] = double(a.sign);
	const double length = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
	return {d.x / length, d.y / length, d.z / length};
}

PlanetPlace Planet::Locate(const DVec3& d) const {
	const double x = std::fabs(d.x), y = std::fabs(d.y), z = std::fabs(d.z);
	const int axis = (x >= y && x >= z) ? 0 : (y >= z ? 1 : 2);
	const int face = 2 * axis + (d[axis] < 0.0 ? 1 : 0);
	const double m = std::fabs(d[axis]);
	return {face, (Unwarp(d[AXES[face].u] / m) * n + n) / 2.0, (Unwarp(d[AXES[face].v] / m) * n + n) / 2.0};
}

double Planet::HeightAt(const DVec3& direction) const {
	const PlanetPlace p = Locate(direction);
	const int i = std::clamp(int(std::floor(p.i)), 0, n - 1), j = std::clamp(int(std::floor(p.j)), 0, n - 1);
	const double fx = p.i - i, fy = p.j - j;
	const auto& h = height[p.face];
	const double h00 = h[At(i, j)], h10 = h[At(i + 1, j)], h01 = h[At(i, j + 1)], h11 = h[At(i + 1, j + 1)];
	if (fx + fy < 1.0) return h00 + fx * (h10 - h00) + fy * (h01 - h00);
	return h11 + (1.0 - fx) * (h01 - h11) + (1.0 - fy) * (h10 - h11);
}

DVec3 Planet::CellNormal(const PlanetCell& c) const {
	const auto corner = [&](int i, int j) { return Mul(Direction(c.face, i, j), radius + double(height[c.face][At(i, j)])); };
	const DVec3 a = corner(c.i, c.j), b = corner(c.i + 1, c.j), e = corner(c.i, c.j + 1), f = corner(c.i + 1, c.j + 1);
	const DVec3 one = Cross(Sub(b, a), Sub(e, a)), two = Cross(Sub(e, f), Sub(b, f));
	return Unit({one.x + two.x, one.y + two.y, one.z + two.z});
}

double Planet::CellSlope(const PlanetCell& c) const { return 1.0 - Dot(CellNormal(c), CellCenter(c)); }

int Planet::Copies(int face, int i, int j, std::array<PlanetCell, 3>& out) const {
	int p[3];
	p[AXES[face].u] = 2 * i - n;
	p[AXES[face].v] = 2 * j - n;
	p[AXES[face].w] = AXES[face].sign * n;
	int count = 0;
	for (int f = 0; f < 6; ++f)
		if (p[AXES[f].w] == AXES[f].sign * n)
			out[size_t(count++)] = {f, (p[AXES[f].u] + n) / 2, (p[AXES[f].v] + n) / 2};
	return count;
}

bool Planet::SeamsAgree() const {
	std::array<PlanetCell, 3> all;
	for (int face = 0; face < 6; ++face)
		for (int k = 0; k <= n; ++k)
			for (const auto& c : {PlanetCell{face, k, 0}, PlanetCell{face, k, n}, PlanetCell{face, 0, k}, PlanetCell{face, n, k}}) {
				const int count = Copies(c.face, c.i, c.j, all);
				for (int m = 1; m < count; ++m)
					if (height[all[size_t(m)].face][At(all[size_t(m)].i, all[size_t(m)].j)] != height[all[0].face][At(all[0].i, all[0].j)]) return false;
			}
	return true;
}

PlanetCell Planet::Neighbor(const PlanetCell& c, int dir) const {
	const int di[4] = {-1, 1, 0, 0}, dj[4] = {0, 0, -1, 1};
	const int i = c.i + di[dir], j = c.j + dj[dir];
	if (i >= 0 && j >= 0 && i < n && j < n) return {c.face, i, j};
	// The cell's centre in integer cube coordinates, carried over the edge: what was the
	// way out of this face becomes the other face's normal, one half step in from the edge.
	int p[3];
	const Axes& a = AXES[c.face];
	p[a.u] = 2 * c.i + 1 - n;
	p[a.v] = 2 * c.j + 1 - n;
	p[a.w] = a.sign * (n - 1);
	const int out = dir < 2 ? a.u : a.v, sign = (dir & 1) ? 1 : -1;
	p[out] = sign * n;
	const int f = 2 * out + (sign < 0 ? 1 : 0);
	return {f, (p[AXES[f].u] - 1 + n) / 2, (p[AXES[f].v] - 1 + n) / 2};
}

// Visits blocks of 32 x 32 of a face's `cells` x `cells` that may lie within `reach`:
// visit(face, i0, j0, i1, j1), in a fixed order.
template <class F>
void Planet::BlocksWithin(const DVec3& center, double reach, int cells, F&& visit) const {
	const double around = 0.9 * 32.0 * radius * 1.7 / cells;      // half a block's longest diagonal, rounded up
	for (int face = 0; face < 6; ++face) {
		// no point of a face is more than 54.8 degrees from its middle (chord 0.92)
		if (Distance(center, Direction(face, n * 0.5, n * 0.5)) * radius > reach + 0.93 * radius) continue;
		for (int j = 0; j < cells; j += 32)
			for (int i = 0; i < cells; i += 32) {
				const double scale = double(n) / cells;
				if (Distance(center, Direction(face, (i + 16) * scale, (j + 16) * scale)) * radius > reach + around) continue;
				visit(face, i, j, std::min(i + 32, cells), std::min(j + 32, cells));
			}
	}
}

// Corners (owners only) within `reach` of `center` along the chord, in a fixed order.
void Planet::CornersWithin(const DVec3& center, double reach, std::vector<PlanetCell>& out) const {
	const DVec3 c = Unit(center);
	std::array<PlanetCell, 3> all;
	BlocksWithin(c, reach, n, [&](int face, int i0, int j0, int i1, int j1) {
		// (a face's last row and column belong to its last block)
		for (int j = j0; j < (j1 == n ? n + 1 : j1); ++j)
			for (int i = i0; i < (i1 == n ? n + 1 : i1); ++i) {
				if (Distance(Direction(face, i, j), c) * radius > reach) continue;
				if (i == 0 || j == 0 || i == n || j == n) {
					Copies(face, i, j, all);
					if (all[0].face != face) continue;
				}
				out.push_back({face, i, j});
			}
	});
}

PlanetCell Planet::CellAt(const DVec3& direction) const {
	const PlanetPlace p = Locate(direction);
	return {p.face, std::clamp(int(std::floor(p.i)), 0, n - 1), std::clamp(int(std::floor(p.j)), 0, n - 1)};
}

bool Planet::Passable(const PlanetCell& c, const PlanetMoveRules& rules) const {
	const double depth = water - HeightAt(CellCenter(c));
	if (rules.height > 0.0 && !bridges.empty()) {
		// under a deck there must be room, but for where the deck comes down to the ground
		const DVec3 at = CellCenter(c);
		const double floor = std::max(water - depth, rules.minWaterDepth > 0.0 ? water : -1e30);
		for (const auto& b : bridges)
			for (size_t k = 0; k + 1 < b.points.size(); ++k) {
				const DVec3 along = Sub(b.points[k + 1], b.points[k]);
				const double t = std::clamp(Dot(Sub(at, b.points[k]), along) / Dot(along, along), 0.0, 1.0);
				if (Distance(at, Add(b.points[k], Mul(along, t))) * radius > b.width * 0.5) continue;
				if (std::min(Distance(at, b.points.front()), Distance(at, b.points.back())) * radius < b.width + 16.0) continue;
				if (b.altitude[k] + (b.altitude[k + 1] - b.altitude[k]) * t - 6.0 - floor < rules.height) return false;
			}
	}
	return depth <= rules.maxWaterDepth && depth >= rules.minWaterDepth
		&& (depth > 0.0 && rules.minWaterDepth > 0.0 ? true : CellSlope(c) <= rules.maxSlope)
		&& classBlocked[terrainClass[c.face][size_t(c.j / 2) * size_t(n / 2) + size_t(c.i / 2)]] == 0;
}

double Planet::MetalAround(const DVec3& direction, double reach) const {
	const DVec3 c = Unit(direction);
	int64_t sum = 0;
	BlocksWithin(c, reach, n / 2, [&](int face, int i0, int j0, int i1, int j1) {
		for (int j = j0; j < j1; ++j)
			for (int i = i0; i < i1; ++i) {
				const uint8_t m = metal[face][size_t(j) * size_t(n / 2) + size_t(i)];
				if (m != 0 && Distance(Direction(face, 2 * i + 1, 2 * j + 1), c) * radius <= reach) sum += m;
			}
	});
	return double(sum) * double(metalScale);
}

PlanetPlacement Planet::CanBuild(const DVec3& direction, double reach, double maxSlope, double maxWaterDepth) const {
	PlanetPlacement out;
	const DVec3 c = Unit(direction);
	bool any = false;
	BlocksWithin(c, reach, n, [&](int face, int i0, int j0, int i1, int j1) {
		for (int j = j0; j < j1; ++j)
			for (int i = i0; i < i1; ++i) {
				const PlanetCell cell{face, i, j};
				const DVec3 at = CellCenter(cell);
				if (Distance(at, c) * radius > reach) continue;
				any = true;
				out.slope = std::max(out.slope, CellSlope(cell));
				out.waterDepth = std::max(out.waterDepth, water - HeightAt(at));
				out.blockedClass |= classBlocked[terrainClass[face][size_t(j / 2) * size_t(n / 2) + size_t(i / 2)]] != 0;
			}
	});
	out.ok = any && out.slope <= maxSlope && out.waterDepth <= maxWaterDepth && !out.blockedClass;
	return out;
}

bool Planet::PassableCached(const PlanetCell& c, const PlanetMoveRules& rules, PlanetPathCache& cache) const {
	if (cache.open.size() != size_t(6 * n * n)) cache.open.assign(size_t(6 * n * n), -1);
	int8_t& known = cache.open[size_t(c.face) * size_t(n * n) + size_t(c.j) * size_t(n) + size_t(c.i)];
	if (known < 0) known = Passable(c, rules);
	return known == 1;
}

const std::vector<uint8_t>& Planet::RegionsOf(int block, const PlanetMoveRules& rules, PlanetPathCache& cache) const {
	constexpr int S = PlanetPathCache::SIDE;
	const int side = n / S, blocks = 6 * side * side;
	if (cache.built.size() != size_t(blocks)) {
		cache.built.assign(size_t(blocks), 0);
		cache.region.assign(size_t(blocks), {});
		cache.regions.assign(size_t(blocks), 0);
	}
	auto& region = cache.region[size_t(block)];
	if (cache.built[size_t(block)]) return region;
	cache.built[size_t(block)] = 1;
	region.assign(S * S, 0);
	const int face = block / (side * side), left = (block % side) * S, top = ((block % (side * side)) / side) * S;
	uint8_t count = 0;
	std::vector<int> todo;
	for (int k = 0; k < S * S; ++k) {
		if (region[size_t(k)] != 0 || !PassableCached({face, left + k % S, top + k / S}, rules, cache)) continue;
		++count;                                             // (at most 128: a chess board)
		region[size_t(k)] = count;
		todo.assign(1, k);
		while (!todo.empty()) {
			const int at = todo.back();
			todo.pop_back();
			const int x = at % S, y = at / S;
			const int next[4] = {x > 0 ? at - 1 : -1, x + 1 < S ? at + 1 : -1, y > 0 ? at - S : -1, y + 1 < S ? at + S : -1};
			for (int q : next)
				if (q >= 0 && region[size_t(q)] == 0 && PassableCached({face, left + q % S, top + q / S}, rules, cache)) {
					region[size_t(q)] = count;
					todo.push_back(q);
				}
		}
	}
	cache.regions[size_t(block)] = count;
	return region;
}

void Planet::Forget(PlanetPathCache& cache, const DVec3& center, double reach) const {
	if (cache.open.empty()) return;
	constexpr int S = PlanetPathCache::SIDE;
	const int side = n / S;
	const DVec3 c = Unit(center);
	// (a cell's slope reads its own corners: one cell more than the crater, and the block round it)
	const double around = 1.6 * radius * S / n + reach + 32.0;
	for (int block = 0; block < 6 * side * side; ++block) {
		const int face = block / (side * side), left = (block % side) * S, top = ((block % (side * side)) / side) * S;
		if (Distance(Direction(face, left + S / 2, top + S / 2), c) * radius > around) continue;
		for (int j = top; j < top + S; ++j)
			std::fill_n(cache.open.begin() + (ptrdiff_t(face) * n + j) * n + left, S, int8_t(-1));
		if (!cache.built.empty()) {
			cache.built[size_t(block)] = 0;
			cache.region[size_t(block)].clear();
		}
	}
}

PlanetRoute Planet::FindRouteFast(const DVec3& from, const DVec3& to, const PlanetMoveRules& rules, PlanetPathCache& cache) const {
	constexpr int S = PlanetPathCache::SIDE;
	const int side = n / S, blocks = 6 * side * side;
	const PlanetCell a = CellAt(from), b = CellAt(to);
	PlanetRoute out;
	if (!PassableCached(a, rules, cache) || !PassableCached(b, rules, cache)) return out;
	const auto blockOf = [&](const PlanetCell& c) { return (c.face * side + c.j / S) * side + c.i / S; };
	// a region's number: its block and its number in it
	const auto regionOf = [&](const PlanetCell& c) {
		const int block = blockOf(c);
		return block * 256 + int(RegionsOf(block, rules, cache)[size_t((c.j % S) * S + c.i % S)]);
	};
	const auto middle = [&](int region) {
		const int block = region / 256;
		return Direction(block / (side * side), (block % side) * S + S / 2, ((block % (side * side)) / side) * S + S / 2);
	};
	const int start = regionOf(a), goal = regionOf(b);
	struct Portal { int from, to; int64_t length; };
	std::vector<Portal> portals;
	for (const auto& bridge : bridges) {
		const PlanetCell p = CellAt(bridge.points.front()), q = CellAt(bridge.points.back());
		if (!PassableCached(p, rules, cache) || !PassableCached(q, rules, cache)) continue;
		double length = 0.0;
		for (size_t k = 0; k + 1 < bridge.points.size(); ++k) length += Distance(bridge.points[k], bridge.points[k + 1]) * radius;
		portals.push_back({regionOf(p), regionOf(q), int64_t(std::floor(length * 1000.0))});
		portals.push_back({regionOf(q), regionOf(p), int64_t(std::floor(length * 1000.0))});
	}
	const DVec3 goalAt = middle(goal);
	const auto far = [&](const DVec3& x, const DVec3& y) { return int64_t(std::floor(Distance(x, y) * radius * 1000.0)); };
	std::map<int, int64_t> best;
	std::map<int, int> parent;
	std::set<int> done;
	using Entry = std::pair<int64_t, int>;
	std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
	best[start] = 0;
	queue.push({far(middle(start), goalAt), start});
	bool found = false;
	while (!queue.empty()) {
		const int at = queue.top().second;
		queue.pop();
		if (!done.insert(at).second) continue;
		if (at == goal) { found = true; break; }
		const int64_t here = best[at];
		const auto step = [&](int next, int64_t cost) {
			if (done.count(next)) return;
			const auto it = best.find(next);
			if (it != best.end() && it->second <= here + cost) return;
			best[next] = here + cost;
			parent[next] = at;
			queue.push({here + cost + far(middle(next), goalAt), next});
		};
		const int block = at / 256, number = at % 256;
		const int face = block / (side * side), left = (block % side) * S, top = ((block % (side * side)) / side) * S;
		const std::vector<uint8_t> region = RegionsOf(block, rules, cache);
		for (int k = 0; k < S; ++k) {
			const PlanetCell edge[4] = {{face, left, top + k}, {face, left + S - 1, top + k}, {face, left + k, top}, {face, left + k, top + S - 1}};
			for (int dir = 0; dir < 4; ++dir) {
				const PlanetCell& c = edge[dir];
				if (region[size_t((c.j - top) * S + c.i - left)] != number) continue;
				const PlanetCell q = Neighbor(c, dir);
				if (!PassableCached(q, rules, cache)) continue;
				const int next = regionOf(q);
				step(next, far(middle(at), middle(next)));
			}
		}
		for (const auto& p : portals) if (p.from == at) step(p.to, p.length);
	}
	if (!found) return out;
	// the corridor: its blocks, and those up to three away (straighter ways lie there)
	std::vector<int> slots(size_t(blocks), -1);
	std::vector<int> ring, next;
	int count = 0;
	const auto take = [&](int block) {
		if (slots[size_t(block)] >= 0) return;
		slots[size_t(block)] = count++;
		next.push_back(block);
	};
	for (int at = goal;; at = parent[at]) {
		take(at / 256);
		if (at == start) break;
	}
	for (int k = 0; k < 3; ++k) {
		ring.swap(next);
		next.clear();
		for (int block : ring) {
			const int face = block / (side * side), left = (block % side) * S, top = ((block % (side * side)) / side) * S;
			take(blockOf(Neighbor({face, left, top}, 0)));
			take(blockOf(Neighbor({face, left + S - 1, top}, 1)));
			take(blockOf(Neighbor({face, left, top}, 2)));
			take(blockOf(Neighbor({face, left, top + S - 1}, 3)));
		}
	}
	return Search(from, to, rules, cache.open, &slots, count);
}

PlanetRoute Planet::FindRoute(const DVec3& from, const DVec3& to, const PlanetMoveRules& rules, std::vector<int8_t>* cache) const {
	std::vector<int8_t> local;
	if (cache == nullptr) cache = &local;
	if (cache->size() != size_t(6 * n * n)) cache->assign(size_t(6 * n * n), -1);
	return Search(from, to, rules, *cache, nullptr, 0);
}

// `slots`: the blocks of 16 x 16 cells that may be walked, each with its number; null: all.
PlanetRoute Planet::Search(const DVec3& from, const DVec3& to, const PlanetMoveRules& rules, std::vector<int8_t>& open, const std::vector<int>* slots, int slotCount) const {
	PlanetRoute out;
	const int cells = 6 * n * n;
	int total = cells;
	std::vector<int> deckStart;
	for (const auto& b : bridges) { deckStart.push_back(total); total += int(b.points.size()); }
	const auto cellOf = [&](int id) { return PlanetCell{id / (n * n), (id % (n * n)) % n, (id % (n * n)) / n}; };
	const auto idOf = [&](const PlanetCell& c) { return c.face * n * n + c.j * n + c.i; };
	const auto idAt = [&](const DVec3& d) {
		const PlanetPlace p = Locate(Unit(d));
		return idOf({p.face, std::clamp(int(std::floor(p.i)), 0, n - 1), std::clamp(int(std::floor(p.j)), 0, n - 1)});
	};
	const auto bridgeOf = [&](int id) {
		size_t k = bridges.size() - 1;
		while (id < deckStart[k]) --k;
		return k;
	};
	const auto direction = [&](int id) {
		if (id < cells) return CellCenter(cellOf(id));
		const size_t k = bridgeOf(id);
		return bridges[k].points[size_t(id - deckStart[k])];
	};
	const auto position = [&](int id) {
		const DVec3 d = direction(id);
		if (id < cells) return Mul(d, radius + HeightAt(d));
		const size_t k = bridgeOf(id);
		return Mul(d, radius + bridges[k].altitude[size_t(id - deckStart[k])]);
	};
	constexpr int S = PlanetPathCache::SIDE;
	const int side = n / S;
	// where a node's numbers are kept
	const auto index = [&](int id) -> size_t {
		if (slots == nullptr) return size_t(id);
		if (id >= cells) return size_t(slotCount) * size_t(S * S) + size_t(id - cells);
		const int i = id % n, j = (id % (n * n)) / n;
		return size_t((*slots)[size_t((id / (n * n) * side + j / S) * side + i / S)]) * size_t(S * S) + size_t((j % S) * S + i % S);
	};
	const auto passable = [&](int id) {
		if (slots != nullptr && (*slots)[size_t((id / (n * n) * side + ((id % (n * n)) / n) / S) * side + (id % n) / S)] < 0) return false;
		if (open[size_t(id)] < 0) open[size_t(id)] = Passable(cellOf(id), rules);
		return open[size_t(id)] == 1;
	};
	const int start = idAt(from), goal = idAt(to);
	if (!passable(start) || !passable(goal)) return out;
	// A deck end is entered from the ground cell under it.
	std::vector<std::pair<int, int>> portals;
	for (size_t k = 0; k < bridges.size(); ++k) {
		portals.push_back({idAt(bridges[k].points.front()), deckStart[k]});
		portals.push_back({idAt(bridges[k].points.back()), deckStart[k] + int(bridges[k].points.size()) - 1});
	}
	// Integer costs (millielmos) and the node number as tie break: one order everywhere.
	const auto cost = [&](int a, int b) { return int64_t(std::floor(Distance(position(a), position(b)) * 1000.0)); };
	const DVec3 goalAt = position(goal);
	const auto left = [&](int a) { return int64_t(std::floor(Distance(position(a), goalAt) * 999.0)); };
	const size_t kept = slots == nullptr ? size_t(total) : size_t(slotCount) * size_t(S * S) + size_t(total - cells);
	std::vector<int64_t> best(kept, INT64_MAX);
	std::vector<int> parent(kept, -1);
	using Entry = std::pair<int64_t, int>;
	std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
	best[index(start)] = 0;
	queue.push({left(start), start});
	std::vector<char> done(kept, 0);
	while (!queue.empty()) {
		const int at = queue.top().second;
		queue.pop();
		if (done[index(at)]) continue;
		done[index(at)] = 1;
		if (at == goal) { out.found = true; break; }
		const auto step = [&](int next) {
			if (done[index(next)]) return;
			const int64_t c = best[index(at)] + cost(at, next);
			if (c < best[index(next)]) {
				best[index(next)] = c;
				parent[index(next)] = at;
				queue.push({c + left(next), next});
			}
		};
		if (at >= cells) {
			const size_t k = bridgeOf(at);
			if (at > deckStart[k]) step(at - 1);
			if (at + 1 < deckStart[k] + int(bridges[k].points.size())) step(at + 1);
			for (const auto& p : portals) if (p.second == at && passable(p.first)) step(p.first);
			continue;
		}
		const PlanetCell c = cellOf(at);
		PlanetCell side[4];
		bool free[4];
		for (int d = 0; d < 4; ++d) {
			side[d] = Neighbor(c, d);
			free[d] = passable(idOf(side[d]));
			if (free[d]) step(idOf(side[d]));
		}
		// diagonals inside a face, both sides open (across a seam the straight steps do)
		for (int a = 0; a < 2; ++a)
			for (int b = 2; b < 4; ++b) {
				const PlanetCell q{c.face, c.i + (a ? 1 : -1), c.j + (b == 3 ? 1 : -1)};
				if (free[a] && free[b] && q.i >= 0 && q.j >= 0 && q.i < n && q.j < n && passable(idOf(q))) step(idOf(q));
			}
		for (const auto& p : portals) if (p.first == at) step(p.second);
	}
	if (!out.found) return out;
	out.cost = best[index(goal)];
	std::vector<int> nodes;
	for (int at = goal; at >= 0; at = parent[index(at)]) nodes.push_back(at);
	std::reverse(nodes.begin(), nodes.end());
	Fnv hash;
	for (int at : nodes) {
		out.points.push_back(direction(at));
		hash.Int(at);
		out.decks.push_back(at >= cells ? bridges[bridgeOf(at)].altitude[size_t(at - deckStart[bridgeOf(at)])] : -1e30);
		if (at >= cells) {
			const std::string& id = bridges[bridgeOf(at)].id;
			if (out.bridges.empty() || out.bridges.back() != id) out.bridges.push_back(id);
		}
	}
	out.hash = hash.h;
	return out;
}

int Planet::Crater(const DVec3& center, double reach, double depth) {
	std::vector<PlanetCell> corners;
	CornersWithin(center, reach, corners);
	const DVec3 c = Unit(center);
	std::array<PlanetCell, 3> all;
	for (const auto& at : corners) {
		const double k = Distance(Direction(at.face, at.i, at.j), c) * radius / reach;
		const double w = 1.0 - k * k;
		// each corner once, from its owner; then the same value in every copy
		const float lowered = float(double(height[at.face][At(at.i, at.j)]) - depth * w * w);
		const int count = Copies(at.face, at.i, at.j, all);
		for (int m = 0; m < count; ++m) height[all[size_t(m)].face][At(all[size_t(m)].i, all[size_t(m)].j)] = lowered;
	}
	if (!corners.empty()) ++terrainRevision_;
	return int(corners.size());
}

uint64_t Planet::StateHash() const {
	Fnv hash;
	for (const auto& face : height) hash.Bytes(face.data(), face.size() * 4);
	for (const auto& face : metal) hash.Bytes(face.data(), face.size());
	for (const auto& face : terrainClass) hash.Bytes(face.data(), face.size());
	return hash.h;
}

}  // namespace commandsim
