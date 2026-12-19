// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CTorpedoLauncher and CTorpedoProjectile (Sim/Weapons/TorpedoLauncher.cpp,
// Sim/Projectiles/WeaponProjectiles/TorpedoProjectile.cpp; TestTarget is in
// weapon_targeting.cpp), and what a projectile that may bounce does at the
// ground or the water (CWeaponProjectile::UpdateGroundBounce).
#include "barsim/sim.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace barsim {

namespace {
const Vec3 UpVector(0.0f, 1.0f, 0.0f);
}

// CTorpedoLauncher::FireImpl
void Sim::TorpedoFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	// float3::LengthNormalize
	Vec3 dir = w.currentTargetPos - w.weaponMuzzlePos;
	const float dist = dir.Length();
	if (dist > 1e-12f) dir = dir * (1.0f / dist);
	Vec3 vel;

	if (weaponDef.fixedLauncher) {
		vel = w.weaponDir * weaponDef.startVelocity;
	} else {
		dir += (UpVector * std::max(0.0f, weaponDef.trajectoryHeight));
		dir = dir.Normalized();
		vel = dir * weaponDef.startVelocity;
	}

	Projectile p;
	p.type = ProjectileType::Torpedo;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.speed = vel;
	p.pos = w.weaponMuzzlePos;
	p.targetPos = w.currentTargetPos;
	p.ttl = (w.ttl == 0) ? ToInt(std::ceil(std::max(dist, w.range) / w.projectileSpeed + 25.0f)) : w.ttl;
	// CTorpedoLauncher's constructor: tracking = turnrate * tracks
	p.tracking = weaponDef.turnRate * float(weaponDef.tracks);
	p.maxSpeed = weaponDef.projectileSpeed;
	p.nextBubble = 4;

	PushWeaponFiredEvent(u, w, vel.Normalized(), w.currentTargetPos);
	LoadWeaponProjectile(&u, &w, p);
}

// CTorpedoProjectile::Update
void Sim::UpdateTorpedoProjectile(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];
	// SetVelocityAndSpeed (a CProjectile's also sets dir)
	const auto setVelocityAndSpeed = [&p](const Vec3& v) {
		p.speed = v;
		p.speedLen = v.Length();
		if (p.speedLen > 0.0f) p.dir = v / p.speedLen;
	};

	// tracking only works when we are underwater
	if (!weaponDef.subMissile && p.pos.y > 0.0f) {
		// must update dir and speed.w here
		if (!p.luaMoveCtrl) setVelocityAndSpeed(p.speed + (UpVector * p.myGravity));
	} else {
		if (--p.ttl > 0) {
			if (!p.luaMoveCtrl) {
				p.speedLen += (std::max(0.2f, p.tracking) * float(p.speedLen < p.maxSpeed));

				// UpdateTargetingPos
				Vec3 targetVel;
				if (p.targetUnitId >= 0) {
					if (const Unit* to = GetUnit(p.targetUnitId)) {
						p.targetPos = UnitAimPos(*to);
						targetVel = to->speed;
						if (p.allyTeam != -1 && !p.ignoreTrackingError) p.targetPos = UnitErrorPos(*to, p.allyTeam, true);
					}
				} else if (p.interceptTargetId >= 0) {
					if (const Projectile* tp = FindProjectile(p.interceptTargetId)) {
						p.targetPos = tp->pos;
						targetVel = tp->speed;
					}
				}

				// set tp.y to 0 if both are false, otherwise no change
				p.targetPos.y *= float(weaponDef.subMissile || p.targetPos.y <= 0.0f);

				// UpdateTargetingDir
				const Vec3 targetLeadVec = targetVel * ((p.pos - p.targetPos).Length() / p.maxSpeed) * 0.7f;
				const Vec3 targetLeadDir = (p.targetPos + targetLeadVec - p.pos).Normalized();

				Vec3 targetDirDif = targetLeadDir - p.dir;

				if (targetDirDif.Length() < p.tracking) {
					p.dir = targetLeadDir;
				} else {
					// <tracking> is the projectile's turn-rate, zero if TorpedoLauncher is non-tracking
					targetDirDif = (targetDirDif - (p.dir * targetDirDif.Dot(p.dir))).Normalized();
					p.dir = (p.dir + (targetDirDif * p.tracking)).Normalized();
				}

				// do not need to update dir or speed.w here
				p.speed = p.dir * p.speedLen;
			}
		} else {
			// must update dir and speed.w here
			if (!p.luaMoveCtrl) setVelocityAndSpeed((p.speed * 0.98f) + (UpVector * p.myGravity));
		}
	}

	if (!p.luaMoveCtrl) p.pos = p.pos + p.speed;

	if (p.pos.y < -2.0f) {
		// (the bubbles themselves are not synced; when the next one comes is)
		if ((--p.nextBubble) == 0) p.nextBubble = 1 + ToInt(rng_.NextFloat() * 1.5f);
	}

	WeaponProjectileUpdateGroundBounce(p);
}

