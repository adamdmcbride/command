// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Ground unit movement: a port of the rules in Recoil's CGroundMoveType and
// its default path controller, so units accelerate, turn, brake and arrive
// the way they do in BAR. Function names match the originals to keep the two
// easy to compare.
//
// Checked against real Recoil traces (see sim/README.md): plain, stopped,
// queued and turn-around moves agree to within a thousandth of an elmo on
// flat ground and a hundredth on a hill.
//
// Steering around other units and collisions live in collisions.cpp.
//
// Not ported yet (slice 1 leaves these out on purpose):
//   - collisions with map features, crushing
//   - skidding, falling, impulses, transports
#include "barsim/sim.h"

#include <algorithm>
#include <limits>

namespace barsim {

namespace {

constexpr float WAYPOINT_RADIUS = 1.25f * float(SQUARE_SIZE);
constexpr int MAX_IDLING_SLOWUPDATES = 16;
constexpr int PF_REPATH_DELAY_FRAMES = 60;     // modrules system.pfRepathDelayInFrames
constexpr int PF_REPATH_MAX_RATE_FRAMES = 150; // modrules system.pfRepathMaxRateInFrames
constexpr float CMP_EPS = 1e-4f;
constexpr float INF = std::numeric_limits<float>::infinity();

// Recoil's Sign(): zero counts as negative, so the result is always -1 or +1.
int SignPM(int v) { return (v > 0) ? 1 : -1; }
float SignPM(float v) { return (v > 0.0f) ? 1.0f : -1.0f; }

int16_t WrapHeading(int v) { return int16_t(uint16_t(v)); }

float BrakingDistance(float speed, float rate) {
	const float time = speed / std::max(rate, 0.001f);
	return 0.5f * rate * time * time;
}

float Floorf(float v) {
	const float t = float(ToInt64(v));
	return (t > v) ? t - 1.0f : t;
}

bool EpsZero(float v, float eps) { return Fabs(v) <= eps * std::max(Fabs(v), 1.0f); }

// 0 = south (+Z), 1 = east (+X), 2 = north, 3 = west
int FacingFromHeading(int16_t heading) {
	if (heading >= 0) {
		if (heading < 8192) return 0;
		if (heading < 24576) return 1;
		return 2;
	}
	if (heading >= -8192) return 0;
	if (heading >= -24576) return 3;
	return 2;
}

float GetDeltaSpeed(float targetSpeed, float currentSpeed, float maxAccRate, float maxDecRate, bool wantReverse, bool isReversing) {
	const int targetSpeedSign = SignPM(int(!wantReverse) * 2 - 1);
	const int currentSpeedSign = SignPM(int(!isReversing) * 2 - 1);
	const float speeds[2] = {targetSpeed * float(targetSpeedSign), currentSpeed * float(currentSpeedSign)};
	const float rawSpeedDiff = speeds[isReversing] - speeds[1 - isReversing];
	const float absSpeedDiff = std::max(rawSpeedDiff, -rawSpeedDiff);
	const float modAccRate = std::min(absSpeedDiff, maxAccRate);
	const float modDecRate = std::min(absSpeedDiff, maxDecRate);
	// mix(modAccRate, -modDecRate, (rawSpeedDiff < 0.0f)), with its arithmetic:
	// v1 + (v2 - v1) * a is not always v2 to the last bit
	const float deltaSpeed = Mix(modAccRate, -modDecRate, (rawSpeedDiff < 0.0f) ? 1.0f : 0.0f);
	return deltaSpeed * float(currentSpeedSign);
}

// Turn with inertia: the turn speed ramps by maxTurnAccel per frame and
// starts braking early enough to stop on the wanted heading.
// UPSTREAM-SYNC da974d379 (2026.09.03, truncateBrake): the brake distance is cut to a short
// (FloatToHeading) before it is added to the heading; before, the float sum was cut, which
// rounds the other way when the sum and the brake distance differ in sign.
int16_t GetDeltaHeading(int16_t newHeading, int16_t oldHeading, float maxTurnSpeed, float maxTurnAccel, float turnBrakeDist, float* curTurnSpeedPtr,
                        bool truncateBrake = false) {
	float curTurnSpeed = *curTurnSpeedPtr;
	const float absTurnSpeed = Fabs(curTurnSpeed);
	const int brakeDistFactor = (absTurnSpeed >= maxTurnAccel) ? 1 : 0;
	const int16_t stopTurnHeading = truncateBrake
		? WrapHeading(int(oldHeading) + int(int16_t(ToInt(turnBrakeDist * SignPM(curTurnSpeed)))) * brakeDistFactor)
		: WrapHeading(ToInt(float(oldHeading) + (turnBrakeDist * SignPM(curTurnSpeed) * float(brakeDistFactor))));
	const int16_t curDeltaHeading = WrapHeading(int(newHeading) - int(stopTurnHeading));

	const float step = float(SignPM(int(curDeltaHeading))) * std::min(Fabs(float(curDeltaHeading)), maxTurnAccel);
	if (brakeDistFactor == 0) curTurnSpeed = step; else curTurnSpeed += step;

	*curTurnSpeedPtr = Clamp(curTurnSpeed, -maxTurnSpeed, maxTurnSpeed);
	return int16_t(ToInt(*curTurnSpeedPtr));
}

}  // namespace

// ---- orientation and ground contact -------------------------------------

float Sim::GroundHeight(const Unit& u, const Vec3& p) const {
	const float gh = map_.HeightReal(p.x, p.z);
	if (u.moveDef != nullptr && u.moveDef->FloatOnWater()) {
		// floaters ride at their waterline wherever the ground is submerged
		// (GetGroundHeight: the move class's where it overrides, else the definition's)
		const float wh = -(u.moveDef->overrideUnitWaterline ? u.moveDef->waterline : u.def->waterline) * float(gh <= 0.0f);
		return std::max(gh, wh);
	}
	return gh;
}

void Sim::UpdateDirVectors(Unit& u) {
	const bool onGround = (u.pos.y - map_.HeightReal(u.pos.x, u.pos.z)) <= 0.01f;
	UpdateDirVectors(u, (u.moveDef != nullptr) && !u.def->upright && onGround);
}

// CSolidObject::UpdateDirVectors(useGroundNormal, useObjectNormal, smoothing)
void Sim::UpdateDirVectors(Unit& u, bool useGroundNormal, bool useObjectNormal) {
	UpdateDirVectorsSmoothed(u, useGroundNormal, useObjectNormal, u.def->upDirSmoothing);
}

void Sim::UpdateDirVectorsSmoothed(Unit& u, bool useGroundNormal, bool useObjectNormal, float dirSmoothing) {

	// CSolidObject::GetWantedUpDir, keeping the engine's mix() arithmetic
	const Vec3 up(0.0f, 1.0f, 0.0f);
	const Vec3 groundUp = map_.SmoothNormal(u.pos.x, u.pos.z);
	const Vec3 objectUp = Mix(up, u.updir, useObjectNormal ? 1.0f : 0.0f);
	const Vec3 targetUp = Mix(objectUp, groundUp, useGroundNormal ? 1.0f : 0.0f);
	const Vec3 uDir = Mix(targetUp, u.updir, dirSmoothing).Normalized();

	// heading basis about +Y, then rotated from +Y onto uDir
	const Vec3 fDir = VectorFromHeading(u.heading);
	const Vec3 rDir(-fDir.z, 0.0f, fDir.x);

	Vec3 q(uDir.z, 0.0f, -uDir.x);
	float r = 1.0f + uDir.y;
	const float sqn = q.x * q.x + q.y * q.y + q.z * q.z + r * r;
	if (!(sqn < 1e-12f)) {
		const float inv = ISqrt(sqn);
		q = q * inv;
		r *= inv;
	}
	auto rotate = [&](const Vec3& v) {
		return q * (2.0f * q.Dot(v)) + v * (r * r - q.Dot(q)) + q.Cross(v) * (2.0f * r);
	};
	u.frontdir = rotate(fDir);
	u.rightdir = rotate(rDir);
	u.updir = uDir;
	SYNC_DIRS(u, u.id);
}

bool Sim::SquareOpenForMove(const Unit& u, const Vec3& pos, SubmersibleCollider* collider) const {
	const int sx = ToSquare(pos.x / float(SQUARE_SIZE));
	const int sz = ToSquare(pos.z / float(SQUARE_SIZE));
	if (pos.x < 0.0f || pos.z < 0.0f || !map_.SquareInMap(sx, sz)) return false;
	// terrain under the center square only, structures under the footprint.
	// The direction is passed as it is, not normalised, as the engine does.
	// (lane M: the virtual collider goes to the square first, whatever the terrain says)
	if (collider != nullptr) collider->MoveTo(*u.moveDef, map_, sx, sz);
	const float speedMod = SquareSpeedMod(*u.moveDef, map_, rules_, sx, sz, pos - u.pos);
	if (speedMod <= 0.0f) return false;
	if (collider != nullptr) {
		// (lane M) MoveDef::TestMovePositionForObjects with the collider at the
		// square: RangeIsBlockedTempNum, every second square
		const MoveDef& md = *u.moveDef;
		const int bits = objectQuery_.RangeIsBlockedWithHeights(md, sx - md.xsizeh, sx + md.xsizeh, sz - md.zsizeh, sz + md.zsizeh, collider->y, collider->cache);
		if ((bits & qtpfs::BLOCK_STRUCTURE) != 0) return false;
	} else {
		for (int z = sz - u.moveDef->zsizeh; z <= sz + u.moveDef->zsizeh; ++z) {
			for (int x = sx - u.moveDef->xsizeh; x <= sx + u.moveDef->xsizeh; ++x) {
				if (map_.SquareInMap(x, z) && StructureAt(x, z, u)) return false;
			}
		}
	}
	// MoveDef::TestMovePositionForObjects: a unit that is not in an exit-only
	// zone (a factory's yard) may not step into one
	if (pathLayers_.Valid()) {
		const qtpfs::NodeLayer& layer = pathLayers_.GetLayer(UnitPathType(u));
		const bool inExitOnlyZone = layer.IsInExitOnly(ToSquare(u.pos.x / float(SQUARE_SIZE)), ToSquare(u.pos.z / float(SQUARE_SIZE)));
		if (!inExitOnlyZone && layer.IsInExitOnly(sx, sz)) return false;
	}
	return true;
}

// ---- goals and paths ----------------------------------------------------

float Sim::MinGoalDistSq(const Unit& u) const {
	const GroundMover& m = u.mover;
	const bool hasMoveCmd = u.queue.empty() || u.queue.front().id == CMD_MOVE || u.queue.front().id == CMD_FIGHT;
	const float radius = m.goalRadius + m.extraRadius;
	// a unit stuck near its goal accepts a wider arrival radius over time
	return hasMoveCmd ? Square(radius * float(m.numIdlingSlowUpdates + 1)) : Square(radius);
}

void Sim::StartMoving(Unit& u, const Vec3& moveGoalPos, float moveGoalRadius) {
	GroundMover& m = u.mover;
	// widen the goal by the footprint when standing on it would overlap
	// something impassable
	const float deltaRadius = std::max(0.0f, m.ownerRadius - moveGoalRadius);

	// (moveGoalPos * XZVector: below the water line its y is -0; it reaches the
	// sync checksum as a waypoint)
	m.goalPos = moveGoalPos.TimesXZ();
	m.goalPos.x = Clamp(m.goalPos.x, 0.0f, float((map_.mapx - 1) * SQUARE_SIZE));
	m.goalPos.z = Clamp(m.goalPos.z, 0.0f, float((map_.mapy - 1) * SQUARE_SIZE));
	m.goalRadius = moveGoalRadius;

	const bool goalOpen = path_.SquareOpen(*u.moveDef, ToSquare(m.goalPos.x / float(SQUARE_SIZE)), ToSquare(m.goalPos.z / float(SQUARE_SIZE)));
	m.extraRadius = deltaRadius * (goalOpen ? 0.0f : 1.0f);

	m.atGoal = (m.goalPos.SqDistance2D(u.pos) < Square(m.goalRadius + m.extraRadius));
	m.atEndOfPath = false;
	m.lastWaypoint = false;
	m.useMainHeading = false;
	m.progress = MoveProgress::Active;
	m.numIdlingUpdates = 0;
	m.numIdlingSlowUpdates = 0;
	m.currWayPointDist = 0.0f;
	m.prevWayPointDist = 0.0f;
	m.pathingArrived = false;
	m.pathingFailed = false;
	if (m.atGoal) return;

	ReRequestPath(u, true);
	m.bestReattemptedLastWaypointDist = INF;
}

// CGroundMoveType::StartEngine
void Sim::StartEngine(Unit& u) {
	GroundMover& m = u.mover;
	if (m.pathID == 0) {
		m.pathID = GetNewPath(u);
	} else {
		if (m.nextPathId != 0) {
			pathManager_.DeletePath(m.nextPathId);
		}
		m.nextPathId = GetNewPath(u);

		// This can happen if the current path has not been resolved yet and the pathing system has
		// decided to optimize by updating the existing search request.
		if (m.nextPathId == m.pathID) {
			m.nextPathId = 0;
		}
	}
}

// CGroundMoveType::StopEngine
void Sim::StopEngine(Unit& u) {
	GroundMover& m = u.mover;
	if (m.pathID != 0 || m.nextPathId != 0) {
		if (m.pathID != 0) {
			pathManager_.DeletePath(m.pathID);
			m.pathID = 0;
		}
		if (m.nextPathId != 0) {
			pathManager_.DeletePath(m.nextPathId);
			m.nextPathId = 0;
		}
	}
	m.wantedSpeed = 0.0f;
	m.limitSpeedForTurning = 0;
	m.bestReattemptedLastWaypointDist = INF;
}

// CGroundMoveType::~CGroundMoveType
void Sim::DeleteUnitPaths(Unit& u) {
	GroundMover& m = u.mover;
	if (m.nextPathId != 0) {
		pathManager_.DeletePath(m.nextPathId, true);
	}
	if (m.pathID != 0) {
		pathManager_.DeletePath(m.pathID, true);
	}
	if (m.deletePathId != 0) {
		pathManager_.DeletePath(m.deletePathId);
	}
	m.nextPathId = m.pathID = m.deletePathId = 0;
}

void Sim::StopMoving(Unit& u) {
	GroundMover& m = u.mover;
	if (!m.atGoal) {
		// the new goal is where full braking will bring the unit to rest
		const float dist = BrakingDistance(m.currentSpeed, m.decRate);
		const float sign = m.reversing ? -1.0f : 1.0f;
		// (Here(): pos * XZVector + flatFrontDir * dist * sign, whose y can be -0;
		// flatFrontDir has frontdir.y's zero)
		m.goalPos = u.pos.TimesXZ() + m.flatFrontDir * (dist * sign);
		m.currWayPoint = m.goalPos;
		SYNC_F3(m.goalPos, u.id);
		m.earlyCurrWayPoint = m.goalPos;
	}
	StopEngine(u);
	m.atGoal = true;
	m.useMainHeading = false;
	m.progress = MoveProgress::Done;
}

void Sim::Arrived(Unit& u) {
	GroundMover& m = u.mover;
	if (m.progress != MoveProgress::Active) return;
	if (listener_ != nullptr) listener_->UnitArrivedAtGoal(u.id);   // lane L: eventHandler.UnitArrivedAtGoal
	StopEngine(u);
	m.progress = MoveProgress::Done;
	ExecuteQueue(u);                   // lets the order logic finish or continue
}

void Sim::Fail(Unit& u) {
	StopEngine(u);
	u.mover.progress = MoveProgress::Failed;
	if (listener_ != nullptr) listener_->UnitMoveFailed(u.id);   // lane L: eventHandler.UnitMoveFailed
}

// CGroundMoveType::GetNewPath: creates a path to the goal.
unsigned int Sim::GetNewPath(Unit& u) {
	GroundMover& m = u.mover;
	unsigned int newPathID = 0;

	if (m.useRawMovement)
		return newPathID;

	// avoid frivolous requests if called from outside StartMoving*()
	if ((u.pos - m.goalPos).SqLength2D() <= Square(m.goalRadius + m.extraRadius))
		return newPathID;

	const qtpfs::PathOwner owner{u.id, u.team};
	if ((newPathID = pathManager_.RequestPath(&owner, UnitPathType(u), u.pos, m.goalPos, m.goalRadius + m.extraRadius, true)) != 0) {
		m.atGoal = false;
		m.atEndOfPath = false;
		m.lastWaypoint = false;

		m.earlyCurrWayPoint = m.currWayPoint = pathManager_.NextWayPoint(&owner, newPathID, 0, u.pos, std::max(WAYPOINT_RADIUS, m.currentSpeed * 1.05f), true);
		SYNC_F3(m.currWayPoint, u.id);
		m.earlyNextWayPoint = m.nextWayPoint = pathManager_.NextWayPoint(&owner, newPathID, 0, m.currWayPoint, std::max(WAYPOINT_RADIUS, m.currentSpeed * 1.05f), true);
		SYNC_F3(m.nextWayPoint, u.id);
	} else {
		Fail(u);
	}

	return newPathID;
}

// CGroundMoveType::ReRequestPath
void Sim::ReRequestPath(Unit& u, bool forceRequest) {
	GroundMover& m = u.mover;
	if (forceRequest) {
		StartEngine(u);
		m.wantRepath = false;
		m.lastRepathFrame = frame_;
		return;
	}

	if (!m.wantRepath) {
		m.wantRepath = true;
		m.wantRepathFrame = frame_;
		m.bestLastWaypointDist = INF;
	}
}

// CGroundMoveType::SyncWaypoints
void Sim::SyncWaypoints(Unit& u) {
	GroundMover& m = u.mover;
	// (bitExactEquals compares floats)
	SYNC_ONLY(if (!m.currWayPoint.Same(m.earlyCurrWayPoint)) SYNC_F3(m.earlyCurrWayPoint, u.id);)
	SYNC_ONLY(if (!m.nextWayPoint.Same(m.earlyNextWayPoint)) SYNC_F3(m.earlyNextWayPoint, u.id);)
	m.currWayPoint = m.earlyCurrWayPoint;
	m.nextWayPoint = m.earlyNextWayPoint;
}

void Sim::SetWaypointDir(Unit& u, const Vec3& cwp) {
	const Vec3& opos = u.pos;
	// The comparison is relative to the coordinates, so far from the origin a
	// waypoint closer than about a ten-thousandth of its coordinate no longer
	// changes the direction. The division is exact, unlike Normalized().
	if (!EpsEqual(cwp.x, opos.x, CMP_EPS) || !EpsEqual(cwp.z, opos.z, CMP_EPS)) {
		const Vec3 waypointVec = (cwp - opos).Flat();
		u.mover.waypointDir = waypointVec / waypointVec.Length();
	}
}

// CGroundMoveType::CanSetNextWayPoint
bool Sim::CanSetNextWayPoint(Unit& u) {
	GroundMover& m = u.mover;
	if (m.pathID == 0) return false;
	if (m.atEndOfPath) return false;

	const Vec3& pos = u.pos;
	Vec3& cwp = m.earlyCurrWayPoint;
	Vec3& nwp = m.earlyNextWayPoint;

	// QTPFS ONLY PATH
	if (pathManager_.PathUpdated(m.pathID)) {
		// path changed while we were following it (eg. due
		// to terrain deformation) in between two waypoints
		// but still has the same ID; in this case (which is
		// specific to QTPFS) we don't go through GetNewPath
		const qtpfs::PathOwner owner{u.id, u.team};
		cwp = pathManager_.NextWayPoint(&owner, m.pathID, 0, pos, std::max(WAYPOINT_RADIUS, m.currentSpeed * 1.05f), true);
		nwp = pathManager_.NextWayPoint(&owner, m.pathID, 0, cwp, std::max(WAYPOINT_RADIUS, m.currentSpeed * 1.05f), true);

		m.currWayPointDist = cwp.Distance2D(pos);
		SetWaypointDir(u, cwp);
		m.wantRepath = false;

		pathManager_.ClearPathUpdated(m.pathID);
	}

	// temporary waypoints: move on as soon as the real path is there
	if (m.earlyCurrWayPoint.y == -1.0f || m.earlyNextWayPoint.y == -1.0f)
		return true;

	const float cwpDistSq = cwp.SqDistance2D(pos);
	// within a square of the waypoint: always move on to the next one
	const bool allowSkip = (cwpDistSq < Square(float(SQUARE_SIZE - 1)));
	if (!allowSkip) {
		// a collision may have asked to skip this waypoint regardless of turning
		const bool skipRequested = (m.earlyCurrWayPoint.y == -2.0f || m.earlyNextWayPoint.y == -2.0f);
		if (!skipRequested) {
			// Turn-radius check: a waypoint outside the turning circle can be
			// steered toward and passed without slowing, so keep it. The circle's
			// DIAMETER is used to avoid snaking trajectories.
			const float dirSign = m.reversing ? -1.0f : 1.0f;
			const float framesToTurn = float(CIRCLE_DIVS) / m.turnRate;
			const float turnRadius = std::max((m.currentSpeed * framesToTurn) * INVPI2, m.currentSpeed * 1.05f) * 2.0f;
			const float waypointDot = Clamp(m.waypointDir.Dot(m.flatFrontDir * dirSign), -1.0f, 1.0f);

			if (m.currWayPointDist > turnRadius) return false;
			// inside the circle but straight ahead and not reached within a tick
			if (m.currWayPointDist > std::max(float(SQUARE_SIZE), m.currentSpeed * 1.05f) && waypointDot >= 0.995f) return false;
		}

		{
			const Vec3 targetPos = nwp;

			// only skip ahead if the straight line to the next waypoint is
			// clear: owner->moveDef->DoRawSearch(owner, owner->moveDef, pos,
			// targetPos, 0, true, true, false, nullptr, nullptr, nullptr, thread).
			// The owner is the collider there and never blocks itself.
			BlockSelf(u, -1);
			const bool rangeTest = qtpfs::DoRawSearch(pathManager_.GetSearchContext(), pathLayers_.GetLayer(UnitPathType(u)),
			                                          pos, targetPos, 0.0f, true, true, false, nullptr, nullptr, nullptr);
			BlockSelf(u, +1);

			if (!rangeTest) return false;
		}
	}

	{
		const float curGoalDistSq = (m.earlyCurrWayPoint - m.goalPos).SqLength2D();
		const float minGoalDistSq = MinGoalDistSq(u);
		// triggers arrival on a later update
		m.atEndOfPath |= (curGoalDistSq <= minGoalDistSq);

		if (!m.atEndOfPath) {
			m.lastWaypoint |= (m.earlyCurrWayPoint.Same(m.earlyNextWayPoint)
			                && pathManager_.CurrentWaypointIsUnreachable(m.pathID)
			                && (cwpDistSq <= minGoalDistSq));
			if (m.lastWaypoint) {
				// incomplete path and its last valid waypoint has been reached
				m.pathingFailed = true;
				return false;
			}
		}
	}

	if (m.atEndOfPath) {
		m.earlyCurrWayPoint = m.goalPos;
		m.earlyNextWayPoint = m.goalPos;
		return false;
	}
	return true;
}

// CGroundMoveType::SetNextWayPoint
void Sim::SetNextWayPoint(Unit& u) {
	GroundMover& m = u.mover;
	if (CanSetNextWayPoint(u)) {
		const qtpfs::PathOwner owner{u.id, u.team};
		int update = 1;
		while (update-- > 0) {
			m.earlyCurrWayPoint = m.earlyNextWayPoint;
			m.earlyNextWayPoint = pathManager_.NextWayPoint(&owner, m.pathID, 0, m.earlyCurrWayPoint, std::max(WAYPOINT_RADIUS, m.currentSpeed * 1.05f), true);
			update += (m.earlyCurrWayPoint.y == (-1.f) && m.earlyNextWayPoint.y != (-1.f));
		}

		if (m.limitSpeedForTurning > 0) --m.limitSpeedForTurning;
		m.wantRepath = false;          // the waypoints just changed; no delayed re-path
	}

	if (m.earlyNextWayPoint.x == -1.0f && m.earlyNextWayPoint.z == -1.0f) {
		m.pathingFailed = true;
		return;
	}

	// a structure appeared on the route since the path was made: plan again
	// (CMoveMath::SquareIsBlocked with the owner as collider)
	const MoveDef& md = *u.moveDef;
	BlockSelf(u, -1);
	const bool cwpFree = path_.SquareStructureFree(md, ToSquare(m.earlyCurrWayPoint.x / float(SQUARE_SIZE)), ToSquare(m.earlyCurrWayPoint.z / float(SQUARE_SIZE)));
	const bool nwpFree = path_.SquareStructureFree(md, ToSquare(m.earlyNextWayPoint.x / float(SQUARE_SIZE)), ToSquare(m.earlyNextWayPoint.z / float(SQUARE_SIZE)));
	BlockSelf(u, +1);
	if (cwpFree && nwpFree) return;

	ReRequestPath(u, false);
}

bool Sim::WantReverse(const Unit& u, const Vec3& wpDir, const Vec3& ffDir) const {
	const GroundMover& m = u.mover;
	if (!m.canReverse) return false;
	if (m.maxReverseSpeed <= 0.0f) return false;
	if (m.maxSpeed <= 0.0f) return true;
	if (m.accRate <= 0.0f || m.decRate <= 0.0f || m.turnRate <= 0.0f) return false;
	if (wpDir.Dot(ffDir) >= 0.0f) return false;

	// estimate time to goal driving forward versus in reverse (in frames)
	const float goalDist = (m.goalPos - u.pos).Length2D();
	const float goalFwdETA = goalDist / m.maxSpeed;
	const float goalRevETA = goalDist / m.maxReverseSpeed;

	const float waypointAngle = Clamp(wpDir.Dot(u.frontdir), -1.0f, 0.0f);
	const float turnAngleDeg = LibmAcos(waypointAngle) * RAD_TO_DEG;          // [90, 180]
	const float fwdTurnAngle = (turnAngleDeg / 360.0f) * float(CIRCLE_DIVS);
	const float revTurnAngle = float(MAX_HEADING) - fwdTurnAngle;

	// units start accelerating before finishing the turn, so subtract something
	const float turnTimeMod = 5.0f;
	const float fwdTurnAngleTime = std::max(0.0f, (fwdTurnAngle / m.turnRate) - turnTimeMod);
	const float revTurnAngleTime = std::max(0.0f, (revTurnAngle / m.turnRate) - turnTimeMod);

	const float apxFwdSpdAfterTurn = std::max(0.0f, m.currentSpeed - 0.125f * (fwdTurnAngleTime * m.decRate));
	const float apxRevSpdAfterTurn = std::max(0.0f, m.currentSpeed - 0.125f * (revTurnAngleTime * m.decRate));

	const float rev = m.reversing ? 1.0f : 0.0f;
	const float fwdDecTime = (rev * apxFwdSpdAfterTurn) / m.decRate;
	const float revDecTime = ((1.0f - rev) * apxRevSpdAfterTurn) / m.decRate;
	const float fwdAccTime = (m.maxSpeed - (1.0f - rev) * apxFwdSpdAfterTurn) / m.accRate;
	const float revAccTime = (m.maxReverseSpeed - rev * apxRevSpdAfterTurn) / m.accRate;

	const float fwdETA = goalFwdETA + fwdTurnAngleTime + fwdAccTime + fwdDecTime;
	const float revETA = goalRevETA + revTurnAngleTime + revDecTime + revAccTime;
	return fwdETA > revETA;
}

// ---- per-frame phases ----------------------------------------------------

// CGroundMoveType::UpdateTraversalPlan over all units, in three parts. The middle
// one, steering around other units, is most of it: it reads where the others are
// (which no part changes) and writes the unit's own steering only, so workers share
// it out. The other two ask the path manager about the unit's own paths.
void Sim::UpdateTraversalPlans() {
	const size_t count = active_.size();
	traversal_.assign(count, 0);
	for (size_t i = 0; i < count; ++i) {
		Unit& u = units_[size_t(active_[i])];
		// (a unit a player drives follows no path: UpdateOwnerAccelAndHeading)
		if (u.moveDef != nullptr && AdoptNextPath(u) && !u.dc.active) traversal_[i] = 1;
	}
	collisionScratch_.resize(size_t(workers_.Threads()));
	SnapshotQuads(false);
	workers_.Run(count, 16, 64, [this](int worker, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) {
			// (sets lastAvoidanceDir, the steering direction)
			if (traversal_[i] != 0) UpdateObstacleAvoidance(units_[size_t(active_[i])], collisionScratch_[size_t(worker)]);
		}
	});
	for (size_t i = 0; i < count; ++i) {
		if (traversal_[i] != 0) FollowPath(units_[size_t(active_[i])]);
	}
}

