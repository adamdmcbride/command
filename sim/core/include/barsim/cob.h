// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The COB unit-script virtual machine: Recoil's CCobFile (bytecode loader),
// CCobThread (one script thread: program counter, data and call stacks),
// CCobEngine (the scheduler: running, waiting and sleeping threads) and
// CCobInstance (one unit's script: static variables, callins by name).
// Names follow Recoil so the two can be read side by side.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "barsim/small_stack.h"
#include "barsim/unit_script.h"

namespace barsim {

// ---- CobDefines.h: indices for emit-sfx ------------------------------------
constexpr int SFX_VTOL = 0;
constexpr int SFX_WAKE = 2;
constexpr int SFX_WAKE_2 = 3;
constexpr int SFX_REVERSE_WAKE = 4;
constexpr int SFX_REVERSE_WAKE_2 = 5;
constexpr int SFX_WHITE_SMOKE = 257;
constexpr int SFX_BLACK_SMOKE = 258;
constexpr int SFX_BUBBLE = 259;
constexpr int SFX_CEG = 1024;
constexpr int SFX_FIRE_WEAPON = 2048;
constexpr int SFX_DETONATE_WEAPON = 4096;
constexpr int SFX_GLOBAL = 16384;

// ---- CobDefines.h: indices for set/get value --------------------------------
namespace cobval {
constexpr int ACTIVATION = 1;
constexpr int STANDINGMOVEORDERS = 2;
constexpr int STANDINGFIREORDERS = 3;
constexpr int HEALTH = 4;
constexpr int INBUILDSTANCE = 5;
constexpr int BUSY = 6;
constexpr int PIECE_XZ = 7;
constexpr int PIECE_Y = 8;
constexpr int UNIT_XZ = 9;
constexpr int UNIT_Y = 10;
constexpr int UNIT_HEIGHT = 11;
constexpr int XZ_ATAN = 12;
constexpr int XZ_HYPOT = 13;
constexpr int ATAN = 14;
constexpr int HYPOT = 15;
constexpr int GROUND_HEIGHT = 16;
constexpr int BUILD_PERCENT_LEFT = 17;
constexpr int YARD_OPEN = 18;
constexpr int BUGGER_OFF = 19;
constexpr int ARMORED = 20;
constexpr int IN_WATER = 28;
constexpr int CURRENT_SPEED = 29;
constexpr int VETERAN_LEVEL = 32;
constexpr int ON_ROAD = 34;
constexpr int MAX_ID = 70;
constexpr int MY_ID = 71;
constexpr int UNIT_TEAM = 72;
constexpr int UNIT_BUILD_PERCENT_LEFT = 73;
constexpr int UNIT_ALLIED = 74;
constexpr int MAX_SPEED = 75;
constexpr int CLOAKED = 76;
constexpr int WANT_CLOAK = 77;
constexpr int GROUND_WATER_HEIGHT = 78;
constexpr int UPRIGHT = 79;
constexpr int POW = 80;
constexpr int PRINT = 81;
constexpr int HEADING = 82;
constexpr int TARGET_ID = 83;
constexpr int LAST_ATTACKER_ID = 84;
constexpr int LOS_RADIUS = 85;
constexpr int AIR_LOS_RADIUS = 86;
constexpr int RADAR_RADIUS = 87;
constexpr int JAMMER_RADIUS = 88;
constexpr int SONAR_RADIUS = 89;
constexpr int SONAR_JAM_RADIUS = 90;
constexpr int SEISMIC_RADIUS = 91;
constexpr int DO_SEISMIC_PING = 92;
constexpr int CURRENT_FUEL = 93;
constexpr int TRANSPORT_ID = 94;
constexpr int SHIELD_POWER = 95;
constexpr int STEALTH = 96;
constexpr int CRASHING = 97;
constexpr int CHANGE_TARGET = 98;
constexpr int CEG_DAMAGE = 99;
constexpr int COB_ID = 100;
constexpr int PLAY_SOUND = 101;
constexpr int KILL_UNIT = 102;
constexpr int SET_WEAPON_UNIT_TARGET = 106;
constexpr int SET_WEAPON_GROUND_TARGET = 107;
constexpr int SONAR_STEALTH = 108;
constexpr int REVERSING = 109;
constexpr int LUA0 = 110;       // [LUA0 - LUA9]: results of the last lua_ call
constexpr int LUA9 = 119;
constexpr int FLANK_B_MODE = 120;
constexpr int FLANK_B_DIR = 121;
constexpr int FLANK_B_MOBILITY_ADD = 122;
constexpr int FLANK_B_MAX_DAMAGE = 123;
constexpr int FLANK_B_MIN_DAMAGE = 124;
constexpr int WEAPON_RELOADSTATE = 125;
constexpr int WEAPON_RELOADTIME = 126;
constexpr int WEAPON_ACCURACY = 127;
constexpr int WEAPON_SPRAY = 128;
constexpr int WEAPON_RANGE = 129;
constexpr int WEAPON_PROJECTILE_SPEED = 130;
constexpr int COB_MIN = 131;
constexpr int COB_MAX = 132;
constexpr int ABS = 133;
constexpr int GAME_FRAME = 134;
constexpr int KSIN = 135;
constexpr int KCOS = 136;
constexpr int KTAN = 137;
constexpr int SQRT = 138;
constexpr int PIECE_HEADING = 139;
constexpr int PIECE_PITCH = 140;
}  // namespace cobval

// explode flags (PieceProjectile.h)
constexpr int PF_Shatter = 1 << 0;
constexpr int PF_Explode = 1 << 1;
constexpr int PF_Fall = 1 << 2;
constexpr int PF_Smoke = 1 << 3;
constexpr int PF_Fire = 1 << 4;
constexpr int PF_NONE = 1 << 5;
constexpr int PF_NoCEGTrail = 1 << 6;
constexpr int PF_NoHeatCloud = 1 << 7;
constexpr int PF_Recursive = 1 << 14;

// ---- CobOpCodes.h ------------------------------------------------------------
namespace cobop {
constexpr int MOVE = 0x10001000;
constexpr int TURN = 0x10002000;
constexpr int SPIN = 0x10003000;
constexpr int STOP_SPIN = 0x10004000;
constexpr int SHOW = 0x10005000;
constexpr int HIDE = 0x10006000;
constexpr int CACHE = 0x10007000;
constexpr int DONT_CACHE = 0x10008000;
constexpr int MOVE_NOW = 0x1000B000;
constexpr int TURN_NOW = 0x1000C000;
constexpr int SHADE = 0x1000D000;
constexpr int DONT_SHADE = 0x1000E000;
constexpr int EMIT_SFX = 0x1000F000;
constexpr int SCALE = 0x100A0000;
constexpr int SCALE_NOW = 0x100A1000;
constexpr int WAIT_TURN = 0x10011000;
constexpr int WAIT_MOVE = 0x10012000;
constexpr int WAIT_SCALE = 0x100A2000;
constexpr int SLEEP = 0x10013000;
constexpr int PUSH_CONSTANT = 0x10021001;
constexpr int PUSH_LOCAL_VAR = 0x10021002;
constexpr int PUSH_STATIC = 0x10021004;
constexpr int CREATE_LOCAL_VAR = 0x10022000;
constexpr int POP_LOCAL_VAR = 0x10023002;
constexpr int POP_STATIC = 0x10023004;
constexpr int POP_STACK = 0x10024000;
constexpr int ADD = 0x10031000;
constexpr int SUB = 0x10032000;
constexpr int MUL = 0x10033000;
constexpr int DIV = 0x10034000;
constexpr int MOD = 0x10034001;
constexpr int BITWISE_AND = 0x10035000;
constexpr int BITWISE_OR = 0x10036000;
constexpr int BITWISE_XOR = 0x10037000;
constexpr int BITWISE_NOT = 0x10038000;
constexpr int RAND = 0x10041000;
constexpr int GET_UNIT_VALUE = 0x10042000;
constexpr int GET = 0x10043000;
constexpr int SET_LESS = 0x10051000;
constexpr int SET_LESS_OR_EQUAL = 0x10052000;
constexpr int SET_GREATER = 0x10053000;
constexpr int SET_GREATER_OR_EQUAL = 0x10054000;
constexpr int SET_EQUAL = 0x10055000;
constexpr int SET_NOT_EQUAL = 0x10056000;
constexpr int LOGICAL_AND = 0x10057000;
constexpr int LOGICAL_OR = 0x10058000;
constexpr int LOGICAL_XOR = 0x10059000;
constexpr int LOGICAL_NOT = 0x1005A000;
constexpr int START = 0x10061000;
constexpr int CALL = 0x10062000;        // converted when executed
constexpr int REAL_CALL = 0x10062001;
constexpr int LUA_CALL = 0x10062002;
constexpr int BATCH_LUA = 0x10062004;
constexpr int JUMP = 0x10064000;
constexpr int RETURN = 0x10065000;
constexpr int JUMP_NOT_EQUAL = 0x10066000;
constexpr int SIGNAL = 0x10067000;
constexpr int SET_SIGNAL_MASK = 0x10068000;
constexpr int EXPLODE = 0x10071000;
constexpr int PLAY_SOUND = 0x10072000;
constexpr int SET = 0x10082000;
constexpr int ATTACH = 0x10083000;
constexpr int DROP = 0x10084000;
constexpr int SIGNATURE_LUA = 0x10090000;
}  // namespace cobop

// ---- CobScriptNames.h ----------------------------------------------------------
// Mapped by CobFile at load so common callins are found by index.
enum {
	COBFN_Create,               // -
	COBFN_Destroy,              // -
	COBFN_StartMoving,          // in: reversing
	COBFN_StopMoving,           // -
	COBFN_Activate,             // -
	COBFN_Killed,               // in: recentDamage / maxHealth * 100, out: delayedWreckLevel
	COBFN_Deactivate,           // -
	COBFN_SetDirection,         // in: heading
	COBFN_SetSpeed,             // in: windStrength * 3000  OR  in: metalExtract * 500
	COBFN_RockUnit,             // in: 500 * rockDir.z, in: 500 * rockDir.x
	COBFN_HitByWeapon,          // in: 500 * hitDir.z, in: 500 * hitDir.x
	COBFN_MoveRate0,            // -
	COBFN_MoveRate1,            // -
	COBFN_MoveRate2,            // -
	COBFN_MoveRate3,
	COBFN_SetSFXOccupy,         // in: curTerrainType
	COBFN_HitByWeaponId,        // in: 500 * hitDir.z, 500 * hitDir.x, weapon def id, 100 * damage; returns 100 * weaponHitMod
	COBFN_QueryLandingPadCount, // out: landingPadCount (default 16)
	COBFN_QueryLandingPad,      // landingPadCount times (out: piecenum)
	COBFN_Falling,              // -
	COBFN_Landed,               // -
	COBFN_BeginTransport,       // in: unit->model->height*65536
	COBFN_QueryTransport,       // out: piecenum, in: unit->model->height*65536
	COBFN_TransportPickup,      // in: unit->id
	COBFN_StartUnload,          // -
	COBFN_EndTransport,         // -
	COBFN_TransportDrop,        // in: unit->id, in: PACKXZ(pos.x, pos.z)
	COBFN_SetMaxReloadTime,     // in: maxReloadTime
	COBFN_StartBuilding,        // BUILDER: in: h-heading, in: p-pitch; FACTORY: -
	COBFN_StopBuilding,         // -
	COBFN_QueryNanoPiece,       // out: piecenum
	COBFN_QueryBuildInfo,       // out: piecenum
	COBFN_Go,                   // -
	COBFN_Last,

