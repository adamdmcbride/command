// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Transports: CUnit's half (CanTransport, AttachUnit, DetachUnit,
// DetachUnitFromAir, Drop, UpdateTransportees, ReleaseTransportees,
// TransporteeKilled, SetMass, GetTransporteeWantedHeight / Heading;
// Sim/Units/Unit.cpp), CSolidObject's void state, and CMobileCAI's orders
// (LOAD_ONTO, LOAD_UNITS, UNLOAD_UNITS, UNLOAD_UNIT, FindEmptySpot,
// FindUnitToTransport, LoadStillValid, SpotIsClear; Sim/Units/CommandAI/
// MobileCAI.cpp). BAR's transports all fly, carry one unit and set it down
// (transportUnloadMethod 0); what Recoil does for ground and sea transports
// is ported with it, and its two other unload methods are in
// transport_unload.cpp (no BAR definition has them). Also here: SetSFXOccupy (CUnit::CalculateTerrainType), which
// being carried changes.
#include "barsim/sim.h"
#include "barsim/cob.h"

#include <algorithm>
#include <limits>

namespace barsim {

namespace {

constexpr float MINIMUM_MASS = 1.0f;
constexpr float MAXIMUM_MASS = 1e6f;
constexpr float DEFAULT_MASS = 1e5f;
constexpr int SPRING_FOOTPRINT_SCALE = 2;
constexpr float AIRTRANSPORT_DOCKING_RADIUS = 16.0f;
constexpr float AIRTRANSPORT_DOCKING_ANGLE = 50.0f;
// CMobileCAI's unload methods (UnitDef::transportUnloadMethod)
constexpr int UNLOAD_LAND = 0;
constexpr int UNLOAD_DROP = 1;
constexpr int UNLOAD_LANDFLOOD = 2;

// CBuilding: an immobile unit with a yardmap that is no builder
bool IsCBuilding(const Unit& u) { return u.def->isBuilding && !u.IsMobile() && (u.def->isFactory || !u.def->isBuilder); }

// GetHeadingFromFacing
int16_t FacingHeading(int facing) {
	static constexpr int16_t facingHeading[4] = {0, 16384, 32767, -16384};   // north is 32767 in Recoil
	return facingHeading[facing & 3];
}

float Ceilf(float v) {
	const float t = float(ToInt(v));
	return (t < v) ? t + 1.0f : t;
}

}  // namespace

// ---- CSolidObject: in the void ----------------------------------------------

void Sim::UpdateVoidState(Unit& u, bool set) {
	if (set == u.tr.inVoid) return;

	if (set) {
		// make us transparent to raycasts, quadfield queries, etc.
		// need to push and pop state bits in case Lua changes them
		u.tr.savedProjCollidable = u.cs.projCollidable;
		u.tr.savedRayCollidable = u.cs.rayCollidable;
		u.tr.savedSolidObjects = u.solidObjects;
		u.cs.projCollidable = false;
		u.cs.rayCollidable = false;
		u.solidObjects = false;
		u.tr.inVoid = true;

		TransportUnBlock(u);
		u.tr.savedIgnoreHits = u.cs.colVol.ignoreHits;
		u.cs.colVol.ignoreHits = true;
	} else {
		u.cs.projCollidable = u.tr.savedProjCollidable;
		u.cs.rayCollidable = u.tr.savedRayCollidable;
		u.solidObjects = u.tr.savedSolidObjects;
		u.tr.inVoid = false;

		TransportBlock(u);
		u.cs.colVol.ignoreHits = false;
	}
}

// CSolidObject::Block / UnBlock
void Sim::TransportBlock(Unit& u) {
	if (u.IsMobile()) MobileBlock(u); else BlockStructure(u, +1);
}

void Sim::TransportUnBlock(Unit& u) {
	if (u.blocksAsStructure) BlockStructure(u, -1);
	if (u.IsMobile()) MobileUnBlock(u);
}

// ---- CUnit ------------------------------------------------------------------

void Sim::SetUnitMassInternal(Unit& u, float newMass) {
	if (Unit* transporter = Find(u.tr.transporterId)) SetUnitMassInternal(*transporter, transporter->mass + (newMass - u.mass));
	// CSolidObject::SetMass
	u.mass = std::clamp(newMass, MINIMUM_MASS, MAXIMUM_MASS);
}

bool Sim::SetUnitMass(int unitId, float mass) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	SetUnitMassInternal(*u, mass);
	return true;
}

// moveType->SlowUpdate()
void Sim::MoveTypeSlowUpdate(Unit& u) {
	if (u.isAir) AirSlowUpdate(u); else if (u.moveDef != nullptr) SlowUpdateMover(u); else StaticMoveTypeSlowUpdate(u);
}

// commandAI->GiveCommand(c): an order the engine itself gives
void Sim::GiveEngineOrder(int unitId, const Command& c) {
	Unit* u = Find(unitId);
	if (u == nullptr) return;
	if (listener_ != nullptr) {
		if (!listener_->AllowCommand(unitId, c, true, false)) return;
		listener_->UnitCommand(unitId, c, true, false);
		u = Find(unitId);
		if (u == nullptr) return;
	}
	GiveCommandReal(*u, c);
}

bool Sim::CanTransport(const Unit& u, const Unit& unit) {
	if (!u.def->IsTransportUnit()) return false;
	if (unit.tr.transporterId >= 0) return false;

	if (listener_ != nullptr && !listener_->AllowUnitTransport(u.id, unit.id)) return false;

	const bool allied = AlliedAllyTeams(unit.allyTeam, u.allyTeam);
	if (!unit.def->transportByEnemy && !allied) return false;
	if (u.tr.capacityUsed >= u.def->air.transportCapacity) return false;
	if (unit.def->cantBeTransported) return false;
	if (!defs_.CanCarry(*u.def, unit.def->id)) return false;   // transportTags (none in BAR's data)

	// don't transport cloaked enemies
	if (unit.los.isCloaked && !allied) return false;

	if (unit.xsize > (u.def->air.transportSize * SPRING_FOOTPRINT_SCALE)) return false;
	if (unit.xsize < (u.def->air.minTransportSize * SPRING_FOOTPRINT_SCALE)) return false;

	if (unit.mass >= DEFAULT_MASS || unit.beingBuilt) return false;
	if (unit.mass < u.def->air.minTransportMass) return false;
	if ((unit.mass + u.tr.massUsed) > u.def->air.transportMass) return false;

	if (!CanLoadUnloadAtPos(u, unit.pos, unit, nullptr)) return false;

	// check if <unit> is already (in)directly transporting <this>
	for (const Unit* t = &u; t != nullptr; t = GetUnit(t->tr.transporterId)) {
		if (t == &unit) return false;
	}
	return true;
}

bool Sim::CanTransportUnit(int transporterId, int unitId) {
	const Unit* t = GetUnit(transporterId);
	const Unit* u = GetUnit(unitId);
	return t != nullptr && u != nullptr && t != u && CanTransport(*t, *u);
}

