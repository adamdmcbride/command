// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CWeapon (Sim/Weapons/Weapon.cpp) and CWeaponLoader::InitWeapons: a weapon's
// frame (Update: target, lead, aim through the script, fire, salvo), its slow
// update (target upkeep and auto-targeting), the targets it is given and what
// CUnit does with its weapons (AttackUnit, AttackGround,
// DropCurrentAttackTarget). Function for function, in Recoil's order; the
// subclasses' overrides are dispatched by weapon type.
#include "barsim/sim.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

namespace barsim {

namespace {

const Vec3 UpVector(0.0f, 1.0f, 0.0f);

// CSolidObject::GetObjectSpaceVec / GetObjectSpacePos
Vec3 ObjectSpaceVec(const Unit& u, const Vec3& v) { return (u.frontdir * v.z) + (u.rightdir * v.x) + (u.updir * v.y); }
Vec3 ObjectSpacePos(const Unit& u, const Vec3& p) { return u.pos + (u.frontdir * p.z) + (u.rightdir * p.x) + (u.updir * p.y); }

}  // namespace

// ---- CWeaponLoader ----------------------------------------------------------

// CWeaponLoader::InitWeapons: called once the unit's script exists and
// before its Create runs (CUnit::PostInit)
void Sim::InitWeapons(Unit& u) {
	if (u.ws.weaponsInited) return;
	u.ws.weaponsInited = true;

	const CombatUnitDef* cu = defs_.CombatOf(*u.def);
	if (cu == nullptr) return;

	// flares (SIM-WEAP, weapon_flare.cpp)
	if (cu->canDropFlare) {
		u.ws.flares = true;
		flareUnits_.push_back(u.id);
	}

	// (LoadWeapons skips mounts without a definition; match them up again)
	size_t n = 0;
	for (const UnitDefWeapon& mount : cu->weapons) {
		if (mount.def < 0) continue;
		if (n >= u.weapons.size()) break;
		u.weapons[n].weaponNum = int(n);
		InitWeapon(u, u.weapons[n], &mount);
		n++;
	}

	if (gameHooks_ != nullptr) gameHooks_->UnitWeaponsLoaded(*this, u);
}

// CWeaponLoader::InitWeapon
void Sim::InitWeapon(Unit& u, Weapon& weapon, const UnitDefWeapon* defWeapon) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(weapon.def)];

	weapon.reloadTime = std::max(1, ToInt(weaponDef.reload * float(GAME_SPEED)));
	weapon.projectileSpeed = weaponDef.projectileSpeed;

	weapon.accuracyError = weaponDef.accuracy;
	weapon.sprayAngle = weaponDef.sprayAngle;

	weapon.salvoSize = weaponDef.salvoSize;
	weapon.salvoDelay = ToInt(weaponDef.salvoDelay * float(GAME_SPEED));
	// 9f598957e (2026.11.06): windup is never negative
	weapon.salvoWindup = EngineAtLeast(kEngine2026_11_06) ? std::max(0, weaponDef.salvoWindupFrames) : weaponDef.salvoWindupFrames;
	weapon.projectilesPerShot = weaponDef.projectilesPerShot;

	weapon.onlyForward = weaponDef.onlyForward;
	weapon.maxForwardAngleDif = Cos(weaponDef.maxAngle);
	weapon.maxMainDirAngleDif = defWeapon->maxMainDirAngleDif;
	weapon.mainDir = defWeapon->mainDir;

	weapon.badTargetCategory = defWeapon->badTargetCat;
	weapon.onlyTargetCategory = defWeapon->onlyTargetCat;

	// can only slave to an already-loaded weapon
	if (defWeapon->slavedTo > 0 && defWeapon->slavedTo <= weapon.weaponNum) weapon.slavedTo = defWeapon->slavedTo - 1;

	weapon.heightBoostFactor = weaponDef.heightBoostFactor;
	weapon.collisionFlags = weaponDef.collisionFlags;

	weapon.avoidFlags |= (COLLISION_NONEUTRALS   * unsigned(!weaponDef.avoidNeutral));
	weapon.avoidFlags |= (COLLISION_NOFRIENDLIES * unsigned(!weaponDef.avoidFriendly));
	weapon.avoidFlags |= (COLLISION_NOFEATURES   * unsigned(!weaponDef.avoidFeature));
	weapon.avoidFlags |= (COLLISION_NOGROUND     * unsigned(!weaponDef.avoidGround));
	weapon.avoidFlags |= (COLLISION_NOCLOAKED    * unsigned(!weaponDef.avoidCloaked));

	// store availability of {Query,AimFrom}Weapon script functions, etc
	WeaponInit(u, weapon);
	WeaponUpdateRange(weapon, weaponDef.range);

	u.ws.maxRange = std::max(weapon.range, u.ws.maxRange);

	weapon.weaponAimAdjustPriority = defWeapon->weaponAimAdjustPriority;
	weapon.fastAutoRetargeting = defWeapon->fastAutoRetargeting;
	weapon.fastQueryPointUpdate = defWeapon->fastQueryPointUpdate;
	weapon.accurateLeading = defWeapon->accurateLeading;
	weapon.burstControlWhenOutOfArc = defWeapon->burstControlWhenOutOfArc;

	weapon.ttl = ToInt(weaponDef.flightTime);
}

// CWeapon::Init and the subclasses' own (CCannon, CBeamLaser, CDGunWeapon)
void Sim::WeaponInit(Unit& u, Weapon& w) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	// CWeaponLoader::LoadWeapon: what an aircraft drops into the water
	w.dropTorpedoes = (w.type == WeaponType::TorpedoLauncher && u.def->canFly && !weaponDef.subMissile);
	if (w.IsBombDropper()) BombDropperInit(w);

	switch (w.type) {
		case WeaponType::Cannon: CannonInit(u, w); break;
		case WeaponType::BeamLaser: BeamLaserInit(u, w); break;
		default: break;
	}

	// CWeapon::Init
	WeaponUpdateWeaponPieces(u, w);
	WeaponUpdateWeaponVectors(u, w);

	w.muzzleFlareSize = std::min(weaponDef.damageAreaOfEffect * 0.2f, std::min(1500.f, weaponDef.Damage(0)) * 0.003f);

	if (weaponDef.interceptor) interceptorWeapons_.emplace_back(u.id, w.weaponNum);
	// (owner->stockpileWeapon: StockpileWeapon() looks for it)
	// (owner->shieldWeapon: ShieldWeapon() looks for it)
	if (w.type == WeaponType::Shield) ShieldInit(u, w);

	// CBeamLaser::Init / CDGunWeapon::Init, after CWeapon::Init
	if (w.type == WeaponType::BeamLaser) w.muzzleFlareSize = 0.0f;
	if (w.type == WeaponType::DGun) w.muzzleFlareSize = 1.5f;
}

// CWeapon::UpdateRange and its overrides
void Sim::WeaponUpdateRange(Weapon& w, float val) {
	switch (w.type) {
		case WeaponType::Cannon: CannonUpdateRange(w, val); return;
		case WeaponType::LaserCannon: LaserCannonUpdateRange(w, val); return;
		default: break;
	}
	w.range = val;
}

// ---- pieces and vectors -----------------------------------------------------

// CWeapon::UpdateWeaponPieces
void Sim::WeaponUpdateWeaponPieces(Unit& u, Weapon& w, bool updateAimFrom) {
	CUnitScript* script = scripts_.GetScript(u.id);
	if (script == nullptr) {
		// (no script at all: what CNullUnitScript answers)
		w.hasBlockShot = false;
		w.hasTargetWeight = false;
		w.aimFromPiece = -1;
		w.muzzlePiece = -1;
		return;
	}

	w.hasBlockShot = script->HasBlockShot(w.weaponNum);
	w.hasTargetWeight = script->HasTargetWeight(w.weaponNum);

	w.muzzlePiece = script->QueryWeapon(w.weaponNum);

	if (updateAimFrom) w.aimFromPiece = script->AimFromWeapon(w.weaponNum);

	// some scripts only implement one of these
	const bool aimExists = script->PieceExists(w.aimFromPiece);
	const bool muzExists = script->PieceExists(w.muzzlePiece);

	if (aimExists && muzExists) return; // everything fine

	if (!aimExists && muzExists) {
		w.aimFromPiece = w.muzzlePiece;
		return;
	}
	if (aimExists && !muzExists) {
		w.muzzlePiece = w.aimFromPiece;
		return;
	}

	w.aimFromPiece = -1;
	w.muzzlePiece = -1;
}

