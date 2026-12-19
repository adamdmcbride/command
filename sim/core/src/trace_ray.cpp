// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Rays and firing cones through the world (Game/TraceRay.cpp: TraceRay,
// TestCone, TestTrajectoryCone and their helpers), the quad-field walk they
// go by (CQuadField::GetQuadsOnRay, InsertUnitIf / RemoveUnitIf) and
// CGround::TrajectoryGroundCol. Operation for operation.
#include "barsim/sim.h"
#include "barsim/ray_cull.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace barsim {

// CQuadField::WorldPosToQuadFieldIdx
int Sim::WorldPosToQuadFieldIdx(const Vec3& p) const {
	return std::clamp(ToInt(p.z / float(quadSize_)), 0, numQuadsZ_ - 1) * numQuadsX_ + std::clamp(ToInt(p.x / float(quadSize_)), 0, numQuadsX_ - 1);
}

// std::clamp as libc++ writes it (Recoil's oracle is built with it): with hi < lo,
// which std::clamp forbids, a value below lo is lo and one above hi is hi. Spelt
// out so that the answer is the same with every standard library (libstdc++'s
// std::clamp may answer otherwise or stop on its assertion).
static inline float ClampLibcxx(float v, float lo, float hi) { return (v < lo) ? lo : ((hi < v) ? hi : v); }

// CQuadField::GetQuadsOnRay
void Sim::GetQuadsOnRay(const Vec3& start, const Vec3& dir, float length, std::vector<int>& queryQuads) const {
	queryQuads.clear();

	// Recoil 2026.11.06 (74b5dcb46, issue 3018): a negative or non-finite length is
	// a zero-length query (the "special case" below). Before, the ray ran backwards
	// with t clamped against the negative length (ClampLibcxx).
	if (EngineAtLeast(kEngine2026_11_06) && (!std::isfinite(length) || length < 0.0f)) length = 0.0f;

	const float quadSizeX = float(quadSize_);
	const float quadSizeZ = float(quadSize_);
	const float invQuadSizeX = 1.0f / quadSizeX;
	const float invQuadSizeZ = 1.0f / quadSizeZ;

	const Vec3 to = start + (dir * length);

	const bool noXdir = (std::floor(start.x * invQuadSizeX) == std::floor(to.x * invQuadSizeX));
	const bool noZdir = (std::floor(start.z * invQuadSizeZ) == std::floor(to.z * invQuadSizeZ));

	// special case
	if (noXdir && noZdir) {
		queryQuads.push_back(WorldPosToQuadFieldIdx(start));
		return;
	}

	// prevent div0
	if (noZdir) {
		int startX = std::clamp(ToInt(start.x * invQuadSizeX), 0, numQuadsX_ - 1);
		int finalX = std::clamp(ToInt(to.x * invQuadSizeX), 0, numQuadsX_ - 1);

		if (finalX < startX) std::swap(startX, finalX);

		const int row = std::clamp(ToInt(start.z * invQuadSizeZ), 0, numQuadsZ_ - 1) * numQuadsX_;

		for (int x = startX; x <= finalX; x++) queryQuads.push_back(row + x);
		return;
	}

	// iterate z-range; compute which columns (x) are touched for each row (z)
	float startZuc = start.z * invQuadSizeZ;
	float finalZuc = to.z * invQuadSizeZ;

	if (finalZuc < startZuc) std::swap(startZuc, finalZuc);

	const int startZ = std::clamp(ToInt(startZuc), 0, numQuadsZ_ - 1);
	const int finalZ = std::clamp(ToInt(finalZuc), 0, numQuadsZ_ - 1);

	const float invDirZ = 1.0f / dir.z;

	for (int z = startZ; z <= finalZ; z++) {
		float t0 = (float(z) * quadSizeZ - start.z) * invDirZ;
		float t1 = (float(z + 1) * quadSizeZ - start.z) * invDirZ;

		if ((startZuc < 0 && z == 0) || (startZuc >= float(numQuadsZ_) && z == finalZ))
			t0 = ((startZuc) * quadSizeZ - start.z) * invDirZ;

		if ((finalZuc < 0 && z == 0) || (finalZuc >= float(numQuadsZ_) && z == finalZ))
			t1 = ((finalZuc + 1) * quadSizeZ - start.z) * invDirZ;

		t0 = ClampLibcxx(t0, 0.0f, length);
		t1 = ClampLibcxx(t1, 0.0f, length);

		int startX = std::clamp(ToInt((dir.x * t0 + start.x) * invQuadSizeX), 0, numQuadsX_ - 1);
		int finalX = std::clamp(ToInt((dir.x * t1 + start.x) * invQuadSizeX), 0, numQuadsX_ - 1);

		if (finalX < startX) std::swap(startX, finalX);

		const int row = std::clamp(z, 0, numQuadsZ_ - 1) * numQuadsX_;

		for (int x = startX; x <= finalX; x++) queryQuads.push_back(row + x);
	}
}

