// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// barsim_run: runs a scenario file through the native simulation and writes
// one JSON line per frame (schema barsim.trace.v1). The Recoil oracle recorder
// in sim/oracle/ writes the same format, so the two can be compared frame by
// frame with sim/oracle/compare_traces.py.
//
//   barsim_run <scenario.json> [trace.jsonl]
//
// Scenario (schema barsim.scenario.v1):
//   {"schema": "barsim.scenario.v1",
//    "defs": "path/to/defs.json",
//    "map": {"flat": {"mapx": 128, "mapy": 128, "height": 0}}
//        or {"smf": "path/to/map.smf", "minHeight": -100, "maxHeight": 400}
//        or {"heights": "heights.f32", "mapx": 512, "mapy": 512}   (raw LE float32 corners)
//        any of them may add "waterDamage": n, "types": "types.u8" and
//        "terrainTypes": [{"tank": 1, "kbot": 1, "hover": 1, "ship": 1}, ...],
//    "units": [{"def": "armpw", "team": 0, "x": 100, "z": 100, "heading": 0}],
//    "orders": [{"frame": 30, "unit": 0, "cmd": "move", "x": 500, "z": 300, "shift": false},
//               {"frame": 90, "unit": 0, "cmd": "stop"}],
//    "frames": 900}
// Optional, for replaying a match recorded in Recoil: "startFrame" (the frame
// number of the first step), "allyTeams" ([[team, allyTeam], ...]), an "id"
// on each unit, and "otherUnits" (same shape as "units"; created first, not
// traced, not addressable by orders).
// Optional features: "featureDefs" (path to feature_defs.json) and "features"
// ([{"def": name, "x": .., "z": .., "heading": 0, "id": n, "blocking": true,
// "collidable": true}]). Frames on which a feature changes carry
// "fe": [[id, "gone"], [id, "state", blocking, collidable],
//        [id, "new", def, x, y, z, blocking, collidable]].
// Frames on which a unit's route changes carry "up": [[index in "units",
// [[x, y, z], ...]], ...]: the waypoints of the path the unit is following
// (Recoil's Spring.GetUnitEstimatedPath), empty when it has none. Routes are
// sampled where the oracle widget samples them: after the next frame's orders
// were applied and before that frame is simulated.
// Optional "pathRequests" ([{"moveDef": name, "sx", "sz", "gx", "gz",
// "radius"}]): instead of simulating, asks the pathfinder for each route and
// writes one line per request, {"i": n, "found": bool, "points": [[x,y,z]..]},
// the format sim/oracle/run_oracle.py paths records from the engine.
// Economy (all optional): the map may add "metal": "metal.f32" (float32 per
// metal square, (mapx/2)*(mapy/2) values), "extractorRadius" and "maxMetal"
// (the metal map's step, see Sim::SetMaxMetal); "tidal": n;
// "wind": {"min": a, "max": b, "start": [x, z]} (drawn from the synced random
// stream, from the match's start vector when given); "syncedRng", "combatDefs"
// and a unit's "paralyze": see where they are read below;
// "teams": [{"team": 0, "metal", "energy", "metalStorage", "energyStorage",
// "metalShare", "energyShare", and to continue a recorded match the previous
// interval's "metalPull", "metalIncome", "metalExpense", "metalSent",
// "metalReceived", "metalExcess", the running interval's "metalSentNow" and
// "metalReceivedNow", and the same for energy}], applied after the
// units exist, so a storage given here is the team's total including what
// its units add. Structures are ordinary "units". Orders: {"cmd": "onoff",
// "on": true|false} and {"cmd": "destroy"} (the unit is deleted at the start
// of the next frame, as a unit removed in Recoil is). With "teams" or
// "economy": true every frame also carries
//   "t": [[team, then for metal and for energy: current, storage, pull,
//          income, expense, share level, sent, received, excess], ...]
//        (what Spring.GetTeamResources returns: pull, income and expense are
//        the totals of the last finished 30-frame team interval),
//   "ue": [[index in "units", activated, metalMake, metalUse, energyMake,
//           energyUse, metalExtract, metalStorage, energyStorage], ...],
//   "w": wind strength.
// "windTrace": [w0, w1, ...] forces the wind strength of each frame (a wind
// recorded in Recoil) instead of the sim's own wind.
// Construction (all optional): "unitIdPool": {"seed": 1, "skip": 396} hands
// out the ids of units created during the run the way Recoil does (see
// Sim::SetUnitIdPool). Orders for builders:
//   {"cmd": "build", "def": "armsolar", "x": .., "z": .., "facing": 0, "shift": false}
//   {"cmd": "repair", "target": n}        n = index in "units"
//   {"cmd": "repair", "created": k}       k = the k-th unit created during the run
//   {"cmd": "reclaim", "target": n} / {"cmd": "reclaim", "created": k}
//   {"cmd": "reclaim", "feature": {"x": .., "z": ..}}   the feature nearest that spot
//   {"cmd": "guard", "target": n}
//   {"cmd": "reclaim" | "repair", "area": {"x": .., "z": .., "r": ..}}   the area form
//   {"cmd": "fight" | "patrol", "x": .., "z": ..}
//   {"cmd": "movestate" | "firestate", "state": n}
//   {"cmd": "insert", "pos": index, "order": {...}}      CMD_INSERT at a queue index
//   {"cmd": "remove", "queueIndex": k} or {"cmd": "remove", "id": n}   CMD_REMOVE by tag / by id
// Any order may carry the option bits "shift", "meta", "ctrl", "alt", "right".
// "holdStates": true gives every scenario unit FIRE_STATE 0 and MOVE_STATE 0
// first, as the oracle widget does. "queues": true adds to every frame
//   "cq": [[index in "units", move state, repeat, [queued order ids],
//           [parameters of the order in front]], ...] (factories left out)
// A team may carry "maxUnits" (CTeam::maxUnits, the team's unit limit).
// With "construction": true (or any such order) frames also carry
//   "uc": [[id, defId, team, x, y, z, facing], ...]   units created on this frame
//   "ud": [id, ...]                                    units removed on this frame
//   "nb": [[k, id, health, buildProgress * 2^20, beingBuilt, x, y, z], ...]
//         every unit created during the run that still exists (k = creation
//         order; the progress is scaled because the oracle's Lua prints nine
//         decimals at most)
//   "bs": [[index in "units", id of the unit it builds or -1, id of its
//           current order (0 = none), number of queued orders], ...] for builders
//   "fr": [[feature id, reclaimLeft * 2^20, metal, energy], ...] features being reclaimed
//   "hm": [[watch index, [heights...]], ...] corner heights of every
//         "heightWatch" rectangle ([{"x1","z1","x2","z2"}], in squares,
//         inclusive, row by row), written when they change.
// "barGadgets": ["unit_reclaim_fix", "unit_mex_upgrade_reclaimer"] stands in (barsim/command_gadgets.h)
// for BAR Lua gadgets that change what the engine does, so a run can be
// compared with a recording made with them loaded (they are not part of the
// simulation core):
//   unit_reclaim_fix            every reclaim step on a feature worth metal or
//                               energy takes (0.05 * reclaimSpeed / 30 + 4.5) /
//                               reclaimTime more off what is left of it
//   unit_mex_upgrade_reclaimer  a finished metal extractor opens its yard (its
//                               four corner squares become walkable)
//   unit_factory_unblocking     a unit a factory starts is off the blocking map
//                               until it is finished (Sim::SetFactoryUnblocking)
//   unit_prevent_lab_hax2       AllowUnitCreation: a builder or factory that is
//                               dead starts nothing, and the order is dropped
//   unit_refund_on_lab_reclaimed  a factory reclaimed by its own side while it
//                               builds: the metal spent on the unit on its pad
//                               (metal cost times build progress) goes to the team
// Factories (all optional). Orders for a factory:
//   {"cmd": "produce", "def": "armpw", "shift": false, "ctrl": false, "alt": false, "right": false}
//         one queue entry; shift x5, ctrl x20, right takes entries off, alt = at the front
//   {"cmd": "repeat", "on": true}, {"cmd": "wait"}, {"cmd": "move", ...} (the rally
//   point its finished units are sent to), {"cmd": "stop"} (clears the rally point)
// An order may name its recipient as "unitCreated": k (the k-th unit created
// during the run) instead of "unit". With "factories": true (or a produce
// order) the trace also carries
//   "u" and "up" rows for every created unit with a move class, under the
//         index 1000 + k (position, speed, heading, route, like scenario units)
//   "fs": [[index or 1000 + k, id of the unit it builds or -1, repeat, number of
//          rally orders, [queued order ids]], ...] for every factory
//   "po": [[1000 + k, queued orders, id of the current order (0 = none)], ...]
//   "fo": [[1000 + k, [[order id, options, params...], ...]], ...] the orders a
//         unit holds on the frame it leaves its factory
//   "md" (with "debugMove": true): [[1000 + k, wantedSpeed, currentSpeed (elmos
//         per second), progress state, current and next waypoint, goal x and z]]
// "buildeeOrders": {"k": [[x, y, z], ...]}: the positions of the MOVE orders a
// recording's k-th created unit was given by its factory, in order. Recoil
// draws the rally jitter and a random empty spot from its synced random
// numbers; with this the native run uses the recorded positions instead.
// "flattenGround": true levels the ground under every structure of "units"
// and "otherUnits" as it is created (CUnitLoader::FlattenGround): the oracle
// spawns its units with the engine's /give cheat, which does that.
// "matchStart": {"featureDrop": 5} replays the start of the match the
// recording was made in instead of beginning at "startFrame" with everything
// in place: the features are created `featureDrop` elmos above the ground
// before frame 0, as the map's feature placer creates them, and fall; each
// unit is created after the frame its "createdFrame" names (the oracle's
// /give, at "giveX"/"giveZ" when given: where it was given if it has moved
// before scenario frame 0); the frames up to "startFrame" are run with
// Sim::AdvanceIdleFrames (whole frames in the exact profile).
// What that reproduces is the pathfinder's backlog of the first 330 to 400
// frames (see sim/README.md). The trace header then carries "featureSettle":
// [[feature id, frames on which it moved, height at creation, height at
// rest], ...] and "pathQueue": the pathfinder's queued blocks after each of
// those frames. --match-start=DROP does the same for a scenario recorded
// before this existed (creation frames from "scriptAge", else startFrame - 61).
// The map may carry "gravity" (elmos per second squared, default 130).
// Paths are relative to the scenario file. An order with frame N is applied
// before frame N is simulated.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "barsim/command_gadgets.h"
#include "barsim/command_units.h"
#include "barsim/command_frame_gadgets.h"
#include "barsim/command_spawn_drop.h"
#include "barsim/fair_ai.h"
#include "barsim/qtpfs_nodes.h"
#include "barsim/qtpfs_search.h"
#include "barsim/cob.h"
#include "barsim/sim.h"
#include "barsim_run_air.h"
#include "barsim_run_los.h"
#include "barsim_run_view.h"
#include "barsim_run_net.h"
#include "barsim_run_fuzz.h"
#include "barsim_run_scale.h"
#ifdef BARSIM_CROSSPLAY_LAN
#include "barsim_run_watch.h"
#endif
#include "barsim_lua/host.h"
#include "barsim/data_file.h"
#ifdef BARSIM_AI_HOST
#include "ai_host/ai_runner.h"
#endif

using namespace barsim;

