// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CWeaponLoader::LoadWeapons and the parts of CWeapon / CUnit that every
// armed unit runs whether or not it fires: see barsim/weapon.h.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

// CWeaponLoader::LoadWeapons: one weapon per mount of the definition. Without
// combat definitions the unit still gets as many weapons as its definition
// counts (defs.json: numWeapons), so that the synced stream is drawn from as
// in Recoil; they have no definition and are taken to be ordinary weapons.
void Sim::LoadWeapons(Unit& u) {
	u.weapons.clear();
	const CombatUnitDef* cu = defs_.CombatOf(*u.def);
	if (cu == nullptr) {
		u.weapons.resize(size_t(std::max(0, u.def->numWeapons)));
		return;
	}
	for (const UnitDefWeapon& mount : cu->weapons) {
		// (a mount whose definition is unknown is skipped, as LoadWeapon
		// returning null is)
		if (mount.def < 0) continue;
		Weapon w;
		w.def = mount.def;
		w.type = defs_.combat.weaponDefs[size_t(mount.def)].type;
		// weapon->SetWeaponNum(unit->weapons.size())
		w.weaponNum = int(u.weapons.size());
		u.weapons.push_back(w);
	}
	// (CWeaponLoader::InitWeapons follows once the unit's script exists:
	// Sim::InitWeapons, weapon_base.cpp)
}

// CUnit::CanUpdateWeapons, without what the sim does not have yet: Lua's
// force / allow switches and the temporary hold-fire of a cloaked unit.
bool Sim::CanUpdateWeapons(const Unit& u) const {
	return !u.isDead && !u.beingBuilt && !u.stunned && !u.onTempHoldFire;
}

// CUnit::SlowUpdateWeapons -> CWeapon::SlowUpdate, as far as it is ported:
// the two draws every weapon makes on every slow update of its unit.
void Sim::SlowUpdateWeapons(Unit& u) {
	if (!CanUpdateWeapons(u)) return;

	if (weaponsMayWait_ && !u.weapons.empty()) {
		const Wait wait = WeaponsCanWait(u);
		if (wait == Wait::Yes) {
			// (what is drawn and what the script is asked, in order; then they wait)
			for (Weapon& w : u.weapons) {
				if (w.DrawsOnSlowUpdate()) WeaponSlowUpdateDraws(u, w);
			}
			if (std::any_of(u.weapons.begin(), u.weapons.end(), [](const Weapon& w) { return w.hasTargetWeight; })) {
				SettleTargeting(false);             // (its script has just begun to have a say)
				for (Weapon& w : u.weapons) {
					if (w.DrawsOnSlowUpdate() && w.def >= 0) WeaponSlowUpdateTarget(u, w);
				}
				return;
			}
			LetWeaponsWait(u, ~uint64_t(0));
			return;
		}
		if (wait == Wait::IfNotAsked) {
			// Those nobody is asked about wait; the others have their turn now, and mostly find
			// no target to ask about: then nobody else has to have theirs first.
			const bool split = u.weapons.size() <= 64 && std::none_of(u.weapons.begin(), u.weapons.end(), [](const Weapon& w) { return w.slavedTo >= 0; });
			uint64_t waiting = 0;
			for (size_t i = 0; i < u.weapons.size(); ++i) {
				Weapon& w = u.weapons[i];
				if (!w.DrawsOnSlowUpdate()) continue;
				WeaponSlowUpdateDraws(u, w);
				if (w.def < 0) continue;
				if (split && WeaponsMayBeAsked(EngineWeaponDefId(w.def))) { waiting |= uint64_t(1) << i; continue; }
				slowWeapons_ = u.weapons;
				notAsking_ = true;
				askLater_ = false;
				WeaponSlowUpdateTarget(u, w);
				notAsking_ = false;
				if (!askLater_) continue;
				std::copy(slowWeapons_.begin(), slowWeapons_.end(), u.weapons.begin());
				if (waiting != 0) LetWeaponsWait(u, waiting);
				waiting = 0;
				SettleTargeting(false);
				WeaponSlowUpdateTarget(u, w);
			}
			if (waiting != 0) LetWeaponsWait(u, waiting);
			return;
		}
		SettleTargeting(false);
	}

	for (size_t i = 0; i < u.weapons.size(); ++i) {
		Weapon& w = u.weapons[i];
		if (w.def >= 0 && w.type == WeaponType::Shield) { ShieldSlowUpdate(u, w); continue; }
		if (!w.DrawsOnSlowUpdate()) continue;
		// CWeapon::SlowUpdate (weapon_base.cpp): the two draws, then the
		// script's pieces, the target's upkeep and the search for one
		WeaponSlowUpdate(u, w);
		// (a weapon may kill its own unit's target, never the unit: the
		// table of weapons stays)
	}
}

