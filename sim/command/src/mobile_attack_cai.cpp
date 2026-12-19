// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The attack side of the order logic (Sim/Units/CommandAI/CommandAI.cpp and
// MobileCAI.cpp): ATTACK on a unit and on the ground, the attack orders an
// idle armed unit gives itself, what a fired weapon tells the order logic,
// CGameHelper::GetClosestValidTarget, and the ground mover's side of an
// attack (CGroundMoveType::KeepPointingTo / SetMainHeading: a unit that
// stands turns its first weapon's arc onto its target).
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

namespace {

constexpr int MAX_CLOSE_IN_RETRY_TICKS = 30;
constexpr float MANEUVER_LEASH = 500.0f;   // AMoveType::maneuverLeash

// SpringMath's ClosestPointOnLine: the point of the piece l1..l2 nearest p
Vec3 ClosestPointOnLine(const Vec3& l1, const Vec3& l2, const Vec3& p) {
	const Vec3 ldir(l2 - l1);
	const Vec3 pdir(p - l1);

	const float length = ldir.Length();

	if (length < 1e-4f) return l1;

	const float pdist = ldir.Dot(pdir) / length;
	const float cdist = std::clamp(pdist, 0.0f, length);

	return (l1 + ldir * (cdist / length));
}

// SpringMath's LinePointDist
float LinePointDist(const Vec3& l1, const Vec3& l2, const Vec3& p) {
	const Vec3 dir = (l2 - l1).Normalized();
	const Vec3 vec = dir * std::clamp(dir.Dot(p - l1), 0.0f, dir.Dot(l2 - l1));
	const Vec3 p2 = p - vec;
	return (p2 - l1).Length();
}

}  // namespace

// CalcTargetRadius (MobileCAI.cpp)
static float CalcTargetRadius(const Unit& targetUnit, float minRadius, float radiusMult) {
	if (targetUnit.def->isImmobile || !targetUnit.IsMobile()) {
		const float fpSqRadius = (Square(float(targetUnit.xsize)) + Square(float(targetUnit.zsize)));
		const float fpRadius = (Sqrt(fpSqRadius) * 0.5f) * float(SQUARE_SIZE);

		// 2 * SQUARE_SIZE is a buffer to make sure SetGoal stays on pathable ground
		return (std::max(minRadius * radiusMult, fpRadius + float(2 * SQUARE_SIZE)));
	}

	return (minRadius * radiusMult);
}

// CCommandAI::CanWeaponAutoTarget / CMobileCAI::CanWeaponAutoTarget
bool Sim::CommandAICanWeaponAutoTarget(const Unit& u, const Weapon& w) const {
	// (CCommandAI and CFactoryCAI: always; CMobileCAI and CBuilderCAI:)
	if (u.def->isFactory || (!u.IsMobile() && !IsBuilderCAI(u))) return true;
	// check if the weapon actually targets the unit's order-target
	return (!u.cai.tempOrder || w.currentTarget != u.ws.curTarget || w.fastAutoRetargeting);
}

// CCommandAI::WeaponFired
void Sim::CommandAIWeaponFired(Unit& u, const Weapon& w, bool searchForNewTarget, bool raiseEvent) {
	(void)raiseEvent;
	if (u.cai.inCommand != CMD_ATTACK || u.queue.empty()) return;

	const Command& c = u.queue.front();

	const bool haveGroundAttackCmd = (c.id == CMD_ATTACK && c.numParams >= 3);
	// (CMD_AREA_ATTACK: aircraft)

	bool orderFinished = false;

	if (searchForNewTarget) {
		const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
		// manual fire or attack commands with meta will only fire a single salvo
		// noAutoTarget weapons finish an attack commands after a
		// salvo if they have more orders queued
		if (weaponDef.manualFire && !(c.options & OPT_META)) orderFinished = true;

		if (w.noAutoTarget && !(c.options & OPT_META) && haveGroundAttackCmd && HasMoreMoveCommands(u)) orderFinished = true;
	}

	// (eoh->WeaponFired: skirmish AIs)

	if (!orderFinished) return;

	FinishCommand(u);
}

