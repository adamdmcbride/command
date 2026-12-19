// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CBeamLaser (Sim/Weapons/BeamLaser.cpp): a beam is traced the moment it is
// fired, once per frame of its beam time; what it meets takes that frame's
// share of the damage through CGameHelper::Explosion. Each beam frame leaves
// a CBeamLaserProjectile (a synced projectile that does nothing but live out
// its TTL) and costs one NextVector for the spray. SIM-WEAP: sweep fire
// (sweepFire: the beam keeps firing while it turns from one target position
// to the next, CBeamLaser::UpdateSweep and SweepFireState) and shields that
// reflect beams (shield.repulser) as in Recoil; no BAR weapon has either.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

namespace {
const Vec3 UpVector(0.0f, 1.0f, 0.0f);
// CSolidObject::GetObjectSpaceVec / GetObjectSpacePos
Vec3 ObjectSpaceVec(const Unit& u, const Vec3& v) { return (u.frontdir * v.z) + (u.rightdir * v.x) + (u.updir * v.y); }
Vec3 ObjectSpacePos(const Unit& u, const Vec3& p) { return u.pos + (u.frontdir * p.z) + (u.rightdir * p.x) + (u.updir * p.y); }
// float3::LengthNormalize
float LengthNormalize(Vec3& v) {
	const float len = v.Length();
	if (len > 1e-12f) v = v * (1.0f / len);
	return len;
}
}  // namespace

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
	// (the constructor's sweepFireState.SetDamageAllies: CWeapon's collisionFlags
	// are still 0 there, so a sweep always damages allies)
	w.sweepFire = weaponDef.sweepFire;
	w.sweepDamageAllies = true;
}

// CBeamLaser::UpdatePosAndMuzzlePos
void Sim::BeamLaserUpdatePosAndMuzzlePos(Unit& u, Weapon& w) {
	CUnitScript* script = scripts_.GetScript(u.id);
	if (w.sweepFiring && script != nullptr) {
		const int weaponPiece = script->QueryWeapon(w.weaponNum);
		// (a piece that does not exist has the identity matrix)
		static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
		const float* m = script->GetPieceMatrix(weaponPiece);
		const float* weaponMat = (m != nullptr) ? m : kIdentity;

		const Vec3 relWeaponPos(weaponMat[12], weaponMat[13], weaponMat[14]);
		const Vec3 newWeaponDir = ObjectSpaceVec(u, Vec3(weaponMat[2], weaponMat[6], weaponMat[10]));

		w.relWeaponMuzzlePos = script->GetPiecePos(weaponPiece);

		w.aimFromPos = ObjectSpacePos(u, Vec3(-relWeaponPos.x, relWeaponPos.y, -relWeaponPos.z)); // ??
		w.weaponMuzzlePos = ObjectSpacePos(u, w.relWeaponMuzzlePos);

		w.sweepTempDir = newWeaponDir;
		// (the weapon's vectors are no longer what WeaponUpdateWeaponVectors last worked out)
		w.vectorSource.model = 0;
	} else {
		// 5c788bbeb (2026.11.06): the vectors are current (Sim::UpdateWeaponVectors)
		if (!EngineAtLeast(kEngine2026_11_06)) WeaponUpdateWeaponVectors(u, w);

		if (w.sweepFire) {
			// needed for first call to GetFireDir() when new sweep starts after inactivity
			w.sweepTempDir = (w.weaponMuzzlePos - w.aimFromPos).Normalized();
		}
	}
}

// CBeamLaser::SweepFireState::GetTargetDist2D
float Sim::BeamLaserSweepTargetDist2D(const Weapon& w) const {
	if (w.sweepStartAngle < 0.01f) return w.sweepGoalDst;

	const float sweepCurAngleCos = w.sweepCurrDir.Dot(w.sweepGoalDir);
	const float sweepCurAngleRad = LibmAcos(std::clamp(sweepCurAngleCos, -1.0f, 1.0f));

	// goes from 1 to 0 as the angular difference decreases during the sweep
	const float sweepAngleAlpha = (std::clamp(sweepCurAngleRad / w.sweepStartAngle, 0.0f, 1.0f));

	// get the linearly-interpolated beam length for this point of the sweep
	return (Mix(w.sweepInitDst, w.sweepGoalDst, 1.0f - sweepAngleAlpha));
}

