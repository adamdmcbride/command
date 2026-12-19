// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Units changing hands: CUnit::ChangeTeam, ChangeTeamReset and
// StopAttackingAllyTeam, CFactory::ChangeTeam, CTeam::GiveEverythingTo.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

bool Sim::ChangeUnitTeam(int unitId, int newTeam, bool captured) {
	Unit* u = Find(unitId);
	if (u == nullptr || u->isDead) return false;
	if (newTeam < 0 || GetTeam(newTeam) == nullptr) return false;

	// do not allow unit count violations due to team swapping
	// (this includes unit captures)
	if (NumUnitsByTeamAndDef(newTeam, u->def->id) >= u->def->maxThisUnit) return false;

	if (listener_ != nullptr && !listener_->AllowUnitTransfer(unitId, newTeam, captured)) return false;
	if ((u = Find(unitId)) == nullptr) return false;

	const int oldTeam = u->team;
	// CUnit::ChangeTeam: a unit that changes hands is let go
	if (u->dc.active) ReleaseDirectControl(*u);

	if (listener_ != nullptr) {
		listener_->UnitTaken(unitId, oldTeam, newTeam);
		if ((u = Find(unitId)) == nullptr) return false;
	}
	// CLosHandler::UnitTaken
	LosRemoveUnit(*u, false);

	// remove for old allyteam
	RemoveUnitFromQuads(*u);

	if (!u->beingBuilt) {
		TeamRef(oldTeam).resStorage -= u->eco.storage;
		TeamRef(newTeam).resStorage += u->eco.storage;
	}

	// CTeam::RemoveUnit, AddUnit
	if (captured) {
		TeamRef(oldTeam).CurrentStats().unitsOutCaptured++;
		TeamRef(newTeam).CurrentStats().unitsCaptured++;
	} else {
		TeamRef(oldTeam).CurrentStats().unitsSent++;
		TeamRef(newTeam).CurrentStats().unitsReceived++;
	}

	u->team = newTeam;
	u->allyTeam = AllyTeamOf(newTeam);
	u->cs.neutral = false;

	if (los_.enabled && u->los.inited) {
		for (int at = 0; at < los_.config.numAllyTeams; ++at) {
			if (at == u->allyTeam) {
				UnitSetLosStatus(*u, at, LOS_ALL_MASK_BITS | LOS_INLOS | LOS_INRADAR | LOS_PREVLOS | LOS_CONTRADAR);
			} else {
				// re-calc LOS status
				u->los.losStatus[size_t(at)] = 0;
				UnitUpdateLosStatus(*u, at);
			}
			if ((u = Find(unitId)) == nullptr) return true;
		}
	}

	// insert for new allyteam
	MovedUnit(*u);

	if (listener_ != nullptr) {
		listener_->UnitGiven(unitId, oldTeam, newTeam);
		if ((u = Find(unitId)) == nullptr) return true;
	}

	// reset states and clear the queues
	if (AllyTeamOf(oldTeam) != AllyTeamOf(newTeam)) ChangeTeamReset(*u);

	// CFactory::ChangeTeam: what it is building goes along
	if ((u = Find(unitId)) != nullptr && u->def->isFactory && Find(u->factory.curBuild) != nullptr) ChangeUnitTeam(u->factory.curBuild, newTeam, captured);
	return true;
}

// CUnit::StopAttackingAllyTeam
void Sim::StopAttackingAllyTeam(Unit& u, int ally) {
	const auto isOf = [&](int id) { const Unit* t = Find(id); return (t != nullptr && t->allyTeam == ally); };

	if (u.cs.lastAttackerId >= 0 && isOf(u.cs.lastAttackerId)) u.cs.lastAttackerId = -1;
	if (u.ws.curTarget.type == WeaponTarget::Unit && isOf(u.ws.curTarget.unitId)) UnitDropCurrentAttackTargetInternal(u);

	// CCommandAI::StopAttackingTargetIf
	const auto removeCmd = [&](const Command& c) {
		return (c.numParams == 1 && (c.id == CMD_FIGHT || c.id == CMD_ATTACK) && isOf(ToInt(c.params[0])));
	};
	StopAttackingTargetIf(u, removeCmd);

	for (Weapon& w : u.weapons) {
		if (w.currentTarget.type == WeaponTarget::Unit && isOf(w.currentTarget.unitId)) WeaponDropCurrentTarget(w);
	}
}

