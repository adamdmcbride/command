// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
//
// Runs BAR's own synced Lua (luarules/main.lua -> gadgets.lua -> the gadgets)
// against a barsim::Sim, as Recoil's CSyncedLuaHandle / CLuaRules does against
// the engine: the same Lua VM (sim/third_party/lua), the same global
// environment, call-ins made where Recoil makes them. The core does not know
// this library; the host is a Sim::Listener and sets the Sim's construction
// call-ins. See sim/README.md ("Lua").
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "barsim/json.h"
#include "barsim/sim.h"

namespace barsim::lua {

// One team of the match, as the start script sets it up.
struct TeamSetup {
	int team = 0;
	int allyTeam = 0;
	std::string side;                           // "armada", "cortex", ""
	int leader = 0;                             // player id, -1 = none (Gaia, AIs)
	// A skirmish AI controls the team (Spring.GetTeamInfo's fourth value). For
	// a Lua AI (a short name listed in the game's LuaAI.lua, e.g. "SimpleAI")
	// `luaAI` is that short name (Spring.GetTeamLuaAI): the game's own gadgets
	// then play the team. `aiName` is the name the start script gave the AI
	// (Spring.GetAIInfo); empty = the short name.
	bool isAI = false;
	std::string luaAI;
	std::string aiName;
	// [teamN] incomemultiplier / advantage / handicap
	float incomeMultiplier = 1.0f;
	// [teamN] startposx / startposz (start position type 3)
	bool hasStartPos = false;
	float startX = 0.0f, startZ = 0.0f;
	int aiId = -1, aiHost = 0;                 // first skirmish AI of this team
};

// A human of the match (CPlayer), for matches with several (HostConfig::players)
struct PlayerSetup {
	int id = 0;                                 // the player number: 0, 1, ...
	int team = 0;
	std::string name = "UnnamedPlayer";
	bool spectator = false;                     // in no team's player list
	std::string countryCode;
	int rank = 0;
	std::map<std::string, std::string> customKeys;   // what else [playerN] holds (Spring.GetPlayerInfo)
};

// LIM-1: what one call into a Lua state may use. A call is what the host starts:
// a call-in, a Lua unit script's call-in, loading main.lua, RunString; what that call
// leads to (call-ins made from inside it, coroutines, included files) counts with it.
// The synced counts are in the VM's instructions and Lua's heap bytes, never in
// time, so a budget runs out at the same instruction on every machine, at any
// number of threads; every peer of a match must use the same numbers. A call that
// runs out ends with a Lua error there (nothing of it can go on: a pcall inside it
// that catches the error is ended by the next instruction), the state is collected,
// the gadget whose code was running is removed (gadgetHandler:RemoveGadgetRaw,
// without its Shutdown) and the match goes on. See sim/README.md ("Lua budgets").
struct LuaBudgets {
	// VM instructions in one call (counted in steps of 1,000; 0: no limit). The most
	// one call of BAR's gadgets used in the 190 recordings, AI matches among them, is
	// 96,000, in the speed scenes 1.8 million (sim/README.md, "Lua budgets"); this is
	// 136 times that, and a runaway loop reaches it in about a third of a second on an
	// M-series core.
	uint64_t instructions = 250'000'000ull;
	// Loading main.lua (the gadget handler, every gadget's file and Initialize): at
	// most 48 million in the recordings
	uint64_t loadInstructions = 2'000'000'000ull;
	// The state's heap in bytes, what is still in use: past it the state is
	// collected in full, and when that is not enough the call ends (0: no limit).
	size_t memory = size_t(1536) << 20;
	// A block that would take the heap past this is refused (LUA_ERRMEM), whatever
	// is garbage: one request too big for the check above (string.rep, table.concat).
	size_t memoryHard = size_t(2048) << 20;
};

// What a call ran out of (LuaHost::BudgetTrips).
struct BudgetTrip {
	int frame = 0;
	bool unsynced = false;
	std::string kind;                          // "instructions", "memory" or "time"
	std::string callin;                        // the call the host made ("GameFrame", "main.lua", ...)
	uint64_t instructions = 0;                 // of the call when it ran out (in steps of 1,000)
	size_t heapBytes = 0;                      // the state's heap then
	std::string where;                         // "file:line" of the Lua code that was running
	std::string gadget;                        // the gadget removed for it (its name), empty: none
};

// The most one call has used so far, and the heap's highest point (LuaHost::BudgetUse).
struct BudgetUse {
	uint64_t instructions = 0;                 // in steps of 1,000
	std::string callin;
	int frame = 0;
	uint64_t loadInstructions = 0;             // loading main.lua
	size_t heapPeak = 0;                       // bytes, garbage included
	uint64_t calls = 0;
};

struct HostConfig {
	// Unpacked archives (sim/oracle/export_lua_vfs.py): <vfsDir>/game, /map, /base
	std::string vfsDir;
	// UnitDefs / FeatureDefs / WeaponDefs / constants as Recoil's Lua sees
	// them (sim/lua/oracle/run_lua_oracle.py defs): lua_unitdefs.json, ...
	std::string luaDefsDir;
	// The start script's [modoptions] and [mapoptions], as given (BAR's own
	// Lua fills in its defaults).
	std::map<std::string, std::string> modOptions;
	std::map<std::string, std::string> mapOptions;
	// Which gadget files of luarules/gadgets/ load: empty = all of them,
	// otherwise the base names without ".lua" ("unit_reclaim_fix").
	std::vector<std::string> gadgets;
	bool allGadgets = true;
	// Spring.Echo and Spring.Log lines go to stderr when set.
	bool echo = false;
	// Tests: Lua's memory lies elsewhere, by this number (0: as ever).
	uint32_t allocSeed = 0;
	// Every math.random call goes to stderr with the frame, the stream's
	// position and the calling file (to find who draws when a run leaves
	// Recoil's stream).
	bool traceRandom = false;
	// The team the single local player controls (Spring.GetPlayerInfo).
	int playerTeam = 0;
	// The local player only watches (the start script's spectator=1): he is in
	// no team's player list.
	bool spectator = false;
	// Which of Recoil's synced handles this is: "LuaRules" (the game's
	// luarules/main.lua) or "LuaGaia" (the map's LuaGaia/main.lua, read from
	// the map and base archives; BAR's maps place their features from it).
	std::string handle = "LuaRules";
	// A secondary host does not take the Sim's listener and construction
	// call-ins: what it does while it loads is all it does (a LuaGaia whose
	// gadgets unload themselves, like the feature placer). The Sim's listener
	// (the LuaRules host) still hears of everything it creates.
	bool secondary = false;
	// Ids for the features Spring.CreateFeature makes without naming one, in
	// order. Recoil hands feature ids out of a pool shuffled by its synced
	// random numbers, which the Sim does not reproduce (its own ids count up);
	// a host replaying a recording passes the recorded ids here.
	std::vector<int> featureIds;
	// The teams of the match (they are added to the Sim) and which of them is
	// Gaia (Recoil: the last team, in an ally team of its own). Empty: the
	// teams of the match the Lua-visible constants were recorded in.
	std::vector<TeamSetup> teams;
	int gaiaTeam = -1;
	// The humans of a match with several of them, in player order (ids 0, 1,
	// ...). Empty: the one local player of `playerTeam` / `spectator`.
	std::vector<PlayerSetup> players;
	// CGameSetup::startPosType: 0 fixed, 1 random (the server sends them), 2
	// chosen in the game (StartPosition), 3 from the start script
	int startPosType = 0;
	// [allyteamN] startrect*: left, top, right, bottom as shares of the map
	std::map<int, std::array<float, 4>> startBoxes;
	// LIM-1: see LuaBudgets
	LuaBudgets budgets;
	// Files added to the game archive ("M") by path, over what it holds (tests,
	// tools): a gadget that is not BAR's.
	std::map<std::string, std::string> addedFiles;
};

// The unsynced half of LuaRules (luarules/draw.lua), as CUnsyncedLuaHandle runs
// it, for code that thinks there and talks to its synced half in Lua messages.
// In Recoil every machine runs it and the messages travel as any player's do;
// it is not part of the simulation, and nothing it does can change it except
// the messages. Nothing is drawn.
struct UnsyncedConfig {
	// The files of luarules/gadgets that load, as HostConfig::gadgets; empty: all.
	std::vector<std::string> gadgets;
	// Recoil seeds unsynced math.random from an address: no two runs agree.
	uint64_t seed = 1;
	// true: the messages are heard (RecvLuaMsg, from `playerId`) before the next
	// frame. false: the host takes them (TakeUnsyncedMessages) and sends them to
	// every peer as a player's Lua messages; only one peer then runs this half.
	bool deliver = true;
	int playerId = 0;
	// LIM-1: nothing it does is synced, so its calls are timed: one that runs this
	// long (seconds of wall-clock time) ends with an error, as a synced one that runs
	// out of instructions. Its heap has the synced state's memory limits. 0: none.
	double seconds = 3.0;
};

// One missing-or-stubbed API entry: a Spring.* function BAR's Lua called that
// the host does not (fully) implement.
struct ApiGap {
	std::string name;                           // "Spring.SpawnCEG"
	bool stubbed = false;                       // true: known and answered with a neutral value; false: not implemented at all
	uint64_t calls = 0;
	std::map<std::string, uint64_t> callers;    // chunk name of the calling Lua function -> calls
};

// An effect a gadget asked for with Spring.SpawnCEG: a custom explosion
// generator by name at a place. Nothing in the simulation depends on it; a
// client plays it.
struct EffectEvent {
	int frame = 0;
	std::string name;                           // the generator's name as Lua gave it (no "custom:" prefix)
	Vec3 pos, dir;
	float radius = 0.0f;
	float damage = 0.0f;
};

// One entry of a unit's command list (Recoil's SCommandDescription) as BAR's gadgets
// left it (InsertUnitCmdDesc, EditUnitCmdDesc, RemoveUnitCmdDesc): what an order
// panel shows. For a state, params[0] is the current state's index and the rest
// are the states' names.
struct CommandDescription {
	int id = 0;
	int type = 0;
	std::string name, action, cursor, texture, tooltip;
	bool queueing = true, hidden = false, disabled = false, showUnique = false, onlyTexture = false;
	std::vector<std::string> params;
};

// A light or distortion a unit script asked for (BAR's gfx_unit_script_lights: COB calls
// UnitScriptLight / UnitScriptDistortion, its synced half sends "cob_UnitScriptLight" or
// "cob_UnitScriptDistortion" to its unsynced half): FX-26 draws it. Not synced state.
struct ScriptFxEvent {
	int unit = -1;
	int index = 0;                              // which of the unit kind's script lights (from 1)
	float param = 0.0f;
	bool distortion = false;
};

struct GadgetStatus {
	std::string name;                           // GetInfo().name
	std::string file;                           // base name of the file
	bool loaded = false;                        // in the handler's gadget list after Initialize
	int layer = 0;
};

class LuaHost : public Sim::Listener {
public:
	LuaHost();
	~LuaHost() override;
	LuaHost(const LuaHost&) = delete;
	LuaHost& operator=(const LuaHost&) = delete;