// CUnit::UpdateWeaponVectors -> CWeapon::UpdateWeaponErrorVector, every frame
void Sim::UpdateWeaponVectors(Unit& u) {
	if (!CanUpdateWeapons(u)) return;

	for (Weapon& w : u.weapons) {
		const Vec3 newErrorVector = (w.errorVector + w.errorVectorAdd);
		if (newErrorVector.SqLength() <= 1.0f) w.errorVector = newErrorVector;
		// CWeapon::UpdateWeaponVectors (CNoWeapon and shields included: it is
		// CUnit that calls it on every weapon)
		if (w.def >= 0) WeaponUpdateWeaponVectors(u, w);
	}
}

// CUnit::DoSeismicPing: the two draws of every slow update of a unit that is
// moving and has a seismic signature. (The ping itself is a visual for
// players whose radar hears it.)
void Sim::DoSeismicPing(Unit& u) {
	if (u.tr.transporterId >= 0) return;
	const CombatUnitDef* cu = defs_.CombatOf(*u.def);
	const float pingSize = u.los.inited ? u.los.seismicSignature : ((cu != nullptr) ? cu->seismicSignature : 0.0f);
	if (pingSize <= 0.0f) return;

	const float rx = 0.5f - rng_.NextFloat();
	const float rz = 0.5f - rng_.NextFloat();
	// who hears it (unit_los.cpp; nothing without line of sight)
	LosSeismicPing(u, rx, rz, pingSize);
}

// LuaSyncedCtrl SetUnitHealth{paralyze = value}, and CUnit::SetStunned
bool Sim::SetUnitParalyzeDamage(int unitId, float value) {
	Unit* u = Find(unitId);
	if (u == nullptr || !(value == value)) return false;
	const float refValue = rules_.paralyzeOnMaxHealth ? u->maxHealth : u->health;

	if ((u->paralyzeDamage = std::max(0.0f, value)) > refValue) {
		SetStunned(*u, true);
	} else if (value < 0.0f) {
		SetStunned(*u, false);
	}
	return true;
}

void Sim::SetStunned(Unit& u, bool stun) {
	SettleTargeting(false);
	u.stunned = stun;

	if (u.IsMobile() && u.mover.progress == MoveProgress::Active) {
		if (CUnitScript* script = scripts_.GetScript(u.id)) {
			if (stun) script->StopMoving(); else script->StartMoving(u.mover.reversing);
		}
	}
	if (listener_ != nullptr) listener_->UnitStunned(u.id, stun);
}

// CUnit::SlowUpdate, the paralysis part: the damage wears off, and a stunned
// unit does nothing else in its slow update. True when the unit was stunned
// (the caller returns).
bool Sim::SlowUpdateParalysis(Unit& u) {
	constexpr float INV_GAME_SPEED = 1.0f / float(GAME_SPEED);

	if (u.paralyzeDamage > 0.0f) {
		SettleTargeting(false);
		// NOTE: the paralysis degradation-rate has to vary, because
		// when units are paralyzed based on their current health (in
		// DoDamage) we potentially start decaying from a lower damage
		// level and would otherwise be de-paralyzed more quickly than
		// specified by <paralyzeTime>
		const float empDeclineRate = 1.0f / rules_.paralyzeDeclineRate;
		u.paralyzeDamage -= ((rules_.paralyzeOnMaxHealth ? u.maxHealth : u.health) * (float(UNIT_SLOWUPDATE_RATE) * INV_GAME_SPEED) * empDeclineRate);
		u.paralyzeDamage = std::max(u.paralyzeDamage, 0.0f);
	}
	return u.stunned;
}

