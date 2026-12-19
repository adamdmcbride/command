// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CStrafeAirMoveType, function by function (Sim/MoveTypes/StrafeAirMoveType.cpp):
// fighters, bombers, scouts. As there, conditions are multiplied in as floats
// and every vector expression keeps Recoil's order; float4 `speed` is
// (Unit::speed, Unit::speedLen) and SetVelocity leaves the length alone.
#include "barsim/sim.h"

#include <algorithm>
#include <cmath>

namespace barsim {

namespace {

const Vec3 UpVector(0.0f, 1.0f, 0.0f);

enum { MANEUVER_FLY_STRAIGHT = 0, MANEUVER_IMMELMAN = 1, MANEUVER_IMMELMAN_INV = 2 };

bool IsZero(const Vec3& v) { return v.Equals(Vec3()); }
float B(bool b) { return b ? 1.0f : 0.0f; }

float TurnRadius(const float rawRadius, const float rawSpeed) { return (std::min(1000.0f, rawRadius * rawSpeed)); }

float GetRudderDeflection(const Vec3& pos, float spdW, float groundHeight, float wantedHeight, float maxRudder, float goalDotRight,
                          float goalDotFront, bool isAttacking) {
	float rudder = 0.0f;

	const float minGroundHeight = std::min(groundHeight + 15.0f, wantedHeight) * (1.0f + B(isAttacking));
	const float maxRudderSpeedf = std::max(0.01f, maxRudder * spdW * (1.0f + B(isAttacking)));

	const float minHeightMult = B(pos.y >= minGroundHeight);

	rudder -= (1.0f * minHeightMult * B(goalDotRight < -maxRudderSpeedf)                   );
	rudder += (1.0f * minHeightMult * B(goalDotRight >  maxRudderSpeedf)                   );
	rudder += (1.0f * minHeightMult * (goalDotRight /  maxRudderSpeedf) * B(rudder == 0.0f));
	// we have to choose a direction in case our target is almost straight behind us
	rudder += (1.0f * minHeightMult * ((goalDotRight < 0.0f)? -0.01f: 0.01f) * B(Fabs(rudder) < 0.01f && goalDotFront < 0.0f));

	return rudder;
}

float GetAileronDeflection(const Vec3& pos, const Vec3& spd, float spdW, const Vec3& rightdir, const Vec3& updir, const Vec3& frontdir,
                           float groundHeight, float wantedHeight, float maxAileron, float maxBank, float goalDotRight, bool isAttacking) {
	float aileron = 0.0f;

	// ailerons function less effectively at low (forward) speed
	const float maxAileronSpeedf  = std::max(0.01f, maxAileron * spdW);
	const float maxAileronSpeedf2 = std::max(0.01f, maxAileronSpeedf * 4.0f);

	if (isAttacking) {
		const float minPredictedHeight = pos.y + spd.y * 60.0f * Fabs(frontdir.y) + std::min(0.0f, updir.y * 1.0f) * float(GAME_SPEED * 5);
		const float maxPredictedHeight = groundHeight + 60.0f + Fabs(rightdir.y) * float(GAME_SPEED * 5);

		const float minSpeedMult = B(spdW > 0.45f && minPredictedHeight > maxPredictedHeight);
		const float  goalBankDif = goalDotRight + rightdir.y * 0.2f;

		aileron += (1.0f * (       minSpeedMult) * B(goalBankDif >  maxAileronSpeedf2)                    );
		aileron -= (1.0f * (       minSpeedMult) * B(goalBankDif < -maxAileronSpeedf2)                    );
		aileron += (1.0f * (       minSpeedMult) * (goalBankDif /  maxAileronSpeedf2) * B(aileron == 0.0f));

		aileron += (1.0f * (1.0f - minSpeedMult) *                      B(rightdir.y > 0.0f) * B(rightdir.y >  maxAileronSpeedf || frontdir.y < -0.7f));
		aileron += (1.0f * (1.0f - minSpeedMult) * B(aileron == 0.0f) * B(rightdir.y > 0.0f) * (rightdir.y /  maxAileronSpeedf                      ));

		aileron -= (1.0f * (1.0f - minSpeedMult) *                      B(rightdir.y < 0.0f) * B(rightdir.y < -maxAileronSpeedf || frontdir.y < -0.7f));
		aileron += (1.0f * (1.0f - minSpeedMult) * B(aileron == 0.0f) * B(rightdir.y < 0.0f) * (rightdir.y /  maxAileronSpeedf                      ));
	} else {
		const float minPredictedHeight = pos.y + spd.y * 10.0f;
		const float maxPredictedHeight = groundHeight + wantedHeight * 0.6f;

		const float  absRightDirY = Fabs(rightdir.y);
		const float  goalBankDif  = goalDotRight + rightdir.y * 0.5f;

		const float   relBankMult = B(absRightDirY < maxBank && maxAileronSpeedf2 > 0.0f);
		const float  minSpeedMult = B(spdW > 1.5f && minPredictedHeight > maxPredictedHeight);

		const float clampedBank = 1.0f;

		aileron -= (clampedBank * minSpeedMult * B(goalBankDif < -maxAileronSpeedf2 && rightdir.y <  maxBank));
		aileron += (clampedBank * minSpeedMult * B(goalBankDif >  maxAileronSpeedf2 && rightdir.y > -maxBank));

		/// NB: these ignore maxBank
		aileron += (1.0f * minSpeedMult * B(aileron == 0.0f) * (       relBankMult) * (goalBankDif / maxAileronSpeedf2));
		aileron -= (1.0f * minSpeedMult * B(aileron == 0.0f) * (1.0f - relBankMult) * B(rightdir.y < 0.0f && goalBankDif < 0.0f));
		aileron += (1.0f * minSpeedMult * B(aileron == 0.0f) * (1.0f - relBankMult) * B(rightdir.y > 0.0f && goalBankDif > 0.0f));

		// if right wing too high, roll right (cw)
		// if right wing too low, roll left (ccw)
		aileron += std::copysign(1.0f, rightdir.y) * (1.0f - minSpeedMult) * B(absRightDirY > maxAileronSpeedf);
	}

	return aileron;
}

}  // namespace

// GetElevatorDeflection; the collidee is always the owner itself (every caller
// leaves avoidCollision off)
float Sim::StrafeElevatorDeflection(const Unit& u, const Vec3& goalDir, float groundHeight, float wantedHeight, bool isAttacking) const {
	const AirMover& a = u.air;
	const Vec3& pos = u.pos;
	const Vec3& spd = u.speed;
	const float spdW = u.speedLen;
	const Vec3& updir = u.updir;
	const Vec3& frontdir = u.frontdir;
	const float maxElevator = a.maxElevator;
	const float maxPitch = a.maxPitch;

	float elevator = 0.0f;

	const float upside = B(updir.y >= -0.3f) * 2.0f - 1.0f;
	const float speedMult = B(spdW >= 1.5f);

	const float posHeight = std::max(0.0f, map_.HeightReal(pos.x + spd.x * 40.0f, pos.z + spd.z * 40.0f));

	if (isAttacking) {
		elevator += (upside * (1.0f - speedMult) * B(frontdir.y < (-maxElevator * spdW)));
		elevator -= (upside * (1.0f - speedMult) * B(frontdir.y > ( maxElevator * spdW)));

		const float difHeight = std::max(posHeight, groundHeight) + 60 - pos.y - frontdir.y * spdW * 20.0f;
		const float  goalDotY = goalDir.Dot(updir);

		const float maxElevatorSpeedf  = std::max(0.01f, maxElevator       * spdW        );
		const float maxElevatorSpeedf2 = std::max(0.01f, maxElevatorSpeedf * spdW * 20.0f);

		const float zdirMult = B(frontdir.Dot(u.pos + u.speed * 20.0f - pos - spd * 20.0f) < 0.0f);

		float minPitch = 0.0f;

		minPitch -= (1.0f * speedMult *                       B(difHeight < -maxElevatorSpeedf2));
		minPitch += (1.0f * speedMult *                       B(difHeight >  maxElevatorSpeedf2));
		minPitch += (1.0f * speedMult * B(minPitch == 0.0f) * (difHeight /  maxElevatorSpeedf2));

		elevator -= (1.0f * speedMult *                       B(goalDotY < -maxElevatorSpeedf) * 1.0f * (1.0f - zdirMult));
		elevator += (1.0f * speedMult *                       B(goalDotY >  maxElevatorSpeedf) * 1.0f * (1.0f - zdirMult));
		elevator += (1.0f * speedMult * B(elevator == 0.0f) * (goalDotY /  maxElevatorSpeedf) * 1.0f * (1.0f - zdirMult));

		elevator = Mix(elevator, minPitch * upside, B((elevator * upside) < minPitch && spdW >= 1.5f));
	} else {
		{
			const float maxElevatorSpeedf = std::max(0.001f, maxElevator * 20.0f * spdW * spdW);

			const float difHeight = std::max(groundHeight, posHeight) + wantedHeight - pos.y - (frontdir.y * spdW * 20.0f);

			const float absFrontDirY = Fabs(frontdir.y);
			const float clampedPitch = 1.0f;

			elevator -= (clampedPitch * B(spdW > 0.8f) * B(difHeight < -maxElevatorSpeedf && frontdir.y  > -maxPitch));
			elevator += (clampedPitch * B(spdW > 0.8f) * B(difHeight >  maxElevatorSpeedf && frontdir.y  <  maxPitch));

			elevator += (1.0f * B(elevator == 0.0f) * B(spdW > 0.8f) * (difHeight / maxElevatorSpeedf) * B(absFrontDirY < maxPitch));
		}

		elevator += (1.0f * B(spdW < 0.8f) * B(frontdir.y < -0.10f));
		elevator -= (1.0f * B(spdW < 0.8f) * B(frontdir.y >  0.15f));
	}

	return elevator;
}

// GetControlSurfaceAngles: yaw (rudder), pitch (elevator), roll (aileron)
Vec3 Sim::StrafeControlSurfaceAngles(const Unit& u, const Vec3& goalDir, const Vec3& yprInputLocks, float groundHeight, float wantedHeight,
                                     float goalDotRight, float goalDotFront, bool isAttacking) const {
	const AirMover& a = u.air;
	Vec3 ctrl;
	ctrl.x = (yprInputLocks.x != 0.0f) ? GetRudderDeflection(u.pos, u.speedLen, groundHeight, wantedHeight, a.maxRudder, goalDotRight, goalDotFront, isAttacking) : 0.0f;
	ctrl.y = (yprInputLocks.y != 0.0f) ? StrafeElevatorDeflection(u, goalDir, groundHeight, wantedHeight, isAttacking) : 0.0f;
	ctrl.z = (yprInputLocks.z != 0.0f) ? GetAileronDeflection(u.pos, u.speed, u.speedLen, u.rightdir, u.updir, u.frontdir, groundHeight, wantedHeight,
	                                                          a.maxAileron, a.maxBank, goalDotRight, isAttacking) : 0.0f;

	const Vec3 prv0(a.lastRudderPos[0], a.lastElevatorPos[0], a.lastAileronPos[0]);
	const Vec3 prv1(a.lastRudderPos[1], a.lastElevatorPos[1], a.lastAileronPos[1]);
	// let the previous control angles have some authority
	return (ctrl * 0.6f + prv0 * 0.3f + prv1 * 0.1f);
}

// CStrafeAirMoveType::CStrafeAirMoveType
void Sim::StrafeAirInit(Unit& u) {
	AirMover& a = u.air;
	const UnitDef& ud = *u.def;
	a.maneuverBlockTime = GAME_SPEED * 3;

	// UnitDef::IsFighterAirUnit: has a first weapon that is no bomb or air torpedo
	a.isFighter = AirIsFighter(u);
	a.loopbackAttack = ud.air.canLoopbackAttack && a.isFighter;

	// (wingDrag keeps CStrafeAirMoveType's default: the constructor does not read the definition's)
	a.wingAngle = ud.air.wingAngle;
	a.crashDrag = 1.0f - ud.air.crashDrag;

	a.frontToSpeed = ud.air.frontToSpeed;
	a.speedToFront = ud.air.speedToFront;
	a.myGravity = Fabs(ud.air.myGravity);

	a.maxBank = ud.air.maxBank;
	a.maxPitch = ud.air.maxPitch;
	a.turnRadius = ud.air.turnRadius;

	a.wantedHeight = (ud.air.wantedHeight * 1.5f) + ((rng_.NextFloat() - 0.3f) * 15.0f * (a.isFighter ? 2.0f : 1.0f));

	a.orgWantedHeight = a.wantedHeight;

	a.maxAileron = ud.air.maxAileron;
	a.maxElevator = ud.air.maxElevator;
	a.maxRudder = ud.air.maxRudder;
	a.attackSafetyDistance = 0.0f;

	a.maxRudder   *= (0.99f + rng_.NextFloat() * 0.02f);
	a.maxElevator *= (0.99f + rng_.NextFloat() * 0.02f);
	a.maxAileron  *= (0.99f + rng_.NextFloat() * 0.02f);
	a.accRate     *= (0.99f + rng_.NextFloat() * 0.02f);

	// magic constant ensures the same (0.25) average as urand() * urand()
	a.crashAileron   = 1.0f - Square(rng_.NextFloat() * 0.8660254037844386f);
	a.crashAileron  *= ((rng_.NextInt(2) == 1) ? -1.0f : 1.0f);
	a.crashElevator  = rng_.NextFloat();
	a.crashRudder    = rng_.NextFloat() - 0.5f;

	StrafeAirSetMaxSpeed(u, u.mover.maxSpeedDef);
	// CAirCAI::CAirCAI
	u.mover.cancelDistanceSq = 16000.0f;
}

void Sim::StrafeAirSetMaxSpeed(Unit& u, float speed) {
	AirMover& a = u.air;
	u.mover.maxSpeed = speed;

	if (a.accRate != 0.0f && u.mover.maxSpeed != 0.0f) {
		// meant to set the drag such that the maxspeed becomes what it should be
		float drag = 1.0f / (u.mover.maxSpeed * 1.1f / a.accRate);
		drag -= (a.wingAngle * a.wingAngle * a.wingDrag);
		drag = std::min(1.0f, std::max(0.0f, drag));
		a.invDrag = 1.0f - drag;
	}
}

// CStrafeAirMoveType::BrakingDistance
float Sim::StrafeAirBrakingDistance(const Unit& u, float speed, float rate) const {
	const float d = rate;
	const float r = u.air.invDrag;

	const int n = ToInt(std::floor(LibmLog(d / (d - speed * (r - 1))) / LibmLog(r)));
	const float r_n = LibmPow(r, float(n));

	return speed * r * (r_n - 1) / (r - 1) - d * (r * (r_n - 1) / (r - 1) - float(n)) / (r - 1);
}

void Sim::StrafeAirUpdate(Unit& u) {
	AirMover& a = u.air;
	const int unitId = u.id;
	const Vec3 lastPos = u.pos;
	const Vec3 lastSpd = u.speed;
	const float lastSpdW = u.speedLen;

	// AAirMoveType::Update
	if (a.useHeading) {
		StrafeAirSetState(u, AircraftState::Takeoff);
		a.useHeading = false;
	}

	// need to additionally check that we are not crashing,
	// otherwise we might fall through the map when stunned
	// (the kill-on-impact code is not reached in that case)
	if ((u.stunned && !u.crashing) || u.beingBuilt) {
		StrafeAirUpdateAirPhysics(u, 0.0f * a.lastRudderPos[0], a.lastElevatorPos[0], a.lastAileronPos[0], 0.0f, Vec3());
		StrafeAirHandleCollisions(u, a.collide && !u.beingBuilt && (a.aircraftState != AircraftState::Takeoff));
		return;
	}

	if (a.aircraftState != AircraftState::Crashing && u.dc.active && StrafeAirDirectControl(u)) return;

	switch (a.aircraftState) {
		case AircraftState::Flying: {
			const bool isAttacking = (!u.queue.empty() && u.queue.front().id == CMD_ATTACK);
			const WeaponTarget& curTarget = u.ws.curTarget;
			const Unit* curUnit = (curTarget.type == WeaponTarget::Unit) ? GetUnit(curTarget.unitId) : nullptr;
			const bool keepAttacking = ((curUnit != nullptr && !curUnit->isDead) || curTarget.type == WeaponTarget::Pos);

			if (isAttacking && keepAttacking) {
				Vec3& goalPos = u.mover.goalPos;
				// SetGoal
				if (curTarget.type == WeaponTarget::Unit) goalPos = curUnit->pos;
				if (curTarget.type == WeaponTarget::Pos) goalPos = curTarget.groundPos;

				const bool goalInFront = ((goalPos - lastPos).Dot(u.frontdir) > 0.0f);
				const bool goalInRange = (goalPos.SqDistance(lastPos) < Square(u.ws.maxRange * 4.0f));

				// NOTE: UpdateAttack changes goalPos
				if (a.maneuverState != MANEUVER_FLY_STRAIGHT) {
					StrafeAirUpdateManeuver(u);
				} else if (goalInFront && goalInRange) {
					StrafeAirUpdateAttack(u);
				} else {
					if (StrafeAirUpdateFlying(u, a.wantedHeight, 1.0f) && !goalInFront && a.loopbackAttack) {
						// once yaw and roll are unblocked, semi-randomly decide to turn or loop
						const float groundDist = std::max(0.0f, map_.HeightReal(u.pos.x, u.pos.z)) - lastPos.y;

						// SelectLoopBackManeuver
						a.maneuverState = MANEUVER_FLY_STRAIGHT;
						// do not start looping if already banked
						if (!(Fabs(u.rightdir.y) > 0.05f)) {
							if (groundDist > TurnRadius(a.turnRadius, lastSpdW)) {
								if (Fabs(u.frontdir.y) <= 0.2f && rng_.NextFloat() > 0.3f) a.maneuverState = MANEUVER_IMMELMAN_INV;
							} else {
								if (u.frontdir.y > -0.2f && rng_.NextFloat() > 0.7f) a.maneuverState = MANEUVER_IMMELMAN;
							}
						}
						if (a.maneuverState == MANEUVER_IMMELMAN_INV) a.maneuverSubState = 0;
					}
				}
			} else {
				StrafeAirUpdateFlying(u, a.wantedHeight, 1.0f);
			}
		} break;
		case AircraftState::Landed:
			AirUpdateLanded(u);
			break;
		case AircraftState::Landing:
			StrafeAirUpdateLanding(u);
			break;
		case AircraftState::Crashing: {
			// NOTE: the crashing-state can only be set (and unset) by scripts
			if (StrafeAirUpdateAirPhysics(u, a.crashRudder, a.crashElevator, a.crashAileron, 0.0f, u.frontdir)
					|| (std::max(0.0f, map_.HeightReal(u.pos.x, u.pos.z)) + 5.0f + u.radius) > u.pos.y) {
				KillUnitInternal(u, nullptr, true, false, -DAMAGE_AIRCRAFT_CRASHED);
			}
			// (the crash trail is not synced)
		} break;
		case AircraftState::Takeoff:
			StrafeAirUpdateTakeOff(u);
			break;
		default:
			break;
	}

	if (CUnitScript* script = scripts_.GetScript(unitId)) {
		if (IsZero(lastSpd) && !IsZero(u.speed)) script->StartMoving(false);
		if (!IsZero(lastSpd) && IsZero(u.speed)) script->StopMoving();
	}

	StrafeAirHandleCollisions(u, a.collide && !u.beingBuilt && (a.aircraftState != AircraftState::Takeoff));
}

void Sim::StrafeAirHandleCollisions(Unit& u, bool checkCollisions) {
	if (u.pos.Equals(u.mover.oldPos)) return;

	u.mover.oldPos = u.pos;

	bool hitBuilding = false;

	// check for collisions if not being built or not taking off
	if (checkCollisions) {
		// copy on purpose, since the below can call Lua
		std::vector<int> found;
		// (CQuadField::GetUnitsExact: spherical)
		QuadSolidsExact(u.pos, u.radius + 6, found);

		for (const int id : found) {
			Unit* other = Find(id);
			if (other == nullptr) continue;
			Unit& unit = *other;

			const bool unloadingUnit  = (unit.tr.unloadingTransportId == u.id);
			const bool unloadingOwner = (u.tr.unloadingTransportId == unit.id);
			const bool   loadingUnit  = (unit.id == u.tr.loadingTransportId);
			const bool   loadingOwner = (u.id == unit.tr.loadingTransportId);

			if (unloadingUnit) unit.tr.unloadingTransportId = -1;
			if (unloadingOwner) u.tr.unloadingTransportId = -1;

			if (loadingUnit || loadingOwner || unit.id == u.tr.transporterId || unit.tr.transporterId >= 0) continue;

			const float sqDist = (u.pos - unit.pos).SqLength();
			const float totRad = u.radius + unit.radius;

			if (sqDist <= 0.1f || sqDist >= (totRad * totRad)) continue;

			if (unloadingUnit) {
				unit.tr.unloadingTransportId = u.id;
				continue;
			}

			if (unloadingOwner) {
				u.tr.unloadingTransportId = unit.id;
				continue;
			}

			const float dist = Sqrt(sqDist);
			const Vec3 dif = (u.pos - unit.pos).Normalized();
			const float damage = ((unit.speed - u.speed) * 0.1f).SqLength();

			if (unit.immobile) {
				UnitMove(u, -dif * (dist - totRad));
				u.speed = u.speed * 0.99f;

				// (modInfo.allowUnitCollisionDamage: on in BAR)
				DoDamage(u, DamageArray(damage), Vec3(), nullptr, -DAMAGE_COLLISION_OBJECT, -1);
				DoDamage(unit, DamageArray(damage), Vec3(), nullptr, -DAMAGE_COLLISION_OBJECT, -1);

				hitBuilding = true;
			} else {
				const float part = u.mass / (u.mass + unit.mass);

				UnitMove(u, -dif * (dist - totRad) * (1 - part));
				u.speed = u.speed * 0.99f;

				if (!unit.scriptMoveCtrl) UnitMove(unit, dif * (dist - totRad) * (part));

				DoDamage(u, DamageArray(damage), Vec3(), nullptr, -DAMAGE_COLLISION_OBJECT, -1);
				DoDamage(unit, DamageArray(damage), Vec3(), nullptr, -DAMAGE_COLLISION_OBJECT, -1);
			}
		}

		// update speed.w
		u.speedLen = u.speed.Length();
	}

	if (hitBuilding && u.crashing) {
		// if crashing and we hit a building, die right now
		// rather than waiting until we are close enough to
		// the ground
		KillUnitInternal(u, nullptr, true, false, -DAMAGE_AIRCRAFT_CRASHED);
		return;
	}

	if (u.pos.x < 0.0f) {
		UnitMove(u, Vec3(1.0f, 0.0f, 0.0f) * 1.5f);
	} else if (u.pos.x > map_.MaxX()) {
		UnitMove(u, Vec3(-1.0f, -0.0f, -0.0f) * 1.5f);
	}

	if (u.pos.z < 0.0f) {
		UnitMove(u, Vec3(0.0f, 0.0f, 1.0f) * 1.5f);
	} else if (u.pos.z > map_.MaxZ()) {
		UnitMove(u, Vec3(-0.0f, -0.0f, -1.0f) * 1.5f);
	}
}

// (AMoveType::SlowUpdate only)
void Sim::StrafeAirSlowUpdate(Unit&) {}

void Sim::StrafeAirUpdateManeuver(Unit& u) {
	AirMover& a = u.air;
	const float speedf = u.speedLen;

	switch (a.maneuverState) {
		case MANEUVER_IMMELMAN: {
			float aileron = 0.0f;
			const float elevator = 1.0f * B(Fabs(u.rightdir.y) < a.maxAileron * 3.0f * speedf || u.updir.y < 0.0f);

			aileron += (1.0f * B(u.updir.y > 0.0f) * B(u.rightdir.y >  a.maxAileron * speedf));
			aileron -= (1.0f * B(u.updir.y > 0.0f) * B(u.rightdir.y < -a.maxAileron * speedf));

			StrafeAirUpdateAirPhysics(u, 0.0f, elevator, aileron, 1.0f, u.frontdir);

			if ((u.updir.y < 0.0f && u.frontdir.y < 0.0f) || speedf < 0.8f) a.maneuverState = MANEUVER_FLY_STRAIGHT;

			// [?] some seem to report that the "unlimited altitude" thing is because of these maneuvers
			if ((u.pos.y - GetApproximateHeight(u.pos.x, u.pos.z)) > (a.wantedHeight * 4.0f)) a.maneuverState = MANEUVER_FLY_STRAIGHT;
		} break;

		case MANEUVER_IMMELMAN_INV: {
			// inverted Immelman
			float aileron = 0.0f;
			float elevator = 0.0f;

			aileron -= (1.0f * B(a.maneuverSubState == 0) * B(u.rightdir.y >= 0.0f));
			aileron += (1.0f * B(a.maneuverSubState == 0) * B(u.rightdir.y <  0.0f));

			if (u.frontdir.y < -0.7f) a.maneuverSubState = 1;
			if (a.maneuverSubState == 1 || u.updir.y < 0.0f) elevator = 1.0f;

			StrafeAirUpdateAirPhysics(u, 0.0f, elevator, aileron, 1.0f, u.frontdir);

			if ((u.updir.y > 0.0f && u.frontdir.y > 0.0f && a.maneuverSubState == 1) || speedf < 0.2f) a.maneuverState = MANEUVER_FLY_STRAIGHT;
		} break;

		default: {
			StrafeAirUpdateAirPhysics(u, 0.0f, 0.0f, 0.0f, 1.0f, u.frontdir);
			a.maneuverState = MANEUVER_FLY_STRAIGHT;
		} break;
	}
}

void Sim::StrafeAirUpdateAttack(Unit& u) {
	AirMover& a = u.air;
	if (!a.isFighter) {
		StrafeAirUpdateFlying(u, a.wantedHeight, 1.0f);
		return;
	}

	const Vec3& pos = u.pos;

	if (u.speedLen < 0.01f) {
		StrafeAirUpdateAirPhysics(u, 0.0f, 0.0f, 0.0f, 1.0f, u.frontdir);
		return;
	}

	if (((frame_ + u.id) & 3) == 0) AirCheckForCollision(u);

	Vec3& goalPos = u.mover.goalPos;
	const Vec3 difGoalPos = (goalPos - a.oldGoalPos) * float(SQUARE_SIZE);

	a.oldGoalPos = goalPos;
	goalPos += difGoalPos;

	const float gHeightAW = std::max(0.0f, map_.HeightReal(pos.x, pos.z));
	// float3::distance
	const Vec3 dv = pos - goalPos;
	const float goalDist = Sqrt(dv.x * dv.x + dv.y * dv.y + dv.z * dv.z);
	const Vec3 goalDir = (goalDist > 0.0f) ? (goalPos - pos) / goalDist : Vec3();

	// if goal too close, stop dive and resume flying at normal desired height
	// to avoid colliding with target, evade blast, friendly and enemy fire, etc.
	if (goalDist < a.attackSafetyDistance) {
		StrafeAirUpdateFlying(u, a.wantedHeight, 1.0f);
		return;
	}

	float goalDotRight = goalDir.Dot(u.rightdir.Normalized2D());

	const float goalDotFront   = goalDir.Dot(u.frontdir);
	const float goalDotFront01 = goalDotFront * 0.5f + 0.501f; // [0,1]

	if (goalDotFront01 != 0.0f) goalDotRight /= goalDotFront01;

	const Vec3 cur = StrafeControlSurfaceAngles(u, goalDir, Vec3(1.0f, 1.0f, 1.0f), gHeightAW, a.wantedHeight, goalDotRight, goalDotFront, true);

	const Unit* attackee = (u.ws.curTarget.type == WeaponTarget::Unit) ? GetUnit(u.ws.curTarget.unitId) : nullptr;

	// limit thrust when in range of (air) target and directly behind it
	const float  rangeLim = goalDist / u.ws.maxRange;
	const float  angleLim = 1.0f - goalDotFront * 0.7f;
	const float thrustLim = ((attackee == nullptr) || attackee->def->IsMobileGround()) ? 1.0f : std::min(1.0f, rangeLim + angleLim);

	StrafeAirUpdateAirPhysics(u, cur.x, cur.y, cur.z, thrustLim, u.frontdir);
}

bool Sim::StrafeAirUpdateFlying(Unit& u, float wantedHeight, float wantedThrottle) {
	AirMover& a = u.air;
	const Vec3& pos = u.pos;

	// NOTE:
	//   turnRadius is often way too small, but cannot calculate one
	//   because we have no turnRate (and unitDef->turnRate can be 0)
	//   --> would lead to infinite circling without adjusting goal
	const Vec3 goalVec = u.mover.goalPos - pos;

	const float goalDist2D = std::max(0.001f, goalVec.Length2D());

	const Vec3 goalDir2D = goalVec / goalDist2D;

	const Vec3 rightDir2D = u.rightdir.Normalized2D();

	if (((frame_ + u.id) & 3) == 0) AirCheckForCollision(u);

	// RHS is needed for moving targets (when called by UpdateAttack)
	// yaw and roll have to be unconditionally unblocked after a certain
	// time or aircraft can fly straight forever e.g. if their target is
	// another chasing aircraft
	const bool allowUnlockYawRoll = (goalDist2D >= TurnRadius(a.turnRadius, u.speedLen) || goalVec.Dot(u.frontdir) > 0.0f);
	const bool forceUnlockYawRoll = ((frame_ - u.ws.lastFireWeapon) >= a.maneuverBlockTime);

	// do not check if the plane can be submerged here,
	// since it'll cause ground collisions later on (?)
	const float groundHeight = AirGroundHeight(5 * int(AirUseSmoothMesh(u)), pos.x, pos.z);

	// If goal-distance is half turn radius then turn if
	// goal-position is not in front within a ~45 degree
	// arc.
	// If goal-position is behind us and goal-distance is
	// less than our turning radius, turn the other way.
	// These conditions prevent becoming stuck in a small
	// circle around goal-position.
	const float nearGoal = B((goalDist2D < a.turnRadius * 0.5f && goalDir2D.Dot(u.frontdir) < 0.7f) || (goalDist2D < a.turnRadius && goalDir2D.Dot(u.frontdir) < -0.1f));
	const float turnFlip = (float(!u.dc.active || u.dc.Has(DirectControl::MOUSE2)) * -2.0f + 1.0f);

	// if nearGoal=0, multiply by 1
	// if nearGoal=1, multiply by turnFlip
	const float goalDotFront = goalDir2D.Dot(u.frontdir);
	const float goalDotRight = goalDir2D.Dot(rightDir2D) * ((1.0f - nearGoal) + (nearGoal * turnFlip));

	const float unlock = B(allowUnlockYawRoll || forceUnlockYawRoll);
	const Vec3 yprInputLocks = (Vec3(1.0f, 0.0f, 1.0f) * unlock) + UpVector;

	const Vec3 cur = StrafeControlSurfaceAngles(u, goalDir2D, yprInputLocks, groundHeight, wantedHeight, goalDotRight, goalDotFront, false);

	StrafeAirUpdateAirPhysics(u, cur.x, cur.y, cur.z, wantedThrottle, u.frontdir);

	return (allowUnlockYawRoll || forceUnlockYawRoll);
}

void Sim::StrafeAirUpdateTakeOff(Unit& u) {
	AirMover& a = u.air;
	Vec3& spd = u.speed;

	a.wantedHeight = a.orgWantedHeight;

	const Vec3 goalDir = (u.mover.goalPos - u.pos).Normalized();

	const float yawWeight = a.maxRudder * spd.y;
	const float dirWeight = Clamp(goalDir.Dot(u.rightdir), -1.0f, 1.0f);
	const float currentHeight = u.pos.y - AirGroundHeight(int(a.canSubmerge), u.pos.x, u.pos.z);
	const float minAccHeight = a.wantedHeight * 0.4f;

	u.frontdir += (u.rightdir * dirWeight * yawWeight);
	SYNC_F3(u.frontdir, u.id);
	SYNC_NORMALIZE(u.frontdir, u.id);
	u.frontdir = u.frontdir.Normalized();
	u.rightdir = u.frontdir.Cross(u.updir);
	SYNC_F3(u.rightdir, u.id);

	// GetVTOLAccelerationSign
	const float nxtHeight = currentHeight + spd.y * 20.0f;
	const float tgtHeight = a.wantedHeight * 1.02f;
	const float vtolSign = (nxtHeight < tgtHeight) ? 1.0f : -1.0f;

	spd = spd + (UpVector * a.accRate * vtolSign);
	spd = spd + (u.frontdir * a.accRate * B(currentHeight > minAccHeight));

	// initiate forward motion before reaching wantedHeight
	// normally aircraft start taking off from the ground below wantedHeight,
	// but state can also change to LANDING via StopMoving and then again to
	// TAKEOFF (via StartMoving) while still in mid-air
	if (currentHeight > a.wantedHeight || spd.SqLength2D() >= Square(u.mover.maxWantedSpeed * 0.8f)) StrafeAirSetState(u, AircraftState::Flying);

	SetUnitVelocityAndSpeed(u, spd * a.invDrag);
	UnitMove(u, spd);
	AirSetHeadingFromDirection(u);
	UpdateMidAndAimPos(u);
}

void Sim::StrafeAirUpdateLanding(Unit& u) {
	AirMover& a = u.air;
	const Vec3 pos = u.pos;

	Vec3& rightdir = u.rightdir;
	Vec3& frontdir = u.frontdir;
	Vec3& updir    = u.updir;

	if (a.reservedLandingPos.x == -1.0f) {
		a.reservedLandingPos = StrafeAirFindLandingPos(u, pos + frontdir * StrafeAirBrakingDistance(u, u.mover.maxSpeed, a.decRate));

		// if spot is valid, mark it on the blocking-map
		// so other aircraft can not claim the same spot
		if (a.reservedLandingPos.x != -1.0f) {
			a.wantedHeight = 0.0f;
			AirBlockAt(u, a.reservedLandingPos);
		} else {
			u.mover.goalPos.x = Clamp(u.mover.goalPos.x, 0.0f, map_.MaxX());
			u.mover.goalPos.z = Clamp(u.mover.goalPos.z, 0.0f, map_.MaxZ());
			StrafeAirUpdateFlying(u, a.wantedHeight, 1.0f);
			return;
		}
	}

	u.mover.goalPos = a.reservedLandingPos;   // SetGoal
	AirUpdateLandingHeight(u, a.wantedHeight);

	const Vec3 reservedLandingPosDir = a.reservedLandingPos - pos;
	const Vec3 brakeSpot = pos + frontdir * StrafeAirBrakingDistance(u, u.speed.Length2D(), a.decRate);

	if (brakeSpot.SqDistance2D(a.reservedLandingPos) > a.landRadiusSq) {
		// If we're not going to land inside the landRadius, keep flying.
		const float tempWantedHeight = a.wantedHeight;

		a.wantedHeight = a.orgWantedHeight;
		StrafeAirUpdateFlying(u, a.wantedHeight, 1.0f);

		a.wantedHeight = tempWantedHeight;
		return;
	}

	updir += -((rightdir * 0.02f) * B(rightdir.y < -0.01f));
	SYNC_F3(updir, u.id);
	updir += ((rightdir * 0.02f) * B(rightdir.y >  0.01f));
	SYNC_F3(updir, u.id);

	frontdir += ((updir * 0.02f) * B(frontdir.y < -0.01f));
	SYNC_F3(frontdir, u.id);
	frontdir += -((updir * 0.02f) * B(frontdir.y >  0.01f));
	SYNC_F3(frontdir, u.id);

	frontdir += ((rightdir * 0.02f) * B(rightdir.Dot(reservedLandingPosDir) >  0.01f));
	SYNC_F3(frontdir, u.id);
	frontdir += -((rightdir * 0.02f) * B(rightdir.Dot(reservedLandingPosDir) < -0.01f));
	SYNC_F3(frontdir, u.id);

	{
		//A Mangled UpdateAirPhysics
		Vec3& spd = u.speed;

		float frontSpeed = spd.x * frontdir.x + spd.z * frontdir.z;

		if (frontSpeed > 0.0f) {
			//Slow down before vertical landing
			spd = frontdir * (spd.Length2D() * a.invDrag - a.decRate);

			//Calculate again for next check
			frontSpeed = spd.x * frontdir.x + spd.z * frontdir.z;
		}

		if (frontSpeed < 0.0f) SetUnitVelocityAndSpeed(u, Vec3(0.0f * spd.x, 1.0f * spd.y, 0.0f * spd.z));

		const float landPosDistXZ = reservedLandingPosDir.Length2D() + 0.1f;
		const float landPosDistY = reservedLandingPosDir.y;
		const float curSpeedXZ = spd.Length2D();

		spd = spd - UpVector * spd.y;

		if (landPosDistXZ > curSpeedXZ && curSpeedXZ > 0.1f) {
			spd = spd + UpVector * std::max(-a.altitudeRate, landPosDistY * curSpeedXZ / landPosDistXZ);
		} else {
			const float localAltitude = pos.y - AirGroundHeight(int(a.canSubmerge), pos.x, pos.z);
			const float deltaAltitude = a.wantedHeight - localAltitude;

			if (deltaAltitude < 0.0f) spd = spd + UpVector * std::max(-a.altitudeRate, deltaAltitude);
		}

		u.speedLen = spd.Length();

		UnitMove(u, u.speed);
		UpdateDirVectors(u, u.onGround);
		UpdateMidAndAimPos(u);
	}

	AirUpdateLanding(u);
}

bool Sim::StrafeAirUpdateAirPhysics(Unit& u, float rudder, float elevator, float aileron, float throttle, const Vec3& thrustVectorIn) {
	AirMover& a = u.air;
	// (the caller may hand over the unit's own front vector; nothing changes it before it is used)
	const Vec3 thrustVector = thrustVectorIn;
	Vec3& spd = u.speed;

	Vec3& rightdir = u.rightdir;
	Vec3& frontdir = u.frontdir;
	Vec3& updir    = u.updir;

	const float groundHeight = std::max(0.0f, map_.HeightReal(u.pos.x, u.pos.z));
	const float linearSpeed = u.speedLen;

	{
		// keep previous two inputs to reduce temporal jitter
		a.lastRudderPos[1] = a.lastRudderPos[0];
		a.lastRudderPos[0] = rudder;
		a.lastElevatorPos[1] = a.lastElevatorPos[0];
		a.lastElevatorPos[0] = elevator;
		a.lastAileronPos[1] = a.lastAileronPos[0];
		a.lastAileronPos[0] = aileron;
	}

	bool nextPosInBounds = true;
	if (u.dc.active) {
		if ((u.pos.y - groundHeight) > a.wantedHeight * 1.2f)
			throttle = Clamp(throttle, 0.0f, 1.0f - (u.pos.y - groundHeight - a.wantedHeight * 1.2f) / a.wantedHeight);
		// check next position given current (unadjusted) pos and speed
		nextPosInBounds = InBounds(u.pos + spd);
	}

	// mapInfo->map.gravity
	const float gravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);