void Sim::UpdateTraversalPlan(Unit& u) {
	if (!AdoptNextPath(u) || u.dc.active) return;
	collisionScratch_.resize(size_t(workers_.Threads()));
	SnapshotQuads(false);
	UpdateObstacleAvoidance(u, collisionScratch_[0]);
	FollowPath(u);
}

bool Sim::AdoptNextPath(Unit& u) {
	// (a unit under Spring.MoveCtrl is off the ground move system: script_move.cpp)
	if (u.scriptMoveCtrl) return false;
	GroundMover& m = u.mover;
	// this frame's working copy of the synced waypoints
	m.earlyCurrWayPoint = m.currWayPoint;
	m.earlyNextWayPoint = m.nextWayPoint;

	if (m.nextPathId != 0) {
		const qtpfs::PathOwner owner{u.id, u.team};
		const Vec3 tempWaypoint = pathManager_.NextWayPoint(&owner, m.nextPathId, 0, u.pos, std::max(WAYPOINT_RADIUS, m.currentSpeed * 1.05f), true);

		// the replacement path is ready: switch to it
		if (tempWaypoint.y != (-1.f)) {
			if (!m.useRawMovement) {
				m.earlyCurrWayPoint = tempWaypoint;
				m.earlyNextWayPoint = pathManager_.NextWayPoint(&owner, m.nextPathId, 0, m.earlyCurrWayPoint, std::max(WAYPOINT_RADIUS, m.currentSpeed * 1.05f), true);
				m.lastWaypoint = false;
				m.wantRepath = false;
				m.atEndOfPath = false;
			}

			m.deletePathId = m.pathID;
			m.pathID = m.nextPathId;
			m.nextPathId = 0;
		}
	}

	if (u.tr.transporterId >= 0) return false;
	if (u.tr.falling) return false;
	if (u.stunned || u.beingBuilt) {
		m.setHeading = 3;
		return false;
	}
	// thrown by an impulse (skid.cpp): no steering until it has come to rest
	return !u.cs.skidding;
}

