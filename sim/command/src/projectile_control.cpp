// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What Lua changes on a projectile in flight (LuaSyncedCtrl): its time to
// live, its gravity, who moves it, what it homes on.
#include "commandsim/sim.h"

namespace commandsim {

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
	return true;
}

bool Sim::SetProjectileTargetPos(int projectileId, const Vec3& pos) {
	Projectile* p = MutableProjectile(projectileId);
	if (p == nullptr || !p->weapon) return false;
	p->targetPos = pos;
	return true;
}

}  // namespace commandsim
