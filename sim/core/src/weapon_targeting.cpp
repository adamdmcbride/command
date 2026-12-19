// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What a weapon may shoot at (Sim/Weapons/Weapon.cpp: TestTarget, TestRange,
// CheckTargetAngleConstraint, GetTargetBorderPos, HaveFreeLineOfFire,
// GetShapedWeaponRange, GetRange2D; the subclasses' overrides of them) and
// which enemy it picks by itself (CGameHelper::GenerateWeaponTargets).
//
// Line of sight is not in the sim. Every place Recoil asks for a unit's
// losStatus goes through Sim::WeaponLosStatus, which answers "in sight".
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

// THE line-of-sight hook: CUnit::losStatus[allyTeam]. No line of sight yet,
// so every unit is seen by everyone (and has been).
// Call sites: WeaponTestTarget, GenerateWeaponTargets, UnitErrorPos
// (CUnit::GetErrorVector, for CWeapon::GetUnitPositionWithError and
// CMobileCAI's attack orders), CommandAIUpdateTargetLostTimer,
// GetClosestValidTarget / GetEnemyUnits (mobile_attack_cai.cpp).
unsigned Sim::WeaponLosStatus(const Unit& target, int allyTeam) const {
	// (unit_los.cpp: all four bits while line of sight is off, see Sim::EnableLos)
	return UnitLosStatus(target, allyTeam) & (LOS_INLOS | LOS_INRADAR | LOS_PREVLOS | LOS_CONTRADAR);
}

// CSolidObject::GetAimPos
Vec3 Sim::UnitAimPos(const Unit& u) const {
	// CSolidObject::aimPos (see UnitCombatState::midPos)
	if (u.pos.Same(u.cs.midAimSyncPos)) return u.cs.aimPos;
	const Vec3& r = u.cs.relAimPos;
	return u.pos + (u.frontdir * r.z) + (u.rightdir * r.x) + (u.updir * r.y);
}

// CUnit::GetErrorPos(allyteam, aiming): where the ally team believes the unit
// is. GetErrorVector is the zero vector for a unit in sight (or allied).
Vec3 Sim::UnitErrorPos(const Unit& u, int allyTeam, bool aiming) const {
	const Vec3 base = aiming ? UnitAimPos(u) : UnitMidPos(u);

	const unsigned atSightMask = WeaponLosStatus(u, allyTeam);
	const bool isVisible = ((atSightMask & LOS_INLOS) != 0) || AlliedAllyTeams(allyTeam, u.allyTeam);
	if (isVisible) {
		// (isVisible || seenGhost): errorMult stays 0
		return base + (u.posErrorVector * 0.0f);
	}
	// (not reached while WeaponLosStatus answers "in sight": the radar error
	// sizes come with line of sight)
	return base + UnitErrorVector(u, allyTeam);
}

// CSolidObject::IsUnderWater / IsInWater, as the sim keeps them

// CWeapon::TargetUnderWater / TargetInWater
bool Sim::WeaponTargetUnderWater(const Vec3& tgtPos, const WeaponTarget& target) const {
	switch (target.type) {
		case WeaponTarget::None: return false;
		case WeaponTarget::Unit: {
			const Unit* t = GetUnit(target.unitId);
			return (t != nullptr) && t->underWater;
		}
		case WeaponTarget::Pos: return (tgtPos.y < 0.0f); // consistent with CSolidObject::IsUnderWater (LT)
		case WeaponTarget::Intercept: {
			const Projectile* p = FindProjectile(target.interceptId);
			return (p != nullptr) && (p->pos.y < 0.0f);
		}
	}
	return false;
}