	// Creates the synced LuaRules state on `sim` (which must outlive the host),
	// builds its environment and runs luarules/main.lua: BAR's gadget handler
	// loads the gadgets and calls their Initialize. Sets the Sim's listener and
	// construction call-ins (`extra` keeps the caller's own, e.g. the recorded
	// buildeeOrderPos). False with a reason when the data is missing or the
	// handler itself fails; a failing gadget is not a failure (see Errors()).
	bool Init(Sim& sim, const HostConfig& config, std::string& error, const Sim::ConstructionCallins& extra = {});

	// Recoil's definitions parser (CGame::LoadDefs: a LuaParser state runs
	// "gamedata/defs.lua" from the game and base archives, Lua numbers floats as
	// ever): the game's own unit, feature, weapon, armor and move definitions
	// for the match's mod options, map options and teams (config.vfsDir,
	// modOptions, mapOptions, teams, gaiaTeam; config.luaDefsDir for Game and
	// Engine). `out` is the table it returns, keys lower-cased as the parser
	// does unless the Lua set DontMessWithMyCase; number keys are written as
	// integers. No Sim is needed. False with a reason when the Lua fails.
	static bool RunDefsParser(const HostConfig& config, Json& out, std::string& error);
	bool Ready() const;
	// Replaces the caller's own construction call-ins given to Init (they are
	// asked before the gadgets).
	void SetExtraCallins(const Sim::ConstructionCallins& extra);

