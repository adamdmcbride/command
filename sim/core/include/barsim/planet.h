// BAR native simulation core (GPL v2 or later).
//
// A spherical map's surface: where things are, how high, how steep, how much
// metal, what may be built, which way to drive, and craters. Independent of the
// flat Map; units do not move on it yet. The projection, the seam rule and the
// interpolation are those of tools/mapbundle/sphere.py (docs/COMMAND_MAP_BUNDLE_V1.md):
// only + - * / and sqrt on doubles, so every IEEE machine agrees.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace barsim {

struct ContactMesh;
struct PlanetVoxelGraph;

struct DVec3 {
	double x = 0.0, y = 0.0, z = 0.0;
	double& operator[](int k) { return k == 0 ? x : (k == 1 ? y : z); }
	double operator[](int k) const { return k == 0 ? x : (k == 1 ? y : z); }
};

struct PlanetPlace { int face = 0; double i = 0.0, j = 0.0; };   // fractional corner coordinates
struct PlanetCell { int face = 0, i = 0, j = 0; };

struct PlanetBridge {
	std::string id;
	double width = 0.0;
	std::vector<DVec3> points;        // unit directions from one end to the other
	std::vector<double> altitude;     // of the deck, above the radius
};

struct PlanetMoveRules {
	double minWaterDepth = -1e30;     // ships need some
	double maxSlope = 0.3;            // 1 - cos of the steepest ground
	double maxWaterDepth = 20.0;
	double height = 0.0;              // what must fit under a bridge
};

// What is known of the ground under one set of rules: cells' passability, and which of them
// hang together inside each block of 16 x 16 cells. Made as it is asked for; the answers do
// not depend on the order of asking. Planet::Forget drops what a crater has changed.
struct PlanetPathCache {
	static constexpr int SIDE = 16;
	std::vector<int8_t> open;                       // 6 n^2: -1 unknown
	std::vector<uint8_t> built;                     // a block
	std::vector<std::vector<uint8_t>> region;       // per block: 256 cells' region, 0 none
	std::vector<uint8_t> regions;                   // per block: how many
};

// Reused by a single route search at a time. All visited state resets for each search.
struct PlanetRouteScratch {
	std::vector<int> slots, parent;
	std::vector<int64_t> best;
	std::vector<char> done;
};

struct PlanetRoute {
	bool found = false;
	int64_t cost = 0;                 // millielmos
	std::vector<DVec3> points;        // unit directions
	std::vector<double> decks;        // per point: the deck's altitude, or -1e30 on the ground
	std::vector<std::string> bridges; // crossed, in order
	uint64_t hash = 0;                // of the node sequence
};

struct PlanetPlacement { bool ok = false; double slope = 0.0, waterDepth = 0.0; bool blockedClass = false; };

class Planet {
public:
	int n = 0;                        // cells along a face
	double radius = 0.0, water = 0.0, minimumGroundRadius = 0.0;
	float airProbeLift = 0, airProbeEndRadius = 0;
	float metalScale = 1.0f;
	std::array<std::vector<float>, 6> height;       // (n+1)^2, rows j, columns i
	std::array<std::vector<uint8_t>, 6> metal;      // (n/2)^2
	std::array<std::vector<uint8_t>, 6> terrainClass;
	std::array<uint8_t, 256> classBlocked{};
	std::vector<PlanetBridge> bridges;

	// The raw dump tools/mapbundle/dump_raw.py writes of a bundle.
	bool LoadRaw(const uint8_t* data, size_t size, std::string& error);

