// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
//
// The host's private state, shared by its source files.
#pragma once

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

extern "C++" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

#include "barsim/json.h"
#include "barsim/qtpfs_search.h"
#include "barsim/sim.h"
#include "barsim_lua/host.h"
#include "lua_pool.h"
#include "vfs.h"

namespace barsim::lua {

// A rules param (LuaRulesParams::Param): a number or a string.
struct RulesParam {
	bool isString = false;
	float number = 0.0f;
	std::string string;
};
using RulesParams = std::map<std::string, RulesParam>;

// A command description (SCommandDescription) a gadget added to a unit or
// edited: data for the UI, kept and handed back.
struct CmdDesc {
	int id = 0;
	int type = 0;
	std::string name, action, cursor, texture, tooltip;
	bool queueing = true, hidden = false, disabled = false, showUnique = false, onlyTexture = false;
	std::vector<std::string> params;
};

// What Lua can set on a unit that the core does not model.
struct UnitExtra {
	bool noSelect = false;
	bool neutral = false;
	// CSolidObject's solid-object collidable bit as Lua set it (SetUnitBlocking)
	bool hasCmdDescs = false;             // cmdDescs was built from the engine's list
	std::vector<CmdDesc> cmdDescs;
};

// The direction vectors Lua gave a feature (Spring.SetFeatureRotation,
// SetFeatureDirection): CSolidObject::frontdir / rightdir / updir. The Sim
// keeps the heading that follows from them.
struct FeatureDirs {
	Vec3 front, right, up;
};

struct TeamInfo {
	int team = 0;
	int leader = -1;
	bool isDead = false;
	bool isAI = false;
	int aiId = -1, aiHost = 0;
	std::string side;
	int allyTeam = 0;
	float incomeMultiplier = 1.0f;
	std::string luaAI;
	std::string aiName;
	bool hasStartPos = false;
	float startPos[3] = {0.0f, 0.0f, 0.0f};
};

// LIM-1: one Lua state's budgets (LuaBudgets) and what its current call has used.
// The count hook (BudgetHook, every kBudgetStep instructions) and the allocator
// (BudgetAlloc) keep it; BudgetScope opens and closes a call.
constexpr int kBudgetStep = 1000;
struct LuaBudget {
	enum Kind : uint8_t { NONE, INSTRUCTIONS, MEMORY, TIME };
	bool unsynced = false;
	uint64_t instructions = 0, loadInstructions = 0;
	size_t memory = 0, memoryHard = 0;
	double seconds = 0.0;
	size_t bytes = 0;                       // the heap as Lua counts it (its totalbytes)
	size_t peak = 0;
	int depth = 0;                          // open calls (BudgetScope)
	uint64_t steps = 0;                     // hook calls in the outermost one
	uint64_t limit = 0;                     // its instruction limit
	Kind tripped = NONE;
	bool refused = false;                   // the allocator just refused a block
	bool removing = false;                  // a gadget is being removed for a trip
	bool load = false;                      // the outermost call loads main.lua / draw.lua
	const char* callin = "";
	std::chrono::steady_clock::time_point start;
	std::string where;                      // where it ran out
	std::vector<std::string> sources;       // the chunks on the stack then, innermost first
	BudgetUse use;
	std::vector<BudgetTrip> trips;
};

struct LuaHost::Impl {
	LuaPool pool;                                        // the states' memory (first: goes last)
	LuaBudget budget, unsyncedBudget;                    // LIM-1: the synced and the unsynced state's
	Sim* sim = nullptr;
	// CLuaHandle's access (CallAsTeam, Script.GetFullRead ...): a synced handle
	// has full control and full read; CallAsTeam narrows them while it runs
	struct Access {
		bool fullCtrl = true, fullRead = true;
		int ctrlTeam = -2, readTeam = -2, readAllyTeam = -2, selectTeam = -2;   // CEventClient::AllAccessTeam
	} access;
	lua_State* L = nullptr;
	HostConfig config;
	Vfs vfs;
	Json constants;
	Json defsJson[3];                     // lua_unitdefs / featuredefs / weapondefs, parsed once
	std::vector<std::pair<std::string, std::string>> loadFailures;
	std::string errorGadget;              // the gadget file an error in VFS.Include belongs to
	Sim::ConstructionCallins extra;       // the host's caller's own
	Sim::ConstructionCallins installed;   // what the Sim has: the gadgets' behind `extra`
	bool ready = false;
	// the base names (no ".lua") of the gadget files BAR's handler has loaded:
	// LuaHost::RunsGadget (the stand-ins of barsim/command_gadgets.h ask)
	std::set<std::string> loadedGadgets;
	bool gameStarted = false;
	bool gameOver = false;
	// CPlayer of every human: the one local player, or HostConfig::players
	struct Player {
		int team = 0;
		std::string name = "UnnamedPlayer";
		bool startSpectator = false;
		bool spectator = false;   // the start script's, or set when his team dies (CTeam::Died -> CPlayer::StartSpectating)
		bool active = true;       // CPlayer::active (LuaHost::PlayerLeft)
		std::string countryCode;
		int rank = 0;
		std::map<std::string, std::string> customKeys;
	};
	std::vector<Player> players;
	int actingPlayer = 0;
	int optionKeys[7] = {-1, -1, -1, -1, -1, -1, -1};   // PushCommandOptions: registry references
	int optionTables = -1;
	void PlayerChanged(int playerId);
	std::map<int, std::array<float, 4>> startBoxes;   // Spring.SetAllyTeamStartBox: left, top, right, bottom as shares of the map

