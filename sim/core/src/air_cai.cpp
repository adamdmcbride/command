// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CAirCAI (Sim/Units/CommandAI/AirCAI.cpp): the orders of strafing aircraft
// (fighters, bombers, scouts). Hovering aircraft have a CMobileCAI or a
// CBuilderCAI (builder_cai.cpp, mobile_attack_cai.cpp).
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

namespace {

// SpringMath's ClosestPointOnLine: the point of the piece l1..l2 nearest p
Vec3 ClosestPointOnLine(const Vec3& l1, const Vec3& l2, const Vec3& p) {
	const Vec3 ldir(l2 - l1);
	const Vec3 pdir(p - l1);

	const float length = ldir.Length();

	if (length < 1e-4f) return l1;

	const float pdist = ldir.Dot(pdir) / length;
	const float cdist = Clamp(pdist, 0.0f, length);

	return (l1 + ldir * (cdist / length));
}

// SpringMath's LinePointDist
float LinePointDist(const Vec3& l1, const Vec3& l2, const Vec3& p) {
	const Vec3 dir = (l2 - l1).Normalized();
	const Vec3 vec = dir * Clamp(dir.Dot(p - l1), 0.0f, dir.Dot(l2 - l1));
	const Vec3  p2 = p - vec;
	return (p2 - l1).Length();
}

}  // namespace

// UnitDef::IsFighterAirUnit: a strafing aircraft whose first weapon is neither
// an air torpedo nor a bomb (UnitDef::HasBomberWeapon, WeaponDef::IsAircraftWeapon)
bool Sim::AirIsFighter(const Unit& u) const {
	const CombatUnitDef* cu = defs_.CombatOf(*u.def);
	if (!u.def->IsStrafingAirUnit() || cu == nullptr || cu->weapons.empty()) return false;
	const int def = cu->weapons[0].def;
	if (def < 0) return false;
	const WeaponType type = defs_.combat.weaponDefs[size_t(def)].type;
	return type != WeaponType::TorpedoLauncher && type != WeaponType::AircraftBomb;
}

bool Sim::AirCAIGiveCommandReal(Unit& u, const Command& c) {
	// take care not to allow aircraft to be ordered to move out of the map
	if ((c.id != CMD_MOVE) && !AllowedCommand(u, c)) return false;

	if (c.id == CMD_MOVE && c.numParams >= 3 &&
	    (c.params[0] < 0.0f || c.params[2] < 0.0f || c.params[0] > float(map_.mapx * SQUARE_SIZE) || c.params[2] > float(map_.mapy * SQUARE_SIZE)))
		return false;
	for (int i = 0; i < c.numParams; ++i) {
		if (!(c.params[i] == c.params[i])) return false;
	}

	if (c.id == CMD_AUTOREPAIRLEVEL) return true;
	if (c.id == CMD_IDLEMODE) {
		if (c.numParams == 0) return false;
		switch (ToInt(c.params[0])) {
			case 0: { u.air.autoLand = false; break; }
			case 1: { u.air.autoLand = true;  break; }
			default: break;
		}
		return true;
	}

	if (!(c.options & OPT_SHIFT) && !IsNonQueueingCommand(u, c.id)) u.cai.tempOrder = false;

	if (c.id == CMD_AREA_ATTACK && c.numParams < 4) {
		Command c2 = c;
		c2.id = CMD_ATTACK;
		GiveAllowedCommand(u, c2);
		return true;
	}

	GiveAllowedCommand(u, c);
	return true;
}