bool Sim::AttachUnit(int transporterId, int unitId, int piece, bool force) {
	SettleTargeting();
	Unit* self = Find(transporterId);
	Unit* unit = Find(unitId);
	if (self == nullptr || unit == nullptr || self == unit) return false;

	if (unit->tr.transporterId == transporterId) {
		// assume we are already transporting this unit, and just want to move
		// it to a different piece with script logic
		for (TransportedUnit& tu : self->tr.transported) {
			if (tu.unitId == unitId) {
				tu.piece = piece;
				break;
			}
		}

		UpdateVoidState(*unit, piece < 0);
		return false;
	}

	// handle transfers from another transport to us
	// (can still fail depending on CanTransport())
	if (unit->tr.transporterId >= 0) DetachUnit(unitId);

	// covers the case where unit->transporter != NULL
	if (!force && !CanTransport(*self, *unit)) return false;

	unit->tr.transporterId = transporterId;
	anyTransported_ = true;
	unit->tr.loadingTransportId = -1;
	SetStunned(*unit, !self->def->air.isFirePlatform && self->def->IsTransportUnit());
	UpdateVoidState(*unit, piece < 0);

	TransportUnBlock(*unit);

	// (it stays in the quad field, so that projectiles can hit it)

	if (IsCBuilding(*unit)) RestoreGround(*unit);

	if (self->isAir && self->def->IsHoveringAirUnit() && unit->isAir) unit->air.useHeading = false;

	TransportedUnit tu;
	tu.unitId = unitId;
	tu.piece = piece;

	self->tr.capacityUsed += unit->xsize / SPRING_FOOTPRINT_SCALE;
	self->tr.massUsed += unit->mass;
	SetUnitMassInternal(*self, self->mass + unit->mass);

	self->tr.transported.push_back(tu);

	// unit->moveType->StopMoving(true, true)
	if (unit->isAir) {
		AirStopMoving(*unit);
	} else if (unit->moveDef != nullptr) {
		const bool hadPath = (unit->mover.pathID != 0 || unit->mover.nextPathId != 0);
		StopMoving(*unit);
		// StopEngine(callScript, hardStop)
		if (hadPath) {
			if (CUnitScript* script = scripts_.GetScript(unitId)) script->StopMoving();
		}
		SetUnitVelocityAndSpeed(*unit, unit->speed * 0.0f);
		unit->mover.currentSpeed *= 0.0f;
	}
	CalculateTerrainType(*unit);
	UpdateTerrainType(*unit);

	// eventHandler.UnitLoaded: the LOS handler takes away what a stunned unit sees
	if (unit->stunned) LosRemoveUnit(*unit, false);
	if (listener_ != nullptr) listener_->UnitLoaded(unitId, transporterId);
	if ((self = Find(transporterId)) != nullptr) BuggerOff(*self, self->pos, -1.0f);
	return true;
}

bool Sim::DetachUnitCore(Unit& self, Unit& unit) {
	SettleTargeting();
	if (unit.tr.transporterId != self.id) return false;

	const int unitId = unit.id;
	for (TransportedUnit& tu : self.tr.transported) {
		if (tu.unitId != unitId) continue;

		unit.tr.transporterId = -1;
		unit.tr.unloadingTransportId = self.id;

		if (self.isAir && self.def->IsHoveringAirUnit() && unit.isAir) unit.air.useHeading = true;

		// de-stun detaching units in case we are not a fire-platform
		SetStunned(unit, unit.paralyzeDamage > (rules_.paralyzeOnMaxHealth ? unit.maxHealth : unit.health));

		MoveTypeSlowUpdate(unit);
		// CGroundMoveType::LeaveTransport
		if (unit.moveDef != nullptr && !unit.scriptMoveCtrl) unit.mover.oldPos = unit.pos + Vec3(0.0f, 1.0f, 0.0f) * 0.001f;

		if (IsCBuilding(unit)) BuildingForcedMove(unit, unit.pos);

		self.tr.capacityUsed -= unit.xsize / SPRING_FOOTPRINT_SCALE;
		self.tr.massUsed -= unit.mass;
		self.mass = std::clamp(self.mass - unit.mass, MINIMUM_MASS, MAXIMUM_MASS);

		tu = self.tr.transported.back();
		self.tr.transported.pop_back();

		UpdateVoidState(unit, false);
		CalculateTerrainType(unit);
		UpdateTerrainType(unit);

		if (listener_ != nullptr) listener_->UnitUnloaded(unitId, self.id);
		return true;
	}

	return false;
}

bool Sim::DetachUnit(int unitId) {
	Unit* unit = Find(unitId);
	Unit* self = (unit != nullptr) ? Find(unit->tr.transporterId) : nullptr;
	if (self == nullptr) return false;
	const bool isTransport = self->def->IsTransportUnit();
	if (!DetachUnitCore(*self, *unit)) return false;

	if ((unit = Find(unitId)) == nullptr) return true;
	TransportBlock(*unit);

	// erase command queue unless it's a wait command
	if (isTransport && (unit->queue.empty() || unit->queue.front().id != CMD_WAIT)) GiveEngineOrder(unitId, Command::Stop());
	return true;
}

bool Sim::DetachUnitFromAir(int unitId, const Vec3& pos) {
	Unit* unit = Find(unitId);
	Unit* self = (unit != nullptr) ? Find(unit->tr.transporterId) : nullptr;
	if (self == nullptr) return false;
	if (!DetachUnitCore(*self, *unit)) return false;
	if ((unit = Find(unitId)) == nullptr) return true;

	// CUnit::Drop(parentPos, parentDir, parent)
	unit->tr.fallSpeed = (unit->def->air.unitFallSpeed <= 0.0f) ? self->def->air.fallSpeed : unit->def->air.unitFallSpeed;
	unit->frontdir = self->frontdir.Flat();
	SYNC_F3(unit->frontdir, unit->id);

	SetUnitVelocityAndSpeed(*unit, unit->speed.Flat());
	UnitMove(*unit, Vec3(0.0f, 1.0f, 0.0f) * ((self->pos.y - unit->def->height) - unit->pos.y));
	UpdateMidAndAimPos(*unit);
	unit->tr.falling = true;

	// start parachute animation
	if (CUnitScript* script = scripts_.GetScript(unitId)) script->Falling();

	// add an additional move command for after we land
	if (self->def->IsTransportUnit() && unit->def->canMove) GiveEngineOrder(unitId, Command::Move(pos.x, pos.y, pos.z));
	return true;
}

// CGroundMoveType::UpdateControlledDrop
void Sim::UpdateControlledDrop(Unit& u) {
	const float gravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);
	const Vec3 acc = Vec3(0.0f, 1.0f, 0.0f) * std::min(gravity * u.tr.fallSpeed, 0.0f);
	const float alt = GroundHeight(u, u.pos) - u.pos.y;

	u.speed = u.speed + acc;
	u.speed = u.speed + GetDragAccelerationVec(u, u.def->atmosphericDragCoefficient, u.def->groundFrictionCoefficient * 10.0f);
	u.speedLen = u.speed.Length();
	UnitMove(u, u.speed);

	if (alt <= 0.0f) return;

	// ground impact, stop parachute animation
	UnitMove(u, Vec3(0.0f, 1.0f, 0.0f) * alt);
	u.tr.falling = false;
	if (CUnitScript* script = scripts_.GetScript(u.id)) script->Landed();
}