bool Sim::WeaponTargetInWater(const Vec3& tgtPos, const WeaponTarget& target) const {
	switch (target.type) {
		case WeaponTarget::None: return false;
		case WeaponTarget::Unit: {
			const Unit* t = GetUnit(target.unitId);
			return (t != nullptr) && t->inWater;
		}
		case WeaponTarget::Pos: return (tgtPos.y <= 0.0f); // consistent with CSolidObject::IsInWater (LE)
		case WeaponTarget::Intercept: {
			const Projectile* p = FindProjectile(target.interceptId);
			return (p != nullptr) && (p->pos.y <= 0.0f);
		}
	}
	return false;
}

// CWeapon::TestTarget: test if the weapon is able to attack an enemy/mapspot
// just by its properties (no range check, no FreeLineOfFire check, ...)
bool Sim::WeaponTestTarget(const Unit& owner, const Weapon& w, const Vec3& tgtPos, const WeaponTarget& trg) const {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const bool canManualFire = (owner.cs.def != nullptr) && owner.cs.def->canManualFire;

	if (w.type == WeaponType::TorpedoLauncher && !w.dropTorpedoes) {
		// CTorpedoLauncher::TestTarget
		// land- or air-based launchers cannot target anything not in water
		if (w.weaponMuzzlePos.y > 0.0f && !WeaponTargetInWater(tgtPos, trg)) return false;
		// water-based launchers cannot target anything not in water unless submissile
		if (w.weaponMuzzlePos.y <= 0.0f && !weaponDef.subMissile && !WeaponTargetInWater(tgtPos, trg)) return false;
	}

	// CBombDropper::TestTarget: bombs reach partially submerged targets
	if (w.type == WeaponType::AircraftBomb && WeaponTargetUnderWater(tgtPos, trg)) return false;
	// assume we can drop torpedoes on any partially or fully submerged target
	if (w.dropTorpedoes && !WeaponTargetInWater(tgtPos, trg)) return false;

	if ((trg.isManualFire != weaponDef.manualFire) && canManualFire) return false;

	switch (trg.type) {
		case WeaponTarget::None: {
			return true;
		} break;
		case WeaponTarget::Unit: {
			const Unit* unit = GetUnit(trg.unitId);
			if (unit == nullptr || unit->id == owner.id) return false;
			const uint32_t category = (unit->cs.def != nullptr) ? unit->cs.def->category : 0u;
			if ((category & w.onlyTargetCategory) == 0) return false;
			if (unit->isDead && !combatRules_.fireAtKilled) return false;
			if (unit->crashing && !combatRules_.fireAtCrashing) return false;
			if ((WeaponLosStatus(*unit, owner.allyTeam) & (LOS_INLOS | LOS_INRADAR)) == 0) return false;
			if (!trg.isUserTarget && unit->cs.neutral && owner.fireState < FIRESTATE_FIREATNEUTRAL) return false;
			// don't fire at allied targets
			if (!trg.isUserTarget && AlliedAllyTeams(owner.allyTeam, unit->allyTeam)) return false;

			// (modInfo.targetableTransportedUnits: off in BAR)
			if (unit->tr.transporterId >= 0) return false;
		} break;
		case WeaponTarget::Pos: {
			if (!weaponDef.canAttackGround) return false;
		} break;
		case WeaponTarget::Intercept: {
			const Projectile* p = FindProjectile(trg.interceptId);
			if (p == nullptr) return false;
			if (weaponDef.interceptSolo && p->targeted) return false;
			if (!weaponDef.interceptor) return false;
			// CWeaponProjectile::CanBeInterceptedBy
			if ((defs_.combat.weaponDefs[size_t(p->weaponDefIndex)].targetable & weaponDef.interceptor) == 0) return false;
		} break;
	}

	// interceptor can only target projectiles!
	if (trg.type != WeaponTarget::Intercept && weaponDef.interceptor) return false;

	// water weapon checks
	if (!weaponDef.waterWeapon) {
		const bool ownerUnderWater = owner.underWater;
		// we cannot pick targets underwater, check where target is in relation to us
		if (!ownerUnderWater && WeaponTargetUnderWater(tgtPos, trg)) return false;
		// if we are underwater but target is *not* in water, fireSubmersed gets checked
		if (ownerUnderWater && WeaponTargetInWater(tgtPos, trg)) return false;
	}

	return true;
}