// CQuadField::InsertUnitIf: put the unit into the cell at <wpos> too
bool Sim::QuadInsertUnitIf(Unit& unit, const Vec3& wpos) {
	const int wposQuadIdx = WorldPosToQuadFieldIdx(wpos);
	const int uposQuadIdx = WorldPosToQuadFieldIdx(unit.pos);

	// do nothing if unit already exists in cell containing <wpos>
	if (wposQuadIdx == uposQuadIdx) return false;

	// unit might also be overlapping the cell, so test for uniqueness
	if (std::find(unit.quads.begin(), unit.quads.end(), wposQuadIdx) != unit.quads.end()) return false;

	std::vector<int>& cell = quadUnits_[size_t(wposQuadIdx)];
	if (std::find(cell.begin(), cell.end(), unit.id) == cell.end()) QuadAdd(wposQuadIdx, unit);
	unit.quads.push_back(wposQuadIdx);
	unit.quadCount = uint8_t(std::min<size_t>(unit.quads.size(), 255));
	return true;
}

// CQuadField::RemoveUnitIf
bool Sim::QuadRemoveUnitIf(Unit& unit, const Vec3& wpos) {
	const int wposQuadIdx = WorldPosToQuadFieldIdx(wpos);
	const int uposQuadIdx = WorldPosToQuadFieldIdx(unit.pos);

	// do nothing if unit now exists in cell containing <wpos>
	// (meaning it must have somehow moved since InsertUnitIf)
	if (wposQuadIdx == uposQuadIdx) return false;

	std::vector<int> quads;
	GetQuads(unit.pos, unit.radius, quads);

	// do nothing if the cells touched by unit now contain <wpos>
	if (std::find(quads.begin(), quads.end(), wposQuadIdx) != quads.end()) return false;

	// spring::VectorErase: the last takes its place
	const auto qit = std::find(unit.quads.begin(), unit.quads.end(), wposQuadIdx);
	if (qit == unit.quads.end()) return false;
	*qit = unit.quads.back();
	unit.quads.pop_back();
	unit.quadCount = uint8_t(std::min<size_t>(unit.quads.size(), 255));

	QuadDrop(wposQuadIdx, unit);
	return true;
}

// Does a line certainly pass a unit by (ray_cull.h)?
bool Sim::RayMissesUnit(const Unit& u, const Vec3& pos, const Vec3& dir, float dirSq, float length) const {
	if (u.rayReach < 0.0f) {
		const bool tree = u.cs.colVol.defaultToPieceTree;
		u.rayTree = tree;
		if (tree && !u.cs.modelBoundsSet) {
			u.rayReach = std::numeric_limits<float>::infinity();
		} else {
			UnitRayBounds(tree ? u.cs.modelBounds : u.cs.colVol, tree ? Vec3() : u.cs.relMidPos, u.rayReach, u.raySlack);
		}
	}
	return RayMissesReach(u.pos, u.rayReach, u.raySlack, pos, dir, dirSq, length);
}

const Unit* Sim::RayBlockerIn(const Unit& owner, const std::vector<int>& quads) {
	if (rayBlockers_.size() < units_.size()) rayBlockers_.resize(units_.size(), -1);   // (slow_targets.cpp: never by two threads)
	const Unit* u = GetUnit(rayBlockers_[size_t(owner.id)]);
	if (u == nullptr) return nullptr;
	for (const int q : u->quads) {
		if (std::find(quads.begin(), quads.end(), q) != quads.end()) return u;
	}
	return nullptr;
}

