// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
#include "commandsim/map.h"

#include <algorithm>
#include <cstring>

namespace commandsim {

namespace {

int32_t ReadI32(const uint8_t* p) {
	return int32_t(uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24));
}

float ReadF32(const uint8_t* p) {
	const uint32_t bits = uint32_t(ReadI32(p));
	float v;
	std::memcpy(&v, &bits, sizeof v);
	return v;
}

struct Normal { float x, y, z; };

// Recoil normalises terrain normals with its approximate inverse square root.
Normal NormalizeN(float x, float y, float z) {
	const Vec3 n = Vec3(x, y, z).Normalized();
	return {n.x, n.y, n.z};
}

}  // namespace

Map Map::Flat(int mapx, int mapy, float height) {
	Map m;
	m.mapx = mapx;
	m.mapy = mapy;
	m.corner.assign(size_t(mapx + 1) * size_t(mapy + 1), height);
	m.Rebuild();
	return m;
}

bool Map::FromCorners(int mapx, int mapy, std::vector<float> corners, Map& out, std::string& error) {
	if (mapx < 4 || mapy < 4 || (mapx & 1) || (mapy & 1)) {
		error = "map size must be even and at least 4x4 squares";
		return false;
	}
	if (corners.size() != size_t(mapx + 1) * size_t(mapy + 1)) {
		error = "corner count does not match (mapx+1)*(mapy+1)";
		return false;
	}
	out = Map();
	out.mapx = mapx;
	out.mapy = mapy;
	out.corner = std::move(corners);
	out.Rebuild();
	return true;
}

bool Map::FromSMF(const uint8_t* data, size_t size, const float* minHeightOverride,
                  const float* maxHeightOverride, Map& out, std::string& error) {
	// SMFHeader: char magic[16]; int version, mapid, mapx, mapy, squareSize,
	// texelPerSquare, tilesize; float minHeight, maxHeight; int heightmapPtr,
	// typeMapPtr, tilesPtr, minimapPtr, metalmapPtr, featurePtr, numExtraHeaders.
	constexpr size_t headerSize = 16 + 4 * 16;
	if (data == nullptr || size < headerSize) { error = "smf: file too small"; return false; }
	if (std::memcmp(data, "spring map file", 16) != 0) { error = "smf: bad magic"; return false; }

	const int32_t version = ReadI32(data + 16);
	const int32_t mapx = ReadI32(data + 24);
	const int32_t mapy = ReadI32(data + 28);
	const int32_t squareSize = ReadI32(data + 32);
	const float headerMin = ReadF32(data + 44);
	const float headerMax = ReadF32(data + 48);
	const int32_t heightmapPtr = ReadI32(data + 52);
	const int32_t typeMapPtr = ReadI32(data + 56);

	if (version != 1) { error = "smf: unsupported version"; return false; }
	if (squareSize != SQUARE_SIZE) { error = "smf: square size must be 8"; return false; }
	if (mapx < 4 || mapy < 4 || mapx > 8192 || mapy > 8192 || (mapx & 1) || (mapy & 1)) {
		error = "smf: bad map dimensions";
		return false;
	}

	const size_t corners = size_t(mapx + 1) * size_t(mapy + 1);
	const size_t halfSquares = size_t(mapx / 2) * size_t(mapy / 2);
	if (heightmapPtr < 0 || size_t(heightmapPtr) + corners * 2 > size) { error = "smf: height data out of range"; return false; }
	if (typeMapPtr < 0 || size_t(typeMapPtr) + halfSquares > size) { error = "smf: type data out of range"; return false; }

	const float minHgt = minHeightOverride ? *minHeightOverride : headerMin;
	const float maxHgt = maxHeightOverride ? *maxHeightOverride : headerMax;
	const float mod = (maxHgt - minHgt) / 65536.0f;

	out = Map();
	out.mapx = mapx;
	out.mapy = mapy;
	out.corner.resize(corners);
	const uint8_t* h = data + heightmapPtr;
	for (size_t i = 0; i < corners; ++i) {
		const uint16_t word = uint16_t(h[i * 2] | (uint16_t(h[i * 2 + 1]) << 8));
		out.corner[i] = minHgt + float(word) * mod;
	}
	out.Rebuild();
	std::memcpy(out.typeMap.data(), data + typeMapPtr, halfSquares);
	return true;
}