// CWeapon::CheckTargetAngleConstraint
bool Sim::WeaponCheckTargetAngleConstraint(const Unit& owner, const Weapon& w, const Vec3& worldTargetDir, const Vec3& worldWeaponDir) const {
	// check makes no sense for a degenerate worldTargetDir
	if (worldTargetDir.Same(Vec3())) return true;

	if (w.onlyForward) {
		if (w.maxForwardAngleDif > -1.0f) {
			// if we are not a turret, we care about our owner's direction
			if (owner.frontdir.Dot(worldTargetDir) < w.maxForwardAngleDif) return false;
		}
	} else {
		if (w.maxMainDirAngleDif > -1.0f) {
			if (worldWeaponDir.Dot(worldTargetDir) < w.maxMainDirAngleDif) return false;
		}
	}

	return true;
}

// CCannon::GetStaticRange2D
namespace {
float CannonCalcRange2D(float heightDiff, float speedFactor, float smoothHeight, float speed, float gravity, float rangeFactor, float heightFactor) {
	// speed in one direction in max-range case
	const float speed2D = speed * speedFactor;
	const float sqSpeed2D = speed2D * speed2D;

	// take advantage of height-boost factor if firing downhill
	if (heightDiff < -smoothHeight) {
		heightDiff *= heightFactor;
	} else if (heightDiff < 0.0f) {
		// smooth a bit; f(0) == 1, f(smoothHeight) == hbFactor
		heightDiff *= (1.0f + (heightFactor - 1.0f) * -heightDiff / smoothHeight);
	}

	const float root = sqSpeed2D + 2.0f * gravity * heightDiff;

	if (root < 0.0f) return 0.0f;

	return (rangeFactor * (sqSpeed2D + speed2D * Sqrt(root)) / -gravity);
}
}  // namespace

float CannonGetStaticRange2D(float baseRange, float modHeightDiff, float projSpeed, float projGravity, float rangeBoost, float heightBoost) {
	// if called from GetRange2D(), the range-boost factor (.x) is already known
	if (rangeBoost > 0.0f) return CannonCalcRange2D(modHeightDiff, 0.7071067f, 100.0f, projSpeed, projGravity, rangeBoost, heightBoost);

	// otherwise need to determine it from scratch as though calling UpdateRange
	const float wdRangeExclBoost = CannonCalcRange2D(0.0f, 0.7071067f, 100.0f, projSpeed, projGravity, 1.0f, heightBoost);
	const float wdRangeBoostFact = std::clamp(baseRange / wdRangeExclBoost, 0.0f, 1.0f);

	float wdHeightBoostFact = heightBoost;

	if (wdHeightBoostFact < 0.0f && wdRangeBoostFact > 0.0f) wdHeightBoostFact = (2.0f - wdRangeBoostFact) / Sqrt(wdRangeBoostFact);

	return CannonCalcRange2D(modHeightDiff, 0.7071067f, 100.0f, projSpeed, projGravity, wdRangeBoostFact, wdHeightBoostFact);
}

// CWeapon::GetRange2D(boost, ydiff) and its overrides
float Sim::WeaponGetRange2D(const Weapon& w, float boost, float ydiff) const {
	switch (w.type) {
		case WeaponType::Cannon: {
			// CCannon::GetRange2D(ydiff, rangeBoostFactor, heightBoostFactor) + boost
			return CannonGetStaticRange2D(w.range, ydiff, w.projectileSpeed, w.gravity, w.rangeBoostFactor, w.heightBoostFactor) + boost;
		}
		case WeaponType::StarburstLauncher: {
			// CStarburstLauncher::GetRange2D
			return boost + w.range + (ydiff * defs_.combat.weaponDefs[size_t(w.def)].heightMod);
		}
		default: break;
	}
	const float rangeSq = Square(w.range + boost); // c^2 (hyp)
	const float ydiffSq = Square(ydiff); // b^2 (opp)
	const float root = rangeSq - ydiffSq; // a^2 (adj)
	return Sqrt(std::max(root, 0.0f));
}

