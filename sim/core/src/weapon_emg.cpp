// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// SIM-WEAP: the two weapon classes BAR has no unit with, CEmgCannon with its
// CEmgProjectile (Sim/Weapons/EmgCannon.cpp,
// Sim/Projectiles/WeaponProjectiles/EmgProjectile.cpp) and CRifle
// (Sim/Weapons/Rifle.cpp: a ray at once, no projectile).
#include "barsim/sim.h"

#include <algorithm>
#include <cmath>

namespace barsim {

namespace {

// CGameHelper::CalcImpulseScale
float CalcImpulseScale(const DamageArray& damages, const float expDistanceMod) {
	const float impulseDmgMult = (damages.GetDefault() + damages.impulseBoost);
	const float rawImpulseScale = damages.impulseFactor * expDistanceMod * impulseDmgMult;
	return std::clamp(rawImpulseScale, -MAX_EXPLOSION_IMPULSE, MAX_EXPLOSION_IMPULSE);
}

}  // namespace

// CEmgCannon::FireImpl
void Sim::EmgCannonFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	Vec3 dir = w.currentTargetPos - w.weaponMuzzlePos;
	// float3::LengthNormalize
	const float dist = dir.Length();
	if (dist > 1e-12f) dir = dir * (1.0f / dist);

	// [?] StrafeAirMoveType cannot align itself properly, change back when that is fixed
	if (w.onlyForward && u.def->IsStrafingAirUnit()) dir = u.frontdir;

	dir += (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w));
	dir = dir.Normalized();

	Projectile p;
	p.type = ProjectileType::Emg;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.pos = w.weaponMuzzlePos;
	p.speed = dir * w.projectileSpeed;
	p.ttl = (w.ttl > 0) ? w.ttl : ToInt(std::ceil(std::max(dist, w.range) / w.projectileSpeed));

	PushWeaponFiredEvent(u, w, dir, w.currentTargetPos);
	LoadWeaponProjectile(&u, &w, p);
}

// CEmgProjectile::Update
void Sim::UpdateEmgProjectile(Projectile& p) {
	// disable collisions when ttl reaches 0 since the
	// projectile will travel far past its range while
	// fading out
	p.checkCol = p.checkCol && (p.ttl >= 0);
	p.deleteMe = p.deleteMe || (p.intensity <= 0.0f);

	p.pos = p.pos + (p.speed * float(1 - int(p.luaMoveCtrl)));

	if (p.ttl <= 0) {
		// fade out over the next 10 frames at most
		p.intensity -= 0.1f;
		p.intensity = std::max(p.intensity, 0.0f);
	}
	// (else: the trail's explosion generator, not synced)

	const int pid = p.id;
	WeaponProjectileUpdateGroundBounce(p);
	// (UpdateInterception: UpdateWeaponProjectile, after this)
	if (Projectile* self = MutableProjectile(pid)) --self->ttl;
}

// CRifle::FireImpl
void Sim::RifleFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	Vec3 dir = (w.currentTargetPos - w.weaponMuzzlePos).Normalized();
	dir += (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w));
	dir = dir.Normalized();

	int hitUnit = -1;
	int hitFeature = -1;

	const float length = TraceRay(w.weaponMuzzlePos, dir, w.range, int(w.collisionFlags), u.allyTeam, &u, hitUnit, hitFeature, nullptr);
	const DamageArray damages = DamageArray::FromWeaponDef(weaponDef, int(defs_.combat.armorTypes.size()));
	const float impulse = CalcImpulseScale(damages, 1.0f);

	PushWeaponFiredEvent(u, w, dir, w.weaponMuzzlePos + dir * length);

	if (hitUnit >= 0) {
		if (Unit* hu = Find(hitUnit)) DoDamage(*hu, damages, dir * impulse, &u, weaponDef.id, -1);
	} else if (hitFeature >= 0) {
		FeatureDoDamage(hitFeature, damages, dir * impulse, &u, weaponDef.id, -1);
	}
}

}  // namespace barsim
