// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CBombDropper (Sim/Weapons/BombDropper.cpp) for AircraftBomb weapons: when the
// bombs would land on the target, and the shot. A bomb is an explosive
// projectile (CExplosiveProjectile, as a cannon's shell). A torpedo
// launcher on an aircraft is a CBombDropper too and drops torpedoes.
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

// CBombDropper::CBombDropper
void Sim::BombDropperInit(Weapon& w) {
	// (onlyForward and maxForwardAngleDif are set again by CWeaponLoader::InitWeapon)
	w.noAutoTarget = true;
	w.doTargetGroundPos = true;
}

// CBombDropper::GetPredictedImpactTime
float Sim::BombPredictedImpactTime(const Unit& u, const Weapon& w, const Vec3& impactPos) const {
	if (w.weaponMuzzlePos.y <= impactPos.y) return 0.0f;

	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const float mapGravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);
	const float d = impactPos.y - w.weaponMuzzlePos.y;
	const float v = u.speed.y;
	const float g = (weaponDef.myGravity == 0) ? mapGravity : -weaponDef.myGravity;

	const float tt = v * v + 2.f * d * g;

	return ((tt >= 0.0f) ? ((-v - Sqrt(tt)) / g) : 0.0f);
}

// CBombDropper::TestRange
bool Sim::BombTestRange(const Unit& u, const Weapon& w, const Vec3& tgtPos) const {
	// bombs always fall down
	if (w.aimFromPos.y < tgtPos.y) return false;

	const float fallTime = BombPredictedImpactTime(u, w, tgtPos);
	const float dropDist = float(std::max(1, w.salvoSize - 1) * w.salvoDelay) * u.speed.Length2D() * 0.5f;

	// torpedoes especially should not be dropped if the
	// target position is already behind owner's position
	const float torpMoveRange = defs_.combat.weaponDefs[size_t(w.def)].range * float(w.dropTorpedoes);
	const float torpDist = torpMoveRange * float(u.frontdir.Dot(tgtPos - w.aimFromPos) > 0.0f);

	return (tgtPos.SqDistance2D(w.aimFromPos + u.speed * fallTime) < Square(dropDist + torpDist));
}

// CBombDropper::FireImpl
void Sim::BombFireImpl(Unit& u, Weapon& w) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const float predict = BombPredictedImpactTime(u, w, w.currentTargetPos);

	if (w.dropTorpedoes) {
		// if owner is a hovering aircraft, use a fixed launching speed
		const Vec3 launchSpeed = u.def->IsHoveringAirUnit() ? (w.wantedDir * 5.0f) : u.speed;

		Projectile p;
		p.type = ProjectileType::Torpedo;
		p.weaponDefIndex = w.def;
		p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
		p.pos = w.weaponMuzzlePos;
		p.targetPos = w.currentTargetPos;
		p.speed = launchSpeed;
		p.ttl = (w.ttl == 0) ? ToInt((w.range / w.projectileSpeed) + 15.0f + predict) : w.ttl;
		p.tracking = weaponDef.turnRate * float(weaponDef.tracks);
		p.maxSpeed = weaponDef.projectileSpeed;
		p.nextBubble = 4;

		PushWeaponFiredEvent(u, w, launchSpeed.Normalized(), w.currentTargetPos);
		LoadWeaponProjectile(&u, &w, p);
		return;
	}

	// fudge a bit better lateral aim to compensate for imprecise aircraft steering
	const Vec3 full = w.currentTargetPos - w.weaponMuzzlePos;
	Vec3 dif(full.x * 1.0f, full.y * 0.0f, full.z * 1.0f);
	Vec3 dir = u.speed;

	dir = dir.Normalized();
	// add a random spray
	dir += (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w));
	dir.y = std::min(0.0f, dir.y);
	dir = dir.Normalized();

	dif = dif - (dir * dif.Dot(dir));
	dif = dif / std::max(0.01f, predict);

	if (dif.SqLength() > 1.0f) dif = dif / dif.Length();

	Projectile p;
	p.type = ProjectileType::Explosive;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.pos = w.weaponMuzzlePos;
	p.targetPos = w.currentTargetPos;
	p.speed = u.speed + dif;
	p.ttl = 1000;
	p.myGravity = (weaponDef.myGravity == 0) ? -map_.gravity / float(GAME_SPEED * GAME_SPEED) : -weaponDef.myGravity;

	PushWeaponFiredEvent(u, w, dir, w.currentTargetPos);
	LoadWeaponProjectile(&u, &w, p);
}

}  // namespace commandsim