// CUnit::ChangeTeamReset
void Sim::ChangeTeamReset(Unit& unit) {
	const int unitId = unit.id, allyTeam = unit.allyTeam;

	// stop friendly units shooting at us (Recoil asks the units that listen to
	// this one's death: the ones that aim at it, are told to attack it or were
	// hit by it last)
	for (const int id : std::vector<int>(active_)) {
		Unit* o = Find(id);
		if (o == nullptr || id == unitId || o->allyTeam != allyTeam) continue;
		bool listens = (o->cs.lastAttackerId == unitId) || (o->ws.curTarget.type == WeaponTarget::Unit && o->ws.curTarget.unitId == unitId);
		for (const Weapon& w : o->weapons) listens = listens || (w.currentTarget.type == WeaponTarget::Unit && w.currentTarget.unitId == unitId);
		for (const Command& c : o->queue) listens = listens || (c.numParams == 1 && ToInt(c.params[0]) == unitId && (c.id == CMD_FIGHT || c.id == CMD_ATTACK));
		if (!listens) continue;
		StopAttackingAllyTeam(*o, allyTeam);
	}
	// and stop shooting at friendly ally teams
	if (Unit* u = Find(unitId)) StopAttackingAllyTeam(*u, allyTeam);

	const auto give = [&](int id, float param, int numParams, uint32_t options = 0) {
		Unit* u = Find(unitId);
		if (u == nullptr) return;
		Command c;
		c.id = id;
		c.options = uint8_t(options);
		c.numParams = numParams;
		c.params[0] = param;
		GiveCommandSynced(*u, c);
	};

	// clear the commands (newUnitCommands for factories)
	give(CMD_STOP, 0.0f, 0);

	// clear the build commands for factories
	if (Unit* u = Find(unitId); u != nullptr && u->def->isFactory) {
		std::vector<int> ids;
		for (const Command& c : u->queue) ids.push_back(c.id);
		for (const int id : ids) give(id, 0.0f, 0, OPT_RIGHT);
	}

	Unit* u = Find(unitId);
	if (u == nullptr) return;
	const UnitDef& ud = *u->def;

	// deactivate to prevent the old give metal maker trick
	give(CMD_ONOFF, 0.0f, 1);
	// reset repeat state
	give(CMD_REPEAT, 0.0f, 1);
	// reset cloak state
	if (SensorDefOf(ud).canCloak) give(95 /* CMD_CLOAK */, 0.0f, 1);
	// reset move state
	if (ud.canMove || ud.isBuilder) give(CMD_MOVE_STATE, 1.0f, 1);
	// reset fire state
	if ((u = Find(unitId)) != nullptr && (!u->weapons.empty() || ud.isFactory)) give(CMD_FIRE_STATE, 2.0f, 1);
	// (trajectory: no BAR unit offers the order)
}

// CTeam::GiveEverythingTo (a team given away: NETMSG_TEAM / TEAMMSG_GIVEAWAY).
// `allowResource` is eventHandler.AllowResourceTransfer.
bool Sim::GiveEverythingTo(int fromTeam, int toTeam) {
	if (fromTeam == toTeam || GetTeam(fromTeam) == nullptr || GetTeam(toTeam) == nullptr) return false;

	const float metal = TeamRef(fromTeam).res.metal, energy = TeamRef(fromTeam).res.energy;
	if (listener_ == nullptr || listener_->AllowResourceTransfer(fromTeam, toTeam, 'm', metal)) {
		TeamRef(toTeam).res.metal += TeamRef(fromTeam).res.metal;
		TeamRef(fromTeam).res.metal = 0.0f;
	}
	if (listener_ == nullptr || listener_->AllowResourceTransfer(fromTeam, toTeam, 'e', energy)) {
		TeamRef(toTeam).res.energy += TeamRef(fromTeam).res.energy;
		TeamRef(fromTeam).res.energy = 0.0f;
	}

	// Optimistically give *all* of team's unit limit to target
	TeamRef(toTeam).maxUnits += TeamRef(fromTeam).maxUnits;
	TeamRef(fromTeam).maxUnits = 0;

	// (the list loses the unit that left to its last one: spring::VectorErase)
	std::vector<int> teamUnits;
	if (listener_ == nullptr || !listener_->TeamUnitOrder(fromTeam, teamUnits)) {
		for (const int id : active_) {
			if (units_[size_t(id)].team == fromTeam) teamUnits.push_back(id);
		}
	}
	for (size_t i = 0; i < teamUnits.size();) {
		if (!ChangeUnitTeam(teamUnits[i], toTeam, false)) { i++; continue; }
		teamUnits[i] = teamUnits.back();
		teamUnits.pop_back();
	}

	// Some of the above transfers may have failed
	int numUnits = 0;
	for (const int id : active_) numUnits += int(units_[size_t(id)].team == fromTeam);
	TeamRef(fromTeam).maxUnits = numUnits;
	TeamRef(toTeam).maxUnits -= numUnits;
	return true;
}

// LuaSyncedCtrl::ShareTeamResource (no allowance is asked)
bool Sim::ShareTeamResource(int fromTeam, int toTeam, char type, float amount) {
	if (GetTeam(fromTeam) == nullptr || GetTeam(toTeam) == nullptr) return false;
	Team& team1 = TeamRef(fromTeam);
	Team& team2 = TeamRef(toTeam);
	if (type == 'm') {
		amount = std::min(amount, float(team1.res.metal));
		team1.res.metal -= amount;
		team1.resSent.metal += amount;
		team2.res.metal += amount;
		team2.resReceived.metal += amount;
		team1.CurrentStats().metalSent += amount;
		team2.CurrentStats().metalReceived += amount;
	} else if (type == 'e') {
		amount = std::min(amount, float(team1.res.energy));
		team1.res.energy -= amount;
		team1.resSent.energy += amount;
		team2.res.energy += amount;
		team2.resReceived.energy += amount;
		team1.CurrentStats().energySent += amount;
		team2.CurrentStats().energyReceived += amount;
	}
	return true;
}

}  // namespace barsim
