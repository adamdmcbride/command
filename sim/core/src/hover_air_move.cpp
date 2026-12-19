// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CHoverAirMoveType, function by function (Sim/MoveTypes/HoverAirMoveType.cpp):
// construction aircraft, transports, gunships. Vectors are added, scaled and
// compared in Recoil's order; float4 `speed` is (Unit::speed, Unit::speedLen)
// and SetVelocity leaves the length alone.
#include "barsim/sim.h"

#include <algorithm>
#include <cmath>

namespace barsim {

namespace {

const Vec3 UpVector(0.0f, 1.0f, 0.0f);
constexpr float QUARTERPI = PI * 0.25f;

// SpringMath Sign(): zero counts as negative
float SignNeg(float v) { return float(v > 0.0f) * 2.0f - 1.0f; }

float SmoothStep(float edge0, float edge1, float value) {
	const float v = Clamp(value, edge0, edge1);
	const float x = (v - edge0) / (edge1 - edge0);
	const float t = Clamp(x, 0.0f, 1.0f);
	return (t * t * (3.0f - 2.0f * t));
}

Vec3 MulXZ(const Vec3& v) { return Vec3(v.x * 1.0f, v.y * 0.0f, v.z * 1.0f); }   // v * XZVector

float ClampRad(float f) {
	f = f - TWOPI * std::floor(f / TWOPI);
	return f + 0.0f;
}

bool IsZero(const Vec3& v) { return v.Equals(Vec3()); }

// CMatrix44f(0, rotY, 0).Mul(v) (RotateY; ClampRad first wraps to [0, 2 pi))
Vec3 RotateY(float rotY, const Vec3& v) {
	const float angle = ClampRad(rotY);
	const float sr = Sin(angle), cr = Cos(angle);
	return Vec3(cr * v.x + 0.0f * v.y + (-sr) * v.z, v.y, sr * v.x + 0.0f * v.y + cr * v.z);
}

}  // namespace

// UnitIsBusy: queued move-commands (or active build/repair/etc-commands) mean
// unit has to stay airborne
bool Sim::AirUnitIsBusy(const Unit& u) const {
	return (u.cai.inCommand != CMD_STOP || HasMoreMoveCommands(u, false));
}

// UnitHasLoadCmd
bool Sim::AirUnitHasLoadCmd(const Unit& u) const {
	return !u.queue.empty() && u.queue.front().id == CMD_LOAD_UNITS;
}

bool Sim::HoverAirCanLand(const Unit& u, bool busy) const {
	return (!busy && (!u.air.dontLand && u.air.autoLand));
}

// CHoverAirMoveType::CHoverAirMoveType
void Sim::HoverAirInit(Unit& u) {
	AirMover& a = u.air;
	const UnitDef& ud = *u.def;
	a.flyState = AirFlyState::Cruising;
	a.airStrafe = ud.air.airStrafe;
	// GetHeadingFromFacing
	static constexpr int16_t facingHeading[4] = {0, 16384, 32767, -16384};   // north is 32767 in Recoil
	a.wantedHeading = facingHeading[u.buildFacing & 3];
	a.forcedHeading = a.wantedHeading;

	a.turnRate = ud.turnRate;

	a.wantedHeight = ud.air.wantedHeight + rng_.NextFloat() * 5.0f;
	a.orgWantedHeight = a.wantedHeight;

	a.bankingAllowed = ud.air.bankingAllowed;

	// prevent weapons from being updated and firing while on the ground
	u.onTempHoldFire = true;
}

void Sim::HoverAirSetGoal(Unit& u, const Vec3& pos, float distance) {
	AirMover& a = u.air;
	u.mover.goalPos = pos;
	a.oldGoalPos = pos;

	// aircraft need some marginals to avoid uber stacking
	// when lots of them are ordered to one place
	a.maxDrift = std::max(16.0f, distance);
	a.wantedHeight = a.orgWantedHeight;

	a.forceHeading = false;
}

void Sim::HoverAirSetState(Unit& u, AircraftState newState) {
	AirMover& a = u.air;
	// once in crashing, we should never change back into another state
	if (a.aircraftState == AircraftState::Crashing && newState != AircraftState::Crashing) return;

	if (newState == a.aircraftState) return;

	u.onTempHoldFire = (newState == AircraftState::Landed);
	u.useAirLos = (newState != AircraftState::Landed);

	a.aircraftState = newState;

	switch (a.aircraftState) {
		case AircraftState::Crashing:
			u.crashing = true;
			break;

		case AircraftState::Landed:
			// FIXME already inform commandAI in AIRCRAFT_LANDING!
			StopMove(u);

			Deactivate(u);
			MobileBlock(u);
			u.cs.flying = false;
			break;
		case AircraftState::Takeoff:
			Activate(u);
			MobileUnBlock(u);
			u.cs.flying = true;
			break;
		case AircraftState::Hovering: {
			// when heading is forced by TCAI we are busy (un-)loading
			// a unit and do not want wantedHeight to be tampered with
			a.wantedHeight = Mix(a.orgWantedHeight, a.wantedHeight, a.forceHeading ? 1.0f : 0.0f);
			a.wantedSpeed = Vec3();
			a.reservedLandingPos = Vec3(-1.0f, -1.0f, -1.0f);   // ClearLandingPos
		} break;
		default:
			a.reservedLandingPos = Vec3(-1.0f, -1.0f, -1.0f);
			break;
	}

	// Cruise as default
	// FIXME: RHS overrides FLY_ATTACKING and FLY_CIRCLING (via UpdateFlying-->ExecuteStop)
	if (a.aircraftState == AircraftState::Flying || a.aircraftState == AircraftState::Hovering) a.flyState = AirFlyState::Cruising;

	u.moving = (a.aircraftState != AircraftState::Landed);
	a.waitCounter = 0;
}

void Sim::HoverAirSetAllowLanding(Unit& u, bool allowLanding) {
	AirMover& a = u.air;
	a.dontLand = !allowLanding;

	if (HoverAirCanLand(u, false)) return;

	if (a.aircraftState != AircraftState::Landed && a.aircraftState != AircraftState::Landing) return;

	// do not start hovering if still (un)loading a unit
	if (a.forceHeading) return;

	HoverAirSetState(u, AircraftState::Hovering);
}

void Sim::HoverAirStartMoving(Unit& u, const Vec3& pos, float goalRadius) {
	AirMover& a = u.air;
	a.forceHeading = false;
	a.wantToStop = false;
	a.waitCounter = 0;

	u.moving = true;

	switch (a.aircraftState) {
		case AircraftState::Landed:
		case AircraftState::Takeoff:
		case AircraftState::Landing:
			HoverAirSetState(u, AircraftState::Takeoff);
			break;
		case AircraftState::Flying:
			a.flyState = AirFlyState::Cruising;
			break;
		case AircraftState::Hovering:
			HoverAirSetState(u, AircraftState::Flying);
			break;
		case AircraftState::Crashing:
			break;
	}

	HoverAirSetGoal(u, pos, goalRadius);
	u.mover.progress = MoveProgress::Active;
}

void Sim::HoverAirKeepPointingTo(Unit& u, const Vec3& pos, float distance, bool aggressive) {
	AirMover& a = u.air;
	a.wantToStop = false;
	a.forceHeading = false;
	a.wantedHeight = a.orgWantedHeight;

	// close in a little to avoid the command AI overriding pos constantly
	distance -= 15.0f;

	// Ignore the exact same order
	if ((a.aircraftState == AircraftState::Flying) && (a.flyState == AirFlyState::Circling || a.flyState == AirFlyState::Attacking) &&
	    ((a.circlingPos - pos).SqLength2D() < 64) && (a.goalDistance == distance))
		return;

	a.circlingPos = pos;
	u.mover.goalPos = u.pos;

	// let this handle any needed state transitions
	a.goalDistance = distance;
	HoverAirStartMoving(u, Vec3(u.mover.goalPos), a.goalDistance);

	// FIXME:
	//   the FLY_ATTACKING state is broken (unknown how long this has been
	//   the case because <aggressive> was always false up until e7ae68df)
	//   aircraft fly *right up* to their target without stopping
	//   after fixing this, the "circling" behavior is now broken
	//   (waitCounter is always 0)
	a.flyState = aggressive ? AirFlyState::Attacking : AirFlyState::Circling;
}

void Sim::HoverAirExecuteStop(Unit& u) {
	AirMover& a = u.air;
	a.wantToStop = false;
	a.wantedSpeed = Vec3();

	HoverAirSetGoal(u, Vec3(u.pos), 0.0f);
	a.reservedLandingPos = Vec3(-1.0f, -1.0f, -1.0f);

	switch (a.aircraftState) {
		case AircraftState::Takeoff:
			if (HoverAirCanLand(u, AirUnitIsBusy(u))) {
				HoverAirSetState(u, AircraftState::Landing);
				// trick to land directly
				a.waitCounter = GAME_SPEED;
				break;
			}
			[[fallthrough]];
		case AircraftState::Flying:
			if (HoverAirCanLand(u, AirUnitIsBusy(u))) {
				HoverAirSetState(u, AircraftState::Landing);
			} else {
				HoverAirSetState(u, AircraftState::Hovering);
			}
			break;

		case AircraftState::Landing:
			if (!HoverAirCanLand(u, AirUnitIsBusy(u))) HoverAirSetState(u, AircraftState::Hovering);
			break;
		case AircraftState::Landed: break;
		case AircraftState::Crashing: break;

		case AircraftState::Hovering:
			if (HoverAirCanLand(u, AirUnitIsBusy(u))) {
				// land immediately, otherwise keep hovering
				HoverAirSetState(u, AircraftState::Landing);
				a.waitCounter = GAME_SPEED;
			}
			break;
	}
}

void Sim::HoverAirStopMoving(Unit& u) {
	AirMover& a = u.air;
	// transports switch to landed state (via SetState which calls
	// us) during pickup but must *not* be allowed to change their
	// heading while "landed" (see MobileCAI)
	a.forceHeading = a.forceHeading && (a.aircraftState == AircraftState::Landed);
	a.wantToStop = true;
	a.wantedHeight = a.orgWantedHeight;

	u.moving = false;

	if (u.mover.progress != MoveProgress::Failed) u.mover.progress = MoveProgress::Done;
}

void Sim::HoverAirUpdateLanded(Unit& u) {
	AirUpdateLanded(u);

	if (u.mover.progress != MoveProgress::Failed) u.mover.progress = MoveProgress::Done;
}

void Sim::HoverAirUpdateTakeoff(Unit& u) {
	AirMover& a = u.air;

	a.wantedSpeed = Vec3();
	a.wantedHeight = a.orgWantedHeight;

	HoverAirUpdateAirPhysics(u);

	const float curAltitude = u.pos.y - AirGroundHeight(int(a.canSubmerge), u.pos.x, u.pos.z);
	const float minAltitude = a.orgWantedHeight * 0.8f;

	if (curAltitude <= minAltitude) return;

	HoverAirSetState(u, AircraftState::Flying);
}

// Move the unit around a bit..
void Sim::HoverAirUpdateHovering(Unit& u) {
	AirMover& a = u.air;
	const Vec3 goalPos = u.mover.goalPos;
	const float  curSqGoalDist = goalPos.SqDistance2D(u.pos);
	const float  maxSqGoalDist = Square(AirGetGoalRadius(u));
	const float absHoverFactor = Fabs(u.def->air.dlHoverFactor) * 0.5f;

	a.randomWind.x = (a.randomWind.x * 0.9f + (rng_.NextFloat() - 0.5f) * 0.5f);
	a.randomWind.z = (a.randomWind.z * 0.9f + (rng_.NextFloat() - 0.5f) * 0.5f);

	// randomly drift (but not too far from goal-position; a larger
	// deviation causes a larger wantedSpeed back in its direction)
	// when not picking up a transportee and when not close to goal
	// otherwise any aircraft that entered state=HOVERING while its
	// move order is still unfinished might not (ever) transition to
	// LANDING
	a.wantedSpeed = (a.randomWind * absHoverFactor * float(1 - int(AirUnitHasLoadCmd(u))) * float(a.dontLand || curSqGoalDist > maxSqGoalDist));
	{
		const Vec3 d = goalPos - u.pos;
		const Vec3 s(SmoothStep(0.0f, 20.0f * 20.0f, Fabs(d.x)), SmoothStep(0.0f, 20.0f * 20.0f, Fabs(d.y)), SmoothStep(0.0f, 20.0f * 20.0f, Fabs(d.z)));
		a.wantedSpeed += Vec3(s.x * d.x, s.y * d.y, s.z * d.z);
	}
	{
		const Vec3& w = a.wantedSpeed;
		const float ms = 1.0f * u.mover.maxSpeed;
		a.wantedSpeed = Vec3(std::min(Fabs(w.x), ms) * SignNeg(w.x), std::min(Fabs(w.y), ms) * SignNeg(w.y), std::min(Fabs(w.z), ms) * SignNeg(w.z));
	}

	HoverAirUpdateAirPhysics(u);
}

void Sim::HoverAirUpdateFlying(Unit& u) {
	AirMover& a = u.air;
	Vec3& goalPos = u.mover.goalPos;
	const Vec3 pos = u.pos;

	// Direction to where we would like to be
	Vec3 goalVec = goalPos - pos;
	const Vec3 goalDir0 = goalVec;

	// don't change direction for waypoints we just flew over and missed slightly
	if (a.flyState != AirFlyState::Landing && HasMoreMoveCommands(u)) {
		if (!IsZero(goalDir0)) {
			// UnsafeANormalize
			const Vec3 goalDir = goalDir0 * ISqrt(goalDir0.SqLength());
			if (goalVec.Dot(goalDir) < 1.0f) goalVec = u.frontdir;
		}
	}

	const float goalDistSq2D = goalVec.SqLength2D();
	const float groundHeight = AirGroundHeight(4 * int(AirUseSmoothMesh(u)), pos.x, pos.z);

	const bool closeToGoal = (a.flyState == AirFlyState::Attacking) ?
		(goalDistSq2D < (             400.0f)) :
		((goalDistSq2D < (a.maxDrift * a.maxDrift)) && (Fabs(groundHeight + a.wantedHeight - pos.y) < a.maxDrift));

	if (closeToGoal) {
		switch (a.flyState) {
			case AirFlyState::Cruising: {
				const bool isTransporter = u.def->IsTransportUnit();
				const bool hasLoadCmds = isTransporter && AirUnitHasLoadCmd(u);

				// [?] transport aircraft need some time to detect that they can pickup
				const bool canLoad = isTransporter && (++a.waitCounter < ((GAME_SPEED << 1) - 5));
				const bool isBusy = AirUnitIsBusy(u);

				if (!HoverAirCanLand(u, isBusy) || (canLoad && hasLoadCmds)) {
					a.wantedSpeed = Vec3();

					if (isTransporter) {
						if (a.waitCounter > (GAME_SPEED << 1)) a.wantedHeight = a.orgWantedHeight;

						HoverAirSetState(u, AircraftState::Hovering);
					} else {
						if (!isBusy) {
							a.wantToStop = true;

							// NOTE:
							//   this is not useful, next frame UpdateFlying()
							//   will change it to _LANDING because wantToStop
							//   is now true
							HoverAirSetState(u, AircraftState::Hovering);
						}
					}
				} else {
					a.wantedHeight = a.orgWantedHeight;
					HoverAirSetState(u, AircraftState::Landing);
				}
			} break;

			case AirFlyState::Circling: {
				if ((++a.waitCounter) > ((GAME_SPEED * 3) + 10)) {
					if (a.airStrafe) {
						Vec3 relPos = pos - a.circlingPos;

						if (relPos.x < 0.0001f && relPos.x > -0.0001f) relPos.x = 0.0001f;

						// make sure the point is on the circle, go there in a straight line
						if (rng_.NextFloat() > 0.5f) {
							goalPos = a.circlingPos + (RotateY(QUARTERPI, relPos.Normalized2D()) * a.goalDistance);
						} else {
							goalPos = a.circlingPos + (RotateY(-QUARTERPI, relPos.Normalized2D()) * a.goalDistance);
						}
					}
					a.waitCounter = 0;
				}
			} break;

			case AirFlyState::Attacking: {
				if (a.airStrafe) {
					Vec3 relPos = pos - a.circlingPos;

					if (relPos.x < 0.0001f && relPos.x > -0.0001f) relPos.x = 0.0001f;

					const float rotY = 0.6f + rng_.NextFloat() * 0.6f;
					const float sign = (rng_.NextFloat() > 0.5f) ? 1.0f : -1.0f;

					// Go there in a straight line
					goalPos = a.circlingPos + (RotateY(rotY * sign, relPos.Normalized2D()) * a.goalDistance);
				}
			} break;

			case AirFlyState::Landing: {
			} break;
		}
	}

	// not "close" to goal yet, so keep going
	// use 2D math since goal is on the ground
	// but we are not
	goalVec.y = 0.0f;

	// if we are close to our goal, we should
	// adjust speed st. we never overshoot it
	// (by respecting current brake-distance)
	const float curSpeed = u.speed.Length2D();
	const float brakeDist = (0.5f * curSpeed * curSpeed) / a.decRate;
	const float goalDist = goalVec.Length() + 0.1f;
	const float goalSpeed =
		(u.mover.maxSpeed       ) * float(goalDist >  brakeDist) +
		(curSpeed - a.decRate) * float(goalDist <= brakeDist);

	if (goalDist > goalSpeed) {
		// update our velocity and heading so long as goal is still
		// further away than the distance we can cover in one frame
		// we must use a variable-size "dead zone" to avoid freezing
		// in mid-air or oscillation behavior at very close distances
		// NOTE:
		//   wantedSpeed is a vector, so even aircraft with turnRate=0
		//   are coincidentally able to reach any goal by side-strafing
		a.wantedHeading = HeadingFromVector(goalVec.x, goalVec.z);
		a.wantedSpeed = (goalVec / goalDist) * std::min(goalSpeed, u.mover.maxWantedSpeed);
	} else {
		// switch to hovering (if !CanLand()))
		if (!AirUnitIsBusy(u)) {
			HoverAirExecuteStop(u);
		} else {
			a.wantedSpeed = Vec3();
		}
	}

	// redundant, done in Update()
	// UpdateHeading();
	HoverAirUpdateAirPhysics(u);

	// Point toward goal or forward - unless we just passed it to get to another goal
	// (pos is a reference to the owner's position: where it is now)
	if ((a.flyState == AirFlyState::Attacking) || (a.flyState == AirFlyState::Circling)) {
		goalVec = a.circlingPos - u.pos;
	} else {
		const bool b0 = (a.flyState != AirFlyState::Landing && HasMoreMoveCommands(u));
		const bool b1 = (goalDist < brakeDist && goalDist > 1.0f);

		if (b0 && b1) {
			goalVec = u.frontdir;
		} else {
			goalVec = goalPos - u.pos;
		}
	}

	if (goalVec.SqLength2D() > 1.0f) {
		// update heading again in case goalVec changed
		a.wantedHeading = HeadingFromVector(goalVec.x, goalVec.z);
	}
}

void Sim::HoverAirUpdateLanding(Unit& u) {
	AirMover& a = u.air;
	const Vec3 pos = u.pos;

	if (a.reservedLandingPos.x == -1.0f) {
		if (HoverAirCanLandAt(u, pos)) {
			// found a landing spot
			a.reservedLandingPos = pos;
			u.mover.goalPos = pos;

			AirUpdateLandingHeight(u, 0.0f);

			UnitMove(u, a.reservedLandingPos - u.pos);
			MobileBlock(u);
			UnitMove(u, pos - u.pos);
			if (CUnitScript* script = scripts_.GetScript(u.id)) script->StopMoving();
		} else {
			if (u.mover.goalPos.SqDistance2D(pos) < (30.0f * 30.0f)) {
				// randomly pick another landing spot and try again
				u.mover.goalPos += (rng_.NextVector() * 300.0f);
				// ClampInBounds
				u.mover.goalPos.x = Clamp(u.mover.goalPos.x, 0.0f, map_.MaxX());
				u.mover.goalPos.z = Clamp(u.mover.goalPos.z, 0.0f, map_.MaxZ());

				// exact landing pos failed, make sure finishcommand is called anyway
				u.mover.progress = MoveProgress::Failed;
			}

			a.flyState = AirFlyState::Landing;

			HoverAirUpdateFlying(u);
			return;
		}
	}

	a.flyState = AirFlyState::Landing;

	const float altitude = pos.y - a.reservedLandingPos.y;
	const float distSq2D = a.reservedLandingPos.SqDistance2D(pos);

	if (distSq2D > a.landRadiusSq) {
		const float tmpWantedHeight = a.wantedHeight;

		HoverAirSetGoal(u, Vec3(a.reservedLandingPos), 0.0f);
		a.wantedHeight = std::min((a.orgWantedHeight - a.wantedHeight) * distSq2D / altitude + a.wantedHeight, a.orgWantedHeight);
		HoverAirUpdateFlying(u);
		a.wantedHeight = tmpWantedHeight;
		return;
	}

	// We want to land, and therefore cancel our speed first
	a.wantedSpeed = Vec3();

	AirUpdateLanding(u);
	HoverAirUpdateAirPhysics(u);
}

void Sim::HoverAirUpdateHeading(Unit& u) {
	AirMover& a = u.air;
	if (a.aircraftState == AircraftState::Takeoff && !u.def->air.factoryHeadingTakeoff) return;

	const int16_t refHeading = a.forceHeading ? a.forcedHeading : a.wantedHeading;
	const int16_t deltaHeading = int16_t(refHeading - u.heading);

	if (deltaHeading > 0) {
		AirSetHeading(u, int16_t(u.heading + std::min(deltaHeading, int16_t(ToInt( a.turnRate)))), u.onGround);
	} else {
		AirSetHeading(u, int16_t(u.heading + std::max(deltaHeading, int16_t(ToInt(-a.turnRate)))), u.onGround);
	}
}

void Sim::HoverAirUpdateBanking(Unit& u, bool noBanking) {
	AirMover& a = u.air;
	// need to allow LANDING so (autoLand=true) aircraft reset their
	// pitch naturally after attacking ground and being told to stop
	if (a.aircraftState != AircraftState::Flying && a.aircraftState != AircraftState::Hovering && a.aircraftState != AircraftState::Landing) return;

	// always positive
	const float bankLimit = std::min(1.0f, u.mover.goalPos.SqDistance2D(u.pos) * Square(0.15f));

	float wantedBank = 0.0f;
	float wantedPitch = 0.0f;

	Vec3& frontDir = u.frontdir;
	Vec3& upDir = u.updir;
	Vec3& rightDir3D = u.rightdir;

	// pitching does not affect rightdir, but we want a flat right-vector to calculate wantedBank
	SYNC_F3(Vec3(), u.id);                        // (Recoil's rightDir2D is a synced vector)
	frontDir.y = a.currentPitch;
	SYNC_FLOAT(frontDir.y, u.id);
	SYNC_NORMALIZE(frontDir, u.id);
	frontDir = frontDir.Normalized();

	const Vec3 rightDir2D = frontDir.Cross(UpVector);
	SYNC_F3(rightDir2D, u.id);

	if (!u.def->upright) {
		// std::max() is here to guard around the case when circlingPos == owner->pos,
		// which caused NaNs all over the place
		wantedPitch = (a.circlingPos.y - u.pos.y) / std::max(0.01f, Sqrt((a.circlingPos - u.pos).SqLength()));
	}

	wantedPitch *= float(a.aircraftState == AircraftState::Flying && a.flyState == AirFlyState::Attacking && a.circlingPos.y != u.pos.y);
	a.currentPitch = Mix(a.currentPitch, wantedPitch, 0.05f);

	if (!noBanking && a.bankingAllowed) wantedBank = rightDir2D.Dot(a.deltaSpeed) / a.accRate * 0.5f;
	if (Square(wantedBank) > bankLimit) wantedBank = Sqrt(bankLimit);

	// Adjust our banking to the desired value
	if (a.currentBank > wantedBank) {
		a.currentBank -= std::min(0.03f, a.currentBank - wantedBank);
	} else {
		a.currentBank += std::min(0.03f, wantedBank - a.currentBank);
	}

	upDir = rightDir2D.Cross(frontDir);
	SYNC_F3(upDir, u.id);
	upDir = upDir * Cos(a.currentBank) + rightDir2D * Sin(a.currentBank);
	SYNC_F3(upDir, u.id);
	SYNC_NORMALIZE(upDir, u.id);
	upDir = upDir.Normalized();
	rightDir3D = frontDir.Cross(upDir);
	SYNC_F3(rightDir3D, u.id);

	// NOTE:
	//   heading might not be fully in sync with frontDir due to the
	//   vector<-->heading mapping not being 1:1 (such that heading
	//   != GetHeadingFromVector(frontDir)), therefore this call can
	//   cause owner->heading to change --> unwanted if forceHeading
	if (!a.forceHeading) AirSetHeadingFromDirection(u);

	UpdateMidAndAimPos(u);
}

void Sim::HoverAirUpdateVerticalSpeed(Unit& u, float curRelHeight, float curVertSpeed) {
	AirMover& a = u.air;
	Vec3& spd = u.speed;
	float wh = a.wantedHeight; // wanted RELATIVE height (altitude)
	float ws = 0.0f;           // wanted vertical speed

	// first restore original vertical speed
	spd = MulXZ(spd) + (UpVector * curVertSpeed);

	if (a.collisionState == AirCollisionState::Direct && a.aircraftState != AircraftState::Takeoff) {
		const Unit& collidee = units_[size_t(a.lastCollidee)];
		const Vec3 dir = UnitMidPos(collidee) - UnitMidPos(u);
		const Vec3 sdir = collidee.speed - spd;

		if (spd.Dot(dir + sdir * 20.0f) < 0.0f) {
			wh -= (30.0f * float(UnitMidPos(collidee).y >  UnitMidPos(u).y));
			wh += (50.0f * float(UnitMidPos(collidee).y <= UnitMidPos(u).y));
		}
	}

	if (curRelHeight < wh) {
		ws = a.altitudeRate;
		ws *= (1.0f - float((spd.y > 0.0001f) && (((wh - curRelHeight) / spd.y) * a.accRate * 1.5f) < spd.y));
	} else {
		ws = -a.altitudeRate;
		ws *= (1.0f - float((spd.y < -0.0001f) && (((wh - curRelHeight) / spd.y) * a.accRate * 0.7f) < -spd.y));
	}

	// note: don't want this in case unit is built on some raised platform?
	ws *= float(1 - int(u.beingBuilt));
	wh *= float(1 - int(u.stunned));

	if (Fabs(wh - curRelHeight) > 2.0f) {
		if (spd.y > ws) {
			spd = MulXZ(spd) + (UpVector * std::max(ws, spd.y - a.accRate * 1.5f));
		} else {
			// accelerate upward faster if close to ground
			spd = MulXZ(spd) + (UpVector * std::min(ws, spd.y + a.accRate * ((curRelHeight < 20.0f) ? 2.0f : 0.7f)));
		}
	} else {
		spd = MulXZ(spd) + (UpVector * spd.y * 0.95f);
	}

	// finally update w-component
	u.speedLen = spd.Length();
}

bool Sim::HoverAirUpdateAirPhysics(Unit& u) {
	AirMover& a = u.air;
	Vec3& spd = u.speed;

	// division by .w cancels out here
	const Vec3 brakePos = u.pos + spd * ((0.5f * u.speedLen) / a.decRate) * 4.0f;

	// copy vertical speed
	const float verticalSpeed = spd.y;
	const float ownerMinHeight = UnitMidPos(u).y - u.radius;

	// absolute ground heights at pos and brakePos
	// if this aircraft uses the smoothmesh, these values are
	// calculated with respect to that when changing vertical
	// speed (but not for ground collision)
	float cpGroundHeight = AirGroundHeight(int(a.canSubmerge),    u.pos.x,    u.pos.z);
	float bpGroundHeight = AirGroundHeight(int(a.canSubmerge), brakePos.x, brakePos.z);

	if (((frame_ + u.id) & 3) == 0) AirCheckForCollision(u);

	// cancel out vertical speed, acc and dec are applied in xz-plane
	spd = MulXZ(spd);

	// always stay above the actual terrain (therefore either the value of
	// <midPos.y - radius> or pos.y must never become smaller than the real
	// ground height; prefer to use radius since this leaves more clearance
	// between model and ground)
	// note: unlike StrafeAirMoveType, UpdateTakeoff and UpdateLanding call
	// UpdateAirPhysics() so we ignore terrain while we are in those states
	bool crashed = false;
	if (rules_.allowAircraftToHitGround) {
		const bool cpGroundContact = (cpGroundHeight > ownerMinHeight);
		const bool bpGroundContact = (bpGroundHeight > ownerMinHeight);
		const bool   handleContact = (a.aircraftState != AircraftState::Landed && a.aircraftState != AircraftState::Takeoff);

		if (cpGroundContact && a.aircraftState == AircraftState::Crashing) {
			// avoid moving up since explosion would look a bit off
			crashed = true;
		} else if (cpGroundContact && handleContact) {
			// hard avoidance in case soft constraint fails
			UnitMove(u, UpVector * (cpGroundHeight - ownerMinHeight + 0.01f));
		}

		// soft avoidance
		if (bpGroundContact && handleContact) a.wantedSpeed = UpVector * a.altitudeRate;
	}

	{
		const Vec3 deltaSpeed = a.wantedSpeed - spd;

		// apply {acc,dec}eleration as wanted
		const float deltaSpeedSqr = deltaSpeed.SqLength();
		const float deltaSpeedRate = Mix(a.accRate, a.decRate, (deltaSpeed.Dot(spd) < 0.0f) ? 1.0f : 0.0f);

		if (deltaSpeedSqr < Square(deltaSpeedRate)) {
			spd = a.wantedSpeed;
		} else {
			spd = spd + (deltaSpeed / Sqrt(deltaSpeedSqr) * deltaSpeedRate);
		}
	}

	cpGroundHeight = AirGroundHeight(int(AirUseSmoothMesh(u)) * 2 + int(a.canSubmerge),    u.pos.x,    u.pos.z);
	bpGroundHeight = AirGroundHeight(int(AirUseSmoothMesh(u)) * 2 + int(a.canSubmerge), brakePos.x, brakePos.z);

	// compute new vertical speed
	// NOTE:
	//   if altitudeRate is too small then aircraft can disappear
	//   below cliffs (with terrain collision disabled) unless it
	//   stops moving forward, which needs to happen some time in
	//   advance to not break immersion
	//   since true terrain-following is expensive, instead sample
	//   the ground height N braking distances ahead and base next
	//   VS on that
	HoverAirUpdateVerticalSpeed(u, u.pos.y - std::max(cpGroundHeight, bpGroundHeight), verticalSpeed);

	if (rules_.allowAircraftToLeaveMap || InBounds(u.pos + spd)) UnitMove(u, spd);

	return crashed;
}

void Sim::HoverAirUpdateMoveRate(Unit& u) {
	AirMover& a = u.air;
	int curMoveRate = 1;

	// currentspeed is not used correctly for vertical movement, so compensate with this hax
	if (a.aircraftState != AircraftState::Landing && a.aircraftState != AircraftState::Takeoff) {
		// CalcScriptMoveRate(speed.w, 3): std::clamp(floor(speed / maxSpeed * 3), 0, 2)
		// in floats, then the float -> int of the assignment. An infinite ratio
		// (maxSpeed 0, moving) is 2.
		const float rate = std::floor((u.speedLen / u.mover.maxSpeed) * 3.0f);
		if (std::isnan(rate)) {
			// 0 / 0. Recoil 2026.06.08 converts NaN to int: 0 on arm64, where
			// its oracle runs (INT_MIN on x86-64). From 2026.09.03 (0dc363d12)
			// it keeps the default 1.
			curMoveRate = EngineAtLeast(kEngine2026_09_03) ? 1 : 0;
		} else {
			curMoveRate = int((rate < 0.0f) ? 0.0f : ((2.0f < rate) ? 2.0f : rate));
		}
	}

	if (curMoveRate == a.lastMoveRate) return;

	a.lastMoveRate = curMoveRate;
	if (CUnitScript* script = scripts_.GetScript(u.id)) script->MoveRate(curMoveRate);
}

void Sim::HoverAirUpdate(Unit& u) {
	AirMover& a = u.air;
	const Vec3 lastSpd = u.speed;
	const Vec3 lastPos = u.pos;

	// AAirMoveType::Update
	if (a.useHeading) {
		HoverAirSetState(u, AircraftState::Takeoff);
		a.useHeading = false;
	}

	if ((u.stunned && !u.crashing) || u.beingBuilt) {
		a.wantedSpeed = Vec3();

		HoverAirUpdateAirPhysics(u);
		HoverAirHandleCollisions(u, a.collide && !u.beingBuilt && (a.aircraftState != AircraftState::Takeoff));
		return;
	}

	// allow us to stop if wanted (changes aircraft state)
	if (a.wantToStop) HoverAirExecuteStop(u);

	if (a.aircraftState != AircraftState::Crashing && u.dc.active) HoverAirDirectControl(u, lastPos);

	switch (a.aircraftState) {
		case AircraftState::Landed:   HoverAirUpdateLanded(u);   break;
		case AircraftState::Takeoff:  HoverAirUpdateTakeoff(u);  break;
		case AircraftState::Flying:   HoverAirUpdateFlying(u);   break;
		case AircraftState::Landing:  HoverAirUpdateLanding(u);  break;
		case AircraftState::Hovering: HoverAirUpdateHovering(u); break;
		case AircraftState::Crashing: {
			if (HoverAirUpdateAirPhysics(u)
					|| (std::max(0.0f, map_.HeightReal(u.pos.x, u.pos.z)) + 5.0f + u.radius) > u.pos.y) {
				KillUnitInternal(u, nullptr, true, false, -DAMAGE_AIRCRAFT_CRASHED);
			} else {
				// SPIN_DIR
				const float spin = float((u.id & 1) * 2 - 1);
				a.wantedHeading = HeadingFromVector(u.rightdir.x * spin, u.rightdir.z * spin);
				a.wantedHeight = 0.0f;
			}
			// (the crash trail is not synced)
		} break;
	}

	if (CUnitScript* script = scripts_.GetScript(u.id)) {
		if (IsZero(lastSpd) && !IsZero(u.speed)) script->StartMoving(false);
		if (!IsZero(lastSpd) && IsZero(u.speed)) script->StopMoving();
	}

	// Banking requires deltaSpeed.y = 0
	a.deltaSpeed = u.speed - lastSpd;
	a.deltaSpeed.y = 0.0f;

	// Turn and bank and move; update dirs
	HoverAirUpdateHeading(u);
	HoverAirUpdateBanking(u, a.aircraftState == AircraftState::Hovering || a.aircraftState == AircraftState::Landing);

	HoverAirHandleCollisions(u, a.collide && !u.beingBuilt && (a.aircraftState != AircraftState::Takeoff));
}

// Returns true if indicated position is a suitable landing spot
bool Sim::HoverAirCanLandAt(const Unit& u, const Vec3& pos) const {
	const AirMover& a = u.air;
	if (a.forceHeading) return true;
	if (!HoverAirCanLand(u, false)) return false;
	if (!InBounds(pos)) return false;

	if ((GetApproximateHeight(pos.x, pos.z) < 0.0f) && ((map_.waterDamage > 0.0f) || !(a.floatOnWater || a.canSubmerge))) return false;

	int mx, mz;
	GetMapPosStatic(pos, u.xsize, u.zsize, mx, mz);

	for (int z = mz; z < (mz + u.zsize); z++) {
		for (int x = mx; x < (mx + u.xsize); x++) {
			if (GroundBlockedIgnoring(x, z, u.id)) return false;
		}
	}

	return true;
}

void Sim::HoverAirForceHeading(Unit& u, int16_t h) {
	u.air.forceHeading = true;
	u.air.forcedHeading = h;
}

void Sim::HoverAirTakeoff(Unit& u) {
	if (u.air.aircraftState == AircraftState::Landed) HoverAirSetState(u, AircraftState::Takeoff);
	if (u.air.aircraftState == AircraftState::Landing) HoverAirSetState(u, AircraftState::Flying);
}

void Sim::HoverAirLand(Unit& u) {
	// switch to flying, it performs necessary checks to prepare for landing
	if (u.air.aircraftState == AircraftState::Hovering) HoverAirSetState(u, AircraftState::Flying);
}

void Sim::HoverAirHandleCollisions(Unit& u, bool checkCollisions) {
	AirMover& a = u.air;

	if (u.pos.Equals(u.mover.oldPos)) return;

	u.mover.oldPos = u.pos;

	bool hitBuilding = false;

	// check for collisions if not being built or not taking off
	// includes an extra condition for transports, which are exempt while loading
	if (!a.forceHeading && checkCollisions) {
		std::vector<int> found;
		// (CQuadField::GetUnitsExact: spherical)
		QuadSolidsExact(u.pos, u.radius + 6, found);

		for (const int id : found) {
			Unit& unit = units_[size_t(id)];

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

			// Keep them marked as recently unloaded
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

			// CSolidObject::DEFAULT_MASS
			if (unit.mass >= 1e5f || unit.immobile) {
				UnitMove(u, -dif * (dist - totRad));
				u.speed = u.speed * 0.99f;

				hitBuilding = true;
			} else {
				const float part = u.mass / (u.mass + unit.mass);
				const float colSpeed = -u.speed.Dot(dif) + unit.speed.Dot(dif);

				UnitMove(u, -dif * (dist - totRad) * (1.0f - part));
				u.speed = u.speed + (dif * colSpeed * (1.0f - part));

				if (!unit.scriptMoveCtrl) {
					SetUnitVelocityAndSpeed(unit, unit.speed - (dif * colSpeed * (part)));
					UnitMove(unit, dif * (dist - totRad) * (part));
				}
			}
		}

		// update speed.w
		u.speedLen = u.speed.Length();
	}

	if (hitBuilding && u.crashing) {
		KillUnitInternal(u, nullptr, true, false, -DAMAGE_AIRCRAFT_CRASHED);
		return;
	}

	if (u.pos.x < 0.0f) {
		UnitMove(u, Vec3(1.0f, 0.0f, 0.0f) * 0.6f);
	} else if (u.pos.x > map_.MaxX()) {
		UnitMove(u, Vec3(-1.0f, -0.0f, -0.0f) * 0.6f);
	}

	if (u.pos.z < 0.0f) {
		UnitMove(u, Vec3(0.0f, 0.0f, 1.0f) * 0.6f);
	} else if (u.pos.z > map_.MaxZ()) {
		UnitMove(u, Vec3(-0.0f, -0.0f, -1.0f) * 0.6f);
	}
}

}  // namespace barsim