// CUnitHandler::UpdatePostAnimation: what is carried goes where its carrier is
void Sim::UpdateTransportees(Unit& u) {
	for (size_t i = 0; i < u.tr.transported.size(); ++i) {
		const TransportedUnit tu = u.tr.transported[i];
		Unit* transportee = Find(tu.unitId);
		if (transportee == nullptr) continue;

		transportee->mapSquare = u.mapSquare;

		Vec3 absPiecePos = u.pos;

		if (tu.piece >= 0) {
			if (CUnitScript* script = scripts_.GetScript(u.id)) {
				const Vec3 rel = script->GetPiecePos(tu.piece);
				absPiecePos = u.pos + (u.frontdir * rel.z) + (u.rightdir * rel.x) + (u.updir * rel.y);
			}
		}

		// slave transportee orientation to body (UnitDef::holdSteady, to the
		// piece: no BAR transport has it)
		transportee->heading  = u.heading;
		transportee->updir    = u.updir;
		transportee->frontdir = u.frontdir;
		transportee->rightdir = u.rightdir;

		UnitMove(*transportee, absPiecePos - transportee->pos);
		UpdateMidAndAimPos(*transportee);
		AirSetHeadingFromDirection(*transportee);

		// see AttachUnit
		if (transportee->stunned) MovedUnit(*transportee);
	}
}

// CUnit::ReleaseTransportees: the carrier dies
void Sim::ReleaseTransportees(Unit& u, Unit* attacker, bool selfDestruct, bool reclaimed) {
	const int attackerId = (attacker != nullptr) ? attacker->id : -1;
	const std::vector<TransportedUnit> cargo = u.tr.transported;
	for (const TransportedUnit& tu : cargo) {
		Unit* transportee = Find(tu.unitId);
		if (transportee == nullptr || transportee->isDead) continue;

		transportee->tr.transporterId = -1;
		UpdateVoidState(*transportee, false);

		if (!u.def->air.releaseHeld) {
			// we don't want transportees to leave a corpse
			if (!selfDestruct) DoDamage(*transportee, DamageArray(1e6f), Vec3(), nullptr, -DAMAGE_TRANSPORT_KILLED, -1);

			if ((transportee = Find(tu.unitId)) != nullptr && !(transportee->crashing && !transportee->beingBuilt))
				KillUnitInternal(*transportee, Find(attackerId), selfDestruct, reclaimed, -DAMAGE_TRANSPORT_KILLED);
			continue;
		}

		// transportee->Move(pos.cClampInBounds(), false)
		{
			const Vec3 p(Clamp(transportee->pos.x, 0.0f, map_.MaxX()), transportee->pos.y, Clamp(transportee->pos.z, 0.0f, map_.MaxZ()));
			UnitMove(*transportee, p - transportee->pos);
		}

		// if this transporter uses the piece-underneath-ground
		// method to "hide" transportees, place transportee near
		// the transporter's place of death
		if (transportee->pos.y < map_.HeightReal(transportee->pos.x, transportee->pos.z)) {
			const float r1 = transportee->radius + u.radius;
			const float r2 = r1 * std::max(u.def->air.unloadSpread, 1.0f);

			// try to unload in a presently unoccupied spot
			// (if no such spot, unload on transporter wreck)
			for (int i = 0; i < 10; ++i) {
				Vec3 pos = transportee->pos;
				pos.x += (rng_.NextFloat() * 2.0f * r2 - r2);
				pos.z += (rng_.NextFloat() * 2.0f * r2 - r2);
				pos.y = map_.HeightReal(pos.x, pos.z);

				if (!InBounds(pos)) continue;

				if (NoSolidsExact(pos, transportee->radius + 2.0f)) {
					UnitMove(*transportee, pos - transportee->pos);
					break;
				}
			}
		} else {
			if (transportee->moveDef != nullptr) {
				transportee->cs.flying = true;
				transportee->cs.skidding = true;
			}
		}

		MoveTypeSlowUpdate(*transportee);
		if (transportee->moveDef != nullptr && !transportee->scriptMoveCtrl) transportee->mover.oldPos = transportee->pos + Vec3(0.0f, 1.0f, 0.0f) * 0.001f;

		// issue a move order so that units dropped from flying
		// transports won't try to return to their pick-up spot
		if (u.def->canFly && transportee->def->canMove) {
			GiveEngineOrder(tu.unitId, Command::Move(transportee->pos.x, transportee->pos.y, transportee->pos.z));
			if ((transportee = Find(tu.unitId)) == nullptr) continue;
		}

		SetStunned(*transportee, transportee->paralyzeDamage > (rules_.paralyzeOnMaxHealth ? transportee->maxHealth : transportee->health));
		SetUnitVelocityAndSpeed(*transportee, u.speed * (0.5f + 0.5f * rng_.NextFloat()));

		if (listener_ != nullptr) listener_->UnitUnloaded(tu.unitId, u.id);
	}

	u.tr.transported.clear();
}

// CUnit::DependentDied / TransporteeKilled: a unit is deleted
void Sim::TransportUnitDeleted(Unit& unit) {
	if (Unit* self = Find(unit.tr.transporterId)) {
		auto& cargo = self->tr.transported;
		const auto iter = std::find_if(cargo.begin(), cargo.end(), [&](const TransportedUnit& tu) { return tu.unitId == unit.id; });
		if (iter != cargo.end()) {
			self->tr.capacityUsed -= (unit.xsize / SPRING_FOOTPRINT_SCALE);
			self->tr.massUsed -= unit.mass;

			SetUnitMassInternal(*self, self->mass - unit.mass);

			*iter = cargo.back();
			cargo.pop_back();
		}
	}
	// its own cargo (only units that died in it are still there)
	if (!anyTransported_) return;
	for (Unit& other : units_) {
		if (other.id >= 0 && other.tr.transporterId == unit.id) other.tr.transporterId = -1;
	}
}

bool Sim::SetUnitLastHitPiece(int unitId, int modelPiece) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->cs.lastHitPiece = modelPiece;
	u->cs.lastHitPieceFrame = frame_;
	return true;
}

bool Sim::SetUnitExplosionDamage(int unitId, bool selfDestruct, int armorType, std::string_view key, float value) {
	Unit* u = Find(unitId);
	if (u == nullptr || u->cs.def == nullptr) return false;
	const int numTypes = int(defs_.combat.armorTypes.size());
	if (u->expDamages.empty()) {
		for (const int index : {u->cs.def->deathExplosionDef, u->cs.def->selfDExplosionDef}) {
			u->expDamages.push_back((index >= 0) ? DamageArray::FromWeaponDef(defs_.combat.weaponDefs[size_t(index)], numTypes) : DamageArray());
		}
	}
	DamageArray& da = u->expDamages[selfDestruct ? 1 : 0];
	if (armorType >= 0) {
		if (armorType < numTypes && armorType < DamageArray::MAX_ARMOR_TYPES) da.damages[size_t(armorType)] = value;
		return true;
	}
	if (key == "paralyzeDamageTime") da.paralyzeDamageTime = std::max(ToInt(value), 0);
	else if (key == "impulseFactor") da.impulseFactor = value;
	else if (key == "impulseBoost") da.impulseBoost = value;
	else if (key == "craterMult") da.craterMult = value;
	else if (key == "craterBoost") da.craterBoost = value;
	else if (key == "craterAreaOfEffect") da.craterAreaOfEffect = value;
	else if (key == "damageAreaOfEffect") da.damageAreaOfEffect = value;
	else if (key == "edgeEffectiveness") da.edgeEffectiveness = std::min(value, 1.0f);
	else if (key == "explosionSpeed") da.explosionSpeed = value;
	return true;
}