	// apply gravity only when in the air
	// unlike IRL, thrust points forward
	spd = spd + UpVector * (gravity * a.myGravity) * float(int((UnitMidPos(u).y - u.radius) > groundHeight));
	spd = spd + (thrustVector * a.accRate * throttle);
	spd = spd * ((a.aircraftState == AircraftState::Crashing) ? a.crashDrag : a.invDrag);

	if (!u.stunned) {
		const Vec3 speedDir = spd / (linearSpeed + 0.1f);
		const Vec3 wingDir = updir * (1.0f - a.wingAngle) - frontdir * a.wingAngle;

		const Vec3 yprDeltas(rudder * a.maxRudder * linearSpeed, elevator * a.maxElevator * linearSpeed, aileron * a.maxAileron * linearSpeed);

		frontdir += (rightdir * yprDeltas.x * 1.0f); // yaw
		SYNC_F3(frontdir, u.id);
		frontdir += (updir    * yprDeltas.y * 1.0f); // pitch
		SYNC_F3(frontdir, u.id);
		updir    += (rightdir * yprDeltas.z * 1.0f); // roll (via updir, new rightdir derives from it)
		SYNC_F3(updir, u.id);
		frontdir += ((speedDir - frontdir) * a.frontToSpeed);
		SYNC_F3(frontdir, u.id);

		spd = spd - (wingDir * wingDir.Dot(spd) * a.wingDrag);
		spd = spd + ((frontdir * linearSpeed - spd) * a.speedToFront);
		spd = spd * float(1 - int(u.beingBuilt && a.aircraftState == AircraftState::Landed));
	}

