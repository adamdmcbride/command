// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CDGunWeapon and its projectile, CFireBallProjectile (Sim/Weapons/
// DGunWeapon.cpp, Sim/Projectiles/WeaponProjectiles/FireBallProjectile.cpp),
// and what Lua does to a projectile in flight (LuaSyncedCtrl::
// SetProjectilePosition / SetProjectileVelocity / SetProjectileCollision /
// DeleteProjectile), which is how Command's unit_dgun_behaviour gadget turns the
// engine's fireball into the D-gun: see command_dgun_gadget.cpp.
//
// A fireball's sparks are drawn from the unsynced generator; only their
// number and remaining time is synced state (the projectile is deleted when
// it has stopped colliding and the last spark has gone).
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

namespace {
constexpr float MAX_UNIT_SPEED = 1e3f;   // Sim/Misc/GlobalConstants.h
constexpr int MAX_SPARKS = 12;           // sizeof(sparks) / sizeof(sparks[0])
}  // namespace

// CDGunWeapon::FireImpl
void Sim::DGunFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	Vec3 dir = w.currentTargetPos - w.weaponMuzzlePos;

	dir = dir.Normalized();
	dir += (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w));
	dir = dir.Normalized();

	Projectile p;
	p.type = ProjectileType::FireBall;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.pos = w.weaponMuzzlePos;
	p.targetPos = w.currentTargetPos;
	p.speed = dir * w.projectileSpeed;
	p.ttl = 1;

	PushWeaponFiredEvent(u, w, dir, w.currentTargetPos);
	LoadWeaponProjectile(&u, &w, p);
}

// CFireBallProjectile::Update
void Sim::UpdateFireBallProjectile(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];

	if (p.checkCol) {
		if (!p.luaMoveCtrl) {
			p.pos = p.pos + p.speed;
			// (speed.w and dir are left as they are)
			p.speed.y += (p.myGravity * weaponDef.gravityAffected);
		}

		// TraveledRange()
		p.checkCol = !(weaponDef.noExplode && ((p.pos - p.startPos).SqLength() > (p.myRange * p.myRange)));

		// EmitSpark
		if (p.numSparks != MAX_SPARKS) p.sparkTtl[p.numSparks++] = MAX_SPARKS;
	} else {
		p.deleteMe = p.deleteMe || (p.numSparks == 0);
	}

	// TickSparks
	for (int i = 0; i < p.numSparks; /*no-op*/) {
		if ((--p.sparkTtl[i]) <= 0) {
			p.sparkTtl[i] = p.sparkTtl[--p.numSparks];
			continue;
		}
		i++;
	}

	WeaponProjectileUpdateGroundBounce(p);
}

// ---- LuaSyncedCtrl: a projectile in flight -----------------------------------

bool Sim::SetProjectilePosition(int projectileId, const Vec3& pos) {
	for (Projectile& p : projectiles_) {
		if (p.id != projectileId) continue;
		p.pos = pos;
		return true;
	}
	return false;
}

// SetWorldObjectVelocity: CProjectile::SetVelocityAndSpeed
bool Sim::SetProjectileVelocity(int projectileId, const Vec3& vel) {
	for (Projectile& p : projectiles_) {
		if (p.id != projectileId) continue;
		p.speed.x = std::clamp(vel.x, -MAX_UNIT_SPEED, MAX_UNIT_SPEED);
		p.speed.y = std::clamp(vel.y, -MAX_UNIT_SPEED, MAX_UNIT_SPEED);
		p.speed.z = std::clamp(vel.z, -MAX_UNIT_SPEED, MAX_UNIT_SPEED);
		p.speedLen = p.speed.Length();
		if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
		return true;
	}
	return false;
}

// proj->Collision()
bool Sim::SetProjectileCollision(int projectileId) {
	for (Projectile& p : projectiles_) {
		if (p.id != projectileId) continue;
		if (p.type == ProjectileType::Piece) {
			PieceProjectileCollision(p, -1, -1, true);
		} else {
			WeaponProjectileGroundCollision(p);
		}
		return true;
	}
	return false;
}

// proj->Delete()
bool Sim::DeleteProjectile(int projectileId) {
	for (Projectile& p : projectiles_) {
		if (p.id != projectileId) continue;
		p.deleteMe = true;
		p.checkCol = false;
		return true;
	}
	return false;
}

}  // namespace commandsim