void Sim::FollowPath(Unit& u) {
	GroundMover& m = u.mover;

	if (m.pathID == 0) {               // WantToStop(): nothing to follow, come to a stop
		m.earlyCurrWayPoint.y = -1.0f;
		m.earlyNextWayPoint.y = -1.0f;
		m.setHeading = 2;
		// (ChangeMainHeadingEvent: SetMainHeading in the event phase)
		m.mainHeadingEvent = true;
		return;
	}

	const Vec3& opos = u.pos;
	const Vec3& ovel = u.speed;
	const Vec3& ffd = m.flatFrontDir;

	m.prevWayPointDist = m.currWayPointDist;
	m.currWayPointDist = m.earlyCurrWayPoint.Distance2D(opos);

	{
		// Uses the unit's position, not the waypoint. Units faster than the
		// goal radius per frame can overshoot; the last two conditions catch
		// the frame on which the goal is crossed.
		const float curGoalDistSq = (opos - m.goalPos).SqLength2D();
		const float minGoalDistSq = MinGoalDistSq(u);
		const float spdGoalDistSq = Square(m.currentSpeed * 1.05f);
		const float toGoalNow = ffd.Dot(m.goalPos - opos);
		const float toGoalNext = ffd.Dot(m.goalPos - (opos + ovel));

		m.atGoal |= (curGoalDistSq <= minGoalDistSq);
		m.atGoal |= ((curGoalDistSq <= spdGoalDistSq) && !m.reversing && (toGoalNow > 0.0f && toGoalNext <= 0.0f));
		m.atGoal |= ((curGoalDistSq <= spdGoalDistSq) && m.reversing && (toGoalNow < 0.0f && toGoalNext >= 0.0f));
		m.atEndOfPath |= m.atGoal;
	}

	if (!m.atGoal) {
		const int idling = m.idling ? 1 : 0;
		m.numIdlingUpdates -= ((m.numIdlingUpdates > 0) ? 1 : 0) * (1 - idling);
		m.numIdlingUpdates += ((m.numIdlingUpdates < MAX_HEADING) ? 1 : 0) * idling;
	}

	// the path was replaced under the unit (same id): there is more to follow
	if (m.atEndOfPath && !m.atGoal)
		m.atEndOfPath = !pathManager_.PathUpdated(m.pathID);

	if (!m.atEndOfPath && !m.useRawMovement) {
		SetNextWayPoint(u);
	} else if (m.atGoal) {
		m.pathingArrived = true;
	}

	// direction to the waypoint, set AFTER a possible waypoint change
	SetWaypointDir(u, m.earlyCurrWayPoint);

	m.headingEvent = true;
	m.headingEventTarget = HeadingFromVector(m.lastAvoidanceDir.x, m.lastAvoidanceDir.z);
	m.setHeading = 1;
}