	if (nextPosInBounds) UnitMove(u, spd);

	// prevent aircraft from gaining unlimited altitude
	UnitMove(u, UpVector * (Clamp(u.pos.y, groundHeight, map_.currMaxHeight + u.def->air.wantedHeight * 5.0f) - u.pos.y));

	// bounce away on ground collisions (including water surface)
	bool crashed = false;
	if (rules_.allowAircraftToHitGround) {
		const bool groundContact = (groundHeight > (UnitMidPos(u).y - u.radius));
		const bool handleContact = (a.aircraftState != AircraftState::Landed && a.aircraftState != AircraftState::Takeoff);

		if (groundContact && handleContact) {
			const Vec3 groundOffset = UpVector * (groundHeight - (UnitMidPos(u).y - u.radius) + 0.01f);
			// CGround::GetNormal
			const int sx = std::clamp(ToSquare(u.pos.x / float(SQUARE_SIZE)), 0, map_.mapx - 1);
			const int sz = std::clamp(ToSquare(u.pos.z / float(SQUARE_SIZE)), 0, map_.mapy - 1);
			const Vec3 groundNormal = map_.normal[size_t(sz) * size_t(map_.mapx) + size_t(sx)];

			const float impactSpeed = -spd.Dot(groundNormal) * float(int(1 - int(u.stunned)));

			// skip when crashing to explode a bit into the ground
			if (a.aircraftState != AircraftState::Crashing) UnitMove(u, groundOffset);

			if (impactSpeed > 0.0f) {
				// fix for mantis #1355
				// aircraft could get stuck in the ground and never recover (on takeoff
				// near map edges) where their forward speed wasn't allowed to build up
				// therefore add a vertical component help get off the ground if |speed|
				// is below a certain threshold
				if (spd.SqLength() > (0.09f * Square(u.def->speed))) {
					spd = spd * 0.95f;
				} else {
					spd = spd + (UpVector * impactSpeed);
				}

				spd = spd + (groundNormal * impactSpeed * 1.5f);

				updir = groundNormal - frontdir * 0.1f;
				SYNC_F3(updir, u.id);
				SYNC_NORMALIZE(updir, u.id);
				updir = updir.Normalized();
				rightdir = frontdir.Cross(updir);
				SYNC_F3(rightdir, u.id);
				SYNC_NORMALIZE(rightdir, u.id);
				rightdir = rightdir.Normalized();
				frontdir = updir.Cross(rightdir);
				SYNC_F3(frontdir, u.id);
			}
			crashed = true;
		}
	}