bool Sim::SetUnitLoadingTransport(int unitId, int transporterId) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->tr.loadingTransportId = transporterId;
	return true;
}

// LuaSyncedCtrl SetSolidObjectPhysicalState without the rotation: ForcedMove,
// SetVelocityAndSpeed, the drag scales
bool Sim::SetUnitPhysics(int unitId, const Vec3& pos, const Vec3& speed, const Vec3& drag) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->dragScales = drag;
	if (IsCBuilding(*u)) {
		BuildingForcedMove(*u, pos);
	} else {
		// CUnit::ForcedMove
		TransportUnBlock(*u);
		UnitMove(*u, pos - u->pos);
		TransportBlock(*u);
		MovedUnit(*u);
	}
	SetUnitVelocityAndSpeed(*u, speed);
	return true;
}

// CSolidObject::ForcedSpin / SetDirVectorsEuler: the vectors, then
// SetHeadingFromDirection, (SetFacingFromHeading,) UpdateMidAndAimPos
bool Sim::SetUnitDirVectors(int unitId, const Vec3& front, const Vec3& right, const Vec3& up, bool setFacing) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->frontdir = front;
	u->rightdir = right;
	u->updir = up;
	SYNC_ONLY(if (setFacing) SYNC_DIR_MATRIX(*u, u->id); else SYNC_DIRS(*u, u->id);)
	AirSetHeadingFromDirection(*u);
	if (setFacing) {
		// GetFacingFromHeading
		const int h = u->heading;
		u->buildFacing = (h >= 0) ? ((h < 8192) ? 0 : (h < 24576) ? 1 : 2) : ((h >= -8192) ? 0 : (h >= -24576) ? 3 : 2);
		SYNC_SHORT(u->buildFacing, u->id);
	}
	UpdateMidAndAimPos(*u);
	return true;
}

bool Sim::CanLoadUnloadAtPos(const Unit& u, const Vec3& wantedPos, const Unit& unit, float* wantedHeightPtr) {
	bool canLoadUnload = false;
	const float wantedHeight = GetTransporteeWantedHeight(u, wantedPos, unit, &canLoadUnload);

	if (wantedHeightPtr != nullptr) *wantedHeightPtr = wantedHeight;

	return canLoadUnload;
}

// CGameHelper::CheckTerrainConstraints with its clampedHeight (aircraft too)
bool Sim::TransportTerrainConstraints(const UnitDef& ud, const MoveDef* moveDef, float wantedHeight, float groundHeight, float groundSlope, float* clampedHeight) const {
	float minDepth = -1e6f;
	float maxDepth = +1e6f;
	if (moveDef != nullptr) {
		if (moveDef->speedModClass == MoveDef::Ship) minDepth = moveDef->depth; else maxDepth = moveDef->depth;
		*clampedHeight = std::clamp(groundHeight, -maxDepth, -minDepth);
		return CheckTerrainConstraints(ud, moveDef, wantedHeight, groundHeight, groundSlope);
	}
	if (!ud.canFly) {
		*clampedHeight = std::clamp(groundHeight, -ud.maxWaterDepth, -ud.minWaterDepth);
		return CheckTerrainConstraints(ud, nullptr, wantedHeight, groundHeight, groundSlope);
	}
	// submerging or floating aircraft
	maxDepth *= float(ud.air.canSubmerge || ud.floatOnWater);
	*clampedHeight = std::clamp(groundHeight, -maxDepth, -minDepth);
	const bool slopeCheck = (groundSlope <= 90.0f) || (ud.floatOnWater && groundHeight <= 0.0f);
	return (groundHeight >= -maxDepth) && (groundHeight <= -minDepth) && slopeCheck;
}

float Sim::GetTransporteeWantedHeight(const Unit& u, const Vec3& wantedPos, const Unit& unit, bool* allowedPos) {
	bool isAllowedTerrain = true;

	float wantedHeight = unit.pos.y;
	float clampedHeight = wantedHeight;

	if (unit.tr.transporterId >= 0) {
		// if unit is being transported, set <clampedHeight>
		// to the altitude at which to UNload the transportee
		wantedHeight = map_.HeightReal(wantedPos.x, wantedPos.z);
		// CGround::GetSlope
		const int xh = std::clamp(ToInt(wantedPos.x) / (2 * SQUARE_SIZE), 0, map_.hmapx - 1);
		const int zh = std::clamp(ToInt(wantedPos.z) / (2 * SQUARE_SIZE), 0, map_.hmapy - 1);
		const float wantedSlope = map_.slope[size_t(xh + zh * map_.hmapx)];

		if ((isAllowedTerrain = TransportTerrainConstraints(*unit.def, unit.moveDef, wantedHeight, wantedHeight, wantedSlope, &clampedHeight))) {
			if (unit.moveDef != nullptr) {
				// transportee is a mobile ground unit
				switch (unit.moveDef->speedModClass) {
					case MoveDef::Ship: {
						wantedHeight = std::max(-unit.def->waterline, wantedHeight);
						clampedHeight = wantedHeight;
					} break;
					case MoveDef::Hover: {
						wantedHeight = std::max(0.0f, wantedHeight);
						clampedHeight = wantedHeight;
					} break;
					default: {
					} break;
				}
			} else {
				// transportee is a building or an airplane
				wantedHeight *= float(1 - int(unit.def->floatOnWater));
				clampedHeight = wantedHeight;
			}
		}

		if (IsCBuilding(unit)) {
			// for transported structures, <wantedPos> must be free/buildable
			// (note: TestUnitBuildSquare calls CheckTerrainConstraints again)
			BuildInfo bi;
			bi.def = unit.def;
			bi.pos = wantedPos;
			bi.buildFacing = unit.buildFacing;
			bi.pos = Pos2BuildPos(bi);
			int featureId = -1;

			if (isAllowedTerrain && (TestUnitBuildSquare(bi, featureId, -1) == BUILDSQUARE_BLOCKED || featureId >= 0)) isAllowedTerrain = false;
		}
	}

	const float rawContactHeight = clampedHeight + unit.def->height;
	float modContactHeight = rawContactHeight;

	// *we* must be capable of reaching the point-of-contact height
	// however this check fails for eg. ships that want to (un)load
	// land units on shore --> would require too many special cases
	// therefore restrict its use to transport aircraft
	if (u.moveDef == nullptr)
		isAllowedTerrain = TransportTerrainConstraints(*u.def, nullptr, rawContactHeight, rawContactHeight, 90.0f, &modContactHeight) && isAllowedTerrain;

	if (allowedPos != nullptr) *allowedPos = isAllowedTerrain;

	return modContactHeight;
}