namespace {

bool ReadFile(const std::string& path, std::string& out) {
	return ReadDataFile(path, out);
}

std::string DirName(const std::string& path) {
#ifdef _WIN32
	const size_t slash = path.find_last_of("/\\");
#else
	const size_t slash = path.find_last_of('/');
#endif
	return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

std::string Resolve(const std::string& base, const std::string& path) {
	if (!path.empty() && path[0] == '/') return path;
#ifdef _WIN32
	if (path.size() > 2 && path[1] == ':') return path;   // C:/...
#endif
	return base + "/" + path;
}

double ThreadSeconds() {
#if defined(CLOCK_THREAD_CPUTIME_ID)
	timespec t{};
	if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0) return double(t.tv_sec) + 1e-9 * double(t.tv_nsec);
#endif
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

int Fail(const std::string& message) {
	std::fprintf(stderr, "barsim_run: %s\n", message.c_str());
	return 1;
}

// Unit scripts: BAR's model piece trees (model_pieces.json) and the COB file
// of every unit definition, from a data directory written by
// sim/oracle/export_scripts.py. Null with a reason when the directory has none.
std::shared_ptr<ScriptLibrary> LoadScriptLibrary(const std::string& dir, const DefTable& defs, std::string& error) {
	auto library = std::make_shared<ScriptLibrary>();
	std::string text;
	if (!ReadFile(dir + "/model_pieces.json", text)) { error = "cannot read " + dir + "/model_pieces.json"; return nullptr; }
	if (!library->LoadModelsJsonText(text, error)) return nullptr;
	for (const UnitDef& ud : defs.unitDefs) {
		const std::string key = ScriptLibrary::ScriptKey(ud.scriptName);
		if (key.size() < 4 || key.compare(key.size() - 4, 4, ".cob") != 0 || library->FindCobFile(key) != nullptr) continue;
		std::string bytes;
		if (!ReadFile(dir + "/" + key, bytes)) continue;    // not shipped: the unit gets a null script, as in Recoil
		if (!library->AddCobFile(key, bytes, error)) return nullptr;
	}
	// which .cob scripts BAR replaces with a Lua script (stand-ins in the core);
	// an index written before the export recorded it marks none
	if (ReadFile(dir + "/scripts_index.json", text) && !library->LoadScriptsIndexJsonText(text, error)) return nullptr;
	return library;
}

}  // namespace

#ifdef BARSIM_CACHE_MODEL
void CacheModelStep(bool begins);
#endif

#ifdef BARSIM_RUN_LIBRARY
// the runner inside the Godot binding (godot/barsim_recoil_watch.cpp): the same
// code, called on a thread of its own
int BarsimRunMain(int argc, char** argv) {
#else
int main(int argc, char** argv) {
#endif
	SYNC_ONLY(sync_writes::Reset();)
	uint32_t hashVersion = STATE_HASH_VERSION, luaAllocSeed = 0;
	std::FILE* hashLog = nullptr;
	// --scripts=DIR: load unit scripts from DIR even if the scenario does not ask for them
	std::string scriptsDir;
	// --match-start=DROP: see "matchStart" in the file comment
	bool matchStart = false;
	float featureDrop = 0.0f;
	// Lua: see "lua" below
	std::string luaArg, luaReportPath, luaEval;
#ifdef BARSIM_SYNC_WRITES
	std::ofstream syncAnswers;
#endif
	int threads = 1;
	std::vector<std::string> fairAIArgs;   // --fair-ai=TEAM[:LEVEL]
	ViewBench viewBench;
	uint32_t threadJitter = 0;
	bool groupPaths = false;
	bool luaEcho = false, luaGaia = false, perf = false, widgetSample = false;
	// --feature-ids=pool: the map's features take their ids from the Sim's
	// feature id pool, not from the recording's list
	bool featureIdsFromPool = false, featureIdsRecorded = false;
	std::string engineName;   // --engine=2026.09.03|2026.11.06|master or "engine" (Sim::SetEngineVersion)
	// --lua-rng-trace: every math.random call of the gadgets on stderr
	bool luaRngTrace = false;
	bool luaUnsynced = false;
	uint64_t luaUnsyncedSeed = 1;
	std::string luaMsgsPath;
	// --fuzz-orders=SEED[,PER_FRAME]: deliberately bad orders every frame (barsim_run_fuzz.h)
	FuzzOrders fuzz;
	ScaleBench scale;   // --scale=COUNT,MODE[,FRAMES[,WARMUP]]: thousands of units (barsim_run_scale.h)
#ifdef BARSIM_CROSSPLAY_LAN
	RecoilWatch watch;
#endif
	// LIM-1: --lua-budget=N (instructions per call, 0: none), --lua-memory=MB,
	// --lua-add=VFSPATH=FILE (a file added to the game archive, e.g. a gadget)
	lua::LuaBudgets luaBudgets;
	std::map<std::string, std::string> luaAdded;
	std::string netRefusalsPath;
#ifdef BARSIM_AI_HOST
	struct SkirmishAISpec { int team; std::string library, dataDir; };
	std::vector<SkirmishAISpec> skirmishAIs;
	std::map<std::string, std::string> skirmishAIOptions;
	std::string skirmishAIHost = DirName(argv[0]) + "/ai_host/barsim_ai_host"
#ifdef _WIN32
		".exe"
#endif
		;
	std::string skirmishAIRecord;
	std::string skirmishAIDefs;   // --skirmish-ai-defs=FILE: the oracle's AI definition export
	std::string skirmishAIScript; // --skirmish-ai-script=FILE: the match's start script (Game_getSetupScript)
#endif
	for (int i = 1; i < argc; ) {
		if (std::strncmp(argv[i], "--scripts=", 10) == 0) {
			scriptsDir = argv[i] + 10;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--lua=", 6) == 0) {
			// --lua=all | --lua=gadget_a,gadget_b | --lua=none: runs BAR's own
			// Lua gadgets (the scenario's "lua" key, or instead of it)
			luaArg = argv[i] + 6;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--lua-report=", 13) == 0) {
			luaReportPath = argv[i] + 13;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--lua-eval=", 11) == 0) {
			// runs a chunk in the LuaRules state once it has loaded and prints what it returns
			luaEval = argv[i] + 11;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--lua-alloc=", 12) == 0) {
			// Lua's memory lies elsewhere, by this number (the trace is the same with any)
			luaAllocSeed = uint32_t(std::atoi(argv[i] + 12));
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--lua-budget=", 13) == 0) {
			luaBudgets.instructions = std::strtoull(argv[i] + 13, nullptr, 10);
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--lua-memory=", 13) == 0) {
			// MB of heap in use (the hard limit is a third more)
			luaBudgets.memory = size_t(std::strtoull(argv[i] + 13, nullptr, 10)) << 20;
			luaBudgets.memoryHard = luaBudgets.memory + luaBudgets.memory / 3;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--lua-add=", 10) == 0) {
			const std::string spec = argv[i] + 10;
			const std::string::size_type eq = spec.find('=');
			std::string data;
			if (eq == std::string::npos || !ReadFile(spec.substr(eq + 1), data)) return Fail("--lua-add=VFSPATH=FILE: cannot read " + spec);
			luaAdded[spec.substr(0, eq)] = data;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--hash-log=", 11) == 0) {
			// every frame's hash of the other version too, and Lua's heap in bytes, a line each
			hashLog = std::fopen(argv[i] + 11, "wb");
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--hash=", 7) == 0) {
			hashVersion = uint32_t(std::atoi(argv[i] + 7));
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strcmp(argv[i], "--systems") == 0) {
			// the frame's systems in order, with what each declares (barsim/systems.h)
			std::fputs(Sim::SystemsText().c_str(), stdout);
			return 0;
		} else if (std::strcmp(argv[i], "--perf") == 0) {
			perf = true;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--view=", 7) == 0) {
			viewBench.Start(argv[i] + 7);
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--fair-ai=", 10) == 0) {
			// --fair-ai=TEAM[:LEVEL]: Command's fair opponent plays that team (AI-FAIR;
			// barsim/fair_ai.h), as the scenario's "fairAI" list does
			fairAIArgs.push_back(argv[i] + 10);
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--threads=", 10) == 0) {
			// how many threads a step uses, or "auto" (the trace is the same with any number)
			threads = (std::strcmp(argv[i] + 10, "auto") == 0) ? StepThreadsFor(FastCores()) : std::atoi(argv[i] + 10);
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strcmp(argv[i], "--group-paths") == 0) {
			groupPaths = true;
			for (int k = i; k + 1 < argc; ++k) argv[k] = argv[k + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--thread-jitter=", 16) == 0) {
			threadJitter = uint32_t(std::atoi(argv[i] + 16));
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strcmp(argv[i], "--lua-gaia") == 0) {
			luaGaia = true;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--lua-unsynced", 14) == 0 && (argv[i][14] == 0 || argv[i][14] == '=')) {
			// --lua-unsynced[=seed]: the unsynced half of LuaRules too; which of its
			// gadgets: the scenario's "lua": {"unsynced": [...]} (else all)
			luaUnsynced = true;
			if (argv[i][14] == '=') luaUnsyncedSeed = std::strtoull(argv[i] + 15, nullptr, 10);
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--lua-msgs=", 11) == 0) {
			// --lua-msgs=FILE: what the unsynced half sent, a JSON line [frame, message] each
			luaMsgsPath = argv[i] + 11;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strcmp(argv[i], "--lua-rng-trace") == 0) {
			luaRngTrace = true;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strcmp(argv[i], "--feature-ids=recorded") == 0) {
			featureIdsRecorded = true;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strcmp(argv[i], "--feature-ids=pool") == 0) {
			featureIdsFromPool = true;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strcmp(argv[i], "--sample=widget") == 0) {
			widgetSample = true;
			for (int j = i; j + 1 < argc; ++j) argv[j] = argv[j + 1];
			--argc;
#ifdef BARSIM_SYNC_WRITES
		} else if (std::strncmp(argv[i], "--sync-answers=", 15) == 0) {
			syncAnswers.open(argv[i] + 15);
			if (!syncAnswers) return Fail("cannot write the per-frame sync answers");
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--sync-writes=", 14) == 0) {
			// what Recoil's sync checksum hashes, write by write (sync_writes.h)
			// (the log is compared with Recoil's)
			if (!sync_writes::Open(argv[i] + 14)) return Fail("cannot write the sync log");
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
#endif
#ifdef BARSIM_CROSSPLAY_LAN
		} else if (std::strncmp(argv[i], "--play-recoil=", 14) == 0) {
			if (!watch.Parse(argv[i] + 14)) return Fail("--play-recoil=HOST:PORT,NAME[,PASSWORD]");
			watch.player = true;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--watch-recoil=", 15) == 0) {
			// a live match of a stock Recoil server on a private network (barsim_run_watch.h)
			if (!watch.Parse(argv[i] + 15)) return Fail("--watch-recoil=HOST:PORT[,NAME[,PASSWORD]]");
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--watch-demo=", 13) == 0) {
			watch.demoPath = argv[i] + 13;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--watch-log=", 12) == 0) {
			watch.logPath = argv[i] + 12;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--watch-frames=", 15) == 0) {
			watch.frames = std::atoi(argv[i] + 15);
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
#endif
		} else if (std::strcmp(argv[i], "--complex-submersibles") == 0 || std::strcmp(argv[i], "--recoil-exact") == 0) {
			// (accepted for older command lines: both are always on since 2026-12-03)
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--engine=", 9) == 0) {
			// UPSTREAM-SYNC: the Recoil release whose rules to follow (Sim::SetEngineVersion)
			engineName = argv[i] + 9;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
#ifdef BARSIM_AI_HOST
		} else if (std::strncmp(argv[i], "--skirmish-ai", 13) == 0) {
			// --skirmish-ai=TEAM,LIBRARY,DATADIR: a native skirmish AI plays
			// TEAM in its own process (sim/ai_host/README.md); its orders are
			// applied as the network packets Recoil sends for them. Also
			// --skirmish-ai-option=KEY=VALUE (every AI), --skirmish-ai-host=PATH
			// (default: barsim_ai_host beside this program),
			// --skirmish-ai-record=FILE (the packets, a line [frame, packet] each),
			// --skirmish-ai-defs=FILE (Recoil's definition answers, BarsimDefExport),
			// --skirmish-ai-script=FILE (the start script the AIs read: BARb takes
			// its ally teams and start boxes from it).
			// Off unless given: without it nothing of the AI host runs.
			const std::string a = argv[i];
			if (a.rfind("--skirmish-ai=", 0) == 0) {
				std::stringstream list(a.substr(14));
				std::string team, lib, dir;
				if (!std::getline(list, team, ',') || !std::getline(list, lib, ',') || !std::getline(list, dir)) return Fail("--skirmish-ai=TEAM,LIBRARY,DATADIR");
				skirmishAIs.push_back({std::atoi(team.c_str()), lib, dir});
			} else if (a.rfind("--skirmish-ai-option=", 0) == 0) {
				const std::string kv = a.substr(21);
				const size_t eq = kv.find('=');
				if (eq == std::string::npos) return Fail("--skirmish-ai-option=KEY=VALUE");
				skirmishAIOptions[kv.substr(0, eq)] = kv.substr(eq + 1);
			} else if (a.rfind("--skirmish-ai-host=", 0) == 0) {
				skirmishAIHost = a.substr(19);
			} else if (a.rfind("--skirmish-ai-record=", 0) == 0) {
				skirmishAIRecord = a.substr(21);
			} else if (a.rfind("--skirmish-ai-defs=", 0) == 0) {
				skirmishAIDefs = a.substr(19);
			} else if (a.rfind("--skirmish-ai-script=", 0) == 0) {
				if (!ReadFile(a.substr(21), skirmishAIScript)) return Fail("--skirmish-ai-script: cannot read " + a.substr(21));
			} else {
				return Fail("unknown option " + a);
			}
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
#endif
		} else if (std::strncmp(argv[i], "--net-refusals=", 15) == 0) {
			// every order of a replayed match (or of an AI) the Sim refused:
			// frame, player, unit, definition, command, options, being built,
			// dead, queue length, parameters (tab-separated)
			netRefusalsPath = argv[i] + 15;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strcmp(argv[i], "--lua-echo") == 0) {
			luaEcho = true;
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--fuzz-orders=", 14) == 0) {
			if (!fuzz.Parse(argv[i] + 14)) return Fail("--fuzz-orders=SEED[,PER_FRAME]");
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--scale=", 8) == 0) {
			if (!scale.Parse(argv[i] + 8)) return Fail("--scale=COUNT,idle|march|battle|fight[,FRAMES[,WARMUP]]");
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else if (std::strncmp(argv[i], "--match-start=", 14) == 0) {
			matchStart = true;
			featureDrop = float(std::atof(argv[i] + 14));
			for (int j = i; j < argc - 1; ++j) argv[j] = argv[j + 1];
			--argc;
		} else {
			++i;
		}
	}
	if (argc < 2) return Fail("usage: barsim_run <scenario.json> [trace.jsonl] [--scripts=DIR]");
#ifdef BARSIM_CROSSPLAY_LAN
	// "-": the scenario of the watched match, once the server has sent its start
	std::string watchedScenario;
	if (watch.on) {
		if (std::strcmp(argv[1], "-") != 0) return Fail("--watch-recoil: the scenario is \"-\" (made from what the server sends)");
		std::string watchError;
		if (!watch.Connect(watchedScenario, watchError)) { watch.Finish(watchError); return Fail("watch: " + watchError); }
	}
	if (watch.player) engineName = lan_spectator::PLAYER_VERSION;
	const std::string scenarioPath = watch.on ? watchedScenario : std::string(argv[1]);
#else
	const std::string scenarioPath = argv[1];
#endif
	const std::string base = DirName(scenarioPath);

	std::string text, error;
	if (!ReadFile(scenarioPath, text)) return Fail("cannot read " + scenarioPath);
	Json scenario;
	if (!Json::Parse(text, scenario, error)) return Fail("scenario: " + error);
	if (scenario.Str("schema", "") != "barsim.scenario.v1") return Fail("scenario: expected schema barsim.scenario.v1");
	// A recording made with "spectate" (run_oracle.py): the recording player
	// watches, its own team 0 is dead from the start and teams 1 (Armada) and 2
	// (Cortex) are the match. With Lua the match has to be set up as that start
	// script did, or BAR's start gadget spawns other commanders.
	if (!luaArg.empty() && luaArg != "none" && scenario.Bool("spectate", false) && scenario.Has("matchStart") && scenario.Has("syncedRng") && !scenario.Has("matchTeams") && !scenario.Has("lua")) {
		Json match;
		if (!Json::Parse(R"({"matchTeams": [{"team": 0, "side": "Cortex"}, {"team": 1, "side": "Armada"}, {"team": 2, "side": "Cortex"}],
			"spectator": true, "unitIdPool": {"seed": 1, "skip": 396}, "teams": [{"team": 0, "maxUnits": 0}],
			"lua": {"gadgets": "all", "gaia": true, "playerTeam": 0, "spectator": true,
				"modOptions": {"minimalsetup": "1", "startmetal": "10000", "startenergy": "10000"},
				"teamSetup": [{"team": 0, "allyTeam": 0, "side": "cortex", "leader": 0}, {"team": 1, "allyTeam": 1, "side": "armada", "leader": 0},
					{"team": 2, "allyTeam": 2, "side": "cortex", "leader": 0}]}})", match, error)) return Fail(error);
		for (auto& kv : match.object) if (!scenario.Has(kv.first)) scenario.object.push_back(kv);
	}

	DefTable defs;
	const std::string defsPath = Resolve(base, scenario.Str("defs", ""));
	if (!ReadFile(defsPath, text)) return Fail("cannot read defs " + defsPath);
	if (!defs.LoadJsonText(text, error)) return Fail(error);
	// "combatDefs": weapons, armor classes, hit volumes (combat_defs.json)
	if (scenario.Has("combatDefs")) {
		const std::string combatPath = Resolve(base, scenario.Str("combatDefs", ""));
		if (!ReadFile(combatPath, text)) return Fail("cannot read combat defs " + combatPath);
		if (!defs.LoadCombatDefsJsonText(text, error)) return Fail(error);
	}
	GiveCommandUnits(defs);

	// "restrict": {"armpw": 2}: how many units of a definition a team may
	// have (the start script's [RESTRICT] section; UnitDef::maxThisUnit)
	if (scenario["restrict"].IsObject()) {
		for (UnitDef& ud : defs.unitDefs) {
			if (scenario["restrict"].Has(ud.name)) ud.maxThisUnit = std::min(ud.maxThisUnit, scenario["restrict"].Int(ud.name, ud.maxThisUnit));
		}
	}

	// "scripts": a data directory with BAR's unit scripts (see LoadScriptLibrary)
	std::shared_ptr<ScriptLibrary> scriptLibrary;
	if (scriptsDir.empty() && scenario.Has("scripts")) scriptsDir = Resolve(base, scenario.Str("scripts", ""));
	if (!scriptsDir.empty()) {
		scriptLibrary = LoadScriptLibrary(scriptsDir, defs, error);
		if (scriptLibrary == nullptr) return Fail("scripts: " + error);
	}

	if (scenario.Has("featureDefs")) {
		const std::string featureDefsPath = Resolve(base, scenario.Str("featureDefs", ""));
		if (!ReadFile(featureDefsPath, text)) return Fail("cannot read feature defs " + featureDefsPath);
		if (!defs.LoadFeatureDefsJsonText(text, error)) return Fail(error);
	}

	Map map;
	const Json& mapSpec = scenario["map"];
	if (mapSpec.Has("flat")) {
		const Json& flat = mapSpec["flat"];
		std::vector<float> corners(size_t(flat.Int("mapx", 0) + 1) * size_t(flat.Int("mapy", 0) + 1), flat.Float("height", 0.0f));
		if (!Map::FromCorners(flat.Int("mapx", 0), flat.Int("mapy", 0), std::move(corners), map, error)) return Fail("map: " + error);
	} else if (mapSpec.Has("smf")) {
		std::string bytes;
		const std::string smfPath = Resolve(base, mapSpec.Str("smf", ""));
		if (!ReadFile(smfPath, bytes)) return Fail("cannot read map " + smfPath);
		const float minH = mapSpec.Float("minHeight", 0.0f), maxH = mapSpec.Float("maxHeight", 0.0f);
		if (!Map::FromSMF(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(),
		                  mapSpec.Has("minHeight") ? &minH : nullptr, mapSpec.Has("maxHeight") ? &maxH : nullptr, map, error)) {
			return Fail(error);
		}
	} else if (mapSpec.Has("heights")) {
		// raw little-endian float32 corner heights, (mapx+1)*(mapy+1), row-major
		const int mapx = mapSpec.Int("mapx", 0), mapy = mapSpec.Int("mapy", 0);
		std::string bytes;
		const std::string heightsPath = Resolve(base, mapSpec.Str("heights", ""));
		if (!ReadFile(heightsPath, bytes)) return Fail("cannot read heights " + heightsPath);
		if (mapx < 4 || mapy < 4 || bytes.size() != size_t(mapx + 1) * size_t(mapy + 1) * 4) return Fail("map: heights file size does not match mapx/mapy");
		std::vector<float> corners(bytes.size() / 4);
		for (size_t i = 0; i < corners.size(); ++i) {
			const uint8_t* p = reinterpret_cast<const uint8_t*>(bytes.data()) + i * 4;
			const uint32_t bits = uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
			float v;
			std::memcpy(&v, &bits, sizeof v);
			corners[i] = v;
		}
		if (!Map::FromCorners(mapx, mapy, std::move(corners), map, error)) return Fail("map: " + error);
	} else {
		return Fail("scenario: map needs \"flat\", \"smf\" or \"heights\"");
	}
	map.waterDamage = mapSpec.Float("waterDamage", 0.0f);
	map.gravity = mapSpec.Float("gravity", map.gravity);

	// optional terrain types: a byte per half-resolution square plus the
	// speed multipliers each type index stands for
	if (mapSpec.Has("types")) {
		std::string bytes;
		const std::string typesPath = Resolve(base, mapSpec.Str("types", ""));
		if (!ReadFile(typesPath, bytes)) return Fail("cannot read types " + typesPath);
		if (bytes.size() != map.typeMap.size()) return Fail("map: types file size does not match (mapx/2)*(mapy/2)");
		std::memcpy(map.typeMap.data(), bytes.data(), bytes.size());
	}
	const std::vector<Json>& terrainTypes = mapSpec["terrainTypes"].array;
	for (size_t i = 0; i < terrainTypes.size() && i < map.terrainTypes.size(); ++i) {
		TerrainType& tt = map.terrainTypes[i];
		tt.tankSpeed = terrainTypes[i].Float("tank", 1.0f);
		tt.kbotSpeed = terrainTypes[i].Float("kbot", 1.0f);
		tt.hoverSpeed = terrainTypes[i].Float("hover", 1.0f);
		tt.shipSpeed = terrainTypes[i].Float("ship", 1.0f);
	}

	// stand-ins for BAR gadgets inside a frame (barsim/command_frame_gadgets.h), declared
	// before the Sim that calls them
	BarFrameGadgets inFrameGadgets;
	Sim sim;
	{
		// UPSTREAM-SYNC: --engine= or the scenario's "engine"; 2026.06.08 when neither
		const std::string name = !engineName.empty() ? engineName : scenario.Str("engine", "2026.06.08");
		const int version = Sim::ParseEngineVersion(name);
		if (version == 0) return Fail("unknown engine version: " + name + " (2026.06.08, 2026.09.03, 2026.11.06, master)");
		sim.SetEngineVersion(version);
	}
	sim.SetThreads(threads);
	sim.SetThreadJitter(threadJitter);
	if (!sim.Init(std::move(map), std::move(defs), error)) return Fail(error);
	// "groupPaths": shared paths for groups (the same as --group-paths)
	if ((groupPaths || scenario.Bool("groupPaths", false)) && !sim.SetGroupPaths(true)) return Fail("scenario: group paths refused");
	// "hardness" (mapinfo maphardness) and each terrain type's "hardness":
	// how deep explosions dig. A scenario that carries none (recorded before
	// run_oracle.py wrote them) takes the map's own, from the map.json beside
	// its heights (run_oracle.py export; export_map_hardness.py for maps
	// exported before), else Recoil's defaults (100 and 1).
	{
		Json mapExport;
		const bool ownHardness = mapSpec.Has("hardness") ||
		                         std::any_of(terrainTypes.begin(), terrainTypes.end(), [](const Json& tt) { return tt.Has("hardness"); });
		if (!ownHardness && mapSpec.Has("heights")) {
			const std::string heightsPath = Resolve(base, mapSpec.Str("heights", ""));
			const size_t slash = heightsPath.find_last_of('/');
			std::string text, err;
			if (slash != std::string::npos && ReadFile(heightsPath.substr(0, slash + 1) + "map.json", text) && !Json::Parse(text, mapExport, err)) {
				mapExport = Json();
			}
		}
		const bool fromExport = mapExport.Has("hardness");
		const std::vector<Json>& hardTypes = fromExport ? mapExport["terrainTypes"].array : terrainTypes;
		std::vector<float> hardness;
		for (const Json& tt : hardTypes) hardness.push_back(tt.Float("hardness", 1.0f));
		sim.SetMapHardness(fromExport ? mapExport.Float("hardness", 100.0f) : mapSpec.Float("hardness", 100.0f), hardness);
	}
	if (scriptLibrary != nullptr) sim.SetScriptLibrary(scriptLibrary);

	// Optional, for replaying a recorded match: the frame number to start at,
	// ally teams as [team, allyTeam] pairs, explicit unit ids, and units that
	// exist besides the scenario's own ("otherUnits", created first).
	if (scenario["matchStart"].IsObject()) {
		matchStart = true;
		featureDrop = scenario["matchStart"].Float("featureDrop", 0.0f);
	}
	const int startFrame = scenario.Int("startFrame", 0);
	if (matchStart && !scenario.Has("startFrame")) return Fail("scenario: matchStart needs a startFrame");
	// The frames before scenario frame 0 are replayed as whole frames
	// (Sim::Step) instead of idle ones (Sim::AdvanceIdleFrames), so that a
	// spawned scenario's writes can equal the engine's from the match's first
	// frame on.
	// "matchStart": {"fresh": true} is a match started as the Godot client
	// starts one (native_sim_adapter_v1.gd, match_start): from frame 0, with
	// no frames before it, so the units are made as the scenario says (no
	// /give, no flattening, orders and team resources at once), and the
	// start units ("startUnit", "otherUnits") are dropped in as BAR's
	// game_initial_spawn does when Lua does not run it (SpawnDropStandIn,
	// its frame 90 in the main loop as in the client).
	const bool freshStart = matchStart && scenario["matchStart"].Bool("fresh", false);
	if (freshStart && scenario.Int("startFrame", -1) != 0) return Fail("scenario: a fresh matchStart starts at startFrame 0");
	const bool fullStart = matchStart && !freshStart;
	// (with matchStart the sim starts before frame 0 and is advanced to the start frame below)
	if (!matchStart && scenario.Has("startFrame") && !sim.SetStartFrame(startFrame)) return Fail("scenario: bad startFrame");
	for (const Json& pair : scenario["allyTeams"].array) {
		if (pair.array.size() != 2 || !sim.SetAllyTeam(int(pair.array[0].number), int(pair.array[1].number))) return Fail("scenario: bad allyTeams entry");
	}
	// "los": line of sight on, with the sensor values of "sensorDefs" (barsim_run_los.h)
	LosTrace losTrace;
	if (!LosSetup(scenario, scenario.Has("sensorDefs") ? Resolve(base, scenario.Str("sensorDefs", "")) : std::string(), sim, losTrace, error)) return Fail(error);
	// economy: the metal map and the map's resource constants, before any unit
	if (mapSpec.Has("metal")) {
		std::string bytes;
		const std::string metalPath = Resolve(base, mapSpec.Str("metal", ""));
		if (!ReadFile(metalPath, bytes)) return Fail("cannot read metal map " + metalPath);
		std::vector<float> amounts(bytes.size() / 4);
		for (size_t i = 0; i < amounts.size(); ++i) {
			const uint8_t* p = reinterpret_cast<const uint8_t*>(bytes.data()) + i * 4;
			const uint32_t bits = uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
			std::memcpy(&amounts[i], &bits, sizeof bits);
		}
		if (bytes.size() % 4 != 0 || !sim.SetMetalMap(std::move(amounts))) return Fail("map: metal file size does not match (mapx/2)*(mapy/2)");
	}
	if (mapSpec.Has("extractorRadius")) sim.SetExtractorRadius(mapSpec.Float("extractorRadius", 0.0f));
	// the map's maxMetal: the step SetMetalAmount rounds down to
	if (mapSpec.Has("maxMetal")) sim.SetMaxMetal(mapSpec.Float("maxMetal", 1.0f));
	if (scenario.Has("tidal")) sim.SetTidal(scenario.Float("tidal", 0.0f));
	// "unitIdPool" "seed": the loading seed of GAMEDATA, a u32 a dedicated server
	// draws at random, so above an int's range: read as the number it is (XP-3)
	const double poolSeedNumber = scenario["unitIdPool"]["seed"].IsNumber() ? scenario["unitIdPool"]["seed"].number : 1.0;
	if (scenario["wind"].IsObject()) {
		sim.SetWind(scenario["wind"].Float("min", 0.0f), scenario["wind"].Float("max", 0.0f));
		// "start": [x, z]: the wind vector the match began with (Recoil draws
		// its direction while the map loads, before the match seeds its stream)
		// "fromPool": the wind Recoil begins with, from the match's loading seed
		if (scenario["wind"].Bool("fromPool", false)) {
			const Vec3 at = WindStartFromSeed(uint64_t(std::max(0.0, poolSeedNumber)), uint32_t(scenario["unitIdPool"].Int("skip", 0)),
			                                  scenario["wind"].Float("min", 0.0f), scenario["wind"].Float("max", 0.0f));
			sim.SetWindVector(at.x, at.z);
		}
		const Json& windStart = scenario["wind"]["start"];
		if (windStart.IsArray() && windStart.array.size() == 2) sim.SetWindVector(float(windStart.array[0].number), float(windStart.array[1].number));
	}
	// "syncedRng": {"seed": s, "start": p, "frames": [[engine frame, position], ...]}:
	// the engine's synced random stream (sim/oracle/rng_dump.py). The stream is
	// seeded here, as Recoil seeds it when the match starts; while the frames
	// before the scenario are replayed ("matchStart") it is put where the
	// engine's was at the start of each listed frame, and at the scenario's
	// first frame at "start". From there on it runs free, and each trace line
	// carries its position ("rng") for compare_traces.py.
	const Json& syncedRng = scenario["syncedRng"];
	std::map<int, uint64_t> rngAt;
	int rngResyncs = 0;
	// (the match's seed: synced Lua may seed the stream itself while it loads,
	// math.randomseed, so the Sim's current seed is not the one to go back to)
	const uint64_t rngSeed = syncedRng.IsObject() ? uint64_t(syncedRng["seed"].number) : 0;
	if (syncedRng.IsObject()) {
		sim.SetSyncedRandomSeed(uint64_t(syncedRng["seed"].number));
		for (const Json& entry : syncedRng["frames"].array) {
			if (entry.IsArray() && entry.array.size() == 2) rngAt[int(entry.array[0].number)] = uint64_t(entry.array[1].number);
		}
	}
	const bool economy = scenario.Bool("economy", false) || scenario.Has("teams");
	if (scenario["unitIdPool"].IsObject()) {
		if (!(poolSeedNumber >= 0.0 && poolSeedNumber < 18446744073709551616.0)) return Fail("scenario: bad unitIdPool seed");
		if (!sim.SetUnitIdPool(uint64_t(poolSeedNumber), uint32_t(scenario["unitIdPool"].Int("skip", 0)))) return Fail("scenario: bad unitIdPool");
	}

	// "lua": {"gadgets": "all" | ["unit_reclaim_fix", ...], "modOptions": {...},
	// "mapOptions": {...}, "vfs": DIR, "defs": DIR, "report": FILE, "echo": bool}
	// runs BAR's own synced Lua (sim/lua): its gadget handler and the gadgets
	// named, loaded before anything is on the map as Recoil loads LuaRules.
	// "vfs" (default <data>/vfs) and "defs" (default <data>/lua) are what
	// sim/oracle/export_lua_vfs.py and sim/lua/oracle/run_lua_oracle.py write.
	// A gadget that runs in Lua replaces its "barGadgets" stand-in. --lua=...
	// on the command line does the same for a scenario without the key.
	std::unique_ptr<lua::LuaHost> luaHost;
	int luaGaiaTeam = -1;
	bool gaiaRows = false;
	std::vector<std::string> luaGadgets;
	bool luaAll = false;
	uint64_t luaStreamSeed = 0, luaStreamPos = 0;   // the stream before the Lua hosts loaded
	{
		const Json& luaSpec = scenario["lua"];
		bool luaOn = luaSpec.IsObject();
		if (luaOn) {
			if (luaSpec["gadgets"].IsString()) luaAll = (luaSpec["gadgets"].string == "all");
			for (const Json& g : luaSpec["gadgets"].array) luaGadgets.push_back(g.string);
		}
		if (!luaArg.empty()) {
			luaOn = (luaArg != "none");
			luaAll = (luaArg == "all");
			luaGadgets.clear();
			if (luaOn && !luaAll) {
				std::stringstream list(luaArg);
				std::string name;
				while (std::getline(list, name, ',')) if (!name.empty()) luaGadgets.push_back(name);
			}
		}
		if (luaOn) {
			lua::HostConfig config;
			config.allocSeed = luaAllocSeed;
			config.budgets = luaBudgets;
			config.addedFiles = luaAdded;
			const std::string dataDir = DirName(defsPath);
			config.vfsDir = luaSpec.Has("vfs") ? Resolve(base, luaSpec.Str("vfs", "")) : dataDir + "/vfs";
			config.luaDefsDir = luaSpec.Has("defs") ? Resolve(base, luaSpec.Str("defs", "")) : dataDir + "/lua";
			// (a spawned recording's start script options, run_oracle.py's
			// "startModOptions", where the scenario's own Lua names none)
			const Json& modOptions = luaSpec["modOptions"].IsObject() ? luaSpec["modOptions"] : scenario["startModOptions"];
			for (const auto& kv : modOptions.object) {
				config.modOptions[kv.first] = kv.second.IsString() ? kv.second.string : (kv.second.type == Json::Type::Bool ? (kv.second.boolean ? "1" : "0") : std::to_string(kv.second.number));
				if (kv.second.IsNumber() && kv.second.number == double(int64_t(kv.second.number))) config.modOptions[kv.first] = std::to_string(int64_t(kv.second.number));
			}
			for (const auto& kv : luaSpec["mapOptions"].object) config.mapOptions[kv.first] = kv.second.string;
			config.allGadgets = luaAll;
			config.gadgets = luaGadgets;
			config.echo = luaEcho || luaSpec.Bool("echo", false);
			config.traceRandom = luaRngTrace;
			if (luaReportPath.empty() && luaSpec.Has("report")) luaReportPath = Resolve(base, luaSpec.Str("report", ""));
			// the teams of the match: every team the scenario names, each in
			// its ally team, and Gaia after them (as Recoil numbers it)
			std::map<int, int> teamAlly;
			for (const Json& pair : scenario["allyTeams"].array) teamAlly[int(pair.array[0].number)] = int(pair.array[1].number);
			for (const char* key : {"otherUnits", "units"}) {
				for (const Json& spec : scenario[key].array) teamAlly.emplace(spec.Int("team", 0), spec.Int("team", 0));
			}
			for (const Json& spec : scenario["teams"].array) teamAlly.emplace(spec.Int("team", 0), spec.Int("team", 0));
			for (const Json& spec : luaSpec["teamSetup"].array) teamAlly[spec.Int("team", 0)] = spec.Int("allyTeam", spec.Int("team", 0));
			if (teamAlly.empty()) teamAlly[0] = 0;
			int maxTeam = 0, maxAlly = 0;
			for (const auto& kv : teamAlly) { maxTeam = std::max(maxTeam, kv.first); maxAlly = std::max(maxAlly, kv.second); }
			// (a spectator's recording has Gaia's own team row)
			int lastTeam = maxTeam;
			if (luaSpec["teamSetup"].IsArray()) {
				lastTeam = 0;
				for (const Json& spec : luaSpec["teamSetup"].array) lastTeam = std::max(lastTeam, spec.Int("team", 0));
			}
			const int gaia = luaSpec.Int("gaiaTeam", lastTeam + 1);
			for (int team = 0; team <= lastTeam; ++team) {
				lua::TeamSetup t;
				t.team = team;
				t.allyTeam = teamAlly.count(team) ? teamAlly[team] : team;
				t.leader = (team == luaSpec.Int("playerTeam", 0)) ? 0 : -1;
				t.side = luaSpec["sides"].IsObject() ? luaSpec["sides"].Str(std::to_string(team), "") : "";
				// (the start script's, where the match's teams are listed and
				// none of them is an AI)
				if (t.side.empty() && !luaSpec["teamSetup"].IsArray()) {
					for (const Json& m : scenario["matchTeams"].array) if (m.Int("team", -1) == team) { t.side = m.Str("side", ""); t.leader = 0; }
				}
				// (the plain start script's sides, as run_oracle.py writes them:
				// without one BAR rolls the team's commander)
				if (t.side.empty() && !luaSpec["teamSetup"].IsArray() && scenario["teamSides"].IsObject()) t.side = scenario["teamSides"].Str(std::to_string(team), "");
				config.teams.push_back(t);
			}
			// "teamSetup": the teams as the start script set them up (side, leader,
			// Lua AI), instead of what is derived above
			if (luaSpec["teamSetup"].IsArray()) {
				config.teams.clear();
				for (const Json& spec : luaSpec["teamSetup"].array) {
					lua::TeamSetup t;
					t.team = spec.Int("team", 0);
					t.allyTeam = spec.Int("allyTeam", t.team);
					t.side = spec.Str("side", "");
					t.leader = spec.Int("leader", -1);
					t.isAI = spec.Bool("isAI", false);
					t.luaAI = spec.Str("luaAI", "");
					t.aiName = spec.Str("aiName", "");
					t.aiId = spec.Int("aiId", -1);
					t.aiHost = spec.Int("aiHost", 0);
					t.incomeMultiplier = spec.Float("incomeMultiplier", 1.0f);
					if (spec["startPos"].array.size() == 2) {
						t.hasStartPos = true;
						t.startX = float(spec["startPos"].array[0].number);
						t.startZ = float(spec["startPos"].array[1].number);
					}
					config.teams.push_back(t);
				}
				config.spectator = luaSpec.Bool("spectator", false);
			}
			luaGaiaTeam = gaia;
			for (const Json& spec : scenario["teams"].array) gaiaRows = gaiaRows || spec.Int("team", -1) == gaia;
			if (gaia >= 0) {
				lua::TeamSetup t;
				t.team = gaia;
				t.allyTeam = maxAlly + 1;
				t.leader = -1;
				config.teams.push_back(t);
				config.gaiaTeam = gaia;
			}
			config.playerTeam = luaSpec.Int("playerTeam", 0);
			// a match of several players, as demo.py writes it
			for (const Json& p : luaSpec["players"].array) {
				lua::PlayerSetup player;
				player.id = p.Int("id", 0);
				player.team = p.Int("team", 0);
				player.name = p.Str("name", "");
				player.spectator = p.Bool("spectator", false);
				player.countryCode = p.Str("countryCode", "");
				player.rank = p.Int("rank", 0);
				for (const auto& kv : p["customKeys"].object) player.customKeys[kv.first] = kv.second.string;
				config.players.push_back(player);
			}
			config.startPosType = luaSpec.Int("startPosType", 0);
			for (const Json& box : luaSpec["startBoxes"].array) {
				if (box.array.size() != 2 || box.array[1].array.size() != 4) continue;
				std::array<float, 4>& b = config.startBoxes[int(box.array[0].number)];
				for (size_t i = 0; i < 4; ++i) b[i] = float(box.array[1].array[i].number);
			}
			luaStreamSeed = sim.SyncedRandomSeed();
			luaStreamPos = sim.SyncedRandomPosition();
			luaHost = std::make_unique<lua::LuaHost>();
			if (!luaHost->Init(sim, config, error)) return Fail("lua: " + error);
			// "unsynced": true | [gadget files] and "unsyncedSeed"
			if (luaUnsynced || luaSpec.Bool("unsynced", false) || luaSpec["unsynced"].IsArray()) {
				lua::UnsyncedConfig unsynced;
				unsynced.seed = luaUnsynced ? luaUnsyncedSeed : uint64_t(luaSpec.Float("unsyncedSeed", 1));
				if (luaSpec["unsynced"].IsArray()) {
					for (const Json& g : luaSpec["unsynced"].array) unsynced.gadgets.push_back(g.string);
				}
				if (!luaHost->StartUnsynced(unsynced, error)) return Fail("lua (unsynced): " + error);
			}
			if (!luaEval.empty()) {
				std::string result;
				const bool ok = luaHost->RunString(luaEval, result);
				std::fprintf(stderr, "BARSIM_LUA_EVAL %s %s\n", ok ? "ok" : "error", result.c_str());
			}
		}
	}
	// "lua": {"gaia": true} (--lua-gaia): the map's own LuaGaia runs too, after
	// LuaRules as in Recoil. On BAR's maps that is the feature placer: it
	// creates the map's features, which the scenario's "features" list is then
	// only compared with (ids, definitions, positions, headings).
	bool luaGaiaPlacedFeatures = false;
	// (the default once the scenario sets up Recoil's id pools: "unitIdPool")
	if (scenario.Str("featureIds", "") == "pool") featureIdsFromPool = true;
	if (scenario["unitIdPool"].IsObject() && scenario.Str("featureIds", "") != "recorded" && !featureIdsRecorded) featureIdsFromPool = true;
	int featureIdMismatches = 0;
	if (luaHost != nullptr && (luaGaia || scenario["lua"].Bool("gaia", false))) {
		lua::HostConfig config;
		config.allocSeed = luaAllocSeed;
		config.budgets = luaBudgets;
		const std::string dataDir = DirName(defsPath);
		const Json& luaSpec = scenario["lua"];
		config.vfsDir = luaSpec.Has("vfs") ? Resolve(base, luaSpec.Str("vfs", "")) : dataDir + "/vfs";
		config.luaDefsDir = luaSpec.Has("defs") ? Resolve(base, luaSpec.Str("defs", "")) : dataDir + "/lua";
		config.handle = "LuaGaia";
		config.secondary = true;
		// (the recorded feature ids, in the order the map creates its features)
		// ("featureIds": "pool" or --feature-ids=pool: not given; the Sim's own
		// feature id pool, Recoil's shuffled one after SetUnitIdPool, hands them out)
		// (with the unit id pool set up the feature pool is Recoil's as well, and
		// the map's own Lua creates every feature in the map's order: the pool
		// gives each the engine's id. A recorded list is only complete when no
		// feature was gone before the scenario began, so it is not replayed
		// here: "featureIds": "recorded" is for the runner's own feature loop.)
		if (!featureIdsFromPool && !scenario["unitIdPool"].IsObject()) {
			for (const Json& spec : scenario["features"].array) config.featureIds.push_back(spec.Int("id", -1));
		}
		config.echo = luaEcho;
		config.traceRandom = luaRngTrace;
		lua::LuaHost gaia;
		// (a map without Lua of its own has no LuaGaia: its features are the SMF's)
		const bool gaiaLoaded = gaia.Init(sim, config, error);
		if (!gaiaLoaded && error.find("not found in the unpacked archives") == std::string::npos) return Fail("lua (LuaGaia): " + error);
		for (const std::string& e : gaia.Errors()) std::fprintf(stderr, "barsim_run: LuaGaia: %s\n", e.c_str());
		luaGaiaPlacedFeatures = sim.FeatureCount() > 0;
		// what it placed against the recorded list
		size_t equal = 0, listed = 0;
		for (const Json& spec : scenario["features"].array) {
			++listed;
			const Feature* f = sim.GetFeature(spec.Int("id", -1));
			if (f == nullptr || f->def->name != spec.Str("def", "")) continue;
			if (f->pos.x != spec.Float("x", 0.0f) || f->pos.z != spec.Float("z", 0.0f) || f->heading != int16_t(spec.Int("heading", 0))) continue;
			++equal;
		}
		// a replay that starts in the middle of a match: what LuaGaia drops has
		// long come down (a feature that still moves is pushed by what meets it)
		if (!scenario.Has("matchStart") && scenario.Int("startFrame", 0) > 10) {
			for (const int id : sim.FeatureIds()) {
				const Feature* f = sim.GetFeature(id);
				const float ground = sim.GetMap().HeightReal(f->pos.x, f->pos.z);
				if (f->pos.y > ground && !f->def->floating) sim.SetFeaturePosition(id, Vec3(f->pos.x, ground, f->pos.z));
			}
		}
		std::fprintf(stderr, "BARSIM_LUA_GAIA features placed=%d recorded=%d equal(id, def, x, z, heading)=%d\n", int(sim.FeatureCount()), int(listed), int(equal));
	}
	// NETMSG_RANDSEED: Recoil's server seeds the stream again when the match
	// starts, after everything is loaded. What the game's Lua drew or seeded
	// (math.randomseed) while it loaded leaves no trace: the stream is put
	// back where it was before the hosts were created.
	if (luaHost != nullptr) sim.SetSyncedRandomSeed(luaStreamSeed, luaStreamPos);
	auto luaRuns = [&](const std::string& gadget) {
		return luaHost != nullptr && (luaAll || std::find(luaGadgets.begin(), luaGadgets.end(), gadget) != luaGadgets.end());
	};
	// Recoil: GamePreload once everything is loaded, GameStart just before
	// frame 0 is simulated
	// Real start: BAR's own start-of-match gadget (game_initial_spawn) is
	// running and a replayed match start lets it spawn each team's commander,
	// which is what "otherUnits" are in a recording. The runner then leaves
	// them to it and checks afterwards that they are there as recorded.
	const bool realStart = matchStart && luaRuns("game_initial_spawn");
	bool luaGameStarted = false;
	// "net": a demo's packets (barsim_run_net.h)
	NetReplay netReplay;
	const bool hasNet = netReplay.Setup(scenario);
	std::unique_ptr<FILE, int (*)(FILE*)> netRefusals(netRefusalsPath.empty() ? nullptr : std::fopen(netRefusalsPath.c_str(), "wb"), &std::fclose);
	netReplay.refusalLog = netRefusals.get();
	auto luaGameStart = [&]() {
		if (luaHost == nullptr || sim.Frame() != -1 || luaGameStarted) return;
		luaGameStarted = true;
		// (GamePreload is still loading: the seeding comes after it and before GameStart)
		const uint64_t seed = sim.SyncedRandomSeed(), pos = sim.SyncedRandomPosition();
		// a team nobody plays (a spectator's) is dead by then: no unit limit
		for (const Json& spec : scenario["teams"].array) {
			if (scenario["matchTeams"].IsArray() && spec.Has("maxUnits") && spec.Int("maxUnits", 1) == 0) sim.KillTeam(spec.Int("team", -1), luaGaiaTeam);
		}
		luaHost->GamePreload();
		netReplay.Before(sim, luaHost.get(), luaGaiaTeam);
		sim.SetSyncedRandomSeed(seed, pos);
		luaHost->GameStart();
	};

	// features first: the map's own exist before any unit does
	if (matchStart && !luaGaiaPlacedFeatures && !luaRuns("map_geofix")) {
		inFrameGadgets.Enable("map_geofix");
		sim.SetGameHooks(&inFrameGadgets);
	}
	for (const Json& spec : scenario["features"].array) {
		// (placed by the map's own Lua)
		if (luaGaiaPlacedFeatures) break;
		const std::string defName = spec.Str("def", "");
		const int defIndex = sim.Defs().FindFeatureDef(defName);
		if (defIndex < 0) return Fail("feature: unknown def " + defName);
		// (BAR's map_geofix gadget puts every geothermal feature on the ground
		// on the first frame, before the features are updated: those never fall.
		// They are made 5 elmos up too and the gadget, or its stand-in, puts them
		// down: Recoil's sync checksum sees both moves)
		const bool drops = matchStart;
		const int id = sim.CreateFeatureAbove(defIndex, spec.Float("x", 0.0f), spec.Float("z", 0.0f), drops ? featureDrop : 0.0f,
		                                      int16_t(spec.Int("heading", 0)), &error, featureIdsFromPool ? -1 : spec.Int("id", -1), spec.Int("team", -1));
		if (id < 0) return Fail("feature " + defName + ": " + error);
		if (featureIdsFromPool && id != spec.Int("id", -1)) ++featureIdMismatches;
		// (the recorded state is that of scenario frame 0: with matchStart it is set once the sim is there)
		if (matchStart) continue;
		const Feature* f = sim.GetFeature(id);
		const bool blocking = spec.Bool("blocking", f->blocking), collidable = spec.Bool("collidable", f->collidable);
		if (blocking != f->blocking || collidable != f->collidable) sim.SetFeatureBlocking(id, blocking, collidable);
	}
	if (featureIdsFromPool && !luaGaiaPlacedFeatures) {
		std::fprintf(stderr, "BARSIM_FEATURE_IDS from the pool: %d features, %d with another id than recorded\n", int(scenario["features"].array.size()), featureIdMismatches);
	}
	// last reported state per feature id: bit 0 blocking, bit 1 collidable
	std::map<int, int> featureSeen;
	uint32_t featureRevision = 0;
	auto noteFeatures = [&]() {
		featureSeen.clear();
		for (const int id : sim.FeatureIds()) {
			const Feature* f = sim.GetFeature(id);
			featureSeen[id] = int(f->blocking) | (int(f->collidable) << 1);
		}
		featureRevision = sim.FeatureRevision();
	};
	noteFeatures();
	// what a gadget's GameFrame changed on known features at the start of a
	// frame ("fes", see where the rows are written)
	std::string frameStartFeatureEvents;
	std::function<void()> frameStartShields;   // "shs" (below)
	std::function<void()> finishSampledRow;    // "--sample=widget": the row of the frame before (below)
	sim.SetFrameStartHook([&]() {
		if (widgetSample) {
			if (finishSampledRow) finishSampledRow();
			return;
		}
		if (frameStartShields) frameStartShields();
		if (sim.FeatureRevision() == featureRevision) return;
		char buf[96];
		for (auto& [id, seen] : featureSeen) {
			const Feature* ft = sim.GetFeature(id);
			if (ft == nullptr) continue;
			const int state = int(ft->blocking) | (int(ft->collidable) << 1);
			if (state == seen) continue;
			std::snprintf(buf, sizeof buf, "%s[%d,\"state\",%d,%d]", frameStartFeatureEvents.empty() ? "" : ",", id, state & 1, (state >> 1) & 1);
			frameStartFeatureEvents += buf;
			seen = state;
		}
	});

	// matchStart: the frames before the scenario's first, one at a time, noting
	// how each feature settles and how long the pathfinder's queue is
	struct Settle { int moved = 0; float y0 = 0.0f; float last = 0.0f; };
	std::map<int, Settle> settle;
	std::string pathQueue;
	if (matchStart) {
		for (const int id : sim.FeatureIds()) { const float y = sim.GetFeature(id)->pos.y; settle[id] = Settle{0, y, y}; }
		// Game.cpp: PostFinalizeRefresh once everything the map and the game's
		// Lua placed while loading is there
		sim.FinalizePathing();
	}
	// gadget stand-ins that act in gadget:GameFrame, needed from the first
	// replayed frame on (the others are installed further down)
	BarGadgets frameGadgets;
	for (const Json& g : scenario["barGadgets"].array) {
		if (g.string == "pve_supply_drops" && !luaRuns(g.string)) frameGadgets.Enable(g.string);
	}
	// the two weapon gadgets that act on a unit as it is created (off when
	// BAR's own gadget runs in Lua: the host's Spring.SetUnitWeaponState
	// reaches the Sim's weapons); the D-gun and stockpile stand-ins step aside
	// by themselves while the gadget runs (Sim::Listener::RunsGadget)
	for (const Json& g : scenario["barGadgets"].array) {
		if ((g.string == "unit_preaim" || g.string == "unit_continuous_aim") && !luaRuns(g.string)) inFrameGadgets.Enable(g.string);
		if (g.string == "unit_dgun_behaviour" || g.string == "unit_stockpile_limit") inFrameGadgets.Enable(g.string);
	}
	if (inFrameGadgets.Any()) sim.SetGameHooks(&inFrameGadgets);
	// (with Lua: the scripts of the units that exist tick in step with the
	// replayed frames, because gadgets call into them on those frames; without,
	// they are brought to their recorded age in one go as each unit is created)
	int scriptAge = -1;
	// Scripts brought to their recorded age. With Lua and no replayed match
	// start the frames pass for the gadgets too (BAR's Lua unit script
	// framework wakes sleeping threads by frame number): the Sim starts as
	// many frames early as the oldest script is old and counts up here, each
	// frame the gadgets' GameFrame and then the script tick, as in Recoil.
	const bool luaScriptFrames = (luaHost != nullptr && !matchStart && scenario.Has("startFrame"));
	if (luaScriptFrames) {
		int maxAge = 0;
		for (const char* key : {"otherUnits", "units"}) {
			for (const Json& spec : scenario[key].array) maxAge = std::max(maxAge, spec.Int("scriptAge", 0));
		}
		if (maxAge > 0 && !sim.SetStartFrame(std::max(0, startFrame - maxAge))) return Fail("scenario: bad startFrame for scriptAge");
	}
	auto ageScripts = [&](int frames) {
		// (whole frames before the scenario: the scripts have run in them)
		if (fullStart) return;
		if (!luaScriptFrames) {
			sim.AdvanceScripts(frames);
			return;
		}
		for (int i = 0; i < frames; ++i) {
			sim.SetStartFrame(sim.Frame() + 2);     // the next frame
			luaHost->GameFrame(sim.Frame());
			sim.AdvanceScripts(1);
		}
	};
	// The commanders' drop without BAR's Lua (exact profile, whole-frame match
	// start): what game_initial_spawn does with the start units it spawns, so
	// that the writes are Recoil's also in plain mode. GameStart: MoveCtrl.Enable
	// (not for an AI's team; the plain start scripts have none), the stun, and
	// every blocking flag off (its earlier values kept); GameFrame(spawnWarpInFrame
	// = 90): MoveCtrl.Disable, no stun, the blocking flags back. Not stood in for:
	// GG.ComSpawnDefoliate at spawnInitialFrame (60), which fells the trees within
	// 125 elmos of a spawn (no recording compared has any there).
	// (barsim/command_spawn_drop.h, shared with the Godot binding)
	SpawnDropStandIn spawnDrop;
	const bool spawnDropStandIn = (fullStart || freshStart) && !realStart;
	auto spawnDropFrame = [&](int n) { spawnDrop.BeforeFrame(sim, n); };
	// "holdStates" with a whole-frame match start: the oracle's hold orders
	// reach the engine's units on a later frame than their creation (see
	// holdStatesFrame below); until then they keep their default states and
	// may look for targets in their slow updates
	int holdFrame = -1;
	std::function<void()> giveHoldOrders;
	auto advanceTo = [&](int frame) {
		// makes `frame` the last frame simulated
		while (matchStart && sim.Frame() < frame) {
			luaGameStart();
			if (syncedRng.IsObject()) {
				// the stream where the engine's was when the frame about to pass
				// began (before its GameFrame: gadgets draw there)
				const auto at = rngAt.find(sim.Frame() + 1);
				if (at != rngAt.end() && sim.SyncedRandomPosition() != at->second) {
					++rngResyncs;
					sim.SetSyncedRandomSeed(rngSeed, at->second);
				}
			}
			// (every frame before the scenario's first is a whole frame, as in
			// the engine: the commanders' drop under MoveCtrl, the given units'
			// scripts and slow updates, the features falling. A fresh start
			// has none: it starts at frame 0)
			frameGadgets.GameFrame(sim, sim.Frame() + 1);
			if (spawnDropStandIn) spawnDropFrame(sim.Frame() + 1);
			if (holdFrame >= 0 && sim.Frame() + 1 >= holdFrame) giveHoldOrders();
			sim.Step();
			for (auto& [id, st] : settle) {
				const Feature* f = sim.GetFeature(id);
				if (f == nullptr) continue;
				if (f->pos.y != st.last) { ++st.moved; st.last = f->pos.y; }
			}
			pathQueue += (pathQueue.empty() ? "" : ",") + std::to_string(sim.QueuedPathUpdates());
		}
	};

	// "gone": true on a feature: the map made it, but it was gone before
	// scenario frame 0 (run_oracle.py, XP-10). In the recordings a structure
	// was given on it and BAR's unit_footprint_clearance gadget destroyed it
	// in UnitCreated: the map's creation order and the feature id pool need it
	// from the start. Without that gadget in Lua the runner does what it does
	// for those features; any still there at scenario frame 0 go then.
	std::vector<int> goneFeatures;
	for (const Json& spec : scenario["features"].array) {
		if (!spec.Bool("gone", false) || sim.GetFeature(spec.Int("id", -1)) == nullptr) continue;
		// (without the match start replayed there is nothing to keep it for)
		if (!matchStart) sim.DestroyFeature(spec.Int("id", -1));
		else goneFeatures.push_back(spec.Int("id", -1));
	}
	auto clearGoneFeatures = [&](int unitId) {
		if (goneFeatures.empty() || luaRuns("unit_footprint_clearance")) return;
		const Unit* u = sim.GetUnit(unitId);
		if (u == nullptr || !(u->def->isBuilding || u->def->isFactory)) return;
		// Spring.GetUnitBuildFacing(uID) % 2 == 0: xsize * 5 by zsize * 5
		float xr = float(u->def->xsize * 5), zr = float(u->def->zsize * 5);
		if ((u->buildFacing % 2) != 0) std::swap(xr, zr);
		std::vector<int> inRect;
		sim.GetFeaturesInRectangle(Vec3(u->pos.x - xr, 0.0f, u->pos.z - zr), Vec3(u->pos.x + xr, 0.0f, u->pos.z + zr), inRect);
		for (const int fid : inRect) {
			const auto it = std::find(goneFeatures.begin(), goneFeatures.end(), fid);
			if (it == goneFeatures.end()) continue;
			goneFeatures.erase(it);
			sim.DestroyFeature(fid);
		}
	};
	std::vector<int> unitIdOfIndex;
	const bool flattenGround = scenario.Bool("flattenGround", false);
	std::vector<int> flattened;
	// "scriptAge" on a unit: how many frames its script had already run when
	// the scenario starts. Scripts are ticked between creations so each unit's
	// script ends up that old (ages must not grow along the creation order).
	auto create = [&](const Json& spec, bool own) -> bool {
		const std::string defName = spec.Str("def", "");
		const UnitDef* ud = sim.Defs().FindByName(defName);
		if (ud == nullptr) { error = "unknown def " + defName; return false; }
		if (matchStart && own) {
			// the unit appears after the frame it was given on
			const int fallback = spec.Has("scriptAge") ? startFrame - 1 - spec.Int("scriptAge", 0) : startFrame - 61;
			advanceTo(std::min(startFrame - 1, spec.Int("createdFrame", fallback)));
		}
		if (spec.Has("scriptAge")) {
			const int age = spec.Int("scriptAge", 0);
			if (scriptAge >= 0 && age > scriptAge) { error = defName + ": scriptAge grows along the creation order"; return false; }
			if (scriptAge > age) ageScripts(scriptAge - age);
			scriptAge = age;
		}
		int id;
		if (fullStart && own && ud->moveDef >= 0) {
			// the oracle's /give: "give 1 <def> <team> @x,y,z" with y the ground's
			// height printed with %f (a ship is given on the sea floor and floats up;
			// structures and aircraft come out the same either way). "giveX" and
			// "giveZ": where it was given, if it has moved since (pushed by the
			// units given next to it); the scenario's x and z are where it stood
			// at scenario frame 0. /give faces south (heading 0)
			const bool given0 = spec.Has("giveX") && spec.Has("giveZ");
			// (the command prints them with %f as well)
			const auto printed = [](double v) { char t[64]; std::snprintf(t, sizeof t, "%f", v); return float(std::strtod(t, nullptr)); };
			const float x = given0 ? printed(spec["giveX"].number) : spec.Float("x", 0.0f);
			const float z = given0 ? printed(spec["giveZ"].number) : spec.Float("z", 0.0f);
			char given[64];
			std::snprintf(given, sizeof given, "%f", double(sim.GetMap().HeightReal(x, z)));
			id = sim.CreateUnitAt(ud->id, spec.Int("team", 0), Vec3(x, float(std::strtod(given, nullptr)), z),
			                      int16_t(given0 ? 0 : spec.Int("heading", 0)), &error, spec.Int("id", -1));
		} else {
			id = sim.CreateUnit(ud->id, spec.Int("team", 0), spec.Float("x", 0.0f), spec.Float("z", 0.0f),
			                    int16_t(spec.Int("heading", 0)), &error, spec.Int("id", -1));
		}
		if (id < 0) { error = defName + ": " + error; return false; }
		if (own) unitIdOfIndex.push_back(id);
		// "paralyze": f: Spring.SetUnitHealth{paralyze = maxHealth * f} when the
		// unit is created (BAR stuns a commander as it spawns: f = 1.075)
		const float paralyze = spec.Has("paralyze") ? float(double(ud->health) * spec["paralyze"].number) : -1.0f;   // (-1: none given)
		if (spawnDropStandIn && !own) {
			// (game_initial_spawn, as it spawns a start unit: barsim/command_spawn_drop.h)
			spawnDrop.Spawned(sim, id, paralyze);
		} else if (spec.Has("paralyze")) {
			sim.SetUnitParalyzeDamage(id, paralyze);
		}
		// "flattenGround": the engine's /give cheat, which the oracle spawns
		// units with, levels the ground under a structure at once
		// (with whole frames before the scenario: what every /give does)
		if ((flattenGround || (fullStart && own)) && sim.FlattenGround(id)) flattened.push_back(id);
		clearGoneFeatures(id);
		return true;
	};
	// (real start: BAR's spawn gadget makes them, see realStart)
	for (const Json& spec : scenario["otherUnits"].array) {
		if (realStart) break;
		if (!create(spec, false)) return Fail("otherUnits: " + error);
	}
	for (const Json& spec : scenario["units"].array) {
		// "startUnit": the team's own start unit. With a real start BAR's
		// spawn gadget has made it in GameStart and it is only looked up;
		// otherwise it is created like the match's other units, before frame 0.
		if (spec.Bool("startUnit", false)) {
			if (realStart) {
				luaGameStart();
				const Unit* u = sim.GetUnit(spec.Int("id", -1));
				if (u == nullptr || u->def->name != spec.Str("def", "")) return Fail("unit " + spec.Str("def", "") + ": startUnit was not spawned by the gadgets with the recorded id");
				if (u->pos.x != spec.Float("x", 0.0f) || u->pos.z != spec.Float("z", 0.0f)) return Fail("unit " + spec.Str("def", "") + ": startUnit is not where it was recorded");
				unitIdOfIndex.push_back(u->id);
			} else {
				const std::vector<int> before = sim.UnitIds();
				if (!create(spec, false)) return Fail("unit " + error);
				int made = -1;
				for (const int id : sim.UnitIds()) {
					if (!std::binary_search(before.begin(), before.end(), id)) made = id;
				}
				unitIdOfIndex.push_back(made);
			}
			continue;
		}
		if (!create(spec, true)) return Fail("unit " + error);
	}
	// (with Lua and a replayed match start the scripts tick with the frames
	// still to come, in advanceTo)
	if (scriptAge > 0 && !(luaHost != nullptr && matchStart) && !fullStart) {
		ageScripts(scriptAge);
		scriptAge = 0;
	}
	// "holdStates": the oracle puts every scenario unit on hold fire and hold
	// position before the scenario starts (units that have no such state
	// refuse the order, as in the engine)
	giveHoldOrders = [&]() {
		holdFrame = -1;
		for (const int id : unitIdOfIndex) {
			sim.GiveOrder(id, Command::FireState(FIRESTATE_HOLDFIRE));
			sim.GiveOrder(id, Command::MoveState(MOVESTATE_HOLDPOS));
		}
	};
	if (scenario.Bool("holdStates", false)) {
		// With whole frames before the scenario (the exact profile's match
		// start) the orders count from the engine frame they reached the units
		// on: "holdStatesFrame" (run_oracle.py: the frame the oracle gave them
		// on, when all units were ready, + 1; recorded before 2026-12-03, + 2),
		// for older recordings the frame after the last unit's creation + 2.
		// Until then the units keep their
		// default states: in cloak_com a spy on fire at will looked for a target
		// in its slow update two frames after it was given (XP-8). Otherwise
		// they are given at once.
		if (fullStart) {
			int lastCreated = -1;
			for (const Json& spec : scenario["units"].array) lastCreated = std::max(lastCreated, spec.Int("createdFrame", -1));
			holdFrame = scenario.Int("holdStatesFrame", lastCreated >= 0 ? lastCreated + 3 : -1);
			if (holdFrame <= sim.Frame() + 1) giveHoldOrders();
		} else {
			giveHoldOrders();
		}
	}
	// every structure has had slow updates since: it stands on the ground as it is now
	// (with whole frames before the scenario it has had them for real)
	if (flattenGround && !fullStart) {
		for (const int id : sim.UnitIds()) sim.SettleStructure(id);
	}
	const bool tracePieces = scenario.Bool("pieces", false);

	// team resources, after the units: what is given replaces what the team
	// has by now (its units have already added their storage). The recorded
	// state is that of scenario frame 0: with whole frames before it (the
	// exact profile's match start) it is set once the sim is there, after the
	// income and expense of those frames
	for (const Json& spec : scenario["teams"].array) {
		const int team = spec.Int("team", -1);
		if (!sim.AddTeam(team)) return Fail("teams: bad team number");
		if (fullStart) {
			Team t = *sim.GetTeam(team);
			t.maxUnits = spec.Int("maxUnits", t.maxUnits);
			sim.SetTeamState(team, t);
		}
	}
	auto setTeams = [&]() {
		for (const Json& spec : scenario["teams"].array) {
			const int team = spec.Int("team", -1);
			Team t = *sim.GetTeam(team);
			struct Field { const char* suffix; SResourcePack Team::* member; };
			const Field fields[] = {
				{"", &Team::res}, {"Storage", &Team::resStorage}, {"Pull", &Team::resPrevPull}, {"Income", &Team::resPrevIncome},
				{"Expense", &Team::resPrevExpense}, {"Share", &Team::resShare}, {"Sent", &Team::resPrevSent},
				{"Received", &Team::resPrevReceived}, {"Excess", &Team::resPrevExcess},
				// what the team has sent and received so far in the running interval
				{"SentNow", &Team::resSent}, {"ReceivedNow", &Team::resReceived},
			};
			for (const Field& field : fields) {
				SResourcePack& pack = t.*(field.member);
				pack.metal = spec.Float(std::string("metal") + field.suffix, pack.metal);
				pack.energy = spec.Float(std::string("energy") + field.suffix, pack.energy);
			}
			t.incomeMultiplier = spec.Float("incomeMultiplier", t.incomeMultiplier);
			t.maxUnits = spec.Int("maxUnits", t.maxUnits);
			// (what the replayed frames held back for allies is not the match's)
			t.resDelayedShare = SResourcePack();
			sim.SetTeamState(team, t);
		}
	};
	if (!fullStart) setTeams();

	if (scenario.Has("pathRequests")) {
		FILE* pathsOut = stdout;
		if (argc >= 3 && (pathsOut = std::fopen(argv[2], "wb")) == nullptr) return Fail(std::string("cannot write ") + argv[2]);
		qtpfs::NodeLayers& layers = sim.PathLayers();
		if (!layers.Valid()) return Fail("pathfinder refused the map size");
		sim.FinalizePathing();
		qtpfs::SearchContext ctx;
		ctx.map = &sim.GetMap(); ctx.defs = &sim.Defs(); ctx.rules = &sim.Rules(); ctx.blocking = &sim.Blocking();
		qtpfs::SearchThreadData threadData;
		const std::vector<Json>& requests = scenario["pathRequests"].array;
		std::fprintf(pathsOut, "{\"schema\":\"barsim.paths.v1\",\"source\":\"barsim\",\"count\":%d}\n", int(requests.size()));
		for (size_t i = 0; i < requests.size(); ++i) {
			const Json& r = requests[i];
			std::string name = r.Str("moveDef", "");
			int layer = -1;
			for (size_t k = 0; k < sim.Defs().moveDefs.size() && layer < 0; ++k) {
				const std::string& have = sim.Defs().moveDefs[k].name;
				bool same = have.size() == name.size();
				for (size_t c = 0; same && c < have.size(); ++c) same = (std::tolower(static_cast<unsigned char>(have[c])) == std::tolower(static_cast<unsigned char>(name[c])));
				if (same) layer = int(k);
			}
			if (layer < 0) return Fail("pathRequests: unknown moveDef " + name);
			const Map& mp = sim.GetMap();
			const Vec3 src(r.Float("sx", 0.0f), mp.HeightReal(r.Float("sx", 0.0f), r.Float("sz", 0.0f)), r.Float("sz", 0.0f));
			const Vec3 dst(r.Float("gx", 0.0f), mp.HeightReal(r.Float("gx", 0.0f), r.Float("gz", 0.0f)), r.Float("gz", 0.0f));
			qtpfs::IPath path;
			const bool found = qtpfs::ExecuteImmediate(ctx, layers.GetLayer(layer), threadData, src, dst, r.Float("radius", 8.0f), path, false);
			std::fprintf(pathsOut, "{\"i\":%d,\"found\":%s,\"points\":[", int(i), found ? "true" : "false");
			for (unsigned n = 0; found && n < path.NumPoints(); ++n) {
				const Vec3 pt = path.GetPoint(n);
				std::fprintf(pathsOut, "%s[%.9g,%.9g,%.9g]", n ? "," : "", double(pt.x), double(pt.y), double(pt.z));
			}
			std::fprintf(pathsOut, "]}\n");
		}
		if (pathsOut != stdout) std::fclose(pathsOut);
		return 0;
	}

	FILE* out = stdout;
	if (argc >= 3) {
		out = std::fopen(argv[2], "wb");
		if (out == nullptr) return Fail(std::string("cannot write ") + argv[2]);
	}

	const std::vector<Json>& orders = scenario["orders"].array;
#ifdef BARSIM_CROSSPLAY_LAN
	const int frames = watch.on ? (watch.frames > 0 ? watch.frames : 0x7fffffff) : scenario.Int("frames", 0);
	if (watch.on) {
		std::string why;
		if (!watch.SetPlayerSeat(scenario, why)) { watch.Finish(why); return Fail(why); }
		watch.Loaded();
	}
#else
	const int frames = scale.on ? scale.Frames() : scenario.Int("frames", 0);
#endif

	// construction: rows for created units, builders, reclaimed features, heights
	bool construction = scenario.Bool("construction", false);
	for (const Json& order : orders) {
		const std::string cmd = order.Str("cmd", "");
		if (cmd == "build" || cmd == "repair" || cmd == "reclaim" || cmd == "guard") construction = true;
	}
	// factories: rows for factories and the units they make
	bool factories = scenario.Bool("factories", false);
	for (const Json& order : orders) {
		if (order.Str("cmd", "") == "produce") factories = true;
	}
	if (factories) construction = true;
	// "queues": true: a "cq" row per scenario unit and frame
	const bool queues = scenario.Bool("queues", false);
	// "combat": true: per frame "uh" (a row per scenario unit: [index,
	// paralysis damage, health, maximum health, stunned]), "fh" (features that
	// appeared during the run or stand in a "featureWatch" circle at frame 0:
	// [id, health * 2^10, x, y, z, vx, vy, vz, heading, reclaimLeft * 2^20,
	// metal]) and "pj" (every projectile: [id, weapon definition id or -1 for
	// a piece, x, y, z, vx, vy, vz, owner id])
	const bool combat = scenario.Bool("combat", false);
	std::set<int> combatFeatures;
	std::set<int> featuresAtStart;
	bool combatFirstLine = true;
	std::string lastProjectileRows;     // the "pj" rows of the frame before
	sim.KeepFrameStartProjectiles(true);
	std::vector<int> createdIds;        // units created during the run, in order
	// A recording made as a player with the fog of war on ("los", no
	// spectator) numbers only the units its widget is told of: Recoil calls
	// LuaUI's UnitCreated for the player's own ally team only
	// (ITERATE_UNIT_ALLYTEAM_EVENTCLIENTLIST), so an order's "unitCreated": k
	// counts those (demo_player: SimpleAI's units came first natively and
	// the lab's orders went to a solar collector). Enemy units built in sight
	// would be noted by the widget's scan as well; none are in the corpus.
	const bool createdAllyOnly = (scenario["los"].IsObject() || scenario.Bool("los", false)) && !scenario.Bool("spectator", false) && !scenario.Bool("spectate", false)
	                             && !scenario["lua"].Bool("spectator", false);
	const int createdAllyTeam = createdAllyOnly ? sim.AllyTeamOf(scenario["lua"].Int("playerTeam", 0)) : -1;
	// stand-ins for BAR gadgets (see the file comment; barsim/command_gadgets.h,
	// shared with the Godot binding)
	BarGadgets gadgets;
	for (const Json& g : scenario["barGadgets"].array) {
		// (inFrameGadgets' stand-ins, set above)
		if (g.string == "unit_preaim" || g.string == "unit_continuous_aim" || g.string == "unit_dgun_behaviour" || g.string == "unit_stockpile_limit") continue;
		// (a gadget BAR's own Lua runs needs no stand-in)
		if (luaRuns(g.string)) continue;
		if (!gadgets.Enable(g.string)) return Fail("barGadgets: unknown gadget " + g.string);
	}
	Sim::ConstructionCallins callins;
	// "buildeeOrders": recorded positions for the orders a factory gives
	const Json& buildeeOrders = scenario["buildeeOrders"];
	int buildeeOrdersUsed = 0, buildeeOrdersMissing = 0;
	if (buildeeOrders.IsObject()) {
		callins.buildeeOrderPos = [&](int, int unitId, int orderIndex, bool, Vec3& pos) {
			// (the unit's creation event has been taken by now: it was created on
			// an earlier frame; the last unit with that id, should ids repeat)
			const auto it = std::find(createdIds.rbegin(), createdIds.rend(), unitId);
			const Json& list = (it != createdIds.rend()) ? buildeeOrders[std::to_string(int(createdIds.rend() - it) - 1)] : buildeeOrders["-"];
			if (orderIndex < 0 || size_t(orderIndex) >= list.array.size() || list.array[size_t(orderIndex)].array.size() < 3) { ++buildeeOrdersMissing; return; }
			const std::vector<Json>& p = list.array[size_t(orderIndex)].array;
			pos = Vec3(float(p[0].number), float(p[1].number), float(p[2].number));
			++buildeeOrdersUsed;
		};
	}
	gadgets.Install(sim, callins);
	// the combat stand-ins (damage, death, hit volumes; barsim/command_gadgets.h)
	if (gadgets.HasCombatCallins()) {
		Sim::CombatCallins combatCallins;
		gadgets.InstallCombat(sim, combatCallins);
		sim.SetCombatCallins(combatCallins);
	}
	if (luaHost != nullptr) {
		// the gadgets' call-ins stay; the runner's own are asked first
		luaHost->SetExtraCallins(callins);
	} else if (gadgets.HasCallins() || buildeeOrders.IsObject()) {
		sim.SetConstructionCallins(callins);
	}
	for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) gadgets.OnUnitEvent(sim, ev);   // the start units are not events of the run
	if (matchStart) {
		// the rest of the frames before the scenario's first, then the
		// features' recorded state at that point
		advanceTo(startFrame - 1);
		// ("gone" features nothing destroyed on the way: as recorded, not there)
		for (const int fid : goneFeatures) {
			if (sim.GetFeature(fid) == nullptr) continue;
			std::fprintf(stderr, "barsim_run: feature %d (\"gone\") still there at scenario frame 0: removed\n", fid);
			sim.DestroyFeature(fid);
		}
		// "startHealth" on a unit: its health in Recoil at scenario frame 0, for
		// what the idle frames before it do not model (they run no slow updates:
		// water damage, auto-heal). Only recordings that ask for it carry it.
		{
			size_t index = 0;
			for (const Json& spec : scenario["units"].array) {
				if (index < unitIdOfIndex.size() && spec.Has("startHealth")) sim.SetUnitHealth(unitIdOfIndex[index], spec.Float("startHealth", 0.0f));
				++index;
			}
		}
		// (hold orders that reach the units only with the scenario's first frame)
		if (holdFrame >= 0) giveHoldOrders();
		if (fullStart) setTeams();
		if (scriptAge > 0 && !fullStart) {
			sim.AdvanceScripts(scriptAge);
			scriptAge = 0;
		}
		if (realStart) {
			int listed = 0, there = 0;
			std::string missing;
			for (const Json& spec : scenario["otherUnits"].array) {
				++listed;
				const Unit* u = sim.GetUnit(spec.Int("id", -1));
				if (u != nullptr && u->def->name == spec.Str("def", "") && u->team == spec.Int("team", 0) &&
				    u->pos.x == spec.Float("x", 0.0f) && u->pos.z == spec.Float("z", 0.0f)) {
					++there;
				} else {
					missing += " " + spec.Str("def", "") + "#" + std::to_string(spec.Int("id", -1));
					if (u != nullptr) missing += "(is " + u->def->name + " at " + std::to_string(u->pos.x) + "," + std::to_string(u->pos.z) + ")";
				}
			}
			std::string have;
			for (const int id : sim.UnitIds()) {
				const Unit* u = sim.GetUnit(id);
				have += " " + u->def->name + "#" + std::to_string(id) + (u->stunned ? "(stunned)" : "") + (u->scriptMoveCtrl ? "(movectrl)" : "") +
				        (u->paralyzeDamage > 0.0f ? "(paralyze " + std::to_string(u->paralyzeDamage) + ")" : "");
			}
			std::fprintf(stderr, "BARSIM_REAL_START units spawned by BAR's gadgets: %d of %d recorded (id, def, team, x, z)%s%s; units now:%s\n", there, listed,
			             missing.empty() ? "" : "; not as recorded:", missing.c_str(), have.c_str());
		}
		for (const Json& spec : scenario["features"].array) {
			const Feature* f = sim.GetFeature(spec.Int("id", -1));
			if (f == nullptr) continue;
			const bool blocking = spec.Bool("blocking", f->blocking), collidable = spec.Bool("collidable", f->collidable);
			if (blocking != f->blocking || collidable != f->collidable) sim.SetFeatureBlocking(f->id, blocking, collidable);
		}
		noteFeatures();
	}
	struct HeightWatch { int x1, z1, x2, z2; std::string last; };
	std::vector<HeightWatch> heightWatch;
	for (const Json& w : scenario["heightWatch"].array) {
		HeightWatch hw{w.Int("x1", 0), w.Int("z1", 0), w.Int("x2", 0), w.Int("z2", 0), std::string()};
		const Map& mp = sim.GetMap();
		if (hw.x1 < 0 || hw.z1 < 0 || hw.x2 > mp.mapx || hw.z2 > mp.mapy || hw.x2 < hw.x1 || hw.z2 < hw.z1) return Fail("heightWatch: rectangle off the map");
		heightWatch.push_back(hw);
	}
	// the unit an order names: "target" (index in "units") or "created" (k-th created)
	auto orderTarget = [&](const Json& order) -> int {
		if (order.Has("created")) {
			const int k = order.Int("created", -1);
			return (k >= 0 && size_t(k) < createdIds.size()) ? createdIds[size_t(k)] : -1;
		}
		const int n = order.Int("target", -1);
		return (n >= 0 && size_t(n) < unitIdOfIndex.size()) ? unitIdOfIndex[size_t(n)] : -1;
	};
	auto nearestFeature = [&](float x, float z) -> int {
		int best = -1;
		float bestDist = 0.0f;
		for (const int id : sim.FeatureIds()) {
			const Feature* ft = sim.GetFeature(id);
			const float d = (ft->pos.x - x) * (ft->pos.x - x) + (ft->pos.z - z) * (ft->pos.z - z);
			if (best < 0 || d < bestDist) { best = id; bestDist = d; }
		}
		return best;
	};
	// An order of the scenario as a Command. Option bits: "shift", "meta",
	// "alt", "ctrl", "right". `recipient` is the unit it is for (CMD_REMOVE by
	// queue index needs its queue).
	std::function<bool(const Json&, int, Command&, std::string&)> makeCommand =
	[&](const Json& order, int recipient, Command& c, std::string& err) -> bool {
		const std::string cmd = order.Str("cmd", "");
		const uint8_t shiftOpt = order.Bool("shift", false) ? OPT_SHIFT : 0;
		const uint8_t opts = uint8_t(shiftOpt | (order.Bool("meta", false) ? OPT_META : 0) | (order.Bool("alt", false) ? OPT_ALT : 0)
		                             | (order.Bool("ctrl", false) ? OPT_CONTROL : 0) | (order.Bool("right", false) ? OPT_RIGHT : 0));
		if (cmd == "produce") {
			const UnitDef* ud = sim.Defs().FindByName(order.Str("def", ""));
			if (ud == nullptr) { err = "unknown def " + order.Str("def", ""); return false; }
			c = Command::Produce(ud->id, opts);
		} else if (cmd == "repeat") {
			c = Command::Repeat(order.Bool("on", true));
		} else if (cmd == "wait") {
			c = Command::Wait(shiftOpt);
		} else if (cmd == "build") {
			const UnitDef* ud = sim.Defs().FindByName(order.Str("def", ""));
			if (ud == nullptr) { err = "unknown def " + order.Str("def", ""); return false; }
			const float x = order.Float("x", 0.0f), z = order.Float("z", 0.0f);
			c = Command::Build(ud->id, x, sim.GetMap().HeightReal(x, z), z, order.Int("facing", 0), opts);
		} else if ((cmd == "repair" || cmd == "reclaim") && order["area"].IsObject()) {
			// {"cmd": "reclaim", "area": {"x", "z", "r"}}: the area form
			const float x = order["area"].Float("x", 0.0f), z = order["area"].Float("z", 0.0f);
			const float y = sim.GetMap().HeightReal(x, z);
			c = (cmd == "repair") ? Command::AreaRepair(x, y, z, order["area"].Float("r", 0.0f), opts)
			                      : Command::AreaReclaim(x, y, z, order["area"].Float("r", 0.0f), opts);
		} else if (cmd == "repair") {
			c = Command::Repair(orderTarget(order), opts);
		} else if (cmd == "guard") {
			c = Command::Guard(orderTarget(order), opts);
		} else if (cmd == "reclaim") {
			if (order["feature"].IsObject()) {
				c = Command::ReclaimFeature(nearestFeature(order["feature"].Float("x", 0.0f), order["feature"].Float("z", 0.0f)), opts);
			} else {
				c = Command::ReclaimUnit(orderTarget(order), opts);
			}
		} else if (cmd == "onoff") {
			c = Command::OnOff(order.Bool("on", true));
		} else if (cmd == "raw") {
			// {"cmd": "raw", "id": n, "params": [...], "target": unit index}
			c = Command();
			c.id = order.Int("id", 0);
			c.options = opts;
			if (order.Has("target") || order.Has("created")) c.params[c.numParams++] = float(orderTarget(order));
			for (const Json& v : order["params"].array) if (c.numParams < Command::MAX_PARAMS) c.params[c.numParams++] = float(v.number);
		} else if (cmd == "selfd") {
			c = Command();
			c.id = CMD_SELFD;
			c.options = opts;
		} else if (cmd == "stockpile") {
			c = Command();
			c.id = CMD_STOCKPILE;
			c.options = opts;
		} else if (cmd == "move" || cmd == "fight" || cmd == "patrol") {
			// (the height is the ground's unless given, as the oracle widget sends it)
			const float x = order.Float("x", 0.0f), z = order.Float("z", 0.0f);
			const float y = order.Has("y") ? order.Float("y", 0.0f) : sim.GetMap().HeightReal(x, z);
			c = (cmd == "move") ? Command::Move(x, y, z, opts) : (cmd == "fight") ? Command::Fight(x, y, z, opts) : Command::Patrol(x, y, z, opts);
		} else if (cmd == "stop") {
			c = Command::Stop();
			c.options = opts;
		} else if (cmd == "areaattack") {
			// CMD_AREA_ATTACK: x, z, r
			c = Command();
			c.id = CMD_AREA_ATTACK;
			c.options = opts;
			c.PushParam(order.Float("x", 0.0f));
			c.PushParam(sim.GetMap().HeightReal(order.Float("x", 0.0f), order.Float("z", 0.0f)));
			c.PushParam(order.Float("z", 0.0f));
			c.PushParam(order.Float("r", 200.0f));
		} else if (cmd == "loadunits" || cmd == "loadonto" || cmd == "unloadunits" || cmd == "unloadunit") {
			// transports (see orderCommand in the oracle widget)
			c = Command();
			c.options = opts;
			c.id = (cmd == "loadonto") ? CMD_LOAD_ONTO : (cmd == "loadunits") ? CMD_LOAD_UNITS : (cmd == "unloadunit") ? CMD_UNLOAD_UNIT : CMD_UNLOAD_UNITS;
			const bool unload = (cmd == "unloadunits" || cmd == "unloadunit");
			const Json& at = unload ? order : order["area"];
			if (unload || at.IsObject()) {
				const float x = at.Float("x", 0.0f), z = at.Float("z", 0.0f);
				c.PushParam(x);
				c.PushParam(sim.GetMap().HeightReal(x, z));
				c.PushParam(z);
				if (at.Has("r")) {
					c.PushParam(at.Float("r", 0.0f));
					if (at.Has("facing")) c.PushParam(float(at.Int("facing", 0)));
				} else if (order.Has("target")) {
					c.PushParam(float(orderTarget(order)));
				}
			} else {
				c.PushParam(float(orderTarget(order)));
			}
		} else if (cmd == "idlemode") {
			// CMD_IDLEMODE: aircraft land (1) or keep flying (0) when idle
			c = Command();
			c.id = CMD_IDLEMODE;
			c.PushParam(float(order.Int("state", 0)));
		} else if (cmd == "movestate") {
			c = Command::MoveState(order.Int("state", 0));
		} else if (cmd == "firestate") {
			c = Command::FireState(order.Int("state", 0));
		} else if (cmd == "attack" || cmd == "manualfire") {
			// {"cmd": "attack", "target": n | "created": k}: ATTACK on a unit;
			// {"cmd": "attack", "x": .., "z": ..}: on the ground there (the
			// oracle gives Spring.GetGroundHeight as the height)
			c = Command();
			c.id = (cmd == "manualfire") ? CMD_MANUALFIRE : CMD_ATTACK;
			c.options = opts;
			if (order.Has("target") || order.Has("created")) {
				const int target = orderTarget(order);
				if (target < 0) { err = "attack: no such target"; return false; }
				c.PushParam(float(target));
			} else {
				const float ax = order.Float("x", 0.0f), az = order.Float("z", 0.0f);
				c.PushParam(ax);
				c.PushParam(sim.GetMap().HeightReal(ax, az));
				c.PushParam(az);
			}
		} else if (cmd == "insert") {
			// {"cmd": "insert", "pos": n, "order": {...}}: CMD_INSERT at a queue index
			Command inner;
			if (!makeCommand(order["order"], recipient, inner, err)) return false;
			c = Command::InsertAt(order.Int("pos", 0), inner);
		} else if (cmd == "remove") {
			// {"cmd": "remove", "queueIndex": k}: CMD_REMOVE of the k-th queued
			// order, by its tag; {"cmd": "remove", "id": n}: of every order with that id
			if (order.Has("id")) {
				c = Command::Remove(order.Int("id", 0), true);
			} else {
				const Unit* u = sim.GetUnit(recipient);
				const int k = order.Int("queueIndex", -1);
				c = Command::Remove((u != nullptr && k >= 0 && size_t(k) < u->queue.size()) ? int(u->queue[size_t(k)].tag) : 0, false);
			}
		} else {
			err = "unknown cmd " + cmd;
			return false;
		}
		return true;
	};
	// "stockpile": [ready, queued, progress * 1048576] of a unit, what the
	// engine's had at scenario frame 0 (the frames before are not simulated)
	{
		size_t index = 0;
		for (const Json& spec : scenario["units"].array) {
			const std::vector<Json>& sh = spec["shield"].array;
			if (sh.size() >= 2 && index < unitIdOfIndex.size()) {
				const bool enabled = (sh[0].number != 0.0);
				const float power = float(sh[1].number);
				sim.SetUnitShieldState(unitIdOfIndex[index], -1, &enabled, &power);
			}
			const std::vector<Json>& s = spec["stockpile"].array;
			if (s.size() >= 3 && index < unitIdOfIndex.size()) sim.SetUnitStockpile(unitIdOfIndex[index], int(s[0].number), float(s[2].number) / 1048576.0f);
			++index;
		}
	}
	const auto shieldRows = [&]() {
		std::string rows;
		char buf[128];
		for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
			bool enabled = false;
			float power = 0.0f;
			if (!sim.GetUnitShieldState(unitIdOfIndex[index], -1, enabled, power)) continue;
			std::snprintf(buf, sizeof buf, "%s[%d,%d,%.9g]", rows.empty() ? "" : ",", int(index), int(enabled), double(power));
			rows += buf;
		}
		return rows;
	};
	std::string shieldRowsAtStart;
	frameStartShields = [&]() { shieldRowsAtStart = shieldRows(); };
	int rejected = 0;
	std::vector<std::string> lastUnitPath(unitIdOfIndex.size());
	std::map<int, std::string> lastCreatedPath;     // created units with a move class, by creation order
	std::vector<Vec3> wayPoints;
	std::fprintf(out, "{\"schema\":\"barsim.trace.v1\",\"source\":\"barsim\",\"frames\":%d", frames);
	// "unsupportedDefs": the unit definitions the Sim does not simulate
	// (aircraft). compare_traces.py compares a recording only up to the frame
	// one of them is first created in Recoil.
	{
		std::string list;
		for (const UnitDef& ud : sim.Defs().unitDefs) if (AirUnsupported(ud)) list += (list.empty() ? "" : ",") + std::to_string(ud.id);
		std::fprintf(out, ",\"unsupportedDefs\":[%s]", list.c_str());
	}
	if (matchStart) {
		std::fprintf(out, ",\"featureSettle\":[");
		bool first = true;
		for (const auto& [id, st] : settle) {
			std::fprintf(out, "%s[%d,%d,%.9g,%.9g]", first ? "" : ",", id, st.moved, double(st.y0), double(st.last));
			first = false;
		}
		std::fprintf(out, "],\"pathQueue\":[%s]", pathQueue.c_str());
	}
	std::fprintf(out, "}\n");
	// Units created, removed and finished since the last call, as trace text.
	// Called after every step and once more when the next frame's orders have
	// been given: what an order does at once (a cancelled build dies) belongs
	// to the line of the frame before, where the oracle sees it too.
	std::string created, destroyed, fromFactory;
	std::string destroyedAtStart;   // "ud0": killed from a gadget's GameFrame, before the frame was simulated
	std::string unsupported;        // "unsupported": units created this frame that the Sim does not simulate
	size_t teamDeathsSeen = 0;        // team deaths already written to the trace ("td")
	bool unsupportedSeen = false;
	bool gameOverSeen = false;
	auto collectEvents = [&]() {
		char buf[256];
		// "fo": the orders a unit leaves its factory with (UnitFromFactory)
		for (const Sim::FactoryEvent& ev : sim.TakeFactoryEvents()) {
			const Unit* u = sim.GetUnit(ev.unitId);
			if (!factories || u == nullptr) continue;
			const int k = int(createdIds.rend() - std::find(createdIds.rbegin(), createdIds.rend(), ev.unitId)) - 1;
			if (k < 0) continue;   // (a unit the recording's widget is not told of)
			std::snprintf(buf, sizeof buf, "%s[%d,[", fromFactory.empty() ? "" : ",", 1000 + k);
			fromFactory += buf;
			for (size_t n = 0; n < u->queue.size(); ++n) {
				const Command& qc = u->queue[n];
				std::snprintf(buf, sizeof buf, "%s[%d,%d", n ? "," : "", qc.id, int(qc.options));
				fromFactory += buf;
				for (int p = 0; p < qc.numParams; ++p) {
					std::snprintf(buf, sizeof buf, ",%.9g", double(qc.params[p]));
					fromFactory += buf;
				}
				fromFactory += "]";
			}
			fromFactory += "]]";
		}
		for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) {
			gadgets.OnUnitEvent(sim, ev);
#ifdef BARSIM_CROSSPLAY_LAN
			if (watch.on && WatchHooks() != nullptr) WatchHooks()->UnitEvent(ev);
#endif
			if (ev.type == Sim::UnitEvent::Finished) continue;
			if (ev.type == Sim::UnitEvent::Created) {
				const bool told = !createdAllyOnly || sim.AllyTeamOf(ev.team) == createdAllyTeam;
				if (told) createdIds.push_back(ev.id);
				// a unit the Sim does not simulate (an aircraft: no move type for
				// it yet): from here on the run is not comparable with Recoil's
				if (const UnitDef* cd = sim.Defs().Find(ev.defId); cd != nullptr && AirUnsupported(*cd)) {
					unsupported += (unsupported.empty() ? "" : ",") + ("[" + std::to_string(ev.id) + ",\"" + cd->name + "\"]");
				}
				if (!told) continue;
				std::snprintf(buf, sizeof buf, "%s[%d,%d,%d,%.9g,%.9g,%.9g,%d]", created.empty() ? "" : ",", ev.id, ev.defId, ev.team,
				              double(ev.pos.x), double(ev.pos.y), double(ev.pos.z), ev.facing);
				created += buf;
			} else {
				std::string& list = (ev.atFrameStart && !widgetSample) ? destroyedAtStart : destroyed;
				std::snprintf(buf, sizeof buf, "%s%d", list.empty() ? "" : ",", ev.id);
				list += buf;
			}
		}
	};
	// Writes the "up" record (route changes since the last call) and closes
	// the frame line that is still open.
	auto finishLine = [&]() {
		std::string changes;
		char buf[128];
		for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
			std::string key;
			sim.GetUnitPathWayPoints(unitIdOfIndex[index], wayPoints);
			for (size_t n = 0; n < wayPoints.size(); ++n) {
				std::snprintf(buf, sizeof buf, "%s[%.9g,%.9g,%.9g]", n ? "," : "", double(wayPoints[n].x), double(wayPoints[n].y), double(wayPoints[n].z));
				key += buf;
			}
			if (key != lastUnitPath[index]) {
				lastUnitPath[index] = key;
				std::snprintf(buf, sizeof buf, "%s[%d,[", changes.empty() ? "" : ",", int(index));
				changes += buf;
				changes += key;
				changes += "]]";
			}
		}
		for (size_t k = 0; factories && k < createdIds.size(); ++k) {
			const Unit* u = sim.GetUnit(createdIds[k]);
			if (u == nullptr || u->moveDef == nullptr) continue;
			std::string key;
			sim.GetUnitPathWayPoints(u->id, wayPoints);
			for (size_t n = 0; n < wayPoints.size(); ++n) {
				std::snprintf(buf, sizeof buf, "%s[%.9g,%.9g,%.9g]", n ? "," : "", double(wayPoints[n].x), double(wayPoints[n].y), double(wayPoints[n].z));
				key += buf;
			}
			if (key != lastCreatedPath[int(k)]) {
				lastCreatedPath[int(k)] = key;
				std::snprintf(buf, sizeof buf, "%s[%d,[", changes.empty() ? "" : ",", 1000 + int(k));
				changes += buf;
				changes += key;
				changes += "]]";
			}
		}
		if (!changes.empty()) std::fprintf(out, ",\"up\":[%s]", changes.c_str());
		if (construction) {
			collectEvents();
			if (!created.empty()) std::fprintf(out, ",\"uc\":[%s]", created.c_str());
			if (!unsupported.empty()) {
				std::fprintf(out, ",\"unsupported\":[%s]", unsupported.c_str());
				if (!unsupportedSeen) std::fprintf(stderr, "BARSIM_UNSUPPORTED_UNIT first created on engine frame %d: %s (not comparable with Recoil from there)\n", sim.Frame(), unsupported.c_str());
				unsupportedSeen = true;
				unsupported.clear();
			}
			if (!destroyedAtStart.empty()) std::fprintf(out, ",\"ud0\":[%s]", destroyedAtStart.c_str());
			if (!destroyed.empty()) std::fprintf(out, ",\"ud\":[%s]", destroyed.c_str());
			if (!fromFactory.empty()) std::fprintf(out, ",\"fo\":[%s]", fromFactory.c_str());
			created.clear(); destroyed.clear(); destroyedAtStart.clear(); fromFactory.clear();
		}
		// the end of a match: "td" the teams that died since the last row
		// (Sim::KillTeam), "go" the winning ally teams once the match is
		// decided (Sim::GameOver). "td0", "go0" (and "ud0" above): the call
		// came from a gadget's GameFrame, before the frame was simulated. The
		// oracle's widget reads its row for frame n after the gadgets'
		// GameFrame(n), so it sees such an event one row earlier than what
		// happens while frame n is simulated; compare_traces.py counts the
		// "0" keys a frame back.
		{
			const Sim::GameResult& result = sim.GetGameResult();
			std::string died, diedAtStart;
			for (; teamDeathsSeen < result.teamDeaths.size(); ++teamDeathsSeen) {
				const Sim::TeamDeath& d = result.teamDeaths[teamDeathsSeen];
				std::string& list = (d.atFrameStart && !widgetSample) ? diedAtStart : died;
				list += (list.empty() ? "" : ",") + std::to_string(d.team);
				std::fprintf(stderr, "BARSIM_TEAM_DIED frame=%d team=%d\n", d.frame, d.team);
			}
			if (!diedAtStart.empty()) std::fprintf(out, ",\"td0\":[%s]", diedAtStart.c_str());
			if (!died.empty()) std::fprintf(out, ",\"td\":[%s]", died.c_str());
			if (result.over && !gameOverSeen) {
				gameOverSeen = true;
				std::string winners;
				for (const int a : result.winningAllyTeams) winners += (winners.empty() ? "" : ",") + std::to_string(a);
				std::fprintf(out, ",\"%s\":[%s]", (result.atFrameStart && !widgetSample) ? "go0" : "go", winners.c_str());
				std::fprintf(stderr, "BARSIM_GAME_OVER frame=%d winners=[%s]\n", result.frame, winners.c_str());
			}
		}
		// economy rows, read where the oracle reads them: after the next frame's
		// orders (an ON/OFF shows at once) and before that frame is simulated
		if (economy) {
			std::fprintf(out, ",\"t\":[");
			bool first = true;
			for (const int team : sim.TeamIds()) {
				// (the Gaia team the Lua host added: no recording has rows for it)
				// (Gaia only where the recording has its row: a spectator's)
				if (team == luaGaiaTeam && !gaiaRows) continue;
				const Team& t = *sim.GetTeam(team);
				std::fprintf(out, "%s[%d", first ? "" : ",", team);
				for (int r = 0; r < SResourcePack::MAX_RESOURCES; ++r) {
					const size_t i = size_t(r);
					std::fprintf(out, ",%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g", double(t.res[i]), double(t.resStorage[i]),
					             double(t.resPrevPull[i]), double(t.resPrevIncome[i]), double(t.resPrevExpense[i]), double(t.resShare[i]),
					             double(t.resPrevSent[i]), double(t.resPrevReceived[i]), double(t.resPrevExcess[i]));
				}
				std::fprintf(out, "]");
				first = false;
			}
			std::fprintf(out, "],\"ue\":[");
			first = true;
			for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
				const Unit* u = sim.GetUnit(unitIdOfIndex[index]);
				if (u == nullptr) continue;
				const UnitEconomy& e = u->eco;
				std::fprintf(out, "%s[%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]", first ? "" : ",", int(index), int(u->activated),
				             double(e.resourcesMake.metal), double(e.resourcesUse.metal), double(e.resourcesMake.energy),
				             double(e.resourcesUse.energy), double(e.metalExtract), double(e.storage.metal), double(e.storage.energy));
				first = false;
			}
			std::fprintf(out, "],\"w\":%.9g", double(sim.Env().curWindStrength));
		}
		if (construction) {
			// builder rows, read where the oracle reads them (after the next frame's orders)
			std::fprintf(out, ",\"bs\":[");
			bool first = true;
			for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
				const Unit* u = sim.GetUnit(unitIdOfIndex[index]);
				if (u == nullptr || !u->def->isBuilder) continue;
				// (for a factory the engine's Lua reads the orders it hands its units)
				const std::deque<Command>& queue = u->def->isFactory ? u->factory.newUnitCommands : u->queue;
				std::fprintf(out, "%s[%d,%d,%d,%d]", first ? "" : ",", int(index), sim.GetUnitIsBuilding(u->id),
				             queue.empty() ? 0 : queue.front().id, int(queue.size()));
				first = false;
			}
			std::fprintf(out, "]");
		}
		if (combat) {
			std::fprintf(out, ",\"uh\":[");
			bool first = true;
			for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
				const Unit* u = sim.GetUnit(unitIdOfIndex[index]);
				if (u == nullptr) continue;
				std::fprintf(out, "%s[%d,%.9g,%.9g,%.9g,%d]", first ? "" : ",", int(index), double(u->paralyzeDamage), double(u->health),
				             double(u->maxHealth), int(u->stunned));
				first = false;
			}
			std::fprintf(out, "]");
			// "uw": a row per weapon: [unit index * 16 + weapon number,
			// angleGood, reloadStatus, salvoLeft, nextSalvo, target type, target
			// unit id or -1, muzzle x y z, wanted (or weapon) direction x y z]
			{
				std::string rows;
				char buf[512];
				for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
					const Unit* u = sim.GetUnit(unitIdOfIndex[index]);
					if (u == nullptr) continue;
					for (size_t n = 0; n < u->weapons.size() && n < 15; ++n) {
						const Weapon& w = u->weapons[n];
						// Spring.GetUnitWeaponVectors: the weapon's own direction for missiles, torpedoes and starbursts
						const bool useWeaponDir = (w.type == WeaponType::MissileLauncher || w.type == WeaponType::TorpedoLauncher || w.type == WeaponType::StarburstLauncher);
						const Vec3& dir = useWeaponDir ? w.weaponDir : w.wantedDir;
						std::snprintf(buf, sizeof buf, "%s[%d,%d,%d,%d,%d,%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]", rows.empty() ? "" : ",",
						              int(index * 16 + n), int(w.angleGood), w.reloadStatus, w.salvoLeft, w.nextSalvo, int(w.currentTarget.type),
						              (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1,
						              double(w.weaponMuzzlePos.x), double(w.weaponMuzzlePos.y), double(w.weaponMuzzlePos.z),
						              double(dir.x), double(dir.y), double(dir.z));
						rows += buf;
					}
				}
				if (!rows.empty()) std::fprintf(out, ",\"uw\":[%s]", rows.c_str());
			}
			// "us": [unit index, missiles stockpiled, queued, progress * 1048576]
			{
				std::string rows;
				char buf[128];
				for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
					int ready = 0, queued = 0;
					float progress = 0.0f;
					if (!sim.GetUnitStockpile(unitIdOfIndex[index], ready, queued, progress)) continue;
					std::snprintf(buf, sizeof buf, "%s[%d,%d,%d,%.9g]", rows.empty() ? "" : ",", int(index), ready, queued, double(progress * 1048576.0f));
					rows += buf;
				}
				if (!rows.empty()) std::fprintf(out, ",\"us\":[%s]", rows.c_str());
			}
			// "sh": [unit index, shield enabled, power]; "shs" the same at the
			// start of this frame, after the gadgets' GameFrame (as "pjs")
			{
				const std::string rows = shieldRows();
				if (!rows.empty()) std::fprintf(out, ",\"sh\":[%s]", rows.c_str());
				if (!shieldRowsAtStart.empty()) std::fprintf(out, ",\"shs\":[%s]", shieldRowsAtStart.c_str());
				shieldRowsAtStart.clear();
			}
			// "uv": [index, front, up, right, mid position, aim position]
			{
				std::string rows;
				char buf[640];
				for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
					const Unit* u = sim.GetUnit(unitIdOfIndex[index]);
					if (u == nullptr) continue;
					// (CSolidObject::midPos / aimPos as the Sim carries them along)
					const bool carried = u->pos.Same(u->cs.midAimSyncPos);
					const Vec3 mid = carried ? u->cs.midPos : sim.GetUnitMidPos(u->id), aim = carried ? u->cs.aimPos : sim.GetUnitAimPos(u->id);
					std::snprintf(buf, sizeof buf, "%s[%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]", rows.empty() ? "" : ",",
					              int(index), double(u->frontdir.x), double(u->frontdir.y), double(u->frontdir.z), double(u->updir.x), double(u->updir.y),
					              double(u->updir.z), double(u->rightdir.x), double(u->rightdir.y), double(u->rightdir.z), double(mid.x), double(mid.y),
					              double(mid.z), double(aim.x), double(aim.y), double(aim.z));
					rows += buf;
				}
				if (!rows.empty()) std::fprintf(out, ",\"uv\":[%s]", rows.c_str());
			}
			if (combatFirstLine) {
				combatFirstLine = false;
				for (const int fid : sim.FeatureIds()) featuresAtStart.insert(fid);
				for (const Json& w : scenario["featureWatch"].array) {
					const float wx = w.Float("x", 0.0f), wz = w.Float("z", 0.0f), wr = w.Float("r", 0.0f);
					for (const int fid : sim.FeatureIds()) {
						const Feature* ft = sim.GetFeature(fid);
						// Spring.GetFeaturesInCylinder: the feature's position within the radius
						if ((ft->pos.x - wx) * (ft->pos.x - wx) + (ft->pos.z - wz) * (ft->pos.z - wz) <= wr * wr) combatFeatures.insert(fid);
					}
				}
			} else {
				for (const int fid : sim.FeatureIds()) {
					if (featuresAtStart.insert(fid).second) combatFeatures.insert(fid);
				}
			}
			first = true;
			std::string rows;
			char buf[512];
			for (const int fid : combatFeatures) {
				const Feature* ft = sim.GetFeature(fid);
				if (ft == nullptr) continue;
				std::snprintf(buf, sizeof buf, "%s[%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%.9g,%.9g]", first ? "" : ",", fid,
				              double(ft->health * 1024.0f), double(ft->pos.x), double(ft->pos.y), double(ft->pos.z),
				              double(ft->cs.speedX), double(ft->speedY), double(ft->cs.speedZ), int(ft->heading),
				              double(ft->reclaimLeft * 1048576.0f), double(ft->resources.metal));
				rows += buf;
				first = false;
			}
			if (!rows.empty()) std::fprintf(out, ",\"fh\":[%s]", rows.c_str());
			// "pj": every projectile after this frame. "pjs": the projectiles
			// as they stood at the start of this frame, after the gadgets'
			// GameFrame (which may move or redirect them: the D-gun's), written
			// only when that differs from the frame before's "pj". The oracle
			// widget samples there, so compare_traces.py puts a "pjs" in the
			// place of the row before's "pj".
			const auto projectileRows = [](const std::vector<Projectile>& all) {
				std::vector<const Projectile*> flying;
				for (const Projectile& p : all) flying.push_back(&p);
				std::sort(flying.begin(), flying.end(), [](const Projectile* a, const Projectile* b) { return a->id < b->id; });
				std::string text;
				char row[320];
				for (const Projectile* p : flying) {
					// (Projectile::weaponDef is the engine's weapon definition id, -1 for a piece)
					std::snprintf(row, sizeof row, "%s[%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d]", text.empty() ? "" : ",", p->id, p->weaponDef, double(p->pos.x),
					              double(p->pos.y), double(p->pos.z), double(p->speed.x), double(p->speed.y), double(p->speed.z), p->ownerId);
					text += row;
				}
				return text;
			};
			const std::string startRows = projectileRows(sim.FrameStartProjectiles());
			if (!widgetSample && startRows != lastProjectileRows) std::fprintf(out, ",\"pjs\":[%s]", startRows.c_str());
			lastProjectileRows = projectileRows(sim.Projectiles());
			if (!lastProjectileRows.empty()) std::fprintf(out, ",\"pj\":[%s]", lastProjectileRows.c_str());
		}
		if (queues) {
			// "cq": every scenario unit's move state, repeat state, queued order
			// ids and the front order's parameters
			std::fprintf(out, ",\"cq\":[");
			bool first = true;
			for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
				const Unit* u = sim.GetUnit(unitIdOfIndex[index]);
				if (u == nullptr || u->def->isFactory) continue;
				std::fprintf(out, "%s[%d,%d,%d,[", first ? "" : ",", int(index), u->moveState, int(u->cai.repeatOrders));
				for (size_t n = 0; n < u->queue.size(); ++n) std::fprintf(out, "%s%d", n ? "," : "", u->queue[n].id);
				std::fprintf(out, "],[");
				if (!u->queue.empty()) {
					const Command& qc = u->queue.front();
					for (int n = 0; n < qc.numParams; ++n) std::fprintf(out, "%s%.9g", n ? "," : "", double(qc.params[n]));
				}
				std::fprintf(out, "]]");
				first = false;
			}
			std::fprintf(out, "]");
		}
		if (factories) {
			// factory rows and the orders of the units they made, read where
			// the oracle reads them
			std::fprintf(out, ",\"fs\":[");
			bool first = true;
			auto factoryRow = [&](int key, const Unit* u) {
				if (u == nullptr || !u->def->isFactory) return;
				std::fprintf(out, "%s[%d,%d,%d,%d,[", first ? "" : ",", key, sim.GetUnitIsBuilding(u->id), int(sim.GetUnitRepeat(u->id)),
				             int(u->factory.newUnitCommands.size()));
				for (size_t n = 0; n < u->queue.size(); ++n) std::fprintf(out, "%s%d", n ? "," : "", u->queue[n].id);
				std::fprintf(out, "]]");
				first = false;
			};
			for (size_t index = 0; index < unitIdOfIndex.size(); ++index) factoryRow(int(index), sim.GetUnit(unitIdOfIndex[index]));
			for (size_t k = 0; k < createdIds.size(); ++k) factoryRow(1000 + int(k), sim.GetUnit(createdIds[k]));
			std::fprintf(out, "],\"po\":[");
			first = true;
			for (size_t k = 0; k < createdIds.size(); ++k) {
				const Unit* u = sim.GetUnit(createdIds[k]);
				if (u == nullptr || !u->IsMobile()) continue;
				std::fprintf(out, "%s[%d,%d,%d]", first ? "" : ",", 1000 + int(k), int(u->queue.size()), u->queue.empty() ? 0 : u->queue.front().id);
				first = false;
			}
			std::fprintf(out, "]");
			// "debugMove": the mover fields the engine exposes to Lua
			// (Spring.GetUnitMoveTypeData), for chasing a difference
			if (scenario.Bool("debugMove", false)) {
				std::fprintf(out, ",\"md\":[");
				first = true;
				for (size_t k = 0; k < createdIds.size(); ++k) {
					const Unit* u = sim.GetUnit(createdIds[k]);
					if (u == nullptr || u->moveDef == nullptr) continue;
					const GroundMover& m = u->mover;
					const char* progress = (m.progress == MoveProgress::Done) ? "done" : (m.progress == MoveProgress::Active) ? "active" : "failed";
					std::fprintf(out, "%s[%d,%.9g,%.9g,\"%s\",%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]", first ? "" : ",", 1000 + int(k),
					             double(m.wantedSpeed * float(GAME_SPEED)), double(m.currentSpeed * float(GAME_SPEED)), progress,
					             double(m.currWayPoint.x), double(m.currWayPoint.y), double(m.currWayPoint.z),
					             double(m.nextWayPoint.x), double(m.nextWayPoint.y), double(m.nextWayPoint.z), double(m.goalPos.x), double(m.goalPos.z));
					first = false;
				}
				std::fprintf(out, "]");
			}
		}
		// "av": aircraft (barsim_run_air.h)
		if (scenario.Has("air")) AirWriteRows(out, sim, unitIdOfIndex, createdIds);
		if (scenario.Has("transports")) TransportWriteRows(out, sim, unitIdOfIndex, createdIds);
		// "la", "lu", "lr", "lg", "le": line of sight (barsim_run_los.h)
		LosWriteRows(out, sim, losTrace, unitIdOfIndex);
		// "probe": a chunk run in the LuaRules state on every frame, its result
		// in "pr" (the oracle widget has the same key)
		if (luaHost != nullptr && scenario["probe"].IsString()) {
			std::string result;
			luaHost->RunString(scenario["probe"].string, result);
			std::string safe;
			for (const char ch : result) safe += (ch == '"' || ch == '\\' || static_cast<unsigned char>(ch) < 32) ? ' ' : ch;
			std::fprintf(out, ",\"pr\":\"%s\"", safe.c_str());
		}
		std::fprintf(out, "}\n");
	};
	FILE* luaMsgsOut = nullptr;
	if (!luaMsgsPath.empty() && luaHost != nullptr && luaHost->RunsUnsynced()) {
		luaMsgsOut = std::fopen(luaMsgsPath.c_str(), "wb");
		if (luaMsgsOut == nullptr) return Fail("cannot write " + luaMsgsPath);
	}
	double stepSeconds = 0.0;   // time inside Sim::Step, for --perf
	std::vector<std::pair<double, int>> stepTimes;   // the same per frame