// CWeapon::GetShapedWeaponRange
float Sim::WeaponGetShapedWeaponRange(const Weapon& w, const Vec3& dir, float maxLength) const {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	maxLength = std::max(maxLength, 1e-6f); // prevent possible NaNs
	// Cylinder firing
	if (weaponDef.cylinderTargeting > 0.01f) {
		const float invSinA = ISqrt(1.0f - dir.y * dir.y);
		maxLength = std::min(Fabs(maxLength * invSinA), Fabs(maxLength * weaponDef.cylinderTargeting / dir.y));
	}
	// Ellipsoid firing
	else if (weaponDef.heightMod != 1.0f) {
		const float maxVertLen = maxLength / std::max(weaponDef.heightMod, 1e-6f);
		maxLength = ISqrt(Square(dir.x / maxLength) + Square(dir.z / maxLength) + Square(dir.y / maxVertLen));
	}
	return maxLength;
}

// CWeapon::TestRange and CBeamLaser::TestRange: test if the enemy/mapspot is in range/angle
bool Sim::WeaponTestRange(const Unit& owner, const Weapon& w, const Vec3& tgtPos, const WeaponTarget& trg) const {
	if (w.IsBombDropper()) return BombTestRange(owner, w, tgtPos);
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	// NOTE: mainDir is in unit-space
	const Vec3 worldMainDir = (owner.frontdir * w.mainDir.z) + (owner.rightdir * w.mainDir.x) + (owner.updir * w.mainDir.y);

	if (w.type == WeaponType::BeamLaser || w.type == WeaponType::LightningCannon) {
		// CBeamLaser::TestRange, CLightningCannon::TestRange
		Vec3 aimDir = (tgtPos - w.aimFromPos);
		// float3::LengthNormalize
		const float targetDist = aimDir.Length();
		if (targetDist > 1e-12f) aimDir = aimDir * (1.0f / targetDist);

		if (const float shapedRange = WeaponGetShapedWeaponRange(w, aimDir, w.range); targetDist > shapedRange) return false;

		return WeaponCheckTargetAngleConstraint(owner, w, aimDir, worldMainDir);
	}

	const float heightDiff = tgtPos.y - w.aimFromPos.y;
	const float targetDist = w.aimFromPos.SqDistance2D(tgtPos);

	float weaponRange = 0.0f; // range modified by heightDiff and cylinderTargeting

	if (trg.type == WeaponTarget::Pos || weaponDef.cylinderTargeting < 0.01f) {
		// check range in a sphere (with extra radius <heightDiff * heightMod>)
		weaponRange = WeaponGetRange2D(w, 0.0f, heightDiff * weaponDef.heightMod);
	} else {
		// check range in a cylinder (with height <cylinderTargeting * range>)
		if ((weaponDef.cylinderTargeting * w.range) > (Fabs(heightDiff) * weaponDef.heightMod))
			weaponRange = WeaponGetRange2D(w, 0.0f, 0.0f);
	}

	if (targetDist > (weaponRange * weaponRange)) return false;

	return WeaponCheckTargetAngleConstraint(owner, w, (tgtPos - w.aimFromPos).Normalized(), worldMainDir);
}