// (a zero's sign counts: it can reach the result)
static inline bool SameBits(const Vec3& a, const Vec3& b) { return std::memcmp(&a, &b, sizeof(Vec3)) == 0; }

// CWeapon::UpdateWeaponVectors
void Sim::WeaponUpdateWeaponVectors(Unit& u, Weapon& w) {
	CUnitScript* script = scripts_.GetScript(u.id);
	Weapon::VectorSource& from = w.vectorSource;

	// the same pieces, not moved, on a unit where it was: the vectors are the same
	if (script != nullptr && from.model != 0 && from.model == script->localModel.Version()
	    && from.aimFromPiece == w.aimFromPiece && from.muzzlePiece == w.muzzlePiece
	    && SameBits(from.pos, u.pos) && SameBits(from.frontdir, u.frontdir) && SameBits(from.rightdir, u.rightdir) && SameBits(from.updir, u.updir)
	    && !script->PieceDirty(w.aimFromPiece) && !script->PieceDirty(w.muzzlePiece)) {
		w.aimFromPos = from.aimFromPos;
#ifdef BARSIM_CHECK_CACHES                       // (a build for tests: works them out all the same)
		Vec3 muzzle = w.relWeaponMuzzlePos, dir = w.weaponDir;
		script->GetEmitDirPos(w.muzzlePiece, muzzle, dir);
		if (!SameBits(script->GetPiecePos(w.aimFromPiece), w.relAimFromPos) || !SameBits(muzzle, w.relWeaponMuzzlePos)
		    || !SameBits(ObjectSpacePos(u, w.relAimFromPos), w.aimFromPos) || !SameBits(ObjectSpacePos(u, muzzle), w.weaponMuzzlePos)
		    || !SameBits(ObjectSpaceVec(u, dir).Normalized(), w.weaponDir)) {
			std::fprintf(stderr, "BARSIM_CHECK_CACHES weapon vectors of unit %d, frame %d\n", u.id, frame_);
			std::abort();
		}
#endif
		if (w.aimFromPos.y < map_.HeightReal(w.aimFromPos.x, w.aimFromPos.z)) w.aimFromPos = u.pos + UpVector * 10.0f;
		return;
	}

	from.model = 0;
	if (script != nullptr) {
		w.relAimFromPos = script->GetPiecePos(w.aimFromPiece);
		script->GetEmitDirPos(w.muzzlePiece, w.relWeaponMuzzlePos, w.weaponDir);
	} else {
		// CUnitScript::GetPiecePos of a piece that does not exist
		w.relAimFromPos = Vec3();
	}

	w.aimFromPos = ObjectSpacePos(u, w.relAimFromPos);
	w.weaponMuzzlePos = ObjectSpacePos(u, w.relWeaponMuzzlePos);
	w.weaponDir = ObjectSpaceVec(u, w.weaponDir).Normalized();

	// (a muzzle that is no piece keeps its direction and turns it on every time)
	if (script != nullptr && script->PieceExists(w.aimFromPiece) && script->PieceExists(w.muzzlePiece)) {
		from = {script->localModel.Version(), w.aimFromPiece, w.muzzlePiece, u.pos, u.frontdir, u.rightdir, u.updir, w.aimFromPos};
	}

	// hope that we are underground because we are a popup weapon and will come above ground later
	if (w.aimFromPos.y < map_.HeightReal(w.aimFromPos.x, w.aimFromPos.z)) {
		w.aimFromPos = u.pos + UpVector * 10.0f;
	}
}

// CWeapon::UpdateWantedDir and its overrides
void Sim::WeaponUpdateWantedDir(Unit& u, Weapon& w) {
	if (w.type == WeaponType::Cannon) {
		// CCannon::UpdateWantedDir
		w.wantedDir = CannonGetWantedDir(w, w.currentTargetPos - w.aimFromPos);
		return;
	}

	if (!w.onlyForward) {
		w.wantedDir = (w.currentTargetPos - w.aimFromPos).Normalized();
	} else {
		w.wantedDir = u.frontdir;
	}

	if (w.type == WeaponType::MissileLauncher) {
		// CMissileLauncher::UpdateWantedDir
		const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
		if (weaponDef.trajectoryHeight > 0.0f) {
			w.wantedDir.y += weaponDef.trajectoryHeight;
			w.wantedDir = w.wantedDir.Normalized();   // float3::Normalize
		}
	}
}

// CWeapon::GetPredictedImpactTime and its overrides: how long time we
// predict it take for a projectile to reach target
float Sim::WeaponGetPredictedImpactTime(const Weapon& w, const Vec3& p) const {
	if (w.type == WeaponType::BeamLaser) {
		// beamburst tracks the target during the burst so there's no need to lead
		const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
		return (float(w.salvoSize) * 0.5f * float(1 - int(weaponDef.beamBurst)));
	}
	// CLightningCannon, CRifle: there at once
	if (w.type == WeaponType::LightningCannon || w.type == WeaponType::Rifle) return 0.0f;
	//TODO take target's speed into account? (not just its position)
	return (w.aimFromPos - p).Length() / w.projectileSpeed;
}

// CWeapon::GetAimFromPos and its overrides (CCannon, CMissileLauncher,
// CStarburstLauncher: always the muzzle)
const Vec3& Sim::WeaponGetAimFromPos(const Weapon& w, bool useMuzzle) const {
	switch (w.type) {
		case WeaponType::Cannon:
		case WeaponType::MissileLauncher:
		case WeaponType::StarburstLauncher:
			return w.weaponMuzzlePos;
		default: break;
	}
	return (useMuzzle ? w.weaponMuzzlePos : w.aimFromPos);
}

// ---- CUnit::UpdateWeapons, CWeapon::Update ----------------------------------

void Sim::UpdateWeapons(Unit& u) {
	if (!CanUpdateWeapons(u)) return;

	for (size_t i = 0; i < u.weapons.size(); ++i) {
		Weapon& w = u.weapons[i];
		if (w.def < 0) continue;
		if (w.type == WeaponType::Shield) { ShieldUpdate(u, w); continue; }
		if (!w.DrawsOnSlowUpdate()) continue;   // CNoWeapon has an Update of its own
		WeaponUpdate(u, w);
	}
}

void Sim::WeaponUpdate(Unit& u, Weapon& w) {
	// CBeamLaser::Update: UpdatePosAndMuzzlePos, CWeapon::Update, UpdateSweep
	if (w.type == WeaponType::BeamLaser) {
		BeamLaserUpdatePosAndMuzzlePos(u, w);
		WeaponUpdateBase(u, w);
		// (UpdateSweep of a weapon that does not sweep changes nothing: it
		// is never sweep firing)
		if (w.sweepFire) BeamLaserUpdateSweep(u, w);
		return;
	}
	WeaponUpdateBase(u, w);
}

// CWeapon::Update
void Sim::WeaponUpdateBase(Unit& u, Weapon& w) {
	// 5c788bbeb (2026.11.06): nothing to aim at, fire or stockpile
	if (EngineAtLeast(kEngine2026_11_06) && !w.HaveTarget() && u.ws.curTarget.type == WeaponTarget::None && w.salvoLeft == 0
	    && !defs_.combat.weaponDefs[size_t(w.def)].stockpile) return;

	// Fast auto targeting needs to trigger an immediate retarget once the target is dead.
	const Unit* curTargetUnit = (w.currentTarget.type == WeaponTarget::Unit) ? GetUnit(w.currentTarget.unitId) : nullptr;
	const bool fastAutoRetargetRequired = w.fastAutoRetargeting && w.HaveTarget() && curTargetUnit != nullptr && curTargetUnit->isDead;
	if (fastAutoRetargetRequired) {
		// switch to unit's target if it has one - see next bit below
		const bool ownerTargetIsValid = (u.ws.curTarget.type == WeaponTarget::Unit && curTargetUnit != nullptr && !curTargetUnit->isDead)
		                                || (u.ws.curTarget.type != WeaponTarget::Unit && u.ws.curTarget.type != WeaponTarget::None);
		if (ownerTargetIsValid)
			WeaponDropCurrentTarget(w);
		else
			WeaponAutoTarget(u, w);
	}

	// SlowUpdate() only generates targets when we are in range
	// esp. for bombs this is often too late (SlowUpdate gets only called twice per second)
	// so check unit's target this check every frame (unit target has highest priority even in SlowUpdate!)
	if (!w.HaveTarget() && u.ws.curTarget.type != WeaponTarget::None) WeaponAttack(u, w, u.ws.curTarget);

	// ff8e2a171 (2026.11.06): a solo interceptor beaten to its target tries another at once
	if (EngineAtLeast(kEngine2026_11_06) && w.salvoLeft == 0 && WeaponHaveDeniedInterceptTarget(w)) WeaponUpdateInterceptTarget(u, w);

	w.currentTargetPos = WeaponGetLeadTargetPos(u, w, w.currentTarget);

	if (!WeaponUpdateStockpile(u, w)) return;

	WeaponUpdateAim(u, w);
	WeaponUpdateFire(u, w);
	WeaponUpdateSalvo(u, w);
}

