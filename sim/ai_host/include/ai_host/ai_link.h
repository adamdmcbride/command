// Command Engine, Skirmish AI host (GPL v2 or later).
//
// The match's side of one native Skirmish AI (README.md): it starts the AI
// host process, hands it Recoil's events where Recoil's EngineOutHandler
// does, answers each of the AI's callback calls from the live Sim as
// CAICallback / SSkirmishAICallbackImpl would, and turns the AI's orders into
// the network packets Recoil sends for them (NETMSG_AICOMMAND), which the
// match then applies like any player's input. Not part of the Sim: it reads
// the Sim's public interface and writes nothing into it.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "ai_host/wire.h"

namespace barsim { class Sim; }

namespace aih {

// What Recoil puts on the wire for what an AI does (CBaseNetProtocol). The
// runner reads the same shapes from recorded demos (sim/oracle/demo.py):
//   AiCommand  NETMSG_AICOMMAND(_TRACKED) ["aicommand", player, team, unit,
//              cmd, timeout, opts, params]; aiCommandId != -1: TRACKED
//   AiShare    NETMSG_AISHARE ["aishare", player, fromTeam, toTeam, metal,
//              energy, units] (CAICallback::SendResources / SendUnits)
//   StartPos   NETMSG_STARTPOS (CAICallback::SendStartPos)
// (CAICallback::SendTextMsg sends nothing: the game's text commands, then the log.)
struct AiNetPacket {
	enum class Kind : uint8_t { AiCommand, AiShare, StartPos };
	Kind kind = Kind::AiCommand;
	int player = 0;
	int aiInstance = 0;
	int team = 0;
	// AiCommand
	int unitId = -1;
	int cmdId = 0;
	int aiCommandId = -1;
	int timeOut = 0x7fffffff;
	uint8_t options = 0;
	std::vector<float> params;
	// AiShare
	int toTeam = -1;
	float metal = 0.0f, energy = 0.0f;
	std::vector<int> units;
	// StartPos
	bool ready = false;
	float pos[3] = {0.0f, 0.0f, 0.0f};
};

struct AiLinkConfig {
	std::string hostExecutable;          // barsim_ai_host
	std::string library;                 // the AI's libSkirmishAI
	std::string dataDir;                 // the AI's own data folder (AIInfo.lua, config/, script/)
	std::vector<std::string> vfsRoots;   // the game's files, for File_* and game-side config
	std::string gameConstants;           // lua_constants.json (Recoil's Game table, exported): Mod_*
	std::string luaDefsDir;              // lua_unitdefs.json, lua_weapondefs.json, lua_featuredefs.json (the definitions)
	std::string defExport;               // ai_def_export.json: Recoil's own answers (tests/def_export_ai.cpp); optional
	bool defExportFeatures = true;       // its feature answers too (false: the match's map is not the export's)
	std::string writeDir;                // the AI's writable data root (logs, caches); a throwaway one in tests
	std::string setupScript;             // the start script's text (Game_getSetupScript)
	std::map<int, std::string> teamSides; // each team's side (Game_getTeamSide)
	int skirmishAIId = 0;
	int team = 0;
	int hostPlayer = 0;                  // the player whose machine runs the AI (myPlayerNum)
	std::map<std::string, std::string> info;      // AIInfo.lua: shortName, version, ...
	std::map<std::string, std::string> options;   // the start script's [AI] options
	bool cheats = false;                 // gs->cheatEnabled
};

class AiLink {
public:
	AiLink(barsim::Sim& sim, AiLinkConfig config);
	~AiLink();
	AiLink(const AiLink&) = delete;
	AiLink& operator=(const AiLink&) = delete;

	// Starts the host and sends EVENT_INIT. False: it did not start; Error() says why.
	bool Start();
	bool Running() const { return pid_ > 0 && !dead_; }
	const std::string& Error() const { return error_; }

	// One event, encoded with generated/events.inc; returns the AI's result.
	// The call waits until the AI is done, answering its calls meanwhile.
	int Deliver(const Writer& event);

	// The orders the AI gave since the last call, in order; the match applies
	// them as network packets (before the next frame, as CGame::ClientReadNet).
	std::vector<AiNetPacket> TakePackets();

	// EVENT_RELEASE, then the library's release; the process ends.
	void Stop(int reason);

	int Team() const { return config_.team; }
	int AllyTeam() const;
	barsim::Sim& GetSim() { return sim_; }
	const AiLinkConfig& Config() const { return config_; }
	const StubCounter& Stubs() const { return stubs_; }
	// calls answered per entry (stubs included), for the coverage table
	const std::vector<uint64_t>& Calls() const { return calls_; }

	// The link whose AI is calling right now (callbacks_impl.cpp reads it).
	static AiLink* Current();

	// for callbacks_impl.cpp and commands_impl.cpp
	void QueuePacket(AiNetPacket packet) { packets_.push_back(std::move(packet)); }
	bool CheatsEnabled() const { return cheatsOn_; }
	// AI_CHEAT_FLAGS: Recoil lets any AI switch its cheat callback on (it then
	// reads everything); what the cheat commands may do is checked by them
	void SetCheatsEnabled(bool on) { cheatsOn_ = on; }

private:
	bool Greet();
	bool Serve(Kind& lastKind, std::vector<uint8_t>& body);
	bool Fail(const std::string& why);

	barsim::Sim& sim_;
	AiLinkConfig config_;
	int pid_ = -1;
	[[maybe_unused]] void* process_ = nullptr;   // Windows: the host process's handle
	bool Ended(int waitMs, std::string* how, bool kill);   // waits for the host to end; how it did
	int toHost_ = -1;
	int fromHost_ = -1;
	bool dead_ = false;
	bool cheatsOn_ = false;
	std::string error_;
	StubCounter stubs_;
	std::vector<uint64_t> calls_;
	std::vector<AiNetPacket> packets_;
};

}  // namespace aih
