// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Sim/MoveTypes/AAirMoveType.cpp, what CMoveTypeFactory and CMobileCAI do with
// aircraft, and the engine's order of updates for everything that is not on
// the ground move system (Systems/GeneralMoveSystem.cpp).
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

namespace {

constexpr float MAX_UNIT_SPEED = 1e3f;

}  // namespace

// ---- GeneralMoveSystem ------------------------------------------------------

// The engine keeps its GeneralMoveType components (aircraft, structures, units
// under Spring.MoveCtrl) in an entt storage: a new one goes to the end, a
// removed one's place is taken by the last, and it is walked from the end.
void Sim::GeneralMoveConnect(int unitId) {
	generalMoveUnits_.push_back(unitId);
}

void Sim::GeneralMoveDisconnect(int unitId) {
	const auto it = std::find(generalMoveUnits_.begin(), generalMoveUnits_.end(), unitId);
	if (it == generalMoveUnits_.end()) return;
	*it = generalMoveUnits_.back();
	generalMoveUnits_.pop_back();
}

// GeneralMoveSystem::Update, for the aircraft in it
void Sim::UpdateAirUnits() {
	for (size_t i = generalMoveUnits_.size(); i-- > 0;) {
		Unit* u = Find(generalMoveUnits_[i]);
		if (u == nullptr) continue;
		// (Spring.MoveCtrl units: CScriptMoveType::Update, in the same order)
		if (u->scriptMoveCtrl) {
			ScriptMoveFrame(*u);
			continue;
		}
		if (!u->isAir) continue;
		if (u->def->IsHoveringAirUnit()) {
			HoverAirUpdate(*u);
		} else {
			StrafeAirUpdate(*u);
		}
		// this unit is not coming back, kill it now without any death
		// sequence (s.t. deathScriptFinished becomes true immediately)
		if (!InBounds(u->pos) && (u->speedLen > MAX_UNIT_SPEED)) KillUnitInternal(*u, nullptr, false, true, -DAMAGE_KILLED_OOB);
	}
}

// Spring.SetUnitBlocking's third argument (CSTATE_BIT_SOLIDOBJECTS), any unit
bool Sim::SetUnitSolid(int unitId, bool solid) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->solidObjects = solid;
	return true;
}

// ---- AAirMoveType -------------------------------------------------------------

// CMoveTypeFactory::GetMoveType and the AMoveType / AAirMoveType constructors
// (CUnit::PreInit, before the unit's command AI)
void Sim::InitAirMover(Unit& u) {
	const UnitDef& ud = *u.def;
	GroundMover& m = u.mover;
	AirMover& a = u.air;
	a = AirMover();
	u.solidObjects = ud.collidable;

	m.goalPos = u.pos;
	m.oldPos = u.pos;
	m.maxSpeed = m.maxSpeedDef = m.maxWantedSpeed = ud.speed / float(GAME_SPEED);

	a.oldGoalPos = u.pos;

	// same as {Ground, HoverAir}MoveType::accRate
	a.accRate = std::max(0.01f, ud.maxAcc);
	a.decRate = std::max(0.01f, ud.maxDec);
	a.altitudeRate = std::max(0.01f, ud.air.verticalSpeed);
	a.landRadiusSq = Square(AirBrakingDistance(m.maxSpeed, a.decRate));

	a.collide = ud.air.collide;
	a.dontLand = ud.air.DontLand();
	a.useSmoothMesh = ud.air.useSmoothMesh;
	a.canSubmerge = ud.air.canSubmerge;
	a.floatOnWater = ud.floatOnWater;

	// CMobileCAI::CalculateCancelDistance (AMoveType::CalcStaticTurnRadius)
	const float turnFrames = float(CIRCLE_DIVS) / std::max(ud.turnRate, 1.0f);
	const float staticTurnRadius = (m.maxSpeedDef * turnFrames) / TWOPI;
	m.cancelDistanceSq = Clamp(Square(staticTurnRadius + float(SQUARE_SIZE << 1)), 1024.0f, 2048.0f);

	if (ud.IsHoveringAirUnit()) {
		HoverAirInit(u);
	} else {
		StrafeAirInit(u);
	}
}