// Is TraceRay(...) < traceLength, for flags without the ground? (Not in
// Recoil, which takes TraceRay's answer and only looks at that.) Anything at
// all on the line settles it, so it is an "or" over the objects in which the
// order does not matter, and what was in this owner's way last time is tried
// first.
bool Sim::TraceRayBlocked(const Vec3& pos, const Vec3& dir, float traceLength, int traceFlags, int allyTeam, const Unit& owner) {
	const bool scanForEnemies  = ((traceFlags & COLLISION_NOENEMIES   ) == 0);
	const bool scanForAllies   = ((traceFlags & COLLISION_NOFRIENDLIES) == 0);
	const bool scanForFeatures = ((traceFlags & COLLISION_NOFEATURES  ) == 0);
	const bool scanForNeutrals = ((traceFlags & COLLISION_NONEUTRALS  ) == 0);
	const bool scanForCloaked  = ((traceFlags & COLLISION_NOCLOAKED   ) == 0);
	const bool scanForAnyUnits = scanForEnemies || scanForAllies || scanForNeutrals || scanForCloaked;

	if (dir.Equals(Vec3())) return !(-1.0f >= traceLength);
	if (!scanForFeatures && !scanForAnyUnits) return !(traceLength >= traceLength);

	CollisionQuery cq;
	static thread_local std::vector<int> quads;
	GetQuadsOnRay(pos, dir, traceLength, quads);

	const float dirSq = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
	const Vec3 end = pos + dir * traceLength;

	const auto unitBlocks = [&](const Unit& u) {
		if (u.id == owner.id) return false;   // (it may be a copy: slow_targets.cpp)
		const bool ally = (u.allyTeam == allyTeam);
		if (!(scanForAllies && ally) && !(scanForEnemies && !ally) && !scanForNeutrals) return false;
		if (RayMissesUnit(u, pos, dir, dirSq, traceLength)) return false;
		if (!u.cs.rayCollidable) return false;
		if (!(scanForAllies && ally) && !(scanForEnemies && !ally) && !u.cs.neutral) return false;
		return DetectHitUnit(u, UnitTransformMatrix(u), pos, end, &cq, true) && !(cq.GetHitPosDist(pos, dir) >= traceLength);
	};

	if (scanForAnyUnits) {
		const Unit* u = RayBlockerIn(owner, quads);
		if (u != nullptr && unitBlocks(*u)) return true;
	}

	if (scanForFeatures) {
		for (const int quadIdx : quads) {
			for (const int id : quadFeatures_[size_t(quadIdx)]) {
				const Feature* f = FindFeature(id);
				if (f == nullptr || !f->cs.rayCollidable) continue;
				if (DetectHitFeature(*f, FeatureTransformMatrix(*f), pos, end, &cq, true) && !(cq.GetHitPosDist(pos, dir) >= traceLength)) return true;
			}
		}
	}

	if (scanForAnyUnits) {
		for (const int quadIdx : quads) {
			for (const int id : quadUnits_[size_t(quadIdx)]) {
				const Unit* u = GetUnit(id);
				if (u == nullptr || !unitBlocks(*u)) continue;
				rayBlockers_[size_t(owner.id)] = id;
				return true;
			}
		}
	}

	return false;
}

bool Sim::TraceRayBlockedFrom(int ownerUnitId, const Vec3& pos, const Vec3& dir, float length, int traceFlags) {
	const Unit* owner = GetUnit(ownerUnitId);
	return owner != nullptr && TraceRayBlocked(pos, dir, length, traceFlags, owner->allyTeam, *owner);
}