void Sim::WeaponUpdateAim(Unit& u, Weapon& w) {
	if (!w.HaveTarget()) return;

	WeaponUpdateWantedDir(u, w);
	WeaponCallAimingScript(u, w, !defs_.combat.weaponDefs[size_t(w.def)].allowNonBlockingAim);
}

bool Sim::WeaponCheckAimingAngle(const Unit& u, const Weapon& w) const {
	// check fire angle constraints
	// TODO: write a per-weapontype CheckAim()?
	const Vec3 worldTargetDir = (w.currentTargetPos - u.pos).Normalized();
	const Vec3 worldMainDir = ObjectSpaceVec(u, w.mainDir);

	// weapon finished a previously started AimWeapon thread and wants to
	// fire, but target is no longer within constraints --> wait for re-aim
	return WeaponCheckTargetAngleConstraint(u, w, worldTargetDir, worldMainDir);
}

bool Sim::WeaponCanCallAimingScript(const Weapon& w, bool validAngle) const {
	(void)validAngle;
	constexpr float maxAimOffset = 0.93969262078590838405410927732473f; // math::cos(20.0f * math::DEG_TO_RAD);

	bool ret = (frame_ >= (w.lastAimedFrame + w.reaimTime));

	ret |= (w.wantedDir.Dot(w.lastRequestedDir) <= defs_.combat.weaponDefs[size_t(w.def)].maxFireAngle);
	ret |= (w.wantedDir.Dot(w.lastRequestedDir) <= maxAimOffset);

	// NOTE: angleGood checks unit/maindir, not the weapon's current dir
	// ret |= (!validAngle);
	return ret;
}

bool Sim::WeaponCallAimingScript(Unit& u, Weapon& w, bool waitForAim) {
	// periodically re-aim the weapon (by calling the script's AimWeapon
	// every N=15 frames regardless of current angleGood state; interval
	// can be artificially shrunk by larger maxFireAngle [firetolerance]
	// *or* via Spring.SetUnitWeaponState)
	// if it does not (eg. because AimWeapon always spawns a thread to
	// aim the weapon and defers setting angleGood to it) then this can
	// lead to irregular/stuttering firing behavior, even in scenarios
	// when the weapon does not have to re-aim
	w.angleGood = w.angleGood && WeaponCheckAimingAngle(u, w);
	if (!WeaponCanCallAimingScript(w, w.angleGood)) return false;

	// if false, block further firing until AimWeapon has finished
	w.angleGood = w.angleGood && !waitForAim;

	w.lastRequestedDir = w.wantedDir;
	w.lastAimedFrame = frame_;

	// transform wantedDir into unit's local coordinate frame so that
	// heading and pitch are relative to the unit's current orientation,
	// correctly handling units on sloped terrain
	const float localX = w.wantedDir.Dot(u.rightdir);
	const float localY = w.wantedDir.Dot(u.updir);
	const float localZ = w.wantedDir.Dot(u.frontdir);

	const float heading = HeadingFromVectorF(localX, localZ);
	const float pitch = LibmAsin(std::clamp(localY, -1.0f, 1.0f));

	// for COB, this sets <angleGood> to AimWeapon's return value when finished
	// for LUS, there exists a callout to set the <angleGood> member directly
	if (CUnitScript* script = scripts_.GetScript(u.id)) {
		script->AimWeapon(w.weaponNum, ClampRadiansPi(-heading), pitch);
	} else if (!scripts_.HasLibrary()) {
		// NOT RECOIL: a sim without unit scripts has nothing to turn a
		// barrel with; the aim is good at once (Recoil's null script would
		// never answer and the unit would never fire)
		w.angleGood = true;
	}
	return true;
}

bool Sim::WeaponCanFire(const Unit& u, const Weapon& w, bool ignoreAngleGood, bool ignoreTargetType, bool ignoreRequestedDir) const {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	// CBombDropper::CanFire: the angle and the requested direction do not matter
	if (w.IsBombDropper()) ignoreAngleGood = ignoreRequestedDir = true;

	if (!ignoreAngleGood && !w.angleGood) return false;

	if ((w.salvoLeft > 0) || (w.nextSalvo > frame_)) return false;

	if (!ignoreTargetType && !w.HaveTarget()) return false;

	if (w.reloadStatus > frame_) return false;

	if (weaponDef.stockpile && w.numStockpiled == 0) return false;

	// muzzle is underwater but we cannot fire underwater
	if (!weaponDef.fireSubmersed && w.aimFromPos.y <= 0.0f) return false;

	// sanity check to force new aim
	if (weaponDef.maxFireAngle > -1.0f) {
		if (!ignoreRequestedDir && w.wantedDir.Dot(w.lastRequestedDir) <= weaponDef.maxFireAngle) return false;
	}

	// if in FPS mode, player must be pressing at least one button to fire
	if (u.dc.active && !u.dc.Has(DirectControl::MOUSE1) && !u.dc.Has(DirectControl::MOUSE2)) return false;
	// Command's own: the one weapon the player picked (none picked: every one)
	if (u.dc.active && u.dc.weaponMask != 0 && (w.weaponNum < 0 || w.weaponNum > 7 || (u.dc.weaponMask & (1 << w.weaponNum)) == 0)) return false;

	return true;
}