#ifdef BARSIM_CROSSPLAY_LAN
	int watchedFrames = 0;
	std::string watchStop = "frames done";
	// (the runner in the binding: the reader learns of the match now, and is told
	// before the Sim goes, whichever way this ends)
	struct WatchEnd {
		bool told = false;
		std::string* why;
		~WatchEnd() { if (told && WatchHooks() != nullptr) WatchHooks()->Ended(*why); }
	} watchEnd{false, &watchStop};
	if (watch.on && WatchHooks() != nullptr) {
		WatchHooks()->Ready(sim, luaHost.get());
		watchEnd.told = true;
	}
#endif
#ifdef BARSIM_AI_HOST
	std::unique_ptr<aih::AiRunner> aiRunner;
	std::unique_ptr<std::ofstream> aiRecord;
	if (!skirmishAIs.empty()) {
		aiRunner = std::make_unique<aih::AiRunner>(sim);
		const std::string dataDir = DirName(defsPath);
		const Json& luaSpec = scenario["lua"];
		const std::string vfs = luaSpec.Has("vfs") ? Resolve(base, luaSpec.Str("vfs", "")) : dataDir + "/vfs";
		const char* home = std::getenv("HOME");
		for (const SkirmishAISpec& spec : skirmishAIs) {
			aih::AiLinkConfig c;
			c.hostExecutable = skirmishAIHost;
			c.library = spec.library;
			c.dataDir = spec.dataDir;
			c.vfsRoots = {vfs + "/game"};
			c.gameConstants = dataDir + "/lua/lua_constants.json";
			c.luaDefsDir = luaSpec.Has("defs") ? Resolve(base, luaSpec.Str("defs", "")) : dataDir + "/lua";
			c.writeDir = std::string(home != nullptr ? home : ".") + "/barsim-ai-data";
			c.skirmishAIId = int(&spec - skirmishAIs.data());
			c.team = spec.team;
			c.hostPlayer = 0;
			c.info = aih::ReadAiInfo(spec.dataDir + "/AIInfo.lua");
			c.defExport = skirmishAIDefs;
			c.setupScript = skirmishAIScript;
			for (const Json& t : luaSpec["teamSetup"].array) c.teamSides[t.Int("team", -1)] = t.Str("side", "");
			c.options = skirmishAIOptions;
			aiRunner->Add(c);
		}
		if (!hasNet) netReplay.players.push_back({0, true});   // the AIs' packets come from player 0
		if (!skirmishAIRecord.empty()) aiRecord = std::make_unique<std::ofstream>(skirmishAIRecord, std::ios::binary);
		aiRunner->Start();
	}