// TraceRay::TraceRay(pos, dir, length, flags, allyTeam, owner, hitUnit, hitFeature, hitColQuery)
float Sim::TraceRay(const Vec3& pos, const Vec3& dir, float traceLength, int traceFlags, int allyTeam, const Unit* owner,
                    int& hitUnit, int& hitFeature, CollisionQuery* hitColQuery) {
	// NOTE:
	//   the bits here and in Test*Cone are interpreted as "do not scan for {enemy,friendly,...}
	//   objects in quads" rather than "return false if ray hits an {enemy,friendly,...} object"
	//   consequently a weapon with (e.g.) avoidFriendly=true that wants to check whether it has
	//   a free line of fire should *not* set the NOFRIENDLIES bit in its trace-flags, etc
	const bool scanForEnemies  = ((traceFlags & COLLISION_NOENEMIES   ) == 0);
	const bool scanForAllies   = ((traceFlags & COLLISION_NOFRIENDLIES) == 0);
	const bool scanForFeatures = ((traceFlags & COLLISION_NOFEATURES  ) == 0);
	const bool scanForNeutrals = ((traceFlags & COLLISION_NONEUTRALS  ) == 0);
	const bool scanForGround   = ((traceFlags & COLLISION_NOGROUND    ) == 0);
	const bool scanForCloaked  = ((traceFlags & COLLISION_NOCLOAKED   ) == 0);

	const bool scanForAnyUnits = scanForEnemies || scanForAllies || scanForNeutrals || scanForCloaked;

	hitFeature = -1;
	hitUnit = -1;

	// (float3::operator==: equal within the comparison epsilon)
	if (dir.Equals(Vec3())) return -1.0f;

	if (scanForFeatures || scanForAnyUnits) {
		CollisionQuery cq;

		ScratchList quadList(*this);
		std::vector<int>& quads = quadList.list;
		GetQuadsOnRay(pos, dir, traceLength, quads);

		// locally point somewhere non-NULL; we cannot pass hitColQuery
		// to DetectHit directly because each call resets it internally
		if (hitColQuery == nullptr) hitColQuery = &cq;

		// feature intersection
		if (scanForFeatures) {
			for (const int quadIdx : quads) {
				// (a copy: nothing in the loop changes the cell, but stay safe)
				const std::vector<int>& cell = quadFeatures_[size_t(quadIdx)];
				for (size_t i = 0; i < cell.size(); ++i) {
					const Feature* f = FindFeature(cell[i]);
					if (f == nullptr) continue;

					// NOTE:
					//   if f is non-blocking, ProjectileHandler will not test
					//   for collisions with projectiles so we can skip it here
					if (!f->cs.rayCollidable) continue;

					if (DetectHitFeature(*f, FeatureTransformMatrix(*f), pos, pos + dir * traceLength, &cq, true)) {
						const float len = cq.GetHitPosDist(pos, dir);

						// we want the closest feature (intersection point) on the ray
						if (len >= traceLength) continue;

						traceLength = len;
						hitFeature = f->id;
						*hitColQuery = cq;
					}
				}
			}
		}

		// unit intersection
		if (scanForAnyUnits) {
			const float dirSq = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;

			for (const int quadIdx : quads) {
				const std::vector<int>& cell = quadUnits_[size_t(quadIdx)];
				for (size_t i = 0; i < cell.size(); ++i) {
					const Unit* u = GetUnit(cell[i]);
					if (u == nullptr) continue;
					if (owner != nullptr && u->id == owner->id) continue;

					// (not in Recoil: most units of the quads are nowhere near the line)
					if (RayMissesUnit(*u, pos, dir, dirSq, traceLength)) continue;

					if (!u->cs.rayCollidable) continue;

					bool doHitTest = false;

					doHitTest |= (scanForAllies   && u->allyTeam == allyTeam);
					doHitTest |= (scanForEnemies  && u->allyTeam != allyTeam);
					doHitTest |= (scanForNeutrals && u->cs.neutral);
					// (scanForCloaked && u->IsCloaked(): nothing cloaks yet)

					if (!doHitTest) continue;

					if (DetectHitUnit(*u, UnitTransformMatrix(*u), pos, pos + dir * traceLength, &cq, true)) {
						const float len = cq.GetHitPosDist(pos, dir);

						// we want the closest unit (intersection point) on the ray
						if (len >= traceLength) continue;

						traceLength = len;
						hitUnit = u->id;
						*hitColQuery = cq;
					}
				}
			}

			// units override features, so feature != null implies no unit was hit
			if (hitUnit >= 0) hitFeature = -1;
		}
	}

	if (scanForGround) {
		// ground intersection
		const float groundLength = LineGroundCol(pos, pos + dir * traceLength);

		// (UPSTREAM-SYNC 70ed4600e, 2026.09.03: 0, a ray that starts underground, blocks it too)
		if (traceLength > groundLength && (groundLength > 0.0f || (groundLength == 0.0f && EngineAtLeast(kEngine2026_09_03)))) {
			traceLength = groundLength;
			hitUnit = -1;
			hitFeature = -1;
		}
	}

	// no intersection if no decrease in length
	return traceLength;
}