void Sim::AirCAISlowUpdate(Unit& u) {
	if (!u.queue.empty() && u.queue.front().timeOut < frame_) {
		StopMoveAndFinishCommand(u);
		return;
	}

	// avoid the invalid (CStrafeAirMoveType*) cast
	if (u.scriptMoveCtrl) return;

	// AUTO_GENERATE_ATTACK_ORDERS
	if (u.queue.empty()) {
		// queue remains empty if no target, can bail early
		if (!AirCAIAutoGenerateTarget(u)) return;
	}

	switch (u.queue.front().id) {
		case CMD_WAIT: {
			if ((u.air.aircraftState == AircraftState::Flying) && u.air.autoLand && !u.def->air.DontLand()) StopMove(u);
			return;
		}
		case CMD_AREA_ATTACK: { AirCAIExecuteAreaAttack(u); return; }
		// CMobileCAI::Execute
		case CMD_MOVE:   { AirCAIExecuteMove(u);  return; }
		case CMD_FIGHT:  { AirCAIExecuteFight(u); return; }
		case CMD_GUARD:  { AirCAIExecuteGuard(u); return; }
		case CMD_PATROL: {
			// CMobileCAI::ExecutePatrol
			const Command c = u.queue.front();
			if (c.numParams < 3) return;
			const Command temp = Command::Fight(c.params[0], c.params[1], c.params[2], uint8_t(c.options | OPT_INTERNAL));
			u.queue.push_back(c);
			u.queue.pop_front();
			u.queue.push_front(temp);
			if (listener_ != nullptr) { Command patrol; patrol.id = CMD_PATROL; listener_->AiCommandFinished(u.id, patrol); }
			AirCAIExecuteFight(u);
			return;
		}
		case CMD_STOP: { ExecuteStop(u); return; }
		default: { CommandAISlowUpdate(u); return; }
	}
}

// CAirCAI::AirAutoGenerateTarget
bool Sim::AirCAIAutoGenerateTarget(Unit& u) {
	if (u.weapons.empty()) return false;

	const bool autoLand = !u.def->air.DontLand() && u.air.autoLand;
	const bool autoAttack = ((u.fireState >= FIRESTATE_FIREATWILL) && (u.moveState != MOVESTATE_HOLDPOS));
	const bool isFlying = (u.air.aircraftState == AircraftState::Flying);

	float searchRadius = 1000.0f * float(u.moveState);

	if (!u.def->canAttack || !autoAttack || u.ws.maxRange <= 0.0f) return false;

	// pass bogus target-id and weapon-number s.t. script knows context and can set radius
	if (combatCallins_.allowWeaponTarget && !combatCallins_.allowWeaponTarget(u.id, -1, -1, 0, &searchRadius)) return false;

	if (isFlying && autoLand) StopMove(u);

	Weapon& wpn = u.weapons[0];
	int tgt = -1;

	if (u.air.isFighter) {
		tgt = GetClosestEnemyAircraft(u.pos + u.speed * 10.0f, searchRadius, u.allyTeam);
	} else {
		tgt = GetClosestValidTarget(u.pos + u.speed * 20.0f, searchRadius, u.allyTeam, u);
	}

	if (!IsValidAttackTarget(u, GetUnit(tgt), &wpn)) return false;
	if (combatCallins_.allowWeaponTarget
	    && !combatCallins_.allowWeaponTarget(u.id, tgt, wpn.weaponNum, (wpn.def >= 0) ? EngineWeaponDefId(wpn.def) : -1, nullptr)) return false;

	Command c;
	c.id = CMD_ATTACK;
	c.options = OPT_INTERNAL;
	c.PushParam(float(tgt));
	u.queue.push_front(c);
	u.cai.inCommand = CMD_STOP;
	return true;
}

void Sim::AirCAIExecuteMove(Unit& u) {
	const Vec3 cmdPos = u.queue.front().Pos();

	SetGoal(u, cmdPos, float(SQUARE_SIZE));

	const float mtRadius = std::max(u.air.turnRadius + 2 * SQUARE_SIZE, 128.0f);
	const float sqRadius = Square(mtRadius);

	// we're either circling or will get to the target in 8 frames
	if ((u.pos - cmdPos).SqLength2D() < sqRadius || (u.pos + u.speed * 8.0f - cmdPos).SqLength2D() < Square(127.0f)) StopMoveAndFinishCommand(u);
}