	// this set of functions is repeated MAX_WEAPONS_PER_UNIT times
	COBFN_QueryPrimary = COBFN_Last, // out: piecenum
	COBFN_AimPrimary,                // in: heading - owner->heading, in: pitch
	COBFN_AimFromPrimary,            // out: piecenum
	COBFN_FirePrimary,               // -
	COBFN_EndBurst,                  // -
	COBFN_Shot,                      // in: 0
	COBFN_BlockShot,                 // in: targetUnit->id or 0, out: blockShot, in: haveUserTarget
	COBFN_TargetWeight,              // in: targetUnit->id or 0, out: targetWeight*65536

	COBFN_Weapon_Last,
	COBFN_Weapon_Funcs = COBFN_Weapon_Last - COBFN_Last,
	COBFN_NumUnitFuncs = COBFN_Last + (MAX_WEAPONS_PER_UNIT * COBFN_Weapon_Funcs),
};

// CCobUnitScriptNames
const std::string& CobScriptName(unsigned int num);             // COBFN_* -> name
int CobScriptNumber(std::string_view fname);                    // name (old naming scheme too) -> COBFN_*, -1 = none
const std::vector<std::pair<std::string, int>>& CobScriptMap(); // every known name, old scheme included

// (SPEED-3, P8d) The script translated once at load: from each place a thread
// can be at (a function's start, a jump's target, what follows an opcode that
// is left to the interpreter) a block of the opcodes after it, decoded, with
// their operands in place and what the block needs of the data stack (depth,
// room, local slots) worked out, so CobThread::Tick checks that once and then
// runs the block without the interpreter's per-opcode tests. Every opcode does
// what the interpreter's does to the thread (stack, statics, program counter,
// calls into the instance, in the same order); anything unusual (a division by
// 0, a stack too small, a callout that changed the thread) goes back to the
// interpreter at that opcode. SetCobTranslation(false) runs the interpreter only.
struct CobUop {
	uint8_t op = 0;
	int32_t at = 0;                         // the opcode's word
	int32_t next = 0;                       // the word after its operands
	int32_t a = 0, b = 0;                   // operands (resolved)
};
struct CobBlock {
	int32_t first = 0;                      // into CobProgram::uops
	int32_t minDepth = 0;                   // data stack size the block needs on entry
	int32_t maxGrowth = 0;                  // and room above it
	int32_t localMin = 0, localNeed = 0;    // locals: frame + localMin >= 0, size - frame > localNeed
	int32_t opcodeCost = 0;              // Source opcodes, before uop fusion.
	bool locals = false;
};
// Per-thread limits for a single Tick and for nested COB calls. These are
// Command safeguards. The reference VM can run indefinitely on malformed input.
constexpr uint64_t kCobTickOpBudget = 10'000'000;
constexpr size_t kCobMaxCallDepth = 1000;

struct CobProgram {
	std::vector<int32_t> blockAt;           // per word of code: a block starting there, -1 = none
	std::vector<CobBlock> blocks;
	std::vector<CobUop> uops;
	std::vector<int32_t> extra;             // operands of fused opcodes
};
void SetCobTranslation(bool on);
bool CobTranslation();

// ---- CCobFile ----------------------------------------------------------------------
class CobFile {
public:
	// Parses a .cob file image. Returns false with a reason when it is too
	// short or its tables point outside it.
	bool Load(std::string_view scriptName, std::string_view bytes, std::string& error);
	int GetFunctionId(std::string_view fname) const;