// TestConeHelper: true if the object is in the firing cone
bool Sim::TestConeHelperUnit(const Vec3& tstPos, const Vec3& tstDir, float length, float spread, const Unit& obj) {
	const CollisionVolume& cv = obj.cs.colVol;

	// CollisionVolume::GetWorldSpacePos: midPos + GetObjectSpaceVec(axisOffsets)
	const Vec3& o = cv.axisOffsets;
	const Vec3 cvRelVec = (UnitMidPos(obj) + ((obj.frontdir * o.z) + (obj.rightdir * o.x) + (obj.updir * o.y))) - tstPos;

	const float cvRelDst = std::clamp(cvRelVec.Dot(tstDir), 0.0f, length);
	const float coneSize = cvRelDst * spread + 1.0f;

	// theoretical impact position assuming no spread
	const Vec3 hitVec = tstDir * cvRelDst;
	const Vec3 hitPos = tstPos + hitVec;

	bool ret = false;
	const Mat44 m = UnitTransformMatrix(obj);
	ret = ret || ((cv.GetPointSurfaceDistance(m, obj.cs.relMidPos, tstPos) - coneSize) <= 0.0f);
	ret = ret || ((cv.GetPointSurfaceDistance(m, obj.cs.relMidPos, hitPos) - coneSize) <= 0.0f);
	return ret;
}

bool Sim::TestConeHelperFeature(const Vec3& tstPos, const Vec3& tstDir, float length, float spread, const Feature& obj) {
	const CollisionVolume& cv = obj.cs.colVol;

	const Vec3& o = cv.axisOffsets;
	const Vec3 cvRelVec = (FeatureMidPos(obj) + ((obj.cs.frontdir * o.z) + (obj.cs.rightdir * o.x) + (obj.cs.updir * o.y))) - tstPos;

	const float cvRelDst = std::clamp(cvRelVec.Dot(tstDir), 0.0f, length);
	const float coneSize = cvRelDst * spread + 1.0f;

	const Vec3 hitVec = tstDir * cvRelDst;
	const Vec3 hitPos = tstPos + hitVec;

	bool ret = false;
	const Mat44 m = FeatureTransformMatrix(obj);
	ret = ret || ((cv.GetPointSurfaceDistance(m, obj.cs.relMidPos, tstPos) - coneSize) <= 0.0f);
	ret = ret || ((cv.GetPointSurfaceDistance(m, obj.cs.relMidPos, hitPos) - coneSize) <= 0.0f);
	return ret;
}