// CCommandAI::SkipParalyzeTarget
bool Sim::SkipParalyzeTarget(const Unit& u, const Unit* target) const {
	if ((target == nullptr) || (u.weapons.empty())) return false;

	const Weapon& w = u.weapons.front();
	if (w.def < 0 || !defs_.combat.weaponDefs[size_t(w.def)].paralyzer) return false;

	// skip units that are visible and already stunned
	return ((WeaponLosStatus(*target, u.allyTeam) & LOS_INLOS) && target->stunned && HasMoreMoveCommands(u));
}

// CCommandAI::ExecuteAttack: an ATTACK order on a unit that cannot move (a
// turret: its weapons do the rest)
void Sim::CommandAIExecuteAttack(Unit& u) {
	CommandAIState& cai = u.cai;
	const Command c = u.queue.front();

	if (cai.inCommand == CMD_ATTACK) {
		if (cai.targetDied || (c.numParams == 1 && UpdateTargetLostTimer(u, ToInt(c.params[0])) == 0)) {
			FinishCommand(u);
			return;
		}
		if (!(c.options & OPT_ALT) && SkipParalyzeTarget(u, GetUnit(cai.orderTarget))) {
			FinishCommand(u);
			return;
		}
	} else {
		if (c.numParams == 1) {
			Unit* targetUnit = Find(ToInt(c.params[0]));

			if (targetUnit == nullptr) {
				FinishCommand(u);
				return;
			}
			if (targetUnit == &u) {
				FinishCommand(u);
				return;
			}
			// (modInfo.targetableTransportedUnits: off in Command)
			if (targetUnit->tr.transporterId >= 0) {
				FinishCommand(u);
				return;
			}

			cai.orderTarget = targetUnit->id;   // SetOrderTarget
			UnitAttackUnitInternal(u, targetUnit, !c.IsInternalOrder(), false);
			cai.inCommand = CMD_ATTACK;
		} else {
			UnitAttackGroundInternal(u, c.Pos(), !c.IsInternalOrder(), false);
			cai.inCommand = CMD_ATTACK;
		}
	}
}

// CMobileCAI::IsValidTarget
bool Sim::IsValidAttackTarget(Unit& u, const Unit* enemy, Weapon* weapon) {
	if (enemy == nullptr) return false;

	if (enemy == &u) return false;

	const uint32_t noChaseCategory = (u.cs.def != nullptr) ? u.cs.def->noChaseCategory : 0u;
	const uint32_t enemyCategory = (enemy->cs.def != nullptr) ? enemy->cs.def->category : 0u;
	if (noChaseCategory & enemyCategory) return false;

	// don't _auto_ chase neutrals
	if (enemy->cs.neutral) return false;

	// CAirCAI::IsValidTarget
	if (HasAirCAI(u) && (enemy->crashing || !(u.air.isFighter || !enemy->def->canFly))) return false;

	// test if given weapon belonging to owner can target
	// the enemy unit; indicates an auto-targeting context
	if (weapon != nullptr) {
		return (WeaponTestTarget(u, *weapon, enemy->pos, WeaponTarget::OfUnit(enemy->id))
		        && (u.moveState != MOVESTATE_HOLDPOS || WeaponTryTargetRotateUnit(u, *weapon, *enemy, false, false)));
	}

	// test if any of owner's weapons can target the enemy unit
	if (u.weapons.empty()) return false;

	for (Weapon& w : u.weapons) {
		if (w.def < 0 || !w.DrawsOnSlowUpdate()) continue;
		if (WeaponTestTarget(u, w, enemy->pos, WeaponTarget::OfUnit(enemy->id))
		    && (u.moveState != MOVESTATE_HOLDPOS || WeaponTryTargetRotateUnit(u, w, *enemy, false, false))) return true;
	}

	return false;
}