#endif
	// Command's fair opponent (AI-FAIR): "fairAI": [{"team": 1, "level": "easy", "factory": "vehicle", ...}]
	// and --fair-ai=TEAM[:LEVEL]; it plays through GiveOrder only (barsim/fair_ai.h)
	std::vector<std::unique_ptr<FairAI>> fairAIs;
	{
		auto addFairAI = [&](int team, const std::string& level, const Json* spec) {
			FairAISettings settings;
			if (!FairAISettings::ForLevel(level, settings)) return false;
			if (spec != nullptr) {
				settings.workers = spec->Int("workers", settings.workers);
				settings.extractors = spec->Int("extractors", settings.extractors);
				settings.defences = spec->Int("defences", settings.defences);
				settings.battlegroups = spec->Int("battlegroups", settings.battlegroups);
				settings.unitsPerGroup = spec->Int("unitsPerGroup", settings.unitsPerGroup);
				settings.scouts = spec->Int("scouts", settings.scouts);
				settings.factoryKind = spec->Str("factory", "bot") == "vehicle" ? 1 : 0;
			}
			settings.gaiaTeam = luaGaiaTeam;
			fairAIs.push_back(std::make_unique<FairAI>(team, settings));
			sim.AddComputerPlayer(fairAIs.back().get());
			return true;
		};
		for (const Json& spec : scenario["fairAI"].array) {
			if (!addFairAI(spec.Int("team", -1), spec.Str("level", "easy"), &spec)) return Fail("fairAI: unknown level " + spec.Str("level", ""));
		}
		for (const std::string& a : fairAIArgs) {
			const size_t colon = a.find(':');
			if (!addFairAI(std::atoi(a.substr(0, colon).c_str()), colon == std::string::npos ? "easy" : a.substr(colon + 1), nullptr)) return Fail("--fair-ai=TEAM[:LEVEL]: unknown level");
		}
	}
	// every team's side of the match (AI-FAIR reports)
	auto fairTeamLines = [&](const char* tag) {
		for (const int t : sim.TeamIds()) {
			if (t == luaGaiaTeam) continue;
			int units = 0, army = 0, structures = 0, builders = 0;
			for (const int id : sim.ActiveUnits()) {
				const Unit* u = sim.GetUnit(id);
				if (u == nullptr || u->team != t || u->isDead || u->beingBuilt) continue;
				++units;
				if (u->def->isBuilder && u->def->canMove) ++builders;
				else if (u->immobile) ++structures;
				else if (u->def->numWeapons > 0) ++army;
			}
			const Team* team = sim.GetTeam(t);
			std::fprintf(stderr, "%s frame=%d team=%d dead=%d units=%d army=%d structures=%d builders=%d metal=%.0f energy=%.0f metal_income=%.1f\n", tag, sim.Frame(), t,
			             int(team->isDead), units, army, structures, builders, double(team->res.metal), double(team->res.energy), double(team->resPrevIncome.metal));
		}
	};
	for (int f = 0; f < frames; ++f) {
#ifdef BARSIM_AI_HOST
		// what the AIs sent while the last frame was handled comes in before
		// this one, as packets do (CGame::ClientReadNet)
		// (what they sent while starting, before the first frame, comes in before
		// frame 1, as in the oracle's demos: the server's first frame is out by then)
		if (aiRunner != nullptr && sim.Frame() >= 0) {
			luaGameStart();
			for (const aih::AiNetPacket& p : aiRunner->TakePackets()) {
				const Json packet = aih::PacketJson(p);
				netReplay.Apply(sim, luaHost.get(), packet, luaGaiaTeam);
				if (aiRecord != nullptr) *aiRecord << "[" << (sim.Frame() + 1) << ", " << aih::PacketText(p) << "]\n";
			}
		}
#endif
#ifdef BARSIM_CROSSPLAY_LAN
		if (watch.on) {
			std::string why;
			if ((f == 0 && !watch.WaitStarted(netReplay, why)) || !watch.WaitFrame(f, netReplay, why)) { watchStop = why; break; }
			// Spend an advance credit only after this server frame has arrived.
			// A network wait can yield back to the viewer between calls to advance.
			if (WatchHooks() != nullptr && !WatchHooks()->Gate(true)) { watchStop = "stopped by the viewer"; break; }
		}
#endif
		for (const Json& order : orders) {
			if (order.Int("frame", -1) != f) continue;
			const std::string cmd = order.Str("cmd", "");
			Command c;
			if (cmd == "destroy") {
				const int index = order.Int("unit", -1);
				if (index < 0 || size_t(index) >= unitIdOfIndex.size() || !sim.KillUnit(unitIdOfIndex[size_t(index)], false, true)) ++rejected;
				continue;
			}
			if (cmd == "resign") {
				// {"cmd": "resign"}: the player becomes a spectator
				if (luaHost != nullptr) luaHost->PlayerResigned();
				continue;
			}
			if (cmd == "shareunit" || cmd == "shareres") {
				// NETMSG_SHARE: {"cmd": "shareunit", "team": t} gives the unit,
				// {"cmd": "shareres", "team": t, "res": "metal", "amount": a} resources
				const int index = order.Int("unit", -1);
				const Unit* giver = (index >= 0 && size_t(index) < unitIdOfIndex.size()) ? sim.GetUnit(unitIdOfIndex[size_t(index)]) : nullptr;
				const int toTeam = order.Int("team", 0);
				if (giver == nullptr) { ++rejected; continue; }
				if (cmd == "shareunit") {
					const int given = giver->id;
					if (!sim.ChangeUnitTeam(given, toTeam, false)) { ++rejected; continue; }
					// BAR's unit_cancel_orders_on_share, whose unsynced half
					// has the players' clients give these orders (they run
					// before the frame, as the recordings show)
					if (luaHost != nullptr) {
						std::vector<int> entries;
						if (const Unit* u = sim.GetUnit(given)) for (const Command& q : u->queue) if (q.id < 0) entries.push_back(-q.id);
						sim.GiveOrder(given, Command::Stop());
						if (const Unit* u = sim.GetUnit(given); u != nullptr && u->def->isFactory)
							for (const int def : entries) sim.GiveOrder(given, Command::Produce(def, OPT_RIGHT));
					}
					continue;
				}
				const bool metal = (order.Str("res", "metal") == "metal");
				const float amount = order.Float("amount", 0.0f);
				const float have = metal ? sim.GetTeam(giver->team)->res.metal : sim.GetTeam(giver->team)->res.energy;
				const float share = std::clamp(amount, 0.0f, have);
				if (luaHost != nullptr && !luaHost->AllowResourceTransfer(giver->team, toTeam, metal ? 'm' : 'e', share)) continue;
				sim.ShareTeamResource(giver->team, toTeam, metal ? 'm' : 'e', share);
				continue;
			}
			if (cmd == "halfhealth") {
				// BAR's cmd_dev_helpers "/luarules halfhealth": every unit's
				// health halved (Spring.SetUnitHealth)
				for (const int id : sim.UnitIds()) sim.SetUnitHealth(id, sim.GetUnit(id)->health / 2);
				continue;
			}
			if (cmd == "loadmissiles") {
				// "/luarules loadmissiles": every stockpile to max(5, queued)
				for (const int id : sim.UnitIds()) {
					int ready = 0, queued = 0;
					float progress = 0.0f;
					if (sim.GetUnitStockpile(id, ready, queued, progress)) sim.SetUnitStockpile(id, std::max(5, queued));
				}
				continue;
			}
			if (cmd == "reducewrecks") {
				// "/luarules reducewrecks": Spring.AddFeatureDamage(feature, its
				// health) for every corpse and heap (BAR's customParams.category;
				// here: every feature whose definition name ends in _dead or _heap)
				for (const int fid : sim.FeatureIds()) {
					const Feature* ft = sim.GetFeature(fid);
					if (ft == nullptr) continue;
					const std::string& name = ft->def->name;
					const bool wreck = name.size() > 5 && (name.compare(name.size() - 5, 5, "_dead") == 0 || name.compare(name.size() - 5, 5, "_heap") == 0);
					if (wreck) sim.AddFeatureDamage(fid, ft->health);
				}
				continue;
			}
			if (cmd == "cob") {
				// {"cmd": "cob", "fn": "MMStatus", "args": [1]}: calls a COB script
				// function by name, the way a BAR gadget does (Spring.CallCOBScript)
				const int index = order.Int("unit", -1);
				CUnitScript* script = (index >= 0 && size_t(index) < unitIdOfIndex.size()) ? sim.UnitScript(unitIdOfIndex[size_t(index)]) : nullptr;
				if (script == nullptr || !script->IsCob()) { ++rejected; continue; }
				CobArgs args = {{0}};
				const std::vector<Json>& list = order["args"].array;
				args[0] = int(std::min(list.size(), size_t(MAX_COB_ARGS)));
				for (int i = 0; i < args[0]; ++i) args[size_t(i) + 1] = int(list[size_t(i)].number);
				if (static_cast<CobInstance*>(script)->Call(order.Str("fn", ""), args) < 0) ++rejected;
				continue;
			}
			const int recipient = order.Has("unitCreated")
				? ((order.Int("unitCreated", -1) >= 0 && size_t(order.Int("unitCreated", -1)) < createdIds.size()) ? createdIds[size_t(order.Int("unitCreated", -1))] : -1)
				: ((order.Int("unit", -1) >= 0 && size_t(order.Int("unit", -1)) < unitIdOfIndex.size()) ? unitIdOfIndex[size_t(order.Int("unit", -1))] : -1);
			std::string orderError;
			if (!makeCommand(order, recipient, c, orderError)) return Fail("order: " + orderError);
			if (order.Has("unitCreated")) {
				const int k = order.Int("unitCreated", -1);
				if (k < 0 || size_t(k) >= createdIds.size() || !sim.GiveOrder(createdIds[size_t(k)], c)) ++rejected;
				continue;
			}
			const int unitIndex = order.Int("unit", -1);
			if (unitIndex < 0 || size_t(unitIndex) >= unitIdOfIndex.size() || 
			    // (BAR's unit_stockpile_limit takes a player's STOCKPILE order as a wish and refuses it)
			    (!sim.GiveOrder(unitIdOfIndex[size_t(unitIndex)], c) && c.id != CMD_STOCKPILE)) {
				++rejected;
				const Unit* u = (unitIndex >= 0 && size_t(unitIndex) < unitIdOfIndex.size()) ? sim.GetUnit(unitIdOfIndex[size_t(unitIndex)]) : nullptr;
				std::fprintf(stderr, "barsim_run: frame %d: unit %d (%s) refused order %d\n", f, unitIndex,
				             (u == nullptr) ? "gone" : (u->isDead ? "dead" : u->def->name.c_str()), c.id);
			}
		}

		// "windTrace": a recorded wind strength per frame, instead of own wind
		if (size_t(f) < scenario["windTrace"].array.size()) sim.ForceWindStrength(float(scenario["windTrace"].array[size_t(f)].number));

		// finish the previous frame's line with the routes as they are now
		if (f > 0 && !widgetSample) finishLine();

		// "syncedRng": the scenario's first frame begins where the engine's
		// stream was; from here on nothing sets it
		if (f == 0 && syncedRng.IsObject() && syncedRng.Has("start")) {
			const uint64_t start = uint64_t(syncedRng["start"].number);
			if (sim.SyncedRandomPosition() != start) {
				++rngResyncs;
				sim.SetSyncedRandomSeed(rngSeed, start);
			} else if (sim.SyncedRandomSeed() != rngSeed) {
				sim.SetSyncedRandomSeed(rngSeed, start);
			}
		}
		// "follow": true (for finding what draws): the stream is put where the
		// engine's was at the start of every listed frame, and each frame that
		// began elsewhere is reported
		if (f > 0 && syncedRng.Bool("follow", false)) {
			const auto at = rngAt.find(startFrame + f);
			if (at != rngAt.end() && sim.SyncedRandomPosition() != at->second) {
				std::fprintf(stderr, "barsim_run: rng: scenario frame %d began at %llu, the engine's at %llu\n", f - 1 + 1,
				             static_cast<unsigned long long>(sim.SyncedRandomPosition()), static_cast<unsigned long long>(at->second));
				sim.SetSyncedRandomSeed(rngSeed, at->second);
			}
		}
		if (hasNet) {
			luaGameStart();
			netReplay.Frame(sim, luaHost.get(), sim.Frame() + 1, luaGaiaTeam);
		}
		if (fuzz.on) {
			luaGameStart();
			fuzz.Frame(sim, luaHost.get());
		}
		const unsigned long long rngBefore = static_cast<unsigned long long>(sim.SyncedRandomPosition());
		// gadget:GameFrame of the frame about to be simulated
		frameGadgets.GameFrame(sim, sim.Frame() + 1);
		if (freshStart && spawnDropStandIn) spawnDropFrame(sim.Frame() + 1);   // (as the Godot binding's step)
		gadgets.CombatGameFrame(sim, sim.Frame() + 1);

		luaGameStart();   // (a scenario that starts at frame 0 without a replayed match start)
		// (the thread's processor time: what else the machine does is not in it)
		if (scale.on) {
			scale.Before(sim);
			sim.Step();
			scale.After(sim);
			for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) gadgets.OnUnitEvent(sim, ev);
			continue;
		}
		const double stepBegin = ThreadSeconds();