// The rest of the stunned branch of CUnit::SlowUpdate, after the resources.
void Sim::SlowUpdateStunned(Unit& u) {
	const bool notStunned = (u.paralyzeDamage <= (rules_.paralyzeOnMaxHealth ? u.maxHealth : u.health));
	const Unit* transporter = GetUnit(u.tr.transporterId);
	const bool inFireBase = (transporter == nullptr || !transporter->def->IsTransportUnit() || transporter->def->air.isFirePlatform);

	// de-stun only if we are not (still) inside a non-firebase transport
	if (notStunned && inFireBase) SetStunned(u, false);
}

// See sim.h. CUnitHandler::SlowUpdateUnits and UpdateUnitWeapons for units
// that stand idle: what of them touches the synced stream or leads up to it.
bool Sim::AdvanceIdleUnitDraws() {
	if (!ready_ || stepped_) return false;

	if ((frame_ % UNIT_SLOWUPDATE_RATE) == 0) slowUpdateCursor_ = 0;
	const size_t logicalCount = active_.size() / UNIT_SLOWUPDATE_RATE + 1;
	for (size_t n = 0; n < logicalCount && slowUpdateCursor_ < active_.size(); ++n) {
		Unit& u = units_[size_t(active_[slowUpdateCursor_++])];
		UpdatePosErrorParams(u, false, true);
		if (SlowUpdateParalysis(u)) {
			SlowUpdateStunned(u);
		}
		SlowUpdateWeapons(u);
		UpdateModelBounds(u);
	}
	for (const int id : active_) {
		Unit& u = units_[size_t(id)];
		UpdatePosErrorParams(u, true, false);
		// CUnit::Update: rest time and flanking mobility grow while it stands
		UpdateUnitCombat(u);
		// an aircraft that stands where the ground is under water is lifted to
		// the surface by its first update, and level from its second on
		if (u.isAir && !u.beingBuilt && !u.stunned && u.air.aircraftState == AircraftState::Landed) {
			AirUpdateLanded(u);
			UpdatePhysicalState(u, 0.1f);
		}
	}
	for (const int id : active_) UpdateWeaponVectors(units_[size_t(id)]);
	// envResHandler.Update(): the wind draws a new target every 451 frames
	UpdateEnvResources();
	return true;
}