void Sim::AirCAIExecuteFight(Unit& u) {
	CommandAIState& cai = u.cai;

	if (cai.tempOrder) {
		cai.tempOrder = false;
		cai.inCommand = CMD_FIGHT;
	}

	const Command c = u.queue.front();
	if (c.numParams < 3) return;

	if (c.numParams >= 6) {
		if (cai.inCommand == CMD_STOP) cai.commandPos1 = c.PosAt(3);
	} else {
		// HACK to make sure the line (commandPos1,commandPos2) is NOT
		// rotated (only shortened) if we reach this because the previous return
		// fight command finished by the 'if((curPos-pos).SqLength2D()<(127*127)){'
		// condition, but is actually updated correctly if you click somewhere
		// outside the area close to the line (for a new command).
		cai.commandPos1 = ClosestPointOnLine(cai.commandPos1, cai.commandPos2, u.pos);

		if ((u.pos - cai.commandPos1).SqLength2D() > Square(150.0f)) cai.commandPos1 = u.pos;
	}

	if (cai.inCommand == CMD_STOP) {
		cai.inCommand = CMD_FIGHT;
		cai.commandPos2 = c.Pos();
	}

	const auto pushAttack = [&](int enemy) {
		// make the attack-command inherit <c>'s options
		// (if <c> is internal, then so are the attacks)
		Command attack;
		attack.id = CMD_ATTACK;
		attack.options = c.options;
		attack.PushParam(float(enemy));
		u.queue.push_front(attack);

		cai.tempOrder = true;
		cai.inCommand = CMD_STOP;
	};

	// CMD_FIGHT is pretty useless if !canAttack, but we try to honour the modders wishes anyway...
	if ((u.fireState >= FIRESTATE_FIREATWILL) && (u.moveState != MOVESTATE_HOLDPOS) && (u.ws.maxRange > 0.0f) && u.def->canAttack) {
		int enemy = -1;

		if (u.air.isFighter) {
			const Vec3 ofs = u.speed * 10.0f;
			const Vec3 pos = ClosestPointOnLine(cai.commandPos1, cai.commandPos2, u.pos + ofs);

			enemy = GetClosestEnemyAircraft(pos, 1000.0f * float(u.moveState), u.allyTeam);
		}

		if (IsValidAttackTarget(u, GetUnit(enemy), nullptr) &&
		    (u.moveState != MOVESTATE_MANEUVER || LinePointDist(cai.commandPos1, cai.commandPos2, GetUnit(enemy)->pos) < 1000)) {
			pushAttack(enemy);

			if (u.air.lastPC1 != frame_) { // avoid infinite loops
				u.air.lastPC1 = frame_;
				AirCAISlowUpdate(u);
			}
			return;
		}

		{
			const Vec3 ofs = u.speed * 20.0f;
			const Vec3 pos = ClosestPointOnLine(cai.commandPos1, cai.commandPos2, u.pos + ofs);

			if ((enemy = GetClosestValidTarget(pos, 500.0f * float(u.moveState), u.allyTeam, u)) >= 0) {
				PushOrUpdateReturnFight(u);
				pushAttack(enemy);

				// avoid infinite loops (?)
				if (u.air.lastPC2 != frame_) {
					u.air.lastPC2 = frame_;
					AirCAISlowUpdate(u);
				}
				return;
			}
		}
	}

	AirCAIExecuteMove(u);
}