// TestTrajectoryConeHelper: true if the object is in the firing trajectory
bool Sim::TestTrajectoryConeHelper(const Vec3& tstPos, const Vec3& tstDir, float length, float linear, float quadratic, float spread,
                                   float baseSize, const Unit* unit, const Feature* feature) {
	// trajectory is a parabola f(x)=a*x*x + b*x with
	// parameters a = quadratic, b = linear, and c = 0
	// (x = objDst1D, negative values represent objects
	// "behind" the testee whose collision volumes might
	// still be intersected by its trajectory arc)
	const CollisionVolume& cv = (unit != nullptr) ? unit->cs.colVol : feature->cs.colVol;
	const Vec3& o = cv.axisOffsets;
	const Vec3 cvWorldPos = (unit != nullptr)
		? (UnitMidPos(*unit) + ((unit->frontdir * o.z) + (unit->rightdir * o.x) + (unit->updir * o.y)))
		: (FeatureMidPos(*feature) + ((feature->cs.frontdir * o.z) + (feature->cs.rightdir * o.x) + (feature->cs.updir * o.y)));
	const Vec3 cvRelVec = cvWorldPos - tstPos;

	const float cvRelDst = std::clamp(cvRelVec.Dot(tstDir), 0.0f, length);
	// (coneSize is computed and not used by the chord checks)
	(void)spread; (void)baseSize;

	// theoretical impact position assuming no spread
	// note that unlike TestConeHelper these positions
	// lie along curve f(x) here, not a straight line
	// (if object-distance is 0, tstPos == hitPos)
	const Vec3 hitVec = tstDir * cvRelDst;
	const Vec3 hitPos = (tstPos + hitVec) + (Vec3(0.0f, 1.0f, 0.0f) * (quadratic * cvRelDst * cvRelDst + linear * cvRelDst));
	Vec3 endPos;

	bool ret = false;
	CollisionQuery cq;

	// chord check to hitPos
	const Mat44 objTransform = (unit != nullptr) ? UnitTransformMatrix(*unit) : FeatureTransformMatrix(*feature);

	// use heuristic to choose which chord to check
	// if projectile is traveling upwards, check from muzzle to position
	// if projectile is traveling downwards, check from position to target
	if ((2 * quadratic * cvRelDst + linear) > 0) {
		if (unit != nullptr ? DetectHitUnit(*unit, objTransform, tstPos, hitPos, &cq, true)
		                    : DetectHitFeature(*feature, objTransform, tstPos, hitPos, &cq, true)) {
			ret = true;
		}
	} else {
		// only compute endPos if needed
		endPos = (tstPos + tstDir * length) + (Vec3(0.0f, 1.0f, 0.0f) * (quadratic * length * length + linear * length));
		if (unit != nullptr ? DetectHitUnit(*unit, objTransform, hitPos, endPos, &cq, true)
		                    : DetectHitFeature(*feature, objTransform, hitPos, endPos, &cq, true)) {
			ret = true;
		}
	}

	return ret;
}

// TraceRay::TestCone: true if an ally, a neutral or a feature is in the cone
bool Sim::TestCone(const Vec3& from, const Vec3& dir, float length, float spread, int allyteam, int traceFlags, const Unit* owner) {
	ScratchList quadList(*this);
	std::vector<int>& quads = quadList.list;
	GetQuadsOnRay(from, dir, length, quads);

	if (quads.empty()) return true;

	const bool scanForAllies   = ((traceFlags & COLLISION_NOFRIENDLIES) == 0);
	const bool scanForNeutrals = ((traceFlags & COLLISION_NONEUTRALS  ) == 0);
	const bool scanForFeatures = ((traceFlags & COLLISION_NOFEATURES  ) == 0);

	// (not in Recoil: what was in this owner's way last time first; the test is
	// an "or" over the objects, so the order does not matter)
	if (owner != nullptr && scanForAllies) {
		const Unit* u = RayBlockerIn(*owner, quads);
		if (u != nullptr && u->allyTeam == allyteam && u->id != owner->id && u->cs.rayCollidable && TestConeHelperUnit(from, dir, length, spread, *u)) return true;
	}

	for (const int quadIdx : quads) {
		const std::vector<int>& cell = quadUnits_[size_t(quadIdx)];

		if (scanForAllies && QuadMayHave(quadIdx, allyteam)) {
			// (quad.teamUnits[allyteam]: the cell's units of that ally team)
			for (const int id : cell) {
				const Unit* u = GetUnit(id);
				if (u == nullptr || u->allyTeam != allyteam) continue;
				if (owner != nullptr && u->id == owner->id) continue;
				if (!u->cs.rayCollidable) continue;
				if (TestConeHelperUnit(from, dir, length, spread, *u)) {
					if (owner != nullptr) rayBlockers_[size_t(owner->id)] = id;
					return true;
				}
			}
		}

		if (scanForNeutrals) {
			for (const int id : cell) {
				const Unit* u = GetUnit(id);
				if (u == nullptr) continue;
				if (!u->cs.neutral) continue;
				if (owner != nullptr && u->id == owner->id) continue;
				if (!u->cs.rayCollidable) continue;
				if (TestConeHelperUnit(from, dir, length, spread, *u)) return true;
			}
		}

		if (scanForFeatures) {
			for (const int id : quadFeatures_[size_t(quadIdx)]) {
				const Feature* f = FindFeature(id);
				if (f == nullptr) continue;
				if (!f->cs.rayCollidable) continue;
				if (TestConeHelperFeature(from, dir, length, spread, *f)) return true;
			}
		}
	}

	return false;
}