void Sim::ChangeHeading(Unit& u, int16_t newHeading) {
	if (u.tr.transporterId >= 0) return;
	GroundMover& m = u.mover;
	m.wantedHeading = newHeading;
	const bool useGroundNormal = !u.def->upright && u.onGround;
	if (u.heading == m.wantedHeading) {
		UpdateDirVectors(u, useGroundNormal, u.inAir);
		return;
	}
	int16_t rawDeltaHeading = GetDeltaHeading(m.wantedHeading, u.heading, m.turnRate, m.turnAccel,
	                                          BrakingDistance(m.turnSpeed, m.turnAccel), &m.turnSpeed, EngineAtLeast(kEngine2026_09_03));
	// no orientation changes if not on ground (GMTDefaultPathController;
	// the turn speed it keeps is zeroed as well)
	if (u.inAir) {
		rawDeltaHeading = 0;
		m.turnSpeed = 0.0f;
	}
	u.heading = WrapHeading(int(u.heading) + int(rawDeltaHeading));
	SYNC_SHORT(u.heading, u.id);
	UpdateDirVectors(u, useGroundNormal, u.inAir);
	// CSolidObject::SetHeading: UpdateDirVectors, then UpdateMidAndAimPos
	UpdateMidAndAimPos(u);
	m.flatFrontDir = u.frontdir.TimesXZ().Normalized();
}

