// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CCannon (Sim/Weapons/Cannon.cpp): the launch direction that solves the
// ballistic equation for a low or a high arc, its range with the height
// boost, a line of fire that follows the arc, and the shell it fires (a
// CExplosiveProjectile, weapon_projectile.cpp).
#include "barsim/sim.h"

#include <algorithm>
#include <cmath>

namespace barsim {

float CannonGetStaticRange2D(float baseRange, float modHeightDiff, float projSpeed, float projGravity, float rangeBoost, float heightBoost);

// CCannon::Init, before CWeapon::Init
void Sim::CannonInit(Unit& u, Weapon& w) {
	(void)u;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	// mapInfo->map.gravity
	const float mapGravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);
	w.gravity = Mix(mapGravity, -weaponDef.myGravity, float(weaponDef.myGravity != 0.0f));
	w.highTrajectory = (weaponDef.highTrajectory == 1);
}

// CCannon::UpdateRange
void Sim::CannonUpdateRange(Weapon& w, float val) {
	// clamp so as to not extend range if projectile
	// speed is too low to reach the *updated* range
	// note: new range can be zero (!) making range
	// and height factors irrelevant
	w.range = val;
	// GetRange2D(0.0f, 1.0f, heightBoostFactor)
	w.rangeBoostFactor = std::clamp(w.range / CannonGetStaticRange2D(w.range, 0.0f, w.projectileSpeed, w.gravity, 1.0f, w.heightBoostFactor), 0.0f, 1.0f);

	// magical (but working) equations with useful properties:
	// if rangeBoostFactor == 1, then heightBoostFactor == 1
	// TODO find something better?
	if (w.heightBoostFactor >= 0.0f || w.rangeBoostFactor <= 0.0f) return;

	w.heightBoostFactor = (2.0f - w.rangeBoostFactor) / Sqrt(w.rangeBoostFactor);
}

// CCannon::GetWantedDir: tells where to point the gun to hit the point at pos+diff
Vec3 Sim::CannonGetWantedDir(Weapon& w, const Vec3& targetVec) {
	const Vec3 tgtDif = targetVec - w.lastTargetVec;

	// try to cache results, sacrifice some (not much too much even for a pewee) accuracy
	// saves a dozen or two expensive calculations per second when 5 cannons are shooting
	// at several slow- and fast-moving targets
	if (Fabs(tgtDif.x) < (float(SQUARE_SIZE) / 4.0f) &&
	    Fabs(tgtDif.y) < (float(SQUARE_SIZE) / 4.0f) &&
	    Fabs(tgtDif.z) < (float(SQUARE_SIZE) / 4.0f)) {
		return w.lastLaunchDir;
	}

	const Vec3 launchDir = CannonCalcWantedDir(w, targetVec);

	w.lastTargetVec = targetVec;
	w.lastLaunchDir = launchDir;
	return launchDir;
}

// CCannon::CalcWantedDir
Vec3 Sim::CannonCalcWantedDir(const Weapon& w, const Vec3& targetVec) const {
	const float Dsq = targetVec.SqLength();
	const float DFsq = targetVec.SqLength2D();

	const float g = w.gravity;
	const float v = w.projectileSpeed;
	const float dy = targetVec.y;
	const float dxz = Sqrt(DFsq);

	float Vxz = 0.0f;
	float Vy = 0.0f;

	if (Dsq == 0.0f) {
		Vy = w.highTrajectory ? v : -v;
	} else {
		// FIXME: temporary safeguards against FP overflow
		// (introduced by extreme off-map unit positions; the term
		// DFsq * Dsq * ... * dy should never even approach 1e38)
		if (Dsq < 1e12f && Fabs(dy) < 1e6f) {
			const float vsq = v * v;
			const float root1 = vsq * vsq + 2.0f * vsq * g * dy - g * g * DFsq;

			if (root1 >= 0.0f) {
				const float root2 = 2.0f * DFsq * Dsq * (vsq + g * dy + (w.highTrajectory ? -1.0f : 1.0f) * Sqrt(root1));

				if (root2 >= 0.0f) {
					Vxz = Sqrt(root2) / (2.0f * Dsq);
					Vy = (dxz == 0.0f || Vxz == 0.0f) ? v : (Vxz * dy / dxz - dxz * g / (2.0f * Vxz));
				}
			}
		}
	}

	Vec3 nextWantedDir;

	nextWantedDir.x = targetVec.x;
	nextWantedDir.z = targetVec.z;
	nextWantedDir = nextWantedDir.Normalized();

	if (Vxz != 0.0f || Vy != 0.0f) {
		nextWantedDir *= Vxz;
		nextWantedDir.y = Vy;
		nextWantedDir = nextWantedDir.Normalized();
	}

	return nextWantedDir;
}