// CWeaponProjectile::UpdateGroundBounce
void Sim::WeaponProjectileUpdateGroundBounce(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];

	// projectile is not allowed to bounce on either surface
	if (!weaponDef.groundBounce && !weaponDef.waterBounce) return;

	// maximum number of bounce already reached?
	if (weaponDef.numBounce != -1 && p.bounces >= weaponDef.numBounce) return;

	if (p.luaMoveCtrl) return;
	if (p.ttl <= 0) {
		// drop scheduled bounce, so HasScheduledBounce() check inside
		// CProjectileHandler::CheckGroundCollisions is false
		p.bounced = false;
		return;
	}

	if (!p.bounced) {
		// projectile has already been updated by ProjectileHandler
		// therefore if we detect a ground or water intersection here, it
		// actually happens after this frame and should schedule a bounce
		// for the next
		const float groundDist = weaponDef.groundBounce ? LineGroundCol(p.pos, p.pos + p.speed) : -1.0f;
		float waterDist = -1.0f;
		if (weaponDef.waterBounce) {
			// CGround::LinePlaneCol(pos, dir, speed.w, water level)
			const Vec3 end = p.pos + p.dir * std::max(p.speedLen, 0.0f);
			if (p.pos.y < 0.0f) waterDist = -1.0f;
			else if (end.y > 0.0f) waterDist = -1.0f;
			else if (p.dir.y >= 0.0f) waterDist = std::numeric_limits<float>::max();
			else waterDist = ((p.pos.y - 0.0f) / -p.dir.y);
		}
		const float bounceDist = std::min((groundDist < 0.0f) ? (p.speedLen * 10000.0f) : groundDist, (waterDist < 0.0f) ? (p.speedLen * 10000.0f) : waterDist);

		if ((p.bounced = (bounceDist >= 0.0f && bounceDist <= p.speedLen))) {
			p.bounceHitPos = p.pos + p.dir * bounceDist;
			// bounceParams = {bounceDist, speed.w, min(1, bounceDist / speed.w)}
			p.bounceSpeed = p.speedLen;
			p.bounceFraction = std::min(1.0f, bounceDist / p.speedLen);
		}
		return;
	}

	{
		// FIXME: ignoreWater?
		const int sx = std::clamp(ToSquare(p.bounceHitPos.x / float(SQUARE_SIZE)), 0, map_.mapx - 1);
		const int sz = std::clamp(ToSquare(p.bounceHitPos.z / float(SQUARE_SIZE)), 0, map_.mapy - 1);
		const Vec3 bounceNormal = (p.bounceHitPos.y <= 0.0f) ? UpVector : map_.normal[size_t(sz * map_.mapx + sx)];

		const float moveDistance = p.bounceSpeed * (1.0f - p.bounceFraction);
		const float normalSpeed = Fabs(p.speed.Dot(bounceNormal));

		p.speed = p.speed - (p.speed + bounceNormal * normalSpeed) * (1 - weaponDef.bounceSlip);
		p.speed = p.speed + bounceNormal * normalSpeed * (1 + weaponDef.bounceRebound);
		p.speedLen = p.speed.Length();
		if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
		p.pos = p.bounceHitPos + p.dir * moveDistance;

		// (the bounce's explosion generator is not synced)
		p.bounced = false;
	}

	++p.bounces;
}

}  // namespace barsim