int16_t Sim::GetTransporteeWantedHeading(const Unit& u, const Unit& unit) const {
	if (unit.tr.transporterId < 0) return unit.heading;
	if (!(u.isAir && u.def->IsHoveringAirUnit())) return unit.heading;
	if (!IsCBuilding(unit)) return unit.heading;

	// transported structures want to face a cardinal direction
	return FacingHeading(unit.buildFacing);
}

// CBuilding::ForcedMove
void Sim::BuildingForcedMove(Unit& u, const Vec3& newPos) {
	// heading might have changed if building was dropped from transport
	// (always needs to be axis-aligned because yardmaps are not rotated)
	u.heading = FacingHeading(u.buildFacing);
	SYNC_SHORT(u.heading, u.id);

	UpdateDirVectors(u, false);
	u.speed = Vec3();

	// CUnit::ForcedMove
	BuildInfo bi;
	bi.def = u.def;
	bi.pos = newPos;
	bi.buildFacing = u.buildFacing;
	const Vec3 p = Pos2BuildPos(bi);
	TransportUnBlock(u);
	UnitMove(u, p - u.pos);
	TransportBlock(u);
	MovedUnit(u);

	FlattenGround(u.id);
}

// CUnitLoader::RestoreGround
void Sim::RestoreGround(const Unit& unit) {
	const UnitDef& ud = *unit.def;
	if (!ud.levelGround) return;
	if (unit.isAir) return;
	if (!ud.isImmobile) return;
	if (ud.floatOnWater && unit.inWater) return;

	BuildInfo bi;
	bi.def = unit.def;
	bi.pos = unit.pos;
	bi.buildFacing = unit.buildFacing;
	bi.pos = Pos2BuildPos(bi);
	const float hss = 0.5f * float(SQUARE_SIZE);
	const int tx1 = ToInt(std::max(0.0f, (bi.pos.x - (float(bi.GetXSize()) * hss)) / float(SQUARE_SIZE)));
	const int tz1 = ToInt(std::max(0.0f, (bi.pos.z - (float(bi.GetZSize()) * hss)) / float(SQUARE_SIZE)));
	const int tx2 = std::min(map_.mapx, tx1 + bi.GetXSize());
	const int tz2 = std::min(map_.mapy, tz1 + bi.GetZSize());

	const std::vector<float>& orig = map_.originalCorner.empty() ? map_.corner : map_.originalCorner;
	int num = 0;
	float heightdiff = 0.0f;
	for (int z = tz1; z <= tz2; z++) {
		for (int x = tx1; x <= tx2; x++) {
			const size_t index = size_t(z * (map_.mapx + 1) + x);
			heightdiff += map_.corner[index] - orig[index];
			++num;
		}
	}
	// adjust the terrain profile to match orgheightmap
	heightdiff /= float(num);
	heightdiff += unit.pos.y - bi.pos.y;
	for (int z = tz1; z <= tz2; z++) {
		for (int x = tx1; x <= tx2; x++) {
			const int index = z * (map_.mapx + 1) + x;
			SetHeight(index, heightdiff + orig[size_t(index)]);
		}
	}
	// but without affecting the build height
	heightdiff = bi.pos.y - Pos2BuildPos(bi).y;
	for (int z = tz1; z <= tz2; z++) {
		for (int x = tx1; x <= tx2; x++) {
			const int index = z * (map_.mapx + 1) + x;
			SetHeight(index, heightdiff + map_.corner[size_t(index)]);
		}
	}

	RecalcArea(tx1, tx2, tz1, tz2);
}

// CUnit::CalculateTerrainType / UpdateTerrainType
void Sim::CalculateTerrainType(Unit& u) {
	enum { SFX_TERRAINTYPE_NONE = 0, SFX_TERRAINTYPE_WATER_A = 1, SFX_TERRAINTYPE_WATER_B = 2, SFX_TERRAINTYPE_LAND = 4 };

	// optimization: there's only about one unit that actually needs this information
	CUnitScript* script = scripts_.GetScript(u.id);
	if (script == nullptr || !script->HasSetSFXOccupy()) return;

	if (u.tr.transporterId >= 0) {
		u.curTerrainType = SFX_TERRAINTYPE_NONE;
		return;
	}

	const float height = GetApproximateHeight(u.pos.x, u.pos.z);

	// water
	if (height < -5.0f) {
		u.curTerrainType = u.def->upright ? SFX_TERRAINTYPE_WATER_B : SFX_TERRAINTYPE_WATER_A;
		return;
	}
	// shore
	if (height < 0.0f) {
		if (u.def->upright) u.curTerrainType = SFX_TERRAINTYPE_WATER_A;
		return;
	}
	// land (or air)
	u.curTerrainType = SFX_TERRAINTYPE_LAND;
}

void Sim::UpdateTerrainType(Unit& u) {
	if (u.curTerrainType != u.lastTerrainType) {
		if (CUnitScript* script = scripts_.GetScript(u.id)) script->SetSFXOccupy(u.curTerrainType);
		u.lastTerrainType = u.curTerrainType;
	}
}

// ---- CQuadField ---------------------------------------------------------------

// GetSolidsExact(pos, radius, 0xFFFFFFFF, CSTATE_BIT_SOLIDOBJECTS): unit ids,
// features as id + RECOIL_MAX_UNITS
void Sim::GetSolidsExact(const Vec3& pos, float radius, std::vector<int>& out) {
	out.clear();
	std::vector<int> quads;
	GetQuads(pos, radius, quads);
	const uint32_t stamp = ++queryStamp_;

	for (const int qi : quads) {
		for (const int id : quadUnits_[size_t(qi)]) {
			Unit& u = units_[size_t(id)];
			if (u.queryStamp == stamp) continue;
			u.queryStamp = stamp;

			if (u.tr.inVoid) continue;
			if (!u.solidObjects) continue;
			if ((pos - u.pos).SqLength() >= Square(radius + u.radius)) continue;

			out.push_back(id);
		}
		for (const int id : quadFeatures_[size_t(qi)]) {
			Feature& f = features_[size_t(featureIndex_[size_t(id)])];
			if (f.queryStamp == stamp) continue;
			f.queryStamp = stamp;

			if (!f.collidable) continue;
			if ((pos - f.pos).SqLength() >= Square(radius + f.radius)) continue;

			out.push_back(id + RECOIL_MAX_UNITS);
		}
	}
}

// ---- CMobileCAI -----------------------------------------------------------------

void Sim::SetTransportee(Unit& u, Unit* unit) {
	if (!u.def->IsTransportUnit()) return;

	if (Unit* old = Find(u.cai.orderTarget); old != nullptr && old->tr.loadingTransportId == u.id) old->tr.loadingTransportId = -1;

	u.cai.orderTarget = (unit != nullptr) ? unit->id : -1;   // SetOrderTarget

	if (unit == nullptr) return;

	const Unit* transport = (unit->tr.loadingTransportId == -1) ? nullptr : GetUnit(unit->tr.loadingTransportId);

	// if no loading transport, then assign ourselves
	if (transport == nullptr) {
		unit->tr.loadingTransportId = u.id;
		return;
	}

	if (transport == &u) return;
	// let the closest transport be loadingTransportId, in case of multiple fighting transports
	if ((transport->pos - unit->pos).SqLength() <= (u.pos - unit->pos).SqLength()) return;

	unit->tr.loadingTransportId = u.id;
}