// AMoveType::BrakingDistance
float Sim::AirBrakingDistance(float speed, float rate) const {
	const float time = speed / std::max(rate, 0.001f);
	const float dist = 0.5f * rate * time * time;
	return dist;
}

bool Sim::InBounds(const Vec3& p) const {
	return ((p.x >= 0.0f && p.x <= map_.MaxX()) && (p.z >= 0.0f && p.z <= map_.MaxZ()));
}

// amtGetGroundHeightFuncs[]
float Sim::AirGroundHeight(int func, float x, float z) const {
	switch (func) {
		case 0: return std::max(0.0f, map_.HeightReal(x, z));            // canSubmerge=0 useSmoothMesh=0
		case 1: return map_.HeightReal(x, z);                            // canSubmerge=1 useSmoothMesh=0
		case 2:                                                          // canSubmerge=0 useSmoothMesh=1
		case 3: return smoothGround_.GetHeightAboveWater(x, z);          // canSubmerge=1 useSmoothMesh=1
		case 4: return std::max(smoothGround_.GetHeight(x, z), GetApproximateHeight(x, z));              // HoverAirMoveType::UpdateFlying
		default: return std::max(smoothGround_.GetHeight(x, z), std::max(0.0f, map_.HeightReal(x, z)));  // StrafeAirMoveType::UpdateFlying
	}
}

bool Sim::AirUseSmoothMesh(const Unit& u) const {
	const AirMover& a = u.air;
	if (!a.useSmoothMesh) return false;

	const int cmdID = u.queue.empty() ? CMD_STOP : u.queue.front().id;

	const bool closeGoalPos = (u.mover.goalPos.SqDistance2D(u.pos) < Square(a.landRadiusSq * 2.0f));
	const bool transportCmd = ((cmdID == CMD_LOAD_UNITS) || (cmdID == CMD_UNLOAD_UNIT));
	const bool forceDisable = ((transportCmd && closeGoalPos) || (a.aircraftState != AircraftState::Flying && a.aircraftState != AircraftState::Hovering));

	return !forceDisable;
}

void Sim::AirSetState(Unit& u, AircraftState newState) {
	if (u.def->IsHoveringAirUnit()) {
		HoverAirSetState(u, newState);
	} else {
		StrafeAirSetState(u, newState);
	}
}

// AMoveType / CHoverAirMoveType / CStrafeAirMoveType ::SetMemberValue
bool Sim::SetAirMoveTypeNumber(int unitId, std::string_view key, float v) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->isAir || !(v == v)) return false;
	AirMover& a = u->air;
	const bool hover = u->def->IsHoveringAirUnit();
	if (key == "maxSpeed") {
		const float speed = v / float(GAME_SPEED);
		if (hover) u->mover.maxSpeed = std::max(0.001f, speed); else StrafeAirSetMaxSpeed(*u, speed);
		return true;
	}
	if (key == "maxWantedSpeed") { u->mover.maxWantedSpeed = v / float(GAME_SPEED); return true; }
	if (key == "maneuverLeash" || key == "waterline") return true;   // (nothing reads them of an aircraft here)
	if (key == "wantedHeight") {
		// SetDefaultAltitude
		a.wantedHeight = v;
		a.orgWantedHeight = v;
		return true;
	}
	if (key == "accRate" || (!hover && key == "maxAcc")) { a.accRate = v; return true; }
	if (key == "decRate" || (!hover && key == "maxDec")) { a.decRate = v; return true; }
	if (hover) {
		if (key == "turnRate") { a.turnRate = v; return true; }
		if (key == "altitudeRate") { a.altitudeRate = v; return true; }
		if (key == "currentBank") { a.currentBank = v; return true; }
		if (key == "currentPitch") { a.currentPitch = v; return true; }
		if (key == "maxDrift") { a.maxDrift = v; return true; }
		return false;
	}
	if (key == "maneuverBlockTime") { a.maneuverBlockTime = ToInt(v); return true; }
	if (key == "turnRadius") { a.turnRadius = v; return true; }
	if (key == "maxBank") { a.maxBank = v; return true; }
	if (key == "maxPitch") { a.maxPitch = v; return true; }
	if (key == "maxAileron") { a.maxAileron = v; return true; }
	if (key == "maxElevator") { a.maxElevator = v; return true; }
	if (key == "maxRudder") { a.maxRudder = v; return true; }
	if (key == "attackSafetyDistance") { a.attackSafetyDistance = v; return true; }
	if (key == "myGravity") { a.myGravity = v; return true; }
	return false;
}