// CWeapon::GetTargetBorderPos: where on the target's hit volume a weapon
// with targetBorder aims
Vec3 Sim::WeaponGetTargetBorderPos(const Weapon& w, const Unit* targetUnit, const Vec3& rawTargetPos, const Vec3& rawTargetDir) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	Vec3 targetBorderPos = rawTargetPos;

	if (weaponDef.targetBorder == 0.0f) return targetBorderPos;
	if (targetUnit == nullptr) return targetBorderPos;
	// (float3::operator==: within the comparison epsilon)
	if (rawTargetDir.Equals(Vec3())) return targetBorderPos;

	const float tbScale = Fabs(weaponDef.targetBorder);

	CollisionVolume tmpColVol = targetUnit->cs.colVol;
	CollisionQuery tmpColQry;

	// test for "collision" with a temporarily volume
	// (scaled uniformly by the absolute target-border
	// factor)
	// CollisionVolume::RescaleAxes
	tmpColVol.fullAxisScales = Vec3(tmpColVol.fullAxisScales.x * tbScale, tmpColVol.fullAxisScales.y * tbScale, tmpColVol.fullAxisScales.z * tbScale);
	tmpColVol.halfAxisScales = Vec3(tmpColVol.halfAxisScales.x * tbScale, tmpColVol.halfAxisScales.y * tbScale, tmpColVol.halfAxisScales.z * tbScale);
	// h*h --> h*h*s*s; 1/h --> 1/h/s = 1/(h*s)
	tmpColVol.halfAxisScalesSqr = Vec3(tmpColVol.halfAxisScalesSqr.x * (tbScale * tbScale), tmpColVol.halfAxisScalesSqr.y * (tbScale * tbScale),
	                                   tmpColVol.halfAxisScalesSqr.z * (tbScale * tbScale));
	tmpColVol.halfAxisScalesInv = Vec3(tmpColVol.halfAxisScalesInv.x / tbScale, tmpColVol.halfAxisScalesInv.y / tbScale, tmpColVol.halfAxisScalesInv.z / tbScale);
	tmpColVol.SetBoundingRadius();
	tmpColVol.useContHitTest = false;

	// the DetectHit() code below clearly indicates it should go
	// CCollisionHandler::Collision() branch so force it explicitly
	tmpColVol.defaultToPieceTree = false;
	tmpColVol.ignoreHits = false;

	const Mat44 targetMat = UnitTransformMatrix(*targetUnit);

	// our weapon muzzle is inside the target unit's volume (FIXME: use aimFromPos?)
	if (DetectHitUnit(*targetUnit, targetMat, w.weaponMuzzlePos, Vec3(), nullptr, false, &tmpColVol))
		return (targetBorderPos = w.weaponMuzzlePos);

	// otherwise, perform a raytrace to find the proper length correction
	// factor for non-spherical coldet volumes based on the ray's ingress
	// (for positive TB values) or egress (for negative TB values) position;
	// this either increases or decreases the length of <targetVec> but does
	// not change its direction
	tmpColVol.useContHitTest = true;
	tmpColVol.defaultToPieceTree = targetUnit->cs.colVol.defaultToPieceTree;
	tmpColVol.ignoreHits = targetUnit->cs.colVol.ignoreHits;

	// make the ray-segment long enough so it can reach the far side of the
	// scaled collision volume (helps to ensure a ray-intersection is found)
	//
	// note: ray-intersection is NOT guaranteed if the volume itself has a
	// non-zero offset, since here we are "shooting" at the target UNIT's
	// aimpoint
	const Vec3 targetOffset = rawTargetDir * (tmpColVol.volumeBoundingRadius * 2.0f);
	const Vec3 targetRayPos = rawTargetPos + targetOffset;

	// adjust the length of <targetVec> based on the targetBorder factor
	// the muzzle position must not be inside tmpColVol for this to work
	if (DetectHitUnit(*targetUnit, targetMat, w.weaponMuzzlePos, targetRayPos, &tmpColQry, false, &tmpColVol) && tmpColQry.AllHit())
		targetBorderPos = Mix(tmpColQry.p0, tmpColQry.p1, float(weaponDef.targetBorder <= 0.0f));

	return targetBorderPos;
}

