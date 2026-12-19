// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Direct control, Recoil's FPS mode: a player drives one unit with the keys and
// aims its weapons along the view. CPlayer::StartControllingUnit and
// StopControllingUnit, FPSUnitController::RecvStateUpdate and Update,
// CGroundMoveType::UpdateDirectControl, and the FPS parts of the two aircraft
// move types. The player's messages come as orders (CMD_DIRECT_CONTROL,
// CMD_DIRECT_STATE, CMD_DIRECT_RELEASE in sim.h), so they are in a match's record
// and go over the network like any order.
//
// Recoil's own mistakes are not copied: a player who leaves lets go of the unit
// (ReleaseDirectControlOf); taking and letting go do not depend on whether this
// machine draws anything; the camera is the client's, never touched here.
// Nothing here runs while no unit is controlled (directControlled_ == 0), so a
// match without it is as before. Some rules are Command's, not Recoil's: a ground unit
// without a reverse gear gets one while it is driven (DIRECT_REVERSE_SHARE), and the
// others in sim.h, among them Zero-K's jump jets for a driven walker (DIRECT_JUMP_*).
#include "barsim/sim.h"

#include <algorithm>
#include <cmath>

namespace barsim {

namespace {

// GetVectorFromHAndPExact
Vec3 VectorFromHAndP(int16_t heading, int16_t pitch) {
	const float h = float(heading) * TAANG2RAD;
	const float p = float(pitch) * TAANG2RAD;
	return Vec3(Sin(h) * Cos(p), Sin(p), Cos(h) * Cos(p));
}

int16_t WrapHeading(int v) { return int16_t(uint16_t(v)); }

int16_t ParamToShort(float v) {
	return int16_t(std::min(32767, std::max(-32768, ToInt(v))));
}

}  // namespace

int Sim::DirectController(int unitId) const {
	const Unit* u = GetUnit(unitId);
	return (u != nullptr && u->dc.active) ? u->dc.player : -2;
}

// CPlayer::StartControllingUnit (taking), RecvStateUpdate (the state), and
// StopControllingUnit (letting go). True when the order did something.
bool Sim::DirectControlOrder(Unit& u, const Command& c) {
	DirectControl& dc = u.dc;
	switch (c.id) {
		case CMD_DIRECT_CONTROL: {
			// (the first unit of the player's selection: the order goes to one unit)
			if (!directControlAllowed_ || u.isDead || u.weapons.empty()) return false;
			if (dc.active) return false;   // "player %d is already controlling unit %d"
			for (const int id : active_) {
				// one unit a player
				const Unit& other = units_[size_t(id)];
				if (other.dc.active && other.dc.player == actingPlayer_) return false;
			}
			const DirectJump jump = dc.jump;   // (a leap under way, and its wait, carry on)
			dc = DirectControl();
			dc.jump = jump;
			dc.active = true;
			dc.player = actingPlayer_;
			if (u.moveDef != nullptr && u.mover.maxReverseSpeed <= 0.0f) {
				u.mover.maxReverseSpeed = u.mover.maxSpeed * DIRECT_REVERSE_SHARE;
				dc.addedReverse = true;
			}
			++directControlled_;
			return true;
		}
		case CMD_DIRECT_STATE: {
			if (!dc.active || dc.player != actingPlayer_ || (c.numParams != 3 && c.numParams != 4)) return false;
			const uint8_t keys = uint8_t(ToInt(c.params[0]) & 255);
			// pressing the right button lets go of the target
			if (!dc.Has(DirectControl::MOUSE2) && (keys & DirectControl::MOUSE2) != 0) UnitAttackUnitInternal(u, nullptr, true, true);
			dc.keys = keys;
			dc.heading = ParamToShort(c.params[1]);
			dc.pitch = ParamToShort(c.params[2]);
			const int extra = (c.numParams == 4) ? ToInt(c.params[3]) : 0;
			dc.weaponMask = uint8_t(extra & 255);
			dc.sprint = (extra & DirectControl::SPRINT) != 0;
			dc.viewDir = VectorFromHAndP(dc.heading, dc.pitch);
			return true;
		}
		case CMD_DIRECT_RELEASE:
			if (!dc.active || dc.player != actingPlayer_) return false;
			ReleaseDirectControl(u);
			return true;
		default:
			return false;
	}
}

void Sim::ReleaseDirectControl(Unit& u) {
	if (u.dc.active) {
		// thisUnit->AttackUnit(nullptr, true, false, true)
		UnitAttackUnitInternal(u, nullptr, true, false);
		if (u.dc.addedReverse) u.mover.maxReverseSpeed = 0.0f;
		const DirectJump jump = u.dc.jump;   // (it lands all the same)
		u.dc = DirectControl();
		u.dc.jump = jump;
		--directControlled_;
	}
	if (u.isDead) EndDirectJump(u);
}

void Sim::ReleaseDirectControlOf(int player) {
	if (directControlled_ == 0) return;
	for (const int id : active_) {
		Unit& u = units_[size_t(id)];
		if (u.dc.active && u.dc.player == player) ReleaseDirectControl(u);
	}
}

// CPlayerHandler::GameFrame: every player's FPSUnitController::Update, after the
// teams' frame.
void Sim::SysPlayers() {
	if (directControlled_ == 0 && directJumps_ == 0) return;
	for (const int id : active_) {
		Unit& u = units_[size_t(id)];
		if (u.dc.jump.active) {
			if (u.isDead) EndDirectJump(u); else UpdateDirectJump(u);
		} else if (u.dc.active && !u.isDead && u.dc.Has(DirectControl::JUMP) && frame_ >= u.dc.jump.readyFrame) {
			StartDirectJump(u);
		}
		if (u.dc.active && !u.isDead) {
			UpdateDirectControlAim(u);
			// Command's armour's other half: the driven unit mends itself
			if (!u.beingBuilt && u.health < u.maxHealth) u.health = std::min(u.maxHealth, u.health + u.maxHealth * DIRECT_REPAIR_SHARE / float(GAME_SPEED));
			DirectJump& j = u.dc.jump;
			if (u.dc.sprint && frame_ >= j.sprintReady && u.moveDef != nullptr && u.moveDef->speedModClass == MoveDef::KBot) {
				j.sprintUntil = frame_ + DIRECT_SPRINT_FRAMES;
				j.sprintReady = frame_ + DIRECT_SPRINT_FRAMES + DIRECT_SPRINT_RELOAD;
			}
		}
	}
}

// Zero-K's Jump (unit_jumpjets.lua): a parabola from where the walker stands to the
// ground DIRECT_JUMP_RANGE along the way it walks (or looks, standing), refused off the
// ground, in a transport, under another script's MoveCtrl, into water deeper than it
// walks in, or where the ground along the way rises above the arc (Zero-K's wall test).
bool Sim::StartDirectJump(Unit& u) {
	const MoveDef* md = u.moveDef;
	if (md == nullptr || md->speedModClass != MoveDef::KBot || u.beingBuilt || u.stunned) return false;
	if (u.scriptMoveCtrl || u.tr.transporterId >= 0) return false;
	const float startGround = map_.HeightReal(u.pos.x, u.pos.z);
	if (std::abs(u.pos.y - startGround) > 1.0f) return false;           // cannotJumpMidair
	Vec3 way(u.speed.x, 0.0f, u.speed.z);
	if (way.SqLength() < 0.01f) way = VectorFromHAndP(u.dc.heading, 0);
	way.y = 0.0f;
	way = way.Normalized2D();
	const float edge = float(SQUARE_SIZE) * 2.0f;                         // OFF_MAP_LEEWAY
	Vec3 goal = u.pos + way * DIRECT_JUMP_RANGE;
	goal.x = std::clamp(goal.x, edge, float(map_.mapx * SQUARE_SIZE) - edge);
	goal.z = std::clamp(goal.z, edge, float(map_.mapy * SQUARE_SIZE) - edge);
	goal.y = map_.HeightReal(goal.x, goal.z);
	if (goal.y < -md->depth) return false;
	const Vec3 start(u.pos.x, std::max(u.pos.y, startGround), u.pos.z);
	const Vec3 vector = goal - start;
	const float height = DIRECT_JUMP_HEIGHT;
	const Vec3 vertex = start + vector * 0.5f + Vec3(0.0f, height, 0.0f);
	const float lineDist = std::max(vector.Length(), 0.00001f);
	const float flightDist = (vertex - start).Length() + (goal - vertex).Length();
	const float stepRaw = (DIRECT_JUMP_SPEED * lineDist / flightDist) / lineDist;
	const int duration = std::max(1, int(std::ceil(1.0f / stepRaw)));
	// no wall in between
	for (int k = 0; k <= 66; ++k) {
		const float i = float(k) * 0.015f;
		const Vec3 p = start + vector * i;
		const float arc = (1.0f - Square(2.0f * i - 1.0f)) * height;
		if (map_.HeightReal(p.x, p.z) - 30.0f > p.y + arc) return false;
	}
	DirectJump& j = u.dc.jump;
	j.active = true;
	j.landing = false;
	j.progress = 0.0f;
	j.step = 1.0f / float(duration);
	j.start = start;
	j.vector = vector;
	j.readyFrame = frame_ + duration + DIRECT_JUMP_RELOAD;
	++directJumps_;
	SetUnitMoveCtrl(u.id, true);
	UpdateDirectJump(u);
	return true;
}

// One frame of the arc: the script mover takes the walker to the next point of it in
// the next frame's script movement (Zero-K sets the position and the velocity both).
void Sim::UpdateDirectJump(Unit& u) {
	DirectJump& j = u.dc.jump;
	if (j.landing || !u.scriptMoveCtrl) { EndDirectJump(u); return; }
	j.progress = std::min(1.0f, j.progress + j.step);
	const float i = j.progress;
	const Vec3 next = j.start + j.vector * i + Vec3(0.0f, (1.0f - Square(2.0f * i - 1.0f)) * DIRECT_JUMP_HEIGHT, 0.0f);
	SetUnitMoveCtrlVelocity(u.id, next - u.pos);
	if (i >= 1.0f) j.landing = true;
}

void Sim::EndDirectJump(Unit& u) {
	DirectJump& j = u.dc.jump;
	if (!j.active) return;
	j.active = false;
	j.landing = false;
	--directJumps_;
	if (u.scriptMoveCtrl) {
		SetUnitMoveCtrlVelocity(u.id, Vec3());
		SetUnitMoveCtrl(u.id, false);
	}
	u.speed = Vec3();
	u.speedLen = 0.0f;
}

// FPSUnitController::Update: what the view runs into is the target.
void Sim::UpdateDirectControlAim(Unit& u) {
	const DirectControl& dc = u.dc;
	Vec3 relPos;
	if (CUnitScript* script = scripts_.GetScript(u.id)) relPos = script->GetPiecePos(script->AimFromWeapon(0));
	const Vec3 absPos = u.pos + (u.frontdir * relPos.z) + (u.rightdir * relPos.x) + (u.updir * relPos.y) + Vec3(0.0f, 7.0f, 0.0f);

	// target-lock onto any unit (allied, enemy, neutral, ...) that is visible
	int hitUnit = -1, hitFeature = -1;
	float hitDist = TraceRay(absPos, dc.viewDir, u.ws.maxRange, ~COLLISION_NOUNITS, u.allyTeam, &u, hitUnit, hitFeature, nullptr);
	Unit* target = (hitUnit >= 0) ? Find(hitUnit) : nullptr;
	if (target != nullptr && IsUnitInLos(*target, u.allyTeam)) {
		if (!dc.Has(DirectControl::MOUSE2)) UnitAttackUnitInternal(u, target, true, true);
		return;
	}

	hitDist = std::min(hitDist, u.ws.maxRange * 0.95f);
	const Vec3 targetPos = absPos + dc.viewDir * hitDist;
	if (dc.Has(DirectControl::MOUSE2)) return;
	// if a target position is in range, but not on the ground,
	// projectiles can gain extra flighttime and travel further
	if ((targetPos.y - map_.HeightReal(targetPos.x, targetPos.z)) > float(SQUARE_SIZE)) return;
	UnitAttackGroundInternal(u, targetPos, true, true);
}

// CGroundMoveType::UpdateDirectControl: a waypoint 100 elmos ahead or behind, the
// unit's top speed with nothing to brake for, the keys turn it.
bool Sim::UpdateDirectGroundControl(Unit& u) {
	GroundMover& m = u.mover;
	const DirectControl& dc = u.dc;
	const bool forward = dc.Has(DirectControl::FORWARD), back = dc.Has(DirectControl::BACK);
	const bool wantReverse = (back && !forward);

	const Vec3 ahead = Vec3(u.frontdir.x, 0.0f, u.frontdir.z) * Mix(100.0f, -100.0f, wantReverse ? 1.0f : 0.0f);
	const Vec3 wp = u.pos + ahead;
	m.currWayPoint = Vec3(Clamp(wp.x, 0.0f, map_.MaxX()), wp.y, Clamp(wp.z, 0.0f, map_.MaxZ()));
	m.earlyCurrWayPoint = m.currWayPoint;

	if (forward || back) {
		// (Command's sprint: the top speed raised for this order only)
		const float topSpeed = m.maxSpeed;
		if (frame_ < dc.jump.sprintUntil) m.maxSpeed *= DIRECT_SPRINT_SPEED;
		ChangeSpeed(u, (m.maxSpeed * float(forward)) + (m.maxReverseSpeed * float(back)), wantReverse, true);
		m.maxSpeed = topSpeed;
	} else {
		// not moving forward or backward, stop
		ChangeSpeed(u, 0.0f, false, true);
	}
	// (owner->heading + turnRate: a short and a float, back to a short; Command's own:
	// a ship turns by its speed)
	float turn = m.turnRate;
	if (u.moveDef != nullptr && u.moveDef->speedModClass == MoveDef::Ship && m.maxSpeed > 0.0f)
		turn *= Clamp(Fabs(m.currentSpeed) / m.maxSpeed, DIRECT_SHIP_MIN_TURN, 1.0f);
	// (UPSTREAM-SYNC da974d379, 2026.09.03: the turn rate is cut to a short first)
	if (EngineAtLeast(kEngine2026_09_03)) {
		const int unitTurnRate = int(int16_t(ToInt(turn)));
		if (dc.Has(DirectControl::LEFT)) ChangeHeading(u, WrapHeading(int(u.heading) + unitTurnRate));
		if (dc.Has(DirectControl::RIGHT)) ChangeHeading(u, WrapHeading(int(u.heading) - unitTurnRate));
		return wantReverse;
	}
	if (dc.Has(DirectControl::LEFT)) ChangeHeading(u, WrapHeading(int(float(u.heading) + turn)));
	if (dc.Has(DirectControl::RIGHT)) ChangeHeading(u, WrapHeading(int(float(u.heading) - turn)));
	return wantReverse;
}

// CHoverAirMoveType::Update under FPS control: flies along the view, the keys
// strafe; the heading follows the view.
void Sim::HoverAirDirectControl(Unit& u, const Vec3& lastPos) {
	AirMover& a = u.air;
	const DirectControl& dc = u.dc;
	HoverAirSetState(u, AircraftState::Flying);

	const Vec3 forward = dc.viewDir;
	const Vec3 right = forward.Cross(Vec3(0.0f, 1.0f, 0.0f));
	const Vec3 nextPos = lastPos + u.speed;

	const Vec3 flatForward = forward.Normalized2D();

	a.wantedSpeed = Vec3();
	a.wantedSpeed = a.wantedSpeed + (flatForward * float(dc.Has(DirectControl::FORWARD)));
	a.wantedSpeed = a.wantedSpeed - (flatForward * float(dc.Has(DirectControl::BACK)));
	a.wantedSpeed = a.wantedSpeed + (right * float(dc.Has(DirectControl::RIGHT)));
	a.wantedSpeed = a.wantedSpeed - (right * float(dc.Has(DirectControl::LEFT)));

	a.wantedSpeed = a.wantedSpeed.Normalized();
	a.wantedSpeed = a.wantedSpeed * u.mover.maxWantedSpeed;

	if (!InBounds(nextPos)) {
		// owner->SetVelocityAndSpeed(ZeroVector)
		u.speed = Vec3();
		u.speedLen = 0.0f;
	}

	HoverAirUpdateAirPhysics(u);
	a.wantedHeading = HeadingFromVector(flatForward.x, flatForward.z);
}

// CStrafeAirMoveType::Update under FPS control: W and S the elevator, A and D the
// ailerons, full throttle. True when it has flown this frame.
bool Sim::StrafeAirDirectControl(Unit& u) {
	AirMover& a = u.air;
	const DirectControl& dc = u.dc;
	StrafeAirSetState(u, AircraftState::Flying);

	if (dc.Has(DirectControl::MOUSE_FLIGHT)) {
		// Command's own mouse flight: the plane's own flying toward a point along the
		// view, higher or lower by the view's pitch; W full throttle, S slow
		const Vec3 flat = dc.viewDir.Normalized2D();
		const float ground = std::max(0.0f, map_.HeightReal(u.pos.x, u.pos.z));
		const float wanted = Clamp((u.pos.y - ground) + dc.viewDir.y * DIRECT_FLIGHT_CLIMB,
		                           a.wantedHeight * DIRECT_FLIGHT_LOWEST, a.wantedHeight * DIRECT_FLIGHT_HIGHEST);
		const Vec3 goal = u.pos + flat * 1000.0f;
		u.mover.goalPos = Vec3(Clamp(goal.x, 0.0f, map_.MaxX()), ground, Clamp(goal.z, 0.0f, map_.MaxZ()));
		StrafeAirUpdateFlying(u, wanted, dc.Has(DirectControl::BACK) ? DIRECT_FLIGHT_SLOW : DIRECT_FLIGHT_THROTTLE);
		a.maneuverState = 0;                   // MANEUVER_FLY_STRAIGHT
		StrafeAirHandleCollisions(u, a.collide && !u.beingBuilt && (a.aircraftState != AircraftState::Takeoff));
		return true;
	}

	float aileron = 0.0f;
	float elevator = 0.0f;
	elevator -= (1.0f * float(dc.Has(DirectControl::FORWARD)));
	elevator += (1.0f * float(dc.Has(DirectControl::BACK)));
	aileron += (1.0f * float(dc.Has(DirectControl::RIGHT)));
	aileron -= (1.0f * float(dc.Has(DirectControl::LEFT)));

	StrafeAirUpdateAirPhysics(u, 0.0f, elevator, aileron, 1.0f, u.frontdir);
	a.maneuverState = 0;                   // MANEUVER_FLY_STRAIGHT
	StrafeAirHandleCollisions(u, a.collide && !u.beingBuilt && (a.aircraftState != AircraftState::Takeoff));
	return true;
}

}  // namespace barsim