void Sim::ChangeSpeed(Unit& u, float newWantedSpeed, bool wantReverse, bool fpsMode) {
	GroundMover& m = u.mover;

	// shortcut: already (almost) standing still and asked to stop
	m.wantedSpeed = newWantedSpeed;
	if (m.wantedSpeed <= 0.0f && m.currentSpeed < 0.01f) {
		m.deltaSpeed = -m.currentSpeed;
		return;
	}

	// first the unrestricted speed, then terrain and turning restrictions
	float targetSpeed = Mix(m.maxSpeed, m.maxReverseSpeed, wantReverse ? 1.0f : 0.0f);

	if (m.wantedSpeed > 0.0f) {
		const UnitDef& ud = *u.def;
		const MoveDef& md = *u.moveDef;

		// only the center square counts for the current terrain speed
		float groundSpeedMod = PosSpeedMod(md, map_, rules_, u.pos, m.flatFrontDir);
		// stuck on an impassable square: allow moving off it toward a passable one
		if (groundSpeedMod == 0.0f) {
			groundSpeedMod = PosSpeedMod(md, map_, rules_, u.pos + m.flatFrontDir * float(SQUARE_SIZE), m.flatFrontDir);
		}
		m.terrainSpeedMod = groundSpeedMod;

		const float curGoalDistSq = (u.pos - m.goalPos).SqLength2D();
		const float minGoalDistSq = Square(BrakingDistance(m.currentSpeed, m.decRate));

		const Vec3 waypointDif = Mix(m.waypointDir, -m.waypointDir, m.reversing ? 1.0f : 0.0f);
		const int16_t turnDeltaHeading = WrapHeading(int(u.heading) - int(HeadingFromVector(waypointDif.x, waypointDif.z)));

		// brake for the goal only when no further order follows
		const bool startBraking = (u.queue.size() <= 1 && curGoalDistSq <= minGoalDistSq && !fpsMode);

		float maxSpeedToMakeTurn = INF;

		if (!fpsMode && turnDeltaHeading != 0) {
			// slow down for turns in proportion to how sharp they are
			const float reqTurnAngle = Fabs(180.0f * float(WrapHeading(int(u.heading) - int(m.wantedHeading))) / float(MAX_HEADING));
			const float maxTurnAngle = (m.turnRate / float(CIRCLE_DIVS)) * 360.0f;

			const float turnMaxSpeed = Mix(m.maxSpeed, m.maxReverseSpeed, m.reversing ? 1.0f : 0.0f);
			float turnModSpeed = turnMaxSpeed;
			if (reqTurnAngle != 0.0f) turnModSpeed *= Clamp(maxTurnAngle / reqTurnAngle, 0.1f, 1.0f);

			if (m.waypointDir.SqLength() > 0.1f) {
				if (!ud.turnInPlace) {
					// never below the turn-in-place speed limit, itself capped at top speed
					targetSpeed = Clamp(turnModSpeed, std::min(ud.turnInPlaceSpeedLimit, turnMaxSpeed), turnMaxSpeed);
				} else {
					targetSpeed = Mix(targetSpeed, turnModSpeed, (reqTurnAngle > ud.turnInPlaceAngleLimit) ? 1.0f : 0.0f);
				}
			}

			if (m.atEndOfPath) {
				// no more waypoints will be set: slow down enough not to circle the goal
				const float framesToTurn = float(CIRCLE_DIVS) / m.turnRate;
				targetSpeed = std::min(targetSpeed, (m.currWayPointDist * PI) / framesToTurn);
			}
		}

		// After bouncing off a structure the unit may have to loop back to its
		// waypoint; keep it slow enough to make that turn instead of hitting
		// the same structure again.
		if (m.limitSpeedForTurning > 0) {
			const int16_t idealHeading = HeadingFromVector(m.waypointDir.x, m.waypointDir.z);
			const int16_t offset = WrapHeading(int(idealHeading) - int(u.heading));
			const float absTurnSpeed = std::max(0.0001f, Fabs(m.turnRate));
			const float framesToTurn = std::max(0.0001f, Fabs(float(offset) / absTurnSpeed));
			maxSpeedToMakeTurn = std::max(0.01f, (m.currWayPointDist / framesToTurn) * 0.95f);
		}

		// terrain bonuses above 1 raise the wanted speed; penalties only cut the target
		m.wantedSpeed *= std::max(groundSpeedMod, 1.0f);
		targetSpeed *= groundSpeedMod;
		targetSpeed *= startBraking ? 0.0f : 1.0f;
		targetSpeed *= (m.pathID != 0 || fpsMode) ? 1.0f : 0.0f;   // (1 - WantToStop()) || fpsMode
		targetSpeed = std::min(targetSpeed, m.wantedSpeed);
		targetSpeed = std::min(targetSpeed, maxSpeedToMakeTurn);
	} else {
		targetSpeed = 0.0f;
	}

	m.deltaSpeed = GetDeltaSpeed(targetSpeed, m.currentSpeed, m.accRate, m.decRate, wantReverse, m.reversing);
	// no acceleration changes if not on ground (GMTDefaultPathController)
	if (u.inAir) m.deltaSpeed = 0.0f;
}

