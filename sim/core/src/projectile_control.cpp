// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What Lua changes on a projectile in flight (LuaSyncedCtrl): its time to
// live, its gravity, who moves it, what it homes on.
#include "barsim/sim.h"

namespace barsim {

Projectile* Sim::MutableProjectile(int projectileId) {
	for (Projectile& p : projectiles_) {
		if (p.id == projectileId) return &p;
	}
	return nullptr;
}

bool Sim::SetProjectileTimeToLive(int projectileId, int ttl) {
	Projectile* p = MutableProjectile(projectileId);
	if (p == nullptr || !p->weapon) return false;
	p->ttl = ttl;
	return true;
}

bool Sim::SetProjectileGravity(int projectileId, float gravity) {
	Projectile* p = MutableProjectile(projectileId);
	if (p == nullptr) return false;
	p->myGravity = gravity;
	return true;
}

bool Sim::SetProjectileMoveControl(int projectileId, bool on) {
	Projectile* p = MutableProjectile(projectileId);
	if (p == nullptr) return false;
	p->luaMoveCtrl = on;
	return true;
}

bool Sim::SetProjectileTargetObject(int projectileId, int unitId, int targetProjectileId) {
	Projectile* p = MutableProjectile(projectileId);
	if (p == nullptr || !p->weapon) return false;
	p->targetUnitId = unitId;
	p->interceptTargetId = targetProjectileId;
	p->decoyFlareId = -1;   // (a flare it followed is no longer its target)
	return true;
}

// SIM-WEAP. LuaSyncedCtrl::SetProjectileIgnoreTrackingError: missiles,
// starburst missiles and torpedoes home on their target's true place
bool Sim::SetProjectileIgnoreTrackingError(int projectileId, bool ignore) {
	Projectile* p = MutableProjectile(projectileId);
	if (p == nullptr) return false;
	if (p->type != ProjectileType::Missile && p->type != ProjectileType::Starburst && p->type != ProjectileType::Torpedo) return false;
	p->ignoreTrackingError = ignore;
	return true;
}

// LuaSyncedCtrl::SetProjectileIsIntercepted: CWeaponProjectile::SetBeingIntercepted
bool Sim::SetProjectileIsIntercepted(int projectileId, bool intercepted) {
	Projectile* p = MutableProjectile(projectileId);
	if (p == nullptr || !p->weapon) return false;
	p->targeted = intercepted;
	return true;
}

// LuaSyncedCtrl::UnitWeaponFire: CWeapon::Fire(false), whatever the weapon is doing
bool Sim::UnitWeaponFire(int unitId, int weaponNum) {
	Unit* u = Find(unitId);
	if (u == nullptr || weaponNum < 0 || size_t(weaponNum) >= u->weapons.size()) return false;
	Weapon& w = u->weapons[size_t(weaponNum)];
	if (w.def < 0) return false;
	WeaponFire(*u, w, false);
	return true;
}

bool Sim::SetProjectileTargetPos(int projectileId, const Vec3& pos) {
	Projectile* p = MutableProjectile(projectileId);
	if (p == nullptr || !p->weapon) return false;
	p->targetPos = pos;
	return true;
}

}  // namespace barsim