bool Sim::SetAirMoveTypeBool(int unitId, std::string_view key, bool v) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->isAir) return false;
	AirMover& a = u->air;
	const bool hover = u->def->IsHoveringAirUnit();
	if (key == "useWantedSpeed[0]" || key == "useWantedSpeed[1]") return true;   // (selected-units AI only)
	if (key == "collide") { a.collide = v; return true; }
	if (key == "useSmoothMesh") { a.useSmoothMesh = v; return true; }
	if (hover) {
		if (key == "dontLand") { HoverAirSetAllowLanding(*u, !v); return true; }
		if (key == "airStrafe") { a.airStrafe = v; return true; }
		if (key == "bankingAllowed") { a.bankingAllowed = v; return true; }
		return false;
	}
	if (key == "loopbackAttack") { a.loopbackAttack = v; return true; }
	return false;
}

// LuaSyncedCtrl::SetUnitCrashing
bool Sim::SetUnitCrashing(int unitId, bool wantCrash) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->isAir) return false;
	const AircraftState before = u->air.aircraftState;
	if (wantCrash && before != AircraftState::Landed) AirSetState(*u, AircraftState::Crashing);
	if (!wantCrash && before == AircraftState::Crashing) AirSetState(*u, AircraftState::Flying);
	return u->air.aircraftState != before;
}

// CUnitScript::SetUnitVal(CRASHING, param)
void Sim::ScriptSetCrashing(Unit& u, bool crash) {
	if (u.isAir) AirSetState(u, crash ? AircraftState::Crashing : AircraftState::Flying);
}

// CSolidObject::SetHeading
void Sim::AirSetHeading(Unit& u, int16_t heading, bool useGroundNormal) {
	u.heading = heading;
	SYNC_SHORT(u.heading, u.id);
	UpdateDirVectors(u, useGroundNormal);
	UpdateMidAndAimPos(u);
}

// CSolidObject::SetHeadingFromDirection: undo the UpdateDirVectors transformation
void Sim::AirSetHeadingFromDirection(Unit& u) {
	Vec3 q(-u.updir.z, 0.0f, u.updir.x);
	float r = 1.0f + u.updir.y;
	const float sqn = q.x * q.x + q.y * q.y + q.z * q.z + r * r;
	if (!(sqn < 1e-12f)) {
		const float inv = ISqrt(sqn);
		q = q * inv;
		r *= inv;
	}
	const Vec3& v = u.frontdir;
	const Vec3 fDir = q * (2.0f * q.Dot(v)) + v * (r * r - q.Dot(q)) + q.Cross(v) * (2.0f * r);
	u.heading = HeadingFromVector(fDir.x, fDir.z);
	SYNC_SHORT(u.heading, u.id);
}

// AAirMoveType::UpdateLanded
void Sim::AirUpdateLanded(Unit& u) {
	// while an aircraft is being built we do not adjust its
	// position, because the builder might be a tall platform
	if (u.beingBuilt) return;

	// when an aircraft transitions to the landed state it
	// is on the ground, but the terrain can be raised (or
	// lowered) later and we do not want to end up hovering
	// in mid-air or sink below it
	// let gravity do the job instead of teleporting
	const float minHeight = AirGroundHeight(int(u.def->air.canSubmerge), u.pos.x, u.pos.z);
	const float curHeight = u.pos.y;
	// mapInfo->map.gravity: elmos per frame squared, negative
	const float gravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);

	if (curHeight > minHeight) {
		if (curHeight > 0.0f) {
			u.speed.y += gravity;
		} else {
			u.speed.y = gravity;
		}
	} else {
		u.speed.y = 0.0f;
	}

	SetUnitVelocityAndSpeed(u, u.speed + AirDragAccelerationVec(u, 0.0f, 0.0f, 0.0f, 0.1f));
	UnitMove(u, Vec3(0.0f, 1.0f, 0.0f) * (std::max(curHeight, minHeight) - u.pos.y));
	UnitMove(u, u.speed);
	// match the terrain normal
	UpdateDirVectors(u, u.onGround);
	UpdateMidAndAimPos(u);
}