void Map::Rebuild() {
	hmapx = mapx / 2;
	hmapy = mapy / 2;
	const size_t squares = size_t(mapx) * size_t(mapy);

	center.assign(squares, 0.0f);
	maxHeight.assign(squares, 0.0f);
	normal.assign(squares, Vec3(0.0f, 1.0f, 0.0f));
	normal2Dx.assign(squares, 0.0f);
	normal2Dz.assign(squares, 0.0f);
	slope.assign(size_t(hmapx) * size_t(hmapy), 0.0f);
	if (typeMap.size() != size_t(hmapx) * size_t(hmapy)) typeMap.assign(size_t(hmapx) * size_t(hmapy), 0);

	// y component of both face normals per square, read by the slope pass
	faceNormalY.assign(squares * 2, 1.0f);
	faceNormal.assign(squares * 2, Vec3(0.0f, 1.0f, 0.0f));
	originalCorner = corner;
	currMinHeight = currMaxHeight = corner.empty() ? 0.0f : corner[0];
	for (const float h : corner) {
		currMinHeight = std::min(currMinHeight, h);
		currMaxHeight = std::max(currMaxHeight, h);
	}

	UpdateCenterHeightmap(0, 0, mapx - 1, mapy - 1);
	UpdateFaceNormals(0, 0, mapx - 1, mapy - 1);
	UpdateSlopemap(0, 0, mapx - 1, mapy - 1);
}

// CReadMap::UpdateHeightMapSynced. The rectangle is in squares, as given to
// CBasicMapDamage::RecalcArea.
void Map::UpdateHeightMapSynced(int rx1, int rz1, int rx2, int rz2) {
	const int x1 = std::max(rx1 - 1, 0), z1 = std::max(rz1 - 1, 0);
	const int x2 = std::min(rx2 + 1, mapx - 1), z2 = std::min(rz2 + 1, mapy - 1);

	UpdateCenterHeightmap(x1, z1, x2, z2);
	UpdateFaceNormals(x1, z1, x2, z2);
	UpdateSlopemap(x1, z1, x2, z2);    // must happen after UpdateFaceNormals()
}

// CReadMap::UpdateCenterHeightmap (inclusive bounds)
void Map::UpdateCenterHeightmap(int x1, int z1, int x2, int z2) {
	const int mapxp1 = mapx + 1;
	for (int y = z1; y <= z2; ++y) {
		for (int x = x1; x <= x2; ++x) {
			const float hTL = corner[size_t(y) * mapxp1 + x];
			const float hTR = corner[size_t(y) * mapxp1 + x + 1];
			const float hBL = corner[size_t(y + 1) * mapxp1 + x];
			const float hBR = corner[size_t(y + 1) * mapxp1 + x + 1];
			const size_t idx = size_t(y) * mapx + x;

			center[idx] = (hTL + hTR + hBL + hBR) * 0.25f;
			maxHeight[idx] = std::max(std::max(hTL, hTR), std::max(hBL, hBR));
		}
	}
}

// CReadMap::UpdateFaceNormals: one square further out than the rectangle
void Map::UpdateFaceNormals(int rx1, int rz1, int rx2, int rz2) {
	const int mapxp1 = mapx + 1;
	const int z1 = std::max(0, rz1 - 1);
	const int x1 = std::max(0, rx1 - 1);
	const int z2 = std::min(mapy - 1, rz2 + 1);
	const int x2 = std::min(mapx - 1, rx2 + 1);

	for (int y = z1; y <= z2; ++y) {
		for (int x = x1; x <= x2; ++x) {
			const float hTL = corner[size_t(y) * mapxp1 + x];
			const float hTR = corner[size_t(y) * mapxp1 + x + 1];
			const float hBL = corner[size_t(y + 1) * mapxp1 + x];
			const float hBR = corner[size_t(y + 1) * mapxp1 + x + 1];
			const size_t idx = size_t(y) * mapx + x;

			// top-left and bottom-right triangle normals
			const Normal fnTL = NormalizeN(-(hTR - hTL), float(SQUARE_SIZE), -(hBL - hTL));
			const Normal fnBR = NormalizeN((hBL - hBR), float(SQUARE_SIZE), (hTR - hBR));
			faceNormalY[idx * 2] = fnTL.y;
			faceNormalY[idx * 2 + 1] = fnBR.y;
			faceNormal[idx * 2] = Vec3(fnTL.x, fnTL.y, fnTL.z);
			faceNormal[idx * 2 + 1] = Vec3(fnBR.x, fnBR.y, fnBR.z);

			normal[idx] = Vec3(fnTL.x + fnBR.x, fnTL.y + fnBR.y, fnTL.z + fnBR.z).Normalized();

			// flattened square normal: zero on level ground
			const Vec3 n2D = Vec3(fnTL.x + fnBR.x, fnTL.y + fnBR.y, fnTL.z + fnBR.z).Normalized2D();
			normal2Dx[idx] = n2D.x;
			normal2Dz[idx] = n2D.z;
		}
	}
}