	SYNC_NORMALIZE(frontdir, u.id);
	frontdir = frontdir.Normalized();
	rightdir = frontdir.Cross(updir);
	SYNC_F3(rightdir, u.id);
	SYNC_NORMALIZE(rightdir, u.id);
	rightdir = rightdir.Normalized();
	updir = rightdir.Cross(frontdir);
	SYNC_F3(updir, u.id);
	SYNC_NORMALIZE(updir, u.id);
	updir = updir.Normalized();

	u.speedLen = spd.Length();
	UpdateMidAndAimPos(u);
	AirSetHeadingFromDirection(u);
	return crashed;
}

void Sim::StrafeAirSetState(Unit& u, AircraftState newState) {
	AirMover& a = u.air;
	// once in crashing, we should never change back into another state
	if (a.aircraftState == AircraftState::Crashing && newState != AircraftState::Crashing) return;

	if (newState == a.aircraftState) return;

	// make sure we only go into takeoff mode when landed
	if (a.aircraftState == AircraftState::Landed) {
		a.aircraftState = AircraftState::Takeoff;
	} else {
		a.aircraftState = newState;
	}

	u.moving = (a.aircraftState != AircraftState::Landed);
	u.useAirLos = (a.aircraftState != AircraftState::Landed);

	switch (a.aircraftState) {
		case AircraftState::Crashing:
			u.crashing = true;
			break;

		case AircraftState::Takeoff:
			// should be in the STATE_FLYING case, but these aircraft
			// take forever to reach it reducing factory cycle-times
			Activate(u);
			MobileUnBlock(u);
			u.cs.flying = true;
			break;

		case AircraftState::Landed:
			// FIXME already inform commandAI in AIRCRAFT_LANDING!
			StopMove(u);
			Deactivate(u);
			// missing? not really
			// owner->Block();
			u.cs.flying = false;
			break;

		default:
			break;
	}

	if (a.aircraftState != AircraftState::Landing) {
		// don't need a reserved position anymore
		a.reservedLandingPos = Vec3(-1.0f, -1.0f, -1.0f);
		a.wantedHeight = a.orgWantedHeight;
	}
}

