// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Hit volumes: Recoil's CollisionVolume (Sim/Misc/CollisionVolume.cpp) and
// the few CMatrix44f operations it goes through, kept operation for
// operation: the distance from an explosion to a volume's surface decides
// the damage, down to the last bit.
#include "commandsim/combat.h"

#include <algorithm>

namespace commandsim {

// (Mat44: include/commandsim/mat44.inl)

namespace {
float& AxisRef(Vec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }
Vec3 MaxVec(const Vec3& a, const Vec3& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
}  // namespace

void CollisionVolume::InitFromDef(const CollisionVolumeDef& def) {
	// CollisionVolume::CollisionVolume(typeChar, axisChar, scales, offsets)
	defaultToFootPrint = def.defaultToFootPrint;
	defaultToPieceTree = def.defaultToPieceTree;
	if (!def.present) {
		// the default constructor's sphere of scale <2, 2, 2>... which
		// InitDefault replaces: a definition without a volume has scales 1
		InitShape(Vec3(1.0f, 1.0f, 1.0f), Vec3(), TYPE_SPHERE, 1, AXIS_Z);
		return;
	}
	int axis = AXIS_Z;
	if (def.type == CollisionVolumeDef::Cylinder) axis = def.primaryAxis;
	InitShape(def.scales, def.offsets, int(def.type), 1, axis);
	if (def.defaultToSphere) SetAxisScales(Vec3(1.0f, 1.0f, 1.0f));
}

bool CollisionVolume::InitDefault(float radius, float height, float xsize, float zsize) {
	if (defaultToFootPrint) { InitBox(Vec3(xsize, height, zsize)); return true; }
	if (DefaultToSphere()) { InitSphere(radius); return true; }
	return false;
}

// <radius> is the object's default RADIUS (not its diameter), so we need to
// double it to get the full-length scales
void CollisionVolume::InitSphere(float radius) {
	InitShape(Vec3(1.0f, 1.0f, 1.0f) * radius * 2.0f, Vec3(), TYPE_SPHERE, 1, AXIS_Z);
}

void CollisionVolume::InitBox(const Vec3& scales, const Vec3& offsets) {
	InitShape(scales, offsets, TYPE_BOX, 1, AXIS_Z);
}

void CollisionVolume::InitShape(const Vec3& scales, const Vec3& offsets, int vType, int tType, int pAxis) {
	axisOffsets = offsets;

	// make sure none of the scales are ever negative or zero
	//
	// if the clamped vector is <1, 1, 1> (ie. all scales were <= 1.0f)
	// then we assume a "default volume" is wanted and the unit/feature
	// instances will be assigned spheres (of size model->radius)
	Vec3 clampedScales = MaxVec(scales, Vec3(1.0f, 1.0f, 1.0f));

	volumeType = std::max(vType, 0) % (TYPE_SPHERE + 1);
	volumeAxes[0] = std::max(pAxis, 0) % (AXIS_Z + 1);

	// [0] is primary axis, [1] and [2] are secondary
	switch (volumeAxes[0]) {
		case AXIS_X: { volumeAxes[1] = AXIS_Y; volumeAxes[2] = AXIS_Z; } break;
		case AXIS_Y: { volumeAxes[1] = AXIS_X; volumeAxes[2] = AXIS_Z; } break;
		case AXIS_Z: { volumeAxes[1] = AXIS_X; volumeAxes[2] = AXIS_Y; } break;
	}

	FixTypeAndScale(clampedScales);
	SetAxisScales(clampedScales);
	SetBoundingRadius();
	useContHitTest = (tType == 1);
}

void CollisionVolume::SetBoundingRadius() {
	// set the radius of the minimum bounding sphere that encompasses this
	// custom collision volume (for early-out testing)
	switch (volumeType) {
		case TYPE_BOX: {
			// would be an over-estimation for cylinders
			volumeBoundingRadiusSq = halfAxisScalesSqr.x + halfAxisScalesSqr.y + halfAxisScalesSqr.z;
			volumeBoundingRadius = Sqrt(volumeBoundingRadiusSq);
		} break;
		case TYPE_CYLINDER: {
			const float prhs = Axis(halfAxisScales, volumeAxes[0]);   // primary axis half-scale
			const float sahs = Axis(halfAxisScales, volumeAxes[1]);   // 1st secondary axis half-scale
			const float sbhs = Axis(halfAxisScales, volumeAxes[2]);   // 2nd secondary axis half-scale
			const float mshs = std::max(sahs, sbhs);                  // max. secondary axis half-scale

			volumeBoundingRadiusSq = prhs * prhs + mshs * mshs;
			volumeBoundingRadius = Sqrt(volumeBoundingRadiusSq);
		} break;
		case TYPE_SPHERE: {
			volumeBoundingRadius = halfAxisScales.x;
			volumeBoundingRadiusSq = volumeBoundingRadius * volumeBoundingRadius;
		} break;
		case TYPE_ELLIPSOID: {
			volumeBoundingRadius = std::max(halfAxisScales.x, std::max(halfAxisScales.y, halfAxisScales.z));
			volumeBoundingRadiusSq = volumeBoundingRadius * volumeBoundingRadius;
		} break;
	}
}

void CollisionVolume::SetAxisScales(const Vec3& scales) {
	fullAxisScales = scales;
	halfAxisScales = fullAxisScales * 0.5f;
	halfAxisScalesSqr = Vec3(halfAxisScales.x * halfAxisScales.x, halfAxisScales.y * halfAxisScales.y, halfAxisScales.z * halfAxisScales.z);
	halfAxisScalesInv = Vec3(1.0f / halfAxisScales.x, 1.0f / halfAxisScales.y, 1.0f / halfAxisScales.z);
}

void CollisionVolume::FixTypeAndScale(Vec3& scales) {
	// NOTE:
	//   prevent Lua (which calls InitShape directly) from
	//   creating non-uniform spheres to emulate ellipsoids
	switch (volumeType) {
		case TYPE_SPHERE: {
			scales = Vec3(1.0f, 1.0f, 1.0f) * std::max(scales.x, std::max(scales.y, scales.z));
			return;
		} break;
		case TYPE_ELLIPSOID: {
			if (scales.x == scales.y && scales.y == scales.z) {
				volumeType = TYPE_SPHERE;
			} else {
				// disallow insane ellipsoids
				scales = MaxVec(scales, Vec3(1.0f, 1.0f, 1.0f) * std::max(scales.x, std::max(scales.y, scales.z)) * 0.02f);
			}
			return;
		} break;
		case TYPE_CYLINDER: {
			AxisRef(scales, volumeAxes[1]) = std::max(Axis(scales, volumeAxes[1]), Axis(scales, volumeAxes[2]));
			AxisRef(scales, volumeAxes[2]) = Axis(scales, volumeAxes[1]);
		} break;
		default: {
		} break;
	}
}

// CollisionVolume::GetPointSurfaceDistance(obj, lmp, mat, pos) without a piece
float CollisionVolume::GetPointSurfaceDistance(const Mat44& mat, const Vec3& relMidPos, const Vec3& p) const {
	Mat44 vm = mat;
	// SObj::GetTransformMatrix does not include this
	// (its translation component is pos, not midPos)
	vm.Translate(relMidPos);
	vm.Translate(axisOffsets);
	vm.InvertAffineInPlace();
	return GetPointSurfaceDistance(vm, p);
}

float CollisionVolume::GetPointSurfaceDistance(const Mat44& mv, const Vec3& p) const {
	// transform <p> from world- to volume-space
	Vec3 pv = mv.Mul(p);
	float d = 0.0f;

	switch (volumeType) {
		case TYPE_BOX: {
			// always clamp <pv> to box (!) surface
			// (so minimum distance is always zero)
			pv.x = float((int(pv.x >= 0.0f) * 2) - 1) * std::max(Fabs(pv.x), halfAxisScales.x);
			pv.y = float((int(pv.y >= 0.0f) * 2) - 1) * std::max(Fabs(pv.y), halfAxisScales.y);
			pv.z = float((int(pv.z >= 0.0f) * 2) - 1) * std::max(Fabs(pv.z), halfAxisScales.z);

			// calculate the closest surface point
			Vec3 pt;
			pt.x = std::clamp(pv.x, -halfAxisScales.x, halfAxisScales.x);
			pt.y = std::clamp(pv.y, -halfAxisScales.y, halfAxisScales.y);
			pt.z = std::clamp(pv.z, -halfAxisScales.z, halfAxisScales.z);

			d = (pv - pt).Length();
		} break;
		case TYPE_SPHERE: {
			const float l = pv.Length();
			d = std::max(l - volumeBoundingRadius, 0.0f);
		} break;
		case TYPE_CYLINDER: {
			switch (volumeAxes[0]) {
				case AXIS_X: { d = GetCylinderDistance(pv, 0, 1, 2); } break;
				case AXIS_Y: { d = GetCylinderDistance(pv, 1, 0, 2); } break;
				case AXIS_Z: { d = GetCylinderDistance(pv, 2, 0, 1); } break;
			}
		} break;
		case TYPE_ELLIPSOID: {
			d = GetEllipsoidDistance(pv);
		} break;
		default: break;
	}

	return d;
}

float CollisionVolume::GetCylinderDistance(const Vec3& pv, int axisA, int axisB, int axisC) const {
	const float pSq = (Axis(pv, axisB) * Axis(pv, axisB)) + (Axis(pv, axisC) * Axis(pv, axisC));
	const float rSq = (Axis(halfAxisScalesSqr, axisB) + Axis(halfAxisScalesSqr, axisC)) * 0.5f;

	float d = 0.0f;

	if (Axis(pv, axisA) >= -Axis(halfAxisScales, axisA) && Axis(pv, axisA) <= Axis(halfAxisScales, axisA)) {
		// case 1: point is between end-cap bounds along primary axis
		d = std::max(Sqrt(pSq) - Sqrt(rSq), 0.0f);
	} else {
		if (pSq <= rSq) {
			// case 2: point is outside end-cap bounds but inside inf-tube
			d = std::max(Fabs(Axis(pv, axisA)) - Axis(halfAxisScales, axisA), 0.0f);
		} else {
			// case 3: compute orthogonal distance to end-cap edge (rim)
			const float l = Square(Fabs(Axis(pv, axisA)) - Axis(halfAxisScales, axisA));
			d = Square(std::max(Sqrt(pSq) - Sqrt(rSq), 0.0f));
			d = Sqrt(l + d);
		}
	}

	return d;
}

// Newton's method according to http://wwwf.imperial.ac.uk/~rn/distance2ellipse.pdf
float CollisionVolume::GetEllipsoidDistance(const Vec3& pv) const {
	constexpr int MAX_ITERATIONS = 10;
	constexpr double THRESHOLD = 0.001;

	const Vec3& abc1 = halfAxisScales;    // {a, b, c}
	const Vec3& abc2 = halfAxisScalesSqr; // {a2, b2, c2}

	const Vec3 xyz1(Fabs(pv.x), Fabs(pv.y), Fabs(pv.z));                                    // {x, y, z}
	const Vec3 xyz1abc1(xyz1.x * abc1.x, xyz1.y * abc1.y, xyz1.z * abc1.z);                // {xa, yb, zc}
	const Vec3 xyz2abc2((xyz1.x * xyz1.x) / abc2.x, (xyz1.y * xyz1.y) / abc2.y, (xyz1.z * xyz1.z) / abc2.z);

	// bail if inside the ellipsoid
	if (xyz2abc2.Dot(Vec3(1.0f, 1.0f, 1.0f)) <= 1.0f) return 0.0f;

	// Initial guess
	float theta = LibmAtan2(abc1.x * xyz1.y, abc1.y * xyz1.x);
	float phi = LibmAtan2(xyz1.z, abc1.z * Sqrt(xyz2abc2.x + xyz2abc2.y));

	float currDist = 0.0f;
	float lastDist = 0.0f;

	// Iterations
	for (int i = 0; i < MAX_ITERATIONS; i++) {
		const float sint = Sin(theta);
		const float cost = Cos(theta);
		const float sinp = Sin(phi);
		const float cosp = Cos(phi);

		{
			const Vec3 angs(cosp * cost, cosp * sint, sinp);
			const Vec3 fxyz(abc1.x * angs.x - xyz1.x, abc1.y * angs.y - xyz1.y, abc1.z * angs.z - xyz1.z);

			lastDist = currDist;
			currDist = fxyz.Length();

			// (THRESHOLD is a double in the engine: the product is one too)
			if (double(Fabs(currDist - lastDist)) < THRESHOLD * double(currDist)) break;
		}

		const float sin2t = sint * sint;
		const float xacost_ybsint = xyz1abc1.x * cost + xyz1abc1.y * sint;
		const float xasint_ybcost = xyz1abc1.x * sint - xyz1abc1.y * cost;
		const float a2b2costsint = (abc2.x - abc2.y) * cost * sint;
		const float a2cos2t_b2sin2t_c2 = abc2.x * cost * cost + abc2.y * sin2t - abc2.z;

		const float d1 = a2b2costsint * cosp - xasint_ybcost;
		const float d2 = a2cos2t_b2sin2t_c2 * sinp * cosp - sinp * xacost_ybsint + xyz1abc1.z * cosp;

		// Derivative matrix
		const float a11 = (abc2.x - abc2.y) * (1 - 2 * sin2t) * cosp - xacost_ybsint;
		const float a12 = -a2b2costsint * sinp;
		const float a21 = 2 * a12 * cosp + sinp * xasint_ybcost;
		const float a22 = a2cos2t_b2sin2t_c2 * (1 - 2 * sinp * sinp) - cosp * xacost_ybsint - xyz1abc1.z;

		const float invDet = 1.0f / (a11 * a22 - a21 * a12);

		theta += (a12 * d2 - a22 * d1) * invDet;
		theta = std::clamp(theta, 0.0f, HALFPI);
		phi += (a21 * d1 - a11 * d2) * invDet;
		phi = std::clamp(phi, 0.0f, HALFPI);
	}

	return currDist;
}

DamageArray DamageArray::FromWeaponDef(const WeaponDef& wd, int numArmorTypes) {
	DamageArray da;
	da.numTypes = std::clamp(numArmorTypes, 1, MAX_ARMOR_TYPES);
	for (int i = 0; i < MAX_ARMOR_TYPES; ++i) da.damages[size_t(i)] = wd.Damage(i < da.numTypes ? i : 0);
	da.paralyzeDamageTime = wd.paralyzer ? std::max(0, ToInt(wd.paralyzeDamageTime)) : 0;
	da.impulseFactor = wd.impulseFactor;
	da.impulseBoost = wd.impulseBoost;
	da.craterMult = wd.craterMult;
	da.craterBoost = wd.craterBoost;
	da.craterAreaOfEffect = wd.craterAreaOfEffect;
	da.damageAreaOfEffect = wd.damageAreaOfEffect;
	da.edgeEffectiveness = wd.edgeEffectiveness;
	da.explosionSpeed = wd.explosionSpeed;
	return da;
}

}  // namespace commandsim