// CSolidObject::GetDragAccelerationVec with the densities given
Vec3 Sim::AirDragAccelerationVec(const Unit& u, float atmosphericDensity, float waterDensity, float dragCoeff, float frictionCoeff) const {
	constexpr float STOPPING_SPEED = 0.5f;
	const Vec3& speed = u.speed;

	if (const float perSecSpeed = u.speedLen * float(GAME_SPEED); perSecSpeed < STOPPING_SPEED) return Vec3(-speed.x, -speed.y, -speed.z);

	constexpr float MATERIAL_DENSITY = 8000.0f;
	const float mass = u.mass;
	const float assumedRadius = Cbrt((3.0f * mass) / (4.0f * PI * MATERIAL_DENSITY));
	const float assumedSectionArea = PI * assumedRadius * assumedRadius;

	const auto sign = [](float v) { return float((v > 0.0f) * 2 - 1); };
	const Vec3 speedSignVec(sign(speed.x), sign(speed.y), sign(speed.z));
	const Vec3 dragScaleVec(
		float(u.inAir || u.onGround) * u.dragScales.x * (0.5f * atmosphericDensity * dragCoeff * assumedSectionArea), // air
		float(u.inWater)             * u.dragScales.y * (0.5f * waterDensity * dragCoeff * assumedSectionArea), // water
		float(u.onGround)            * u.dragScales.z * (frictionCoeff * mass)  // ground
	);

	Vec3 d;
	d.x += (speed.x * speed.x * dragScaleVec.x * -speedSignVec.x);
	d.y += (speed.y * speed.y * dragScaleVec.x * -speedSignVec.y);
	d.z += (speed.z * speed.z * dragScaleVec.x * -speedSignVec.z);

	d.x += (speed.x * speed.x * dragScaleVec.y * -speedSignVec.x);
	d.y += (speed.y * speed.y * dragScaleVec.y * -speedSignVec.y);
	d.z += (speed.z * speed.z * dragScaleVec.y * -speedSignVec.z);

	d.x += (Fabs(speed.x) * dragScaleVec.z * -speedSignVec.x);
	d.y += (Fabs(speed.y) * dragScaleVec.z * -speedSignVec.y);
	d.z += (Fabs(speed.z) * dragScaleVec.z * -speedSignVec.z);

	// convert from force
	d = d / mass;

	// limit the acceleration
	d.x = Clamp(d.x, -Fabs(speed.x), Fabs(speed.x));
	d.y = Clamp(d.y, -Fabs(speed.y), Fabs(speed.y));
	d.z = Clamp(d.z, -Fabs(speed.z), Fabs(speed.z));
	return d;
}

// AAirMoveType::LandAt
void Sim::AirLandAt(Unit& u, const Vec3& pos, float distanceSq) {
	AirMover& a = u.air;
	if (distanceSq < 0.0f) distanceSq = Square(AirBrakingDistance(u.mover.maxSpeed, a.decRate));

	if (a.aircraftState != AircraftState::Landing) AirSetState(u, AircraftState::Landing);

	a.landRadiusSq = std::max(distanceSq, Square(std::max(u.radius, 10.0f)));
	a.reservedLandingPos = pos;
	AirBlockAt(u, a.reservedLandingPos);

	a.wantedHeight = a.reservedLandingPos.y - AirGroundHeight(int(u.def->air.canSubmerge), a.reservedLandingPos.x, a.reservedLandingPos.z);
}