void Sim::UpdatePos(const Unit& u, const Vec3& moveDir, Vec3& resultantMove) const {
	const Vec3 prevPos = u.pos;
	const Vec3 newPos = u.pos + moveDir;
	resultantMove = moveDir;
	const int mapx = map_.mapx;

	auto squareX = [](const Vec3& p) { return ToSquare(p.x / float(SQUARE_SIZE)); };
	auto squareZ = [](const Vec3& p) { return ToSquare(p.z / float(SQUARE_SIZE)); };
	auto squarePos = [](int sx, int sz) { return Vec3(float(sx * SQUARE_SIZE + 1), 0.0f, float(sz * SQUARE_SIZE + 1)); };

	const int prevX = squareX(prevPos), prevZ = squareZ(prevPos);
	const int newX = squareX(newPos), newZ = squareZ(newPos);
	const int newPosStartSquare = newZ * mapx + newX;
	// staying within one square needs no checks
	if (!u.mover.positionStuck && (prevZ * mapx + prevX) == newPosStartSquare) return;

	// (lane M) the series of tests done here will benefit from using the same cached results
	SubmersibleCollider virtualObject;
	SubmersibleCollider* const collider = path_.HeightChecks(*u.moveDef) ? &virtualObject : nullptr;

	if (SquareOpenForMove(u, newPos, collider)) {
		const int fullDiffX = newX - prevX, fullDiffZ = newZ - prevZ;
		if (fullDiffX != 0 && fullDiffZ != 0) {
			// diagonal step: the unit may not press through a closed corner
			const int diffX = 1 - (2 * int(fullDiffX < 0));
			const int diffZ = 1 - (2 * int(fullDiffZ < 0));
			const bool blocked = !SquareOpenForMove(u, squarePos(newX - diffX, newZ), collider) && !SquareOpenForMove(u, squarePos(newX, newZ - diffZ), collider);
			if (blocked) resultantMove = Vec3();
		}
		return;
	}

	// The square ahead is closed. Try to slide sideways around its corner so
	// a unit can still get underway toward its first waypoint.
	const float speed = moveDir.Length2D();
	auto tryToMove = [&](const Vec3& fromPos, const Vec3& posOffset, float maxDisplacement) {
		Vec3 offsetFromPrev = (fromPos + posOffset) - prevPos;
		if (maxDisplacement > 0.0f && offsetFromPrev.SqLength2D() > maxDisplacement * maxDisplacement) {
			offsetFromPrev = offsetFromPrev.Normalized2D() * maxDisplacement;
		}
		const Vec3 posToTest = prevPos + offsetFromPrev;
		const int curSquare = squareZ(posToTest) * mapx + squareX(posToTest);
		if (curSquare != newPosStartSquare && SquareOpenForMove(u, posToTest, collider)) {
			resultantMove = offsetFromPrev;
			return true;
		}
		return false;
	};

	bool updatePos = false;
	for (int n = 1; n <= SQUARE_SIZE && !updatePos; ++n) {
		updatePos = tryToMove(newPos, u.rightdir * float(n), 0.0f);
		if (!updatePos) updatePos = tryToMove(newPos, u.rightdir * float(-n), 0.0f);
	}

	if (!updatePos) {
		resultantMove = Vec3();
		return;
	}

	const Vec3 openPos = prevPos + resultantMove;
	const int fullDiffX = squareX(openPos) - prevX, fullDiffZ = squareZ(openPos) - prevZ;
	if (fullDiffX != 0 && fullDiffZ != 0) {
		// axis-aligned slide, so the unit does not clip around the corner
		const unsigned facing = unsigned(FacingFromHeading(u.heading));
		const Vec3 aaSlideAxis = (((facing - 1u) % 2u) == 0u) ? Vec3(0.0f, 0.0f, 1.0f) : Vec3(1.0f, 0.0f, 0.0f);
		const float displacement = (facing % 2u == 0u) ? resultantMove.x : resultantMove.z;
		const float side = 1.0f - (2.0f * float(displacement < 0.0f));
		const Vec3 offset = aaSlideAxis * (std::min(displacement * side, speed) * side);
		resultantMove = SquareOpenForMove(u, prevPos + offset, collider) ? offset : Vec3();
	} else if (resultantMove.SqLength2D() > speed * speed) {
		// never slide further in one frame than the unit could have driven
		if (!tryToMove(prevPos, resultantMove, speed)) resultantMove = Vec3();
	}
}

