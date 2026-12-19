// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CGround::LineGroundCol (Map/Ground.cpp): where a line first goes under the
// terrain, as a distance from its start; negative when it does not. The
// terrain is the two triangles of each heightmap square. Their normals are
// recomputed here from the corner heights with the arithmetic of
// CReadMap::UpdateFaceNormals (Recoil reads its synced face-normal map, which
// holds the same numbers once RecalcArea has run for a changed square).
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

namespace {

// ::LineGroundSquareCol
float LineGroundSquareCol(const Map& map, const Vec3& from, const Vec3& to, const int xs, const int ys) {
	const bool inMap = (xs >= 0) && (ys >= 0) && (xs <= map.mapx - 1) && (ys <= map.mapy - 1);
	if (!inMap) return -1.0f;

	const int mapxp1 = map.mapx + 1;
	const float hTL = map.corner[size_t(ys) * size_t(mapxp1) + size_t(xs)];
	const float hBR = map.corner[size_t(ys + 1) * size_t(mapxp1) + size_t(xs + 1)];

	// The terrain grid is "composed" of two right-isosceles triangles
	// per square, so we have to check both faces (triangles) whether an
	// intersection exists
	// for each triangle, we pick one representative vertex

	// top-left corner vertex
	{
		Vec3 cornerVertex;
		cornerVertex.x = float(xs * SQUARE_SIZE);
		cornerVertex.z = float(ys * SQUARE_SIZE);
		cornerVertex.y = hTL;

		// project <to - cornerVertex> vector onto the TL-normal
		// if <to> lies below the terrain, this will be negative
		const Vec3& faceNormalTL = map.faceNormal[(size_t(ys) * size_t(map.mapx) + size_t(xs)) * 2];
		float toFacePlaneDist = (to - cornerVertex).Dot(faceNormalTL);

		if (toFacePlaneDist <= 0.0f) {
			// project <from - cornerVertex> onto the TL-normal
			const float fromFacePlaneDist = (from - cornerVertex).Dot(faceNormalTL);

			if (fromFacePlaneDist != toFacePlaneDist) {
				const float alpha = fromFacePlaneDist / (fromFacePlaneDist - toFacePlaneDist);
				const Vec3 col = Mix(from, to, alpha);

				// point of intersection is inside the TL triangle
				if ((col.x >= cornerVertex.x) && (col.z >= cornerVertex.z) && (col.x + col.z <= cornerVertex.x + cornerVertex.z + SQUARE_SIZE))
					return (col - from).Length();
			}
		}
	}

	// bottom-right corner vertex
	{
		Vec3 cornerVertex;
		cornerVertex.x = float((xs + 1) * SQUARE_SIZE);
		cornerVertex.z = float((ys + 1) * SQUARE_SIZE);
		cornerVertex.y = hBR;

		const Vec3& faceNormalBR = map.faceNormal[(size_t(ys) * size_t(map.mapx) + size_t(xs)) * 2 + 1];
		float toFacePlaneDist = (to - cornerVertex).Dot(faceNormalBR);

		if (toFacePlaneDist <= 0.0f) {
			// project <from - cornerVertex> onto the BR-normal
			const float fromFacePlaneDist = (from - cornerVertex).Dot(faceNormalBR);

			if (fromFacePlaneDist != toFacePlaneDist) {
				const float alpha = fromFacePlaneDist / (fromFacePlaneDist - toFacePlaneDist);
				const Vec3 col = Mix(from, to, alpha);

				// point of intersection is inside the BR triangle
				if ((col.x <= cornerVertex.x) && (col.z <= cornerVertex.z) && (col.x + col.z >= cornerVertex.x + cornerVertex.z - SQUARE_SIZE))
					return (col - from).Length();
			}
		}
	}

	return -2.0f;
}

}  // namespace