#ifdef BARSIM_CACHE_MODEL
		CacheModelStep(true);
#endif
		sim.Step();
#ifdef BARSIM_CACHE_MODEL
		CacheModelStep(false);
#endif
		const double stepTime = ThreadSeconds() - stepBegin;
#ifdef BARSIM_SYNC_WRITES
		if (syncAnswers.is_open()) {
			syncAnswers << sync_writes::AnswerFrame() << '\t' << std::hex << sync_writes::Answer() << std::dec << '\n';
			if (!syncAnswers) return Fail("could not write the per-frame sync answer");
		}
#endif
		stepSeconds += stepTime;
#ifdef BARSIM_AI_HOST
		if (aiRunner != nullptr) aiRunner->Update(sim.Frame());   // CGame::SimFrame: eoh->Update after the frame
#endif
#ifdef BARSIM_CROSSPLAY_LAN
		if (watch.on) {
			std::string why;
			watchedFrames = f + 1;
			if (!watch.FrameDone(sim.Frame(), sim, why)) { watchStop = why; f = frames - 1; }
			if (WatchHooks() != nullptr) WatchHooks()->Frame(sim.Frame(), watch.answered, watch.compared, watch.desyncFrame, watch.feed.FramesBegun() - 1, watch.serverDesyncFrame);
		}
