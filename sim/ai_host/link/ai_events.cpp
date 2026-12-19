// Command Engine, Skirmish AI host (GPL v2 or later).
//
// A port of CEngineOutHandler's event routing (Recoil 2026.06.08). The
// macros there become loops here; the order of AIs is the order of creation
// (activeSkirmishAIs), and within a team the team's AIs in that order.
#include "ai_host/ai_events.h"

#include <vector>

#include "barsim/los_handler.h"
#include "barsim/sim.h"

#include "ExternalAI/Interface/AISEvents.h"
#include "ExternalAI/Interface/SSkirmishAICallback.h"

#define AIH_LINK_SIDE 1
#include "events.inc"

namespace aih_link { int ExtractAICommandTopic(const barsim::Command& c); }   // commands_impl.cpp

namespace aih {

namespace {
bool Ally(int a, int b) { return a == b; }   // teamHandler.Ally without SetAlly
}  // namespace

int AiEvents::AllyOf(const AiLink* link) const { return sim_.AllyTeamOf(link->Team()); }

// IsUnitInLosOrRadarOfAllyTeam: global LOS counts (a new unit's LOS state is
// not set yet when it is created)
bool AiEvents::InLosOrRadar(const barsim::Unit& unit, int allyTeam) const {
	return sim_.GetGlobalLos(allyTeam) || (sim_.UnitLosStatus(unit, allyTeam) & (barsim::LOS_INLOS | barsim::LOS_INRADAR)) != 0;
}

void AiEvents::Update(int frame) {
	for (AiLink* l : links_) { Writer w; EncodeUpdate(w, frame); l->Deliver(w); }
}

// DO_FOR_ENEMY_SKIRMISH_AIS, then DO_FOR_TEAM_SKIRMISH_AIS ("enemies first")
void AiEvents::UnitCreated(const barsim::Unit& unit, int builderId) {
	for (AiLink* l : links_) {
		if (Ally(AllyOf(l), unit.allyTeam)) continue;
		if (!CheatEvents(l) && !InLosOrRadar(unit, AllyOf(l))) continue;
		Writer w; EncodeEnemyCreated(w, unit.id); l->Deliver(w);
	}
	for (AiLink* l : links_) {
		if (l->Team() != unit.team) continue;
		Writer w; EncodeUnitCreated(w, unit.id, builderId); l->Deliver(w);
	}
}

void AiEvents::UnitFinished(const barsim::Unit& unit) {
	for (AiLink* l : links_) {
		if (Ally(AllyOf(l), unit.allyTeam)) continue;
		if (!CheatEvents(l) && !InLosOrRadar(unit, AllyOf(l))) continue;
		Writer w; EncodeEnemyFinished(w, unit.id); l->Deliver(w);
	}
	for (AiLink* l : links_) {
		if (l->Team() != unit.team) continue;
		Writer w; EncodeUnitFinished(w, unit.id); l->Deliver(w);
	}
}

void AiEvents::UnitIdle(const barsim::Unit& unit) {
	for (AiLink* l : links_) if (l->Team() == unit.team) { Writer w; EncodeUnitIdle(w, unit.id); l->Deliver(w); }
}

void AiEvents::UnitMoveFailed(const barsim::Unit& unit) {
	for (AiLink* l : links_) if (l->Team() == unit.team) { Writer w; EncodeUnitMoveFailed(w, unit.id); l->Deliver(w); }
}

namespace {
// CUnit::GetErrorPos(allyTeam): midpoint plus the radar error
barsim::Vec3 ErrorPos(const barsim::Sim& sim, const barsim::Unit& u, int allyTeam) {
	const barsim::Vec3 mid = sim.GetUnitMidPos(u.id);
	const barsim::Vec3 err = sim.UnitErrorVector(u, allyTeam);
	return barsim::Vec3(mid.x + err.x, mid.y + err.y, mid.z + err.z);
}
barsim::Vec3 Sub(const barsim::Vec3& a, const barsim::Vec3& b) { return barsim::Vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
}  // namespace

void AiEvents::UnitDamaged(const barsim::Unit& damaged, const barsim::Unit* attacker, float damage, int weaponDefId, bool paralyzer) {
	// the damaged unit's team (not its allies)
	bool anyOwn = false;
	for (AiLink* l : links_) anyOwn |= (l->Team() == damaged.team);
	if (anyOwn) {
		barsim::Vec3 dir;
		if (attacker != nullptr) dir = Sub(ErrorPos(sim_, *attacker, damaged.allyTeam), damaged.pos).Normalized();   // ANormalize
		const bool attackerSeen = attacker != nullptr && InLosOrRadar(*attacker, damaged.allyTeam);
		const float d[3] = {dir.x, dir.y, dir.z};
		for (AiLink* l : links_) {
			if (l->Team() != damaged.team) continue;
			const int visible = (attackerSeen || CheatEvents(l)) ? attacker->id : -1;
			Writer w; EncodeUnitDamaged(w, damaged.id, visible, damage, d, weaponDefId, paralyzer); l->Deliver(w);
		}
	}
	// the attacker's team (not its allies), when not allied with the damaged
	if (attacker == nullptr || Ally(attacker->allyTeam, damaged.allyTeam)) return;
	bool anyAttacker = false;
	for (AiLink* l : links_) anyAttacker |= (l->Team() == attacker->team);
	if (!anyAttacker) return;
	const barsim::Vec3 dir = Sub(attacker->pos, ErrorPos(sim_, damaged, attacker->allyTeam)).Normalized();
	const float d[3] = {dir.x, dir.y, dir.z};
	const bool damagedSeen = InLosOrRadar(damaged, attacker->allyTeam);
	for (AiLink* l : links_) {
		if (l->Team() != attacker->team) continue;
		if (!damagedSeen && !CheatEvents(l)) continue;
		Writer w; EncodeEnemyDamaged(w, damaged.id, attacker->id, damage, d, weaponDefId, paralyzer); l->Deliver(w);
	}
}

void AiEvents::UnitDestroyed(const barsim::Unit& destroyed, const barsim::Unit* attacker, int weaponDefId) {
	const bool attackerSeen = attacker != nullptr && InLosOrRadar(*attacker, destroyed.allyTeam);
	for (AiLink* l : links_) {
		if (l->Team() != destroyed.team) continue;
		const int visible = (attacker != nullptr && (attackerSeen || CheatEvents(l))) ? attacker->id : -1;
		Writer w; EncodeUnitDestroyed(w, destroyed.id, visible, weaponDefId); l->Deliver(w);
	}
	for (AiLink* l : links_) {
		const int ally = AllyOf(l);
		if (Ally(ally, destroyed.allyTeam)) continue;
		if (!CheatEvents(l) && !InLosOrRadar(destroyed, ally)) continue;
		const int mine = (attacker != nullptr && Ally(ally, attacker->allyTeam)) ? attacker->id : -1;
		Writer w; EncodeEnemyDestroyed(w, destroyed.id, mine); l->Deliver(w);
	}
}

void AiEvents::UnitGiven(const barsim::Unit& unit, int oldTeam, int newTeam) {
	const int oldAlly = sim_.AllyTeamOf(oldTeam), newAlly = unit.allyTeam;
	for (AiLink* l : links_) {
		const int ally = AllyOf(l);
		const bool alliedOld = Ally(ally, oldAlly), alliedNew = Ally(ally, newAlly);
		bool inform = (l->Team() == newTeam) || (alliedNew && !alliedOld);
		if (inform) inform = alliedOld || alliedNew || CheatEvents(l) || InLosOrRadar(unit, ally);
		if (!inform) continue;
		Writer w; EncodeUnitGiven(w, unit.id, oldTeam, newTeam); l->Deliver(w);
	}
}

void AiEvents::UnitCaptured(const barsim::Unit& unit, int oldTeam, int newTeam) {
	const int oldAlly = sim_.AllyTeamOf(oldTeam), newAlly = unit.allyTeam;
	for (AiLink* l : links_) {
		const int ally = AllyOf(l);
		const bool alliedOld = Ally(ally, oldAlly), alliedNew = Ally(ally, newAlly);
		bool inform = (l->Team() == oldTeam) || (alliedOld && !alliedNew);
		if (inform) inform = alliedOld || alliedNew || CheatEvents(l) || InLosOrRadar(unit, ally);
		if (!inform) continue;
		Writer w; EncodeUnitCaptured(w, unit.id, oldTeam, newTeam); l->Deliver(w);
	}
}

// DO_FOR_ALLIED_SKIRMISH_AIS: nothing when the unit is allied to the ally team
// that sees it; otherwise every AI of that ally team
#define AIH_FOR_ALLIED(ALLY, UNIT_ALLY, ENCODE)                     \
	if (Ally(ALLY, UNIT_ALLY)) return;                              \
	for (AiLink* l : links_) {                                      \
		if (!Ally(AllyOf(l), ALLY)) continue;                       \
		Writer w; ENCODE; l->Deliver(w);                            \
	}

void AiEvents::UnitEnteredLos(const barsim::Unit& unit, int allyTeam) { AIH_FOR_ALLIED(allyTeam, unit.allyTeam, EncodeEnemyEnterLOS(w, unit.id)) }
void AiEvents::UnitLeftLos(const barsim::Unit& unit, int allyTeam) { AIH_FOR_ALLIED(allyTeam, unit.allyTeam, EncodeEnemyLeaveLOS(w, unit.id)) }
void AiEvents::UnitEnteredRadar(const barsim::Unit& unit, int allyTeam) { AIH_FOR_ALLIED(allyTeam, unit.allyTeam, EncodeEnemyEnterRadar(w, unit.id)) }
void AiEvents::UnitLeftRadar(const barsim::Unit& unit, int allyTeam) { AIH_FOR_ALLIED(allyTeam, unit.allyTeam, EncodeEnemyLeaveRadar(w, unit.id)) }
void AiEvents::SeismicPing(int allyTeam, const barsim::Unit& unit, const float* pos, float strength) {
	AIH_FOR_ALLIED(allyTeam, unit.allyTeam, EncodeSeismicPing(w, pos, strength))
}
#undef AIH_FOR_ALLIED

void AiEvents::WeaponFired(const barsim::Unit& unit, int weaponDefId) {
	for (AiLink* l : links_) if (l->Team() == unit.team) { Writer w; EncodeWeaponFired(w, unit.id, weaponDefId); l->Deliver(w); }
}

void AiEvents::CommandFinished(const barsim::Unit& unit, int aiCommandId, int aiCommandTopic) {
	for (AiLink* l : links_) if (l->Team() == unit.team) { Writer w; EncodeCommandFinished(w, unit.id, aiCommandId, aiCommandTopic); l->Deliver(w); }
}

void AiEvents::PlayerCommandGiven(const std::vector<int>& selected, int aiCommandTopic, int playerId, int playerTeam) {
	for (AiLink* l : links_) if (l->Team() == playerTeam) { Writer w; EncodePlayerCommand(w, selected, aiCommandTopic, playerId); l->Deliver(w); }
}

void AiEvents::ChatMessage(const std::string& msg, int fromPlayer) {
	for (AiLink* l : links_) { Writer w; EncodeMessage(w, fromPlayer, msg); l->Deliver(w); }
}

void AiEvents::SendUnitEvents(AiLink* l) {
	const int ally = AllyOf(l);
	for (const int id : sim_.ActiveUnits()) {
		const barsim::Unit* u = sim_.GetUnit(id);
		if (u == nullptr) continue;
		if (u->team == l->Team()) {
			{ Writer w; EncodeUnitCreated(w, u->id, -1); l->Deliver(w); }
			if (!u->beingBuilt) { Writer w; EncodeUnitFinished(w, u->id); l->Deliver(w); }
			continue;
		}
		if (Ally(u->allyTeam, ally)) continue;
		const unsigned los = sim_.UnitLosStatus(*u, ally);
		if (los & (barsim::LOS_INRADAR | barsim::LOS_INLOS)) { Writer w; EncodeEnemyEnterRadar(w, u->id); l->Deliver(w); }
		if (los & barsim::LOS_INLOS) { Writer w; EncodeEnemyEnterLOS(w, u->id); l->Deliver(w); }
	}
}

// ---- from the listener ----

void AiEvents::FromUnitEvent(const barsim::Sim::UnitEvent& ev) {
	if (links_.empty()) return;
	const barsim::Unit* u = sim_.GetUnit(ev.id);
	if (u == nullptr) return;
	switch (ev.type) {
	case barsim::Sim::UnitEvent::Created: UnitCreated(*u, ev.builder); break;
	case barsim::Sim::UnitEvent::Finished: UnitFinished(*u); break;
	case barsim::Sim::UnitEvent::Destroyed: UnitDestroyed(*u, sim_.GetUnit(ev.attacker), ev.weaponDefId); break;
	}
}

// CUnit::DoDamage: eoh->UnitDamaged only while the unit lives (Lua may have killed it)
void AiEvents::FromUnitDamaged(int unitId, int attackerId, float damage, int weaponDefId, bool paralyzer) {
	if (links_.empty()) return;
	const barsim::Unit* u = sim_.GetUnit(unitId);
	if (u == nullptr || u->isDead) return;
	UnitDamaged(*u, attackerId >= 0 ? sim_.GetUnit(attackerId) : nullptr, damage, weaponDefId, paralyzer);
}

void AiEvents::FromUnitIdle(int unitId) {
	if (const barsim::Unit* u = links_.empty() ? nullptr : sim_.GetUnit(unitId)) UnitIdle(*u);
}

// (the order's AI command id, Command::GetID(true), is not kept by the Sim: -1)
void AiEvents::FromCommandFinished(int unitId, const barsim::Command& cmd) {
	if (const barsim::Unit* u = links_.empty() ? nullptr : sim_.GetUnit(unitId)) CommandFinished(*u, -1, aih_link::ExtractAICommandTopic(cmd));
}

void AiEvents::FromUnitMoveFailed(int unitId) {
	if (const barsim::Unit* u = links_.empty() ? nullptr : sim_.GetUnit(unitId)) UnitMoveFailed(*u);
}

void AiEvents::FromWeaponFired(int unitId, int weaponDefId) {
	if (const barsim::Unit* u = links_.empty() ? nullptr : sim_.GetUnit(unitId)) WeaponFired(*u, weaponDefId);
}

void AiEvents::FromLos(int unitId, int allyTeam, int kind) {
	const barsim::Unit* u = links_.empty() ? nullptr : sim_.GetUnit(unitId);
	if (u == nullptr) return;
	if (kind == 0) UnitEnteredLos(*u, allyTeam);
	else if (kind == 1) UnitLeftLos(*u, allyTeam);
	else if (kind == 2) UnitEnteredRadar(*u, allyTeam);
	else UnitLeftRadar(*u, allyTeam);
}

void AiEvents::FromSeismicPing(int unitId, int allyTeam, const barsim::Vec3& pos, float strength) {
	const barsim::Unit* u = links_.empty() ? nullptr : sim_.GetUnit(unitId);
	if (u == nullptr) return;
	const float p[3] = {pos.x, pos.y, pos.z};
	SeismicPing(allyTeam, *u, p, strength);
}

void AiEvents::FromUnitTaken(int unitId, int oldTeam, int newTeam) {
	if (const barsim::Unit* u = links_.empty() ? nullptr : sim_.GetUnit(unitId)) UnitCaptured(*u, oldTeam, newTeam);
}

void AiEvents::FromUnitGiven(int unitId, int oldTeam, int newTeam) {
	if (const barsim::Unit* u = links_.empty() ? nullptr : sim_.GetUnit(unitId)) UnitGiven(*u, oldTeam, newTeam);
}

}  // namespace aih