// TraceRay::TestTrajectoryCone
bool Sim::TestTrajectoryCone(const Vec3& from, const Vec3& dir, float length, float linear, float quadratic, float spread, int allyteam,
                             int traceFlags, const Unit* owner) {
	ScratchList quadList(*this);
	std::vector<int>& quads = quadList.list;
	GetQuadsOnRay(from, dir, length, quads);

	if (quads.empty()) return true;

	const bool scanForAllies   = ((traceFlags & COLLISION_NOFRIENDLIES) == 0);
	const bool scanForNeutrals = ((traceFlags & COLLISION_NONEUTRALS  ) == 0);
	const bool scanForFeatures = ((traceFlags & COLLISION_NOFEATURES  ) == 0);

	// (not in Recoil: what was in this owner's way last time first; the test is
	// an "or" over the objects, so the order does not matter)
	if (owner != nullptr && scanForAllies) {
		const Unit* u = RayBlockerIn(*owner, quads);
		if (u != nullptr && u->allyTeam == allyteam && u->id != owner->id && u->cs.rayCollidable && TestTrajectoryConeHelper(from, dir, length, linear, quadratic, spread, 0.0f, u, nullptr)) return true;
	}

	for (const int quadIdx : quads) {
		const std::vector<int>& cell = quadUnits_[size_t(quadIdx)];

		// friendly units in this quad
		if (scanForAllies && QuadMayHave(quadIdx, allyteam)) {
			for (const int id : cell) {
				const Unit* u = GetUnit(id);
				if (u == nullptr || u->allyTeam != allyteam) continue;
				if (owner != nullptr && u->id == owner->id) continue;
				if (!u->cs.rayCollidable) continue;
				if (TestTrajectoryConeHelper(from, dir, length, linear, quadratic, spread, 0.0f, u, nullptr)) {
					if (owner != nullptr) rayBlockers_[size_t(owner->id)] = id;
					return true;
				}
			}
		}

		// neutral units in this quad
		if (scanForNeutrals) {
			for (const int id : cell) {
				const Unit* u = GetUnit(id);
				if (u == nullptr) continue;
				if (!u->cs.neutral) continue;
				if (owner != nullptr && u->id == owner->id) continue;
				if (!u->cs.rayCollidable) continue;
				if (TestTrajectoryConeHelper(from, dir, length, linear, quadratic, spread, 0.0f, u, nullptr)) return true;
			}
		}

		// features in this quad
		if (scanForFeatures) {
			for (const int id : quadFeatures_[size_t(quadIdx)]) {
				const Feature* f = FindFeature(id);
				if (f == nullptr) continue;
				if (!f->cs.rayCollidable) continue;
				if (TestTrajectoryConeHelper(from, dir, length, linear, quadratic, spread, 0.0f, nullptr, f)) return true;
			}
		}
	}

	return false;
}

// CGround::GetApproximateHeight: the centre height of the square
float Sim::GetApproximateHeight(float x, float z) const {
	const int sx = std::clamp(ToSquare(x / float(SQUARE_SIZE)), 0, map_.mapx - 1);
	const int sz = std::clamp(ToSquare(z / float(SQUARE_SIZE)), 0, map_.mapy - 1);
	return map_.center[size_t(sz) * size_t(map_.mapx) + size_t(sx)];
}