// CGameHelper::GetClosestValidTarget: QueryUnits(Filter::Enemy_InLos_ValidTarget,
// Query::ClosestUnit). Returns a unit id or -1.
int Sim::GetClosestValidTarget(const Vec3& pos, float searchRadius, int searchAllyteam, Unit& owner) {
	ScratchList quads(*this);
	GetQuads(pos, searchRadius, quads.list);
	const uint32_t tempNum = ++queryStamp_;

	float closeSqDist = searchRadius * searchRadius;
	int closeUnit = -1;

	const std::vector<int>& allyTeams = ActiveAllyTeams();

	for (const int t : allyTeams) {
		// Filter::Enemy::Team
		if (AlliedAllyTeams(searchAllyteam, t)) continue;

		for (const int qi : quads.list) {
			if (!QuadMayHave(qi, t)) continue;
			const std::vector<int>& cell = quadUnits_[size_t(qi)];

			for (const int id : cell) {
				Unit* unit = Find(id);
				if (unit == nullptr || unit->allyTeam != t) continue;

				if (unit->queryStamp == tempNum) continue;

				unit->queryStamp = tempNum;

				// (the query's own distance check first: all of it only reads)
				if ((pos - UnitMidPos(*unit)).SqLength2D() > closeSqDist) continue;

				// Filter::Enemy_InLos_ValidTarget::Unit
				if ((WeaponLosStatus(*unit, searchAllyteam) & (LOS_INLOS | LOS_INRADAR)) == 0) continue;
				if (unit->cs.neutral) continue;
				if (!IsValidAttackTarget(owner, unit, nullptr)) continue;

				// Query::ClosestUnit::AddUnit
				const float sqDist = (pos - UnitMidPos(*unit)).SqLength2D();
				if (sqDist <= closeSqDist) {
					closeSqDist = sqDist;
					closeUnit = id;
				}
			}
		}
	}

	return closeUnit;
}

// CMobileCAI::GenerateAttackCmd: an idle armed unit orders itself to attack
bool Sim::MobileCAIGenerateAttackCmd(Unit& u) {
	CommandAIState& cai = u.cai;

	if (!u.def->canAttack) return false;

	if (u.weapons.empty()) return false;

	if (u.fireState == FIRESTATE_HOLDFIRE) return false;

	const float extraRadius = 200.0f * float(u.moveState) * float(u.moveState);
	float searchRadius = u.ws.maxRange + extraRadius;
	int newAttackTargetId = -1;

	// pass bogus target-id and weapon-number s.t. script knows context and can set radius
	if (combatCallins_.allowWeaponTarget && !combatCallins_.allowWeaponTarget(u.id, -1, -1, 0, &searchRadius)) return false;

	const WeaponTarget& curTarget = u.ws.curTarget;
	const Weapon& wpn = u.weapons[0];
	const int wpnDefId = (wpn.def >= 0) ? EngineWeaponDefId(wpn.def) : -1;

	if (curTarget.type == WeaponTarget::Unit) {
		//FIXME when is this the case (unit has target, but CAI doesn't !?)
		const Unit* tgt = GetUnit(curTarget.unitId);
		if (tgt != nullptr) {
			const float tgtDistSq = u.pos.SqDistance2D(tgt->pos);
			const float maxDistSq = Square(searchRadius);

			if (tgtDistSq < maxDistSq) {
				if (!combatCallins_.allowWeaponTarget || combatCallins_.allowWeaponTarget(u.id, tgt->id, wpn.weaponNum, wpnDefId, nullptr))
					newAttackTargetId = tgt->id;
			}
		}
	} else {
		if (newAttackTargetId < 0 && u.fireState >= FIRESTATE_FIREATWILL && (frame_ >= cai.lastIdleCheck + 10)) {
			// try getting target from weapons
			for (size_t i = 0; i < u.weapons.size(); ++i) {
				Weapon& w = u.weapons[i];
				if (w.def < 0 || !w.DrawsOnSlowUpdate()) continue;

				// no current target, and nothing to auto-target
				if (!w.HaveTarget() && !WeaponAutoTarget(u, w)) continue;

				const WeaponTarget& wTgt = w.currentTarget;

				// maybe a current target, but invalid type or category etc
				if (wTgt.type != WeaponTarget::Unit || !IsValidAttackTarget(u, GetUnit(wTgt.unitId), &w)) continue;

				if (combatCallins_.allowWeaponTarget && !combatCallins_.allowWeaponTarget(u.id, wTgt.unitId, w.weaponNum, EngineWeaponDefId(w.def), nullptr))
					continue;

				newAttackTargetId = wTgt.unitId;
				break;
			}

			// get target from wherever
			if (newAttackTargetId < 0) {
				const int tgt = GetClosestValidTarget(u.pos, searchRadius, u.allyTeam, u);

				if (tgt >= 0 && (!combatCallins_.allowWeaponTarget || combatCallins_.allowWeaponTarget(u.id, tgt, wpn.weaponNum, wpnDefId, nullptr)))
					newAttackTargetId = tgt;
			}
		}
	}

	if (newAttackTargetId < 0) return false;

	Command c;
	c.id = CMD_ATTACK;
	c.options = OPT_INTERNAL;
	c.PushParam(float(newAttackTargetId));
	c.timeOut = frame_ + GAME_SPEED * 5;
	u.queue.push_front(c);

	cai.commandPos1 = u.pos;
	cai.commandPos2 = u.pos;
	return true;
}