	// ---- synced state the host owns (all of it goes into HashState) ----
	RulesParams gameRules;
	std::map<int, RulesParams> teamRules;
	std::map<int, RulesParams> unitRules;
	std::map<int, RulesParams> featureRules;
	std::map<int, FeatureDirs> featureDirs;   // api_rotation.cpp
	// CUnitHandler::unitsByDefs[team][0]: each team's units in the order
	// Spring.GetTeamUnits lists them. A new unit goes to the end; a deleted one
	// is replaced by the last (spring::VectorErase), so the order is not
	// creation order once units have died.
	std::map<int, std::vector<int>> teamUnits;
	std::map<int, int> teamOfUnit;        // the list each unit is in
	// CUnitHandler::unitsByDefs[team][unitDefID], kept the same way (lane L:
	// Spring.GetTeamUnitsSorted); derived from the same events as teamUnits
	std::map<std::pair<int, int>, std::vector<int>> teamDefUnits;
	std::map<int, int> defOfUnit;
	void TeamUnitAdded(int unitId, int team);
	void TeamUnitRemoved(int unitId);
	const std::vector<int>& TeamUnits(int team);
	std::set<int> felledFeatures;         // trees the Sim felled and the gadgets were told of (LuaHost::FeatureDestroyed)
	std::map<int, UnitExtra> unitExtra;
	// counts every change to a unit's Lua command list (built, inserted, edited, removed):
	// a client keeps a list it read while this stays the same (not synced state)
	uint64_t cmdDescsRevision = 0;
	std::set<int> cloakDefs;                 // unit definitions that can cloak (as UnitDefs shows them)
	bool cloakDefsRead = false;
	std::map<int, TeamInfo> teams;        // from the scenario / the Sim's teams
	// SideParser: the game's sides (gamedata/sidedata.lua), in file order
	struct Side { std::string sideName, caseName, startUnit; };
	std::vector<Side> sides;
	int gaiaTeam = -1;
	uint64_t sendToUnsynced = 0;
	uint64_t sendToUnsyncedDigest = 1469598103934665603ull;
	// CSyncedLuaHandle's callin masks (Script.SetWatch*): Unit*Collision and
	// UnitMoveFailed by unit definition, UnitFeatureCollision by feature
	// definition, Projectile* / Explosion / AllowWeapon*Target* by weapon
	// definition. Recoil makes those call-ins for watched definitions only.
	// watchPieceProjectiles is the last bit of watchProjectileDefs
	// (Script.SetWatchProjectile(-1, ...)): the pieces of dead units.
	std::set<int> watchUnitDefs, watchFeatureDefs, watchProjectileDefs, watchExplosionDefs, watchAllowTargetDefs;
	bool watchPieceProjectiles = false;
	// ---- lane L (api_game.cpp, api_objects.cpp): synced state the host keeps
	// for Lua alone. `touched` once anything was set; only then is it hashed,
	// so a match that never calls these hashes as before. ----
	struct LaneLState {
		bool touched = false;
		std::map<int, RulesParams> playerRules;      // CPlayer::modParams
		std::map<int, std::string> unitTooltips;     // unitToolTipMap where Lua set it (else "humanName - tooltip")
		bool cheatEnabled = false;                   // gs->cheatEnabled
		int godMode = 0;                             // gs->godMode (GODMODE_ATC_BIT 1, GODMODE_ETC_BIT 2)
		bool noPause = false;                        // gameServer->SetGamePausable(false): the server's business
		std::map<int, bool> playerReady;             // CPlayer::SetReadyToStart
		std::set<int> featureAirLos;                 // CWorldObject::useAirLos of features (units: Unit::useAirLos)
		std::set<int> projectileAirLos, projectileAlwaysVisible;
		std::map<int, int> projectileCeg;            // CProjectile::SetCustomExpGenID
		// CFeature::noSelect where Lua set it (selection only: not hashed, not `touched`)
		std::map<int, bool> featureNoSelect;
		// LuaPathFinder's synced cost overlays (QTPFS takes no extra node costs:
		// IPathManager::SetNodeExtraCosts answers false, so they change nothing)
		struct CostOverlay { std::vector<float> costs; unsigned sizex = 0, sizez = 0; };
		std::vector<CostOverlay> costOverlays;
		// CMapInfo's terrain types as the map's mapinfo.lua gives them (read once):
		// what GetTerrainTypeData answers where Lua has not set them
		struct MapTerrainType { std::string name = "Default"; float hardness = 1.0f; bool receiveTracks = true; };
		bool mapTerrainTypesRead = false;
		std::map<int, MapTerrainType> mapTerrainTypes;
		std::set<int> terrainHardnessSet, terrainNameSet, terrainTracksSet;   // by Lua (SetTerrainTypeData)
	} laneL;
	// Spring.SendLuaRulesMsg: delivered (RecvLuaMsg) before the next GameFrame
	std::vector<std::pair<std::string, int>> luaRulesMsgs;
	int messagesHeardFor = -1;            // the frame they were last delivered for