	int numStaticVars = 0;
	std::vector<int> code;                  // mutable: CALL is rewritten to REAL_CALL / LUA_CALL when first run
	// What the interpreter switches on, one entry per word of `code` (a word
	// that is an operand has one too; nothing looks at it there): the opcode's
	// number in cob.cpp's dense numbering. Rewritten together with `code`.
	std::vector<uint8_t> ops;
	// Per script: what "QueryX(piece) { piece = n; return 0; }" answers, and
	// most Query and AimFrom functions are just that (constantAnswer[f].first:
	// it is one; second: n). CobInstance::RealCall answers it without a thread.
	std::vector<std::pair<bool, int>> constantAnswer;
	std::vector<int> constantReturn;
	std::vector<std::string> scriptNames;
	std::vector<int> scriptOffsets;
	std::vector<int> scriptLengths;         // assumes the scripts are sorted by offset in the file
	std::vector<std::string> pieceNames;    // lower case
	std::array<int, COBFN_NumUnitFuncs> scriptIndex;
	std::vector<std::string> luaScripts;    // per script: the Lua function it stands for, "" = none
	std::map<std::string, int, std::less<>> scriptMap;
	std::string name;
	CobProgram program;                     // (P8d) see CobProgram
};

class CobInstance;

// ---- CCobThread --------------------------------------------------------------------
class CobThread {
public:
	enum State { Init, Sleep, Run, Dead, WaitTurn, WaitMove, WaitScale };
	enum CallbackType { CBNone, CBKilled, CBAimWeapon, CBAimShield };