	// Call-ins the host of a match makes itself, where Recoil does:
	// GamePreload before the first frame of a new match, GameStart just before
	// frame 0 is simulated.
	void GamePreload();
	void GameStart();
	void Shutdown();

	// Starts the unsynced half; call it after Init and before GamePreload. False
	// with a reason when luarules/draw.lua does not load (the synced half is
	// untouched). Its errors are in Errors(), marked "unsynced".
	bool StartUnsynced(const UnsyncedConfig& config, std::string& error);
	bool RunsUnsynced() const;
	// Spring.SendLuaRulesMsg from the unsynced half since the last call, in order.
	std::vector<std::string> TakeUnsyncedMessages();
	// RunString in the unsynced half (tests, tools).
	bool RunStringUnsynced(const std::string& code, std::string& result);

	// Sim::Listener
	void BetweenFrames() override;
	void GameFrame(int frame) override;
	void GameFramePost(int frame) override;
	bool ResourceExcess(const TeamExcesses& excesses) override;
	void OnUnitEvent(const Sim::UnitEvent& ev) override;
	void OnFactoryEvent(const Sim::FactoryEvent& ev) override;
	void RenderUnitDestroyed(int unitId) override;
	void FeatureCreated(int featureId) override;
	void FeatureDestroyed(int featureId) override;
	bool AllowCommand(int unitId, const Command& cmd, bool fromSynced, bool fromLua) override;
	bool CommandFallback(int unitId, const Command& cmd) override;
	bool CustomCommandIsState(int unitId, int cmdId) override;
	void UnitCommand(int unitId, const Command& cmd, bool fromSynced, bool fromLua) override;
	bool Runs(std::string_view fileBaseName) const override;
	bool DecidesCrushes() const override { return Runs("gfx_tree_feller"); }
	bool Cob2Lua(const std::string& name, int unitId, int argCount, int* args) override;
	void TeamDied(int team) override;
	void GameOver(const std::vector<int>& winningAllyTeams) override;
	void UnitCmdDone(int unitId, const Command& cmd) override;
	void UnitIdle(int unitId) override;
	void UnitExperience(int unitId, float oldExperience) override;
	bool AllowUnitTransfer(int unitId, int newTeam, bool capture) override;
	bool AllowUnitCaptureStep(int builderId, int unitId, float part) override;
	void UnitTaken(int unitId, int oldTeam, int newTeam) override;
	void UnitGiven(int unitId, int oldTeam, int newTeam) override;
	bool AllowResourceTransfer(int fromTeam, int toTeam, char type, float amount) override;
	bool TeamUnitOrder(int team, std::vector<int>& out) override;
	// line of sight (api_los.cpp)
	void UnitEnteredLos(int unitId, int allyTeam) override;
	void UnitLeftLos(int unitId, int allyTeam) override;
	void UnitEnteredRadar(int unitId, int allyTeam) override;
	void UnitLeftRadar(int unitId, int allyTeam) override;
	void UnitCloaked(int unitId) override;
	void UnitDecloaked(int unitId) override;
	bool AllowUnitTransport(int transporterId, int unitId) override;
	bool AllowUnitTransportLoad(int transporterId, int unitId, const Vec3& pos, bool allowed) override;
	bool AllowUnitTransportUnload(int transporterId, int unitId, const Vec3& pos, bool allowed) override;
	void UnitLoaded(int unitId, int transporterId) override;
	bool AllowBuilderHoldFire(int unitId, int cmdId) override;
	void UnitUnloaded(int unitId, int transporterId) override;
	void UnitStunned(int unitId, bool stunned) override;
	void UnitEnteredAir(int unitId) override;
	void UnitSelfDestructStarted(int unitId, float seconds) override;
	void UnitSelfDestructCancelled(int unitId, float seconds) override;
	void UnitLeftAir(int unitId) override;
	void UnitEnteredWater(int unitId) override;
	void UnitLeftWater(int unitId) override;
	void UnitEnteredUnderwater(int unitId) override;
	void UnitLeftUnderwater(int unitId) override;
	void UnitSeismicPing(int unitId, int allyTeam, const Vec3& pos, float strength) override;
	bool AllowUnitCloak(int unitId, int enemyId) override;
	bool AllowUnitDecloak(int unitId, int objectUnitId, int weaponNum) override;
	bool AllowUnitKamikaze(int unitId, int targetId, bool allowed) override;   // lane M (api_los.cpp)
	void ProjectileCreated(int projectileId) override;
	void ProjectileDestroyed(int projectileId) override;
	bool UnitPreDamaged(int unitId, int attackerId, float damage, int weaponDefId, int projectileId, bool paralyzer,
	                    float* newDamage, float* impulseMult) override;
	void UnitDamaged(int unitId, int attackerId, float damage, int weaponDefId, int projectileId, bool paralyzer) override;
	bool FeaturePreDamaged(int featureId, int attackerId, float damage, int weaponDefId, int projectileId,
	                       float* newDamage, float* impulseMult) override;
	void FeatureDamaged(int featureId, int attackerId, float damage, int weaponDefId, int projectileId) override;
	void Explosion(int weaponDefId, const ExplosionParams& params) override;
	bool AllowFeatureCreation(int featureDefIndex, int team, const Vec3& pos) override;
	bool WatchesWeaponTargets(int weaponDefId) const override;
	int AllowWeaponTargetCheck(int unitId, int weaponNum, int weaponDefId) override;
	bool AllowWeaponTarget(int unitId, int targetId, int weaponNum, int weaponDefId, float* priority) override;
	void StockpileChanged(int unitId, int weaponNum, int oldCount, int newCount) override;
	bool AllowWeaponInterceptTarget(int unitId, int weaponNum, int weaponDefId, int projectileId) override;
	bool MoveCtrlNotify(int unitId, int data) override;   // lane L: api_movectrl.cpp
	// lane L (api_game.cpp): the synced call-ins the Sim makes for Lua
	void UnitArrivedAtGoal(int unitId) override;
	void UnitMoveFailed(int unitId) override;
	void UnitUnitCollision(int colliderId, int collideeId) override;
	void UnitFeatureCollision(int colliderId, int featureId) override;
	void UnitConstructionDecayed(int unitId, float timeSinceLastBuild, float iterationPeriod, float part) override;
	void UnitReverseBuilt(int unitId) override;
	void UnitHarvestStorageFull(int unitId) override;
	bool ShieldPreDamaged(int projectileId, int projectileOwnerId, int shieldWeaponNum, int shieldUnitId, bool bounce, int beamWeaponNum, int beamUnitId,
	                      const Vec3& startPos, const Vec3& hitPos) override;