void Sim::AirCAIExecuteAttack(Unit& u) {
	CommandAIState& cai = u.cai;
	const Command c = u.queue.front();
	u.air.targetAge++;

	const Unit* orderTarget = GetUnit(cai.orderTarget);

	if (cai.tempOrder && u.moveState == MOVESTATE_MANEUVER) {
		// limit how far away we fly
		if (orderTarget != nullptr && LinePointDist(cai.commandPos1, cai.commandPos2, orderTarget->pos) > 1500) {
			UnitDropCurrentAttackTargetInternal(u);
			StopMoveAndFinishCommand(u);
			return;
		}
	}

	if (cai.inCommand == CMD_ATTACK) {
		if (cai.targetDied || (c.numParams == 1 && UpdateTargetLostTimer(u, ToInt(c.params[0])) == 0)) {
			StopMoveAndFinishCommand(u);
			return;
		}
		if (orderTarget != nullptr) {
			if (EngineAtLeast(kEngine2026_09_03) ? SkipCrashingTarget(orderTarget) : (orderTarget->def->canFly && orderTarget->crashing)) {
				UnitDropCurrentAttackTargetInternal(u);
				StopMoveAndFinishCommand(u);
				return;
			}
			if (!(c.options & OPT_ALT) && SkipParalyzeTarget(u, orderTarget)) {
				UnitDropCurrentAttackTargetInternal(u);
				StopMoveAndFinishCommand(u);
				return;
			}
		}
	} else {
		u.air.targetAge = 0;

		if (c.numParams == 1) {
			Unit* targetUnit = Find(ToInt(c.params[0]));

			// (modInfo.targetableTransportedUnits: off in BAR)
			if (targetUnit == nullptr || targetUnit == &u || targetUnit->tr.transporterId >= 0) {
				StopMoveAndFinishCommand(u);
				return;
			}
			if (SkipCrashingTarget(targetUnit)) {
				StopMoveAndFinishCommand(u);
				return;
			}

			SetGoal(u, targetUnit->pos, u.mover.cancelDistanceSq);
			cai.orderTarget = targetUnit->id;   // SetOrderTarget
			UnitAttackUnitInternal(u, targetUnit, !c.IsInternalOrder(), false);

			cai.inCommand = CMD_ATTACK;
		} else {
			SetGoal(u, c.Pos(), u.mover.cancelDistanceSq);
			UnitAttackGroundInternal(u, c.Pos(), !c.IsInternalOrder(), false);

			cai.inCommand = CMD_ATTACK;
		}
	}
}

void Sim::AirCAIExecuteAreaAttack(Unit& u) {
	CommandAIState& cai = u.cai;
	const Command c = u.queue.front();

	if (cai.targetDied) {
		cai.targetDied = false;
		cai.inCommand = CMD_STOP;
	}

	const Vec3 pos = c.Pos();
	const float radius = c.params[3];

	if (cai.inCommand == CMD_ATTACK) {
		if (u.air.aircraftState == AircraftState::Landed) cai.inCommand = CMD_STOP;

		const Unit* orderTarget = GetUnit(cai.orderTarget);
		if (orderTarget != nullptr && orderTarget->pos.SqDistance2D(pos) > Square(radius)) {
			// target wandered out of the attack-area
			cai.orderTarget = -1;
			AirCAISelectNewAreaAttackTargetOrPos(u, c);
		}
	} else {
		if (u.air.aircraftState != AircraftState::Landed) {
			cai.inCommand = CMD_ATTACK;

			AirCAISelectNewAreaAttackTargetOrPos(u, c);
		}
	}
}

void Sim::AirCAISelectNewAreaAttackTargetOrPos(Unit& u, const Command& ac) {
	const Vec3 pos = ac.Pos();
	const float radius = ac.params[3];

	std::vector<int> found;
	GetEnemyUnits(pos, radius, u.allyTeam, found);
	if (found.empty()) {
		Vec3 attackPos = pos + (rng_.NextVector() * radius);
		attackPos.y = std::max(0.0f, map_.HeightReal(attackPos.x, attackPos.z));

		UnitAttackGroundInternal(u, attackPos, !ac.IsInternalOrder(), false);
		SetGoal(u, attackPos, float(SQUARE_SIZE));
	} else {
		const int unitId = found[rng_.NextInt(uint32_t(found.size()))];
		Unit* targetUnit = Find(unitId);

		u.cai.orderTarget = unitId;
		UnitAttackUnitInternal(u, targetUnit, !ac.IsInternalOrder(), false);
		SetGoal(u, targetUnit->pos, float(SQUARE_SIZE));
	}
}

