// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CStarburstLauncher and CStarburstProjectile (Sim/Weapons/StarburstLauncher.cpp,
// Sim/Projectiles/WeaponProjectiles/StarburstProjectile.cpp): a missile that
// leaves straight up (or along a fixed launcher), climbs for `uptime` frames,
// turns onto its target, flies at it (homing by `tracking` when the weapon
// tracks) and falls when its time or its range is used up.
//
// Stockpiling is in weapon_stockpile.cpp, interception in
// intercept_handler.cpp. Not ported: shields pushing a missile
// (ShieldRepulse). The smoke trail and the tracer parts are not synced.
#include "barsim/sim.h"

#include <algorithm>
#include <cmath>

namespace barsim {

namespace {
const Vec3 UpVector(0.0f, 1.0f, 0.0f);
constexpr float MAX_PROJECTILE_RANGE = 1e6f;   // Sim/Misc/GlobalConstants.h
}  // namespace

// CStarburstLauncher::FireImpl
void Sim::StarburstFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	const Vec3 speed = (weaponDef.fixedLauncher ? w.weaponDir : UpVector) * weaponDef.startVelocity;
	const Vec3 aimError = (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w));

	Projectile p;
	p.type = ProjectileType::Starburst;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.pos = w.weaponMuzzlePos + UpVector * 2.0f;
	p.targetPos = w.currentTargetPos;
	p.speed = speed;
	p.aimError = aimError;
	// Projectile TTL (params.ttl) is ignored by the Starburst Projectile and it only uses the weapondef.
	p.ttl = (w.ttl > 0) ? w.ttl : ToInt(weaponDef.flightTime);
	// CStarburstLauncher's constructor: tracking = turnrate * tracks
	p.tracking = weaponDef.turnRate * float(weaponDef.tracks);
	p.uptime = -1;   // params.upTime
	p.distanceToTravel = (w.ttl > 0 || weaponDef.fixedLauncher) ? MAX_PROJECTILE_RANGE : w.range;

	PushWeaponFiredEvent(u, w, speed.Normalized(), w.currentTargetPos);
	LoadWeaponProjectile(&u, &w, p);
}

// CStarburstProjectile::CStarburstProjectile, after CWeaponProjectile's
void Sim::StarburstProjectileInit(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];

	p.maxSpeed = weaponDef.projectileSpeed;
	// (ttl = params.ttl: set by the caller)

	// Default uptime is -1. Positive values override the projectile params.
	if (p.uptime < 0) p.uptime = ToInt(weaponDef.uptime * float(GAME_SPEED));

	if (p.ttl == 0) p.ttl = ToInt(std::min(3000.0f, float(p.uptime) + p.myRange / p.maxSpeed + 100.0f));

	p.maxGoodDif = Cos(p.tracking * 0.6f);
	p.turnToTarget = true;
}

// CStarburstProjectile::Update
void Sim::UpdateStarburstProjectile(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];

	p.ttl--;
	p.uptime--;
	p.age2++;   // missileAge

	// UpdateTargeting
	if (p.interceptTargetId >= 0 && weaponDef.tracks) {
		// (a target that is no solid object: an interceptor's)
		if (const Projectile* target = FindProjectile(p.interceptTargetId)) p.targetPos = target->pos + p.aimError;
	} else if (p.targetUnitId >= 0 && weaponDef.tracks) {
		if (const Unit* so = GetUnit(p.targetUnitId)) {
			// (ignoreError is only set by Lua: SetProjectileIgnoreTrackingError)
			if (!p.ignoreTrackingError && p.allyTeam != -1) {
				p.targetPos = UnitErrorPos(*so, p.allyTeam, true);
			} else {
				p.targetPos = UnitAimPos(*so);
			}

			p.targetPos.y = std::max(p.targetPos.y, p.targetPos.y * float(weaponDef.waterWeapon));
			p.targetPos += p.aimError;
		}
	}

	if (!p.luaMoveCtrl) {
		// UpdateTrajectory
		bool done = false;

		if (p.uptime > 0) {
			// stage 1: going upwards
			p.speedLen += weaponDef.weaponAcceleration;
			p.speedLen = std::min(p.speedLen, p.maxSpeed);
			p.speed = p.dir * p.speedLen; // do not need to update dir or speed.w here
			done = true;
		}

		if (!done && p.turnToTarget && p.ttl > 0 && p.distanceToTravel > 0.0f) {
			// stage 2: turn to target
			Vec3 targetErrorVec = (p.targetPos - p.pos).Normalized();

			if (targetErrorVec.Dot(p.dir) > 0.99f) {
				p.dir = targetErrorVec;
				p.turnToTarget = false;
			} else {
				targetErrorVec = targetErrorVec - p.dir;
				targetErrorVec = (targetErrorVec - (p.dir * (targetErrorVec.Dot(p.dir)))).Normalized();

				if (weaponDef.turnRate != 0.0f) {
					p.dir = (p.dir + (targetErrorVec * weaponDef.turnRate)).Normalized();
				} else {
					p.dir = (p.dir + (targetErrorVec * 0.06f)).Normalized();
				}
			}

			// do not need to update dir or speed.w here
			p.speed = p.dir * p.speedLen;

			if (p.distanceToTravel != MAX_PROJECTILE_RANGE) p.distanceToTravel -= p.speed.Length2D();

			done = true;
		}

		if (!done && p.ttl > 0 && p.distanceToTravel > 0.0f) {
			// stage 3: hit target
			Vec3 targetErrorVec = (p.targetPos - p.pos).Normalized();

			if (targetErrorVec.Dot(p.dir) > p.maxGoodDif) {
				p.dir = targetErrorVec;
			} else {
				targetErrorVec = targetErrorVec - p.dir;
				targetErrorVec = (targetErrorVec - (p.dir * (targetErrorVec.Dot(p.dir)))).Normalized();

				p.dir = (p.dir + (targetErrorVec * p.tracking)).Normalized();
			}

			p.speedLen += weaponDef.weaponAcceleration;
			p.speedLen = std::min(p.speedLen, p.maxSpeed);
			p.speed = p.dir * p.speedLen;

			if (p.distanceToTravel != MAX_PROJECTILE_RANGE) p.distanceToTravel -= p.speed.Length2D();

			done = true;
		}

		if (!done) {
			// stage "out of fuel"
			// changes dir and speed.w, must keep speed-vector in sync
			// SetDirectionAndSpeed((dir + (UpVector * mygravity)).Normalize(), speed.w - mygravity)
			p.dir = (p.dir + (UpVector * p.myGravity)).Normalized();
			p.speedLen = p.speedLen - p.myGravity;
			p.speed = p.dir * p.speedLen;
		}

		p.pos = p.pos + p.speed;
	}

	// (the trail's explosion generator, the tracer parts and the smoke trail
	// are not synced; UpdateInterception: UpdateWeaponProjectile)
}

}  // namespace barsim
