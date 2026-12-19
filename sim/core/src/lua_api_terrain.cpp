// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
// Ported from Recoil 2026.06.08, which is GPL v2 or later.
//
// Lane L (SIM-LUA): the core side of what the synced Lua API of sim/lua asks
// for (terrain): the original heightmap (CReadMap::SetOriginalHeight), the
// smooth mesh's samples, terrain types (CMapInfo::terrainTypes and the type
// map), the building mask map (Sim/Misc/BuildingMaskMap), Lua's LoadWind and
// CGround::LineGroundWaterCol. Nothing here runs unless Lua calls it; what it
// changes reaches the state hash through heightMapEdits_ (the smooth mesh
// through its own digest), so a match without such calls hashes as before.
#include "barsim/sim.h"

#include <algorithm>
#include <limits>

namespace barsim {

void Sim::LuaTerrainEdit(uint64_t a, uint64_t b) {
	heightMapEdits_ = (heightMapEdits_ ^ a) * 1099511628211ull;
	heightMapEdits_ = (heightMapEdits_ ^ b) * 1099511628211ull;
}

// CReadMap::SetOriginalHeight / AddOriginalHeight (SetHeightValue: h * add + v;
// the change sets hmUpdated as a change of the current heights does)
void Sim::LuaSetOriginalHeight(int idx, float height, bool add) {
	if (map_.originalCorner.empty()) map_.originalCorner = map_.corner;
	if (mapFileCorner_.empty()) mapFileCorner_ = map_.originalCorner;
	float& heightRef = map_.originalCorner[size_t(idx)];
	const float newHeight = heightRef * float(add ? 1 : 0) + height;
	if (newHeight != heightRef) {
		heightMapUpdated_ = true;
		LuaTerrainEdit(0x6f726967ull ^ (uint64_t(uint32_t(idx)) << 8), uint64_t(HashBits(newHeight)));
	}
	heightRef = newHeight;
}

float Sim::MapFileCornerHeight(int idx) const {
	const std::vector<float>& hm = !mapFileCorner_.empty() ? mapFileCorner_ : (map_.originalCorner.empty() ? map_.corner : map_.originalCorner);
	return hm[size_t(idx)];
}

// CGround::GetOrigHeight: InterpolateCornerHeight on the original heightmap
float Sim::GroundOrigHeight(float x, float z) const {
	const std::vector<float>& hm = map_.originalCorner.empty() ? map_.corner : map_.originalCorner;
	x = Clamp((x == x) ? x : 0.0f, 0.0f, map_.MaxX()) / float(SQUARE_SIZE);
	z = Clamp((z == z) ? z : 0.0f, 0.0f, map_.MaxZ()) / float(SQUARE_SIZE);
	const int ix = int(x);
	const int iz = int(z);
	const int mapxp1 = map_.mapx + 1;
	const size_t hs = size_t(ix) + size_t(iz) * size_t(mapxp1);
	const float dx = x - float(ix);
	const float dz = z - float(iz);
	if (dx + dz < 1.0f) {
		const float h00 = hm[hs];
		const float h10 = hm[hs + 1];
		const float h01 = hm[hs + size_t(mapxp1)];
		return h00 + dx * (h10 - h00) + dz * (h01 - h00);
	}
	const float h10 = hm[hs + 1];
	const float h01 = hm[hs + size_t(mapxp1)];
	const float h11 = hm[hs + 1 + size_t(mapxp1)];
	return h11 + (1.0f - dx) * (h01 - h11) + (1.0f - dz) * (h10 - h11);
}

bool Sim::LuaSetSmoothMeshHeight(int idx, float height, bool add) {
	if (!smoothGround_.Valid() || idx < 0 || idx >= smoothGround_.GetMaxX() * smoothGround_.GetMaxY()) return false;
	if (add) smoothGround_.AddHeight(idx, height); else smoothGround_.SetHeight(idx, height);
	return true;
}

void Sim::LuaRebuildSmoothMesh() {
	if (smoothGround_.Valid()) smoothGround_.MakeSmoothMesh();
}

// LuaSyncedCtrl::SetMapSquareTerrainType: the caller has checked the square
int Sim::LuaSetSquareTerrainType(int hx, int hz, int type) {
	const int tx = hx >> 1;
	const int tz = hz >> 1;
	if (map_.typeMap.empty()) map_.typeMap.assign(size_t(map_.hmapx) * size_t(map_.hmapy), 0);
	uint8_t& cell = map_.typeMap[size_t(tz * map_.hmapx + tx)];
	const int ott = cell;
	const int ntt = std::max(0, std::min(type, int(map_.terrainTypes.size()) - 1));
	if (ntt != ott) LuaTerrainEdit(0x74747970ull ^ (uint64_t(uint32_t(tz * map_.hmapx + tx)) << 8), uint64_t(ntt));
	cell = uint8_t(ntt);
	pathLayers_.TerrainChange(hx, hz, hx + 1, hz + 1);
	return ott;
}

// LuaSyncedCtrl::SetTerrainTypeData with CBasicMapDamage::TerrainTypeHardnessChanged
// and TerrainTypeSpeedModChanged
bool Sim::LuaSetTerrainTypeData(int tti, const TerrainTypeData& d) {
	if (tti < 0 || tti >= int(map_.terrainTypes.size())) return false;
	TerrainType& tt = map_.terrainTypes[size_t(tti)];
	const TerrainType ctt = tt;
	bool speedChanged = false, hardnessChanged = false;
	if (d.tankSpeed != nullptr) speedChanged |= (ctt.tankSpeed != (tt.tankSpeed = *d.tankSpeed));
	if (d.kbotSpeed != nullptr) speedChanged |= (ctt.kbotSpeed != (tt.kbotSpeed = *d.kbotSpeed));
	if (d.hoverSpeed != nullptr) speedChanged |= (ctt.hoverSpeed != (tt.hoverSpeed = *d.hoverSpeed));
	if (d.shipSpeed != nullptr) speedChanged |= (ctt.shipSpeed != (tt.shipSpeed = *d.shipSpeed));
	if (d.hardness != nullptr) hardnessChanged |= (ctt.hardness != (tt.hardness = *d.hardness));
	if (d.receiveTracks != nullptr) terrainTypeTracks_[tti] = *d.receiveTracks;
	if (d.name != nullptr) terrainTypeNames_[tti] = *d.name;

	if (speedChanged || hardnessChanged) {
		LuaTerrainEdit(0x74746461ull ^ (uint64_t(uint32_t(tti)) << 8),
		               (uint64_t(HashBits(tt.tankSpeed)) * 31 + HashBits(tt.kbotSpeed)) * 31 + HashBits(tt.hoverSpeed));
		LuaTerrainEdit(uint64_t(HashBits(tt.shipSpeed)), uint64_t(HashBits(tt.hardness)));
	}
	// hardness changes do not require repathing
	if (hardnessChanged && mapDamageReady_) {
		rawHardness_[size_t(tti)] = mapHardness_ * std::max(0.001f, tt.hardness);
		invHardness_[size_t(tti)] = 1.0f / rawHardness_[size_t(tti)];
	}
	if (speedChanged && !map_.typeMap.empty()) {
		// update all map-squares that reference this terrain-type (slow)
		for (int tz = 0; tz < map_.hmapy; tz++) {
			for (int tx = 0; tx < map_.hmapx; tx++) {
				if (map_.typeMap[size_t(tz * map_.hmapx + tx)] != tti) continue;
				pathLayers_.TerrainChange((tx << 1), (tz << 1), (tx << 1) + 1, (tz << 1) + 1);
			}
		}
	}
	return true;
}

std::string Sim::TerrainTypeName(int tti) const {
	const auto it = terrainTypeNames_.find(tti);
	return (it != terrainTypeNames_.end()) ? it->second : std::string();
}

bool Sim::TerrainTypeReceiveTracks(int tti) const {
	const auto it = terrainTypeTracks_.find(tti);
	return (it != terrainTypeTracks_.end()) ? it->second : true;
}

// BuildingMaskMap::SetTileMask (CheckBounds: x < hmapx, z < hmapy, unsigned)
bool Sim::SetSquareBuildingMask(int x, int z, uint16_t mask) {
	if (unsigned(x) >= unsigned(map_.hmapx) || unsigned(z) >= unsigned(map_.hmapy)) return false;
	if (buildingMask_.empty()) {
		if (mask == 1) return true;
		buildingMask_.assign(size_t(map_.hmapx) * size_t(map_.hmapy), uint16_t(1));
	}
	uint16_t& cell = buildingMask_[size_t(x + z * map_.hmapx)];
	if (cell != mask) LuaTerrainEdit(0x6d61736bull ^ (uint64_t(uint32_t(x + z * map_.hmapx)) << 8), uint64_t(mask));
	cell = mask;
	return true;
}

uint16_t Sim::SquareBuildingMask(int x, int z) const {
	if (buildingMask_.empty() || unsigned(x) >= unsigned(map_.hmapx) || unsigned(z) >= unsigned(map_.hmapy)) return 1;
	return buildingMask_[size_t(x + z * map_.hmapx)];
}

// EnvResourceHandler::LoadWind
void Sim::LuaLoadWind(float minStrength, float maxStrength) {
	env_.minWindStrength = std::min(minStrength, maxStrength);
	env_.maxWindStrength = std::max(minStrength, maxStrength);

	// generate initial wind direction
	float strength = 0.0f;
	do {
		env_.curWindDir.x = rng_.NextFloat();
		env_.curWindDir.z = rng_.NextFloat();
		// LengthNormalize2D
		env_.curWindDir.y = 0.0f;
		strength = env_.curWindDir.Length();
		if (strength > 1e-12f) env_.curWindDir = env_.curWindDir * (1.0f / strength);
	} while (strength == 0.0f);

	// GetAverageWindStrength
	env_.curWindVec = env_.curWindDir * ((env_.minWindStrength + env_.maxWindStrength) * 0.5f);
	env_.oldWindVec = env_.curWindVec;
}

// CGround::LineGroundWaterCol with LineGroundCol(pos, dir, len) and LinePlaneCol
// (CGround::GetWaterLevel is 0)
float Sim::LineGroundWaterCol(const Vec3& pos, const Vec3& dir, float len, bool testWater) const {
	const float terraDist = LineGroundCol(pos, pos + dir * std::max(len, 0.0f));
	if (!testWater) return terraDist;

	float waterDist;
	{
		constexpr float hgt = 0.0f;
		const Vec3 end = pos + dir * std::max(len, 0.0f);
		if (pos.y < hgt || end.y > hgt) waterDist = -1.0f;
		else if (dir.y >= 0.0f) waterDist = std::numeric_limits<float>::max();
		else waterDist = (pos.y - hgt) / -dir.y;
	}
	if (waterDist < 0.0f) return terraDist;

	const Vec3 end = pos + dir * waterDist;
	if (end.x < 0.0f || end.x > map_.MaxX()) return terraDist;
	if (end.z < 0.0f || end.z > map_.MaxZ()) return terraDist;
	if (terraDist < 0.0f) return waterDist;
	return std::min(terraDist, waterDist);
}

}  // namespace barsim