float Sim::LineGroundCol(Vec3 from, Vec3 to) const {
	const Vec3 pfrom = from;
	const Vec3 minusOnes(-1.0f, -1.0f, -1.0f);

	// only for performance -> skip part that can impossibly collide
	// with the terrain, cause it is above map's current max height
	// (ClampInMapHeight)
	{
		const float heightAboveMapMax = from.y - map_.currMaxHeight;
		if (heightAboveMapMax > 0.0f) {
			const Vec3 dir = to - from;
			if (dir.y >= 0.0f) {
				// both `from` & `to` are above map's height
				from = minusOnes;
				to = minusOnes;
			} else {
				from += (dir * (-heightAboveMapMax / dir.y));
			}
		}
	}

	// handle special cases where the ray origin is out of bounds:
	// need to move <from> to the closest map-edge along the ray
	// (ClampLineInMap, GetMapBoundaryIntersectionPoints)
	{
		const Vec3 dir = to - from;
		const float rcpdirx = (dir.x != 0.0f) ? (1.0f / dir.x) : 10000.0f;
		const float rcpdirz = (dir.z != 0.0f) ? (1.0f / dir.z) : 10000.0f;

		const float mapwidth  = map_.MaxX() + 1.0f;
		const float mapheight = map_.MaxZ() + 1.0f;

		const float xl1 = (    0.0f - from.x) * rcpdirx;
		const float xl2 = (mapwidth - from.x) * rcpdirx;
		const float xnear = std::min(xl1, xl2);
		const float xfar  = std::max(xl1, xl2);

		const float zl1 = (     0.0f - from.z) * rcpdirz;
		const float zl2 = (mapheight - from.z) * rcpdirz;
		const float znear = std::min(zl1, zl2);
		const float zfar  = std::max(zl1, zl2);

		float nearP = std::max(xnear, znear);
		float farP  = std::min(xfar, zfar);

		if (farP < 0.0f || farP < nearP) {
			// outside of boundary
			nearP = -1.0f;
			farP = -1.0f;
		}

		if (farP < 0.0f) {
			// outside of map!
			from = minusOnes;
			to = minusOnes;
		} else if (farP < 1.0f || nearP > 0.0f) {
			to   = from + dir * std::min(farP, 1.0f);
			from = from + dir * std::max(nearP, 0.0f);

			// precision of near,far are limited, better clamp afterwards
			to.x = Clamp(to.x, 0.0f, map_.MaxX()); to.z = Clamp(to.z, 0.0f, map_.MaxZ());
			from.x = Clamp(from.x, 0.0f, map_.MaxX()); from.z = Clamp(from.z, 0.0f, map_.MaxZ());
		}
	}

	// ClampLineInMap & ClampInMapHeight set `from == to == vec(-1,-1,-1)`
	// in case the line is outside of the map
	if (from.Equals(to)) return -1.0f;

	const float skippedDist = (pfrom - from).Length();

	{
		// check if our start position is underground (assume ground is unpassable for cannons etc.)
		const int sx = ToSquare(from.x / float(SQUARE_SIZE));
		const int sz = ToSquare(from.z / float(SQUARE_SIZE));

		// (UPSTREAM-SYNC 70ed4600e, 2026.09.03: against the interpolated surface, and a start on
		// the surface is not underground)
		if (EngineAtLeast(kEngine2026_09_03)) {
			if (from.y < map_.HeightReal(from.x, from.z)) return 0.0f + skippedDist;
		} else
		if (from.y <= map_.corner[size_t(sz) * size_t(map_.mapx + 1) + size_t(sx)]) return 0.0f + skippedDist;
	}

	const float dx = to.x - from.x;
	const float dz = to.z - from.z;
	const int dirx = (dx > 0.0f) ? 1 : -1;
	const int dirz = (dz > 0.0f) ? 1 : -1;

	// clamp since LineGroundSquareCol() operates on the 2 triangle faces comprising each heightmap square
	const float ffsx = std::clamp(from.x / float(SQUARE_SIZE), 0.0f, float(map_.mapx));
	const float ffsz = std::clamp(from.z / float(SQUARE_SIZE), 0.0f, float(map_.mapy));
	const float ttsx = std::clamp(  to.x / float(SQUARE_SIZE), 0.0f, float(map_.mapx));
	const float ttsz = std::clamp(  to.z / float(SQUARE_SIZE), 0.0f, float(map_.mapy));
	const int fsx = ToInt(ffsx);
	const int fsz = ToInt(ffsz);
	const int tsx = ToInt(ttsx);
	const int tsz = ToInt(ttsz);

	bool stopTrace = false;
	auto sq = [](unsigned v) { return v * v; };

	if ((fsx == tsx) && (fsz == tsz)) {
		// <from> and <to> are the same
		const float ret = LineGroundSquareCol(map_, from, to, fsx, fsz);

		if (ret >= 0.0f) return (ret + skippedDist);

		return -1.0f;
	}

	if (fsx == tsx) {
		// ray is parallel to z-axis
		int zp = fsz;

		for (unsigned int i = 0, n = sq(unsigned(map_.mapy + 1)); (sq(i) <= n && zp != tsz); i++) {
			const float ret = LineGroundSquareCol(map_, from, to, fsx, zp);

			if (ret >= 0.0f) return (ret + skippedDist);

			zp += dirz;
		}

		return -1.0f;
	}

	if (fsz == tsz) {
		// ray is parallel to x-axis
		int xp = fsx;

		for (unsigned int i = 0, n = sq(unsigned(map_.mapx + 1)); (sq(i) <= n && xp != tsx); i++) {
			const float ret = LineGroundSquareCol(map_, from, to, xp, fsz);

			if (ret >= 0.0f) return (ret + skippedDist);

			xp += dirx;
		}

		return -1.0f;
	}

	{
		// general case
		const float rdsx = float(SQUARE_SIZE) / dx; // := 1 / (dx / SQUARE_SIZE)
		const float rdsz = float(SQUARE_SIZE) / dz;

		// need to shift the `test`-point in case of negative directions (dir < 0)
		const float testposx = (dx > 0.0f) ? 0.0f : 1.0f;
		const float testposz = (dz > 0.0f) ? 0.0f : 1.0f;

		int curx = fsx;
		int curz = fsz;

		for (unsigned int i = 0, n = sq(unsigned(map_.mapx + 1)) + sq(unsigned(map_.mapy + 1)); !stopTrace; i++) {
			// test for collision with the ground-square triangles
			const float ret = LineGroundSquareCol(map_, from, to, curx, curz);

			if (ret >= 0.0f) return (ret + skippedDist);

			// check if we reached the end already and need to stop the loop
			const bool endReached = ((curx == tsx && curz == tsz) || (sq(i) > n));
			const bool beyondEnd = (((curx - tsx) * dirx > 0) || ((curz - tsz) * dirz > 0));

			stopTrace = (endReached || beyondEnd);

			// calculate `normalized position` of the next edge along x & z
			// dir; i.e. x = from.x + n * (to.x - from.x) where 0 <= n <= 1
			int nextx = curx + dirx;
			int nextz = curz + dirz;
			float xn = (float(nextx) + testposx - ffsx) * rdsx;
			float zn = (float(nextz) + testposz - ffsz) * rdsz;

			// handle the following 2 cases:
			//   1: (floor(to.x) == to.x) && (to.x < from.x)
			//   2: floating point precision issues
			if ((nextx - tsx) * dirx > 0) { xn = 1337.0f; nextx = tsx; }
			if ((nextz - tsz) * dirz > 0) { zn = 1337.0f; nextz = tsz; }

			// advance to the next nearest edge in either x or z dir, or in the case we reached the end make sure
			// we set it to the exact square positions (floating point precision sometimes hinders us to hit it)
			if (xn >= 1.0f && zn >= 1.0f) {
				curx = nextx;
				curz = nextz;
			} else if (xn < zn) {
				curx = nextx;
			} else {
				curz = nextz;
			}
		}
	}

	return -1.0f;
}

}  // namespace barsim