	// ---- bookkeeping (not synced) ----
	struct Gap { bool stubbed = false; uint64_t calls = 0; std::map<std::string, uint64_t> callers; };
	std::map<std::string, Gap> gaps;
	std::vector<std::string> errors;
	// (counted under the literal's address, put together by name when asked for:
	// a call-in is made thousands of times a frame)
	struct CallinTally { const char* name; bool unsynced; uint64_t count; };
	std::vector<CallinTally> callinTally;
	std::map<std::string, uint64_t> callinCounts;
	void CountCallin(const char* name) {
		for (CallinTally& t : callinTally) if (t.name == name && t.unsynced == inUnsynced) { t.count++; return; }
		callinTally.push_back({name, inUnsynced, 1});
	}
	int callDepth = 0;
	// units being created by Spring.CreateUnit right now (LuaSyncedCtrl::inCreateUnit)
	int inCreateUnit = 0;
	int inGiveOrder = 0;
	size_t nextFeatureId = 0;             // index into config.featureIds

	// ---- Lua unit scripts (unit_script_lua.cpp) ----
	// CLuaUnitScript::activeUnit / activeScript: whose script call-in or
	// CallAsUnit is running (-1 / null: none)
	int activeUnit = -1;
	CUnitScript* activeScript = nullptr;
	std::set<void*> luaUnitScripts;       // every LuaUnitScript of this state (to cut them loose when it closes)
	std::map<std::string, int> cegIds;    // EmitSfx by name: the host's own numbering (not synced)
	std::vector<EffectEvent> effectEvents;   // Spring.SpawnCEG, until the client takes them (not synced)
	std::vector<ScriptFxEvent> scriptFxEvents;   // unit-script lights and distortions, until the client takes them (FX-26; not synced)