#endif
		if (perf) stepTimes.emplace_back(stepTime, f);
		if (!fairAIs.empty() && sim.Frame() % 1800 == 0) fairTeamLines("BARSIM_FAIR_AI_AT");
		viewBench.Frame(sim);
		if (luaMsgsOut != nullptr) {
			for (const std::string& msg : luaHost->TakeUnsyncedMessages()) {
				std::fprintf(luaMsgsOut, "[%d, \"", sim.Frame());
				for (const char ch : msg) std::fprintf(luaMsgsOut, (ch >= 32 && ch < 127 && ch != '"' && ch != '\\') ? "%c" : "\\u%04x", unsigned(static_cast<unsigned char>(ch)));
				std::fprintf(luaMsgsOut, "\"]\n");
			}
		}
		AirDumpSmoothMesh(sim, scenario, argc >= 3 ? argv[2] : "", f);

		// Without "--sample=widget" the row is written now, after the frame, and
		// closed once the next frame's orders are given. With it all of the row
		// is read inside the next Step(), after the listener's GameFrame: the
		// very moment the oracle's widget reads its row, whatever BAR's gadgets
		// did in GameFrame included.
		// (--hash=1: the hash there was before, to compare with older traces)
		const unsigned long long hashAfter = static_cast<unsigned long long>(sim.StateHash(hashVersion));
		if (hashLog != nullptr) std::fprintf(hashLog, "%d %016llx %zu %d\n", f, static_cast<unsigned long long>(sim.StateHash(hashVersion == STATE_HASH_FNV ? STATE_HASH_VERSION : STATE_HASH_FNV)), luaHost ? luaHost->HeapBytes() : size_t(0), sim.StateHashFaults());
		auto writeRow = [&, f, rngBefore, hashAfter]() {
		// (so that a unit the last frame created has its row, as in the widget's)
		if (widgetSample && construction) collectEvents();

		// {"f": scenario frame, "hash": "...", "u": [[index in "units", defId, team, x, y, z, vx, vy, vz, heading, health, buildProgress], ...]}
		// "rng": the synced stream's position when the frame began; on the first
		// line also "rngResyncs", the times the replay of the frames before the
		// scenario found the stream elsewhere than the engine's
		std::fprintf(out, "{\"f\":%d,\"hash\":\"%016llx\",\"rng\":%llu,", f, hashAfter, rngBefore);
		if (f == 0 && syncedRng.IsObject()) std::fprintf(out, "\"rngResyncs\":%d,", rngResyncs);
		std::fprintf(out, "\"u\":[");
		bool first = true;
		for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
			const Unit* u = sim.GetUnit(unitIdOfIndex[index]);
			if (u == nullptr) continue;
			std::fprintf(out, "%s[%d,%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%.9g,%.9g]", first ? "" : ",",
			             int(index), u->def->id, u->team, double(u->pos.x), double(u->pos.y), double(u->pos.z),
			             double(u->speed.x), double(u->speed.y), double(u->speed.z), int(u->heading),
			             double(u->health), double(u->buildProgress));
			first = false;
		}
		// created units with a move class, as 1000 + creation order
		for (size_t k = 0; factories && k < createdIds.size(); ++k) {
			const Unit* u = sim.GetUnit(createdIds[k]);
			if (u == nullptr || !u->IsMobile()) continue;
			std::fprintf(out, "%s[%d,%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%.9g,%.9g]", first ? "" : ",",
			             1000 + int(k), u->def->id, u->team, double(u->pos.x), double(u->pos.y), double(u->pos.z),
			             double(u->speed.x), double(u->speed.y), double(u->speed.z), int(u->heading),
			             double(u->health), double(u->buildProgress));
			first = false;
		}
		std::fprintf(out, "]");
		if (!construction) {
			for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) {
				gadgets.OnUnitEvent(sim, ev);
#ifdef BARSIM_CROSSPLAY_LAN
				if (watch.on && WatchHooks() != nullptr) WatchHooks()->UnitEvent(ev);
#endif
			}
		}
		if (construction) {
			char buf[256];
			collectEvents();
			std::fprintf(out, ",\"nb\":[");
			first = true;
			for (size_t k = 0; k < createdIds.size(); ++k) {
				const Unit* u = sim.GetUnit(createdIds[k]);
				if (u == nullptr) continue;
				std::fprintf(out, "%s[%d,%d,%.9g,%.9g,%d,%.9g,%.9g,%.9g]", first ? "" : ",", int(k), u->id, double(u->health),
				             double(u->buildProgress * 1048576.0f), int(u->beingBuilt), double(u->pos.x), double(u->pos.y), double(u->pos.z));
				first = false;
			}
			std::fprintf(out, "]");
			std::string reclaim;
			for (const int id : sim.FeatureIds()) {
				const Feature* ft = sim.GetFeature(id);
				if (ft->reclaimLeft >= 1.0f) continue;
				std::snprintf(buf, sizeof buf, "%s[%d,%.9g,%.9g,%.9g]", reclaim.empty() ? "" : ",", id, double(ft->reclaimLeft * 1048576.0f),
				              double(ft->resources.metal), double(ft->resources.energy));
				reclaim += buf;
			}
			if (!reclaim.empty()) std::fprintf(out, ",\"fr\":[%s]", reclaim.c_str());
			std::string heights;
			for (size_t w = 0; w < heightWatch.size(); ++w) {
				HeightWatch& hw = heightWatch[w];
				const Map& mp = sim.GetMap();
				std::string row;
				for (int z = hw.z1; z <= hw.z2; ++z) {
					for (int x = hw.x1; x <= hw.x2; ++x) {
						std::snprintf(buf, sizeof buf, "%s%.9g", row.empty() ? "" : ",", double(mp.corner[size_t(z) * size_t(mp.mapx + 1) + size_t(x)]));
						row += buf;
					}
				}
				if (row == hw.last) continue;
				hw.last = row;
				std::snprintf(buf, sizeof buf, "%s[%d,[", heights.empty() ? "" : ",", int(w));
				heights += buf;
				heights += row;
				heights += "]]";
			}
			if (!heights.empty()) std::fprintf(out, ",\"hm\":[%s]", heights.c_str());
		}
		if (tracePieces) {
			// "pc": [[index in "units", [12 numbers per model piece: the rotation
			// rows and the position of its model-space matrix]], ...]
			std::fprintf(out, ",\"pc\":[");
			first = true;
			for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
				CUnitScript* script = sim.UnitScript(unitIdOfIndex[index]);
				if (script == nullptr) continue;
				std::fprintf(out, "%s[%d,[", first ? "" : ",", int(index));
				for (size_t p = 0; p < script->localModel.pieces.size(); ++p) {
					const float* m = script->localModel.GetModelSpaceMatrix(int(p));
					std::fprintf(out, "%s%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g", p ? "," : "",
					             double(m[0]), double(m[1]), double(m[2]), double(m[4]), double(m[5]), double(m[6]),
					             double(m[8]), double(m[9]), double(m[10]), double(m[12]), double(m[13]), double(m[14]));
				}
				std::fprintf(out, "]]");
				first = false;
			}
			std::fprintf(out, "]");
		}
		// "fes": feature changes a gadget's GameFrame made at the start of this
		// frame (a burning tree lighting its neighbour: gfx_tree_feller). The
		// oracle widget samples after the gadgets' GameFrame, so
		// compare_traces.py counts them to the frame before.
		if (!frameStartFeatureEvents.empty()) {
			std::fprintf(out, ",\"fes\":[%s]", frameStartFeatureEvents.c_str());
			frameStartFeatureEvents.clear();
		}
		if (sim.FeatureRevision() != featureRevision) {
			featureRevision = sim.FeatureRevision();
			std::string events;
			char buf[256];
			for (const int id : sim.FeatureIds()) {
				const Feature* ft = sim.GetFeature(id);
				const int state = int(ft->blocking) | (int(ft->collidable) << 1);
				const auto it = featureSeen.find(id);
				if (it == featureSeen.end()) {
					std::snprintf(buf, sizeof buf, "%s[%d,\"new\",\"%s\",%.9g,%.9g,%.9g,%d,%d]", events.empty() ? "" : ",", id,
					              ft->def->name.c_str(), double(ft->pos.x), double(ft->pos.y), double(ft->pos.z), state & 1, (state >> 1) & 1);
					events += buf;
				} else if (it->second != state) {
					std::snprintf(buf, sizeof buf, "%s[%d,\"state\",%d,%d]", events.empty() ? "" : ",", id, state & 1, (state >> 1) & 1);
					events += buf;
				}
				featureSeen[id] = state;
			}
			for (auto it = featureSeen.begin(); it != featureSeen.end();) {
				if (sim.GetFeature(it->first) == nullptr) {
					std::snprintf(buf, sizeof buf, "%s[%d,\"gone\"]", events.empty() ? "" : ",", it->first);
					events += buf;
					it = featureSeen.erase(it);
				} else {
					++it;
				}
			}
			if (!events.empty()) std::fprintf(out, ",\"fe\":[%s]", events.c_str());
		}
		};
		if (!widgetSample) {
			writeRow();
		} else {
			finishSampledRow = [&, writeRow]() { writeRow(); finishLine(); };
		}
	}