void Sim::AirCAIExecuteGuard(Unit& u) {
	const Command c = u.queue.front();
	const Unit* guardee = GetUnit(ToInt(c.params[0]));

	if (guardee == nullptr) {
		StopMoveAndFinishCommand(u);
		return;
	}
	if (UpdateTargetLostTimer(u, guardee->id) == 0) {
		StopMoveAndFinishCommand(u);
		return;
	}

	const Unit* attacker = GetUnit(guardee->cs.lastAttackerId);
	const bool pushAttackCommand = (u.ws.maxRange > 0.0f) && u.def->canAttack && ((guardee->cs.lastAttackFrame + 40) < frame_)
	                            && IsValidAttackTarget(u, attacker, nullptr);

	if (pushAttackCommand) {
		Command attack;
		attack.id = CMD_ATTACK;
		attack.options = uint8_t(c.options | OPT_INTERNAL);
		attack.PushParam(float(attacker->id));
		u.queue.push_front(attack);
		AirCAISlowUpdate(u);
	} else {
		Vec3 p = guardee->pos;
		if (!InBounds(p)) {
			p.x = Clamp(p.x, 0.0f, map_.MaxX());
			p.z = Clamp(p.z, 0.0f, map_.MaxZ());
		}
		Command c2 = Command::Move(p.x, p.y, p.z, uint8_t(c.options | OPT_INTERNAL));
		c2.timeOut = frame_ + 60;
		u.queue.push_front(c2);
	}
}

// CGameHelper::GetClosestEnemyAircraft(nullptr, ...): Filter::EnemyAircraft, Query::ClosestUnit
int Sim::GetClosestEnemyAircraft(const Vec3& pos, float searchRadius, int searchAllyteam) {
	float closeSqDist = searchRadius * searchRadius;
	int closeUnit = -1;
	std::vector<int> found;
	QueryEnemyUnits(pos, searchRadius, searchAllyteam, found);
	for (const int id : found) {
		const Unit& unit = units_[size_t(id)];
		// (UPSTREAM-SYNC b6a618f3f, 2026.09.03: Filter::EnemyAircraft honours fireAtCrashing)
		if (!unit.def->canFly || (unit.crashing && !(EngineAtLeast(kEngine2026_09_03) && combatRules_.fireAtCrashing))) continue;
		const float sqDist = (pos - UnitMidPos(unit)).SqLength2D();
		if (sqDist <= closeSqDist) {
			closeSqDist = sqDist;
			closeUnit = id;
		}
	}
	return closeUnit;
}

// CGameHelper::GetEnemyUnits: Filter::Enemy_InLos, Query::AllUnitsById
void Sim::GetEnemyUnits(const Vec3& pos, float searchRadius, int searchAllyteam, std::vector<int>& out) {
	out.clear();
	std::vector<int> found;
	QueryEnemyUnits(pos, searchRadius, searchAllyteam, found);
	for (const int id : found) {
		if ((pos - UnitMidPos(units_[size_t(id)])).SqLength2D() <= searchRadius * searchRadius) out.push_back(id);
	}
}

// QueryUnits with Filter::Enemy_InLos: the units of the quads around `pos`, ally
// team by ally team, in the order CGameHelper meets them
void Sim::QueryEnemyUnits(const Vec3& pos, float searchRadius, int searchAllyteam, std::vector<int>& out) {
	out.clear();
	const uint32_t tempNum = ++queryStamp_;

	std::vector<int> allyTeams;
	for (const int team : TeamIds()) {
		const int at = AllyTeamOf(team);
		if (std::find(allyTeams.begin(), allyTeams.end(), at) == allyTeams.end()) allyTeams.push_back(at);
	}
	std::sort(allyTeams.begin(), allyTeams.end());

	for (const int t : allyTeams) {
		if (AlliedAllyTeams(searchAllyteam, t)) continue;
		ForQuadsWith(t & 7, pos, searchRadius, [&](int qi) {
			for (const int id : quadUnits_[size_t(qi)]) {
				Unit& unit = units_[size_t(id)];
				if (unit.allyTeam != t || unit.queryStamp == tempNum) continue;
				unit.queryStamp = tempNum;
				if ((WeaponLosStatus(unit, searchAllyteam) & (LOS_INLOS | LOS_INRADAR)) == 0) continue;
				if (unit.cs.neutral) continue;
				out.push_back(id);
			}
		});
	}
}

}  // namespace barsim