// CWeapon::HaveFreeLineOfFire and its overrides: test if something is
// blocking our line of fire
bool Sim::WeaponHaveFreeLineOfFire(Unit& owner, const Weapon& w, const Vec3& srcPos, const Vec3& tgtPos, const WeaponTarget& trg) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	// CBombDropper::HaveFreeLineOfFire, CMeleeWeapon::HaveFreeLineOfFire
	if (w.IsBombDropper() || w.type == WeaponType::Melee) return true;
	if (w.type == WeaponType::Cannon) return CannonHaveFreeLineOfFire(owner, w, srcPos, tgtPos, trg);
	if (w.type == WeaponType::MissileLauncher && weaponDef.trajectoryHeight > 0.0f)
		return MissileHaveFreeLineOfFire(owner, w, srcPos, tgtPos, trg);
	// CStarburstLauncher::HaveFreeLineOfFire: only the line straight up
	if (w.type == WeaponType::StarburstLauncher) {
		const Vec3& wdir = weaponDef.fixedLauncher ? w.weaponDir : Vec3(0.0f, 1.0f, 0.0f);
		if (!TestCone(srcPos, wdir, 100.0f, 0.0f, owner.allyTeam, int(w.avoidFlags), &owner)) return true;
		return false;
	}

	return WeaponHaveFreeLineOfFireBase(owner, w, srcPos, tgtPos, trg);
}

// CWeapon::HaveFreeLineOfFire itself
bool Sim::WeaponHaveFreeLineOfFireBase(Unit& owner, const Weapon& w, const Vec3& srcPos, const Vec3& tgtPos, const WeaponTarget& trg) {
	(void)trg;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	// (UPSTREAM-SYNC 70ed4600e, 2026.09.03) match the pre-fire muzzle check
	const bool groundAtZero = EngineAtLeast(kEngine2026_09_03);
	if (groundAtZero && (w.avoidFlags & COLLISION_NOGROUND) == 0 && srcPos.y < map_.HeightReal(srcPos.x, srcPos.z)) return false;
	Vec3 tgtDir = tgtPos - srcPos;

	// float3::LengthNormalize
	const float length = tgtDir.Length();
	if (length > 1e-12f) tgtDir = tgtDir * (1.0f / length);
	const float spread = WeaponAccuracyExperience(owner, w) + WeaponSprayAngleExperience(owner, w);

	if (length == 0.0f) return true;

	int unit = -1;
	int feature = -1;

	// (not in Recoil's order: the friendly check below first where it is a ray;
	// each only reads, and either of them failing is the same answer)
	if (spread < 0.001f &&
	    TraceRayBlocked(srcPos, tgtDir, length, int(w.avoidFlags | COLLISION_NOENEMIES | COLLISION_NOGROUND), owner.allyTeam, owner))
		return false;

	// ground check
	// NOTE:
	//   ballistic weapons (Cannon / Missile icw. trajectoryHeight) override this part,
	//   they rely on TrajectoryGroundCol with an external check for the NOGROUND flag
	if ((w.avoidFlags & COLLISION_NOGROUND) == 0) {
		const float gndDst = TraceRay(srcPos, tgtDir, length, int(~unsigned(COLLISION_NOGROUND)), owner.allyTeam, &owner, unit, feature, nullptr);
		const float tgtDst = tgtPos.SqDistance(srcPos + tgtDir * gndDst);

		// true iff ground does not block the ray of length <length> from <srcPos> along <tgtDir>
		if ((gndDst > 0.0f || (groundAtZero && gndDst == 0.0f)) && (tgtDst > Square(weaponDef.damageAreaOfEffect))) return false;

		unit = -1;
		feature = -1;
	}

	// friendly, neutral & feature check
	// for projectiles that do not or barely spread out with distance
	// this reduces to a ray intersection, which is also more accurate
	// must nerf TraceRay since it scans for enemies and ground if the
	// flags are omitted, unlike TestCone which is restricted to A/N/F
	if (spread < 0.001f) return true;   // (checked above)

	return (!TestCone(srcPos, tgtDir, length, spread, owner.allyTeam, int(w.avoidFlags), &owner));
}