// owner->Move(reservedLandingPos, false); owner->Block(); owner->Move(originalPos, false)
void Sim::AirBlockAt(Unit& u, const Vec3& at) {
	const Vec3 originalPos = u.pos;
	UnitMove(u, at - u.pos);
	MobileBlock(u);
	UnitMove(u, originalPos - u.pos);
}

// AAirMoveType::UpdateLandingHeight
void Sim::AirUpdateLandingHeight(Unit& u, float newWantedHeight) {
	AirMover& a = u.air;
	a.wantedHeight = newWantedHeight;
	a.reservedLandingPos.y = a.wantedHeight + AirGroundHeight(int(u.def->air.canSubmerge), a.reservedLandingPos.x, a.reservedLandingPos.z);
}

// AAirMoveType::UpdateLanding
void Sim::AirUpdateLanding(Unit& u) {
	AirMover& a = u.air;
	const Vec3 pos = u.pos;

	const float radius = std::max(u.radius, 10.0f);
	const float radiusSq = radius * radius;
	const float distSq = a.reservedLandingPos.SqDistance(pos);

	const float localAltitude = pos.y - AirGroundHeight(int(u.def->air.canSubmerge), u.pos.x, u.pos.z);

	// (UPSTREAM-SYNC bb3ff7967, 2026.11.06: the landing radius against the 2D distance)
	const float landDistSq = EngineAtLeast(kEngine2026_11_06) ? a.reservedLandingPos.SqDistance2D(pos) : distSq;
	if (distSq <= radiusSq || (landDistSq < a.landRadiusSq && localAltitude < a.wantedHeight + radius)) {
		AirSetState(u, AircraftState::Landed);
		SetUnitVelocityAndSpeed(u, Vec3(0.0f * u.speed.x, 1.0f * u.speed.y, 0.0f * u.speed.z));
	}
}

// AAirMoveType::CheckForCollision
void Sim::AirCheckForCollision(Unit& u) {
	AirMover& a = u.air;
	if (!a.collide) return;

	const Vec3 pos = UnitMidPos(u);
	const Vec3 forward = u.frontdir;

	float dist = 200.0f;

	std::vector<int> found;
	// (CQuadField::GetUnitsExact: spherical)
	QuadSolidsExact(pos + forward * 121.0f, dist, found);

	if (a.lastCollidee >= 0) {
		a.lastCollidee = -1;
		a.collisionState = AirCollisionState::NoUnit;
	}

	// find closest potential collidee
	for (const int id : found) {
		const Unit& unit = units_[size_t(id)];
		if (id == u.id || !unit.def->canFly) continue;

		const Vec3 op = UnitMidPos(unit);
		const Vec3 dif = op - pos;
		const Vec3 forwardDif = forward * (forward.Dot(dif));

		if (forwardDif.SqLength() >= (dist * dist)) continue;

		const Vec3 ortoDif = dif - forwardDif;
		const float frontLength = forwardDif.Length();
		// note: radii are multiplied by two
		const float minOrtoDif = (unit.radius + u.radius) * 2.0f + frontLength * 0.1f + 10.0f;

		if (ortoDif.SqLength() < (minOrtoDif * minOrtoDif)) {
			dist = frontLength;
			a.lastCollidee = id;
		}
	}

	if (a.lastCollidee >= 0) {
		a.collisionState = AirCollisionState::Direct;
		return;
	}

	for (const int id : found) {
		if (id == u.id) continue;
		const Unit& o = units_[size_t(id)];

		if ((UnitMidPos(o) - pos).SqLength() > Square((u.radius + o.radius) * 2.0f)) continue;

		a.lastCollidee = id;
	}

	if (a.lastCollidee >= 0) a.collisionState = AirCollisionState::Nearby;
}

// AAirMoveType::DependentDied (and the strafing movers' own)
void Sim::AirDependentDied(int unitId) {
	for (const int id : active_) {
		Unit& u = units_[size_t(id)];
		if (!u.isAir || u.air.lastCollidee != unitId) continue;
		u.air.lastCollidee = -1;
		u.air.collisionState = AirCollisionState::NoUnit;
	}
}

