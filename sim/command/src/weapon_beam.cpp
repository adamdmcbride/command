// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CBeamLaser (Sim/Weapons/BeamLaser.cpp): a beam is traced the moment it is
// fired, once per frame of its beam time; what it meets takes that frame's
// share of the damage through CGameHelper::Explosion. Each beam frame leaves
// a CBeamLaserProjectile (a synced projectile that does nothing but live out
// its TTL) and costs one NextVector for the spray. Sweep fire is not ported
// (no Command weapon has it), nor shields that reflect beams.
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

// CBeamLaser::Init, before CWeapon::Init
void Sim::BeamLaserInit(Unit& u, Weapon& w) {
	(void)u;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	if (!weaponDef.beamBurst) {
		w.salvoDelay = 0;
		w.salvoSize = ToInt(weaponDef.beamTime * float(GAME_SPEED));
		w.salvoSize = std::max(w.salvoSize, 1);

		// multiply damage with this on each shot so the total damage done is correct
		w.salvoDamageMult = 1.0f / float(w.salvoSize);
	}
}

// CBeamLaser::GetFireDir(sweepFire = false, scriptCall)
Vec3 Sim::BeamLaserGetFireDir(Unit& u, Weapon& w, bool scriptCall) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	Vec3 dir = w.currentTargetPos - w.weaponMuzzlePos;

	if (scriptCall) {
		dir = dir.Normalized();
	} else {
		// [?] StrafeAirMovetype cannot align itself properly, change back when that is fixed
		if (w.onlyForward && u.def->IsStrafingAirUnit()) {
			dir = u.frontdir;
		} else if (w.salvoLeft == w.salvoSize - 1) {
			w.oldDir = (dir = dir.Normalized());
		} else if (weaponDef.beamBurst) {
			dir = dir.Normalized();
		} else {
			dir = w.oldDir;
		}

		dir += WeaponSalvoErrorExperience(u, w);
		dir = dir.Normalized();

		// NOTE:
		//  on units with (extremely) long weapon barrels the muzzle
		//  can be on the far side of the target unit such that <dir>
		//  would point away from it
		if ((w.currentTargetPos - w.weaponMuzzlePos).Dot(w.currentTargetPos - UnitAimPos(u)) < 0.0f) {
			dir = -dir;
		}
	}

	return dir;
}

// CBeamLaser::FireInternal
void Sim::BeamLaserFireInternal(Unit& u, Weapon& w, Vec3 curDir) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const int ownerId = u.id;
	const int weaponNum = w.weaponNum;

	float actualRange = w.range;
	// (FPS mode: rangeMod = 1)
	const float rangeMod = 1.0f - (0.05f * 0.0f);

	bool tryAgain = true;

	float maxLength = w.range * rangeMod;
	float curLength = 0.0f;

	Vec3 curPos = w.weaponMuzzlePos;
	Vec3 hitPos;
	Vec3 newDir;

	// objects at the end of the beam
	int hitUnit = -1;
	int hitFeature = -1;
	CollisionQuery hitColQuery;

	// (not sweep firing)
	curDir += (rng_.NextVector() * WeaponSprayAngleExperience(u, w));
	curDir = curDir.Normalized();
	maxLength = WeaponGetShapedWeaponRange(w, curDir, maxLength);

	int lastProjID = -1;
	const Vec3 muzzlePos = w.weaponMuzzlePos;
	const unsigned collisionFlags = w.collisionFlags;
	const int targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;

	for (int tries = 0; tries < 5 && tryAgain; ++tries) {
		float beamLength = TraceRay(curPos, curDir, maxLength - curLength, int(collisionFlags), u.allyTeam, &u, hitUnit, hitFeature, &hitColQuery);

		if (!weaponDef.waterWeapon) {
			// terminate beam at water surface if necessary
			if ((curDir.y < 0.0f) && ((curPos.y + curDir.y * beamLength) <= 0.0f)) {
				beamLength = curPos.y / -curDir.y;
				hitUnit = -1;
				hitFeature = -1;
			}
		}

		if (BeamMeetsShields(u, w, curPos, curDir, beamLength, w.salvoDamageMult, beamLength)) {
			// (a shield that reflects beams: not ported)
			hitUnit = -1;
			hitFeature = -1;
		}

		// same as hitColQuery.GetHitPos() if no water or shield in way
		hitPos = curPos + curDir * beamLength;

		// (no shield: no reflection)
		tryAgain = false;

		{
			// WeaponProjectileFactory::LoadProjectile: a CBeamLaserProjectile
			Projectile p;
			p.type = ProjectileType::BeamLaser;
			p.weaponDefIndex = w.def;
			p.targetUnitId = targetUnitId;
			p.pos = curPos;
			p.targetPos = hitPos;
			p.ttl = weaponDef.beamTTL;
			lastProjID = LoadWeaponProjectile(&u, &w, p);

			CombatEvent ev;
			ev.type = CombatEvent::BeamFired;
			ev.frame = frame_;
			ev.a = ownerId;
			ev.b = lastProjID;
			ev.c = hitUnit;
			ev.weaponDef = weaponDef.id;
			ev.pos = curPos;
			ev.target = hitPos;
			ev.dir = curDir;
			ev.f = beamLength;
			ev.g = float(hitFeature);
			combatEvents_.push_back(ev);
		}

		curPos = hitPos;
		curDir = newDir;
		curLength += beamLength;
	}

	PushWeaponFiredEvent(u, w, (hitPos - muzzlePos).Normalized(), hitPos);

	if (hitUnit >= 0) {
		if (Unit* hu = Find(hitUnit)) {
			// hitUnit->SetLastHitPiece(hitColQuery.GetHitPiece(), gs->frameNum)
			if (hitColQuery.hitPiece >= 0) {
				hu->cs.lastHitPiece = hitColQuery.hitPiece;
				hu->cs.lastHitPieceFrame = frame_;
			}

			// FIXME? still assumes spherical CV's
			actualRange += (hu->radius * weaponDef.targetBorder * float(weaponDef.targetBorder > 0.0f));
		}
	}

	if (curLength < maxLength) {
		// make it possible to always hit with some minimal intensity (melee weapons have use for that)
		const float hitIntensity = std::max(weaponDef.minIntensity, 1.0f - curLength / (actualRange * 2.0f));

		const DamageArray baseDamages = WeaponDynamicDamages(w, muzzlePos, curPos);
		const DamageArray da = baseDamages * (hitIntensity * w.salvoDamageMult);

		ExplosionParams params;
		params.pos = hitPos;
		params.dir = curDir;
		params.damages = da;
		params.weaponDef = w.def;
		params.ownerId = ownerId;
		params.hitUnitId = hitUnit;
		params.hitFeatureId = hitFeature;
		params.craterAreaOfEffect = weaponDef.craterAreaOfEffect;
		params.damageAreaOfEffect = weaponDef.damageAreaOfEffect;
		params.edgeEffectiveness = weaponDef.edgeEffectiveness;
		params.explosionSpeed = weaponDef.explosionSpeed;
		params.gfxMod = 1.0f;
		params.maxGroundDeformation = 0.0f;
		params.impactOnly = weaponDef.impactOnly;
		params.ignoreOwner = weaponDef.noExplode || weaponDef.noSelfDamage;
		params.damageGround = true;
		params.projectileId = lastProjID;

		Explosion(params);
	}
	(void)weaponNum;
}

}  // namespace commandsim