namespace {

// CGround's GetMapBoundaryIntersectionPoints(start, dir): the near and far
// parameters of the line's part inside the map, or (-1, -1)
void GetMapBoundaryIntersectionPoints(const Vec3& start, const Vec3& dir, float mapSizeX, float mapSizeZ, float& near, float& far) {
	const float rcpdirx = (dir.x != 0.0f) ? (1.0f / dir.x) : 10000.0f;
	const float rcpdirz = (dir.z != 0.0f) ? (1.0f / dir.z) : 10000.0f;

	// float3::maxxpos + 1, float3::maxzpos + 1
	const float mapwidth  = (mapSizeX - 1.0f) + 1.0f;
	const float mapheight = (mapSizeZ - 1.0f) + 1.0f;

	// x component
	float xl1 = (     0.0f - start.x) * rcpdirx;
	float xl2 = (mapwidth  - start.x) * rcpdirx;
	float xnear = std::min(xl1, xl2);
	float xfar  = std::max(xl1, xl2);

	// z component
	float zl1 = (     0.0f - start.z) * rcpdirz;
	float zl2 = (mapheight - start.z) * rcpdirz;
	float znear = std::min(zl1, zl2);
	float zfar  = std::max(zl1, zl2);

	// both
	near = std::max(xnear, znear);
	far  = std::min(xfar, zfar);

	if (far < 0.0f || far < near) {
		// outside of boundary
		near = -1.0f;
		far = -1.0f;
	}
}

}  // namespace

// CGround::TrajectoryGroundCol
float Sim::TrajectoryGroundCol(const Vec3& trajStartPos, const Vec3& trajTargetDir, float length, float linCoeff, float qdrCoeff) const {
	// trajTargetDir should be the normalized xz-vector from <trajStartPos> to the target
	const Vec3 dir(trajTargetDir.x, linCoeff, trajTargetDir.z);
	const Vec3 alt = Vec3(0.0f, 1.0f, 0.0f) * qdrCoeff;

	// limit checking to the in-map part of the line
	float ipsx = 0.0f, ipsy = 0.0f;
	GetMapBoundaryIntersectionPoints(trajStartPos, dir * length, float(map_.mapx * SQUARE_SIZE), float(map_.mapy * SQUARE_SIZE), ipsx, ipsy);

	// outside map
	if (ipsy < 0.0f) return -1.0f;

	const float minDist = length * std::max(0.0f, ipsx);
	const float maxDist = length * std::min(1.0f, ipsy);

	for (float dist = minDist; dist < maxDist; dist += float(SQUARE_SIZE)) {
		const Vec3 pos = (trajStartPos + dir * dist) + (alt * dist * dist);

		if (GetApproximateHeight(pos.x, pos.z) > pos.y) return dist;
	}

	return -1.0f;
}

}  // namespace barsim

namespace barsim {

// LuaSyncedRead's TraceRayImpl (Recoil 2026.09.03, 092cb0a04)
void Sim::TraceRayObjects(const Vec3& pos, const Vec3& dir, float maxLen, bool units, bool features,
                          const std::function<bool(const Unit&)>& seeUnit, const std::function<bool(const Feature&)>& seeFeature,
                          std::vector<RayObjectHit>& hits) {
	hits.clear();
	std::vector<int> quads;
	GetQuadsOnRay(pos, dir, maxLen, quads);
	std::set<int> testedUnits, testedFeatures;
	const Vec3 end = pos + dir * maxLen;
	for (const int qi : quads) {
		if (units) {
			for (const int id : quadUnits_[size_t(qi)]) {
				const Unit* u = GetUnit(id);
				if (u == nullptr || !u->cs.rayCollidable) continue;
				if (!testedUnits.insert(id).second) continue;
				if (!seeUnit(*u)) continue;
				CollisionQuery cq;
				if (DetectHitUnit(*u, UnitTransformMatrix(*u), pos, end, &cq, true)) {
					const float len = cq.GetHitPosDist(pos, dir);
					if (len > maxLen) continue;   // (Recoil: "possibly a bug in CCollisionHandler::DetectHit?")
					hits.push_back({len, id, false});
				}
			}
		}
		if (features) {
			for (const int id : quadFeatures_[size_t(qi)]) {
				const Feature* f = GetFeature(id);
				if (f == nullptr || !f->cs.rayCollidable) continue;
				if (!testedFeatures.insert(id).second) continue;
				if (!seeFeature(*f)) continue;
				CollisionQuery cq;
				if (DetectHitFeature(*f, FeatureTransformMatrix(*f), pos, end, &cq, true)) {
					const float len = cq.GetHitPosDist(pos, dir);
					if (len > maxLen) continue;
					hits.push_back({len, id, true});
				}
			}
		}
	}
	std::stable_sort(hits.begin(), hits.end(), [](const RayObjectHit& a, const RayObjectHit& b) { return a.length < b.length; });
}

}  // namespace barsim
