// BAR native simulation core (GPL v2 or later).
#include "barsim/planet.h"
#include "barsim/fmath.h"
#include "planet_voxel_flow.h"

#include <set>
#include <map>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <queue>

namespace barsim {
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

double TriangleHeight(double h00, double h10, double h01, double h11, double x, double y) {
	return x + y < 1.0 ? h00 + x * (h10 - h00) + y * (h01 - h00)
	                   : h11 + (1.0 - x) * (h01 - h11) + (1.0 - y) * (h10 - h11);
}

struct Fnv {
	uint64_t h = 1469598103934665603ull;
	void Bytes(const void* p, size_t size) {
		const uint8_t* b = static_cast<const uint8_t*>(p);
		for (size_t k = 0; k < size; ++k) { h ^= b[k]; h *= 1099511628211ull; }
	}
	void Int(int64_t v) { for (int k = 0; k < 8; ++k) { h ^= uint8_t(uint64_t(v) >> (8 * k)); h *= 1099511628211ull; } }
};

}  // namespace

// Radial intersection against an optional authored collision mesh. The BVH is built
// once and shared by copies of the planet. Ties at shared edges use file order.
struct ContactMesh {
	struct Triangle { DVec3 a, b, c, normal; uint32_t index, layers; };
	struct Node {
		DVec3 lo, hi;
		int begin = 0, end = 0, left = -1, right = -1;
	};
	std::vector<Triangle> triangles;
	std::array<std::vector<float>, 6> baseHeight;
	std::vector<Node> nodes;

	int Build(int begin, int end) {
		Node node;
		node.begin = begin;
		node.end = end;
		node.lo = node.hi = triangles[begin].a;
		for (int i = begin; i < end; ++i) {
			const auto& t = triangles[i];
			for (int k = 0; k < 3; ++k) {
				node.lo[k] = std::min({node.lo[k], t.a[k], t.b[k], t.c[k]});
				node.hi[k] = std::max({node.hi[k], t.a[k], t.b[k], t.c[k]});
			}
		}
		const int id = int(nodes.size());
		nodes.push_back(node);
		if (end - begin > 12) {
			const DVec3 extent = Sub(node.hi, node.lo);
			int axis = extent.y > extent.x ? 1 : 0;
			if (extent.z > extent[axis]) axis = 2;
			const int mid = begin + (end - begin) / 2;
			std::nth_element(triangles.begin() + begin, triangles.begin() + mid, triangles.begin() + end,
			                 [axis](const Triangle& a, const Triangle& b) {
			                     return a.a[axis]+a.b[axis]+a.c[axis] < b.a[axis]+b.b[axis]+b.c[axis];
			                 });
			const int left = Build(begin, mid), right = Build(mid, end);
			nodes[id].left = left;
			nodes[id].right = right;
		}
		return id;
	}

	void Hit(int id, DVec3 origin, DVec3 ray, double limit, uint32_t layers, double& farthest, const Triangle*& result) const {
		const Node& node = nodes[id];
		double near = farthest, far = limit;
		for (int k = 0; k < 3; ++k) {
			if (ray[k] == 0) {
				if (node.lo[k] > origin[k] || node.hi[k] < origin[k]) return;
				continue;
			}
			double a = (node.lo[k]-origin[k])/ray[k], b = (node.hi[k]-origin[k])/ray[k];
			if (a > b) std::swap(a, b);
			near = std::max(near, a); far = std::min(far, b);
			if (far < near) return;
		}
		if (node.left >= 0) {
			Hit(node.left, origin, ray, limit, layers, farthest, result);
			Hit(node.right, origin, ray, limit, layers, farthest, result);
			return;
		}
		for (int i = node.begin; i < node.end; ++i) {
			const Triangle& t = triangles[i];
			if (!(layers & t.layers) || Dot(ray, t.normal) <= 0) continue;
			const DVec3 ab = Sub(t.b, t.a), ac = Sub(t.c, t.a);
			const DVec3 p = Cross(ray, ac), offset = Sub(origin, t.a);
			const double det = Dot(ab, p);
			if (det == 0) continue;
			const double u = Dot(offset, p)/det;
			const DVec3 q = Cross(offset, ab);
			const double v = Dot(ray, q)/det;
			if (u < -1e-10 || v < -1e-10 || u + v > 1.0 + 1e-10) continue;
			const double distance = Dot(ac, q)/det;
			if (distance < 0 || distance > limit || distance < farthest || (distance == farthest && result && t.index >= result->index)) continue;
			farthest = distance; result = &t;
		}
	}
};