void Sim::ExecuteLoadOnto(Unit& u) {
	const Command c = u.queue.front();
	Unit* transport = (c.numParams > 0) ? Find(ToInt(c.params[0])) : nullptr;

	if (transport == nullptr) {
		StopMoveAndFinishCommand(u);
		return;
	}

	// prevent <owner> from chasing after full transports, etc
	if (!CanTransport(*transport, u)) {
		StopMoveAndFinishCommand(u);
		return;
	}

	if (u.cai.inCommand == CMD_STOP) {
		u.cai.inCommand = CMD_LOAD_UNITS;
		// order transport to load <owner> before resuming its own queue
		Command load;
		load.id = CMD_LOAD_UNITS;
		load.options = OPT_INTERNAL | OPT_SHIFT;
		load.PushParam(float(u.id));
		transport->queue.push_front(load);
	}

	if (u.tr.transporterId == transport->id) {
		// owner already loaded; <c> should still be in front of queue
		StopMoveAndFinishCommand(u);
		return;
	}

	// owner not loaded yet, stand still or move closer
	if (!u.IsMobile()) return;          // (CStaticMoveType goes nowhere)
	if ((u.pos - transport->pos).SqLength2D() < u.mover.cancelDistanceSq) {
		StopMove(u);
	} else {
		SetGoal(u, transport->pos, float(SQUARE_SIZE));
	}
}

void Sim::ExecuteLoadUnits(Unit& u) {
	CommandAIState& cai = u.cai;
	const Command c = u.queue.front();

	switch (c.numParams) {
		case 1: {
			// load single unit
			Unit* unit = Find(ToInt(c.params[0]));

			if (unit == nullptr) {
				StopMoveAndFinishCommand(u);
				return;
			}

			if (c.IsInternalOrder()) {
				// internally issued by MobileCAI
				if (unit->queue.empty()) {
					if (!LoadStillValid(u, *unit)) {
						StopMoveAndFinishCommand(u);
						return;
					}
				} else {
					const Command& currentUnitCommand = unit->queue.front();

					if ((currentUnitCommand.id == CMD_LOAD_ONTO) && (currentUnitCommand.numParams == 1) && (ToInt(currentUnitCommand.params[0]) == u.id)) {
						if ((unit->mover.progress == MoveProgress::Failed) && (u.mover.progress == MoveProgress::Failed)) {
							FinishCommand(*unit);
							StopMoveAndFinishCommand(u);
							return;
						}
					} else if (!LoadStillValid(u, *unit)) {
						StopMoveAndFinishCommand(u);
						return;
					}
				}
			}

			CUnitScript* script = scripts_.GetScript(u.id);

			if (cai.inCommand == CMD_LOAD_UNITS) {
				if (script == nullptr || !script->IsBusy()) StopMoveAndFinishCommand(u);
				return;
			}

			if (!CanTransport(u, *unit) || UpdateTargetLostTimer(u, ToInt(c.params[0])) == 0) {
				StopMoveAndFinishCommand(u);
				return;
			}

			SetTransportee(u, unit);

			const bool hover = u.isAir && u.def->IsHoveringAirUnit();

			const float sqUnitDist = unit->pos.SqDistance2D(u.pos);
			const float loadRadius = u.def->air.loadingRadius;

			const bool inLoadingRadius = (sqUnitDist <= Square(loadRadius));
			// subtract 1 square to account for PFS/GMT inaccuracy
			const bool outOfRange = (u.mover.goalPos.SqDistance2D(unit->pos) > Square(loadRadius - float(SQUARE_SIZE)));
			const bool moveCloser = (!inLoadingRadius && (!u.moving || (hover && u.air.aircraftState != AircraftState::Flying)));

			if (outOfRange || moveCloser) SetGoal(u, unit->pos, std::min(64.0f, loadRadius));

			if (inLoadingRadius) {
				Vec3 wantedPos = unit->pos;

				if (hover) {
					// handle air transports differently
					wantedPos.y = GetTransporteeWantedHeight(u, wantedPos, *unit, nullptr);

					// calls am->StartMoving() which sets forceHeading to false (and also
					// changes aircraftState, possibly in mid-pickup) --> must check that
					// wantedPos == goalPos using some epsilon tolerance
					// we do not want the forceHeading change at point of pickup because
					// am->UpdateHeading() will suddenly notice a large deltaHeading and
					// break the DOCKING_ANGLE constraint so call am->ForceHeading() next
					SetGoal(u, wantedPos, 1.0f);

					HoverAirForceHeading(u, GetTransporteeWantedHeading(u, *unit));
					AirSetWantedAltitude(u, wantedPos.y - std::max(0.0f, map_.HeightReal(wantedPos.x, wantedPos.z)));
					u.air.maxDrift = 1.0f;

					// FIXME: kill the hardcoded constants, use the command's radius
					const bool isInRange = ((u.pos - wantedPos).SqLength() < Square(AIRTRANSPORT_DOCKING_RADIUS));
					const bool isAligned = (float(std::abs(int(u.heading) - int(unit->heading))) < AIRTRANSPORT_DOCKING_ANGLE);
					const bool isUpright = (u.updir.Dot(Vec3(0.0f, 1.0f, 0.0f)) > 0.995f);

					const int unitId = unit->id;
					const bool allowed = isInRange && isAligned && isUpright;
					if (!(listener_ != nullptr ? listener_->AllowUnitTransportLoad(u.id, unitId, wantedPos, allowed) : allowed)) return;

					HoverAirSetAllowLanding(u, false);
					AirSetWantedAltitude(u, 0.0f);

					int piece = -1;
					if (script != nullptr) script->BeginTransport(unit->def->height);
					SetTransportee(u, nullptr);
					if (script != nullptr) piece = script->QueryTransport(unit->def->height);
					AttachUnit(u.id, unitId, piece, false);

					StopMoveAndFinishCommand(u);
				} else {
					if (listener_ != nullptr && !listener_->AllowUnitTransportLoad(u.id, unit->id, wantedPos, true)) return;

					cai.inCommand = CMD_LOAD_UNITS;

					StopMove(u);
					if (script != nullptr) script->TransportPickup(unit->id);
				}

				return;
			}

			if (u.mover.progress != MoveProgress::Failed || sqUnitDist >= Square(200.0f)) return;

			// if we're pretty close already but CGroundMoveType fails because it considers
			// the goal clogged (with the future passenger...), just try to move to the
			// point halfway between the transport and the passenger.
			SetGoal(u, (unit->pos + u.pos) * 0.5f, float(SQUARE_SIZE));
		} break;

		case 4: {
			// area-load, avoid infinite loops
			if (u.cai.lastCommandFrame == frame_) return;

			u.cai.lastCommandFrame = frame_;

			Unit* unit = Find(FindUnitToTransport(u, c.Pos(), c.params[3]));

			if (unit != nullptr && CanTransport(u, *unit)) {
				Command load;
				load.id = CMD_LOAD_UNITS;
				load.options = uint8_t(c.options | OPT_INTERNAL);
				load.PushParam(float(unit->id));
				u.queue.push_front(load);
				cai.inCommand = CMD_STOP;

				ExecuteQueue(u);
				return;
			}

			StopMoveAndFinishCommand(u);
			return;
		} break;
	}
}

