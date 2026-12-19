// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// A cheap test in front of CCollisionHandler's ray tests (not in Recoil): can
// the segment p0..p1 touch a volume whose centre is at `c` at all? It only
// ever says "no" where the exact test says "no" too, so it changes no result.
//
// The exact tests accept a point on the line within the segment's length of p0
// in either direction (IntersectCylinder does not look at the sign of t), on
// the volume's surface up to rounding. The rounding of the discriminant is
// relative to the squared distance in the volume's unit space, so as a
// distance it grows with the segment's length and the volume's anisotropy;
// the margin below is well above it (tests/test_mutations.inc, TestRayCull).
#pragma once

#include "commandsim/combat.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace commandsim {

// true: the line certainly passes the volume by
inline bool RayMissesVolume(const CollisionVolume& v, const Vec3& c, const Vec3& p0, const Vec3& p1) {
	const Vec3& h = v.halfAxisScales;
	const float rmax = std::max(h.x, std::max(h.y, h.z));
	const float rmin = std::min(h.x, std::min(h.y, h.z));
	if (!(rmin > 0.0f)) return false;
	const float ratio = (v.volumeType == CollisionVolume::TYPE_BOX) ? 1.0f : rmax / rmin;

	const Vec3 d = p1 - p0;
	const Vec3 r = c - p0;
	const float dd = d.x * d.x + d.y * d.y + d.z * d.z;
	const float rd = r.x * d.x + r.y * d.y + r.z * d.z;
	const float rr = r.x * r.x + r.y * r.y + r.z * r.z;
	const float hh = h.x * h.x + h.y * h.y + h.z * h.z;

	const float len = std::sqrt(dd);
	const float lim = 1.25f * std::sqrt(hh) + 2.0f + 0.002f * len * ratio;

	// squared distance of c to the line through p0 and p1 ...
	if (dd > 0.0f && rr * dd - rd * rd > (lim * lim + 1e-5f * rr) * dd) return true;
	// ... and to a ball of the segment's length around p0: |r| > length + limit
	return rr > (len + lim) * (len + lim);
}

// The same for a unit as a whole, whichever way it faces: how far from its
// position its hit volume reaches, with the margin above. `reach` is infinite
// where nothing can be said.
inline void UnitRayBounds(const CollisionVolume& v, const Vec3& relMidPos, float& reach, float& slack) {
	const Vec3& h = v.halfAxisScales;
	const float rmax = std::max(h.x, std::max(h.y, h.z));
	const float rmin = std::min(h.x, std::min(h.y, h.z));
	slack = 0.0f;
	reach = std::numeric_limits<float>::infinity();
	if (!(rmin > 0.0f)) return;
	slack = 0.002f * ((v.volumeType == CollisionVolume::TYPE_BOX) ? 1.0f : rmax / rmin);
	reach = 1.01f * (relMidPos.Length() + v.axisOffsets.Length()) + 1.25f * h.Length() + 2.0f;
}

// true: a line from p0 along `dir` (`dd` its squared length) for `length`
// certainly passes the unit by
inline bool RayMissesReach(const Vec3& c, float reach, float slack, const Vec3& p0, const Vec3& dir, float dd, float length) {
	const float lim = reach + slack * length;
	const Vec3 r = c - p0;
	const float rd = r.x * dir.x + r.y * dir.y + r.z * dir.z;
	const float rr = r.x * r.x + r.y * r.y + r.z * r.z;
	if (rr * dd - rd * rd > (lim * lim + 1e-5f * rr) * dd) return true;
	// the end point is p0 + dir * length
	const float e = length * 1.0001f + lim;
	return dd <= 1.0001f && rr > e * e;
}

}  // namespace commandsim