	CobThread() = default;
	explicit CobThread(CobInstance* cobInst);
	CobThread(CobThread&& t) noexcept { *this = std::move(t); }
	CobThread& operator=(CobThread&& t) noexcept;
	CobThread(const CobThread&) = delete;
	CobThread& operator=(const CobThread&) = delete;
	~CobThread();

	// Returns false if this thread is dead and needs to be removed.
	bool Tick();
	// Sets the thread in motion; call once. With schedule = false the caller
	// ticks it.
	void Start(int functionId, int sigMask, const CobArgs& args, bool schedule);
	void Stop();

	void SetID(int threadID) { id = threadID; }
	void SetState(State s) { state = s; }
	void SetCallback(CallbackType cb, int cbp) { cbType = cb; cbParam = cbp; }
	void MakeGarbage() { cobInst = nullptr; cobFile = nullptr; }

	int CheckStack(unsigned int size, bool warn);
	void InitStack(unsigned int n, CobThread* t);
	void ShowError(const char* msg);
	void AnimFinished(CUnitScript::AnimType type, int piece, int axis);

	int GetID() const { return id; }
	int GetStackVal(int pos) const { return dataStack[size_t(pos)]; }
	int GetWakeTime() const { return wakeTime; }
	int GetRetCode() const { return retCode; }
	int GetSignalMask() const { return signalMask; }
	State GetState() const { return state; }
	const std::string& GetName() const;
	bool IsDead() const { return state == Dead; }