// ---- AMoveType as the command AIs call it -------------------------------------

void Sim::AirStartMoving(Unit& u, const Vec3& pos, float goalRadius) {
	if (u.def->IsHoveringAirUnit()) {
		HoverAirStartMoving(u, pos, goalRadius);
	} else {
		StrafeAirStartMoving(u, pos, goalRadius);
	}
}

void Sim::AirStopMoving(Unit& u) {
	if (u.def->IsHoveringAirUnit()) {
		HoverAirStopMoving(u);
	} else {
		StrafeAirStopMoving(u);
	}
}

void Sim::AirKeepPointingTo(Unit& u, const Vec3& pos, float distance, bool aggressive) {
	if (u.def->IsHoveringAirUnit()) {
		HoverAirKeepPointingTo(u, pos, distance, aggressive);
	} else {
		StrafeAirKeepPointingTo(u, pos, distance, aggressive);
	}
}

// AMoveType::IsMovingTowards
bool Sim::AirIsMovingTowards(const Unit& u, const Vec3& pos) const {
	return (pos.Equals(u.mover.goalPos) && u.mover.progress == MoveProgress::Active);
}

// AMoveType::GetGoalRadius
float Sim::AirGetGoalRadius(const Unit& u) const {
	return u.def->IsHoveringAirUnit() ? float(SQUARE_SIZE * SQUARE_SIZE) : StrafeAirGetGoalRadius(u);
}

// CMobileCAI::ExecuteMove
void Sim::AirExecuteMove(Unit& u) {
	const Command c = u.queue.front();
	const Vec3 cmdPos = c.Pos();

	const float sqGoalDist = cmdPos.SqDistance2D(u.pos);

	// this check is important to process failed orders properly
	// NB: only works if the *non-extended* goal radius is passed
	if (!AirIsMovingTowards(u, cmdPos)) SetGoal(u, cmdPos, float(SQUARE_SIZE));

	// compare against the moveType's own (possibly extended)
	// goal radius to determine if we can finish the command
	// (AMoveType::IsAtGoal: never for aircraft)
	if (sqGoalDist < Square(AirGetGoalRadius(u))) {
		if (!HasMoreMoveCommands(u)) StopMove(u);

		FinishCommand(u);
		return;
	}

	if (u.mover.progress == MoveProgress::Failed) {
		StopMoveAndFinishCommand(u);
		return;
	}

	// bypass cancel-distance check for internal (BUGGER_OFF) move commands
	// (not for internal CMD_FIGHT's created by ExecutePatrol; these should
	// get cancelled like regular user fight-commands)
	if (sqGoalDist >= u.mover.cancelDistanceSq || (c.IsInternalOrder() && !c.IsAttackCommand()) || !HasMoreMoveCommands(u)) return;

	// fallback
	FinishCommand(u);
}

// CMobileCAI::GiveCommandReal: the orders only aircraft have. True when the
// order was one of them (and is done with).
bool Sim::AirStateCommand(Unit& u, const Command& c) {
	if (!u.isAir) return false;
	if (c.id == CMD_AUTOREPAIRLEVEL) return true;   // (repairBelowHealth: nothing reads it in this engine)
	if (c.id != CMD_IDLEMODE) return false;
	if (c.numParams == 0) return true;

	// toggle between the "land" and "fly" idle-modes
	u.air.autoLand = (ToInt(c.params[0]) == 1);

	if (!u.beingBuilt) {
		if (!u.air.autoLand) {
			if (u.def->IsHoveringAirUnit()) HoverAirTakeoff(u); else StrafeAirTakeoff(u);
		} else {
			if (u.def->IsHoveringAirUnit()) HoverAirLand(u); else StrafeAirLand(u);
		}
	}
	return true;
}