void Sim::UpdateUnitPosition(Unit& u) {
	// (a unit under Spring.MoveCtrl is off the ground move system: script_move.cpp)
	if (u.scriptMoveCtrl) return;
	GroundMover& m = u.mover;
	m.resultantForces = Vec3();

	if (u.cs.skidding) return;
	// (lane M) CGroundMoveType::Update: a falling unit (CUnit::Drop) only falls,
	// in UpdateControlledDrop, and keeps its speed for it
	if (u.tr.falling) return;

	switch (m.setHeading) {
		case 1: ChangeSpeed(u, m.maxWantedSpeed, WantReverse(u, m.waypointDir, m.flatFrontDir)); break;
		case 2:
		case 3: ChangeSpeed(u, 0.0f, false); break;
		default: break;
	}
	m.setHeading = 0;

	// (UnderFirstPersonControl: UpdateDirectControl; not while carried)
	if (u.dc.active && u.tr.transporterId < 0) UpdateDirectGroundControl(u);

	// New speed vector along the unit's (possibly terrain-tilted) front
	// direction. BAR runs with ground-unit gravity off, so there is no
	// vertical term; height is re-seated on the ground afterwards.
	Vec3 newSpeedVector;
	const float hAcc = m.deltaSpeed;
	if (!(m.wantedSpeed == 0.0f && Fabs(u.speedLen) - hAcc <= 0.01f)) {
		float vel = u.speedLen;
		// (UPSTREAM-SYNC a88e26087, 2026.09.03: the top speed after the terrain's speed modifier)
		const float effectiveMaxSpeed = EngineAtLeast(kEngine2026_09_03) ? m.maxSpeed * m.terrainSpeedMod : m.maxSpeed;
		if (vel > effectiveMaxSpeed) {
			// Above top speed (for example a tilted unit on a slope) the engine
			// cannot hold the speed against drag and rolling resistance, so it
			// decays back to the maximum.
			// CSolidObject::GetDragAccelerationVec as Recoil calls it here: by the
			// physical state bits of the unit's last update (CUnit::Update), not by
			// the ground under it now (a crater may have opened since), and the
			// unit's own mass
			vel = std::max(effectiveMaxSpeed, (u.speed + GetDragAccelerationVec(u, u.def->atmosphericDragCoefficient, u.def->rollingResistanceCoefficient)).Length());
		}
		newSpeedVector = u.frontdir * (vel * (m.reversing ? -1.0f : 1.0f) + hAcc);
	}

	// Command's own, for a hovercraft a player drives: it slides on, turning its
	// motion toward the new heading a share at a time
	if (u.dc.active && u.moveDef != nullptr && u.moveDef->speedModClass == MoveDef::Hover)
		newSpeedVector = u.speed + (newSpeedVector - u.speed) * DIRECT_HOVER_GRIP;

	m.oldSpeed = u.speed.Dot(m.flatFrontDir);
	m.newSpeed = newSpeedVector.Dot(m.flatFrontDir);

	// frames under construction cannot move
	if (u.beingBuilt) return;

	if (!u.speed.Same(newSpeedVector)) {
		u.speed = newSpeedVector;
		u.speedLen = newSpeedVector.Length();
	}

	if (!newSpeedVector.Same(Vec3())) {
		Vec3 resultantVel;
		UpdatePos(u, newSpeedVector, resultantVel);

		if (!resultantVel.Same(newSpeedVector) && !m.wantRepath) {
			// the move was deflected or blocked: ask for a fresh path soon
			m.wantRepath = true;
			m.wantRepathFrame = frame_;
			m.bestLastWaypointDist = INF;
		}
		if (!resultantVel.Same(Vec3())) {
			m.resultantForces = resultantVel;
			m.positionStuck = false;
		} else if (m.positionStuck) {
			m.resultantForces = newSpeedVector;
		}
	}
}

void Sim::UpdatePreCollisions(Unit& u) {
	// (a unit under Spring.MoveCtrl is off the ground move system: script_move.cpp)
	if (u.scriptMoveCtrl) return;
	GroundMover& m = u.mover;
	if (m.resultantForces.SqLength() > 0.0f) UnitMove(u, m.resultantForces);
	SyncWaypoints(u);

	// The traversal phase may have switched to a new path; the old one is
	// deleted here (Recoil: that phase is threaded, deleting is not).
	if (m.deletePathId != 0) {
		pathManager_.DeletePath(m.deletePathId);
		m.deletePathId = 0;
	}

	if (m.pathingArrived) {
		Arrived(u);
		m.pathingArrived = false;
	}
	if (m.pathingFailed) {
		Fail(u);
		m.pathingFailed = false;
	}

	if (u.tr.transporterId >= 0) return;

	// UpdatePhysicalStateBit(SKIDDING, IsSkidding() || OnSlope(1.0f)): only a
	// slideTolerance of 1 or more lets a slope start a skid (no BAR unit has one;
	// OnSlope's first test returns for them)
	if (!u.cs.skidding && OnSlope(u, 1.0f)) u.cs.skidding = true;
	if (u.cs.skidding) {
		UpdateSkid(u);
		return;
	}
	if (u.tr.falling) {
		UpdateControlledDrop(u);
		return;
	}

	// commit this frame's speed (CGroundMoveType::UpdateOwnerSpeed)
	const bool oldSpeedAbsGTZ = (Fabs(m.oldSpeed) > 0.01f);
	const bool newSpeedAbsGTZ = (Fabs(m.newSpeed) > 0.01f);
	u.moving = newSpeedAbsGTZ;
	// script callins: the only place the ground mover runs StartMoving / StopMoving
	if (oldSpeedAbsGTZ != newSpeedAbsGTZ) {
		if (CUnitScript* script = scripts_.GetScript(u.id)) {
			if (newSpeedAbsGTZ) script->StartMoving(m.newSpeed < 0.0f); else script->StopMoving();
		}
		// (stand-in for a Lua-scripted builder: the same two callins)
		if (u.builder.arm) {
			if (newSpeedAbsGTZ) LuaArmStartMoving(u); else LuaArmStopMoving(u);
		}
	}
	// a push-resistant unit blocks like a structure while it stands still
	if (m.pushResistant && oldSpeedAbsGTZ != newSpeedAbsGTZ) {
		if (newSpeedAbsGTZ) {
			if (u.blocksAsStructure) BlockStructure(u, -1);
			m.pushResistanceBlockActive = false;
		} else {
			if (!u.blocksAsStructure) BlockStructure(u, +1);
			m.pushResistanceBlockActive = true;
			RegisterUnitTrapCheck(u.id);
		}
	}
	m.reversing = (m.newSpeed < 0.0f);
	m.currentSpeed = Fabs(m.newSpeed);
	m.deltaSpeed = 0.0f;
	m.oldSpeed = m.newSpeed = 0.0f;
}