	// ---- the unsynced half (unsynced.cpp) ----
	// CUnsyncedLuaHandle's state: not part of the simulation, never hashed. While
	// UnsyncedScope lives it takes the place of L (its VFS and registry
	// references with it), so the call-ins and the read-only API serve both.
	lua_State* unsyncedL = nullptr;
	bool inUnsynced = false;
	bool parserState = false;             // LuaHost::RunDefsParser's state (a LuaParser)
	SyncedRNG parserRandom;               // its math.random (no Sim: gsRNG with the default seed)
	Vfs unsyncedVfs;
	int unsyncedOptionKeys[7] = {-1, -1, -1, -1, -1, -1, -1};
	int unsyncedOptionTables = -1;
	UnsyncedConfig unsynced;
	SyncedRNG unsyncedRng;                // lguRNG: the same generator, not the match's stream
	std::vector<std::string> unsyncedMsgs;   // what it sent with SendLuaRulesMsg since TakeUnsyncedMessages
	uint64_t unsyncedMsgCount = 0;
	std::vector<int> unsyncedTeamUnits;
	// scratch of its path searches (Spring.RequestPath), apart from the Sim's
	std::unique_ptr<qtpfs::SearchThreadData> unsyncedSearch;

	~Impl();

	static Impl* Get(lua_State* L);
	// LIM-1: the budget of the state `L` (a thread of) belongs to
	static LuaBudget& BudgetOf(lua_State* L);
	void EndBudgetCall(lua_State* L, LuaBudget& b);

	// environment (host.cpp)
	bool CreateState(std::string& error);
	bool LoadDefs(std::string& error);
	bool PushDefTables(std::string& error);   // Engine, Game, CMD, UnitDefs, ... into L
	bool LoadMain(std::string& error);
	void LoadMapStartPositions();
	void LoadSides();
	void RegisterSpringApi();             // api_spring.cpp
	void RegisterStubs();
	void InstallAccessGates();            // access.cpp (CallAsTeam's read and control tests)
	void ApplyEngineVersionNames();       // host.cpp: names added after 2026.06.08, per engine version
	void RegisterUnitScriptApi();         // unit_script_lua.cpp
	void RegisterRotationApi();           // api_rotation.cpp
	void RegisterLosApi();                // api_los.cpp
	void RegisterAirApi();                // api_air.cpp
	void RegisterTransportApi();          // api_transport.cpp
	void RegisterMatchApi();              // api_match.cpp
	void RegisterPieceApi();              // api_pieces.cpp
	void RegisterProjectileApi();         // api_projectile.cpp
	void RegisterWeaponLaneApi();         // api_weapon_lane.cpp (SIM-WEAP)
	void RegisterTeamStatsApi();          // api_team_stats.cpp
	// lane L (SIM-LUA)
	void RegisterGameApi();               // api_game.cpp: players, teams, cheats, host-kept object data
	void RegisterObjectsApi();            // api_objects.cpp: units, features, projectiles over the Sim
	void RegisterTerrainApi();            // api_terrain.cpp: heightmap, smooth mesh, terrain types
	void RegisterMoveCtrlApi();           // api_movectrl.cpp: Spring.MoveCtrl.*
	void NoteGap(const char* name, bool stubbed);
	void NoteError(const std::string& where, const char* message);

	// call-ins: PushCallin leaves the global function on the stack and answers
	// true when BAR's handler has one by that name; Call runs it.
	bool PushCallin(const char* name);
	bool Call(const char* name, int nargs, int nresults);
	void PushCommandParams(const Command& cmd);
	void PushCommandOptions(const Command& cmd);

