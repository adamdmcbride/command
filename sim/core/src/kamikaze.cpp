// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Kamikaze units: CUnit::SlowUpdateKamikaze (Sim/Units/Unit.cpp), run from
// every slow update of a unit with UnitDef::canKamikaze ("kamikaze"). Within
// kamikazeDist ("kamikazeDistance" + 25, as UnitDef.cpp reads it) of an enemy
// it blows itself up. kamikazeUseLOS picks CGameHelper::GetEnemyUnits (in LOS
// or radar) over GetEnemyUnitsNoLosTest. The synced call-in AllowUnitKamikaze
// may refuse; without it the unit always may (CEventHandler's
// ControlIterateDefTrue over no clients), so it blows up as soon as an enemy
// is in reach. BAR's kamikaze units are raptors and scavengers, which no
// recording has. Lane M of R-0277.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

// CGameHelper::GetEnemyUnitsNoLosTest: Filter::Enemy, Query::AllUnitsById
void Sim::GetEnemyUnitsNoLosTest(const Vec3& pos, float searchRadius, int searchAllyteam, std::vector<int>& out) {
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
				if (unit.cs.neutral) continue;
				if ((pos - UnitMidPos(unit)).SqLength2D() <= searchRadius * searchRadius) out.push_back(id);
			}
		});
	}
}

// CUnit::SlowUpdateKamikaze
void Sim::SlowUpdateKamikaze(Unit& u, bool scanForTargets) {
	const CombatUnitDef* cu = defs_.CombatOf(*u.def);
	if (cu == nullptr || !cu->canKamikaze) return;

	const float kamikazeDist = cu->kamikazeDist;

	// if on FAW, actively look for targets close to us
	if (scanForTargets) {
		std::vector<int> targetIDs;
		if (cu->kamikazeUseLOS) {
			GetEnemyUnits(u.pos, kamikazeDist, u.allyTeam, targetIDs);
		} else {
			GetEnemyUnitsNoLosTest(u.pos, kamikazeDist, u.allyTeam, targetIDs);
		}

		for (const int targetId : targetIDs) {
			const Unit* target = GetUnit(targetId);
			if (target == nullptr) continue;

			if (u.pos.SqDistance(target->pos) >= Square(kamikazeDist)) continue;

			const bool allowed = target->speed.Dot(u.pos - target->pos) > 0.0f;
			if (!(listener_ == nullptr || listener_->AllowUnitKamikaze(u.id, targetId, allowed))) continue;

			// (by default) self-destruct when target starts moving away from us, should maximize damage
			KillUnitInternal(u, nullptr, true, false, -DAMAGE_KAMIKAZE_ACTIVATED);
			return;
		}
	}

	bool near = false;
	bool kill = false;
	const WeaponTarget& curTarget = u.ws.curTarget;

	switch (curTarget.type) {
		case WeaponTarget::Unit: {
			const Unit* target = GetUnit(curTarget.unitId);
			if (target == nullptr) break;
			near = (u.pos.SqDistance(target->pos) < Square(kamikazeDist));
			kill = (near && (listener_ == nullptr || listener_->AllowUnitKamikaze(u.id, target->id, near)));
		} break;
		case WeaponTarget::Pos: {
			near = (u.pos.SqDistance(curTarget.groundPos) < Square(kamikazeDist));
			kill = (near && (listener_ == nullptr || listener_->AllowUnitKamikaze(u.id, u.id, near)));   // weird
		} break;
		default: break;
	}

	if (!kill) return;

	KillUnitInternal(u, nullptr, true, false, -DAMAGE_KAMIKAZE_ACTIVATED);
}

}  // namespace barsim
