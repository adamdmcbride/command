// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CFlameThrower and CFlameProjectile (Sim/Weapons/FlameThrower.cpp,
// Sim/Projectiles/WeaponProjectiles/FlameProjectile.cpp): a puff that grows,
// drifts by its spread, slides along the ground it meets and burns out.
#include "commandsim/sim.h"

#include <algorithm>
#include <cmath>

namespace commandsim {

// CFlameThrower::FireImpl
void Sim::FlameFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	// float3::LengthNormalize
	Vec3 dir = w.currentTargetPos - w.weaponMuzzlePos;
	const float dist = dir.Length();
	if (dist > 1e-12f) dir = dir * (1.0f / dist);

	const Vec3 spread = (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w)) - (dir * 0.001f);

	Projectile p;
	p.type = ProjectileType::Flame;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.pos = w.weaponMuzzlePos;
	p.speed = dir * w.projectileSpeed;
	p.spread = spread;
	p.ttl = ToInt(std::ceil(std::max(dist, w.range) / w.projectileSpeed * weaponDef.duration));

	PushWeaponFiredEvent(u, w, dir, w.currentTargetPos);
	LoadWeaponProjectile(&u, &w, p);
}

// CFlameProjectile::CFlameProjectile, after CWeaponProjectile's
void Sim::FlameProjectileInit(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];
	p.curTime = 0.0f;
	p.invTtl = 1.0f / float(p.ttl);
	p.radius = weaponDef.size * weaponDef.collisionSize;
	p.physLife = 1.0f / weaponDef.duration;
}

// CFlameProjectile::Collision() (the ground)
void Sim::FlameProjectileGroundCollision(Projectile& p) {
	const int sx = std::clamp(ToSquare(p.pos.x / float(SQUARE_SIZE)), 0, map_.mapx - 1);
	const int sz = std::clamp(ToSquare(p.pos.z / float(SQUARE_SIZE)), 0, map_.mapy - 1);
	const Vec3& norm = map_.normal[size_t(sz * map_.mapx + sx)];
	const float ns = p.speed.Dot(norm);

	p.speed = p.speed - (norm * ns);
	p.speedLen = p.speed.Length();
	if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
	p.pos = p.pos + Vec3(0.0f, 1.0f, 0.0f) * 0.05f;

	p.curTime += 0.05f;
}

// CFlameProjectile::Update
void Sim::UpdateFlameProjectile(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];

	if (!p.luaMoveCtrl) {
		p.pos = p.pos + p.speed;
		// (UpdateGroundBounce: no Command flame bounces)
		p.speed = p.speed + p.spread;
		p.speedLen = p.speed.Length();
		if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
	}

	p.radius = p.radius + weaponDef.sizeGrowth;

	p.curTime = std::min(p.curTime + p.invTtl, 1.0f);
	p.checkCol = p.checkCol && (p.curTime <= p.physLife);
	p.deleteMe = p.deleteMe || (p.curTime >= 1.0f);
}

}  // namespace commandsim