	// What a player does that Recoil sends over the net and asks the game's
	// Lua about (NetCommands.cpp). The one local player is player 0.
	// A message for LuaRules (Spring.SendLuaRulesMsg from the UI): gadgets
	// hear RecvLuaMsg(msg, playerID) before the next frame's GameFrame.
	void SendLuaRulesMsg(const std::string& msg, int playerId = 0);
	// The same, heard at once (replaying a demo: the packets in their order).
	void RecvLuaMsg(const std::string& msg, int playerId);
	// Whether anybody is at `playerId`'s interface: what BAR's unsynced half of
	// cmd_idle_players sends its synced half (the mouse moved, a key, a click; or
	// nothing for 80 s), as that message: the token the synced half made (its global
	// validationIdle) and "idleplayers 0" (here) or "1" (away), heard before the next
	// frame. Without that gadget (BAR leaves it out of a game with one player)
	// nothing. Command does not run the unsynced half, so its interface says it.
	void PlayerPresence(int playerId, bool away);
	// The unit's command list as Lua has it; false while no gadget has asked for it
	// (the engine's own list stands then). Reading it builds nothing: the list is
	// part of the synced state and a client's look must not change it.
	bool UnitCommandDescriptions(int unitId, std::vector<CommandDescription>& out) const;
	// Changes whenever any unit's Lua command list changes (not synced state): a client
	// may keep the lists it read while it stays the same.
	uint64_t CommandDescriptionsRevision() const;
	// CSyncedLuaHandle::GotChatMsg: "/luarules <msg>"
	void GotChatMsg(const std::string& msg, int playerId);
	// (lane L) NETMSG_PAUSE: eventHandler.GamePaused(playerID, paused); NETMSG_TEAM's
	// team changes (a player joins a team, a team is given away):
	// eventHandler.TeamChanged(teamID). Both come over the net in Recoil; the
	// host's caller makes them.
	void GamePaused(int playerId, bool paused);
	void TeamChanged(int teamId);
	// CLuaHandle::Load(archive): a saved game is loaded; the gadgets get its
	// archive as a table of its files ({[name] = contents}). The Sim has no saved
	// games; a caller that has one makes this call.
	void Load(const std::map<std::string, std::string>& files);
	// NETMSG_STARTPOS, before the match starts: clamped to the ally team's start
	// box, asked of the game (AllowStartPosition), then the team's. Player 255
	// is the server. Whether it was taken.
	bool StartPosition(int playerId, int team, int readyState, const Vec3& pos);
	// NETMSG_SHARE: AllowResourceTransfer(fromTeam, toTeam, "m" | "e", amount)
	// for each resource given, then the transfer. Returns what was moved.
	// TEAMMSG_RESIGN from the local player: he becomes a spectator
	// (PlayerChanged), and a team he led that nobody plays any more has no
	// leader; what becomes of it is the game's business.
	void PlayerResigned();
	// NETMSG_PLAYERLEFT of the local player: inactive from now on
	// (PlayerRemoved; reason 0 = lost connection, 1 = left, 2 = kicked)
	void PlayerLeft(int reason);
	// The same for one of several players (HostConfig::players).
	void PlayerResigned(int playerId);
	void TeamAIChanged(int team, int firstAI, int firstHost, const std::string& name,
	                   const std::string& luaAI, int player, bool created);
	void PlayerLeft(int playerId, int reason);
	// He is back (NETMSG_TEAM's JOIN_TEAM and NETMSG_PLAYERNAME of a player who
	// connects again): who had not become a spectator plays his team on
	// (PlayerChanged; its leader, if it has none), and he is active again. No
	// PlayerAdded: that is for players who were never in the match.
	void PlayerReturned(int playerId);
	// The player whose orders the Sim is given from now on: what AllowCommand
	// and UnitCommand name as the one who gave them (0 at the start).
	void SetActingPlayer(int playerId);
	SResourcePack ShareResources(int fromTeam, int toTeam, float metal, float energy);
	// NETMSG_SETSHARE: AllowResourceLevel(team, "m" | "e", level), then the
	// share level is set (0 to 1).
	void SetShareLevel(int team, float metalLevel, float energyLevel);
	void HashState(StateSink& sink) const override;