// CCannon::HaveFreeLineOfFire
bool Sim::CannonHaveFreeLineOfFire(Unit& owner, const Weapon& w, const Vec3& srcPos, const Vec3& tgtPos, const WeaponTarget& trg) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	// (UPSTREAM-SYNC 70ed4600e, 2026.09.03) the real terrain height: the trajectory scan's
	// approximate height can be above a clear source
	if (EngineAtLeast(kEngine2026_09_03) && (w.avoidFlags & COLLISION_NOGROUND) == 0 && srcPos.y < map_.HeightReal(srcPos.x, srcPos.z)) return false;

	// assume we can still fire at partially submerged targets
	if (!weaponDef.waterWeapon && WeaponTargetUnderWater(tgtPos, trg)) return false;

	if (w.projectileSpeed == 0.0f) return true;

	const Vec3 launchDir = CannonCalcWantedDir(w, tgtPos - srcPos);
	Vec3 targetVec = (tgtPos - srcPos);
	targetVec.y = targetVec.y * 0.0f;   // * XZVector

	if (launchDir.SqLength() == 0.0f) return false;
	if (targetVec.SqLength2D() == 0.0f) return true;

	// float3::LengthNormalize
	const float xzTargetDist = targetVec.Length();
	if (xzTargetDist > 1e-12f) targetVec = targetVec * (1.0f / xzTargetDist);

	// linear parabolic coefficient is the ratio of vertical velocity to horizontal velocity, with slight adjustment due to acceleration being applied in discrete steps.
	// quadratic parabolic coefficient is the ratio of gravity to (horizontal velocity)^2
	const float projectileSpeedHorizontal = std::max(0.001f, w.projectileSpeed * launchDir.Length2D()); //ensure projectileSpeedHorizontal cannot be zero
	const float projectileSpeedVertical = w.projectileSpeed * launchDir.y;
	const float linCoeff = (projectileSpeedVertical + (w.gravity * 0.5f)) / projectileSpeedHorizontal; //(gravity * 0.5f) is factor due to discrete acceleration steps
	const float qdrCoeff = (w.gravity * 0.5f) / (projectileSpeedHorizontal * projectileSpeedHorizontal);
	const float groundColCheckDistance = std::max(10.0f, 0.9375f * xzTargetDist);
	// do not check last 1/16 of trajectory for ground collision
	// as sometimes the approximate ground height calculation can create false positive ground collisions,
	// and the prior 10.0f buffer is no longer good enough with the accurate coefficients
	const float groundDist = ((w.avoidFlags & COLLISION_NOGROUND) == 0)
		? TrajectoryGroundCol(srcPos, targetVec, groundColCheckDistance, linCoeff, qdrCoeff)
		: -1.0f;
	const float angleSpread = (WeaponAccuracyExperience(owner, w) + WeaponSprayAngleExperience(owner, w)) * 0.6f * 0.9f;

	if (groundDist > 0.0f) return false;

	// TODO: add a forcedUserTarget mode (enabled with meta key e.g.) and skip this test accordingly
	return (!TestTrajectoryCone(srcPos, targetVec, xzTargetDist, linCoeff, qdrCoeff, angleSpread, owner.allyTeam, int(w.avoidFlags), &owner));
}

// CCannon::FireImpl
void Sim::CannonFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	const Vec3 targetVec = w.currentTargetPos - w.weaponMuzzlePos;
	Vec3 launchDir = (targetVec.SqLength() > 4.0f) ? CannonGetWantedDir(w, targetVec) : targetVec; // prevent vertical aim when emit-sfx firing the weapon

	launchDir += (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w));
	launchDir = launchDir.Normalized();

	int myTtl = 0;
	const float sqSpeed2D = launchDir.SqLength2D() * w.projectileSpeed * w.projectileSpeed;
	const int predict = ToInt(std::ceil((sqSpeed2D == 0.0f)
		? (-2.0f * w.projectileSpeed * launchDir.y / w.gravity)
		: Sqrt(targetVec.SqLength2D() / sqSpeed2D)));

	if (w.ttl > 0) {
		myTtl = w.ttl;
	} else if (weaponDef.selfExplode) {
		myTtl = ToInt(float(predict) + rng_.NextFloat() * 2.5f - 0.5f);
	} else if ((weaponDef.groundBounce || weaponDef.waterBounce) && weaponDef.numBounce > 0) {
		myTtl = ToInt(float(predict) * (1 + float(weaponDef.numBounce) * weaponDef.bounceRebound));
	} else {
		myTtl = predict * 2;
	}

	Projectile p;
	p.type = ProjectileType::Explosive;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.pos = w.weaponMuzzlePos;
	p.targetPos = w.currentTargetPos;
	p.speed = launchDir * w.projectileSpeed;
	p.ttl = myTtl;
	p.myGravity = w.gravity;

	PushWeaponFiredEvent(u, w, launchDir, w.currentTargetPos);
	LoadWeaponProjectile(&u, &w, p);
}

}  // namespace barsim
