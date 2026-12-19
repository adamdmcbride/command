// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CMobileCAI::ExecuteGuard (Sim/Units/CommandAI/MobileCAI.cpp): the guard of a
// mobile unit that is neither a builder (builder_cai.cpp) nor a strafing
// aircraft (air_cai.cpp): hovering aircraft, tanks, bots, ships. It attacks
// who hurt the unit it guards a moment ago, else stays with it.
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

namespace {

// modInfo, Command's modrules.lua "guard" (the proximities squared, as the engine
// keeps them)
constexpr float GUARD_RECALCULATE_THRESHOLD_SQ = 100.0f * 100.0f;
constexpr float GUARD_STOPPED_PROXIMITY_GOAL_SQ = 50.0f * 50.0f;
constexpr float GUARD_STOPPED_EXTRA_DISTANCE = 100.0f;
constexpr float GUARD_MOVING_PROXIMITY_GOAL_SQ = 200.0f * 200.0f;
constexpr float GUARD_MOVING_INTERVAL_MULTIPLIER = 2.13f;
constexpr float GUARD_INTERCEPTION_LIMIT = 128.0f;

}  // namespace

void Sim::MobileCAIExecuteGuard(Unit& u) {
	const Command c = u.queue.front();
	const Unit* guardee = (c.numParams > 0) ? GetUnit(ToInt(c.params[0])) : nullptr;

	if (guardee == nullptr) {
		StopMoveAndFinishCommand(u);
		return;
	}
	if (UpdateTargetLostTimer(u, guardee->id) == 0) {
		StopMoveAndFinishCommand(u);
		return;
	}

	constexpr int retaliationTimeout = 40;
	const Unit* attacker = GetUnit(guardee->cs.lastAttackerId);
	const bool pushAttackCommand = u.def->canAttack && (guardee->cs.lastAttackFrame + retaliationTimeout > frame_) && IsValidAttackTarget(u, attacker, nullptr);

	if (pushAttackCommand) {
		Command attack;
		attack.id = CMD_ATTACK;
		attack.options = c.options;
		attack.PushParam(float(attacker->id));
		u.queue.push_front(attack);

		StopSlowGuard(u);
		ExecuteQueue(u);
		return;
	}

	constexpr float epsilonish = 1.0f * (1.0f / float(GAME_SPEED));

	Vec3 goalPos = u.pos;
	const Vec3 deltaPos = guardee->pos - u.pos;
	const float sqrGuardDistance = deltaPos.SqLength2D();

	const auto resetGoalIfNeeded = [&](const Vec3& newGoalPos) {
		constexpr float MAGIC_RECALC_CONSTANT = 1 + SQUARE_SIZE * 2;
		if (((u.mover.goalPos - newGoalPos).SqLength2D() > GUARD_RECALCULATE_THRESHOLD_SQ) ||
		    (u.mover.goalPos - u.pos).SqLength2D() < Square(u.mover.maxSpeed * float(GAME_SPEED) + MAGIC_RECALC_CONSTANT)) {
			SetGoal(u, newGoalPos, float(SQUARE_SIZE));
		}
	};

	const bool guardeeStopped = guardee->speedLen < epsilonish;
	if (guardeeStopped) {
		const Vec3 guardeeDirection = deltaPos.Normalized2D();
		const float stoppedDistance = guardee->radius + u.radius + GUARD_STOPPED_EXTRA_DISTANCE;
		goalPos = guardee->pos - guardeeDirection * stoppedDistance;
		if (goalPos.SqDistance2D(u.pos) < GUARD_STOPPED_PROXIMITY_GOAL_SQ) {
			StopMove(u);
			NonMoving(u);
			return;
		}

		resetGoalIfNeeded(goalPos);
		return;
	}

	const bool inGuardingRange = sqrGuardDistance < GUARD_MOVING_PROXIMITY_GOAL_SQ;
	if (inGuardingRange) {
		StartSlowGuard(u, guardee->speedLen);
		goalPos = u.pos + guardee->speed * GUARD_MOVING_INTERVAL_MULTIPLIER * float(GAME_SPEED);
	} else { // If we are too far away, move towards the predicted position of the guardee
		const float ownerSpeed = u.speedLen;
		float timeToIntercept = 0.0f;
		if (ownerSpeed > epsilonish) {
			timeToIntercept = Sqrt(sqrGuardDistance) / ownerSpeed;
		}
		goalPos = guardee->pos + guardee->speed * std::min(timeToIntercept, GUARD_INTERCEPTION_LIMIT);
		StopSlowGuard(u);
	}

	resetGoalIfNeeded(goalPos);
}

}  // namespace commandsim