	// A full garbage collection cycle now (tests: collection must not change
	// what the gadgets do).
	void CollectGarbage();
	// What the state has allocated now, collected or not yet: the same on every machine.
	size_t HeapBytes() const;
	// Runs a chunk in the synced state's global environment (tests, tools).
	// Results are converted with tostring and joined with tabs.
	bool RunString(const std::string& code, std::string& result);

	// LIM-1: the calls that ran out of a budget, in order, and the most one call has
	// used (see LuaBudgets). Not synced state; the same on every machine for the
	// synced state.
	const std::vector<BudgetTrip>& BudgetTrips() const;
	BudgetUse GetBudgetUse() const;

	// What BAR's Lua asked for that the host lacks, most called first.
	std::vector<ApiGap> ApiGaps() const;
	// The same as a text report (one line per function, callers indented).
	std::string ApiGapReport() const;
	// Lua errors caught in call-ins and while loading, in order (capped).
	const std::vector<std::string>& Errors() const;
	// Gadgets left out because their file failed while the handler loaded
	// (file base name, error), in the order they failed.
	const std::vector<std::pair<std::string, std::string>>& LoadFailures() const;
	// Gadgets the handler knows after loading.
	std::vector<GadgetStatus> Gadgets();
	// Number of call-ins made so far, by name.
	const std::map<std::string, uint64_t>& CallinCounts() const;
	// SendToUnsynced calls so far (recorded, not delivered).
	uint64_t SendToUnsyncedCount() const;
	// The Spring.SpawnCEG effects since the last call, in order (at most the
	// last 8,192 when nobody takes them). Not synced state, not hashed.
	std::vector<EffectEvent> TakeEffectEvents();
	// The unit-script lights and distortions since the last call (FX-26; at most the last 4,096
	// when nobody takes them). Not synced state, not hashed.
	std::vector<ScriptFxEvent> TakeScriptFxEvents();

	struct Impl;

private:
	std::unique_ptr<Impl> impl_;
};

}  // namespace barsim::lua