// CMobileCAI::ExecuteAttack
void Sim::MobileCAIExecuteAttack(Unit& u) {
	CommandAIState& cai = u.cai;
	const Command c = u.queue.front();

	// limit how far away we fly based on our movestate
	if (cai.tempOrder && cai.orderTarget >= 0) {
		if (const Unit* orderTarget = GetUnit(cai.orderTarget)) {
			const Vec3 closestPos = ClosestPointOnLine(cai.commandPos1, cai.commandPos2, u.pos);
			const float curTargetDist = LinePointDist(closestPos, cai.commandPos2, orderTarget->pos);
			const float maxTargetDist = (MANEUVER_LEASH * float(u.moveState) + u.ws.maxRange);

			if (u.moveState < MOVESTATE_ROAM && curTargetDist > maxTargetDist) {
				StopMoveAndFinishCommand(u);
				return;
			}
		}
	}

	if (cai.inCommand == CMD_STOP) {
		switch (c.numParams) {
			case 0: {
			} break;

			case 1: {
				Unit* targetUnit = Find(ToInt(c.params[0]));

				// check if we have valid target parameter and that we aren't attacking ourselves
				if (targetUnit == nullptr) {
					StopMoveAndFinishCommand(u);
					return;
				}
				if (targetUnit == &u) {
					StopMoveAndFinishCommand(u);
					return;
				}
				// (modInfo.targetableTransportedUnits: off in Command)
				if (targetUnit->tr.transporterId >= 0) {
					StopMoveAndFinishCommand(u);
					return;
				}

				const Vec3 tgtErrPos = UnitErrorPos(*targetUnit, u.allyTeam, false);
				const Vec3 tgtPosDir = (tgtErrPos - u.pos).Normalized();

				// FIXME: don't call SetGoal() if target is already in range of some weapon?
				SetGoal(u, tgtErrPos - tgtPosDir * CalcTargetRadius(*targetUnit, targetUnit->radius, 1.0f), float(SQUARE_SIZE));
				cai.orderTarget = targetUnit->id;   // SetOrderTarget
				UnitAttackUnitInternal(u, targetUnit, !c.IsInternalOrder(), c.id == CMD_MANUALFIRE);

				cai.inCommand = CMD_ATTACK;
			} break;

			case 2: {
			} break;

			default: {
				// user gave force-fire attack command
				SetGoal(u, c.Pos(), float(SQUARE_SIZE));

				cai.inCommand = CMD_ATTACK;
			} break;
		}
	}

	// if our target is dead or we lost it then stop attacking
	// NOTE: unit should actually just continue to target area!
	if (cai.targetDied || (c.numParams == 1 && UpdateTargetLostTimer(u, ToInt(c.params[0])) == 0)) {
		// cancel keeppointingto
		StopMoveAndFinishCommand(u);
		return;
	}

	// user clicked on enemy unit; either stop and attack or turn/move toward it
	if (cai.orderTarget >= 0 && GetUnit(cai.orderTarget) != nullptr) {
		MobileCAIExecuteObjectAttack(u);
		return;
	}

	// user wants to attack the ground
	if (c.numParams >= 3) {
		MobileCAIExecuteGroundAttack(u);
		return;
	}
}

