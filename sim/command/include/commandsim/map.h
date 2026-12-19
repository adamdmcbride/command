// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Terrain: corner heightmap plus the derived maps movement reads (max height
// per square, half-resolution slope, flat square normals, terrain types).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "commandsim/fmath.h"

namespace commandsim {

// Per-terrain-type speed multipliers (mapinfo.lua terrainTypes[n].moveSpeeds).
struct TerrainType {
	float tankSpeed = 1.0f;
	float kbotSpeed = 1.0f;
	float hoverSpeed = 1.0f;
	float shipSpeed = 1.0f;
	float hardness = 1.0f;        // mapinfo terrainTypes[i].hardness: how hard explosions find it to dig
};

class Map {
public:
	int mapx = 0, mapy = 0;       // size in squares
	int hmapx = 0, hmapy = 0;     // half resolution (slope and type maps)

	std::vector<float> corner;    // (mapx+1) * (mapy+1) vertex heights
	// The heights the map started with (Recoil's original heightmap); empty
	// until Rebuild(). Terraforming costs and build heights read both.
	std::vector<float> originalCorner;
	// y of the two triangle normals per square, kept for partial slope updates
	std::vector<float> faceNormalY;
	// CReadMap::faceNormalsSynced: both triangle normals per square as of the
	// last UpdateHeightMapSynced (a crater lowers the corners at once, the
	// normals follow when it is done); what LineGroundCol tests against
	std::vector<Vec3> faceNormal;
	// lowest and highest corner at load (Recoil's height bounds; build heights
	// are clamped against them)
	float currMinHeight = 0.0f, currMaxHeight = 0.0f;
	std::vector<float> center;    // mapx * mapy
	std::vector<float> maxHeight; // mapx * mapy, highest corner of each square
	std::vector<float> slope;     // hmapx * hmapy, 0 = flat .. 1 = vertical
	std::vector<Vec3> normal;     // mapx * mapy, unit square normal
	std::vector<float> normal2Dx; // mapx * mapy, the same normal flattened to xz
	std::vector<float> normal2Dz;
	std::vector<uint8_t> typeMap; // hmapx * hmapy, index into terrainTypes
	std::array<TerrainType, 256> terrainTypes{};
	float waterDamage = 0.0f;     // mapinfo water.damage
	// mapinfo gravity in elmos per second squared (Game.gravity; the engine's
	// default is 130). Features fall by -gravity / 30^2 per frame squared.
	float gravity = 130.0f;

	// Flat test terrain.
	static Map Flat(int mapx, int mapy, float height);
	// Terrain from explicit corner heights, (mapx+1)*(mapy+1) values, row-major.
	static bool FromCorners(int mapx, int mapy, std::vector<float> corners, Map& out, std::string& error);
	// Reads the height and type maps from a Spring .smf file image. The two
	// overrides, when non-null, replace the header's min/max height the way
	// mapinfo.lua's smf.minheight / smf.maxheight do.
	static bool FromSMF(const uint8_t* data, size_t size, const float* minHeightOverride,
	                    const float* maxHeightOverride, Map& out, std::string& error);

	// Recomputes every derived map; call after editing `corner`. The heights
	// then also count as the map's original ones.
	void Rebuild();
	// CReadMap::UpdateHeightMapSynced: recomputes the derived maps around a
	// rectangle of squares whose corners changed (terraforming). Until this is
	// called only HeightReal() sees a changed corner, as in Recoil.
	void UpdateHeightMapSynced(int x1, int z1, int x2, int z2);

	bool Valid() const { return mapx > 0 && mapy > 0; }
	float MaxX() const { return float(mapx * SQUARE_SIZE - 1); }
	float MaxZ() const { return float(mapy * SQUARE_SIZE - 1); }
	bool SquareInMap(int sx, int sz) const { return sx >= 0 && sz >= 0 && sx < mapx && sz < mapy; }

	// Ground height at a world position, interpolated on the two triangles of
	// the containing square (not bilinear), clamped to the map.
	float HeightReal(float x, float z) const;
	// Square normals blended across the four nearest squares.
	Vec3 SmoothNormal(float x, float z) const;

private:
	void UpdateCenterHeightmap(int x1, int z1, int x2, int z2);
	void UpdateFaceNormals(int x1, int z1, int x2, int z2);
	void UpdateSlopemap(int x1, int z1, int x2, int z2);
};

// (asked for a few thousand times a frame)
inline float Map::HeightReal(float x, float z) const {
	// (what is no number is no place: the corner)
	x = Clamp((x == x) ? x : 0.0f, 0.0f, MaxX()) / float(SQUARE_SIZE);
	z = Clamp((z == z) ? z : 0.0f, 0.0f, MaxZ()) / float(SQUARE_SIZE);
	const int ix = int(x);
	const int iz = int(z);
	const int mapxp1 = mapx + 1;
	const size_t hs = size_t(ix) + size_t(iz) * mapxp1;
	const float dx = x - float(ix);
	const float dz = z - float(iz);

	if (dx + dz < 1.0f) {
		// top-left triangle
		const float h00 = corner[hs];
		const float h10 = corner[hs + 1];
		const float h01 = corner[hs + mapxp1];
		return h00 + dx * (h10 - h00) + dz * (h01 - h00);
	}
	// bottom-right triangle
	const float h10 = corner[hs + 1];
	const float h01 = corner[hs + mapxp1];
	const float h11 = corner[hs + 1 + mapxp1];
	return h11 + (1.0f - dx) * (h01 - h11) + (1.0f - dz) * (h10 - h11);
}

}  // namespace commandsim