Vec3 Sim::StrafeAirFindLandingPos(Unit& u, Vec3 landPos) {
	AirMover& a = u.air;
	const Vec3 none(-1.0f, -1.0f, -1.0f);
	landPos.y = map_.HeightReal(landPos.x, landPos.z);
	if ((landPos.y < 0.0f) && ((map_.waterDamage > 0.0f) || !(a.floatOnWater || a.canSubmerge))) return none;

	landPos.x = Clamp(landPos.x, 0.0f, map_.MaxX());
	landPos.z = Clamp(landPos.z, 0.0f, map_.MaxZ());
	int mx, mz;
	// CSolidObject::GetMapPos(position) ignores its argument and uses the
	// object's own position: the engine tests the squares under the aircraft
	GetMapPosStatic(u.pos, u.xsize, u.zsize, mx, mz);

	for (int z = mz; z < (mz + u.zsize); z++) {
		for (int x = mx; x < (mx + u.xsize); x++) {
			if (GroundBlockedIgnoring(x, z, u.id)) return none;
		}
	}

	// FIXME: better compare against ud->maxHeightDif?
	// CGround::GetSlope
	const int hx = std::clamp(ToInt(landPos.x) / (SQUARE_SIZE * 2), 0, map_.hmapx - 1);
	const int hz = std::clamp(ToInt(landPos.z) / (SQUARE_SIZE * 2), 0, map_.hmapy - 1);
	if (map_.slope[size_t(hz) * size_t(map_.hmapx) + size_t(hx)] > 0.03f) return none;

	// update this only for valid landing positions
	a.landRadiusSq = landPos.SqDistance(u.pos);

	return landPos;
}