// CMobileCAI::ExecuteObjectAttack
void Sim::MobileCAIExecuteObjectAttack(Unit& u) {
	CommandAIState& cai = u.cai;
	const Command c = u.queue.front();
	Unit* orderTarget = Find(cai.orderTarget);
	if (orderTarget == nullptr) return;
	const CombatUnitDef* cu = u.cs.def;

	bool tryTargetRotate = false;
	bool tryTargetHeading = false;
	bool tryOwnerRotation = false; // if a weapon doesn't swivel to aim we've got to know about it to rotate the owner instead

	float edgeFactor = 0.0f; // percent offset to target center

	const Vec3 targetMidPosVec = UnitMidPos(u) - UnitMidPos(*orderTarget);
	const Vec3 targetErrPos = UnitErrorPos(*orderTarget, u.allyTeam, false);

	const float targetGoalDist = targetErrPos.SqDistance2D(u.mover.goalPos);
	const float targetPosDist = Square(10.0f + orderTarget->pos.Distance2D(u.pos) * 0.2f);
	// (CUnit::losRadius: the definition's sight distance, as an integer)
	const float minPointingDist = std::min(1.0f * float(ToInt(u.def->sightDistance)), u.ws.maxRange * 0.9f);

	// FIXME? targetMidPosMaxDist is 3D, but compared with a 2D value
	const float targetMidPosDist2D = targetMidPosVec.Length2D();

	if (!u.weapons.empty()) {
		if (!(c.options & OPT_ALT) && SkipParalyzeTarget(u, orderTarget)) {
			StopMoveAndFinishCommand(u);
			return;
		}
	}

	// tell weapons about the ordered target-unit
	const bool isUserTarget = (!c.IsInternalOrder());
	WeaponTarget orderTgtInfo = WeaponTarget::OfUnit(orderTarget->id, isUserTarget);
	orderTgtInfo.isManualFire = (c.id == CMD_MANUALFIRE);

	const int16_t targetHeading = HeadingFromVector(-targetMidPosVec.x, -targetMidPosVec.z);

	for (size_t i = 0; i < u.weapons.size(); ++i) {
		Weapon& w = u.weapons[i];
		if (w.def < 0 || !w.DrawsOnSlowUpdate()) continue;
		if (c.id == CMD_MANUALFIRE && !defs_.combat.weaponDefs[size_t(w.def)].manualFire) continue;

		tryTargetRotate = WeaponTryTargetRotateUnit(u, w, *orderTarget, orderTgtInfo.isUserTarget, orderTgtInfo.isManualFire);
		tryTargetHeading = WeaponTryTargetHeading(u, w, targetHeading, orderTgtInfo);

		edgeFactor = Fabs(defs_.combat.weaponDefs[size_t(w.def)].targetBorder);

		if (tryTargetRotate) break;

		tryOwnerRotation |= w.onlyForward;   // WantOwnerRotation
	}

	// if w->AttackUnit() returned true then we are already
	// in range with our biggest (?) weapon, so stop moving
	// also make sure that we're not locked in close-in/in-range state
	// loop due to rotates invoked by in-range or out-of-range states
	if (tryTargetRotate) {
		const bool canChaseTarget = !(cu != nullptr && cu->stopToAttack) && (u.moveState != MOVESTATE_HOLDPOS);
		const bool targetBehind = (targetMidPosVec.Dot(orderTarget->speed) < 0.0f);

		if (canChaseTarget && tryTargetHeading && targetBehind && !u.def->IsHoveringAirUnit()) {
			SetGoal(u, u.pos + (orderTarget->speed * 80.0f), float(SQUARE_SIZE));
		} else {
			StopMove(u);

			if (frame_ > (cai.lastCloseInTry + MAX_CLOSE_IN_RETRY_TICKS)) KeepPointingTo(u, UnitMidPos(*orderTarget), minPointingDist, true);
		}

		UnitAttackUnitInternal(u, orderTarget, orderTgtInfo.isUserTarget, orderTgtInfo.isManualFire);
		return;
	}

	// if we are on hold-position in a *temporary* order, then none of the
	// close-in code below should run, and the attack command is cancelled
	// (units executing an *area* fight-command and set to hold-pos should
	// not chase any automatically assigned targets since that would allow
	// them to be baited)
	if (cai.tempOrder && u.moveState == MOVESTATE_HOLDPOS) {
		StopMoveAndFinishCommand(u);
		return;
	}

	// target is probably close enough
	if (targetMidPosDist2D < (u.ws.maxRange * 0.9f)) {
		if (u.def->IsHoveringAirUnit() || (targetMidPosVec.SqLength2D() < 1024) || tryOwnerRotation) {
			StopMove(u);
			KeepPointingTo(u, UnitMidPos(*orderTarget), minPointingDist, true);
			return;
		}

		// move sideways (i.e. strafe) to get a shot
		// note that the close-enough assumption is flawed:
		// unit may be aiming or otherwise unable to shoot
		if (cu != nullptr && cu->strafeToAttack) {
			cai.moveDir = (cai.moveDir != (u.mover.progress == MoveProgress::Failed));
			const float dirSign = float(Sign(int(cai.moveDir)));

			constexpr float sin = 0.6f;
			constexpr float cos = 0.8f;

			Vec3 goalDiff;
			goalDiff.x = targetMidPosVec.Dot(Vec3(cos, 0.0f, -sin * dirSign));
			goalDiff.z = targetMidPosVec.Dot(Vec3(sin * dirSign, 0.0f, cos));
			goalDiff *= (targetMidPosDist2D < (u.ws.maxRange * 0.3f)) ? 1.0f / cos : cos;
			goalDiff += orderTarget->pos;

			SetGoal(u, goalDiff, float(SQUARE_SIZE));
		}

		return;
	}

	// not a temporary order or not on hold-position; close in on target more
	if (targetGoalDist > targetPosDist) {
		const Vec3 norm = (targetErrPos - u.pos).Normalized();

		// if the target is outside LOS, this goes to its approximate position (errPos != pos)
		// otherwise it will move us to the exact target position which should fix issues with
		// low-range (mainly melee) weapons
		SetGoal(u, targetErrPos - norm * CalcTargetRadius(*orderTarget, orderTarget->radius, edgeFactor * 0.8f), float(SQUARE_SIZE));
		if (cai.lastCloseInTry < (frame_ + MAX_CLOSE_IN_RETRY_TICKS)) {
			if (tryOwnerRotation) KeepPointingTo(u, UnitMidPos(*orderTarget), minPointingDist, true);

			cai.lastCloseInTry = frame_;
		}
	}
}