void Sim::UpdateMover(Unit& u) {
	// (a unit under Spring.MoveCtrl is off the ground move system: script_move.cpp)
	if (u.scriptMoveCtrl) return;
	GroundMover& m = u.mover;
	if (u.tr.requestRemoveUnloadTransportId) {
		u.tr.unloadingTransportId = -1;
		u.tr.requestRemoveUnloadTransportId = false;
	}
	SyncWaypoints(u);                           // collisions may have asked for a skip

	if (u.tr.transporterId >= 0) return;
	if (u.cs.skidding) return;
	if (u.tr.falling) return;

	// whatever push the collision phase left
	if (m.resultantForces.SqLength() > 0.0f) UnitMove(u, m.resultantForces);
	// AdjustPosToWaterLine: owner->Move(UpVector * (GetGroundHeight(pos) - pos.y), true)
	{
		const float groundHeight = GroundHeight(u, u.pos);
		const float dy = groundHeight - u.pos.y;
		// (added, not set: y + (h - y) is not always h)
		UnitMove(u, Vec3(0.0f, 1.0f, 0.0f) * dy);
	}

	// Did the unit actually move this frame? Feeds stuck detection.
	const Vec3 posDif = u.pos - m.oldPos;
	if (EpsZero(posDif.x, CMP_EPS) && EpsZero(posDif.y, CMP_EPS * 1e-2f) && EpsZero(posDif.z, CMP_EPS)) {
		// kill any leftover epsilon velocity so the unit does not visibly jitter
		u.speed = Vec3();
		u.speedLen = 0.0f;
		m.idling = !m.atGoal;
		return;
	}

	m.oldPos = u.pos;
	const Vec3 ffd = m.flatFrontDir * (posDif.SqLength() * 0.5f);
	const Vec3 wpd = m.waypointDir * (m.reversing ? -1.0f : 1.0f);
	// idle only if oriented toward the waypoint yet barely closing on it
	m.idling = true;
	m.idling &= (Fabs(posDif.y) < Fabs(CMP_EPS * 1e-2f * u.pos.y));
	m.idling &= (Square(m.currWayPointDist - m.prevWayPointDist) < ffd.Dot(wpd));
	m.idling &= (posDif.SqLength() < Square(u.speedLen * 0.5f));
}

void Sim::SlowUpdateMover(Unit& u) {
	// (a unit under Spring.MoveCtrl is off the ground move system: script_move.cpp)
	if (u.scriptMoveCtrl) return;
	GroundMover& m = u.mover;
	if (u.tr.transporterId >= 0) {
		if (m.progress == MoveProgress::Active) StopEngine(u);
		UpdateGroundBlockMap(u);
		return;
	}
	if (m.progress == MoveProgress::Active) {
		if (m.pathID != 0) {
			if (m.idling) {
				m.numIdlingSlowUpdates = std::min(MAX_IDLING_SLOWUPDATES, m.numIdlingSlowUpdates + 1);
			} else {
				m.numIdlingSlowUpdates = std::max(0, m.numIdlingSlowUpdates - 1);
			}

			if (float(m.numIdlingUpdates) > (float(MAX_HEADING) / m.turnRate)) {
				// has a path but keeps failing to make progress along it
				if (m.numIdlingSlowUpdates < MAX_IDLING_SLOWUPDATES) {
					if (m.idling) {
						m.forceStaticObjectCheck = true;
						ReRequestPath(u, true);
					}
				} else {
					Fail(u);
				}
			}
		} else {
			// wants to be moving but has no path
			ReRequestPath(u, true);
		}

		if (m.wantRepath && m.progress == MoveProgress::Active) {
			// If the unit is being asked to walk into an exit-only zone, but finds itself outside of that, then
			// force a repath: we know the path is no longer valid.
			const qtpfs::NodeLayer& layer = pathLayers_.GetLayer(UnitPathType(u));
			const bool fallenOutOfExitOnly = layer.IsInExitOnly(ToSquare(m.currWayPoint.x / float(SQUARE_SIZE)), ToSquare(m.currWayPoint.z / float(SQUARE_SIZE)))
			                              && !layer.IsInExitOnly(ToSquare(u.pos.x / float(SQUARE_SIZE)), ToSquare(u.pos.z / float(SQUARE_SIZE)));

			if (!fallenOutOfExitOnly) {
				const float curDist = Floorf(m.currWayPoint.Distance2D(u.pos) * 10.0f) / 10.0f;
				if (curDist < m.bestLastWaypointDist) {
					m.bestLastWaypointDist = curDist;
					m.wantRepathFrame = frame_;
				}
			} else {
				m.lastWaypoint = false;
			}

			const bool timeForRepath = fallenOutOfExitOnly
			                        || (frame_ >= m.wantRepathFrame + PF_REPATH_DELAY_FRAMES
			                            && (frame_ >= m.lastRepathFrame + PF_REPATH_MAX_RATE_FRAMES || m.lastWaypoint));
			if (timeForRepath) {
				if (m.lastWaypoint) {
					m.bestLastWaypointDist *= (1.0f / float(SQUARE_SIZE));
					if (m.bestLastWaypointDist < m.bestReattemptedLastWaypointDist) {
						m.lastWaypoint = false;
						m.bestReattemptedLastWaypointDist = m.bestLastWaypointDist;
					} else {
						m.bestReattemptedLastWaypointDist = INF;
					}
				}
				if (!m.lastWaypoint) {
					ReRequestPath(u, true);
				} else {
					Fail(u);
				}
			}
		}
	}

	// keep the unit on the map
	const float cx = Clamp(u.pos.x, 0.0f, map_.MaxX());
	const float cz = Clamp(u.pos.z, 0.0f, map_.MaxZ());
	if (!u.cs.flying && (cx != u.pos.x || cz != u.pos.z)) {
		// owner->Move(oldPos = owner->pos.cClampInBounds(), false)
		const Vec3 clamped(cx, u.pos.y, cz);
		UnitMove(u, clamped - u.pos);
		u.pos.x = cx;
		u.pos.z = cz;
		u.cs.midAimSyncPos = u.pos;
		m.oldPos = u.pos;
	}

	// AMoveType::SlowUpdate
	UpdateGroundBlockMap(u);
}

}  // namespace barsim