void Sim::StrafeAirStartMoving(Unit& u, const Vec3& pos, float /*goalRadius*/) {
	// SetWantedMaxSpeed(maxSpeed)
	u.mover.maxWantedSpeed = u.mover.maxSpeed;

	if (u.air.aircraftState == AircraftState::Landed || u.air.aircraftState == AircraftState::Landing) StrafeAirSetState(u, AircraftState::Takeoff);

	u.mover.goalPos = pos;
}

void Sim::StrafeAirStopMoving(Unit& u) {
	AirMover& a = u.air;
	u.mover.goalPos = u.pos;
	a.reservedLandingPos = Vec3(-1.0f, -1.0f, -1.0f);
	u.mover.maxWantedSpeed = 0.0f;

	if (a.aircraftState != AircraftState::Flying && a.aircraftState != AircraftState::Landing) return;

	if (a.dontLand || !a.autoLand) {
		StrafeAirSetState(u, AircraftState::Flying);
		return;
	}

	StrafeAirSetState(u, AircraftState::Landing);
}

void Sim::StrafeAirKeepPointingTo(Unit&, const Vec3&, float, bool) {}

// AMoveType::GetGoalRadius
float Sim::StrafeAirGetGoalRadius(const Unit&) const { return float(SQUARE_SIZE); }

void Sim::StrafeAirTakeoff(Unit& u) {
	const AircraftState state = u.air.aircraftState;
	if (state == AircraftState::Flying) return;
	if (state == AircraftState::Landed) StrafeAirSetState(u, AircraftState::Takeoff);
	if (u.air.aircraftState == AircraftState::Landing) StrafeAirSetState(u, AircraftState::Flying);
}

// AAirMoveType::Land
void Sim::StrafeAirLand(Unit&) {}

}  // namespace barsim