// CReadMap::UpdateSlopemap: one half-resolution square further out
void Map::UpdateSlopemap(int rx1, int rz1, int rx2, int rz2) {
	const std::vector<float>& faceY = faceNormalY;
	const int sx = std::max(0, (rx1 / 2) - 1);
	const int ex = std::min(hmapx - 1, (rx2 / 2) + 1);
	const int sy = std::max(0, (rz1 / 2) - 1);
	const int ey = std::min(hmapy - 1, (rz2 / 2) + 1);

	for (int y = sy; y <= ey; ++y) {
		for (int x = sx; x <= ex; ++x) {
			const size_t idx0 = size_t(y * 2) * mapx + x * 2;
			const size_t idx1 = size_t(y * 2 + 1) * mapx + x * 2;
			const float n[8] = {
				faceY[idx0 * 2], faceY[idx0 * 2 + 1], faceY[(idx0 + 1) * 2], faceY[(idx0 + 1) * 2 + 1],
				faceY[idx1 * 2], faceY[idx1 * 2 + 1], faceY[(idx1 + 1) * 2], faceY[(idx1 + 1) * 2 + 1],
			};
			float avgslope = 0.0f;
			for (float v : n) avgslope += v;
			avgslope *= 0.125f;
			float maxslope = n[0];
			for (int i = 1; i < 8; ++i) maxslope = std::min(maxslope, n[i]);
			// smooth it a bit, so small holes don't block huge tanks
			const float lerp = maxslope / avgslope;
			const float s = Mix(maxslope, avgslope, lerp);
			slope[size_t(y) * hmapx + x] = 1.0f - s;
		}
	}
}

Vec3 Map::SmoothNormal(float x, float z) const {
	const float fxs = x / float(SQUARE_SIZE);
	const float fzs = z / float(SQUARE_SIZE);
	// (clamped: far outside the map, or no number, the border's)
	// floor, then keep one square away from the border so sx2/sz2 stay valid
	int fx0 = ToInt(Clamp(fxs, -1.0f, float(mapx))); if (float(fx0) > fxs) --fx0;
	int fz0 = ToInt(Clamp(fzs, -1.0f, float(mapy))); if (float(fz0) > fzs) --fz0;
	const int sx = std::clamp(fx0, 1, mapx - 2);
	const int sz = std::clamp(fz0, 1, mapy - 2);
	const float dx = fxs - float(sx);
	const float dz = fzs - float(sz);

	int sx2, sz2;
	float fx, fz;
	if (dz > 0.5f) { sz2 = sz + 1; fz = dz - 0.5f; } else { sz2 = sz - 1; fz = 0.5f - dz; }
	if (dx > 0.5f) { sx2 = sx + 1; fx = dx - 0.5f; } else { sx2 = sx - 1; fx = 0.5f - dx; }
	const float ifz = 1.0f - fz;
	const float ifx = 1.0f - fx;

	// (each normal is scaled twice, by the x weight and then the z weight:
	// scaling once by their product rounds differently, which left a unit on
	// a slope with axes one unit in the last place off Recoil's)
	const Vec3 n1 = normal[size_t(sz) * mapx + sx] * ifx * ifz;
	const Vec3 n2 = normal[size_t(sz) * mapx + sx2] * fx * ifz;
	const Vec3 n3 = normal[size_t(sz2) * mapx + sx] * ifx * fz;
	const Vec3 n4 = normal[size_t(sz2) * mapx + sx2] * fx * fz;
	return (n1 + n2 + n3 + n4).Normalized();
}

}  // namespace commandsim