void Sim::HashWeapons(const Unit& u, StateSink& sink) const {
	const uint32_t n = uint32_t(u.weapons.size());
	sink.Put(n);
	for (const Weapon& w : u.weapons) {
		const uint32_t bits[] = {uint32_t(w.def), uint32_t(w.type),
			HashBits(w.errorVector.x), HashBits(w.errorVector.y), HashBits(w.errorVector.z),
			HashBits(w.errorVectorAdd.x), HashBits(w.errorVectorAdd.y), HashBits(w.errorVectorAdd.z),
			HashBits(w.predictSpeedMod)};
		sink.Array(bits, std::size(bits));
		// the weapon proper (weapon_base.cpp): only once it has done anything
		// that a weapon which never aims or fires would not have
		const WeaponTarget& t = w.currentTarget;
		const uint32_t more[] = {uint32_t(w.slavedTo), uint32_t(w.aimFromPiece), uint32_t(w.muzzlePiece), uint32_t(w.reaimTime),
			uint32_t(w.reloadTime), uint32_t(w.reloadStatus), uint32_t(w.salvoDelay), uint32_t(w.salvoSize), uint32_t(w.projectilesPerShot),
			uint32_t(w.nextSalvo), uint32_t(w.salvoLeft), uint32_t(w.salvoWindup), uint32_t(w.ttl), HashBits(w.range),
			HashBits(w.projectileSpeed), HashBits(w.accuracyError), HashBits(w.sprayAngle),
			uint32_t(w.hasBlockShot) | (uint32_t(w.hasTargetWeight) << 1) | (uint32_t(w.angleGood) << 2) | (uint32_t(w.avoidTarget) << 3)
				| (uint32_t(w.onlyForward) << 4) | (uint32_t(w.noAutoTarget) << 5) | (uint32_t(w.fastAutoRetargeting) << 6)
				| (uint32_t(w.fastQueryPointUpdate) << 7) | (uint32_t(w.highTrajectory) << 8),
			uint32_t(w.lastAimedFrame), uint32_t(w.lastTargetRetry), HashBits(w.heightBoostFactor), HashBits(w.autoTargetRangeBoost),
			w.avoidFlags, w.collisionFlags,
			HashBits(w.relAimFromPos.x), HashBits(w.relAimFromPos.y), HashBits(w.relAimFromPos.z),
			HashBits(w.aimFromPos.x), HashBits(w.aimFromPos.y), HashBits(w.aimFromPos.z),
			HashBits(w.relWeaponMuzzlePos.x), HashBits(w.relWeaponMuzzlePos.y), HashBits(w.relWeaponMuzzlePos.z),
			HashBits(w.weaponMuzzlePos.x), HashBits(w.weaponMuzzlePos.y), HashBits(w.weaponMuzzlePos.z),
			HashBits(w.weaponDir.x), HashBits(w.weaponDir.y), HashBits(w.weaponDir.z),
			HashBits(w.wantedDir.x), HashBits(w.wantedDir.y), HashBits(w.wantedDir.z),
			HashBits(w.lastRequestedDir.x), HashBits(w.lastRequestedDir.y), HashBits(w.lastRequestedDir.z),
			HashBits(w.salvoError.x), HashBits(w.salvoError.y), HashBits(w.salvoError.z),
			uint32_t(t.type) | (uint32_t(t.isUserTarget) << 8) | (uint32_t(t.isAutoTarget) << 9) | (uint32_t(t.isManualFire) << 10),
			uint32_t(t.unitId), uint32_t(t.interceptId), HashBits(t.groundPos.x), HashBits(t.groundPos.y), HashBits(t.groundPos.z),
			HashBits(w.currentTargetPos.x), HashBits(w.currentTargetPos.y), HashBits(w.currentTargetPos.z),
			HashBits(w.oldDir.x), HashBits(w.oldDir.y), HashBits(w.oldDir.z),
			HashBits(w.lastTargetVec.x), HashBits(w.lastTargetVec.y), HashBits(w.lastTargetVec.z),
			HashBits(w.lastLaunchDir.x), HashBits(w.lastLaunchDir.y), HashBits(w.lastLaunchDir.z),
			HashBits(w.rangeBoostFactor), uint32_t(w.unportedSalvos), uint32_t(w.numStockpiled), uint32_t(w.numStockpileQued), HashBits(w.buildPercent),
			HashBits(w.salvoDamageMult), HashBits(w.gravity), HashBits(w.maxForwardAngleDif), HashBits(w.maxMainDirAngleDif),
			uint32_t(w.accurateLeading), uint32_t(w.burstControlWhenOutOfArc), uint32_t(w.doTargetGroundPos),
			w.badTargetCategory, w.onlyTargetCategory};
		sink.Array(more, std::size(more));
		if (w.type == WeaponType::Shield) {
			const uint32_t shield[] = {uint32_t(w.shieldEnabled), HashBits(w.shieldCurPower), uint32_t(w.shieldRechargeDelay), uint32_t(w.shieldQuads.size()),
				HashBits(w.shieldLastMuzzlePos.x), HashBits(w.shieldLastMuzzlePos.y), HashBits(w.shieldLastMuzzlePos.z),
				HashBits(w.shieldDeltaMuzzlePos.x), HashBits(w.shieldDeltaMuzzlePos.y), HashBits(w.shieldDeltaMuzzlePos.z)};
			sink.Array(shield, std::size(shield));
			// a repulsor's (SIM-WEAP): said only while it pushes something
			if (!w.shieldRepulsed.empty()) {
				sink.Put(uint32_t(w.shieldRepulsed.size()));
				for (const int id : w.shieldRepulsed) sink.Put(id);
			}
		}
		// CBeamLaser::SweepFireState (SIM-WEAP): said only of a weapon that sweeps
		if (w.sweepFire) {
			sink.Put(int(w.sweepFiring) | (int(w.sweepDamageAllies) << 1), w.sweepInitPos, w.sweepGoalPos, w.sweepInitDir, w.sweepGoalDir,
			         w.sweepCurrDir, w.sweepTempDir, w.sweepInitDst, w.sweepGoalDst, w.sweepCurrDst, w.sweepStartAngle);
		}
	}
	{
		const WeaponTarget& t = u.ws.curTarget;
		const uint32_t unitBits[] = {uint32_t(t.type) | (uint32_t(t.isUserTarget) << 8) | (uint32_t(t.isAutoTarget) << 9) | (uint32_t(t.isManualFire) << 10),
			uint32_t(t.unitId), HashBits(t.groundPos.x), HashBits(t.groundPos.y), HashBits(t.groundPos.z),
			uint32_t(u.ws.lastFireWeapon), HashBits(u.ws.reloadSpeed), HashBits(u.ws.maxRange), uint32_t(u.ws.useHighTrajectory),
			HashBits(u.ws.lastMuzzleFlameSize), HashBits(u.ws.lastMuzzleFlameDir.x), HashBits(u.ws.lastMuzzleFlameDir.y), HashBits(u.ws.lastMuzzleFlameDir.z),
			// the attack half of the order code and of the mover (mobile_attack_cai.cpp)
			uint32_t(u.cai.orderTarget), uint32_t(u.cai.targetDied), uint32_t(u.cai.lastIdleCheck), uint32_t(u.cai.lastCloseInTry),
			HashBits(u.mover.mainHeadingPos.x), HashBits(u.mover.mainHeadingPos.y), HashBits(u.mover.mainHeadingPos.z),
			uint32_t(u.mover.useMainHeading) | (uint32_t(u.mover.mainHeadingEvent) << 1),
			// the carried mid and aim positions (CSolidObject::Move)
			HashBits(u.cs.midPos.x), HashBits(u.cs.midPos.y), HashBits(u.cs.midPos.z),
			HashBits(u.cs.aimPos.x), HashBits(u.cs.aimPos.y), HashBits(u.cs.aimPos.z),
			HashBits(u.cs.midAimSyncPos.x), HashBits(u.cs.midAimSyncPos.y), HashBits(u.cs.midAimSyncPos.z)};
		sink.Array(unitBits, std::size(unitBits));
	}
	const uint32_t rest[] = {HashBits(u.posErrorVector.x), HashBits(u.posErrorVector.y), HashBits(u.posErrorVector.z),
		HashBits(u.posErrorDelta.x), HashBits(u.posErrorDelta.y), HashBits(u.posErrorDelta.z),
		uint32_t(u.nextPosErrorUpdate), uint32_t(u.lastNanoPieceCnt), uint32_t(u.nanoPieces.size()),
		uint32_t(u.stunned), HashBits(u.limExperience), uint32_t(u.cai.moveDir), HashBits(u.paralyzeDamage)};
	sink.Array(rest, std::size(rest));
	for (const int piece : u.nanoPieces) sink.Put(piece);
	// flares (SIM-WEAP): said only of a unit that can drop them
	if (u.ws.flares) {
		sink.Put(u.ws.lastFlareDrop, u.ws.incomingMissiles[0], u.ws.incomingMissiles[1], u.ws.incomingMissiles[2], u.ws.incomingMissiles[3],
		         u.ws.incomingMissiles[4], u.ws.incomingMissiles[5], u.ws.incomingMissiles[6], u.ws.incomingMissiles[7]);
	}
}

}  // namespace barsim