	void HashState(StateSink& sink) const;

	CobInstance* cobInst = nullptr;         // the script instance that owns this thread
	CobFile* cobFile = nullptr;

private:
	struct CallInfo {
		int functionId = -1;
		int returnAddr = -1;
		int stackTop = -1;
	};

	bool Reschedule(CUnitScript::AnimType type) const;
	void LuaCall();
	void DeferredCall();
	void PushDataStack(int v) { dataStack.push_back(v); }
	int PopDataStack() {
		if (dataStack.empty()) return 0;
		const int ret = dataStack.back();
		dataStack.pop_back();
		return ret;
	}
	int LocalFunctionID() const { return callStack.back().functionId; }
	int LocalReturnAddr() const { return callStack.back().returnAddr; }
	int LocalStackFrame() const { return callStack.back().stackTop; }
	bool GetLongPC(int& out);
	int RunTranslated(int32_t block, uint64_t& opcodes);

	int id = -1;
	int pc = 0;
	int wakeTime = 0;
	int paramCount = 0;
	int retCode = -1;
	int cbParam = 0;
	int signalMask = 0;
	int waitAxis = -1;
	int waitPiece = -1;
	int errorCounter = 100;
	int luaArgs[MAX_LUA_COB_ARGS] = {0};
	SmallStack<CallInfo, 4> callStack;
	SmallStack<int, 16> dataStack;
	State state = Init;
	CallbackType cbType = CBNone;

