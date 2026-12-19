// Command Engine, Skirmish AI host (GPL v2 or later).
//
// Recoil 2026.06.08's CEngineOutHandler (rts/ExternalAI/EngineOutHandler.cpp)
// over AiLinks: which AI hears which event, with which ids hidden. The match's
// listener calls these at the places Recoil calls eoh->...; each call delivers
// at once and waits for the AI, as Recoil's do. Not part of the Sim.
#pragma once

#include <string>
#include <vector>

#include "ai_host/ai_link.h"
#include "barsim/sim.h"

namespace aih {

class AiEvents {
public:
	explicit AiEvents(barsim::Sim& sim) : sim_(sim) {}

	// CEngineOutHandler::CreateSkirmishAI: in the order the AIs were created
	void Add(AiLink* link) { links_.push_back(link); }
	void Clear() { links_.clear(); }
	const std::vector<AiLink*>& Links() const { return links_; }

	// CGame::SimFrame, after the frame (unsynced part, not while skipping)
	void Update(int frame);
	void UnitCreated(const barsim::Unit& unit, int builderId);
	void UnitFinished(const barsim::Unit& unit);
	void UnitIdle(const barsim::Unit& unit);
	void UnitMoveFailed(const barsim::Unit& unit);
	void UnitDamaged(const barsim::Unit& damaged, const barsim::Unit* attacker, float damage, int weaponDefId, bool paralyzer);
	void UnitDestroyed(const barsim::Unit& destroyed, const barsim::Unit* attacker, int weaponDefId);
	void UnitGiven(const barsim::Unit& unit, int oldTeam, int newTeam);
	void UnitCaptured(const barsim::Unit& unit, int oldTeam, int newTeam);
	void UnitEnteredLos(const barsim::Unit& unit, int allyTeam);
	void UnitLeftLos(const barsim::Unit& unit, int allyTeam);
	void UnitEnteredRadar(const barsim::Unit& unit, int allyTeam);
	void UnitLeftRadar(const barsim::Unit& unit, int allyTeam);
	void SeismicPing(int allyTeam, const barsim::Unit& unit, const float* pos, float strength);
	void WeaponFired(const barsim::Unit& unit, int weaponDefId);
	// `aiCommandTopic`: extractAICommandTopic of the order (commands_impl.cpp)
	void CommandFinished(const barsim::Unit& unit, int aiCommandId, int aiCommandTopic);
	void PlayerCommandGiven(const std::vector<int>& selected, int aiCommandTopic, int playerId, int playerTeam);
	void ChatMessage(const std::string& msg, int fromPlayer);
	// CSkirmishAIWrapper::SendUnitEvents (PostLoad): what exists when the AI starts
	void SendUnitEvents(AiLink* link);

	// The same, from what the Sim's listener hears (ids; listener_tee.inc)
	void FromUnitEvent(const barsim::Sim::UnitEvent& ev);
	void FromUnitDamaged(int unitId, int attackerId, float damage, int weaponDefId, bool paralyzer);
	void FromUnitIdle(int unitId);
	void FromCommandFinished(int unitId, const barsim::Command& cmd);
	void FromUnitMoveFailed(int unitId);
	void FromWeaponFired(int unitId, int weaponDefId);
	void FromLos(int unitId, int allyTeam, int kind);   // 0 entered LOS, 1 left LOS, 2 entered radar, 3 left radar
	void FromSeismicPing(int unitId, int allyTeam, const barsim::Vec3& pos, float strength);
	void FromUnitTaken(int unitId, int oldTeam, int newTeam);
	void FromUnitGiven(int unitId, int oldTeam, int newTeam);

private:
	bool InLosOrRadar(const barsim::Unit& unit, int allyTeam) const;
	int AllyOf(const AiLink* link) const;
	// cheat events (Cheats_setEventsEnabled) are not kept yet: false
	bool CheatEvents(const AiLink* /*link*/) const { return false; }

	barsim::Sim& sim_;
	std::vector<AiLink*> links_;
};

}  // namespace aih