#ifdef BARSIM_CROSSPLAY_LAN
	if (watch.on) {
		if (watchedFrames > 0) finishLine();
		watch.Finish(watchStop);
	} else
#endif
	if (frames > 0 && !scale.on) {
		if (widgetSample && finishSampledRow) finishSampledRow(); else finishLine();
	}
	// --perf: how fast the simulation itself ran (Sim::Step only: no trace writing)
	if (perf && frames > 0 && !scale.on) {
		std::fprintf(stderr, "BARSIM_PERF frames=%d step_seconds=%.4f frames_per_second=%.0f ms_per_frame=%.4f\n", frames, stepSeconds,
		             double(frames) / std::max(stepSeconds, 1e-9), 1000.0 * stepSeconds / double(frames));
		// the slow frames, and every 1,000 frames' average
		std::vector<std::pair<double, int>> sorted = stepTimes;
		std::sort(sorted.begin(), sorted.end());
		const auto at = [&sorted](double q) { return 1000.0 * sorted[size_t(q * double(sorted.size() - 1))].first; };
		std::fprintf(stderr, "BARSIM_PERF_FRAMES p50=%.3f p95=%.3f p99=%.3f p999=%.3f max=%.3f ms (frame %d), over 10 ms: %d\n", at(0.5), at(0.95), at(0.99), at(0.999),
		             at(1.0), sorted.back().second, int(sorted.end() - std::lower_bound(sorted.begin(), sorted.end(), std::make_pair(0.010, 0))));
		if (std::getenv("BARSIM_PERF_SLOW") != nullptr) {
			for (const auto& [t, f] : stepTimes) if (t > 0.010) std::fprintf(stderr, "BARSIM_PERF_SLOW frame %d: %.3f ms\n", f, 1000.0 * t);
		}
		const char* blockEnv = std::getenv("BARSIM_PERF_BLOCK");
		const size_t block = (blockEnv != nullptr) ? size_t(std::max(1, std::atoi(blockEnv))) : 1000;
		for (size_t from = 0; from < stepTimes.size(); from += block) {
			double sum = 0.0, worst = 0.0;
			const size_t to = std::min(stepTimes.size(), from + block);
			for (size_t i = from; i < to; ++i) { sum += stepTimes[i].first; worst = std::max(worst, stepTimes[i].first); }
			std::fprintf(stderr, "BARSIM_PERF_BLOCK frames %d-%d: %.3f ms, worst %.3f\n", int(from), int(to - 1), 1000.0 * sum / double(to - from), 1000.0 * worst);
		}
	}
	viewBench.Report();
	fuzz.Report();
	scale.Report(sim);