	friend class CobThreadTable;
};

// Every thread of every script instance, by id (Recoil keeps a hash map and
// never iterates it in synced code; only HashState does here, in id order). A
// thread keeps its address while it lives, and the memory of those that ended
// serves the next.
class CobThreadTable {
public:
	CobThread* Find(int id) const {
		if (cells_.empty()) return nullptr;
		for (size_t i = Home(id);; i = (i + 1) & (cells_.size() - 1)) {
			if (cells_[i].thread == nullptr) return nullptr;
			if (cells_[i].id == id) return cells_[i].thread;
		}
	}
	// the thread with that id, made when there is none
	CobThread& Get(int id);
	// Takes the thread out; then it ends (its callback runs) and its memory
	// is free again.
	void Erase(int id);
	void Clear();
	size_t Size() const { return count_; }
	std::vector<const CobThread*> InOrder() const;
	template <typename F> void ForEach(F&& f) const { for (const Cell& c : cells_) if (c.thread != nullptr) f(*c.thread); }

private:
	struct Cell { int id = -1; CobThread* thread = nullptr; };
	size_t Home(int id) const { return (size_t(uint32_t(id)) * 2654435769u >> 7) & (cells_.size() - 1); }
	std::vector<Cell> cells_;                       // open addressing, a power of two, at most half full
	size_t count_ = 0;
	std::vector<std::unique_ptr<CobThread>> pool_;
	std::vector<CobThread*> free_;
};

// ---- CCobEngine --------------------------------------------------------------------
// Schedules and runs COB threads.
class CobEngine {
public:
	explicit CobEngine(UnitScriptEngine* owner) : owner_(owner) {}

	void Init();
	void Tick(int deltaTime);
	void ShowScriptError(const std::string& msg);

	CobThread* GetThread(int threadID);
	bool RemoveThread(int threadID);
	int AddThread(CobThread&& thread);
	int GenThreadID() { return threadCounter_++; }
	void QueueAddThread(CobThread&& thread) { tickAddedThreads_.emplace_back(std::move(thread)); }
	void QueueRemoveThread(int threadID) { tickRemovedThreads_.push_back(threadID); }
	void ProcessQueuedThreads();
	void ScheduleThread(const CobThread* thread);

	int GetCurrTime() const { return currentTime_; }
	size_t ThreadCount() const { return threads_.Size(); }
	size_t SleepingCount() const { return sleepingThreadIDs_.size(); }
	UnitScriptEngine* Owner() { return owner_; }

	void HashState(StateSink& sink) const;

private:
	void TickThread(CobThread* thread);
	void WakeSleepingThreads();
	void TickRunningThreads();

	UnitScriptEngine* owner_;
	CobThreadTable threads_;
	std::vector<CobThread> tickAddedThreads_;       // spawned during Tick
	std::vector<int> tickRemovedThreads_;           // killed during Tick
	int tickingThreadID_ = -1;                      // the one TickThread is running
	std::vector<int> runningThreadIDs_;
	std::vector<int> waitingThreadIDs_;
	// (wake time, id), earliest first, lowest id first among equals: the order
	// Recoil's priority queue pops them in. A heap; equal entries are alike.
	std::vector<std::pair<int, int>> sleepingThreadIDs_;
	CobThread* curThread_ = nullptr;
	int currentTime_ = 0;
	int threadCounter_ = 0;
};

// ---- CCobInstance ------------------------------------------------------------------
class CobInstance : public CUnitScript {
public:
	CobInstance(UnitScriptEngine* engine, CobFile* cob, int unitId, const ModelDef* model);
	~CobInstance() override;

	bool IsCob() const override { return true; }
	const CobFile* GetFile() const { return cobFile; }
	bool HasFunction(int id) const;         // takes a COBFN_* constant
	bool HasBlockShot(int weaponNum) const override;
	bool HasTargetWeight(int weaponNum) const override;
	int GetFunctionId(std::string_view fname) const;   // raw function number, -1 = none