bool Planet::HasContactAt(DVec3 direction) const {
	if (!contactMesh_ || !(Dot(direction, direction) > 0)) return false;
	if (n > 0) {
		const PlanetCell cell = CellAt(direction);
		const auto& base = contactMesh_->baseHeight[cell.face];
		const auto& current = height[cell.face];
		if (base.size() != current.size() || current.size() != size_t(n + 1) * (n + 1)) return false;
		for (int j = cell.j; j <= cell.j + 1; ++j)
			for (int i = cell.i; i <= cell.i + 1; ++i)
				if (current[At(i,j)] != base[At(i,j)]) return false;
	}
	return true;
}

bool Planet::ContactAt(DVec3 direction, DVec3& normal, double& radialDistance, uint32_t layers) const {
	if (!HasContactAt(direction)) return false;
	const ContactMesh::Triangle* face = nullptr;
	double distance = 0;
	contactMesh_->Hit(0, {}, Unit(direction), std::numeric_limits<double>::infinity(), layers, distance, face);
	if (!face || distance == 0) return false;
	normal = face->normal;
	radialDistance = distance;
	return true;
}

bool Planet::SnapToContact(DVec3 predicted, DVec3 up, float halfSpan, DVec3& placed, DVec3* contactNormal) const {
	if (!(halfSpan > 0) || !HasContactAt(predicted)) return false;
	const auto narrow = [](DVec3 d) { return Vec3{float(d.x), float(d.y), float(d.z)}; };
	const auto wide = [](Vec3 v) { return DVec3{v.x,v.y,v.z}; };
	const Vec3 extent = narrow(up)*halfSpan;
	const Vec3 top = narrow(predicted) + extent, bottom = narrow(predicted) - extent;
	const ContactMesh::Triangle* face = nullptr;
	double distance = 0;
	contactMesh_->Hit(0, wide(bottom), Sub(wide(top),wide(bottom)), 1.0, 9, distance, face);
	if (!face) return false;
	const Vec3 a = narrow(face->a);
	const Vec3 normal = (narrow(face->b)-a).Cross(narrow(face->c)-a);
	const float denominator = (top-bottom).Dot(normal);
	if (denominator == 0) return false;
	const float fraction = (top-a).Dot(normal)/denominator;
	placed = wide(top + (bottom-top)*fraction);
	if (contactNormal) *contactNormal = face->normal;
	return true;
}

bool Planet::AirClearance(DVec3 point, float& clearance) const {
	if (!(airProbeLift > 0) || !HasContactAt(point)) return false;
	const Vec3 pos{float(point.x),float(point.y),float(point.z)};
	const Vec3 up = pos * (1.0f/std::sqrt(pos.SqLength()));
	const Vec3 top = pos + up*airProbeLift, end = up*airProbeEndRadius;
	const auto wide = [](Vec3 v) { return DVec3{v.x,v.y,v.z}; };
	const ContactMesh::Triangle* face = nullptr;
	double distance = 0;
	contactMesh_->Hit(0,wide(end),Sub(wide(top),wide(end)),1.0,15,distance,face);
	if (!face) return false;
	const auto narrow = [](DVec3 v) { return Vec3{float(v.x),float(v.y),float(v.z)}; };
	const Vec3 a = narrow(face->a);
	const Vec3 normal = (narrow(face->b)-a).Cross(narrow(face->c)-a);
	const Vec3 segment = top-end;
	const float divisor = segment.Dot(normal);
	if (divisor == 0) return false;
	const float fraction = (top-a).Dot(normal)/divisor;
	clearance = std::sqrt(segment.SqLength())*fraction-airProbeLift;
	return true;
}