// CBeamLaser::GetFireDir(sweepFire = true, ...)
Vec3 Sim::BeamLaserGetSweepFireDir(Unit& u, Weapon& w) {
	(void)u;
	// need to emit the sweeping beams from the right place
	// NOTE:
	//   this way of implementing sweep-fire is extremely bugged
	//   the intersection points traced by rays from the turning
	//   weapon piece do NOT describe a fluid arc segment between
	//   old and new target positions (nor even a straight line)
	//   --> animation scripts cannot be relied upon to smoothly
	//   vary pitch of the weapon muzzle piece so use workaround
	//
	Vec3 dir = w.sweepTempDir;
	dir = dir.Normalized2D();

	const Vec3 tgtPos = Vec3(dir.x * BeamLaserSweepTargetDist2D(w), 0.0f, dir.z * BeamLaserSweepTargetDist2D(w));
	const float tgtHgt = map_.HeightReal(w.weaponMuzzlePos.x + tgtPos.x, w.weaponMuzzlePos.z + tgtPos.z);

	// NOTE: INTENTIONALLY NOT NORMALIZED HERE
	return (tgtPos + UpVector * (tgtHgt - w.weaponMuzzlePos.y));
}

// CBeamLaser::UpdateSweep
void Sim::BeamLaserUpdateSweep(Unit& u, Weapon& w) {
	// sweeping always happens between targets
	if (!w.HaveTarget()) {
		w.sweepFiring = false;
		return;
	}
	if (!w.sweepFire) return;

	// if current target position changed, start sweeping through a new arc
	// (SweepFireState::StartSweep: float3::operator!=)
	if (!w.currentTargetPos.Equals(w.sweepGoalPos)) {
		// SweepFireState::Init(currentTargetPos, weaponMuzzlePos)
		const Vec3& newTargetPos = w.currentTargetPos;
		const Vec3& muzzlePos = w.weaponMuzzlePos;
		w.sweepInitPos = w.sweepGoalPos;
		w.sweepInitDst = (w.sweepInitPos - muzzlePos).Length2D();

		w.sweepGoalPos = newTargetPos;
		w.sweepGoalDst = (w.sweepGoalPos - muzzlePos).Length2D();
		w.sweepCurrDst = w.sweepInitDst;

		w.sweepInitDir = (w.sweepInitPos - muzzlePos).Normalized();
		w.sweepGoalDir = (w.sweepGoalPos - muzzlePos).Normalized();

		w.sweepStartAngle = LibmAcos(std::clamp(w.sweepInitDir.Dot(w.sweepGoalDir), -1.0f, 1.0f));
		w.sweepFiring = true;
	}

	if (w.sweepFiring) {
		// SweepFireState::Update(GetFireDir(true, false))
		w.sweepCurrDir = BeamLaserGetSweepFireDir(u, w);
		w.sweepCurrDst = LengthNormalize(w.sweepCurrDir);
	}

	// TODO:
	//   also stop sweep if angle no longer changes, spawn
	//   more intermediate beams for large angle and range?
	if (w.sweepFiring && (w.sweepCurrDir.Dot(w.sweepGoalDir) >= 0.95f)) w.sweepFiring = false;

	if (!w.sweepFiring) return;
	if (w.reloadStatus > frame_) return;

	/* FIXME: checking for the full amount but only consuming
	 * a fraction looks odd, could use a good looking at. */
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const SResourcePack cost(weaponDef.metalCost, weaponDef.energyCost);
	Team& team = TeamRef(u.team);
	if (!team.HaveResources(cost)) return;
	// (SResourcePack's operator/: each part divided, a zero divisor gives 1)
	const float salvo = float(w.salvoSize);
	const SResourcePack part((salvo != 0.0f) ? cost.metal / salvo : 1.0f, (salvo != 0.0f) ? cost.energy / salvo : 1.0f);
	if (!team.UseResources(part)) return;

	BeamLaserFireInternal(u, w, w.sweepCurrDir);

	// FIXME:
	//   reloadStatus is normally only set in UpdateFire and only if CanFire
	//   (which is not true during sweeping, the integration should be better)
	w.reloadStatus = frame_ + ToInt(float(w.reloadTime) / u.ws.reloadSpeed);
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
	// (5 % shorter under FPS control)
	const float rangeMod = 1.0f - (0.05f * (u.dc.active ? 1.0f : 0.0f));

	bool tryAgain = true;
	bool doDamage = true;

	float maxLength = w.range * rangeMod;
	float curLength = 0.0f;

	Vec3 curPos = w.weaponMuzzlePos;
	Vec3 hitPos;
	Vec3 newDir;

	// objects at the end of the beam
	int hitUnit = -1;
	int hitFeature = -1;
	CollisionQuery hitColQuery;

	if (!w.sweepFiring) {
		curDir += (rng_.NextVector() * WeaponSprayAngleExperience(u, w));
		curDir = curDir.Normalized();
		maxLength = WeaponGetShapedWeaponRange(w, curDir, maxLength);
	} else {
		// restrict the range when sweeping
		maxLength = std::min(maxLength, w.sweepCurrDst * 1.125f);
	}

	int lastProjID = -1;
	const Vec3 muzzlePos = w.weaponMuzzlePos;
	const unsigned collisionFlags = w.collisionFlags;
	const int targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;

	for (int tries = 0; tries < 5 && tryAgain; ++tries) {
		float beamLength = TraceRay(curPos, curDir, maxLength - curLength, int(collisionFlags), u.allyTeam, &u, hitUnit, hitFeature, &hitColQuery);
		// ad28d7b56 (2026.11.06): TraceRay returns -1 for a zero direction (a point-blank shot)
		if (EngineAtLeast(kEngine2026_11_06)) beamLength = std::max(beamLength, 0.0f);

		if (hitUnit >= 0 && w.sweepFiring && !w.sweepDamageAllies) {
			const Unit* hu = GetUnit(hitUnit);
			if (hu != nullptr && AlliedAllyTeams(hu->allyTeam, u.allyTeam)) { doDamage = false; break; }
		}

		if (!weaponDef.waterWeapon) {
			// terminate beam at water surface if necessary
			if ((curDir.y < 0.0f) && ((curPos.y + curDir.y * beamLength) <= 0.0f)) {
				beamLength = curPos.y / -curDir.y;
				hitUnit = -1;
				hitFeature = -1;
			}
		}

		std::pair<int, int> hitShield(-1, -1);
		if (BeamMeetsShields(u, w, curPos, curDir, beamLength, w.salvoDamageMult, beamLength, &hitShield)) {
			hitUnit = -1;
			hitFeature = -1;
		}

		// same as hitColQuery.GetHitPos() if no water or shield in way
		hitPos = curPos + curDir * beamLength;

		const Unit* shieldOwner = (hitShield.first >= 0) ? GetUnit(hitShield.first) : nullptr;
		const Weapon* shield = (shieldOwner != nullptr) ? &shieldOwner->weapons[size_t(hitShield.second)] : nullptr;
		if (shield != nullptr && defs_.combat.weaponDefs[size_t(shield->def)].shieldRepulser) {
			// reflect
			const Vec3 normal = (hitPos - shield->weaponMuzzlePos).Normalized();
			const Vec3 prjDir = normal * normal.Dot(curDir) * 2.0f;

			newDir = curDir - prjDir;
			tryAgain = true;
		} else {
			tryAgain = false;
		}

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

	if (!doDamage) return;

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

}  // namespace barsim