// CGameHelper::GenerateWeaponTargets: every enemy unit in reach of the
// weapon with its priority (lower is better), sorted by it
size_t Sim::GenerateWeaponTargets(Unit& weaponOwner, const Weapon& weapon, int avoidUnitId, std::vector<std::pair<float, int>>& targets) {
	const Unit* lastAttacker = ((weaponOwner.cs.lastAttackFrame + 200) <= frame_) ? GetUnit(weaponOwner.cs.lastAttackerId) : nullptr;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(weapon.def)];

	const Vec3 ownerPos = weaponOwner.pos;
	const Vec3 testPos;

	const float aimPosHeight = weapon.aimFromPos.y;
	const float minMapHeight = std::max(0.0f, map_.currMinHeight);

	// how much damage the weapon deals over 1 second
	const float secDamage = weaponDef.Damage(0) * float(weapon.salvoSize) / float(weapon.reloadTime) * float(GAME_SPEED);
	const float heightMod = weaponDef.heightMod;

	const Vec3 worldMainDir = weapon.weaponDir;
	const float weaponAimAdjustPriority = weapon.weaponAimAdjustPriority;

	const float baseRange = weapon.range;
	const float rangeBoost = weapon.autoTargetRangeBoost;

	// find theoretical maximum range based on height above lowest point on map
	const float scanRadius = baseRange + rangeBoost + (aimPosHeight - minMapHeight) * heightMod;

	// [0] := default, [1,2,3,4,5,6] := target is {avoidee, in bad category, crashing, last attacker, paralyzed, outside unboosted range}
	constexpr float tgtPriorityMults[] = {1.0f, 10.0f, 100.0f, 1000.0f, 0.5f, 4.0f, 100000.0f};

	const bool paralyzer = (weaponDef.paralyzer);

	// copy on purpose since the below calls lua
	ScratchList allyTeamUnits(*this);

	targets.clear();
	targets.reserve(32);

	// (by the workers: the marks of who was looked at are the thread's own, not in the units)
	static thread_local std::vector<uint32_t> ownStamps;
	static thread_local uint32_t ownStamp = 0;
	const bool own = weaponsRunning_;
	if (own && ownStamps.size() < units_.size()) ownStamps.resize(units_.size(), 0);
	if (own && ++ownStamp == 0) { std::fill(ownStamps.begin(), ownStamps.end(), 0); ownStamp = 1; }
	const uint32_t tempNum = own ? ownStamp : ++queryStamp_;

	// teamHandler.ActiveAllyTeams(): the ally teams of the match, ascending
	const std::vector<int>& allyTeams = ActiveAllyTeams();

	for (const int t : allyTeams) {
		if (AlliedAllyTeams(weaponOwner.allyTeam, t)) continue;

		ForQuadsWith(t & 7, ownerPos, scanRadius, [&](int qi) {
			// (a copy: Lua may move units while we go through the cell; of the
			// ally team's units only, as Quad::teamUnits is)
			allyTeamUnits.list.clear();
			for (const int id : quadUnits_[size_t(qi)]) {
				if (units_[size_t(id)].allyTeam == t) allyTeamUnits.list.push_back(id);
			}

			for (const int targetId : allyTeamUnits.list) {
				Unit* targetUnit = Find(targetId);
				if (targetUnit == nullptr || targetUnit->allyTeam != t) continue;

				uint32_t& stamp = own ? ownStamps[size_t(targetId)] : targetUnit->queryStamp;
				if (stamp == tempNum) continue;

				stamp = tempNum;

				// (Recoil's range check below, first for a target in sight: both
				// only read, and it is the cheaper of the two)
				if (WeaponLosStatus(*targetUnit, weaponOwner.allyTeam) & LOS_INLOS) {
					const Vec3 aimPos = UnitAimPos(*targetUnit);
					const float modRange = WeaponGetRange2D(weapon, rangeBoost, (aimPos.y - aimPosHeight) * heightMod);
					if (ownerPos.SqDistance2D(aimPos) > Square(modRange)) continue;
				}

				if (!WeaponTestTarget(weaponOwner, weapon, testPos, WeaponTarget::OfUnit(targetId))) continue;

				const unsigned targetLOSState = WeaponLosStatus(*targetUnit, weaponOwner.allyTeam);

				float targetPriority = tgtPriorityMults[(targetId == avoidUnitId) * 1];
				Vec3 targetPos;

				if (targetLOSState & LOS_INLOS) {
					targetPos = UnitAimPos(*targetUnit);
				} else if (targetLOSState & LOS_INRADAR) {
					targetPos = WeaponGetUnitPositionWithError(weaponOwner, weapon, *targetUnit);
					targetPriority *= tgtPriorityMults[1];
				} else {
					continue;
				}

				const float modRange = WeaponGetRange2D(weapon, rangeBoost, (targetPos.y - aimPosHeight) * heightMod);
				const float sqDist2D = ownerPos.SqDistance2D(targetPos);

				if (sqDist2D > Square(modRange)) continue;

				const Vec3 worldTargetDir = (targetPos - ownerPos).Normalized();
				const float angleOffset = (1.f - worldMainDir.Dot(worldTargetDir));
				const float angleMod = angleOffset * weaponAimAdjustPriority + 1.f;

				// Strengthen focus towards the front, desire should weaken quadratically rather
				// than linearly otherwise target distance can too easily cause units to choose a
				// target that requires turning around to fire at.
				const float angleMul = angleMod * angleMod;

				const float dist2D = Sqrt(sqDist2D);
				const float rangeMul = (dist2D * weaponDef.proximityPriority + modRange * 0.4f + 100.0f);
				const float damageMul = std::max(0.0001f, weaponDef.Damage(targetUnit->cs.armorType) * targetUnit->cs.curArmorMultiple);

				targetPriority *= angleMul;
				targetPriority *= rangeMul;
				targetPriority *= tgtPriorityMults[(dist2D > baseRange) * 6];

				if (targetLOSState & LOS_INLOS) {
					targetPriority *= (secDamage + targetUnit->health);

					if (paralyzer && targetUnit->paralyzeDamage > (rules_.paralyzeOnMaxHealth ? targetUnit->maxHealth : targetUnit->health))
						targetPriority *= tgtPriorityMults[5];

					if (weapon.hasTargetWeight) {
						if (CUnitScript* script = scripts_.GetScript(weaponOwner.id)) targetPriority *= script->TargetWeight(weapon.weaponNum, targetId);
					}
				} else {
					targetPriority *= (secDamage + 10000.0f);
				}

				if (targetLOSState & LOS_PREVLOS) {
					const uint32_t category = (targetUnit->cs.def != nullptr) ? targetUnit->cs.def->category : 0u;
					targetPriority /= (damageMul * targetUnit->cs.power);
					targetPriority *= tgtPriorityMults[((category & weapon.badTargetCategory) != 0) * 2];
					targetPriority *= tgtPriorityMults[int(targetUnit->crashing) * 3];
					targetPriority *= tgtPriorityMults[(targetUnit == lastAttacker) * 4];
				}

				bool allowTarget = true;
				if (combatCallins_.allowWeaponTarget)
					allowTarget = combatCallins_.allowWeaponTarget(weaponOwner.id, targetId, weapon.weaponNum, EngineWeaponDefId(weapon.def), &targetPriority);

				// Lua call may have changed tempNum, so needs to be set again
				if (!own && (targetUnit = Find(targetId)) != nullptr) targetUnit->queryStamp = tempNum;

				if (!allowTarget) continue;

				targets.emplace_back(targetPriority, targetId);
			}
		});
	}

	std::stable_sort(targets.begin(), targets.end(), [](const std::pair<float, int>& a, const std::pair<float, int>& b) { return (a.first < b.first); });
	return targets.size();
}

}  // namespace barsim