bool Planet::LoadNavigationVoxels(const uint8_t* data, size_t size, std::string& error,
                                 const uint8_t* sectors, size_t sectorSize) {
	if (!size && sectorSize) { error = "sectors require a voxel graph"; return false; }
	if (!size) { navigation_.reset(); navigationHash_ = 0; flowFields_.clear(); return true; }
	auto graph = std::make_shared<PlanetVoxelGraph>();
	if (!graph->Read(data,size)) { error = "invalid planet navigation voxels"; return false; }
	Fnv hash;
	hash.Bytes(data,size);
	if (sectorSize) {
		if (!graph->ReadSectors(sectors,sectorSize)) { error = "invalid planet navigation sectors"; return false; }
		hash.Bytes(sectors,sectorSize);
	}
	navigation_ = std::move(graph);
	navigationHash_ = hash.h;
	flowFields_.clear();
	return true;
}

bool Planet::FlowDirection(uint32_t movement, DVec3 point, DVec3 goal, DVec3& heading) const {
	if (!navigation_ || movement != navigation_->movement || (contactMesh_ && !HasContactAt(point))) return false;
	const int source = navigation_->At(point), destination = navigation_->At(goal);
	if (source < 0 || destination < 0 || source == destination) return false;
	const auto& regions = navigation_->regions;
	uint32_t region = 0;
	if (!regions.empty()) region = (uint32_t(regions[source].first)<<16) | regions[source].second;
	const DVec3 order = regions.empty() ? DVec3{} : goal;
	auto it = std::find_if(flowFields_.begin(),flowFields_.end(),[&](const FlowField& f) {
		return f.goal == destination && f.sourceRegion == region &&
		       f.order.x == order.x && f.order.y == order.y && f.order.z == order.z;
	});
	if (it == flowFields_.end()) {
		if (flowFields_.size() == 4) flowFields_.erase(flowFields_.begin());
		auto allowed = navigation_->Corridor(source,destination,order);
		flowFields_.push_back({destination,region,order,navigation_->Integrate(destination,allowed)});
		it = std::prev(flowFields_.end());
	}
	return navigation_->Direction(source,it->cost,heading);
}