	// Call overloads; all end in RealCall. They return 0 when the function ran
	// to its end at once, 1 when it is still running as a thread (it slept or
	// waited), -1 when it does not exist. args[0] holds the argument count
	// going in; after a call that ended at once, args[0..count-1] hold what
	// the function left in its parameters (how Query* callins return pieces).
	int Call(std::string_view fname);
	int Call(std::string_view fname, int arg1);
	int Call(std::string_view fname, CobArgs& args);
	int Call(std::string_view fname, CobArgs& args, CobThread::CallbackType cb, int cbParam, int* retCode);
	int Call(int id);                       // these take a COBFN_* constant
	int Call(int id, int arg1);
	int Call(int id, CobArgs& args);
	int Call(int id, CobArgs& args, CobThread::CallbackType cb, int cbParam, int* retCode);
	int RawCall(int fn, CobArgs& args);     // raw function number

	void ThreadCallback(CobThread::CallbackType type, int retCode, int cbParam);
	void AddThreadID(int threadID) { threadIDs.push_back(threadID); }
	bool RemoveThreadID(int threadID);

	// used by CobThread; these translate COB units and axes
	void Signal(int signal);
	void PlayUnitSound(int snr, int attr);
	void Spin(int piece, int axis, int speed, int accel);
	void StopSpin(int piece, int axis, int decel);
	void Turn(int piece, int axis, int speed, int destination);
	void TurnNow(int piece, int axis, int destination);
	void Move(int piece, int axis, int speed, int destination);
	void MoveNow(int piece, int axis, int destination);
	void Scale(int piece, int speed, int destination);
	void ScaleNow(int piece, int destination);

	// callins
	void RawCall(int functionId) override;
	void Create() override;
	void Killed(float recentDamage, float maxHealth) override;
	void WindChanged(float heading, float speed) override;
	void ExtractionRateChanged(float speed) override;
	void RockUnit(const Vec3& rockDir) override;
	void HitByWeapon(const Vec3& hitDir, int weaponDefId, float& inoutDamage) override;
	void SetSFXOccupy(int curTerrainType) override;
	void QueryLandingPads(std::vector<int>& outPieces) override;
	void BeginTransport(float transporteeModelHeight) override;
	int QueryTransport(float transporteeModelHeight) override;
	void TransportPickup(int transporteeId) override;
	void TransportDrop(int transporteeId, const Vec3& pos) override;
	void StartBuilding(float heading, float pitch) override;
	int QueryNanoPiece() override;
	int QueryBuildInfo() override;
	void Destroy() override;
	void StartMoving(bool reversing) override;
	void StopMoving() override;
	void StartUnload() override;
	void EndTransport() override;
	void StartBuilding() override;
	void StopBuilding() override;
	void Falling() override;
	void Landed() override;
	void Activate() override;
	void Deactivate() override;
	void MoveRate(int curRate) override;
	void FireWeapon(int weaponNum) override;
	void EndBurst(int weaponNum) override;
	int QueryWeapon(int weaponNum) override;
	void AimWeapon(int weaponNum, float heading, float pitch) override;
	void AimShieldWeapon(int weaponNum) override;
	int AimFromWeapon(int weaponNum) override;
	void Shot(int weaponNum) override;
	bool BlockShot(int weaponNum, int targetUnitId, bool userTarget) override;
	float TargetWeight(int weaponNum, int targetUnitId) override;
	void AnimFinished(AnimType type, int piece, int axis) override;

	void HashState(StateSink& sink) const override;

	UnitScriptEngine* Engine() { return engine_; }
	using CUnitScript::Emit;
	void ShowScriptError(const std::string& msg) override;
	// counts and reports a script error (CobThread::ShowError ends here)
	void ReportError(const std::string& msg) { CUnitScript::ShowScriptError(msg); }

	CobFile* cobFile;
	std::vector<int> staticVars;
	std::vector<int> threadIDs;

private:
	void MapScriptToModelPieces();
	int RealCall(int functionId, CobArgs& args, CobThread::CallbackType cb, int cbParam, int* retCode);
};

}  // namespace barsim
