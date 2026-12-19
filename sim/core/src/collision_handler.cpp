// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CCollisionHandler (Sim/Misc/CollisionHandler.cpp): a point or a ray segment
// against a hit volume (ellipsoid, sphere, cylinder, box), a footprint or a
// piece tree; and what uses it for projectiles: CProjectileHandler::
// CheckUnitCollisions / CheckFeatureCollisions with the collision flags
// (Sim/Projectiles/ProjectileHandler.cpp). Operation for operation: the hit
// position decides where an explosion is.
#include "barsim/sim.h"
#include "barsim/cob.h"
#include "barsim/ray_cull.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace barsim {

namespace {

inline float Ax(const Vec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }
inline Vec3 MulV(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline Vec3 MinV(const Vec3& a, const Vec3& b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
inline Vec3 MaxV(const Vec3& a, const Vec3& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

// CCollisionHandler::IntersectEllipsoid
bool IntersectEllipsoid(const CollisionVolume& v, const Vec3& pi0, const Vec3& pi1, CollisionQuery* q) {
	// transform the volume-space points into (unit) sphere-space; requires fewer
	// float-ops than solving the surface equation for arbitrary ellipsoid volumes
	const Vec3 upi0 = MulV(pi0, v.halfAxisScalesInv);
	const Vec3 upi1 = MulV(pi1, v.halfAxisScalesInv);
	const float rSq = 1.0f;

	if (upi0.Dot(upi0) <= rSq) {
		if (q != nullptr) {
			// terminate early in the special case
			// that ray-segment originated *in* <v>
			// (these points are NOT transformed!)
			q->b0 = CQ_POINT_IN_VOL; q->p0 = Vec3();
			q->b1 = CQ_POINT_IN_VOL; q->p1 = Vec3();
		}
		return true;
	}

	// get the ray direction in unit-sphere space
	const Vec3 dir = (upi1 - upi0).Normalized();

	// solves [ x^2 + y^2 + z^2 == r^2 ] for t; closest
	// point on ray is p(t) = p0 + (p1-p0)*t = p0 + d*t
	// (A represents dir.dot(dir), which equals 1 since
	// the ray direction is already normalized)
	const float A = 1.0f;
	const float B = 2.0f * upi0.Dot(dir);
	const float C = upi0.Dot(upi0) - rSq;
	const float D = (B * B) - (4.0f * A * C);

	if (D < -COLLISION_VOLUME_EPS) return false;

	// get the length of the ray segment in volume-space
	const float segLenSq = (pi1 - pi0).SqLength();

	if (D < COLLISION_VOLUME_EPS) {
		// one solution for t
		const float t0 = -B * 0.5f;
		// get the intersection point in sphere-space
		const Vec3 pTmp = upi0 + (dir * t0);
		// get the intersection point in volume-space
		const Vec3 p0 = MulV(pTmp, v.halfAxisScales);
		// get the distance from the start of the segment
		// to the intersection point in volume-space
		const float dSq0 = (p0 - pi0).SqLength();
		// if the intersection point is closer to p0 than
		// the end of the ray segment, the hit is valid
		const int b0 = int(t0 > 0.0f && dSq0 <= segLenSq) * CQ_POINT_ON_RAY;

		if (q != nullptr) {
			q->b0 = b0; q->b1 = CQ_POINT_NO_INT;
			q->t0 = t0; q->t1 = 0.0f;
			q->p0 = p0; q->p1 = Vec3();
		}
		return (b0 == CQ_POINT_ON_RAY);
	}
	{
		// two solutions for t
		const float rD = Sqrt(D);
		const float t0 = (-B - rD) * 0.5f;
		const float t1 = (-B + rD) * 0.5f;
		// get the intersection points in sphere-space
		const Vec3 pTmp0 = upi0 + (dir * t0);
		const Vec3 pTmp1 = upi0 + (dir * t1);
		// get the intersection points in volume-space
		const Vec3 p0 = MulV(pTmp0, v.halfAxisScales);
		const Vec3 p1 = MulV(pTmp1, v.halfAxisScales);
		// get the distances from the start of the ray
		// to the intersection points in volume-space
		const float dSq0 = (p0 - pi0).SqLength();
		const float dSq1 = (p1 - pi0).SqLength();
		// if one of the intersection points is closer to p0
		// than the end of the ray segment, the hit is valid
		const int b0 = int(t0 > 0.0f && dSq0 <= segLenSq) * CQ_POINT_ON_RAY;
		const int b1 = int(t1 > 0.0f && dSq1 <= segLenSq) * CQ_POINT_ON_RAY;

		if (q != nullptr) {
			q->b0 = b0; q->b1 = b1;
			q->t0 = t0; q->t1 = t1;
			q->p0 = p0; q->p1 = p1;
		}
		return (b0 == CQ_POINT_ON_RAY || b1 == CQ_POINT_ON_RAY);
	}
}

// CCollisionHandler::IntersectCylinder
bool IntersectCylinder(const CollisionVolume& v, const Vec3& pi0, const Vec3& pi1, CollisionQuery* q) {
	const int pAx = v.volumeAxes[0];
	const int sAx0 = v.volumeAxes[1];
	const int sAx1 = v.volumeAxes[2];
	const Vec3& ahs = v.halfAxisScales;
	const Vec3& ahis = v.halfAxisScalesInv;
	const Vec3& ahsq = v.halfAxisScalesSqr;
	const float ratio =
		((Ax(pi0, sAx0) * Ax(pi0, sAx0)) / Ax(ahsq, sAx0)) +
		((Ax(pi0, sAx1) * Ax(pi0, sAx1)) / Ax(ahsq, sAx1));

	if ((Fabs(Ax(pi0, pAx)) < Ax(ahs, pAx)) && (ratio <= 1.0f)) {
		if (q != nullptr) {
			// terminate early in the special case
			// that ray-segment originated within v
			q->b0 = CQ_POINT_IN_VOL; q->p0 = Vec3();
			q->b1 = CQ_POINT_IN_VOL; q->p1 = Vec3();
		}
		return true;
	}

	// ray direction in (unit) cylinder-space
	Vec3 udir;
	// ray terminals in (unit) cylinder-space
	Vec3 upi0 = pi0;
	Vec3 upi1 = pi1;
	// end-cap plane normals in volume-space
	Vec3 n0;
	Vec3 n1;
	// (unit) cylinder-space to volume-space transformation
	Vec3 inv(1.0f, 1.0f, 1.0f);
	// unit-cylinder surface equation params
	float a = 0.0f;
	float b = 0.0f;
	float c = 0.0f;

	switch (pAx) {
		case CollisionVolume::AXIS_X: {
			upi0.y = pi0.y * ahis.y;
			upi0.z = pi0.z * ahis.z;
			upi1.y = pi1.y * ahis.y;
			upi1.z = pi1.z * ahis.z;

			inv.y = ahs.y;
			inv.z = ahs.z;
			udir = (upi1 - upi0).Normalized();

			n0.x = -1.0f; // left
			n1.x =  1.0f; // right

			// yz-surface equation params
			a =  (udir.y * udir.y) + (udir.z * udir.z);
			b = ((upi0.y * udir.y) + (upi0.z * udir.z)) * 2.0f;
			c =  (upi0.y * upi0.y) + (upi0.z * upi0.z)  - 1.0f;
		} break;
		case CollisionVolume::AXIS_Y: {
			upi0.x = pi0.x * ahis.x;
			upi0.z = pi0.z * ahis.z;
			upi1.x = pi1.x * ahis.x;
			upi1.z = pi1.z * ahis.z;

			inv.x = ahs.x;
			inv.z = ahs.z;
			udir = (upi1 - upi0).Normalized();

			n0.y =  1.0f; // top
			n1.y = -1.0f; // bottom

			// xz-surface equation params
			a =  (udir.x * udir.x) + (udir.z * udir.z);
			b = ((upi0.x * udir.x) + (upi0.z * udir.z)) * 2.0f;
			c =  (upi0.x * upi0.x) + (upi0.z * upi0.z)  - 1.0f;
		} break;
		case CollisionVolume::AXIS_Z: {
			upi0.x = pi0.x * ahis.x;
			upi0.y = pi0.y * ahis.y;
			upi1.x = pi1.x * ahis.x;
			upi1.y = pi1.y * ahis.y;

			inv.x = ahs.x;
			inv.y = ahs.y;
			udir = (upi1 - upi0).Normalized();

			n0.z =  1.0f; // front
			n1.z = -1.0f; // back

			// xy-surface equation params
			a =  (udir.x * udir.x) + (udir.y * udir.y);
			b = ((upi0.x * udir.x) + (upi0.y * udir.y)) * 2.0f;
			c =  (upi0.x * upi0.x) + (upi0.y * upi0.y)  - 1.0f;
		} break;
	}

	// volume-space intersection points
	Vec3 p0;
	Vec3 p1;

	int b0 = CQ_POINT_NO_INT;
	int b1 = CQ_POINT_NO_INT;
	float
		d = (b * b) - (4.0f * a * c),
		rd = 0.0f, // math::sqrt(d) or 1/dp
		dp = 0.0f, // dot(n{0, 1}, dir)
		ra = 0.0f; // ellipsoid ratio of p{0, 1}
	float s0 = 0.0f, t0 = 0.0f;
	float s1 = 0.0f, t1 = 0.0f;

	// get the length of the ray segment in volume-space
	const float segLenSq = (pi1 - pi0).SqLength();

	if (d >= -COLLISION_VOLUME_EPS) {
		if (a != 0.0f) {
			// quadratic eq.; one or two surface intersections
			if (d < COLLISION_VOLUME_EPS) {
				t0 = -b / (2.0f * a);
				p0 = MulV(upi0 + (udir * t0), inv);
				s0 = (p0 - pi0).SqLength();
				b0 = int(s0 < segLenSq  &&  Fabs(Ax(p0, pAx)) < Ax(ahs, pAx)) * CQ_POINT_ON_RAY;
			} else {
				rd = Sqrt(d);
				t0 = (-b - rd) / (2.0f * a);
				t1 = (-b + rd) / (2.0f * a);
				p0 = MulV(upi0 + (udir * t0), inv);
				p1 = MulV(upi0 + (udir * t1), inv);
				s0 = (p0 - pi0).SqLength();
				s1 = (p1 - pi0).SqLength();
				b0 = int(s0 < segLenSq  &&  Fabs(Ax(p0, pAx)) < Ax(ahs, pAx)) * CQ_POINT_ON_RAY;
				b1 = int(s1 < segLenSq  &&  Fabs(Ax(p1, pAx)) < Ax(ahs, pAx)) * CQ_POINT_ON_RAY;
			}
		} else {
			if (b != 0.0f) {
				// linear eq.; one surface intersection
				t0 = -c / b;
				p0 = MulV(upi0 + (udir * t0), inv);
				s0 = (p0 - pi0).SqLength();
				b0 = int(s0 < segLenSq  &&  Fabs(Ax(p0, pAx)) < Ax(ahs, pAx)) * CQ_POINT_ON_RAY;
			}
		}
	}

	if (b0 == CQ_POINT_NO_INT) {
		// p0 does not lie on ray segment, or does not fall
		// between cylinder end-caps: check if segment goes
		// through front cap (plane) in unit-volume space
		// NOTE: normal n0 and dir should not be orthogonal
		dp = n0.Dot(udir);
		rd = (dp != 0.0f) ? 1.0f / dp : 0.01f;

		t0 = -(n0.Dot(upi0) - Ax(ahs, pAx)) * rd;
		p0 = MulV(upi0 + (udir * t0), inv);
		s0 = (p0 - pi0).SqLength();
		ra =
			(((Ax(p0, sAx0) * Ax(p0, sAx0)) / Ax(ahsq, sAx0)) +
			 ((Ax(p0, sAx1) * Ax(p0, sAx1)) / Ax(ahsq, sAx1)));
		b0 = int(t0 >= 0.0f && ra <= 1.0f && s0 <= segLenSq) * CQ_POINT_ON_RAY;
	}
	if (b1 == CQ_POINT_NO_INT) {
		// p1 does not lie on ray segment, or does not fall
		// between cylinder end-caps: check if segment goes
		// through rear cap (plane) in unit-volume space
		// NOTE: normal n1 and dir should not be orthogonal
		dp = n1.Dot(udir);
		rd = (dp != 0.0f) ? 1.0f / dp : 0.01f;

		t1 = -(n1.Dot(upi0) - Ax(ahs, pAx)) * rd;
		p1 = MulV(upi0 + (udir * t1), inv);
		s1 = (p1 - pi0).SqLength();
		ra =
			(((Ax(p1, sAx0) * Ax(p1, sAx0)) / Ax(ahsq, sAx0)) +
			 ((Ax(p1, sAx1) * Ax(p1, sAx1)) / Ax(ahsq, sAx1)));
		b1 = int(t1 >= 0.0f && ra <= 1.0f && s1 <= segLenSq) * CQ_POINT_ON_RAY;
	}

	if (q != nullptr) {
		q->b0 = b0; q->b1 = b1;
		q->t0 = t0; q->t1 = t1;
		q->p0 = p0; q->p1 = p1;
	}

	return (b0 == CQ_POINT_ON_RAY || b1 == CQ_POINT_ON_RAY);
}

// CCollisionHandler::IntersectBox
bool IntersectBox(const CollisionVolume& v, const Vec3& pi0, const Vec3& pi1, CollisionQuery* q) {
	const Vec3& ahs = v.halfAxisScales;

	const bool ba = (Fabs(pi0.x) < ahs.x);
	const bool bb = (Fabs(pi0.y) < ahs.y);
	const bool bc = (Fabs(pi0.z) < ahs.z);

	if (ba && bb && bc) {
		// terminate early in the special case
		// that ray-segment originated within v
		if (q != nullptr) {
			q->b0 = CQ_POINT_IN_VOL; q->p0 = Vec3();
			q->b1 = CQ_POINT_IN_VOL; q->p1 = Vec3();
		}
		return true;
	}

	float tn = -9999999.9f;
	float tf =  9999999.9f;
	float t0 =  0.0f;
	float t1 =  0.0f;
	float t2 =  0.0f;

	const Vec3 dir = (pi1 - pi0).Normalized();

	if (Fabs(dir.x) < COLLISION_VOLUME_EPS) {
		if (Fabs(pi0.x) > ahs.x) return false;
	} else {
		if (dir.x > 0.0f) {
			t0 = (-ahs.x - pi0.x) / dir.x;
			t1 = ( ahs.x - pi0.x) / dir.x;
		} else {
			t1 = (-ahs.x - pi0.x) / dir.x;
			t0 = ( ahs.x - pi0.x) / dir.x;
		}

		if (t0 > t1) { t2 = t1; t1 = t0; t0 = t2; }
		if (t0 > tn) { tn = t0; }
		if (t1 < tf) { tf = t1; }
		if (tn > tf) { return false; }
		if (tf < 0.0f) { return false; }
	}

	if (Fabs(dir.y) < COLLISION_VOLUME_EPS) {
		if (Fabs(pi0.y) > ahs.y) return false;
	} else {
		if (dir.y > 0.0f) {
			t0 = (-ahs.y - pi0.y) / dir.y;
			t1 = ( ahs.y - pi0.y) / dir.y;
		} else {
			t1 = (-ahs.y - pi0.y) / dir.y;
			t0 = ( ahs.y - pi0.y) / dir.y;
		}

		if (t0 > t1) { t2 = t1; t1 = t0; t0 = t2; }
		if (t0 > tn) { tn = t0; }
		if (t1 < tf) { tf = t1; }
		if (tn > tf) { return false; }
		if (tf < 0.0f) { return false; }
	}

	if (Fabs(dir.z) < COLLISION_VOLUME_EPS) {
		if (Fabs(pi0.z) > ahs.z) return false;
	} else {
		if (dir.z > 0.0f) {
			t0 = (-ahs.z - pi0.z) / dir.z;
			t1 = ( ahs.z - pi0.z) / dir.z;
		} else {
			t1 = (-ahs.z - pi0.z) / dir.z;
			t0 = ( ahs.z - pi0.z) / dir.z;
		}

		if (t0 > t1) { t2 = t1; t1 = t0; t0 = t2; }
		if (t0 > tn) { tn = t0; }
		if (t1 < tf) { tf = t1; }
		if (tn > tf) { return false; }
		if (tf < 0.0f) { return false; }
	}

	// get the intersection points in volume-space
	const Vec3 p0 = pi0 + (dir * tn);
	const Vec3 p1 = pi0 + (dir * tf);
	// get the length of the ray segment in volume-space
	const float segLenSq = (pi1 - pi0).SqLength();
	// get the distances from the start of the ray
	// to the intersection points in volume-space
	const float dSq0 = (p0 - pi0).SqLength();
	const float dSq1 = (p1 - pi0).SqLength();
	// if one of the intersection points is closer to p0
	// than the end of the ray segment, the hit is valid
	const int b0 = int(dSq0 <= segLenSq) * CQ_POINT_ON_RAY;
	const int b1 = int(dSq1 <= segLenSq) * CQ_POINT_ON_RAY;

	if (q != nullptr) {
		q->b0 = b0; q->b1 = b1;
		q->t0 = tn; q->t1 = tf;
		q->p0 = p0; q->p1 = p1;
	}

	return (b0 == CQ_POINT_ON_RAY || b1 == CQ_POINT_ON_RAY);
}

}  // namespace

// CCollisionHandler::Intersect(v, m, p0, p1, q): the volume's own matrix
bool ColVolIntersect(const CollisionVolume& v, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* q) {
	if (RayMissesVolume(v, {m.m[12], m.m[13], m.m[14]}, p0, p1)) return false;
	return ColVolIntersectExact(v, m, p0, p1, q);
}

bool ColVolIntersectExact(const CollisionVolume& v, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* q) {
	Mat44 mInv = m;
	mInv.InvertAffineInPlace();
	const Vec3 pi0 = mInv.Mul(p0);
	const Vec3 pi1 = mInv.Mul(p1);
	bool intersect = false;

	// minimum and maximum (x, y, z) coordinates of transformed ray
	const Vec3 rmin = MinV(pi0, pi1);
	const Vec3 rmax = MaxV(pi0, pi1);
	// minimum and maximum (x, y, z) coordinates of (bounding box around) volume
	const Vec3 vmin = -v.halfAxisScales;
	const Vec3 vmax =  v.halfAxisScales;

	// check if ray segment misses (bounding box around) volume
	// (if so, then no further intersection tests are necessary)
	if (rmax.x < vmin.x || rmin.x > vmax.x) return false;
	if (rmax.y < vmin.y || rmin.y > vmax.y) return false;
	if (rmax.z < vmin.z || rmin.z > vmax.z) return false;

	switch (v.volumeType) {
		case CollisionVolume::TYPE_ELLIPSOID:
		case CollisionVolume::TYPE_SPHERE: {
			// sphere is special case of ellipsoid, reuse code
			intersect = IntersectEllipsoid(v, pi0, pi1, q);
		} break;
		case CollisionVolume::TYPE_CYLINDER: {
			intersect = IntersectCylinder(v, pi0, pi1, q);
		} break;
		case CollisionVolume::TYPE_BOX: {
			// also covers footprints, but without taking the blocking-map into account
			intersect = IntersectBox(v, pi0, pi1, q);
		} break;
	}

	if (q != nullptr) {
		q->SwapParams();
		q->Transform(m);
	}

	return intersect;
}

// CCollisionHandler::Collision(v, m, p): a point in the volume
bool ColVolCollision(const CollisionVolume& v, const Mat44& m, const Vec3& p) {
	// get the inverse volume transformation matrix and
	// apply it to the projectile's position, then test
	// if the transformed position lies within the axis-
	// aligned collision volume
	Mat44 mInv = m;
	mInv.InvertAffineInPlace();
	const Vec3 pi = mInv.Mul(p);
	const Vec3& hs = v.halfAxisScales;
	const Vec3& hsq = v.halfAxisScalesSqr;

	bool hit = false;

	switch (v.volumeType) {
		case CollisionVolume::TYPE_SPHERE: {
			hit = (pi.Dot(pi) <= hsq.x);
		} break;
		case CollisionVolume::TYPE_ELLIPSOID: {
			const float f1 = (pi.x * pi.x) / hsq.x;
			const float f2 = (pi.y * pi.y) / hsq.y;
			const float f3 = (pi.z * pi.z) / hsq.z;
			hit = ((f1 + f2 + f3) <= 1.0f);
		} break;
		case CollisionVolume::TYPE_CYLINDER: {
			switch (v.volumeAxes[0]) {
				case CollisionVolume::AXIS_X: {
					const bool xPass = (Fabs(pi.x) < hs.x);
					const float yRat = (pi.y * pi.y) / hsq.y;
					const float zRat = (pi.z * pi.z) / hsq.z;
					hit = (xPass && (yRat + zRat <= 1.0f));
				} break;
				case CollisionVolume::AXIS_Y: {
					const bool yPass = (Fabs(pi.y) < hs.y);
					const float xRat = (pi.x * pi.x) / hsq.x;
					const float zRat = (pi.z * pi.z) / hsq.z;
					hit = (yPass && (xRat + zRat <= 1.0f));
				} break;
				case CollisionVolume::AXIS_Z: {
					const bool zPass = (Fabs(pi.z) < hs.z);
					const float xRat = (pi.x * pi.x) / hsq.x;
					const float yRat = (pi.y * pi.y) / hsq.y;
					hit = (zPass && (xRat + yRat <= 1.0f));
				} break;
			}
		} break;
		case CollisionVolume::TYPE_BOX: {
			const bool b1 = (Fabs(pi.x) < hs.x);
			const bool b2 = (Fabs(pi.y) < hs.y);
			const bool b3 = (Fabs(pi.z) < hs.z);
			hit = (b1 && b2 && b3);
		} break;
	}

	return hit;
}

// CCollisionHandler::IntersectPieceTree + IntersectPiecesHelper
bool Sim::IntersectPieceTree(const Unit& u, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* cq) {
	CUnitScript* script = scripts_.GetScript(u.id);
	if (script == nullptr || script->localModel.pieces.empty()) return false;
	LocalModel& lm = script->localModel;
	EnsurePieceVolumes(u, lm);
	if (u.cs.pieceVols.size() != lm.pieces.size()) return false;

	// defer to IntersectBox for the early-out test; align OOBB to object's
	// axes (unlike a regular CV this is positioned relative to o->pos, so
	// scale=0 ignores the normal relMidPos translation)
	{
		const CollisionVolume fresh = u.cs.modelBoundsSet ? CollisionVolume() : LocalModelBoundingVolume(u, lm);
		const CollisionVolume& bv = u.cs.modelBoundsSet ? u.cs.modelBounds : fresh;
		Mat44 mr = m;
		mr.Translate(u.cs.relMidPos * 0.0f);
		mr.Translate(bv.axisOffsets);
		if (!ColVolIntersect(bv, mr, p0, p1, cq)) return false;
	}

	float minDistSq = std::numeric_limits<float>::max();
	float curDistSq = minDistSq;
	bool anyPiece = false;

	for (size_t n = 0; n < lm.pieces.size(); n++) {
		const CollisionVolume& lmpVol = u.cs.pieceVols[n];

		if (!lm.pieces[n].scriptSetVisible || lmpVol.ignoreHits) continue;

		const float* pm = lm.GetModelSpaceMatrix(int(n));
		{
			// the volume's centre, for the cheap test
			const Vec3& o = lmpVol.axisOffsets;
			const Vec3 c = m.Mul(Vec3(o.x * pm[0] + o.y * pm[4] + o.z * pm[8] + pm[12], o.x * pm[1] + o.y * pm[5] + o.z * pm[9] + pm[13],
			                          o.x * pm[2] + o.y * pm[6] + o.z * pm[10] + pm[14]));
			if (RayMissesVolume(lmpVol, c, p0, p1)) continue;
		}
		Mat44 pieceMat;
		for (int k = 0; k < 16; ++k) pieceMat.m[k] = pm[k];
		Mat44 volMat = m.Mul(pieceMat);
		volMat.Translate(lmpVol.axisOffsets);

		CollisionQuery cqn;
		if (!ColVolIntersect(lmpVol, volMat, p0, p1, &cqn)) continue;

		// skip if neither an ingress nor an egress hit
		if (!cqn.AnyHit()) continue;

		// save the closest intersection (others are not needed)
		if ((curDistSq = (cqn.GetHitPos()).SqDistance(p0)) >= minDistSq) continue;

		minDistSq = curDistSq;

		// return early if caller only wants to know a collision exists
		if (cq == nullptr) return true;

		*cq = cqn;
		cq->hitPiece = int(n);
		anyPiece = true;
	}

	// true iff at least one piece was intersected
	// (query must have been reset by calling code)
	return (cq != nullptr && anyPiece);
}

// CCollisionHandler::DetectHit(o, v, m, p0, p1, cq, forceTrace) for a unit.
// `vol` null: the unit's own volume.
bool Sim::DetectHitUnit(const Unit& u, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* cq, bool forceTrace,
                        const CollisionVolume* vol) {
	const CollisionVolume& v = (vol != nullptr) ? *vol : u.cs.colVol;
	bool hit = false;

	if (cq != nullptr) cq->Reset();

	// IsInVoid: hidden inside a transport
	if (u.tr.inVoid) return hit;

	// test *only* for ray intersections with the piece tree
	// (whether or not the object's regular volume is disabled)
	//
	// overrides forceTrace, which itself overrides testType
	if (v.defaultToPieceTree) return IntersectPieceTree(u, m, p0, p1, cq);
	if (v.ignoreHits) return hit;

	if (forceTrace || v.useContHitTest) {
		// Intersect(o, v, m, p0, p1, cq, s = 1)
		Mat44 mr = m;
		mr.Translate(u.cs.relMidPos * 1.0f);
		mr.Translate(v.axisOffsets);
		hit = ColVolIntersect(v, mr, p0, p1, cq);
	} else {
		// Collision() does not need p1 (no ray, no ray-endpoint)
		const Vec3& o = v.axisOffsets;
		const Vec3 volPos = UnitMidPos(u) + ((u.frontdir * o.z) + (u.rightdir * o.x) + (u.updir * o.y));
		if ((volPos - p0).SqLength() > v.volumeBoundingRadiusSq) return hit;

		if (v.defaultToFootPrint) {
			// CollisionFootPrint
			if (!(u.blocksAsStructure || u.groundBlocking) || u.inAir) {
				hit = false;
			} else {
				const int hmx = ToSquare(p0.x / float(SQUARE_SIZE));
				const int hmz = ToSquare(p0.z / float(SQUARE_SIZE));
				hit = ObjectInCell(hmx, hmz, u.id);
			}
		} else {
			hit = (v.volumeType == CollisionVolume::TYPE_SPHERE);

			if (!hit) {
				// transform into midpos-relative space
				Mat44 mr = m;
				mr.Translate(u.cs.relMidPos);
				mr.Translate(v.axisOffsets);
				hit = ColVolCollision(v, mr, p0);
			}
		}

		if (cq != nullptr && hit) {
			// same as the special cases for the continuous tests
			// (but here p is a valid coordinate and safe to use)
			cq->b0 = CQ_POINT_IN_VOL; cq->t0 = 0.0f; cq->p0 = p0;
		}
	}

	return hit;
}

// The same for a feature (no piece trees: BAR's features have none)
bool Sim::DetectHitFeature(const Feature& f, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* cq, bool forceTrace) {
	const CollisionVolume& v = f.cs.colVol;
	bool hit = false;

	if (cq != nullptr) cq->Reset();

	if (v.defaultToPieceTree) return hit;
	if (v.ignoreHits) return hit;

	if (forceTrace || v.useContHitTest) {
		Mat44 mr = m;
		mr.Translate(f.cs.relMidPos * 1.0f);
		mr.Translate(v.axisOffsets);
		hit = ColVolIntersect(v, mr, p0, p1, cq);
	} else {
		const Vec3& o = v.axisOffsets;
		const Vec3 volPos = FeatureMidPos(f) + ((f.cs.frontdir * o.z) + (f.cs.rightdir * o.x) + (f.cs.updir * o.y));
		if ((volPos - p0).SqLength() > v.volumeBoundingRadiusSq) return hit;

		if (v.defaultToFootPrint) {
			if (!f.blocking || f.inAir) {
				hit = false;
			} else {
				const int hmx = ToSquare(p0.x / float(SQUARE_SIZE));
				const int hmz = ToSquare(p0.z / float(SQUARE_SIZE));
				hit = ObjectInCell(hmx, hmz, f.id + RECOIL_MAX_UNITS);
			}
		} else {
			hit = (v.volumeType == CollisionVolume::TYPE_SPHERE);

			if (!hit) {
				Mat44 mr = m;
				mr.Translate(f.cs.relMidPos);
				mr.Translate(v.axisOffsets);
				hit = ColVolCollision(v, mr, p0);
			}
		}

		if (cq != nullptr && hit) {
			cq->b0 = CQ_POINT_IN_VOL; cq->t0 = 0.0f; cq->p0 = p0;
		}
	}

	return hit;
}

bool Sim::TestRayUnit(int unitId, const Vec3& p0, const Vec3& p1, CollisionQuery* cq) {
	const Unit* u = GetUnit(unitId);
	return u != nullptr && DetectHitUnit(*u, UnitTransformMatrix(*u), p0, p1, cq);
}

bool Sim::TestRayFeature(int featureId, const Vec3& p0, const Vec3& p1, CollisionQuery* cq) {
	const Feature* f = GetFeature(featureId);
	return f != nullptr && DetectHitFeature(*f, FeatureTransformMatrix(*f), p0, p1, cq);
}

// CheckProjectileCollisionFlags (ProjectileHandler.cpp)
bool Sim::CheckProjectileCollisionFlags(const Projectile& p, const Unit& u) const {
	const unsigned int collFlags = p.collisionFlags * unsigned(p.weapon);

	// only weapon-projectiles can have non-zero flags
	if (collFlags == 0) return true;

	// disregard everything else when this bit is set
	// (ground and feature flags are tested elsewhere)
	if ((collFlags & COLLISION_NONONTARGETS) != 0) return (p.targetUnitId == u.id);

	if ((collFlags & COLLISION_NOCLOAKED) != 0 && u.los.isCloaked) return false;
	if ((collFlags & COLLISION_NONEUTRALS) != 0 && u.cs.neutral) return false;

	if ((collFlags & COLLISION_NOFIREBASES) != 0) {
		// check if the unit being collided with is occupied by p's owner
		// (a fire platform: isFirePlatform; BAR has none, so this never holds there)
		const Unit* owner = GetUnit(p.ownerId);
		const Unit* trans = (owner != nullptr) ? GetUnit(owner->tr.transporterId) : nullptr;
		if (trans != nullptr && &u == trans && trans->def->air.isFirePlatform) return false;
	}

	if (p.allyTeam >= 0) {
		const bool noFriendsBit = ((collFlags & COLLISION_NOFRIENDLIES) != 0);
		const bool noEnemiesBit = ((collFlags & COLLISION_NOENEMIES) != 0);
		const bool friendlyFire = AlliedAllyTeams(p.allyTeam, u.allyTeam);

		if (noFriendsBit && friendlyFire) return false;
		if (noEnemiesBit && !friendlyFire) return false;
	}

	return true;
}

// (a build for tests: FindPassersBy was wrong)
static void PassesByCheck(bool passesBy, int id) {
#ifdef BARSIM_CHECK_CACHES
	if (passesBy) { std::fprintf(stderr, "BARSIM_CHECK_CACHES a projectile that passes by hits %d\n", id); std::abort(); }
#else
	(void)passesBy; (void)id;
#endif
}

// CProjectileHandler::CheckUnitFeatureCollisions for one projectile:
// CheckShieldCollisions, CheckUnitCollisions, then CheckFeatureCollisions.
void Sim::CheckProjectileUnitFeatureCollisions(size_t index, bool passesBy) {
	if (passesBy && quadRepulsers_.empty()) {
#ifndef BARSIM_CHECK_CACHES
		return;
#endif
	}
	const int pid = projectiles_[index].id;
	const Vec3 ppos0 = projectiles_[index].pos;
	const Vec3 ppos1 = projectiles_[index].pos + projectiles_[index].speed;

	std::vector<int> tempUnits, tempFeatures;
	GetUnitsAndFeaturesColVol(projectiles_[index].pos, projectiles_[index].speedLen + projectiles_[index].radius, tempUnits, tempFeatures);

	if (!quadRepulsers_.empty()) {
		CheckShieldCollisions(pid, ppos0, ppos1);
		if (index >= projectiles_.size() || projectiles_[index].id != pid) {
			// (the table moved: ours is further on, and is found again below)
			bool found = false;
			for (size_t i = 0; i < projectiles_.size(); ++i) if (projectiles_[i].id == pid) { index = i; found = true; break; }
			if (!found) return;
		}
	}

	// a collision may add projectiles (the table may move): find ours again
	auto self = [&]() -> Projectile* {
		if (index < projectiles_.size() && projectiles_[index].id == pid) return &projectiles_[index];
		for (Projectile& q : projectiles_) if (q.id == pid) return &q;
		return nullptr;
	};

	// CheckUnitCollisions
	if (projectiles_[index].checkCol) {
		CollisionQuery cq;

		for (const int unitId : tempUnits) {
			Projectile* p = self();
			if (p == nullptr) return;
			Unit* unit = Find(unitId);
			if (unit == nullptr) continue;

			// if this unit fired this projectile, always ignore
			if (unitId == p->ownerId) continue;
			if (!unit->cs.projCollidable) continue;

			if (!CheckProjectileCollisionFlags(*p, *unit)) continue;

			if (DetectHitUnit(*unit, UnitTransformMatrix(*unit), ppos0, ppos1, &cq)) {
				PassesByCheck(passesBy, unitId);
				if (cq.hitPiece >= 0) {
					unit->cs.lastHitPiece = cq.hitPiece;
					unit->cs.lastHitPieceFrame = frame_;
				}

				if (!cq.InsideHit()) {
					p->pos = cq.GetHitPos();
					ProjectileCollision(pid, unitId, -1);
					if ((p = self()) != nullptr) p->pos = ppos0;
				} else {
					ProjectileCollision(pid, unitId, -1);
				}

				break;
			}
		}
	}

	// CheckFeatureCollisions
	{
		Projectile* p = self();
		if (p == nullptr) return;
		// already collided with unit?
		if (!p->checkCol) return;
		if ((p->collisionFlags & COLLISION_NOFEATURES) != 0) return;

		CollisionQuery cq;

		for (const int featureId : tempFeatures) {
			if ((p = self()) == nullptr) return;
			Feature* feature = FindFeature(featureId);
			if (feature == nullptr) continue;

			if (!feature->cs.projCollidable) continue;

			if (DetectHitFeature(*feature, FeatureTransformMatrix(*feature), ppos0, ppos1, &cq)) {
				PassesByCheck(passesBy, featureId);
				if (!cq.InsideHit()) {
					p->pos = cq.GetHitPos();
					ProjectileCollision(pid, -1, featureId);
					if ((p = self()) != nullptr) p->pos = ppos0;
				} else {
					ProjectileCollision(pid, -1, featureId);
				}

				break;
			}
		}
	}
}

}  // namespace barsim