void Sim::WeaponUpdateFire(Unit& u, Weapon& w) {
	if (!WeaponCanFire(u, w, false, false, false)) return;

	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	if (w.fastQueryPointUpdate) {
		WeaponUpdateWeaponPieces(u, w, false);
		WeaponUpdateWeaponVectors(u, w);
	}

	if (!WeaponTryTarget(u, w, w.currentTargetPos, w.currentTarget, true)) return;

	const SResourcePack cost(weaponDef.metalCost, weaponDef.energyCost);

	// pre-check if we got enough resources (so CobBlockShot gets only called when really possible to shoot)
	if (!weaponDef.stockpile && !HaveResources(u, cost)) return;

	// CobBlockShot
	if (w.hasBlockShot) {
		if (CUnitScript* script = scripts_.GetScript(u.id)) {
			if (script->BlockShot(w.weaponNum, (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1, w.currentTarget.isUserTarget)) return;
		}
	}

	if (!weaponDef.stockpile) {
		// use resource for shoot
		if (!UseResources(u, cost)) {
			// not enough resource, update pull (needs factor cause called each ::Update() and not at reloadtime!)
			const int minPeriod = std::max(1, ToInt(float(w.reloadTime) / u.ws.reloadSpeed));
			const float averageFactor = 1.0f / float(minPeriod);
			TeamRef(u.team).resPull += cost * averageFactor;
			return;
		}
		TeamRef(u.team).resPull += cost;
	} else {
		const int oldCount = w.numStockpiled;
		w.numStockpiled--;
		StockpileChanged(u, w, oldCount);
	}

	w.reloadStatus = frame_ + ToInt(float(w.reloadTime) / u.ws.reloadSpeed);

	w.salvoLeft = w.salvoSize;
	w.nextSalvo = frame_ + w.salvoWindup;
	w.salvoError = rng_.NextVector() * (u.moving ? weaponDef.movingAccuracy : w.accuracyError);

	u.ws.lastMuzzleFlameSize = w.muzzleFlareSize;
	u.ws.lastMuzzleFlameDir = w.wantedDir;
	if (CUnitScript* script = scripts_.GetScript(u.id)) script->FireWeapon(w.weaponNum);
}

void Sim::WeaponUpdateSalvo(Unit& u, Weapon& w) {
	if (!w.salvoLeft || w.nextSalvo > frame_) return;

	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	CUnitScript* script = scripts_.GetScript(u.id);

	w.salvoLeft--;
	w.nextSalvo = frame_ + w.salvoDelay;

	if (w.burstControlWhenOutOfArc) {
		const bool haveTarget = w.HaveTarget();
		bool targetInArc = haveTarget;
		if (targetInArc && weaponDef.maxFireAngle > -1.0f) {
			const Vec3 currentTargetDir = (w.currentTargetPos - w.aimFromPos).Normalized2D();
			const Vec3 simpleWeaponDir = w.weaponDir.Normalized2D();

			if ((simpleWeaponDir.x * currentTargetDir.x + simpleWeaponDir.z * currentTargetDir.z) < weaponDef.maxFireAngle) targetInArc = false;
		}

		if (!targetInArc || !WeaponCheckAimingAngle(u, w)) {
			if (w.burstControlWhenOutOfArc == BURST_CONTROL_OUT_OF_ARC_HOLD) {
				// Hold fire, but continue to aim towards the target.
				WeaponUpdateWeaponPieces(u, w, false); // calls script->QueryWeapon()
				WeaponUpdateWeaponVectors(u, w);

				// Special case needed here if the last shot of the salvo has been cancelled.
				if (w.salvoLeft == 0) {
					if (script != nullptr) script->EndBurst(w.weaponNum);

					const bool searchForNewTarget = (w.currentTarget == u.ws.curTarget);
					CommandAIWeaponFired(u, w, searchForNewTarget, false);
				}
				return;
			} else {
				// Fire indiscriminately wherever the the weapon is pointing.
				// currentTargetPos gets restored every frame in Update(), so we can change it here without breaking aiming
				// when the target is back in arc. If we don't have a target, then the currentTargetPos will be pointing at
				// the last target point and so can be left.
				if (haveTarget) w.currentTargetPos = w.aimFromPos + (w.weaponDir * w.range);
			}
		}
	}

	// Decloak
	if (SensorDefOf(*u.def).decloakOnFire) {
		ScriptDecloak(u, w.HaveUnitTarget() ? w.currentTarget.unitId : -1, w.weaponNum);
		// (a gadget that hears of it may change the unit's script)
		script = scripts_.GetScript(u.id);
	}

	for (int i = 0; i < w.projectilesPerShot; ++i) {
		if (script != nullptr) script->Shot(w.weaponNum);
		// Update Muzzle Piece/Pos
		WeaponUpdateWeaponPieces(u, w, false); // calls script->QueryWeapon()
		WeaponUpdateWeaponVectors(u, w);

		WeaponFire(u, w, false);
	}

	// Rock the unit in the direction of fire
	script = scripts_.GetScript(u.id);
	if (script != nullptr && script->HasRockUnit()) {
		// CCobInstance::WorldRockUnit: into the unit's space, times 500
		// (CLuaUnitScript::WorldRockUnit does not scale)
		const Vec3 rockDir = ObjectSpaceVec(u, (-w.wantedDir).Normalized2D());
		script->RockUnit(script->IsLua() ? rockDir : rockDir * 500.0f);
	}

	const bool searchForNewTarget = (w.salvoLeft == 0) && (w.currentTarget == u.ws.curTarget);
	CommandAIWeaponFired(u, w, searchForNewTarget);

	if (w.salvoLeft == 0) {
		if ((script = scripts_.GetScript(u.id)) != nullptr) script->EndBurst(w.weaponNum);
	}
}

// ---- targets ------------------------------------------------------------------

bool Sim::WeaponAttack(Unit& u, Weapon& w, const WeaponTarget& newTarget) {
	if (newTarget == w.currentTarget) return true;

	WeaponUpdateWeaponVectors(u, w);

	switch (newTarget.type) {
		case WeaponTarget::None: {
			WeaponSetAttackTarget(u, w, newTarget);
			return true;
		} break;
		case WeaponTarget::Unit:
		case WeaponTarget::Pos:
		case WeaponTarget::Intercept: {
			if (!WeaponTryTarget(u, w, newTarget)) return false;

			WeaponSetAttackTarget(u, w, newTarget);
			w.avoidTarget = false;
			return true;
		} break;
	}
	return false;
}

// does no validity checks!
void Sim::WeaponSetAttackTarget(Unit& u, Weapon& w, const WeaponTarget& newTarget) {
	if (newTarget == w.currentTarget) return;

	WeaponDropCurrentTarget(w);
	w.currentTarget = newTarget;

	w.currentTargetPos = WeaponGetLeadTargetPos(u, w, newTarget);
	WeaponUpdateWantedDir(u, w);
}

void Sim::WeaponDropCurrentTarget(Weapon& w) {
	w.currentTarget = WeaponTarget();
}

bool Sim::WeaponAllowAutoTarget(Unit& u, Weapon& w) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	if (combatCallins_.allowWeaponTargetCheck) {
		const int checkAllowed = combatCallins_.allowWeaponTargetCheck(u.id, w.weaponNum, EngineWeaponDefId(w.def));
		if (checkAllowed >= 0) return checkAllowed != 0;
	}

	//FIXME these need to be merged
	if (weaponDef.noAutoTarget || w.noAutoTarget) return false;
	if (u.fireState < FIRESTATE_FIREATWILL) return false;
	if (w.slavedTo >= 0) return false;
	if (weaponDef.interceptor) return false;

	// if CAI has an auto-generated attack order, do not interfere
	if (!CommandAICanWeaponAutoTarget(u, w)) return false;

	if (!w.HaveTarget()) return true;
	if (w.avoidTarget) return true;

	if (w.HaveUnitTarget()) {
		if (!WeaponTryTarget(u, w, WeaponTarget::OfUnit(w.currentTarget.unitId, w.currentTarget.isUserTarget))) {
			// if we have a user-target (ie. a user attack order)
			// then only allow generating opportunity targets iff
			// it is not possible to hit the user's chosen unit
			// TODO: this makes it easy to add toggle-able locking
			//
			// this will switch <targetUnit>, but the CAI will keep
			// calling AttackUnit while the original order target is
			// alive to put it back when possible
			//
			// note that the CAI itself only auto-picks a target
			// when a unit has no commands left in its queue, so
			// it can not interfere
			return true;
		}
		if (!w.currentTarget.isUserTarget) {
			const Unit* t = GetUnit(w.currentTarget.unitId);
			const uint32_t category = (t != nullptr && t->cs.def != nullptr) ? t->cs.def->category : 0u;
			if (category & w.badTargetCategory) return true;
		}
	}

	if (w.currentTarget.isUserTarget) return false;

	return (frame_ > (w.lastTargetRetry + 65));
}

bool Sim::WeaponAutoTarget(Unit& u, Weapon& w) {
	if (!WeaponAllowAutoTarget(u, w)) return false;

	// search for other in-range targets
	w.lastTargetRetry = frame_;

	const int avoidUnit = (w.avoidTarget && w.HaveUnitTarget()) ? w.currentTarget.unitId : -1;

	int goodTargetUnit = -1;
	int badTargetUnit = -1;

	static thread_local std::vector<std::pair<float, int>> targetPairs;   // CGameHelper::targetPairs

	// NOTE:
	//   GenerateWeaponTargets sorts by INCREASING order of priority, so lower equals better
	//   <targetPairs> is normally sorted such that all bad TargetCategory units live at the
	//   end, but Lua can mess with the ordering arbitrarily
	for (size_t i = 0, n = GenerateWeaponTargets(u, w, avoidUnit, targetPairs); i < n; i++) {
		const int unitId = targetPairs[i].second;
		const Unit* unit = GetUnit(unitId);
		if (unit == nullptr) continue;

		// save the "best" bad target in case we have no other
		// good targets (of higher priority) left in <targets>
		const uint32_t category = (unit->cs.def != nullptr) ? unit->cs.def->category : 0u;
		const bool isBadTarget = (category & w.badTargetCategory) != 0;

		if (isBadTarget && (badTargetUnit >= 0)) continue;

		// set isAutoTarget s.t. TestRange result is ignored
		// (which enables pre-aiming at targets out of range)
		if (!WeaponTryTarget(u, w, WeaponTarget::OfUnit(unitId, false, w.autoTargetRangeBoost > 0.0f))) continue;

		if (unit->cs.neutral && (u.fireState < FIRESTATE_FIREATNEUTRAL)) continue;

		if (isBadTarget) {
			badTargetUnit = unitId;
			continue;
		}

		goodTargetUnit = unitId;
		break;
	}

	if (goodTargetUnit < 0) goodTargetUnit = badTargetUnit;

	if (goodTargetUnit >= 0) {
		// pick our new target
		WeaponSetAttackTarget(u, w, WeaponTarget::OfUnit(goodTargetUnit));
		return true;
	}

	return false;
}

// CWeapon::SlowUpdate (and CCannon::SlowUpdate)
void Sim::WeaponSlowUpdate(Unit& u, Weapon& w) {
	WeaponSlowUpdateDraws(u, w);
	if (w.def >= 0) WeaponSlowUpdateTarget(u, w);
}

