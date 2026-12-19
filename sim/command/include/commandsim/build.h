// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Construction state: what a builder is doing (Recoil's CBuilder), what its
// order logic remembers (CBuilderCAI / CMobileCAI), where something is to be
// built (BuildInfo), yardmap squares (YardmapStates) and the pool unit ids
// are drawn from (SimObjectIDPool, on Recoil's PCG32 generator). The functions
// that work on them are Sim members; see builder.cpp, builder_cai.cpp,
// build_placement.cpp, yardmap.cpp and terraform.cpp.
#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "commandsim/defs.h"
#include "commandsim/fmath.h"

namespace commandsim {

// Recoil's id space: MAX_UNITS ids, handed out in a shuffled order. A command
// names a feature as its id plus this number.
constexpr int RECOIL_MAX_UNITS = 32000;

constexpr int NUM_FACINGS = 4;          // 0 south (+Z), 1 east (+X), 2 north, 3 west
constexpr int BUILD_SQUARE_SIZE = SQUARE_SIZE * 2;
constexpr int TERRA_SMOOTHING_RADIUS = 3;
constexpr int BUGGER_OFF_TTL = 200;
constexpr int TARGET_LOST_TIMER = 4;
constexpr float COMMAND_CANCEL_DIST = 17.0f;
constexpr float MAX_USERGOAL_TOLERANCE_DIST = 100.0f;

// floor() for the magnitudes positions and angles have here
inline float BuildFloor(float v) {
	const float t = float(ToInt64(v));
	return (t > v) ? t - 1.0f : t;
}

// What one square of a structure's footprint is (SolidObjectDef.h).
enum YardmapStates : uint8_t {
	YARDMAP_OPEN         = 0,    // always free      (    walkable      buildable)
	YARDMAP_STACKABLE    = 1,    // can be built on top of YARDMAP_BLOCKED
	YARDMAP_GEOSTACKABLE = 2,    // can be built on top of YARDMAP_BLOCKED and needs GEO
	YARDMAP_YARD         = 4,    // walkable when yard is open
	YARDMAP_YARDINV      = 8,    // walkable when yard is closed
	YARDMAP_UNBUILDABLE  = 16,   // open for walk    (    walkable, not buildable)
	YARDMAP_BUILDONLY    = 32,   // open for build   (not walkable,     buildable)
	YARDMAP_EXITONLY     = 64,   // closed for walk into, closed for build
	YARDMAP_BLOCKED      = 0xFF & ~(YARDMAP_YARDINV | YARDMAP_EXITONLY | YARDMAP_UNBUILDABLE),

	// helpers
	YARDMAP_YARDBLOCKED  = (YARDMAP_YARD | YARDMAP_EXITONLY | YARDMAP_UNBUILDABLE),
	YARDMAP_YARDFREE     = 0xFF & ~(YARDMAP_YARD | YARDMAP_EXITONLY | YARDMAP_UNBUILDABLE),
	YARDMAP_GEO          = YARDMAP_BLOCKED,
};

// UnitDef::CreateYardMap: the definition's yardmap string as xsize * zsize
// states (empty when the definition has none).
std::vector<uint8_t> CreateYardMap(const std::string& yardMapStr, int xsize, int zsize);

// Per-square flags structures leave on the map (YardmapStatusEffectsMap).
enum YardmapSquareStates : uint8_t {
	YM_EXIT_ONLY      = 0x01,
	YM_BLOCK_BUILDING = 0x02,
};

// Lowest first: a build site is as bad as its worst square.
enum BuildSquareStatus {
	BUILDSQUARE_BLOCKED     = 0,
	BUILDSQUARE_OCCUPIED    = 1,
	BUILDSQUARE_RECLAIMABLE = 2,
	BUILDSQUARE_OPEN        = 3,
};

struct BuildInfo {
	const UnitDef* def = nullptr;
	Vec3 pos;
	int buildFacing = 0;

	int GetXSize() const { return ((buildFacing & 1) == 0) ? def->xsize : def->zsize; }
	int GetZSize() const { return ((buildFacing & 1) == 1) ? def->xsize : def->zsize; }
};

// CBuilder. Unit and feature references are ids (-1 = none).
struct BuilderState {
	// per frame (the definition's per-second values / GAME_SPEED)
	float buildSpeed = 0.0f;
	float repairSpeed = 0.0f;
	float reclaimSpeed = 0.0f;
	float resurrectSpeed = 0.0f;
	float captureSpeed = 0.0f;
	float terraformSpeed = 0.0f;
	float buildDistance = 16.0f;
	bool range3D = false;

	int curBuild = -1;
	int curReclaimUnit = -1;
	int curReclaimFeature = -1;
	bool reclaimingUnit = false;
	int helpTerraform = -1;
	int curResurrect = -1;              // feature id
	int curCapture = -1;
	int lastResurrected = 0;            // unit id
	bool restoring = false;             // terraformType == Terraform_Restore

	bool terraforming = false;
	float terraformHelp = 0.0f;
	float myTerraformLeft = 0.0f;
	int tx1 = 0, tx2 = 0, tz1 = 0, tz2 = 0;
	Vec3 terraformCenter;
	float terraformRadius = 0.0f;