	// helpers
	TeamInfo& Team(int team);
	bool TeamExists(int team) const;
	int AllyTeamOf(int team) const;
	void SyncTeams();
};

// budget.cpp: the allocator of a new state (it counts the heap), and the count hook on it
lua_Alloc BudgetAllocator(bool unsynced);
void InstallBudget(LuaHost::Impl& impl, lua_State* L, bool unsynced);

// LIM-1: a call the host makes into a state (a call-in, loading, RunString); the
// outermost one starts the count and, when it ends, deals with a budget it ran out of.
struct BudgetScope {
	BudgetScope(LuaHost::Impl& impl, lua_State* L, const char* callin, bool load = false);
	~BudgetScope();
	BudgetScope(const BudgetScope&) = delete;
	BudgetScope& operator=(const BudgetScope&) = delete;
	LuaHost::Impl& s;
	lua_State* L;
	LuaBudget& b;
};

struct UnsyncedScope {
	explicit UnsyncedScope(LuaHost::Impl& impl) : s(impl) { Swap(); s.inUnsynced = true; }
	~UnsyncedScope() { Swap(); s.inUnsynced = false; }
	UnsyncedScope(const UnsyncedScope&) = delete;
	UnsyncedScope& operator=(const UnsyncedScope&) = delete;
	void Swap() {
		std::swap(s.L, s.unsyncedL);
		std::swap(s.vfs, s.unsyncedVfs);
		std::swap(s.optionKeys, s.unsyncedOptionKeys);
		std::swap(s.optionTables, s.unsyncedOptionTables);
	}
	LuaHost::Impl& s;
};

// Makes a call-in on the unsynced handle once the synced one has had it, as
// CEventHandler's client list is ordered (CUnsyncedLuaHandle: GetOrder() + 1).
template <typename F>
struct UnsyncedAfter {
	UnsyncedAfter(LuaHost::Impl& impl, F fn) : s(impl), call(fn) {}
	~UnsyncedAfter() {
		if (s.unsyncedL == nullptr || s.inUnsynced || !s.ready) return;
		const UnsyncedScope scope(s);
		call();
	}
	UnsyncedAfter(const UnsyncedAfter&) = delete;
	UnsyncedAfter& operator=(const UnsyncedAfter&) = delete;
	LuaHost::Impl& s;
	F call;
};

// LuaRulesParams as api_spring.cpp keeps them: set (key at offset + 1, value
// at offset + 2), get one (key at `index`), get all
int RulesSetParam(lua_State* L, RulesParams& params, int offset, const char* caller);
int RulesGetParam(lua_State* L, const RulesParams* params, int index);
int RulesGetParams(lua_State* L, const RulesParams* params);

// lane L (api_terrain.cpp): a terrain type's name, hardness and tracks as Lua
// sees them (CMapInfo::terrainTypes: the map's mapinfo.lua, or what Lua set)
struct LuaTerrainTypeInfo { std::string name; float hardness = 1.0f; bool receiveTracks = true; };
LuaTerrainTypeInfo TerrainTypeInfo(lua_State* L, int tti);

// CLuaUnitScript::HandleFreed: the state closes; its unit scripts stay in the
// Sim but no longer call into Lua.
void DetachLuaUnitScripts(LuaHost::Impl& impl);

// JSON -> Lua. A key "#<n>" is the number n; with `special` the strings "inf",
// "-inf" and "nan" are the numbers the oracle could not write as JSON.
void PushJson(lua_State* L, const Json& v, bool special);

// The caller's chunk name, shortened to its file ("unit_reclaim_fix.lua").
std::string CallerChunk(lua_State* L);

// lua_tofloat (LuaInclude.h, REPORT_LUANAN): infinities and NaN are errors, in
// functions that Lua calls.
inline float LuaToFloat(lua_State* L, int idx) {
	const float n = float(lua_tonumber(L, idx));
	if (std::isinf(n)) luaL_argerror(L, idx, "number expected, got +-Inf (check your code for div0)");
	if (std::isnan(n)) luaL_argerror(L, idx, "number expected, got +-NaN (check your code for div0)");
	return n;
}

// Lua's float -> int the way lua_toint does on Recoil's targets.
inline int LuaToInt(lua_State* L, int idx) { return int(lua_tointeger(L, idx)); }
// Lua counts from 1. (A number out of range is -2^31, see ToInt: it wraps.)
inline int LuaMinusOne(int n) { return int32_t(uint32_t(n) - 1u); }

// ---- CLuaHandle's access and LuaUtils' visibility tests (Recoil 2026.06.08,
// rts/Lua/LuaUtils.cpp, LuaSyncedCtrl.cpp). With full read and full control
// (every synced call outside CallAsTeam) each answers yes at its first test.
constexpr int kAllAccessTeam = -2;   // CEventClient::AllAccessTeam
constexpr int kNoAccessTeam = -1;    // CEventClient::NoAccessTeam
inline const LuaHost::Impl::Access& HandleAccess(lua_State* L) { return LuaHost::Impl::Get(L)->access; }
// LuaUtils::IsAlliedAllyTeam
inline bool AccessAlliedAllyTeam(lua_State* L, int allyTeam) {
	const auto& a = HandleAccess(L);
	if (a.readAllyTeam < 0) return a.fullRead;
	return allyTeam == a.readAllyTeam;
}
// LuaUtils::IsAlliedTeam
inline bool AccessAlliedTeam(lua_State* L, int team) {
	const auto& a = HandleAccess(L);
	if (a.readAllyTeam < 0) return a.fullRead;
	return LuaHost::Impl::Get(L)->sim->AllyTeamOf(team) == a.readAllyTeam;
}
// LuaUtils::IsUnitVisible / IsUnitInLos / IsUnitTyped: allied, or the unit's
// losStatus for the read ally team. (Recoil reads losStatus[-1] for a handle
// reading as NO_ACCESS_TEAM; here that sees nothing.)
inline unsigned AccessLosStatus(lua_State* L, const Unit& u) {
	const int at = HandleAccess(L).readAllyTeam;
	return at < 0 ? 0u : LuaHost::Impl::Get(L)->sim->UnitLosStatus(u, at);
}
inline bool AccessUnitVisible(lua_State* L, const Unit& u) {
	return AccessAlliedAllyTeam(L, u.allyTeam) || (AccessLosStatus(L, u) & (LOS_INLOS | LOS_INRADAR)) != 0;
}
inline bool AccessUnitInLos(lua_State* L, const Unit& u) {
	return AccessAlliedAllyTeam(L, u.allyTeam) || (AccessLosStatus(L, u) & LOS_INLOS) != 0;
}
inline bool AccessUnitTyped(lua_State* L, const Unit& u) {
	if (AccessAlliedAllyTeam(L, u.allyTeam)) return true;
	const unsigned los = AccessLosStatus(L, u);
	constexpr unsigned prevMask = LOS_PREVLOS | LOS_CONTRADAR;
	return (los & LOS_INLOS) != 0 || (los & prevMask) == prevMask;
}
// LuaSyncedCtrl's CanControlTeam / CanControlUnit
inline bool AccessCanControlTeam(lua_State* L, int team) {
	const int ctrl = HandleAccess(L).ctrlTeam;
	if (ctrl < 0) return ctrl == kAllAccessTeam;
	return ctrl == team;
}
// CanControlFeatureAllyTeam / CanControlProjectileAllyTeam
inline bool AccessCanControlAllyTeam(lua_State* L, int allyTeam) {
	const int ctrl = HandleAccess(L).ctrlTeam;
	if (ctrl < 0) return ctrl == kAllAccessTeam;
	return LuaHost::Impl::Get(L)->sim->AllyTeamOf(ctrl) == allyTeam;
}

}  // namespace barsim::lua