void Sim::WeaponSlowUpdateDraws(Unit& u, Weapon& w) {
	if (w.type == WeaponType::Cannon) {
		const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
		if (weaponDef.highTrajectory == 2 && u.ws.useHighTrajectory != w.highTrajectory) w.highTrajectory = u.ws.useHighTrajectory;
	}

	const float ownerExpAccWeight = (w.def >= 0) ? defs_.combat.weaponDefs[size_t(w.def)].ownerExpAccWeight : 0.0f;
	// CUnit::ExperienceScale
	const float experienceErrorScale = std::max(0.0f, 1.0f - (u.limExperience * ownerExpAccWeight));

	w.errorVectorAdd = (rng_.NextVector() - w.errorVector) * (1.0f / float(UNIT_SLOWUPDATE_RATE));
	w.predictSpeedMod = 1.0f + (rng_.NextFloat() - 0.5f) * 2.0f * experienceErrorScale;

	// (a weapon without a definition, in a sim without combat definitions,
	// only draws)
	if (w.def < 0) return;

	WeaponUpdateWeaponPieces(u, w);
}

void Sim::WeaponSlowUpdateTarget(Unit& u, Weapon& w) {
	WeaponUpdateWeaponVectors(u, w);

	// HoldFire: if Weapon Target isn't valid
	WeaponHoldIfTargetInvalid(u, w);

	// SlavedWeapon: Update Weapon Target
	if (w.slavedTo >= 0 && size_t(w.slavedTo) < u.weapons.size()) {
		// clone targets from the weapon we are slaved to
		WeaponSetAttackTarget(u, w, u.weapons[size_t(w.slavedTo)].currentTarget);
	} else
	if (defs_.combat.weaponDefs[size_t(w.def)].interceptor) {
		// keep track of the closest projectile heading our way (if any)
		WeaponUpdateInterceptTarget(u, w);
	} else
	if (u.ws.curTarget.type != WeaponTarget::None) {
		// If unit got an attack target, clone the job (independent of AutoTarget!)
		// Also do this unconditionally (owner's target always has priority over weapon one!)
		WeaponAttack(u, w, u.ws.curTarget);
	} else
	if (!w.HaveTarget() && u.cs.lastAttackerId >= 0 && GetUnit(u.cs.lastAttackerId) != nullptr && u.fireState == FIRESTATE_RETURNFIRE) {
		//Try to return fire
		WeaponAttack(u, w, WeaponTarget::OfUnit(u.cs.lastAttackerId));
	}
	// AutoTarget: Find new/better Target
	WeaponAutoTarget(u, w);
}

void Sim::WeaponHoldIfTargetInvalid(Unit& u, Weapon& w) {
	if (!w.HaveTarget()) return;

	if (!WeaponTryTarget(u, w, w.currentTarget)) {
		// (UPSTREAM-SYNC 3714de0a1, 2026.09.03) BombDroppers must retain ground targets until
		// their active salvo ends, so that the CAI sees the salvo end on its attack order
		if (EngineAtLeast(kEngine2026_09_03) && w.noAutoTarget && w.HavePosTarget() && w.salvoLeft > 0) return;
		WeaponDropCurrentTarget(w);
		return;
	}
}

// CObject::DependentDied for every weapon and unit that held the deleted
// unit as a target (CWeapon::DependentDied, CUnit::DependentDied)
void Sim::WeaponDependentDied(int unitId, const std::vector<int>& ids) {
	for (const int id : ids) {
		Unit& u = units_[size_t(id)];
		if (u.id != id) continue;
		for (Weapon& w : u.weapons) {
			if (w.currentTarget.type == WeaponTarget::Unit && w.currentTarget.unitId == unitId) WeaponDropCurrentTarget(w);
		}
		if (u.ws.curTarget.type == WeaponTarget::Unit && u.ws.curTarget.unitId == unitId) UnitDropCurrentAttackTargetInternal(u);
		if (u.cs.lastAttackerId == unitId) u.cs.lastAttackerId = -1;
		// CCommandAI::DependentDied
		if (u.cai.orderTarget == unitId) {
			u.cai.targetDied = true;
			u.cai.orderTarget = -1;
		}
	}
	for (Projectile& p : projectiles_) {
		// CWeaponProjectile::DependentDied
		if (p.targetUnitId == unitId) p.targetUnitId = -1;
	}
}

bool Sim::WeaponTryTarget(Unit& u, const Weapon& w, const Vec3& tgtPos, const WeaponTarget& trg, bool preFire) {
	if (!WeaponTestTarget(u, w, tgtPos, trg)) return false;

	// auto-targeted units are allowed to be out of range
	// (UpdateFire will still block firing at such units)
	if (!trg.isAutoTarget && !WeaponTestRange(u, w, tgtPos, trg)) return false;

	// no LOF if aim-position is below ground (not in HFLOF, is overridden)
	if (preFire && (w.weaponMuzzlePos.y < map_.HeightReal(w.weaponMuzzlePos.x, w.weaponMuzzlePos.z))) return false;

	// TODO: add a forcedUserTarget (forced-fire mode enabled with CTRL e.g.) and skip the tests below
	return WeaponHaveFreeLineOfFire(u, w, WeaponGetAimFromPos(w, preFire), tgtPos, trg);
}

bool Sim::WeaponTryTarget(Unit& u, const Weapon& w, const WeaponTarget& trg) {
	return WeaponTryTarget(u, w, WeaponGetLeadTargetPos(u, w, trg), trg, false);
}

bool Sim::WeaponTryTargetRotateUnit(Unit& u, Weapon& w, const Unit& unit, bool userTarget, bool manualFire) {
	const Vec3 tempTargetPos = WeaponGetUnitLeadTargetPos(u, w, unit);
	WeaponTarget trg = WeaponTarget::OfUnit(unit.id, userTarget);
	trg.isManualFire = manualFire;

	const int16_t weaponHeading = HeadingFromVector(w.mainDir.x, w.mainDir.z);
	const Vec3 aimToTgt(tempTargetPos.x - w.aimFromPos.x, 0.0f, tempTargetPos.z - w.aimFromPos.z);

	// if the aimToTgt is (close to) degenerate then enemyHeading value makes no sense,
	// use the owner's heading instead
	if (aimToTgt.SqLength2D() < 1.0f) {
		return WeaponTryTargetHeading(u, w, int16_t(u.heading - weaponHeading), trg);
	}

	const int16_t enemyHeading = HeadingFromVector(aimToTgt.x, aimToTgt.z);
	return WeaponTryTargetHeading(u, w, int16_t(enemyHeading - weaponHeading), trg);
}

bool Sim::WeaponTryTargetRotatePos(Unit& u, Weapon& w, Vec3 pos, bool userTarget, bool manualFire) {
	WeaponAdjustTargetPosToWater(u, w, pos, true);
	const int16_t weaponHeading = HeadingFromVector(w.mainDir.x, w.mainDir.z);
	const int16_t enemyHeading = HeadingFromVector(pos.x - w.aimFromPos.x, pos.z - w.aimFromPos.z);
	WeaponTarget trg = WeaponTarget::OfPos(pos, userTarget);
	trg.isManualFire = manualFire;

	return WeaponTryTargetHeading(u, w, int16_t(enemyHeading - weaponHeading), trg);
}

bool Sim::WeaponTryTargetHeading(Unit& u, Weapon& w, int16_t heading, const WeaponTarget& trg) {
	const Vec3 tempfrontdir(u.frontdir);
	const Vec3 temprightdir(u.rightdir);
	const int16_t tempHeading = u.heading;

	u.heading = heading;
	u.frontdir = VectorFromHeading(u.heading);
	u.rightdir = u.frontdir.Cross(u.updir);
	SYNC_SHORT(u.heading, u.id);
	SYNC_F3(u.frontdir, u.id);
	SYNC_F3(u.rightdir, u.id);
	// SaveWeaponVectors
	const Vec3 relAimFromPos = w.relAimFromPos, relWeaponMuzzlePos = w.relWeaponMuzzlePos, aimFromPos = w.aimFromPos,
	           weaponMuzzlePos = w.weaponMuzzlePos, weaponDir = w.weaponDir;
	WeaponUpdateWeaponVectors(u, w);

	const bool val = WeaponTryTarget(u, w, trg);

	u.frontdir = tempfrontdir;
	u.rightdir = temprightdir;
	u.heading = tempHeading;
	SYNC_F3(u.frontdir, u.id);
	SYNC_F3(u.rightdir, u.id);
	SYNC_SHORT(u.heading, u.id);
	// LoadWeaponVectors
	w.relAimFromPos = relAimFromPos; w.relWeaponMuzzlePos = relWeaponMuzzlePos; w.aimFromPos = aimFromPos;
	w.weaponMuzzlePos = weaponMuzzlePos; w.weaponDir = weaponDir;
	w.vectorSource.model = 0;

	return val;
}