	// NOT RECOIL: a unit whose script is Lua (which the sim cannot run) has no
	// script to set INBUILDSTANCE. For a builder this stand-in follows the one
	// piece Command's commander script (scripts/Units/ARMCOM_lus.lua) waits for,
	// the turn of its right upper arm about x, through every thread of that
	// script that turns it; see "Lua commander" in builder.cpp.
	bool luaStandIn = false;            // the unit's script is a Lua script
	struct LuaSleeper {
		int wake = 0;                   // script frame it wakes on
		int seq = 0;                    // order of the Sleep calls (later ones wake first)
		uint8_t kind = 0;               // 0 UnitSpeed, 1 walk, 2 Restore
		uint8_t stage = 0;              // walk: the keyframe it turns to next (1..12)
	};
	struct LuaArmScript {
		bool created = false;
		int clock = 0;                  // frames since script.Create
		int seq = 0;
		bool bMoving = false;           // the script's global
		float animSpeed = 4.0f;         // the script's global: frames per walk keyframe, from the unit's speed
		// the engine's turn animation of the arm (radians, radians per second)
		float armCur = 0.0f, armDest = 0.0f, armSpeed = 0.0f;
		bool armMoving = false;
		bool armWaited = false;         // a StartBuilding thread waits for it (WaitForTurn)
		std::vector<LuaSleeper> sleepers;
	};
	LuaArmScript lua;
	// (the earlier stand-in's fields; no longer used)
	int luaStanceFramesLeft = -1;
	float luaArmAngle = 24.693159f;
	int luaRestoreFramesLeft = -1;
};

// CCommandAI / CMobileCAI / CBuilderCAI members the order logic keeps.
struct CommandAIState {
	int inCommand = 0;                  // CMD_STOP = between orders
	int lastFinishCommand = -1;
	int targetLostTimer = TARGET_LOST_TIMER;
	bool repeatOrders = false;          // CMD_REPEAT: a finished order goes to the back of the queue
	// CCommandAI::orderTarget / targetDied: the unit an ATTACK order is on
	// (-1 = none), and whether it was deleted while the order ran
	int orderTarget = -1;
	bool targetDied = false;
	// CMobileCAI::lastIdleCheck / lastCloseInTry
	int lastIdleCheck = 0;
	int lastCloseInTry = -1;

	// CMobileCAI
	Vec3 lastUserGoal;                  // where the unit was when its last own order ended
	int lastBuggerOffTime = -BUGGER_OFF_TTL;
	Vec3 buggerOffPos{-1.0f, -1.0f, -1.0f};
	float buggerOffRadius = 0.0f;
	int buggerOffAttempts = 0;

	bool tempOrder = false;             // the front order was put there by a FIGHT order looking for work
	Vec3 commandPos1;                   // the line a FIGHT order walks: from here ...
	Vec3 commandPos2;                   // ... to here
	bool slowGuard = false;             // guarding at the guardee's speed
	int lastCommandFrame = -1;

	// CBuilderCAI
	int lastPC1 = -1;                   // frames a FIGHT order last found something to repair,
	int lastPC2 = -1;                   // resurrect,
	int lastPC3 = -1;                   // reclaim
	bool building = false;
	int buildDefId = 0;                 // BuildInfo of the order being executed
	Vec3 buildPos;
	int buildFacing = 0;
	int buildRetries = 0;
	int randomCounter = 0;
	// CMobileCAI::moveDir: which way round the unit circles a target it cannot
	// reach; drawn from the synced stream when the unit is created
	bool moveDir = false;

	// ids of the objects the queued orders name (a feature as id +
	// RECOIL_MAX_UNITS); when one dies its orders are dropped
	std::vector<int> commandDeathDependences;
};

// Recoil's synced random number generator (System/GlobalRNG.h, PCG32).
struct PCG32 {
	uint64_t val = 0;
	uint64_t seq = 0;

	static constexpr uint64_t def_seq = 0xda3e39cb94b95bdbULL;

	void seed(uint64_t initval, uint64_t initseq = def_seq);
	uint32_t next();
	uint32_t bnext(uint32_t bound);     // uniform in [0, bound)
};

// SimObjectIDPool: ids are handed out in the order of a permutation drawn at
// match start, not lowest-first. An id that is given back becomes available
// only once every other id has been used.
class SimObjectIDPool {
public:
	// Draws the permutation of [0, numIDs) the way Recoil does: two shuffles
	// driven by the synced generator.
	void Expand(uint32_t numIDs, PCG32& rng);
	void Clear();
	bool Initialized() const { return !poolIDs_.empty(); }

	uint32_t ExtractID();
	void ReserveID(uint32_t uid);
	void FreeID(uint32_t uid, bool delayed);
	bool HasID(uint32_t uid) const;
	bool IsEmpty() const { return freeIDs_.empty(); }

	uint64_t Hash() const;

private:
	void RecycleIDs();

	std::vector<uint32_t> poolIDs_;             // uid -> index
	std::map<uint32_t, uint32_t> freeIDs_;      // index -> uid, lowest index goes first
	std::map<uint32_t, uint32_t> tempIDs_;      // index -> uid, given back and waiting
};

}  // namespace commandsim