	DVec3 Direction(int face, double i, double j) const;
	PlanetPlace Locate(const DVec3& direction) const;
	// Optional subcell offsets on a 16 by 16 collision grid. The edge offsets are zero,
	// so neighboring cells join and crater changes to the base heights still apply.
	bool LoadContactDetail(const uint8_t* data, size_t size, std::string& error);
	bool LoadNavigationVoxels(const uint8_t* data, size_t size, std::string& error,
	                          const uint8_t* sectors = nullptr, size_t sectorSize = 0);
	bool HasNavigation() const { return bool(navigation_); }
	bool FlowDirection(uint32_t movement, DVec3 point, DVec3 goal, DVec3& heading) const;
	bool LoadContactTriangles(const uint8_t* data, size_t size, std::string& error);
	bool ContactAt(DVec3 direction, DVec3& normal, double& radialDistance, uint32_t layers = 9) const;
	bool AirClearance(DVec3 point, float& clearance) const;
	bool SnapToContact(DVec3 predicted, DVec3 up, float halfSpan, DVec3& placed, DVec3* contactNormal = nullptr) const;
	uint64_t ContactDetailHash() const;
	double HeightAt(const DVec3& direction) const;
	DVec3 CellNormal(const PlanetCell& cell) const;
	double CellSlope(const PlanetCell& cell) const;
	// Corner identity: every stored copy of it, its owner first.
	int Copies(int face, int i, int j, std::array<PlanetCell, 3>& out) const;
	// True when every shared corner holds one value.
	bool SeamsAgree() const;
	// The cell across an edge (dir 0 -i, 1 +i, 2 -j, 3 +j), on whatever face it is.
	PlanetCell Neighbor(const PlanetCell& cell, int dir) const;

	double MetalAround(const DVec3& direction, double reach) const;
	PlanetPlacement CanBuild(const DVec3& direction, double reach, double maxSlope, double maxWaterDepth) const;
	// `cache`: what is known of the cells' passability under these rules (6 n^2 entries, -1
	// unknown); the caller drops it when the ground changes.
	PlanetRoute FindRoute(const DVec3& from, const DVec3& to, const PlanetMoveRules& rules, std::vector<int8_t>* cache = nullptr) const;
	// The same question in two steps: regions first (so that "no way" is certain and quick),
	// then the cells of the blocks those lie in. Found exactly when FindRoute finds one; the
	// way may be a little longer.
	PlanetRoute FindRouteFast(const DVec3& from, const DVec3& to, const PlanetMoveRules& rules, PlanetPathCache& cache, PlanetRouteScratch* scratch = nullptr) const;
	void Forget(PlanetPathCache& cache, const DVec3& center, double reach) const;
	bool PassableCached(const PlanetCell& cell, const PlanetMoveRules& rules, PlanetPathCache& cache) const;
	bool Passable(const PlanetCell& cell, const PlanetMoveRules& rules) const;
	PlanetCell CellAt(const DVec3& direction) const;
	// Lowers the ground by depth * (1 - (d/r)^2)^2; returns the corners changed.
	int Crater(const DVec3& center, double reach, double depth);
	uint64_t StateHash() const;

private:
	std::shared_ptr<const PlanetVoxelGraph> navigation_;
	struct FlowField {
		int goal;
		uint32_t sourceRegion;
		DVec3 order;
		std::vector<float> cost;
	};
	mutable std::vector<FlowField> flowFields_;
	uint64_t navigationHash_ = 0;
	bool HasContactAt(DVec3 direction) const;
	static constexpr int DetailSide = 16;
	using DetailOffsets = std::array<float, (DetailSide - 1) * (DetailSide - 1)>;
	struct DetailCell {
		DetailOffsets offsets;
		std::array<double, 4> base;
		std::array<double, DetailSide + 1> x, y;
		std::array<double, (DetailSide + 1) * (DetailSide + 1)> inverseDepth;
	};
	std::map<int, DetailCell> contactDetail_;
	std::shared_ptr<const ContactMesh> contactMesh_;
	uint64_t triangleHash_ = 0;
	uint64_t contactDetailHash_ = 0;
	const std::vector<uint8_t>& RegionsOf(int block, const PlanetMoveRules& rules, PlanetPathCache& cache) const;
	PlanetRoute Search(const DVec3& from, const DVec3& to, const PlanetMoveRules& rules, std::vector<int8_t>& open, const std::vector<int>* slots, int slotCount, PlanetRouteScratch& scratch) const;
	template <class F> void BlocksWithin(const DVec3& center, double reach, int cells, F&& visit) const;
	void CornersWithin(const DVec3& center, double reach, std::vector<PlanetCell>& out) const;
	DVec3 CellCenter(const PlanetCell& cell) const { return Direction(cell.face, cell.i + 0.5, cell.j + 0.5); }
	size_t At(int i, int j) const { return size_t(j) * size_t(n + 1) + size_t(i); }
};

}  // namespace barsim