// CMobileCAI::ExecuteGroundAttack
void Sim::MobileCAIExecuteGroundAttack(Unit& u) {
	const Command c = u.queue.front();
	const Vec3 attackPos = c.Pos();
	const Vec3 attackVec = attackPos - u.pos;

	const int16_t attackHeading = HeadingFromVector(attackVec.x, attackVec.z);
	const WeaponTarget attackTgtInfo = WeaponTarget::OfPos(attackPos, !c.IsInternalOrder());

	if (c.id == CMD_MANUALFIRE) {
		if (UnitAttackGroundInternal(u, attackTgtInfo.groundPos, attackTgtInfo.isUserTarget, true)) {
			// StopMoveAndKeepPointing calls StopMove before KeepPointingTo
			// but we want to call it *after* KeepPointingTo to prevent 4131
			KeepPointingTo(u, attackPos, u.ws.maxRange * 0.9f, true);
			StopMove(u);
		}

		return;
	}

	for (size_t i = 0; i < u.weapons.size(); ++i) {
		Weapon& w = u.weapons[i];
		if (w.def < 0 || !w.DrawsOnSlowUpdate()) continue;
		// NOTE:
		//   we call TryTargetHeading which is less restrictive than TryTarget
		//   (eg. the former succeeds even if the unit has not already aligned
		//   itself with <attackVec>)
		if (!WeaponTryTargetHeading(u, w, attackHeading, attackTgtInfo)) continue;

		if (UnitAttackGroundInternal(u, attackTgtInfo.groundPos, attackTgtInfo.isUserTarget, false)) {
			// StopMoveAndKeepPointing
			StopMove(u);
			KeepPointingTo(u, attackTgtInfo.groundPos, std::max(u.ws.maxRange * 0.9f, 10.f), true);
			return;
		}

		// for gunships, this pitches the nose down such that
		// TryTargetRotate (which also checks range for itself)
		// has a bigger chance of succeeding
		//
		// hence it must be called as soon as we get in range
		// and may not depend on what TryTargetRotate returns
		// (otherwise we might never get a firing solution)
		KeepPointingTo(u, attackTgtInfo.groundPos, u.ws.maxRange * 0.9f, true);
	}

	if (attackVec.SqLength2D() >= Square(u.ws.maxRange * 0.9f)) return;

	UnitAttackGroundInternal(u, attackTgtInfo.groundPos, attackTgtInfo.isUserTarget, false);
	StopMove(u);
	KeepPointingTo(u, attackPos, std::max(u.ws.maxRange * 0.9f, 10.f), true);
}