bool Planet::LoadContactTriangles(const uint8_t* data, size_t size, std::string& error) {
	if (!size) { contactMesh_.reset(); triangleHash_ = 0; return true; }
	uint32_t count = 0;
	if (size >= 12) std::memcpy(&count, data+8, sizeof(count));
	const bool layered = size >= 12 && std::memcmp(data,"CEPTRI02",8) == 0;
	const size_t stride = layered ? 52 : 48;
	if (size < 12 || (!layered && std::memcmp(data, "CEPTRI01", 8)) || !count || count > 4000000 || size != 12 + size_t(count)*stride) {
		error = "invalid planet contact triangles"; return false;
	}
	auto mesh = std::make_shared<ContactMesh>();
	mesh->triangles.reserve(count);
	mesh->baseHeight = height;
	for (uint32_t i = 0; i < count; ++i) {
		float words[12];
		const auto record = data + 12 + stride*i;
		uint32_t layers = 9;
		if (layered) std::memcpy(&layers,record+48,4);
		if (!layers || (layers & ~15u)) { error = "invalid contact triangle layers"; return false; }
		std::memcpy(words, record, 48);
		for (float f : words) if (!std::isfinite(f)) { error = "nonfinite planet contact triangle"; return false; }
		const auto v = [&](int k) { return DVec3{words[k], words[k+1], words[k+2]}; };
		const DVec3 n = v(9);
		if (!(std::fabs(Dot(n,n) - 1) < 0.01)) { error = "invalid planet contact normal"; return false; }
		mesh->triangles.push_back({v(0), v(3), v(6), n, i, layers});
	}
	mesh->Build(0, int(count));
	Fnv hash;
	hash.Bytes(data, size);
	contactMesh_ = std::move(mesh); triangleHash_ = hash.h;
	return true;
}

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
	if (!take(magic, 8) || std::memcmp(magic, "BARPLAN1", 8) != 0) { error = "not a planet dump"; return false; }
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
	minimumGroundRadius = 0;
	if (size - at >= 8 && std::memcmp(data + at, "CEPFLO01", 8) == 0) {
		at += 8;
		if (!take(&minimumGroundRadius, 8) || !(minimumGroundRadius > 0) || !std::isfinite(minimumGroundRadius)) {
			error = "invalid minimum ground radius"; return false;
		}
	}
	airProbeLift = airProbeEndRadius = 0;
	if (size-at >= 8 && std::memcmp(data+at,"CEPAIR01",8) == 0) {
		at += 8;
		if (!take(&airProbeLift,4) || !take(&airProbeEndRadius,4) || !(airProbeLift > 0 && airProbeEndRadius > 0) ||
		    !std::isfinite(airProbeLift) || !std::isfinite(airProbeEndRadius)) { error = "invalid aircraft placement probe"; return false; }
	}
	size_t navBytes = 0;
	if (size-at >= 24 && std::memcmp(data+at,"CEPNAV01",8)==0) {
		uint32_t count; std::memcpy(&count,data+at+8,4);
		navBytes = 24+size_t(count)*12;
		if (navBytes > size-at) { error = "truncated planet navigation graph"; return false; }
	}
	const auto* voxels = data+at;
	at += navBytes;
	const size_t sectorSize = PlanetVoxelGraph::SectorBytes(data+at,size-at);
	if (!LoadNavigationVoxels(voxels,navBytes,error,data+at,sectorSize)) return false;
	at += sectorSize;
	size_t triBytes = 0;
	const bool layered = size-at >= 12 && std::memcmp(data+at,"CEPTRI02",8) == 0;
	if (size - at >= 12 && (layered || std::memcmp(data + at, "CEPTRI01", 8) == 0)) {
		uint32_t count;
		std::memcpy(&count, data + at + 8, 4);
		triBytes = 12 + size_t(count)*(layered ? 52 : 48);
		if (triBytes > size - at) { error = "truncated planet collision mesh"; return false; }
	}
	if (!LoadContactTriangles(data + at, triBytes, error)) return false;
	if (!LoadContactDetail(data + at + triBytes, size - at - triBytes, error)) return false;
	if (!SeamsAgree()) { error = "planet seams disagree"; return false; }
	error.clear();
	return true;
}