void Sim::ExecuteUnloadUnits(Unit& u) {
	if (u.cai.lastCommandFrame == frame_) return;

	u.cai.lastCommandFrame = frame_;

	if (u.tr.transported.empty()) {
		StopMoveAndFinishCommand(u);
		return;
	}

	// (UNLOAD_DROP, UNLOAD_LANDFLOOD: transport_unload.cpp; no BAR definition has them)
	switch (u.def->air.transportUnloadMethod) {
		case UNLOAD_DROP: {
			if (u.def->canFly) UnloadUnitsDrop(u); else UnloadUnitsLand(u);
		} break;
		case UNLOAD_LANDFLOOD: UnloadUnitsLandFlood(u); break;
		default: UnloadUnitsLand(u); break;
	}
}

// CMobileCAI::ExecuteUnloadUnit + UnloadLand
void Sim::ExecuteUnloadUnit(Unit& u) {
	CommandAIState& cai = u.cai;
	CUnitScript* script = scripts_.GetScript(u.id);

	if (cai.inCommand == CMD_UNLOAD_UNIT) {
		if (script == nullptr || !script->IsBusy()) StopMoveAndFinishCommand(u);
		return;
	}

	if (u.tr.transported.empty()) {
		StopMoveAndFinishCommand(u);
		return;
	}

	// new methods (transport_unload.cpp)
	switch (u.def->air.transportUnloadMethod) {
		case UNLOAD_DROP: {
			if (u.def->canFly) { UnloadUnitDrop(u); return; }
		} break;
		case UNLOAD_LANDFLOOD: UnloadUnitLandFlood(u); return;
		default: break;
	}

	// default unload (CMobileCAI::UnloadLand)
	const Command c = u.queue.front();
	Vec3 wantedPos = c.Pos();

	SetGoal(u, wantedPos, float(SQUARE_SIZE));

	// GetTransporteeFromUnloadOrder
	int transporteeId = -1;
	if (c.numParams < 4) {
		transporteeId = u.tr.transported[0].unitId;
	} else {
		for (const TransportedUnit& tu : u.tr.transported) {
			if (tu.unitId == ToInt(c.params[3])) transporteeId = tu.unitId;
		}
	}
	Unit* transportee = Find(transporteeId);
	if (transportee == nullptr) {
		StopMoveAndFinishCommand(u);
		return;
	}

	if (wantedPos.SqDistance2D(u.pos) >= Square(u.def->air.loadingRadius * 0.9f)) return;

	wantedPos.y = GetTransporteeWantedHeight(u, wantedPos, *transportee, nullptr);

	if (!(u.isAir && u.def->IsHoveringAirUnit())) {
		if (listener_ != nullptr && !listener_->AllowUnitTransportUnload(u.id, transporteeId, wantedPos, true)) return;

		cai.inCommand = CMD_UNLOAD_UNIT;

		StopMove(u);
		if (script != nullptr) script->TransportDrop(transporteeId, wantedPos);
		return;
	}

	// handle air transports differently
	SetGoal(u, wantedPos, float(SQUARE_SIZE));

	AirSetWantedAltitude(u, wantedPos.y - std::max(0.0f, map_.HeightReal(wantedPos.x, wantedPos.z)));
	HoverAirForceHeading(u, GetTransporteeWantedHeading(u, *transportee));

	u.air.maxDrift = 1.0f;

	// FIXME: kill the hardcoded constants, use the command's radius
	// NOTE: 2D distance-check would mean units get dropped from air
	const bool isInRange = ((u.pos - wantedPos).SqLength() < Square(AIRTRANSPORT_DOCKING_RADIUS));
	const bool isAligned = (float(std::abs(int(u.heading) - int(u.air.forcedHeading))) < AIRTRANSPORT_DOCKING_ANGLE);
	const bool isUpright = (u.updir.Dot(Vec3(0.0f, 1.0f, 0.0f)) > 0.99f);

	const bool allowed = isInRange && isAligned && isUpright;
	if (!(listener_ != nullptr ? listener_->AllowUnitTransportUnload(u.id, transporteeId, wantedPos, allowed) : allowed)) return;

	wantedPos.y -= transportee->radius;

	if (!SpotIsClearIgnoreSelf(u, wantedPos, *transportee)) {
		// chosen spot is no longer clear to land, choose a new one
		// if a new spot cannot be found, don't unload at all
		Vec3 newWantedPos;

		if (FindEmptySpot(u, *transportee, wantedPos, std::max(16.0f * float(SQUARE_SIZE), transportee->radius * 4.0f), transportee->radius, newWantedPos)) {
			Command& fc = u.queue.front();
			fc.params[0] = newWantedPos.x;
			fc.params[1] = newWantedPos.y;
			fc.params[2] = newWantedPos.z;
			SetGoal(u, newWantedPos + Vec3(0.0f, 1.0f, 0.0f) * transportee->def->height, float(SQUARE_SIZE));
			return;
		}
	} else {
		DetachUnit(transporteeId);

		if (u.tr.transported.empty()) {
			HoverAirSetAllowLanding(u, true);
			if (script != nullptr) script->EndTransport();
		}
	}

	// move the transport away slightly
	SetGoal(u, u.pos + u.frontdir * 20.0f, float(SQUARE_SIZE));
	FinishCommand(u);
}

// CMobileCAI::AllowedCommand's own rules (after CCommandAI::AllowedCommand)
bool Sim::TransportAllowedCommand(Unit& u, const Command& c) {
	if (!u.def->IsTransportUnit()) return true;

	switch (c.id) {
		case CMD_UNLOAD_UNIT:
		case CMD_UNLOAD_UNITS: {
			// allow unloading empty transports for easier setup of transport bridges
			if (u.tr.transported.empty()) return true;

			if (c.numParams == 5) {
				// point transported buildings (...) in their wanted direction after unloading
				for (const TransportedUnit& tu : u.tr.transported) {
					if (Unit* carried = Find(tu.unitId)) {
						carried->buildFacing = std::abs(ToInt(c.params[4])) % NUM_FACINGS;
						// (CUnit::buildFacing is a synced short: the checksum sees it)
						SYNC_SHORT(carried->buildFacing, carried->id);
					}
				}
			}

			if (c.numParams >= 4) {
				// find unload positions for transportees
				for (const TransportedUnit& tu : u.tr.transported) {
					const Unit* carried = GetUnit(tu.unitId);
					if (carried == nullptr) continue;

					const float radius = (c.id == CMD_UNLOAD_UNITS) ? c.params[3] : 0.0f;
					const float spread = carried->radius * u.def->air.unloadSpread;

					Vec3 foundPos;

					if (FindEmptySpot(u, *carried, c.Pos(), radius, spread, foundPos)) return true;

					// FIXME: support arbitrary unloading order for other unload types also
					if (u.def->air.transportUnloadMethod != UNLOAD_LAND) return false;
				}

				// no empty spot found for any transported unit
				return false;
			}
		} break;
	}

	return true;
}