// moveType->SlowUpdate()
void Sim::AirSlowUpdate(Unit& u) {
	if (u.scriptMoveCtrl) return;
	if (u.def->IsHoveringAirUnit()) {
		HoverAirUpdateMoveRate(u);
	} else {
		StrafeAirSlowUpdate(u);
	}
	// AMoveType::SlowUpdate
	UpdateGroundBlockMap(u);
}

void Sim::HashAir(const Unit& u, StateSink& sink) const {
	const AirMover& a = u.air;
	sink.Put(int(a.aircraftState) | (int(a.collisionState) << 4) | (int(a.flyState) << 8) | (int(a.collide) << 12) | (int(a.autoLand) << 13)
	    | (int(a.dontLand) << 14) | (int(a.useSmoothMesh) << 15) | (int(a.bankingAllowed) << 16) | (int(a.airStrafe) << 17)
	    | (int(a.wantToStop) << 18) | (int(a.forceHeading) << 19) | (int(a.useHeading) << 20) | (int(u.onTempHoldFire) << 21) | (int(u.useAirLos) << 22)
	    | (int(u.crashing) << 23) | (int(u.solidObjects) << 24));
	sink.Put(a.lastCollidee,
	         a.oldGoalPos, a.reservedLandingPos,
	         a.landRadiusSq, a.wantedHeight, a.orgWantedHeight, a.accRate, a.decRate, a.altitudeRate,
	         a.goalDistance, a.currentBank, a.currentPitch, a.turnRate, a.maxDrift,
	         a.wantedSpeed, a.deltaSpeed, a.circlingPos, a.randomWind,
	         a.wantedHeading, a.forcedHeading, a.waitCounter, a.lastMoveRate,
	         u.rightdir, u.updir, u.speedLen,
	         a.maneuverBlockTime, a.maneuverState, a.maneuverSubState, int(a.loopbackAttack) | (int(a.isFighter) << 1));
	for (const float v : {a.wingDrag, a.wingAngle, a.invDrag, a.crashDrag, a.frontToSpeed, a.speedToFront, a.myGravity, a.maxBank, a.maxPitch,
	                      a.turnRadius, a.maxAileron, a.maxElevator, a.maxRudder, a.attackSafetyDistance, a.crashAileron, a.crashElevator,
	                      a.crashRudder, a.lastRudderPos[0], a.lastRudderPos[1], a.lastElevatorPos[0], a.lastElevatorPos[1], a.lastAileronPos[0],
	                      a.lastAileronPos[1]}) sink.Put(v);
	sink.Put(a.targetAge, a.lastPC1, a.lastPC2);
}

// The rest of CUnit::SetNeutral (FilterListeners: whoever has the unit as its
// current target; BAR's unit_crashing_aircraft makes a falling aircraft
// neutral) with CCommandAI::StopAttackingTargetIf.
void Sim::StopAttackersOf(int unitId) {
	for (const int id : active_) {
		Unit& o = units_[size_t(id)];
		if (o.ws.curTarget.type != WeaponTarget::Unit || o.ws.curTarget.unitId != unitId) continue;

		UnitDropCurrentAttackTargetInternal(o);
		StopAttackingTargetIf(o, [unitId](const Command& c) {
			return c.numParams == 1 && (c.id == CMD_FIGHT || c.id == CMD_ATTACK) && ToInt(c.params[0]) == unitId;
		});
	}
}

// CCommandAI::StopAttackingTargetIf: the matching attack orders leave the queue; from 2026.09.03
// (UPSTREAM-SYNC b6a618f3f) the execution state is reset when the front order was one of them,
// so that the next order starts fresh
void Sim::StopAttackingTargetIf(Unit& u, const std::function<bool(const Command&)>& removeCmd) {
	const bool frontRemoved = !u.queue.empty() && removeCmd(u.queue.front());
	u.queue.erase(std::remove_if(u.queue.begin(), u.queue.end(), removeCmd), u.queue.end());
	if (frontRemoved && EngineAtLeast(kEngine2026_09_03)) {
		u.cai.inCommand = CMD_STOP;
		u.cai.targetDied = false;
		u.cai.orderTarget = -1;   // SetOrderTarget(nullptr)
	}
}

}  // namespace barsim