// The weapon half of CMobileCAI::ExecuteFight. Returns true when the order
// was dealt with here (the caller returns).
bool Sim::MobileCAIFightWithWeapons(Unit& u, bool beforeLine) {
	CommandAIState& cai = u.cai;

	if (beforeLine) {
		// a FIGHT order that names a unit: attack it, or whatever is nearest
		Command& c = u.queue.front();
		if (c.numParams == 1 && !u.weapons.empty()) {
			Weapon& w = u.weapons.front();

			if (w.def >= 0 && w.DrawsOnSlowUpdate() && (cai.orderTarget >= 0)
			    && !WeaponAttack(u, w, WeaponTarget::OfUnit(cai.orderTarget, false))) {
				const int newTarget = GetClosestValidTarget(u.pos, u.ws.maxRange, u.allyTeam, u);

				if ((newTarget >= 0) && WeaponAttack(u, w, WeaponTarget::OfUnit(newTarget, false))) {
					u.queue.front().params[0] = float(newTarget);

					cai.inCommand = CMD_STOP;
				}
			}

			MobileCAIExecuteAttack(u);
			return true;
		}
		return false;
	}

	// on the way along the line: is there anything to attack?
	const Command c = u.queue.front();
	if (u.def->canAttack && u.fireState >= FIRESTATE_FIREATWILL && !u.weapons.empty()) {
		const Vec3 curPosOnLine = ClosestPointOnLine(cai.commandPos1, cai.commandPos2, u.pos);
		const float leashRadius = 100.0f * float(u.moveState) * float(u.moveState);
		const float searchRadius = u.ws.maxRange + leashRadius;
		const int enemy = GetClosestValidTarget(curPosOnLine, searchRadius, u.allyTeam, u);

		if (enemy >= 0) {
			PushOrUpdateReturnFight(u);

			// make the attack-command inherit <c>'s options
			// NOTE: see AirCAI::ExecuteFight why we do not set INTERNAL_ORDER
			Command attack;
			attack.id = CMD_ATTACK;
			attack.options = c.options;
			attack.PushParam(float(enemy));
			u.queue.push_front(attack);

			cai.inCommand = CMD_STOP;
			cai.tempOrder = true;

			if (cai.lastCommandFrame == frame_) return true;

			cai.lastCommandFrame = frame_;

			MobileCAISlowUpdate(u);
			return true;
		}
	}
	return false;
}

