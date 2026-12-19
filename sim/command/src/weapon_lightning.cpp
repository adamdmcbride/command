// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CLightningCannon and CLightningProjectile (Sim/Weapons/LightningCannon.cpp,
// Sim/Projectiles/WeaponProjectiles/LightningProjectile.cpp): the bolt is
// traced the moment it is fired and what it meets takes the damage at once;
// the projectile is a row that lives `beamTTL` frames and draws its jagged
// shape from the synced stream (18 numbers when made, 18 a frame). The sparks
// that jump on to other units are Command's unit_lightning_splash_dmg gadget.
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

// CLightningCannon::FireImpl
void Sim::LightningFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const int ownerId = u.id;

	const Vec3 curPos = w.weaponMuzzlePos;
	Vec3 curDir = (w.currentTargetPos - w.weaponMuzzlePos).Normalized();

	curDir += (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w));
	curDir = curDir.Normalized();

	int hitUnit = -1;
	int hitFeature = -1;
	CollisionQuery hitColQuery;

	const float shapedRange = WeaponGetShapedWeaponRange(w, curDir, w.range);

	float boltLength = TraceRay(curPos, curDir, shapedRange, int(w.collisionFlags), u.allyTeam, &u, hitUnit, hitFeature, &hitColQuery);

	if (!weaponDef.waterWeapon) {
		// terminate bolt at water surface if necessary
		if ((curDir.y < 0.0f) && ((curPos.y + curDir.y * boltLength) <= 0.0f)) {
			boltLength = curPos.y / -curDir.y;
			hitUnit = -1;
			hitFeature = -1;
		}
	}

	if (BeamMeetsShields(u, w, curPos, curDir, shapedRange, 1.0f, boltLength)) {
		hitUnit = -1;
		hitFeature = -1;
	}

	if (hitUnit >= 0 && hitColQuery.hitPiece >= 0) {
		// hitUnit->SetLastHitPiece(hitColQuery.GetHitPiece(), gs->frameNum)
		if (Unit* hu = Find(hitUnit)) {
			hu->cs.lastHitPiece = hitColQuery.hitPiece;
			hu->cs.lastHitPieceFrame = frame_;
		}
	}

	const Vec3 muzzlePos = w.weaponMuzzlePos;
	const Vec3 currentTargetPos = w.currentTargetPos;
	const DamageArray damageArray = WeaponDynamicDamages(w, muzzlePos, currentTargetPos);
	const int weaponDefIndex = w.def;

	Projectile p;
	p.type = ProjectileType::Lightning;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.pos = curPos;
	p.targetPos = curPos + curDir * (boltLength + 10.0f);
	p.ttl = weaponDef.beamTTL;

	PushWeaponFiredEvent(u, w, curDir, curPos + curDir * boltLength);
	const int projID = LoadWeaponProjectile(&u, &w, p);

	{
		CombatEvent ev;
		ev.type = CombatEvent::BeamFired;
		ev.frame = frame_;
		ev.a = ownerId;
		ev.b = projID;
		ev.c = hitUnit;
		ev.weaponDef = weaponDef.id;
		ev.pos = curPos;
		ev.target = curPos + curDir * boltLength;
		ev.dir = curDir;
		ev.f = boltLength;
		ev.g = float(hitFeature);
		combatEvents_.push_back(ev);
	}

	ExplosionParams params;
	params.pos = curPos + curDir * boltLength;
	params.dir = curDir;
	params.damages = damageArray;
	params.weaponDef = weaponDefIndex;
	params.ownerId = ownerId;
	params.hitUnitId = hitUnit;
	params.hitFeatureId = hitFeature;
	params.craterAreaOfEffect = weaponDef.craterAreaOfEffect;
	params.damageAreaOfEffect = weaponDef.damageAreaOfEffect;
	params.edgeEffectiveness = weaponDef.edgeEffectiveness;
	params.explosionSpeed = weaponDef.explosionSpeed;
	params.gfxMod = 0.5f;
	params.maxGroundDeformation = 0.0f;
	params.impactOnly = weaponDef.impactOnly;
	params.ignoreOwner = weaponDef.noExplode || weaponDef.noSelfDamage;
	params.damageGround = false;
	params.projectileId = projID;

	Explosion(params);
}

// CLightningProjectile's displacements: only their draws are synced state.
// The constructor's and Update's.
void Sim::LightningDisplacementDraws() {
	for (int d = 1; d < 10; ++d) {
		rng_.NextFloat();
		rng_.NextFloat();
	}
}

// CLightningProjectile::Update
void Sim::UpdateLightningProjectile(Projectile& p) {
	if (--p.ttl <= 0) p.deleteMe = true;
	LightningDisplacementDraws();
}

}  // namespace commandsim