// (Recoil draws from the synced stream for every order that came over the
// network or from synced Lua, when the order is checked and again when it runs)
bool Sim::FindEmptySpot(Unit& u, const Unit& unloadee, const Vec3& center, float radius, float spread, Vec3& found) {
	const float sqSpreadDiv = (spread * spread) / 100.0f;
	const float maxAttempts = std::clamp(sqSpreadDiv, 100.0f, 1000.0f);

	// radius is the size of the command unloading-zone (e.g. dragged by player);
	// spread is the *minimum* distance between any pair of unloaded units which
	// also has to respect radius
	radius = std::max(radius, float(SQUARE_SIZE));
	spread = std::clamp(spread, float(SQUARE_SIZE), radius);

	// more attempts for larger unloading zones
	for (int a = 0; float(a) < maxAttempts; ++a) {
		Vec3 delta;
		Vec3 pos(-1.0f, -1.0f, -1.0f);

		const int bmax = std::max(10, a / 10);

		for (int b = 0; (b < bmax && !InBounds(pos)); ++b) {
			// uniform polar-coordinate sampling
			const float len = rng_.NextFloat();
			const float ang = rng_.NextFloat();
			const float sr = Sqrt(len);

			delta.x = sr * Cos(ang * TWOPI) * radius;
			delta.z = sr * Sin(ang * TWOPI) * radius;
			pos = center + delta;
		}

		if (!InBounds(pos)) continue;

		// check slope and depth constraints; returns loading height in pos.y on success
		if (!CanLoadUnloadAtPos(u, pos, unloadee, &pos.y)) continue;

		// adjust to mid-position
		pos.y -= unloadee.radius;

		// passing spread as query-radius ensures units are spaced at least
		// this far apart, since <units> will be non-empty if pos is closer
		// to a previous unloadee than <spread> elmos
		std::vector<int> solids;
		GetSolidsExact(pos, spread, solids);

		if (u.isAir && (solids.size() > 1 || (solids.size() == 1 && solids[0] != u.id))) continue;
		// ground-transports want the sampled position to be entirely free
		if (!u.isAir && !solids.empty()) continue;

		found = pos;
		return true;
	}

	return false;
}

int Sim::FindUnitToTransport(Unit& u, const Vec3& center, float radius) {
	int bestUnit = -1;
	float bestDist = std::numeric_limits<float>::max();

	std::vector<int> units;
	// quadField.GetUnitsExact(center, radius): spherical
	QuadSolidsExact(center, radius, units);

	for (const int id : units) {
		Unit& unit = units_[size_t(id)];
		const float dist = unit.pos.SqDistance2D(u.pos);

		if (unit.tr.loadingTransportId != -1 && unit.tr.loadingTransportId != u.id) {
			const Unit* trans = GetUnit(unit.tr.loadingTransportId);

			// don't refuse to load a unit if an enemy transport is trying to at the same time
			if (trans != nullptr && AlliedAllyTeams(u.allyTeam, trans->allyTeam)) continue;
		}

		if (dist >= bestDist) continue;
		if (!CanTransport(u, unit)) continue;

		if (UnitLosStatus(unit, u.allyTeam) & (LOS_INRADAR | LOS_INLOS)) {
			bestDist = dist;
			bestUnit = id;
		}
	}

	return bestUnit;
}

bool Sim::LoadStillValid(Unit& u, const Unit& unit) {
	if (u.queue.size() < 2) return false;

	const Command& cmd = u.queue[1];

	// we are called from ExecuteLoadUnits only in the case that
	// that commandQue[0].id == CMD_LOAD_UNITS, so if the second
	// command is NOT an area- but a single-unit-loading command
	// (which has one parameter) then the first one will be valid
	// (ELU keeps pushing CMD_LOAD_UNITS as long as there are any
	// units to pick up)
	if (cmd.id != CMD_LOAD_UNITS || cmd.numParams != 4) return true;

	const Vec3 cmdPos = cmd.Pos();
	const float r = cmd.params[3];

	// check slope and depth constraints
	if (!CanLoadUnloadAtPos(u, cmdPos, unit, nullptr)) return false;

	return (unit.pos.SqDistance2D(cmdPos) <= Square(r * 2.0f));
}

bool Sim::SpotIsClearIgnoreSelf(Unit& u, const Vec3& pos, const Unit& unloadee) {
	// check slope and depth constraints
	if (!CanLoadUnloadAtPos(u, pos, unloadee, nullptr)) return false;

	const float numSquares = Ceilf(unloadee.radius / float(SQUARE_SIZE));
	const float queryRadius = std::max(1.0f, numSquares) * float(SQUARE_SIZE);

	std::vector<int> solids;
	GetSolidsExact(pos, queryRadius, solids);

	for (const int id : solids) {
		// check if the queried objects are actually in the transport
		const bool carried = std::any_of(u.tr.transported.begin(), u.tr.transported.end(), [id](const TransportedUnit& tu) { return tu.unitId == id; });

		if (!carried && id != u.id) return false;
	}

	return true;
}

// AAirMoveType::SetWantedAltitude
void Sim::AirSetWantedAltitude(Unit& u, float altitude) {
	u.air.wantedHeight = Mix(u.air.orgWantedHeight, altitude, (altitude != 0.0f) ? 1.0f : 0.0f);
}

// CMobileCAI::FinishCommand, after CCommandAI's
void Sim::TransportFinishCommand(Unit& u) {
	if (!u.def->IsTransportUnit()) return;
	if (!(u.isAir && u.def->IsHoveringAirUnit()) || u.scriptMoveCtrl || !u.queue.empty()) return;

	AirSetWantedAltitude(u, 0.0f);
	u.air.wantToStop = true;
}

void Sim::HashTransport(const Unit& u, StateSink& sink) const {
	const TransportState& t = u.tr;
	sink.Put(t.transporterId, t.loadingTransportId, t.unloadingTransportId,
	         t.capacityUsed, t.massUsed);
	sink.Put(int(t.requestRemoveUnloadTransportId) | (int(t.inVoid) << 1) | (int(t.falling) << 2) | (int(t.savedProjCollidable) << 3)
	    | (int(t.savedRayCollidable) << 4) | (int(t.savedSolidObjects) << 5) | (int(u.onTempHoldFire) << 6));
	sink.Put(t.fallSpeed, u.mass,
	         u.dragScales.x, u.dragScales.y, u.dragScales.z,
	         u.curTerrainType | (u.lastTerrainType << 8),
	         int(u.expDamages.size()));
	for (const DamageArray& da : u.expDamages) {
		for (const float d : da.damages) sink.Put(d);
		sink.Put(da.paralyzeDamageTime, da.impulseFactor, da.impulseBoost, da.craterMult, da.craterBoost,
		         da.craterAreaOfEffect, da.damageAreaOfEffect, da.edgeEffectiveness, da.explosionSpeed);
	}
	sink.Put(int(t.transported.size()));
	for (const TransportedUnit& tu : t.transported) { sink.Put(tu.unitId, tu.piece); }
}

}  // namespace barsim