#ifdef BARSIM_AI_HOST
	if (aiRunner != nullptr) {
		aiRunner->Stop(0);
		if (!hasNet) netReplay.Report();
	}
#endif
	if (luaHost != nullptr) {
		// what BAR's Lua asked of the host that it lacks, and what went wrong
		if (!luaReportPath.empty()) {
			std::ofstream report(luaReportPath);
			report << luaHost->ApiGapReport();
			report << "# gadgets loaded: " << luaHost->Gadgets().size() << "\n";
			for (const lua::GadgetStatus& g : luaHost->Gadgets()) report << "gadget\t" << g.file << "\t" << g.layer << "\t" << g.name << "\n";
			report << "# call-ins made\n";
			for (const auto& kv : luaHost->CallinCounts()) report << "callin\t" << kv.first << "\t" << kv.second << "\n";
			report << "# gadgets that failed while loading (left out): " << luaHost->LoadFailures().size() << "\n";
			for (const auto& f : luaHost->LoadFailures()) report << "loadfail\t" << f.first << "\t" << f.second << "\n";
			report << "# Lua errors: " << luaHost->Errors().size() << "\n";
			for (const std::string& e : luaHost->Errors()) report << "error\t" << e << "\n";
		}
		if (hasNet) netReplay.Report();
		if (luaMsgsOut != nullptr) std::fclose(luaMsgsOut);
		std::fprintf(stderr, "BARSIM_LUA gadgets=%d load_failures=%d errors=%d api_gaps=%d send_to_unsynced=%llu\n", int(luaHost->Gadgets().size()),
		             int(luaHost->LoadFailures().size()), int(luaHost->Errors().size()), int(luaHost->ApiGaps().size()),
		             static_cast<unsigned long long>(luaHost->SendToUnsyncedCount()));
		// LIM-1: the most one call used (in steps of 1,000 instructions), the heap's peak, the trips
		const lua::BudgetUse use = luaHost->GetBudgetUse();
		std::fprintf(stderr, "BARSIM_LUA_BUDGET calls=%llu max_call_instructions=%llu callin=%s frame=%d load_instructions=%llu heap_peak=%zu trips=%d\n",
		             static_cast<unsigned long long>(use.calls), static_cast<unsigned long long>(use.instructions), use.callin.c_str(), use.frame,
		             static_cast<unsigned long long>(use.loadInstructions), use.heapPeak, int(luaHost->BudgetTrips().size()));
		for (const lua::BudgetTrip& t : luaHost->BudgetTrips()) {
			std::fprintf(stderr, "BARSIM_LUA_BUDGET_TRIP frame=%d kind=%s callin=%s instructions=%llu heap=%zu where=%s gadget=%s unsynced=%d final_hash=%016llx\n", t.frame,
			             t.kind.c_str(), t.callin.c_str(), static_cast<unsigned long long>(t.instructions), t.heapBytes, t.where.c_str(), t.gadget.c_str(),
			             int(t.unsynced), static_cast<unsigned long long>(sim.StateHash()));
		}
	}
	// a check build (-DBARSIM_CHECK_SYSTEMS=ON): what each system changed, declared or not
	const std::string systemsCheck = sim.SystemsCheckReport();
	if (!systemsCheck.empty()) {
		std::fputs(systemsCheck.c_str(), stderr);
		std::fprintf(stderr, "BARSIM_SYSTEMS_CHECK undeclared=%d\n", sim.SystemsUndeclaredWrites());
	}
	if (out != stdout) std::fclose(out);
	if (tracePieces) {
		// what the scripts did that the sim cannot reproduce or answer yet
		const ScriptStats& stats = sim.Scripts().Stats();
		std::fprintf(stderr, "barsim_run: scripts: %zu COB instances, %llu opcodes, %llu random numbers drawn, %llu script errors, %llu Lua calls",
		             sim.Scripts().CobScriptCount(), static_cast<unsigned long long>(stats.opcodesRun), static_cast<unsigned long long>(stats.randCalls),
		             static_cast<unsigned long long>(stats.scriptErrors), static_cast<unsigned long long>(stats.events[ScriptEvent::LuaCall]));
		std::fprintf(stderr, "; unit values answered with a placeholder:");
		for (const auto& kv : stats.unimplementedGets) std::fprintf(stderr, " %d x%llu", kv.first, static_cast<unsigned long long>(kv.second));
		std::fprintf(stderr, "; only remembered on SET:");
		for (const auto& kv : stats.unimplementedSets) std::fprintf(stderr, " %d x%llu", kv.first, static_cast<unsigned long long>(kv.second));
		std::fprintf(stderr, "\n");
	}
	if (buildeeOrders.IsObject()) {
		std::fprintf(stderr, "barsim_run: buildeeOrders: %d recorded order position(s) used, %d asked for and not recorded\n", buildeeOrdersUsed, buildeeOrdersMissing);
	}
	// AI-FAIR: what each fair AI did, and every team's side of the match at the end
	if (!fairAIs.empty()) {
		for (const auto& ai : fairAIs) {
			const FairAI::Counters& c = ai->Stats();
			std::fprintf(stderr, "BARSIM_FAIR_AI %s thinks=%d build_orders=%d produce_orders=%d attack_orders=%d scout_orders=%d groups_launched=%d refused=%d\n",
			             ai->Describe().c_str(), c.thinks, c.buildOrders, c.produceOrders, c.attackOrders, c.scoutOrders, c.groupsLaunched, c.refusedOrders);
		}
		fairTeamLines("BARSIM_FAIR_AI_TEAM");
		const Sim::GameResult& r = sim.GetGameResult();
		std::string winners;
		for (const int a : r.winningAllyTeams) winners += (winners.empty() ? "" : ",") + std::to_string(a);
		std::fprintf(stderr, "BARSIM_FAIR_AI_RESULT over=%d frame=%d winners=%s last_frame=%d final_hash=%016llx\n", int(r.over), r.frame, winners.c_str(), sim.Frame(),
		             static_cast<unsigned long long>(sim.StateHash()));
	}
	if (rejected > 0) std::fprintf(stderr, "barsim_run: %d order(s) rejected\n", rejected);
	return rejected > 0 ? 2 : 0;
}