bool Planet::LoadContactDetail(const uint8_t* data, size_t size, std::string& error) {
	constexpr size_t record = 3 * sizeof(int32_t) + sizeof(DetailOffsets);
	if (size != 0 && (size < 8 + record || std::memcmp(data, "CEHDT001", 8) != 0 ||
	    (size - 8) % record != 0 || (size - 8) / record > size_t(6) * n * n)) {
		error = "invalid planet contact detail";
		return false;
	}
	std::map<int, DetailCell> parsed;
	for (size_t at = 8; at < size; at += record) {
		int32_t cell[3];
		std::memcpy(cell, data + at, sizeof(cell));
		const int face = cell[0], i = cell[1], j = cell[2];
		if (face < 0 || face >= 6 || i < 0 || i >= n || j < 0 || j >= n) {
			error = "contact cell outside planet";
			return false;
		}
		if (height[face].size() != size_t(n + 1) * size_t(n + 1)) {
			error = "load base heights before contact detail";
			return false;
		}
		const int key = (face * n + j) * n + i;
		if (!parsed.empty() && key <= parsed.rbegin()->first) {
			error = "contact cells must be unique and sorted";
			return false;
		}
		auto& patch = parsed[key];
		auto& offsets = patch.offsets;
		std::memcpy(offsets.data(), data + at + sizeof(cell), sizeof(offsets));
		for (float offset : offsets) if (!std::isfinite(offset)) {
			error = "nonfinite contact height";
			return false;
		}
		const auto& h = height[face];
		patch.base = {h[At(i, j)], h[At(i + 1, j)], h[At(i, j + 1)], h[At(i + 1, j + 1)]};
		for (int k = 0; k <= DetailSide; ++k) {
			patch.x[k] = Warp((2.0 * (i + double(k) / DetailSide) - n) / n);
			patch.y[k] = Warp((2.0 * (j + double(k) / DetailSide) - n) / n);
		}
		for (int v = 0; v <= DetailSide; ++v) for (int u = 0; u <= DetailSide; ++u) {
			const auto& base = patch.base;
			const double coarse = TriangleHeight(base[0], base[1], base[2], base[3], double(u) / DetailSide, double(v) / DetailSide);
			const bool inside = u > 0 && u < DetailSide && v > 0 && v < DetailSide;
			const double radial = radius + coarse + (inside ? offsets[(v - 1) * (DetailSide - 1) + u - 1] : 0.0);
			if (!(radial > 0.0)) { error = "contact at or below planet center"; return false; }
			patch.inverseDepth[v * (DetailSide + 1) + u] = std::sqrt(1.0 + patch.x[u] * patch.x[u] + patch.y[v] * patch.y[v]) / radial;
		}
	}
	Fnv hash;
	hash.Bytes(data, size);
	contactDetailHash_ = size ? hash.h : 0;
	contactDetail_ = std::move(parsed);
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
	const double base = TriangleHeight(h00, h10, h01, h11, fx, fy);
	if (contactDetail_.empty()) return base;
	const auto cell = contactDetail_.find((p.face * n + j) * n + i);
	if (cell == contactDetail_.end()) return base;
	const double x = fx * DetailSide, y = fy * DetailSide;
	const int a = std::clamp(int(x), 0, DetailSide - 1), b = std::clamp(int(y), 0, DetailSide - 1);
	const DetailCell& patch = cell->second;
	const auto offset = [&](int u, int v) -> double {
		if (u == 0 || v == 0 || u == DetailSide || v == DetailSide) return 0.0;
		return patch.offsets[(v - 1) * (DetailSide - 1) + u - 1];
	};
	const double u = x - a, v = y - b;
	const double low = (1.0 - u) * offset(a, b) + u * offset(a + 1, b);
	const double high = (1.0 - u) * offset(a, b + 1) + u * offset(a + 1, b + 1);
	const double linear = (1.0 - v) * low + v * high;
	// In cube-face coordinates, reciprocal face depth is affine on a planar facet.
	const Axes& axes = AXES[p.face];
	const double depth = std::fabs(direction[axes.w]);
	const double tx = (direction[axes.u] / depth - patch.x[a]) / (patch.x[a + 1] - patch.x[a]);
	const double ty = (direction[axes.v] / depth - patch.y[b]) / (patch.y[b + 1] - patch.y[b]);
	const int node = b * (DetailSide + 1) + a;
	const double* inv = patch.inverseDepth.data() + node;
	const double top = (1.0 - tx) * inv[0] + tx * inv[1];
	const double bottom = (1.0 - tx) * inv[DetailSide + 1] + tx * inv[DetailSide + 2];
	const double radial = (std::sqrt(Dot(direction, direction)) / depth) / ((1.0 - ty) * top + ty * bottom);
	const auto& h0 = patch.base;
	const double correction = radial - radius - TriangleHeight(h0[0], h0[1], h0[2], h0[3], fx, fy);
	// Fade to the shared coarse edge; deformation remains in the live base height.
	const double weight = std::clamp(std::min({x, y, DetailSide - x, DetailSide - y}), 0.0, 1.0);
	return base + linear + weight * (correction - linear);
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
			std::fill_n(cache.open.begin() + (std::ptrdiff_t(face) * n + j) * n + left, S, int8_t(-1));
		if (!cache.built.empty()) {
			cache.built[size_t(block)] = 0;
			cache.region[size_t(block)].clear();
		}
	}
}