// ---- CGroundMoveType: turning a standing unit onto its target ------------------

// CGroundMoveType::KeepPointingTo
void Sim::KeepPointingTo(Unit& u, const Vec3& pos, float distance, bool aggressive) {
	(void)distance;
	if (u.isAir) { AirKeepPointingTo(u, pos, distance, aggressive); return; }
	if (u.moveDef == nullptr) return;   // (CStaticMoveType::KeepPointingTo does nothing)
	GroundMover& m = u.mover;

	m.mainHeadingPos = pos;
	m.useMainHeading = aggressive;

	if (!m.useMainHeading) return;

	if (u.weapons.empty()) return;

	const Weapon& frontWeapon = u.weapons.front();
	if (frontWeapon.def < 0) return;

	if (!defs_.combat.weaponDefs[size_t(frontWeapon.def)].waterWeapon) m.mainHeadingPos.y = std::max(m.mainHeadingPos.y, 0.0f);

	Vec3 dir1 = frontWeapon.mainDir;
	Vec3 dir2 = m.mainHeadingPos - u.pos;

	// in this case aligning is impossible
	if (dir1.Equals(Vec3(0.0f, 1.0f, 0.0f))) return;

	dir1 = dir1.Normalized2D();
	dir2 = dir2.Normalized2D();

	if (dir2.Equals(Vec3())) return;

	const int16_t heading = int16_t(HeadingFromVector(dir2.x, dir2.z) - HeadingFromVector(dir1.x, dir1.z));

	if (u.heading == heading) return;

	// NOTE:
	//   by changing the progress-state here (which seems redundant),
	//   SlowUpdate can suddenly request a new path for us even after
	//   StopMoving (which clears pathID; CAI often calls StopMoving
	//   before unit is at goalPos!)
	//   for this reason StopMoving always updates goalPos so internal
	//   GetNewPath's are no-ops (while CAI does not call StartMoving)
	if (WeaponTestRange(u, frontWeapon, m.mainHeadingPos, WeaponTarget::OfPos(m.mainHeadingPos, true))) return;

	m.progress = MoveProgress::Active;
}

// CGroundMoveType::SetMainHeading: orients owner so that weapon[0]'s arc
// includes mainHeadingPos
void Sim::SetMainHeading(Unit& u) {
	GroundMover& m = u.mover;

	if (!m.useMainHeading || u.weapons.empty() || u.weapons.front().def < 0) {
		ChangeHeading(u, u.heading);
		return;
	}

	const Weapon& frontWeapon = u.weapons.front();

	const Vec3 dir1 = frontWeapon.mainDir.Normalized2D();
	const Vec3 dir2 = (m.mainHeadingPos - u.pos).Normalized2D();

	if (dir2.Equals(Vec3())) return;

	const int16_t newHeading = int16_t(HeadingFromVector(dir2.x, dir2.z) - HeadingFromVector(dir1.x, dir1.z));

	if (m.progress == MoveProgress::Active) {
		if (u.heading != newHeading) {
			// start or continue turning
			ChangeHeading(u, newHeading);
		} else {
			// stop turning
			m.progress = MoveProgress::Done;
		}

		return;
	}

	if (u.heading == newHeading) return;

	if (WeaponTestRange(u, frontWeapon, m.mainHeadingPos, WeaponTarget::OfPos(m.mainHeadingPos, true))) return;

	m.progress = MoveProgress::Active;
}

}  // namespace commandsim