// ---- firing -------------------------------------------------------------------

void Sim::WeaponFire(Unit& u, Weapon& w, bool scriptCall) {
	u.ws.lastFireWeapon = frame_;

	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	// WeaponDef::IsHitScanWeapon
	const bool hitScan = (w.type == WeaponType::BeamLaser || w.type == WeaponType::LightningCannon);
	(void)weaponDef;

	// target-leading can nudge currentTargetPos into an adjacent quadfield cell
	// such that tracing a ray to it does not touch the cell in which our target
	// unit actually resides
	// to prevent this, temporarily add unit to cell at currentTargetPos as well
	const bool qfAddUnit = (w.HaveUnitTarget() && hitScan);
	bool qfHasUnit = false;
	const int targetId = w.currentTarget.unitId;
	const Vec3 targetPos = w.currentTargetPos;

	if (qfAddUnit) {
		if (Unit* t = Find(targetId)) qfHasUnit = QuadInsertUnitIf(*t, targetPos);
	}

	WeaponFireImpl(u, w, scriptCall);

	if (qfHasUnit) {
		if (Unit* t = Find(targetId)) QuadRemoveUnitIf(*t, targetPos);
	}

	// (the fire sound: the client's, from the event)
}

// FireImpl of each weapon class
void Sim::WeaponFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	switch (w.type) {
		case WeaponType::BeamLaser: {
			// CBeamLaser::FireImpl: sweepfire must exclude regular fire (!)
			if (w.sweepFiring) break;
			const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
			if (weaponDef.largeBeamLaser) {
				// the large beam's projectile is another class (CLargeBeamLaserProjectile)
				// with the same synced part
			}
			BeamLaserFireInternal(u, w, BeamLaserGetFireDir(u, w, scriptCall));
		} break;
		case WeaponType::Cannon: CannonFireImpl(u, w, scriptCall); break;
		case WeaponType::AircraftBomb: BombFireImpl(u, w); break;
		case WeaponType::MissileLauncher: MissileFireImpl(u, w, scriptCall); break;
		case WeaponType::LaserCannon: LaserCannonFireImpl(u, w, scriptCall); break;
		case WeaponType::DGun: DGunFireImpl(u, w, scriptCall); break;
		case WeaponType::StarburstLauncher: StarburstFireImpl(u, w, scriptCall); break;
		case WeaponType::LightningCannon: LightningFireImpl(u, w, scriptCall); break;
		case WeaponType::Flame: FlameFireImpl(u, w, scriptCall); break;
		case WeaponType::TorpedoLauncher: {
			if (w.dropTorpedoes) BombFireImpl(u, w); else TorpedoFireImpl(u, w, scriptCall);
		} break;
		case WeaponType::Melee: {
			// CMeleeWeapon::FireImpl: the target is damaged directly
			if (w.currentTarget.type != WeaponTarget::Unit) break;
			Unit* target = Find(w.currentTarget.unitId);
			if (target == nullptr) break;
			const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
			const DamageArray damages = DamageArray::FromWeaponDef(weaponDef, int(defs_.combat.armorTypes.size()));
			PushWeaponFiredEvent(u, w, w.wantedDir, w.currentTargetPos);
			// the heavier the unit, the more impulse it does
			DoDamage(*target, damages, w.wantedDir * u.mass * damages.impulseFactor, &u, weaponDef.id, -1);
		} break;
		case WeaponType::EmgCannon: EmgCannonFireImpl(u, w, scriptCall); break;
		case WeaponType::Rifle: RifleFireImpl(u, w, scriptCall); break;
		// CPlasmaRepulser / CNoWeapon::FireImpl: nothing (only Lua's UnitWeaponFire gets here)
		case WeaponType::Shield: case WeaponType::NoWeapon: break;
		default: {
			// NOT RECOIL: this weapon class is not ported. Everything up to
			// here ran as in Recoil; the shot itself (its draws, its
			// projectile, its damage) does not happen.
			w.unportedSalvos++;
		} break;
	}
}

void Sim::PushWeaponFiredEvent(const Unit& u, const Weapon& w, const Vec3& dir, const Vec3& target) {
	CombatEvent ev;
	ev.type = CombatEvent::WeaponFired;
	ev.frame = frame_;
	ev.a = u.id;
	ev.b = w.weaponNum;
	ev.c = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	ev.weaponDef = EngineWeaponDefId(w.def);
	ev.pos = w.weaponMuzzlePos;
	ev.dir = dir;
	ev.target = target;
	combatEvents_.push_back(ev);
}

// DynDamageArray::GetDynamicDamages
DamageArray Sim::WeaponDynamicDamages(const Weapon& w, const Vec3& startPos, const Vec3& curPos) const {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const int numTypes = int(defs_.combat.armorTypes.size());
	DamageArray dynDamages = DamageArray::FromWeaponDef(weaponDef, numTypes);

	if (weaponDef.dynDamageExp <= 0.0f) return dynDamages;

	const float travDist = std::min(weaponDef.dynDamageRange, curPos.Distance2D(startPos));
	const float damageMod = 1.0f - LibmPow(1.0f / weaponDef.dynDamageRange * travDist, weaponDef.dynDamageExp);
	const float ddmod = weaponDef.dynDamageMin / weaponDef.Damage(0); // get damage mod from first damage type

	if (weaponDef.dynDamageInverted) {
		for (int i = 0; i < numTypes; ++i) {
			float d = weaponDef.Damage(i) - damageMod * weaponDef.Damage(i);

			if (weaponDef.dynDamageMin > 0.0f) d = std::max(weaponDef.Damage(i) * ddmod, d);

			dynDamages.damages[size_t(i)] = d;
		}
	} else {
		for (int i = 0; i < numTypes; ++i) {
			float d = damageMod * weaponDef.Damage(i);

			if (weaponDef.dynDamageMin > 0.0f) d = std::max(weaponDef.Damage(i) * ddmod, d);

			dynDamages.damages[size_t(i)] = d;
		}
	}
	return dynDamages;
}

// ---- where to aim -------------------------------------------------------------

// NOTE:
//   GUIHandler places (some) user ground-attack orders on the
//   water surface, others on the ocean floor and in both cases
//   without examining weapon abilities (its logic is "obtuse")
//
//   this inconsistency would be hard(er) to fix on the UI side
//   so we must adjust all such target positions in synced code
//
//   see also CommandAI::AdjustGroundAttackCommand
void Sim::WeaponAdjustTargetPosToWater(const Unit& u, const Weapon& w, Vec3& tgtPos, bool attackGround) const {
	if (!attackGround) return;

	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	tgtPos.y = std::max(tgtPos.y, map_.HeightReal(tgtPos.x, tgtPos.z));
	tgtPos.y = std::max(tgtPos.y, tgtPos.y * float(weaponDef.waterWeapon));

	// prevent range hax in FPS mode (a cannon's shot at a point in the air goes further)
	if (u.dc.active && w.type == WeaponType::Cannon) tgtPos.y = std::max(0.0f, map_.HeightReal(tgtPos.x, tgtPos.z));
}

float Sim::WeaponExperienceErrorScale(const Unit& u, const Weapon& w) const {
	// accuracy (error) is increased (decreased) with experience
	// scale is 1.0f - (limExperience * expAccWeight), such that
	// for weight=0 scale is 1 and for weight=1 scale is 1 - exp
	// (lower is better)
	return std::max(0.0f, 1.0f - (u.limExperience * defs_.combat.weaponDefs[size_t(w.def)].ownerExpAccWeight));
}

float Sim::WeaponMoveErrorExperience(const Unit& u, const Weapon& w) const {
	return (WeaponExperienceErrorScale(u, w) * defs_.combat.weaponDefs[size_t(w.def)].targetMoveError);
}

Vec3 Sim::WeaponGetUnitPositionWithError(const Unit& u, const Weapon& w, const Unit& unit) const {
	Vec3 errorPos = UnitErrorPos(unit, u.allyTeam, true);
	if (w.doTargetGroundPos) errorPos = errorPos - (UnitAimPos(unit) - unit.pos);
	const float errorScale = (WeaponMoveErrorExperience(u, w) * float(GAME_SPEED) * unit.speedLen);
	return errorPos + w.errorVector * errorScale;
}