PlanetRoute Planet::FindRouteFast(const DVec3& from, const DVec3& to, const PlanetMoveRules& rules, PlanetPathCache& cache, PlanetRouteScratch* scratch) const {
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
	PlanetRouteScratch local;
	if (!scratch) scratch = &local;
	auto& slots = scratch->slots;
	slots.assign(size_t(blocks), -1);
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
	return Search(from, to, rules, cache.open, &slots, count, *scratch);
}

PlanetRoute Planet::FindRoute(const DVec3& from, const DVec3& to, const PlanetMoveRules& rules, std::vector<int8_t>* cache) const {
	std::vector<int8_t> local;
	if (cache == nullptr) cache = &local;
	if (cache->size() != size_t(6 * n * n)) cache->assign(size_t(6 * n * n), -1);
	PlanetRouteScratch scratch;
	return Search(from, to, rules, *cache, nullptr, 0, scratch);
}

// `slots`: the blocks of 16 x 16 cells that may be walked, each with its number; null: all.
PlanetRoute Planet::Search(const DVec3& from, const DVec3& to, const PlanetMoveRules& rules, std::vector<int8_t>& open, const std::vector<int>* slots, int slotCount, PlanetRouteScratch& scratch) const {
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
	auto& best = scratch.best;
	auto& parent = scratch.parent;
	best.assign(kept, INT64_MAX);
	parent.assign(kept, -1);
	using Entry = std::pair<int64_t, int>;
	std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
	best[index(start)] = 0;
	queue.push({left(start), start});
	auto& done = scratch.done;
	done.assign(kept, 0);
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
	return int(corners.size());
}

uint64_t Planet::ContactDetailHash() const {
	uint64_t value = contactDetailHash_ ^ triangleHash_ ^ navigationHash_;
	if (airProbeLift > 0) {
		Fnv hash;
		hash.Bytes(&value,sizeof(value));
		hash.Bytes(&airProbeLift,sizeof(airProbeLift)); hash.Bytes(&airProbeEndRadius,sizeof(airProbeEndRadius));
		value = hash.h;
	}
	if (minimumGroundRadius > 0) {
		Fnv hash;
		hash.Bytes(&value,sizeof(value));
		hash.Bytes(&minimumGroundRadius,sizeof(minimumGroundRadius));
		value = hash.h;
	}
	return value;
}

uint64_t Planet::StateHash() const {
	Fnv hash;
	for (const auto& face : height) hash.Bytes(face.data(), face.size() * 4);
	for (const auto& face : metal) hash.Bytes(face.data(), face.size());
	for (const auto& face : terrainClass) hash.Bytes(face.data(), face.size());
	if (navigationHash_) hash.Bytes(&navigationHash_,sizeof(navigationHash_));
	if (airProbeLift > 0) {
		hash.Bytes(&airProbeLift,sizeof(airProbeLift)); hash.Bytes(&airProbeEndRadius,sizeof(airProbeEndRadius));
	}
	if (minimumGroundRadius > 0) hash.Bytes(&minimumGroundRadius,sizeof(minimumGroundRadius));
	if (triangleHash_) hash.Bytes(&triangleHash_, sizeof(triangleHash_));
	if (!contactDetail_.empty()) hash.Bytes(&contactDetailHash_, sizeof(contactDetailHash_));
	return hash.h;
}

}  // namespace barsim