Vec3 Sim::WeaponGetUnitLeadTargetPos(const Unit& u, const Weapon& w, const Unit& unit) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const Vec3 tmpTargetPos = WeaponGetUnitPositionWithError(u, w, unit) + WeaponGetLeadVec(u, w, unit);
	const Vec3 tmpTargetDir = (tmpTargetPos - w.aimFromPos).Normalized();

	Vec3 aimPos = WeaponGetTargetBorderPos(w, &unit, tmpTargetPos, tmpTargetDir);

	// never target below terrain
	// never target below water if not a water-weapon
	aimPos.y = std::max(aimPos.y, GetApproximateHeight(aimPos.x, aimPos.z) + 2.0f);
	aimPos.y = std::max(aimPos.y, aimPos.y * float(weaponDef.waterWeapon));

	return aimPos;
}

float Sim::WeaponGetSafeInterceptTime(const Weapon& w, const Unit& unit, float predictMult) const {
	constexpr float CMP_EPS = 1e-4f;   // float3::cmp_eps()
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const Vec3 unitSpeed = unit.speed * predictMult;
	const Vec3 dist = unit.pos - w.weaponMuzzlePos;
	const float aa = unitSpeed.Dot(unitSpeed) - (weaponDef.projectileSpeed) * (weaponDef.projectileSpeed);
	const float bb = 2 * (dist.Dot(unitSpeed));
	const float cc = dist.Dot(dist);
	const float temp1 = 4 * aa * cc;
	const float temp2 = (bb * bb);
	float predictTime = 0.0f;
	// goal here is to return the smallest positive solution to a quadratic formula
	// while also being numerically stable
	// We also know cc (distance to target) is strictly positive.

	// case 1, aa <0, target speed is less than projectile speed
	// guaranteed existence of a positive solution
	// case 1a, aa is a large value, standard quadratic formula works fine
	if (aa < -1) {
		// standard quadratic formula
		predictTime = (-bb - Sqrt(temp2 - temp1)) / (2 * aa);
	}
	// case 1b, aa is a small value, "inverted" standard quadratic formula works better, and extra check needed
	else if (aa <= 0) {
		// check catastrophic case of aa=0 and bb>=0
		if ((Fabs(aa) < CMP_EPS) && (bb > (-CMP_EPS))) {
			return -1.0f;
		}
		// use Citardauq Formula if aa is small
		predictTime = (2 * cc) / (-bb + Sqrt(temp2 - temp1));
	}
	// case 2, aa >0, target speed is greater than projectile speed
	// no postive solution may exist
	else if (aa > 0) {
		// case 2a, check for imaginary solutions
		if (temp1 >= temp2) {
			// this triggers if the target cannot be intercepted
			return -1.0f;
		}

		// case 2b, check if fast target is moving away from us
		if (bb >= 0) {
			return -1.0f;
		}
		// case 2c, aa is a large value, standard quadratic formula works fine
		if (aa > 1) {
			// standard quadratic formula
			predictTime = (-bb - Sqrt(temp2 - temp1)) / (2 * aa);
		}
		// case 2d, aa is a small value, "inverted" standard quadratic formula works better, and extra check needed
		else {
			if ((Fabs(aa) < CMP_EPS) && (bb > (-CMP_EPS))) {
				return -1.0f;
			}
			// use Citardauq Formula if aa is small
			predictTime = (2 * cc) / (-bb + Sqrt(temp2 - temp1));
		}
	}

	return predictTime;
}

float Sim::WeaponGetAccuratePredictedImpactTime(const Unit& u, const Weapon& w, const Unit& unit) const {
	constexpr float CMP_EPS = 1e-4f;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	float predictTime = w.IsBombDropper() ? BombPredictedImpactTime(u, w, unit.pos) : WeaponGetPredictedImpactTime(w, unit.pos);
	const float predictMult = Mix(w.predictSpeedMod, 1.0f, weaponDef.predictBoost);
	// mapInfo->map.gravity: -mapGravity / (GAME_SPEED * GAME_SPEED)
	const float mapGravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);
	const float gravity = Mix(mapGravity, -weaponDef.myGravity, float(weaponDef.myGravity != 0.0f));

	if (gravity < 0) {
		// precise target leading (see Weapon.cpp for the derivation)
		// Choose the negative or positive solution of the underlying quadratic based on if the unit desires to fire highTrajectory or low trajectory.
		float highTrajectorySwitch = -1.0f;
		if (weaponDef.highTrajectory == 1) {
			highTrajectorySwitch = 1.0f;
		}
		if (u.ws.useHighTrajectory) {
			highTrajectorySwitch = 1.0f;
		}

		Vec3 dist = unit.pos + unit.speed * predictMult * predictTime - w.weaponMuzzlePos;
		const float gg = (gravity) * (gravity);
		const float ps2 = (weaponDef.projectileSpeed) * (weaponDef.projectileSpeed);
		float t1 = 1.0f;
		float dt1 = 1.0f;
		float temp1 = 1.0f;
		float temp2 = 1.0f;
		float cc = 1.0f;
		float deltatime = predictTime; // First reasonable guess for impact time, from GetPredictedImpactTime
		for (int ii = 0; ii < w.accurateLeading; ii++) {
			if (deltatime < 1) {
				// if impact is in less than 1 frame, break
				// prevents a possible numeric explosion when calculating dt1 if deltatime is small
				break;
			}

			cc = -ps2 - dist.y * (gravity);
			temp1 = (dist.Dot(dist) * gg);
			temp2 = (cc * cc);
			if (temp1 >= temp2) {
				// this triggers if the target cannot be intercepted (imaginary solutions)
				break;
			}
			//f(t_n)
			t1 = Sqrt((-cc + highTrajectorySwitch * Sqrt(temp2 - temp1)) / (0.5f * gg));

			// secant approximation of df(t_n)
			dt1 = (t1 - predictTime) / deltatime;

			if (Fabs(dt1 + CMP_EPS) < 1) {
				// abs(dt1) less than 1 means newton iteration is stable, and can be used
				t1 = predictTime - (t1 - predictTime) / (dt1 - 1);
			}

			if (Fabs(t1 - predictTime) < 1) {
				// we just need a 1 frame tolerance
				predictTime = t1;
				break;
			}
			deltatime = t1 - predictTime;
			predictTime = t1;
			// use new time estimate to get new estimate target location
			dist = unit.pos + unit.speed * predictMult * predictTime - w.weaponMuzzlePos;
		}
	} else {
		// weapon has no gravity (either zero map gravity, or myGravity set to zero)
		// non-parabolic projectiles can be directly calculated
		// just need to solve the quadratic equation, in a numerically safe way
		const float interceptTime = WeaponGetSafeInterceptTime(w, unit, predictMult);
		if (interceptTime > 0) {
			predictTime = interceptTime;
		}
	}

	return predictTime;
}

Vec3 Sim::WeaponGetLeadVec(const Unit& u, const Weapon& w, const Unit& unit) const {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	const float predictMult = Mix(w.predictSpeedMod, 1.0f, weaponDef.predictBoost);
	const float predictTime = (w.accurateLeading > 0)
		? WeaponGetAccuratePredictedImpactTime(u, w, unit)
		: (w.IsBombDropper() ? BombPredictedImpactTime(u, w, unit.pos) : WeaponGetPredictedImpactTime(w, unit.pos));
	Vec3 lead = unit.speed * predictTime * predictMult;

	if (weaponDef.leadLimit < 0.0f) return lead;

	const float leadLenSq = lead.SqLength();
	const float leadBonus = weaponDef.leadLimit + weaponDef.leadBonus * u.cs.experience;

	if (leadLenSq > Square(leadBonus)) lead *= (leadBonus / (Sqrt(leadLenSq) + 0.01f));

	return lead;
}

Vec3 Sim::WeaponGetLeadTargetPos(const Unit& u, const Weapon& w, const WeaponTarget& target) {
	switch (target.type) {
		case WeaponTarget::None: return w.currentTargetPos;
		case WeaponTarget::Unit: {
			const Unit* unit = GetUnit(target.unitId);
			// (a target that is gone was dropped by WeaponDependentDied)
			if (unit == nullptr) return w.currentTargetPos;
			return WeaponGetUnitLeadTargetPos(u, w, *unit);
		}
		case WeaponTarget::Pos: {
			Vec3 p = target.groundPos;
			WeaponAdjustTargetPosToWater(u, w, p, true);
			return p;
		} break;
		case WeaponTarget::Intercept: {
			const Projectile* p = FindProjectile(target.interceptId);
			if (p != nullptr) return p->pos + p->speed;
		} break;
	}

	return w.currentTargetPos;
}

// ---- CUnit ------------------------------------------------------------------

bool Sim::UnitAttackUnitInternal(Unit& u, Unit* targetUnit, bool isUserTarget, bool wantManualFire) {
	if (u.id != slowUnit_) SettleTargeting(false);
	// don't self-target
	if (targetUnit == &u) return false;

	if (targetUnit == nullptr) {
		UnitDropCurrentAttackTargetInternal(u);
		return false;
	}

	WeaponTarget newTarget = WeaponTarget::OfUnit(targetUnit->id, isUserTarget);
	newTarget.isManualFire = wantManualFire;

	if (u.ws.curTarget != newTarget) {
		UnitDropCurrentAttackTargetInternal(u);
		u.ws.curTarget = newTarget;
	}

	bool ret = false;
	for (Weapon& w : u.weapons) {
		if (w.def < 0 || !w.DrawsOnSlowUpdate()) continue;
		ret |= WeaponAttack(u, w, u.ws.curTarget);
	}
	return ret;
}

bool Sim::UnitAttackGroundInternal(Unit& u, const Vec3& pos, bool isUserTarget, bool wantManualFire) {
	if (u.id != slowUnit_) SettleTargeting(false);
	WeaponTarget newTarget = WeaponTarget::OfPos(pos, isUserTarget);
	newTarget.isManualFire = wantManualFire;

	if (u.ws.curTarget != newTarget) {
		UnitDropCurrentAttackTargetInternal(u);
		u.ws.curTarget = newTarget;
	}

	bool ret = false;
	for (Weapon& w : u.weapons) {
		if (w.def < 0 || !w.DrawsOnSlowUpdate()) continue;
		ret |= WeaponAttack(u, w, u.ws.curTarget);
	}
	return ret;
}

void Sim::UnitDropCurrentAttackTargetInternal(Unit& u) {
	if (u.id != slowUnit_) SettleTargeting(false);
	for (Weapon& w : u.weapons) {
		if (w.currentTarget == u.ws.curTarget) WeaponDropCurrentTarget(w);
	}
	u.ws.curTarget = WeaponTarget();
}

// ---- for hosts ----------------------------------------------------------------

bool Sim::UnitAttackUnit(int unitId, int targetUnitId, bool isUserTarget, bool wantManualFire) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	return UnitAttackUnitInternal(*u, Find(targetUnitId), isUserTarget, wantManualFire);
}

bool Sim::UnitAttackGround(int unitId, const Vec3& pos, bool isUserTarget, bool wantManualFire) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	return UnitAttackGroundInternal(*u, pos, isUserTarget, wantManualFire);
}

bool Sim::UnitDropCurrentAttackTarget(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	UnitDropCurrentAttackTargetInternal(*u);
	return true;
}

bool Sim::UnitWeaponAttack(int unitId, int weaponNum, const WeaponTarget& target) {
	Unit* u = Find(unitId);
	if (u == nullptr || weaponNum < 0 || size_t(weaponNum) >= u->weapons.size()) return false;
	Weapon& w = u->weapons[size_t(weaponNum)];
	if (w.def < 0 || !w.DrawsOnSlowUpdate()) return false;
	return WeaponAttack(*u, w, target);
}

bool Sim::WeaponAimScriptFinished(int unitId, int weaponNum, bool retCode) {
	Unit* u = Find(unitId);
	if (u == nullptr || weaponNum < 0 || size_t(weaponNum) >= u->weapons.size()) return false;
	u->weapons[size_t(weaponNum)].angleGood = retCode;
	return true;
}

float Sim::TraceRayFrom(int ownerUnitId, const Vec3& pos, const Vec3& dir, float length, int traceFlags, int* hitUnitId, int* hitFeatureId) {
	const Unit* owner = GetUnit(ownerUnitId);
	int hu = -1, hf = -1;
	const float len = TraceRay(pos, dir, length, traceFlags, (owner != nullptr) ? owner->allyTeam : -1, owner, hu, hf, nullptr);
	if (hitUnitId != nullptr) *hitUnitId = hu;
	if (hitFeatureId != nullptr) *hitFeatureId = hf;
	return len;
}

// LuaSyncedCtrl::SetUnitWeaponState, as far as the sim has the state
bool Sim::SetUnitWeaponState(int unitId, int weaponNum, std::string_view key, float value) {
	Unit* u = Find(unitId);
	if (u == nullptr || weaponNum < 0 || size_t(weaponNum) >= u->weapons.size()) return false;
	Weapon& w = u->weapons[size_t(weaponNum)];

	if (key == "reloadState" || key == "reloadFrame") { w.reloadStatus = ToInt(value); return true; }
	if (key == "reloadTime") { w.reloadTime = std::max(1, ToInt(value * float(GAME_SPEED))); return true; }
	if (key == "reaimTime") { w.reaimTime = std::max(1, ToInt(value)); return true; }
	if (key == "accuracy") { w.accuracyError = value; return true; }
	if (key == "sprayAngle") { w.sprayAngle = value; return true; }
	if (key == "range") { if (w.def >= 0) WeaponUpdateRange(w, value); else w.range = value; return true; }
	if (key == "projectileSpeed") { w.projectileSpeed = value; return true; }   // (CLaserCannon::UpdateProjectileSpeed also rounds the range)
	if (key == "autoTargetRangeBoost") { w.autoTargetRangeBoost = std::max(0.0f, value); return true; }
	if (key == "burst") { w.salvoSize = ToInt(value); return true; }
	if (key == "burstRate") { w.salvoDelay = ToInt(value * float(GAME_SPEED)); return true; }
	if (key == "windup") { w.salvoWindup = ToInt(value * float(GAME_SPEED)); if (EngineAtLeast(kEngine2026_11_06)) w.salvoWindup = std::max(0, w.salvoWindup); return true; }
	if (key == "projectiles") { w.projectilesPerShot = ToInt(value); return true; }
	if (key == "salvoLeft") { w.salvoLeft = ToInt(value); return true; }
	if (key == "nextSalvo") { w.nextSalvo = ToInt(value); return true; }
	if (key == "aimReady") { w.angleGood = (value != 0.0f); return true; }
	// move the last aimed frame back: the weapon is aimed again that much sooner
	if (key == "forceAim") { w.lastAimedFrame = int32_t(uint32_t(w.lastAimedFrame) - uint32_t(ToInt(value))); return true; }
	if (key == "avoidFlags") { w.avoidFlags = uint32_t(ToInt64(value)); return true; }
	if (key == "collisionFlags") { w.collisionFlags = uint32_t(ToInt64(value)); return true; }
	if (key == "ttl") { w.ttl = ToInt(value * float(GAME_SPEED)); return true; }
	return false;
}

bool Sim::GetUnitWeaponState(int unitId, int weaponNum, std::string_view key, float& value) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || weaponNum < 0 || size_t(weaponNum) >= u->weapons.size()) return false;
	const Weapon& w = u->weapons[size_t(weaponNum)];

	if (key == "reloadState" || key == "reloadFrame") { value = float(w.reloadStatus); return true; }
	if (key == "reloadTime") { value = float(w.reloadTime) / float(GAME_SPEED); return true; }
	if (key == "reaimTime") { value = float(w.reaimTime); return true; }
	if (key == "accuracy") { value = (w.def >= 0) ? WeaponAccuracyExperience(*u, w) : w.accuracyError; return true; }
	if (key == "sprayAngle") { value = (w.def >= 0) ? WeaponSprayAngleExperience(*u, w) : w.sprayAngle; return true; }
	if (key == "range") { value = w.range; return true; }
	if (key == "projectileSpeed") { value = w.projectileSpeed; return true; }
	if (key == "autoTargetRangeBoost") { value = w.autoTargetRangeBoost; return true; }
	if (key == "burst") { value = float(w.salvoSize); return true; }
	if (key == "burstRate") { value = float(w.salvoDelay) / float(GAME_SPEED); return true; }
	if (key == "windup") { value = float(w.salvoWindup) / float(GAME_SPEED); return true; }
	if (key == "projectiles") { value = float(w.projectilesPerShot); return true; }
	if (key == "salvoLeft") { value = float(w.salvoLeft); return true; }
	if (key == "nextSalvo") { value = float(w.nextSalvo); return true; }
	if (key == "aimReady") { value = float(w.angleGood); return true; }
	if (key == "avoidFlags") { value = float(w.avoidFlags); return true; }
	if (key == "collisionFlags") { value = float(w.collisionFlags); return true; }
	if (key == "ttl") { value = float(w.ttl) / float(GAME_SPEED); return true; }
	return false;
}

}  // namespace barsim
