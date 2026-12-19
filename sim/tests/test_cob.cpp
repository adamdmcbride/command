// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Tests for the COB unit-script engine (cob.h, unit_script.h, model_pieces.h).
// The first part assembles bytecode by hand and needs no BAR data. The last
// part runs BAR's real scripts and skips when sim/data.nosync has none
// (export them with sim/oracle/export_scripts.py).
// Run: build/barsim_cob_tests [data dir]
#include <cmath>
#include <cstdio>
#include <functional>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "barsim/cob.h"
#include "barsim/command_units.h"
#include "barsim/data_file.h"
#include "barsim/sim.h"

using namespace barsim;
using namespace barsim::cobop;

namespace {

int gChecks = 0;
int gFailures = 0;

#define CHECK(cond) \
	do { \
		++gChecks; \
		if (!(cond)) { ++gFailures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
	} while (0)

#define CHECK_EQ(a, b) \
	do { \
		++gChecks; \
		const long long _a = (long long)(a), _b = (long long)(b); \
		if (_a != _b) { ++gFailures; std::printf("FAIL %s:%d  %s = %lld, expected %lld\n", __FILE__, __LINE__, #a, _a, _b); } \
	} while (0)

#define CHECK_NEAR(a, b, tol) \
	do { \
		++gChecks; \
		const double _a = double(a), _b = double(b); \
		if (!(std::fabs(_a - _b) <= double(tol))) { \
			++gFailures; \
			std::printf("FAIL %s:%d  %s = %.7f, expected %.7f +- %g\n", __FILE__, __LINE__, #a, _a, _b, double(tol)); \
		} \
	} while (0)

// ---- a tiny COB assembler ---------------------------------------------------

struct Asm {
	struct Script { std::string name; std::vector<int> code; };
	std::vector<Script> scripts;
	std::vector<std::string> pieces;
	int numStaticVars = 0;

	// Adds a script; jump targets inside `code` are relative to the script's
	// first word and are fixed up when the file is built (see J()).
	int Add(const std::string& name, std::vector<int> code) {
		scripts.push_back({name, std::move(code)});
		return int(scripts.size()) - 1;
	}

	// Marks a jump operand: the word offset within the same script.
	static int J(int localOffset) { return 0x40000000 | localOffset; }

	std::string Build() const {
		std::vector<int> code;
		std::vector<int> offsets;
		for (const Script& s : scripts) {
			const int base = int(code.size());
			offsets.push_back(base);
			for (int w : s.code) {
				if ((w & 0xF0000000) == 0x40000000) w = base + (w & 0x0FFFFFFF);
				code.push_back(w);
			}
		}
		std::string out(13 * 4, '\0');
		auto put = [&](size_t at, int v) { for (int i = 0; i < 4; ++i) out[at + size_t(i)] = char((uint32_t(v) >> (8 * i)) & 0xff); };
		auto append = [&](int v) { const size_t at = out.size(); out.resize(at + 4); put(at, v); };
		auto appendStr = [&](const std::string& s) { const int at = int(out.size()); out += s; out.push_back('\0'); return at; };

		std::vector<int> nameOfs, pieceOfs;
		for (const Script& s : scripts) nameOfs.push_back(appendStr(s.name));
		for (const std::string& p : pieces) pieceOfs.push_back(appendStr(p));
		while (out.size() % 4) out.push_back('\0');

		const int codeIndexAt = int(out.size());
		for (int o : offsets) append(o);
		const int nameArrayAt = int(out.size());
		for (int o : nameOfs) append(o);
		const int pieceArrayAt = int(out.size());
		for (int o : pieceOfs) append(o);
		const int codeAt = int(out.size());
		for (int w : code) append(w);

		put(0, 4);                          // VersionSignature
		put(4, int(scripts.size()));
		put(8, int(pieces.size()));
		put(12, int(code.size()));          // TotalScriptLen
		put(16, numStaticVars);
		put(24, codeIndexAt);
		put(28, nameArrayAt);
		put(32, pieceArrayAt);
		put(36, codeAt);
		return out;
	}
};

// <degrees> and [elmos] as the COB compiler writes them
int Deg(double d) { return int(std::lround(d * 65536.0 / 360.0)); }
int Lin(double v) { return int(std::lround(v * 65536.0)); }

// a three-piece model: base -> arm -> hand, each child 10 above its parent
ModelDef TestModel() {
	ModelDef m;
	m.name = "objects3d/test.s3o";
	m.pieces.resize(3);
	m.pieces[0].name = "base"; m.pieces[0].parent = -1; m.pieces[0].offset = Vec3(0, 5, 0);
	m.pieces[1].name = "Arm";  m.pieces[1].parent = 0;  m.pieces[1].offset = Vec3(0, 10, 0);
	m.pieces[2].name = "hand"; m.pieces[2].parent = 1;  m.pieces[2].offset = Vec3(0, 10, 0);
	return m;
}

struct RecordingHost : UnitScriptHost {
	std::vector<ScriptEvent> events;
	ScriptUnitInfo info;
	bool haveUnit = true;
	int frame = 0;
	bool GetUnitInfo(int unitId, ScriptUnitInfo& out) const override {
		if (!haveUnit || unitId != 7) return false;
		out = info;
		return true;
	}
	int GetGameFrame() const override { return frame; }
	uint32_t RandInt(uint32_t n) override { return n == 0 ? 0 : 3 % n; }
	bool LuaCall(const std::string& name, int, int argCount, int* args) override {
		if (name != "Sum") return false;
		int sum = 0;
		for (int i = 0; i < argCount; ++i) sum += args[i];
		args[0] = 1;
		args[1] = sum;
		return true;
	}
	void OnScriptEvent(const ScriptEvent& e) override { events.push_back(e); }
	int Count(ScriptEvent::Type t) const { int n = 0; for (const ScriptEvent& e : events) n += (e.type == t); return n; }
};

// One engine with one unit (id 7) running the given script on the test model.
struct Rig {
	RecordingHost host;
	UnitScriptEngine engine;
	std::shared_ptr<ScriptLibrary> library = std::make_shared<ScriptLibrary>();
	CobInstance* inst = nullptr;

	explicit Rig(const Asm& a) {
		std::string error;
		CHECK(library->AddCobFile("scripts/test.cob", a.Build(), error));
		CHECK(library->AddModel(TestModel(), error));
		if (!error.empty()) std::printf("  %s\n", error.c_str());
		engine.Init(&host);
		engine.SetLibrary(library);
		CUnitScript* s = engine.CreateScript(7, "scripts/Test.COB", "test.s3o");
		CHECK(s != nullptr && s->IsCob());
		inst = static_cast<CobInstance*>(s);
	}
	void Tick(int n = 1) { for (int i = 0; i < n; ++i) engine.Tick(33); }
	int S(int i) const { return inst->staticVars[size_t(i)]; }
	uint64_t Hash() const {
		StateSink sink;
		engine.HashState(sink);
		return sink.Finish();
	}
};

// ---- tests ------------------------------------------------------------------

void TestLoader() {
	Asm a;
	a.pieces = {"Base", "ARM", "hand", "ghost"};
	a.numStaticVars = 3;
	a.Add("Create", {PUSH_CONSTANT, 0, RETURN});
	a.Add("Empty", {});
	a.Add("AimPrimary", {PUSH_CONSTANT, 1, RETURN});
	a.Add("QueryWeapon2", {PUSH_CONSTANT, 0, RETURN});
	a.Add("lua_Sum", {PUSH_CONSTANT, 0, RETURN});
	a.Add("Marked", {SIGNATURE_LUA});

	CobFile f;
	std::string error;
	CHECK(f.Load("scripts/test.cob", a.Build(), error));
	CHECK_EQ(f.scriptNames.size(), 6);
	CHECK_EQ(f.numStaticVars, 3);
	CHECK(f.pieceNames.size() == 4 && f.pieceNames[0] == "base" && f.pieceNames[1] == "arm");
	CHECK_EQ(f.scriptOffsets[2], 3);
	CHECK_EQ(f.scriptLengths[0], 3);
	CHECK_EQ(f.scriptLengths[1], 0);
	CHECK_EQ(f.scriptLengths[5], 1);
	CHECK_EQ(f.GetFunctionId("Create"), 0);
	CHECK_EQ(f.GetFunctionId("create"), -1);          // case sensitive, as in Recoil
	CHECK_EQ(f.scriptIndex[COBFN_Create], 0);
	CHECK_EQ(f.scriptIndex[COBFN_AimPrimary], 2);     // old naming scheme
	CHECK_EQ(f.scriptIndex[COBFN_QueryPrimary + COBFN_Weapon_Funcs], 3);
	CHECK_EQ(f.scriptIndex[COBFN_Killed], -1);
	CHECK(f.luaScripts[4] == "Sum" && f.luaScripts[5] == "Marked" && f.luaScripts[0].empty());

	// every callin name Recoil knows
	CHECK_EQ(COBFN_Last, 33);
	CHECK_EQ(COBFN_NumUnitFuncs, 33 + 32 * 8);
	CHECK(CobScriptName(COBFN_SetSFXOccupy) == "setSFXoccupy");
	CHECK(CobScriptName(COBFN_AimPrimary + COBFN_Weapon_Funcs * 31) == "AimWeapon32");
	CHECK_EQ(CobScriptNumber("QueryBuildInfo"), COBFN_QueryBuildInfo);
	CHECK_EQ(CobScriptNumber("FireTertiary"), COBFN_FirePrimary + COBFN_Weapon_Funcs * 2);
	CHECK_EQ(CobScriptNumber("Nope"), -1);

	// damaged files are refused, not read out of bounds
	const std::string image = a.Build();
	CobFile g;
	CHECK(!g.Load("x", image.substr(0, 40), error));
	std::string bad = image;
	bad[28] = char(0xff); bad[29] = char(0xff); bad[30] = char(0xff); bad[31] = 0x7f;
	CHECK(!g.Load("x", bad, error));
	// an empty script file loads and has no functions
	CHECK(g.Load("x", std::string(52, '\0'), error));
	CHECK(g.scriptNames.empty());
}

void TestArithmetic() {
	Asm a;
	a.numStaticVars = 16;
	a.pieces = {"base"};
	// each line leaves one value in a static variable
	a.Add("Calc", {
		PUSH_CONSTANT, 7, PUSH_CONSTANT, 5, ADD, PUSH_CONSTANT, 3, MUL, POP_STATIC, 0,          // (7+5)*3 = 36
		PUSH_CONSTANT, 20, PUSH_CONSTANT, 6, SUB, POP_STATIC, 1,                                // 14
		PUSH_CONSTANT, -17, PUSH_CONSTANT, 5, DIV, POP_STATIC, 2,                               // -3 (truncates)
		PUSH_CONSTANT, -17, PUSH_CONSTANT, 5, MOD, POP_STATIC, 3,                               // -2
		PUSH_CONSTANT, 9, PUSH_CONSTANT, 0, DIV, POP_STATIC, 4,                                 // 1000 "infinity"
		PUSH_CONSTANT, 9, PUSH_CONSTANT, 0, MOD, POP_STATIC, 5,                                 // 0
		PUSH_CONSTANT, 0xF0, PUSH_CONSTANT, 0x3C, BITWISE_AND, POP_STATIC, 6,                   // 0x30
		PUSH_CONSTANT, 0xF0, PUSH_CONSTANT, 0x3C, BITWISE_XOR, POP_STATIC, 7,                   // 0xCC
		PUSH_CONSTANT, 5, BITWISE_NOT, POP_STATIC, 8,                                           // -6
		PUSH_CONSTANT, 3, PUSH_CONSTANT, 4, SET_LESS, PUSH_CONSTANT, 4, PUSH_CONSTANT, 4, SET_GREATER_OR_EQUAL, ADD,
		PUSH_CONSTANT, 4, PUSH_CONSTANT, 3, SET_LESS_OR_EQUAL, ADD, POP_STATIC, 9,              // 1 + 1 + 0 = 2
		PUSH_CONSTANT, 2, PUSH_CONSTANT, 0, LOGICAL_AND, PUSH_CONSTANT, 2, PUSH_CONSTANT, 0, LOGICAL_OR, ADD,
		PUSH_CONSTANT, 2, PUSH_CONSTANT, 7, LOGICAL_XOR, ADD, PUSH_CONSTANT, 0, LOGICAL_NOT, ADD, POP_STATIC, 10,   // 0+1+0+1 = 2
		PUSH_CONSTANT, 10, PUSH_CONSTANT, 20, RAND, POP_STATIC, 11,                             // host draws 3 -> 13
		PUSH_CONSTANT, 5, PUSH_CONSTANT, 6, SET_EQUAL, PUSH_CONSTANT, 5, PUSH_CONSTANT, 6, SET_NOT_EQUAL,
		PUSH_CONSTANT, 2, MUL, ADD, POP_STATIC, 12,                                             // 0 + 1*2 = 2
		PUSH_CONSTANT, 0x7fffffff, PUSH_CONSTANT, 1, ADD, POP_STATIC, 13,                       // wraps
		PUSH_CONSTANT, 0, RETURN,
	});
	// sum of 1..n with a loop and two locals: Sum(n) { var i, s; ... static 14 = s }
	a.Add("Sum", {
		CREATE_LOCAL_VAR,                           // 0: n (parameter)
		CREATE_LOCAL_VAR,                           // 1: i
		CREATE_LOCAL_VAR,                           // 2: s
		PUSH_CONSTANT, 1, POP_LOCAL_VAR, 1,         // 3..6
		// 7: while (i <= n)
		PUSH_LOCAL_VAR, 1, PUSH_LOCAL_VAR, 0, SET_LESS_OR_EQUAL, JUMP_NOT_EQUAL, Asm::J(30),   // 7..13
		PUSH_LOCAL_VAR, 2, PUSH_LOCAL_VAR, 1, ADD, POP_LOCAL_VAR, 2,                           // 14..20
		PUSH_LOCAL_VAR, 1, PUSH_CONSTANT, 1, ADD, POP_LOCAL_VAR, 1,                            // 21..27
		JUMP, Asm::J(7),                                                                       // 28..29
		PUSH_LOCAL_VAR, 2, POP_STATIC, 14,                                                     // 30..33
		PUSH_LOCAL_VAR, 2, RETURN,
	});
	// Outer calls Sum(10) and then Empty (zero length: skipped)
	a.Add("Outer", {
		PUSH_CONSTANT, 10, CALL, 1, 1,
		CALL, 3, 0,
		PUSH_CONSTANT, 77, POP_STATIC, 15,
		PUSH_CONSTANT, 0, RETURN,
	});
	a.Add("Empty", {});

	Rig rig(a);
	CHECK_EQ(rig.inst->Call("Calc"), 0);
	CHECK_EQ(rig.S(0), 36); CHECK_EQ(rig.S(1), 14); CHECK_EQ(rig.S(2), -3); CHECK_EQ(rig.S(3), -2);
	CHECK_EQ(rig.S(4), 1000); CHECK_EQ(rig.S(5), 0); CHECK_EQ(rig.S(6), 0x30); CHECK_EQ(rig.S(7), 0xCC);
	CHECK_EQ(rig.S(8), -6); CHECK_EQ(rig.S(9), 2); CHECK_EQ(rig.S(10), 2); CHECK_EQ(rig.S(11), 13);
	CHECK_EQ(rig.S(12), 2); CHECK_EQ(rig.S(13), int(0x80000000u));
	CHECK_EQ(rig.engine.Stats().scriptErrors, 2);    // the two divisions by zero
	CHECK_EQ(rig.engine.Stats().randCalls, 1);

	CHECK_EQ(rig.inst->Call("Outer"), 0);
	CHECK_EQ(rig.S(14), 55);
	CHECK_EQ(rig.S(15), 77);
	// the CALL opcode was rewritten in place the first time it ran
	CHECK_EQ(rig.library->FindCobFile("scripts/test.cob")->code[size_t(rig.library->FindCobFile("scripts/test.cob")->scriptOffsets[2]) + 2], REAL_CALL);
	CHECK_EQ(rig.inst->Call("Missing"), -1);
	CHECK_EQ(rig.engine.Cob().ThreadCount(), 0);
}

void TestCallinsAndReturnValues() {
	Asm a;
	a.numStaticVars = 4;
	a.pieces = {"base", "arm", "hand"};
	// QueryBuildInfo(piecenum) { piecenum = hand; }
	a.Add("QueryBuildInfo", {CREATE_LOCAL_VAR, PUSH_CONSTANT, 2, POP_LOCAL_VAR, 0, PUSH_CONSTANT, 0, RETURN});
	// QueryNanoPiece(piecenum) { piecenum = arm; }
	a.Add("QueryNanoPiece", {CREATE_LOCAL_VAR, PUSH_CONSTANT, 1, POP_LOCAL_VAR, 0, PUSH_CONSTANT, 0, RETURN});
	// StartMoving(reversing) { static0 = 10 + reversing; }  (leaves nothing behind: no error)
	a.Add("StartMoving", {CREATE_LOCAL_VAR, PUSH_CONSTANT, 10, PUSH_LOCAL_VAR, 0, ADD, POP_STATIC, 0, PUSH_CONSTANT, 0, RETURN});
	a.Add("StopMoving", {PUSH_CONSTANT, 20, POP_STATIC, 0, PUSH_CONSTANT, 0, RETURN});
	// StartBuilding(heading, pitch) { static1 = heading; static2 = pitch; set INBUILDSTANCE to 1; }
	a.Add("StartBuilding", {
		CREATE_LOCAL_VAR, CREATE_LOCAL_VAR,
		PUSH_LOCAL_VAR, 0, POP_STATIC, 1, PUSH_LOCAL_VAR, 1, POP_STATIC, 2,
		PUSH_CONSTANT, cobval::INBUILDSTANCE, PUSH_CONSTANT, 1, SET,
		PUSH_CONSTANT, 0, RETURN});
	a.Add("StopBuilding", {PUSH_CONSTANT, cobval::INBUILDSTANCE, PUSH_CONSTANT, 0, SET, PUSH_CONSTANT, 0, RETURN});
	// Activate: opens the yard after a sleep, then asks units to move off and sets build stance
	a.Add("Activate", {
		PUSH_CONSTANT, 100, SLEEP,
		PUSH_CONSTANT, cobval::YARD_OPEN, PUSH_CONSTANT, 1, SET,
		PUSH_CONSTANT, cobval::BUGGER_OFF, PUSH_CONSTANT, 1, SET,
		PUSH_CONSTANT, cobval::INBUILDSTANCE, PUSH_CONSTANT, 1, SET,
		PUSH_CONSTANT, 0, RETURN});
	a.Add("Deactivate", {
		PUSH_CONSTANT, cobval::INBUILDSTANCE, PUSH_CONSTANT, 0, SET,
		PUSH_CONSTANT, cobval::YARD_OPEN, PUSH_CONSTANT, 0, SET,
		PUSH_CONSTANT, 0, RETURN});
	// Killed(severity, corpsetype) { corpsetype = 3; return corpsetype; } after a sleep
	a.Add("Killed", {CREATE_LOCAL_VAR, CREATE_LOCAL_VAR, PUSH_CONSTANT, 40, SLEEP, PUSH_LOCAL_VAR, 0, POP_STATIC, 3, PUSH_CONSTANT, 3, RETURN});
	a.Add("AimWeapon1", {CREATE_LOCAL_VAR, CREATE_LOCAL_VAR, PUSH_CONSTANT, 1, RETURN});
	a.Add("SetMaxReloadTime", {CREATE_LOCAL_VAR, PUSH_LOCAL_VAR, 0, POP_STATIC, 3, PUSH_CONSTANT, 0, RETURN});

	Rig rig(a);
	CUnitScript* s = rig.inst;
	CHECK(s->HasStartBuilding());
	CHECK(!s->HasRockUnit() && !s->HasSetSFXOccupy());
	CHECK_EQ(s->QueryBuildInfo(), 2);
	CHECK_EQ(s->QueryNanoPiece(), 1);
	// no such script: Recoil hands back the untouched argument array, whose
	// first entry is the argument count (1), not -1
	CHECK_EQ(s->QueryWeapon(0), 1);
	CHECK_EQ(s->AimFromWeapon(3), 1);

	s->maxReloadFrames = 45;
	s->Create();                              // no Create script; SetMaxReloadTime still runs
	CHECK_EQ(rig.S(3), 1500);

	s->StartMoving(true);
	CHECK_EQ(rig.S(0), 11);
	s->StopMoving();
	CHECK_EQ(rig.S(0), 20);
	CHECK_EQ(rig.engine.Stats().scriptErrors, 0);

	// builder: heading and pitch arrive as 16-bit angles
	CHECK(!s->InBuildStance());
	s->StartBuilding(PI * 0.5f, -PI * 0.25f);
	CHECK_EQ(rig.S(1), 16384);
	CHECK_EQ(rig.S(2), -8192);
	CHECK(s->InBuildStance());
	s->StopBuilding();
	CHECK(!s->InBuildStance());

	// factory: Activate runs as a thread; the stance appears when it gets there
	s->SetActivated(true);
	s->SetActivated(true);                    // no second callin
	CHECK(s->Activated());
	CHECK_EQ(rig.engine.Cob().ThreadCount(), 1);
	CHECK(!s->YardOpen() && !s->InBuildStance());
	rig.Tick(3);                              // time 99: still asleep (wakes when 100 < now)
	CHECK(!s->YardOpen());
	rig.Tick(1);
	CHECK(s->YardOpen() && s->InBuildStance());
	CHECK_EQ(s->State().buggerOffRequests, 1);
	CHECK_EQ(rig.host.Count(ScriptEvent::YardOpen), 1);
	CHECK_EQ(rig.host.Count(ScriptEvent::BuggerOff), 1);
	CHECK_EQ(rig.engine.Cob().ThreadCount(), 0);
	s->SetActivated(false);
	CHECK(!s->YardOpen() && !s->InBuildStance() && !s->Activated());

	// callbacks: Killed reports its return value when the thread ends
	s->Killed(50.0f, 200.0f);
	CHECK_EQ(rig.host.Count(ScriptEvent::KilledFinished), 0);
	rig.Tick(3);
	CHECK_EQ(rig.host.Count(ScriptEvent::KilledFinished), 1);
	CHECK_EQ(rig.host.events.back().a, 3);
	CHECK_EQ(rig.S(3), 25);
	// an aim script that returns at once still calls back; one that does not exist too
	s->AimWeapon(0, 0.0f, 0.0f);
	CHECK(rig.host.events.back().type == ScriptEvent::AimFinished && rig.host.events.back().b == 1);
	s->AimWeapon(1, 0.0f, 0.0f);
	CHECK(rig.host.events.back().type == ScriptEvent::AimFinished && rig.host.events.back().a == 1 && rig.host.events.back().b == 0);
}

// CCobInstance::RealCall: a thread the call kills with a signal reports first
// ("not aimed"), then the call's own answer
void TestReportOrder() {
	Asm c;
	c.numStaticVars = 1;
	c.pieces = {"base"};
	c.Add("AimWeapon1", {CREATE_LOCAL_VAR, CREATE_LOCAL_VAR,
		PUSH_CONSTANT, 1, SIGNAL,
		PUSH_CONSTANT, 1, SET_SIGNAL_MASK,
		PUSH_LOCAL_VAR, 0, JUMP_NOT_EQUAL, Asm::J(15),
		PUSH_CONSTANT, 10000, SLEEP,
		PUSH_CONSTANT, 1, RETURN});
	Rig two(c);
	two.inst->AimWeapon(0, 1.0f, 0.0f);
	CHECK_EQ(two.host.Count(ScriptEvent::AimFinished), 0);
	two.inst->AimWeapon(0, 0.0f, 0.0f);            // returns 1 at once
	CHECK_EQ(two.host.Count(ScriptEvent::AimFinished), 2);
	CHECK(two.host.events.size() >= 2 && two.host.events[two.host.events.size() - 2].b == 0 && two.host.events.back().b == 1);
}

// A thread killed from inside its own Tick (a switched unit's script does it:
// "set ACTIVATION to 0" in the thread that Deactivate signals). CCobInstance::
// RealCall ends in ProcessQueuedThreads, which erases signalled threads: the
// caller's memory went from under its Tick and a thread started by the same call
// could take it and be run on, a tick early. The caller has to end after the
// opcode, having reported at once, and what the call started waits for its turn.
struct SwitchingHost : RecordingHost {
	CobInstance* inst = nullptr;
	int aimsSeenAfterTheCall = -1;
	bool SetUnitValue(int, int val, int param) override {
		if (val != cobval::ACTIVATION || param != 0) return false;
		inst->Deactivate();
		aimsSeenAfterTheCall = Count(ScriptEvent::AimFinished);
		return true;
	}
};

void TestKilledInItsOwnTick() {
	// how it waits before it is ticked by the engine: asleep (0) or after a
	// turn (1: woken into the running list), and as an aim thread (2)
	for (int kind = 0; kind < 3; ++kind) {
		Asm a;
		a.numStaticVars = 6;
		a.pieces = {"base", "arm", "hand"};
		std::vector<int> go = {PUSH_CONSTANT, 256, SET_SIGNAL_MASK};
		if (kind == 2) go.insert(go.begin(), {CREATE_LOCAL_VAR, CREATE_LOCAL_VAR});
		if (kind == 1) go.insert(go.end(), {PUSH_CONSTANT, Deg(60), PUSH_CONSTANT, Deg(90), TURN, 1, 1, WAIT_TURN, 1, 1});
		else go.insert(go.end(), {PUSH_CONSTANT, 33, SLEEP});
		go.insert(go.end(), {
			PUSH_STATIC, 0, PUSH_CONSTANT, 1, ADD, POP_STATIC, 0,          // static0: got here
			PUSH_CONSTANT, cobval::ACTIVATION, PUSH_CONSTANT, 0, SET,
			PUSH_CONSTANT, 1, POP_STATIC, 1,                               // static1: ran on (never)
			PUSH_CONSTANT, 1, RETURN});
		a.Add(kind == 2 ? "AimWeapon1" : "Activate", go);
		a.Add("Deactivate", {
			PUSH_CONSTANT, 256, SIGNAL,
			START, 2, 0, START, 2, 0, START, 2, 0,
			PUSH_STATIC, 3, PUSH_CONSTANT, 1, ADD, POP_STATIC, 3,
			PUSH_CONSTANT, 0, RETURN});
		// 2: what the call starts
		a.Add("Close", {
			PUSH_STATIC, 2, PUSH_CONSTANT, 1, ADD, POP_STATIC, 2,
			PUSH_CONSTANT, 1000, SLEEP,
			PUSH_STATIC, 4, PUSH_CONSTANT, 1, ADD, POP_STATIC, 4,
			PUSH_CONSTANT, 0, RETURN});

		SwitchingHost host;
		UnitScriptEngine engine;
		auto library = std::make_shared<ScriptLibrary>();
		std::string error;
		CHECK(library->AddCobFile("scripts/test.cob", a.Build(), error));
		CHECK(library->AddModel(TestModel(), error));
		engine.Init(&host);
		engine.SetLibrary(library);
		CobInstance* inst = static_cast<CobInstance*>(engine.CreateScript(7, "scripts/Test.COB", "test.s3o"));
		host.inst = inst;
		auto S = [&](int i) { return inst->staticVars[size_t(i)]; };
		if (kind == 2) inst->AimWeapon(0, 1.0f, 0.0f);
		else inst->Activate();
		CHECK_EQ(S(0), 0);
		int ticks = 0;
		while (S(0) == 0 && ticks < 100) { engine.Tick(33); ++ticks; }
		CHECK_EQ(S(0), 1);
		CHECK_EQ(S(3), 1);                             // Deactivate ran, once
		CHECK_EQ(S(1), 0);                             // nothing after the opcode did
		CHECK_EQ(S(2), 0);                             // and what it started not in the same tick
		CHECK_EQ(engine.Cob().ThreadCount(), 3);       // the three of Close, the caller gone
		CHECK_EQ(inst->threadIDs.size(), 3);
		if (kind == 2) {
			CHECK_EQ(host.aimsSeenAfterTheCall, 1);    // reported when it was killed
			CHECK_EQ(host.Count(ScriptEvent::AimFinished), 1);
			CHECK(!host.events.empty());
			for (const ScriptEvent& e : host.events) if (e.type == ScriptEvent::AimFinished) CHECK_EQ(e.b, 0);
		}
		// (a caller woken from sleep runs after the running list was changed over)
		engine.Tick(33);
		CHECK_EQ(S(2), kind == 1 ? 3 : 0);
		engine.Tick(33);
		CHECK_EQ(S(2), 3);
		CHECK_EQ(S(4), 0);
		for (int i = 0; i < 40; ++i) engine.Tick(33);
		CHECK_EQ(S(2), 3);
		CHECK_EQ(S(4), 3);
		CHECK_EQ(S(1), 0);
		CHECK_EQ(engine.Cob().ThreadCount(), 0);
	}
}

void TestThreadsAndScheduling() {
	Asm a;
	a.numStaticVars = 8;
	a.pieces = {"base"};
	// 0: Create { start-script Loop(5); start-script Mark(); static0 = 1; sleep 33; static0 = 2; sleep 34; static0 = 3; }
	a.Add("Create", {
		PUSH_CONSTANT, 5, START, 1, 1,
		START, 2, 0,
		PUSH_CONSTANT, 1, POP_STATIC, 0,
		PUSH_CONSTANT, 33, SLEEP,
		PUSH_CONSTANT, 2, POP_STATIC, 0,
		PUSH_CONSTANT, 34, SLEEP,
		PUSH_CONSTANT, 3, POP_STATIC, 0,
		PUSH_CONSTANT, 0, RETURN});
	// 1: Loop(step) { set-signal-mask 4; while (1) { static1 = static1 + step; sleep 33; } }
	a.Add("Loop", {
		CREATE_LOCAL_VAR,
		PUSH_CONSTANT, 4, SET_SIGNAL_MASK,                                  // 1..3
		PUSH_STATIC, 1, PUSH_LOCAL_VAR, 0, ADD, POP_STATIC, 1,              // 4..10
		PUSH_CONSTANT, 33, SLEEP,                                           // 11..13
		JUMP, Asm::J(4)});
	// 2: Mark { static2 = static2 + 1; static3 = order stamp }
	a.Add("Mark", {PUSH_STATIC, 2, PUSH_CONSTANT, 1, ADD, POP_STATIC, 2, PUSH_CONSTANT, 0, RETURN});
	// 3: Kill { signal 4; }
	a.Add("Kill", {PUSH_CONSTANT, 4, SIGNAL, PUSH_CONSTANT, 0, RETURN});
	// 4: Chain { start-script Mark(); }  called from inside a running thread
	a.Add("Spawner", {PUSH_CONSTANT, 33, SLEEP, START, 2, 0, PUSH_CONSTANT, 0, RETURN});

	Rig rig(a);
	const uint64_t h0 = rig.Hash();
	rig.inst->Create();
	// Create ran up to its first sleep; the started threads have not run yet
	CHECK_EQ(rig.S(0), 1);
	CHECK_EQ(rig.S(1), 0);
	CHECK_EQ(rig.S(2), 0);
	CHECK_EQ(rig.engine.Cob().ThreadCount(), 3);
	CHECK(rig.Hash() != h0);

	// Threads started from a callin sit in the waiting list; the first tick
	// only promotes them (Recoil swaps the lists after running), the second
	// runs them. A sleep of 33 ms ends on the second tick too (33 < 66).
	rig.Tick();
	CHECK_EQ(rig.S(1), 0); CHECK_EQ(rig.S(2), 0); CHECK_EQ(rig.S(0), 1);
	rig.Tick();
	CHECK_EQ(rig.S(1), 5); CHECK_EQ(rig.S(2), 1); CHECK_EQ(rig.S(0), 2);
	// Create now sleeps 34 from time 66: wakes when 100 < now, at time 132
	rig.Tick();    // 99: the loop (asleep since 66 until 99) does not wake: 99 is not < 99
	CHECK_EQ(rig.S(1), 5); CHECK_EQ(rig.S(0), 2);
	rig.Tick();    // 132
	CHECK_EQ(rig.S(1), 10); CHECK_EQ(rig.S(0), 3);
	CHECK_EQ(rig.engine.Cob().ThreadCount(), 1);

	// the loop wakes every second tick from here (33 ms sleep, 33 ms ticks, strict comparison)
	rig.Tick(4);
	CHECK_EQ(rig.S(1), 20);

	// a signal kills the masked thread; nothing else changes afterwards
	rig.inst->Call("Kill");
	CHECK_EQ(rig.engine.Cob().ThreadCount(), 0);
	rig.Tick(6);
	CHECK_EQ(rig.S(1), 20);
	CHECK_EQ(rig.engine.Cob().SleepingCount(), 0);   // the stale sleeper entry was dropped

	// a thread started while sleepers are being woken runs two ticks later
	CHECK_EQ(rig.inst->Call("Spawner"), 1);
	rig.Tick(2);                                      // wakes at 66 > 33, starts Mark
	CHECK_EQ(rig.S(2), 1);
	rig.Tick();
	CHECK_EQ(rig.S(2), 1);
	rig.Tick();
	CHECK_EQ(rig.S(2), 2);

	// destroying the script removes its threads without callbacks
	rig.inst->Create();
	CHECK(rig.engine.Cob().ThreadCount() > 0);
	rig.engine.DestroyScript(7);
	CHECK_EQ(rig.engine.Cob().ThreadCount(), 0);
	CHECK_EQ(rig.engine.ScriptCount(), 0);
	rig.Tick(5);
	CHECK_EQ(rig.engine.Stats().scriptErrors, 0);
}

void TestAnimation() {
	Asm a;
	a.numStaticVars = 4;
	a.pieces = {"base", "arm", "hand"};
	// 0: Swing { turn arm to x-axis <90> speed <90>; wait-for-turn arm around x-axis; static0 = 1;
	//            move hand to y-axis [3] speed [6]; wait-for-move hand along y-axis; static0 = 2; }
	a.Add("Swing", {
		PUSH_CONSTANT, Deg(90), PUSH_CONSTANT, Deg(90), TURN, 1, 0,
		WAIT_TURN, 1, 0,
		PUSH_CONSTANT, 1, POP_STATIC, 0,
		PUSH_CONSTANT, Lin(6), PUSH_CONSTANT, Lin(3), MOVE, 2, 1,
		WAIT_MOVE, 2, 1,
		PUSH_CONSTANT, 2, POP_STATIC, 0,
		PUSH_CONSTANT, 0, RETURN});
	// 1: Now { turn base to y-axis <45> now; move arm to x-axis [2] now; hide hand; }
	a.Add("Now", {
		PUSH_CONSTANT, Deg(45), TURN_NOW, 0, 1,
		PUSH_CONSTANT, Lin(2), MOVE_NOW, 1, 0,
		HIDE, 2,
		PUSH_CONSTANT, 0, RETURN});
	// 2: SpinUp { spin base around y-axis speed <30> accelerate <3>; }
	a.Add("SpinUp", {PUSH_CONSTANT, Deg(3), PUSH_CONSTANT, Deg(30), SPIN, 0, 1, PUSH_CONSTANT, 0, RETURN});
	// 3: SpinDown { stop-spin base around y-axis decelerate <5>; }
	a.Add("SpinDown", {PUSH_CONSTANT, Deg(5), STOP_SPIN, 0, 1, PUSH_CONSTANT, 0, RETURN});
	// 4: Bad { turn piece 9 ... } an invalid piece is an error, not a crash
	a.Add("Bad", {PUSH_CONSTANT, 1, PUSH_CONSTANT, 1, TURN, 9, 0, SHOW, 9, PUSH_CONSTANT, 0, RETURN});
	// 5: Retarget { turn arm to x-axis <0> speed <180>; }
	a.Add("Retarget", {PUSH_CONSTANT, Deg(180), PUSH_CONSTANT, Deg(0), TURN, 1, 0, PUSH_CONSTANT, 0, RETURN});

	Rig rig(a);
	CobInstance* s = rig.inst;
	// script pieces map to model pieces by lower-case name
	CHECK(s->pieces.size() == 3 && s->pieces[0] == 0 && s->pieces[1] == 1 && s->pieces[2] == 2);
	// at rest: hand sits at base + 10 + 10
	Vec3 p = s->GetPiecePos(2);
	CHECK_NEAR(p.x, 0, 1e-6); CHECK_NEAR(p.y, 25, 1e-6); CHECK_NEAR(p.z, 0, 1e-6);

	CHECK_EQ(s->Call("Swing"), 1);
	CHECK(s->HaveAnimations());
	// <90>/s is 3 degrees per frame: 30 frames, or 31 when the float steps
	// fall just short (the last step snaps to the destination)
	const float step = (float(Deg(90)) * TAANG2RAD) / 30.0f;
	rig.Tick();
	CHECK(s->localModel.pieces[1].rot.x == step);
	int frames = 1;
	while (s->HaveAnimations() && frames < 40) { rig.Tick(); ++frames; }
	CHECK(frames == 30 || frames == 31);
	CHECK(s->localModel.pieces[1].rot.x == float(Deg(90)) * TAANG2RAD);
	CHECK_EQ(rig.S(0), 0);                    // the waiting thread was only rescheduled
	// arm pitched 90 degrees about x: the hand's offset (0,10,0) now lies along z
	p = s->GetPiecePos(2);
	CHECK_NEAR(p.y, 15, 1e-4);
	CHECK_NEAR(std::fabs(p.z), 10, 1e-4);
	rig.Tick();    // the rescheduled thread is promoted to running
	CHECK_EQ(rig.S(0), 0);
	rig.Tick();    // it runs and starts the move
	CHECK_EQ(rig.S(0), 1);
	// [6]/s is 0.2 per frame; [3] takes 15 frames (or 16)
	frames = 0;
	while (s->HaveAnimations() && frames < 40) { rig.Tick(); ++frames; }
	CHECK(frames == 15 || frames == 16);
	CHECK(s->localModel.pieces[2].pos.y == 13.0f);
	rig.Tick(2);
	CHECK_EQ(rig.S(0), 2);
	CHECK_EQ(rig.engine.Cob().ThreadCount(), 0);

	// immediate forms; x moves are mirrored (COB's x axis points the other way)
	s->Call("Now");
	CHECK(s->localModel.pieces[0].rot.y == float(Deg(45)) * TAANG2RAD);
	CHECK(s->localModel.pieces[1].pos.x == -2.0f);
	CHECK(!s->localModel.pieces[2].scriptSetVisible);
	// reads bring the cached transform up to date without a tick
	const float* m = s->GetPieceMatrix(0);
	CHECK(m != nullptr);
	CHECK_NEAR(m[0], std::cos(PI / 4), 1e-6);
	CHECK_NEAR(m[13], 5, 1e-6);

	// spin: speed builds up by <3> per frame to <30> per second, then holds
	s->Call("SpinUp");
	const float before = s->localModel.pieces[0].rot.y;
	rig.Tick();
	const float accel = float(Deg(3)) * TAANG2RAD;
	CHECK_NEAR(s->localModel.pieces[0].rot.y - before, accel / 30.0f, 1e-7);
	rig.Tick(20);
	const float r1 = s->localModel.pieces[0].rot.y;
	rig.Tick();
	CHECK_NEAR(s->localModel.pieces[0].rot.y - r1, (float(Deg(30)) * TAANG2RAD) / 30.0f, 1e-6);
	s->Call("SpinDown");
	rig.Tick(8);
	CHECK(!s->HaveAnimations());              // <30> down by <5> per frame: gone after six or seven frames

	// a new turn on the same piece and axis replaces the old one; a thread
	// waiting on it keeps waiting for the new one
	s->Call("Swing");                         // arm is already at <90>: finishes on the first tick
	s->Call("Retarget");
	rig.Tick(17);                             // 90 degrees back at 6 per frame
	CHECK(s->localModel.pieces[1].rot.x == 0.0f);

	const uint64_t errorsBefore = rig.engine.Stats().scriptErrors;
	s->Call("Bad");
	CHECK_EQ(rig.engine.Stats().scriptErrors, errorsBefore + 2);
}

// CPU-2 P8b: "turn p to axis <a> speed <s> / static" is run as one when it can be; the
// result must be that of the five opcodes one by one: for any divisor (-1, 0: the error),
// a static that is not there, and a jump into the middle of the five.
void TestFusedTurn() {
	for (const int divisor : {3, -1, 0, 7, -1000}) {
		for (const int staticIndex : {0, 9}) {
			auto build = [&](bool broken) {
				Asm a;
				a.numStaticVars = 2;
				a.pieces = {"base", "arm", "hand"};
				std::vector<int> gap = broken ? std::vector<int>{SHADE, 0} : std::vector<int>{};
				std::vector<int> go = {PUSH_CONSTANT, divisor, POP_STATIC, 0,
					PUSH_CONSTANT, Deg(900), PUSH_STATIC, staticIndex, DIV};
				go.insert(go.end(), gap.begin(), gap.end());
				for (int w : {PUSH_CONSTANT, Deg(30), TURN, 1, 0, PUSH_CONSTANT, 0, RETURN}) go.push_back(w);
				a.Add("Go", go);
				// Mid: into the five after their first push
				std::vector<int> mid = {PUSH_CONSTANT, divisor, POP_STATIC, 0, PUSH_CONSTANT, Deg(600), JUMP, Asm::J(10),
					PUSH_CONSTANT, Deg(90), PUSH_STATIC, staticIndex, DIV};
				mid.insert(mid.end(), gap.begin(), gap.end());
				for (int w : {PUSH_CONSTANT, Deg(45), TURN, 2, 2, PUSH_CONSTANT, 0, RETURN}) mid.push_back(w);
				a.Add("Mid", mid);
				return a;
			};
			Rig fused(build(false)), plain(build(true));
			for (const char* fn : {"Go", "Mid"}) {
				fused.inst->Call(fn); plain.inst->Call(fn);
			}
			bool same = true;
			for (int t = 0; t < 40; ++t) {
				fused.Tick(); plain.Tick();
				for (int piece = 0; piece < 3; ++piece) {
					const auto& f = fused.inst->localModel.pieces[size_t(piece)];
					const auto& q = plain.inst->localModel.pieces[size_t(piece)];
					same &= f.rot.x == q.rot.x && f.rot.y == q.rot.y && f.rot.z == q.rot.z;
				}
			}
			CHECK(same);
			CHECK_EQ(fused.engine.Stats().scriptErrors, plain.engine.Stats().scriptErrors);
			// the same opcodes counted, but for the two SHADEs of the broken copy
			CHECK_EQ(fused.engine.Stats().opcodesRun + 2, plain.engine.Stats().opcodesRun);
			CHECK_EQ(fused.S(0), plain.S(0));
		}
	}
}

// (P8d) The load-time translation against the interpreter on what is unusual:
// a stack that runs empty, a local out of range, a division by a static of 0,
// a stack that outgrows its inline room, a loop that sleeps, a jump out of the
// script, callouts. Both must leave the same state, statistics and errors.
void TestTranslation() {
	Asm a;
	a.numStaticVars = 8;
	a.pieces = {"base", "arm", "hand"};
	a.Add("Under", {POP_STACK, ADD, POP_STATIC, 0, PUSH_CONSTANT, 1, PUSH_CONSTANT, 2, SET_LESS, LOGICAL_NOT, JUMP_NOT_EQUAL, Asm::J(14),
		PUSH_CONSTANT, 5, PUSH_CONSTANT, 0, RETURN});
	a.Add("BadLocal", {CREATE_LOCAL_VAR, PUSH_CONSTANT, 4, POP_LOCAL_VAR, 3, PUSH_CONSTANT, 1, POP_STATIC, 1, PUSH_CONSTANT, 0, RETURN});
	a.Add("DivStatic", {PUSH_CONSTANT, 9, PUSH_STATIC, 5, DIV, POP_STATIC, 2, PUSH_CONSTANT, 9, PUSH_STATIC, 5, MOD, POP_STATIC, 6,
		PUSH_CONSTANT, 0, RETURN});
	std::vector<int> deep;
	for (int i = 0; i < 40; ++i) { deep.push_back(PUSH_CONSTANT); deep.push_back(i * 3 - 7); }
	for (int i = 0; i < 39; ++i) deep.push_back(i % 3 == 0 ? SUB : ADD);
	for (int w : {POP_STATIC, 4, PUSH_CONSTANT, 0, RETURN}) deep.push_back(w);
	a.Add("Deep", deep);
	// var i; while (i < 5) { i = i + 1; turn arm; sleep 33; wait-for-turn } static 3 = i
	a.Add("Loop", {CREATE_LOCAL_VAR,                                                              // 0
		PUSH_LOCAL_VAR, 0, PUSH_CONSTANT, 5, SET_LESS, JUMP_NOT_EQUAL, Asm::J(37),                   // 1..7
		PUSH_LOCAL_VAR, 0, PUSH_CONSTANT, 1, ADD, POP_LOCAL_VAR, 0,                                  // 8..14
		PUSH_CONSTANT, Deg(3000), PUSH_STATIC, 7, DIV, PUSH_CONSTANT, Deg(20), TURN, 1, 0,            // 15..24
		PUSH_CONSTANT, 33, SLEEP, WAIT_TURN, 1, 0, PUSH_CONSTANT, 1, GET_UNIT_VALUE, POP_STACK,       // 25..34
		JUMP, Asm::J(1),                                                                          // 35..36
		PUSH_LOCAL_VAR, 0, POP_STATIC, 3, PUSH_CONSTANT, 0, RETURN});                                // 37..
	a.Add("Away", {PUSH_CONSTANT, 1, JUMP, 99999});
	a.Add("Start", {PUSH_CONSTANT, 3, POP_STATIC, 7, START, 4, 0, START, 0, 0, START, 1, 0, START, 2, 0, START, 3, 0,
		START, 5, 0, PUSH_CONSTANT, 0, RETURN});

	auto run = [&](bool translated, std::vector<uint64_t>& hashes, std::vector<int>& statics, ScriptStats& stats) {
		SetCobTranslation(translated);
		Rig rig(a);
		CHECK(!rig.library->FindCobFile("scripts/test.cob")->program.blocks.empty());
		rig.inst->Call("Start");
		for (int t = 0; t < 30; ++t) { rig.Tick(); hashes.push_back(rig.Hash()); }
		rig.inst->Call("Away");
		rig.Tick();
		hashes.push_back(rig.Hash());
		for (int i = 0; i < 8; ++i) statics.push_back(rig.S(i));
		stats = rig.engine.Stats();
		SetCobTranslation(true);
	};
	std::vector<uint64_t> h1, h2;
	std::vector<int> s1, s2;
	ScriptStats st1, st2;
	run(true, h1, s1, st1);
	run(false, h2, s2, st2);
	CHECK(h1 == h2);
	CHECK(s1 == s2);
	CHECK_EQ(st1.opcodesRun, st2.opcodesRun);
	CHECK_EQ(st1.threadsStarted, st2.threadsStarted);
	CHECK_EQ(st1.scriptErrors, st2.scriptErrors);
	CHECK_EQ(st1.lastError == st2.lastError, 1);
	CHECK_EQ(s1[3], 5);                  // the loop ran to its end
	CHECK_EQ(s1[2], 1000);               // 9 / 0
	CHECK(st1.scriptErrors >= 4);        // the local, the division, the modulo, the jump away
}

void TestRunaway() {
	Asm a;
	a.numStaticVars = 2;
	a.pieces = {"base"};
	a.Add("Spin", {PUSH_STATIC, 0, PUSH_CONSTANT, 1, ADD, POP_STATIC, 0, JUMP, Asm::J(0)});   // 5 opcodes a round
	a.Add("Dive", {PUSH_STATIC, 1, PUSH_CONSTANT, 1, ADD, POP_STATIC, 1, CALL, 1, 0, PUSH_CONSTANT, 0, RETURN});
	a.Add("Fine", {PUSH_CONSTANT, 7, POP_STATIC, 0, PUSH_CONSTANT, 0, RETURN});
	auto run = [&](bool translated, std::vector<int>& out, ScriptStats& stats) {
		SetCobTranslation(translated);
		Rig rig(a);
		rig.inst->Call("Spin");
		rig.Tick(2);
		out.push_back(rig.S(0));
		const uint64_t spun = rig.engine.Stats().opcodesRun;
		rig.inst->Call("Dive");
		rig.Tick(2);
		out.push_back(rig.S(1));
		out.push_back(int(rig.engine.Stats().opcodesRun - spun));
		rig.inst->Call("Fine");
		out.push_back(rig.S(0));
		stats = rig.engine.Stats();
		SetCobTranslation(true);
	};
	std::vector<int> t, i;
	ScriptStats st, si;
	run(true, t, st);
	run(false, i, si);
	CHECK(t == i);
	CHECK_EQ(t[0], int(kCobTickOpBudget / 5));          // stopped before the opcode over the budget
	CHECK_EQ(t[1], int(kCobMaxCallDepth));               // one call short of the cap ran its body
	CHECK_EQ(t[3], 7);                                   // the script itself still works
	CHECK_EQ(st.opcodesRun, si.opcodesRun);
	CHECK_EQ(st.scriptErrors, si.scriptErrors);
	CHECK(st.scriptErrors >= 2);
}

// Two setup instructions, then a five-instruction turn and a jump.
// The last iteration has room for two pushes, not the turn or the jump.
void TestRunawayFusedBoundary() {
	Asm a;
	a.numStaticVars = 1;
	a.pieces = {"base", "arm", "hand"};
	a.Add("Twist", {PUSH_CONSTANT, 3, POP_STATIC, 0,
		PUSH_CONSTANT, Deg(900), PUSH_STATIC, 0, DIV, PUSH_CONSTANT, Deg(30), TURN, 1, 0,
		JUMP, Asm::J(4)});
	for (bool translated : {false, true}) {
		SetCobTranslation(translated);
		Rig rig(a);
		const auto before = rig.engine.Stats();
		rig.inst->Call("Twist");
		CHECK_EQ(rig.engine.Stats().opcodesRun - before.opcodesRun, kCobTickOpBudget);
		CHECK_EQ(rig.engine.Stats().scriptErrors - before.scriptErrors, 1);
	}
	SetCobTranslation(true);
}

void TestUnitValuesAndLua() {
	Asm a;
	a.numStaticVars = 12;
	a.pieces = {"base", "arm", "hand"};
	auto get = [](int val, int p1 = 0, int p2 = 0, int p3 = 0, int p4 = 0) {
		return std::vector<int>{PUSH_CONSTANT, val, PUSH_CONSTANT, p1, PUSH_CONSTANT, p2, PUSH_CONSTANT, p3, PUSH_CONSTANT, p4, GET};
	};
	std::vector<int> code;
	auto store = [&](std::vector<int> expr, int slot) {
		code.insert(code.end(), expr.begin(), expr.end());
		code.push_back(POP_STATIC); code.push_back(slot);
	};
	store(get(cobval::HEALTH), 0);
	store(get(cobval::PIECE_Y, 2), 1);
	store(get(cobval::PIECE_XZ, 2), 2);
	store(get(cobval::UNIT_XZ), 3);
	store(get(cobval::COB_MAX, -4, 9), 4);
	store(get(cobval::KSIN, 16384), 5);
	store(get(cobval::GAME_FRAME), 6);
	store(get(cobval::BUILD_PERCENT_LEFT), 7);
	store({PUSH_CONSTANT, cobval::MY_ID, GET_UNIT_VALUE}, 8);
	store(get(cobval::TARGET_ID, 1), 9);                 // no weapons yet: placeholder, counted
	store(get(cobval::HYPOT, 3, 4), 10);
	store(get(cobval::ATAN, 100, 100), 11);
	code.insert(code.end(), {PUSH_CONSTANT, 0, RETURN});
	a.Add("Read", code);
	// Lua: call-script lua_Sum(4, 5, 6); static0 = get LUA1; static1 = get LUA0;
	a.Add("CallLua", {
		PUSH_CONSTANT, 4, PUSH_CONSTANT, 5, PUSH_CONSTANT, 6, CALL, 2, 3,
		PUSH_CONSTANT, cobval::LUA0 + 1, GET_UNIT_VALUE, POP_STATIC, 0,
		PUSH_CONSTANT, cobval::LUA0, GET_UNIT_VALUE, POP_STATIC, 1,
		CALL, 3, 0,
		PUSH_CONSTANT, cobval::LUA0, GET_UNIT_VALUE, POP_STATIC, 2,
		PUSH_CONSTANT, 0, RETURN});
	a.Add("lua_Sum", {PUSH_CONSTANT, 0, RETURN});
	a.Add("lua_Missing", {PUSH_CONSTANT, 0, RETURN});
	a.Add("Effects", {
		PUSH_CONSTANT, 1024 + 2, EMIT_SFX, 2,
		PUSH_CONSTANT, PF_Shatter, EXPLODE, 1,
		PUSH_CONSTANT, cobval::MAX_SPEED, PUSH_CONSTANT, 65536, SET,
		PUSH_CONSTANT, cobval::ARMORED, PUSH_CONSTANT, 1, SET,
		PUSH_CONSTANT, 0, RETURN});

	Rig rig(a);
	rig.host.info.pos = Vec3(1000.0f, 50.0f, 2000.0f);
	rig.host.info.health = 150.0f; rig.host.info.maxHealth = 200.0f;
	rig.host.info.buildProgress = 0.25f;
	rig.host.frame = 1234;
	rig.inst->Call("Read");
	CHECK_EQ(rig.S(0), 75);
	CHECK_EQ(rig.S(1), int((50.0f + 25.0f) * 65536));
	CHECK_EQ(rig.S(2), PackXZ(1000.0f, 2000.0f));
	CHECK_EQ(UnpackX(rig.S(3)), 1000); CHECK_EQ(UnpackZ(rig.S(3)), 2000);
	CHECK_EQ(rig.S(4), 9);
	CHECK_EQ(rig.S(5), 1024);
	CHECK_EQ(rig.S(6), 1234);
	CHECK_EQ(rig.S(7), 75);
	CHECK_EQ(rig.S(8), 7);
	CHECK_EQ(rig.S(9), -1);
	CHECK_EQ(rig.S(10), 5);
	CHECK_EQ(rig.S(11), 8192);
	const ScriptStats& stats = rig.engine.Stats();
	CHECK_EQ(stats.unimplementedGets.size(), 1);
	CHECK(stats.unimplementedGets.count(cobval::TARGET_ID) == 1);

	// with a host that knows nothing every unit value is a counted placeholder
	rig.host.haveUnit = false;
	rig.inst->Call("Read");
	CHECK(stats.unimplementedGets.count(cobval::HEALTH) == 1);
	CHECK(stats.unimplementedGets.count(cobval::UNIT_XZ) == 1);
	rig.host.haveUnit = true;

	rig.inst->Call("CallLua");
	CHECK_EQ(rig.S(0), 15);
	CHECK_EQ(rig.S(1), 1);
	CHECK_EQ(rig.S(2), 0);                    // a Lua function nobody registered: status 0
	CHECK_EQ(rig.host.Count(ScriptEvent::LuaCall), 2);

	rig.inst->Call("Effects");
	CHECK_EQ(rig.host.Count(ScriptEvent::EmitSfx), 1);
	CHECK_EQ(rig.host.Count(ScriptEvent::Explode), 1);
	CHECK(rig.inst->State().armoredState);
	CHECK(stats.unimplementedSets.count(cobval::MAX_SPEED) == 1);
	CHECK_EQ(stats.scriptErrors, 0);
}

// A unit without script data, and one whose script names a piece the model lacks.
void TestNullScriptAndMissingPieces() {
	RecordingHost host;
	UnitScriptEngine engine;
	engine.Init(&host);
	CHECK(engine.CreateScript(3, "scripts/x.cob", "x.s3o") != nullptr);   // no library at all
	CHECK(!engine.GetScript(3)->IsCob());
	CUnitScript* n = engine.GetScript(3);
	n->Create(); n->StartMoving(false); n->StopMoving(); n->Activate();
	CHECK_EQ(n->QueryBuildInfo(), -1);
	CHECK_EQ(n->QueryNanoPiece(), -1);
	Vec3 p = n->GetPiecePos(0);
	CHECK(p.x == 0.0f && p.y == 0.0f && p.z == 0.0f);
	engine.Tick(33);

	Asm a;
	a.pieces = {"base", "nothere", "hand"};
	a.Add("Create", {PUSH_CONSTANT, Deg(10), PUSH_CONSTANT, Deg(10), TURN, 1, 0, PUSH_CONSTANT, 0, RETURN});
	auto lib = std::make_shared<ScriptLibrary>();
	std::string error;
	CHECK(lib->AddCobFile("scripts/a.cob", a.Build(), error));
	CHECK(lib->AddModel(TestModel(), error));
	engine.SetLibrary(lib);
	CUnitScript* s = engine.CreateScript(4, "scripts/a.cob", "objects3d/test.s3o");
	CHECK(s->IsCob());
	CHECK(s->pieces[0] == 0 && s->pieces[1] == -1 && s->pieces[2] == 2);
	CHECK_EQ(s->ModelToScript(1), -1);       // the model's "Arm" is not named by the script
	s->Create();
	CHECK_EQ(engine.Stats().scriptErrors, 1);
	CHECK(!s->HaveAnimations());
	// a Lua-scripted unit and an unknown model both get a null script
	CHECK(!engine.CreateScript(5, "scripts/units/thing.lua", "test.s3o")->IsCob());
	CHECK(!engine.CreateScript(6, "scripts/a.cob", "unknown.s3o")->IsCob());
	CHECK_EQ(engine.CobScriptCount(), 1);
}

const char* kDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [{"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true}],
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4,
     "turnInPlace": true, "turnInPlaceSpeedLimit": 1.0, "turnInPlaceAngleLimit": 90, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300,
     "scriptName": "scripts/Units/BOT.cob", "modelName": "Units/BOT.s3o", "maxWeaponReload": 1.5},
    {"id": 2, "name": "plain", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300}
  ]
})";

// The script engine inside the Sim: callins from the ground mover, the tick,
// the state hash, and a sim without script data behaving as before.
void TestSimHookup() {
	Asm a;
	a.numStaticVars = 4;
	a.pieces = {"base", "arm", "hand"};
	a.Add("Create", {PUSH_CONSTANT, 1, POP_STATIC, 0, PUSH_CONSTANT, 0, RETURN});
	a.Add("SetMaxReloadTime", {CREATE_LOCAL_VAR, PUSH_LOCAL_VAR, 0, POP_STATIC, 3, PUSH_CONSTANT, 0, RETURN});
	// StartMoving: counts, and swings the arm for as long as the unit moves
	a.Add("StartMoving", {
		CREATE_LOCAL_VAR,
		PUSH_STATIC, 1, PUSH_CONSTANT, 1, ADD, POP_STATIC, 1,
		PUSH_CONSTANT, 0, PUSH_CONSTANT, Deg(60), SPIN, 1, 0,   // accelerate 0: full speed at once
		PUSH_CONSTANT, 0, RETURN});
	a.Add("StopMoving", {
		PUSH_STATIC, 2, PUSH_CONSTANT, 1, ADD, POP_STATIC, 2,
		PUSH_CONSTANT, 0, STOP_SPIN, 1, 0,
		PUSH_CONSTANT, 0, RETURN});
	a.Add("QueryBuildInfo", {CREATE_LOCAL_VAR, PUSH_CONSTANT, 2, POP_LOCAL_VAR, 0, PUSH_CONSTANT, 0, RETURN});

	auto lib = std::make_shared<ScriptLibrary>();
	std::string error;
	CHECK(lib->AddCobFile("scripts/units/bot.cob", a.Build(), error));
	ModelDef model = TestModel();
	model.name = "objects3d/units/bot.s3o";
	CHECK(lib->AddModel(model, error));

	auto makeSim = [&](Sim& sim, bool withScripts) {
		DefTable defs;
		CHECK(defs.LoadJsonText(kDefs, error));
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), std::move(defs), error));
		if (withScripts) sim.SetScriptLibrary(lib);
	};

	Sim sim;
	makeSim(sim, true);
	const int id = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const int plain = sim.CreateUnit(2, 0, 400.0f, 200.0f, 0);
	CHECK(id >= 0 && plain >= 0);
	CUnitScript* s = sim.UnitScript(id);
	CHECK(s != nullptr && s->IsCob());
	CHECK(sim.UnitScript(plain) != nullptr && !sim.UnitScript(plain)->IsCob());
	const CobInstance* inst = static_cast<const CobInstance*>(s);
	CHECK_EQ(inst->staticVars[0], 1);            // Create ran
	CHECK_EQ(inst->staticVars[3], 1500);         // SetMaxReloadTime(1.5 s)

	// the build spot: the piece QueryBuildInfo names, in the world
	Vec3 world;
	CHECK(sim.GetUnitPieceWorldPos(id, s->QueryBuildInfo(), world));
	// (the unit's up vector is only nearly unit length, as in Recoil)
	CHECK_NEAR(world.x, 200, 1e-3); CHECK_NEAR(world.y, 5 + 25, 1e-3); CHECK_NEAR(world.z, 200, 1e-3);
	CHECK(!sim.GetUnitPieceWorldPos(id, 9, world));

	// a move order: StartMoving once when the unit gets going, StopMoving once when it stops
	CHECK(sim.GiveOrder(id, Command::Move(600.0f, 5.0f, 200.0f)));
	int framesMoving = 0;
	for (int f = 0; f < 600; ++f) {
		sim.Step();
		if (inst->staticVars[1] == 1 && inst->staticVars[2] == 0) {
			++framesMoving;
			CHECK(s->HaveAnimations());
		}
	}
	CHECK_EQ(inst->staticVars[1], 1);
	CHECK_EQ(inst->staticVars[2], 1);
	CHECK(framesMoving > 100);
	CHECK(!s->HaveAnimations());
	CHECK(sim.GetUnit(id)->pos.x > 590.0f);
	CHECK_EQ(sim.Scripts().Stats().scriptErrors, 0);

	// the same run again gives the same hash on every frame; a run without
	// script data moves the unit identically but hashes differently
	auto run = [&](bool withScripts, std::vector<uint64_t>& hashes, Vec3& endPos) {
		Sim other;
		makeSim(other, withScripts);
		const int uid = other.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		other.CreateUnit(2, 0, 400.0f, 200.0f, 0);
		other.GiveOrder(uid, Command::Move(600.0f, 5.0f, 200.0f));
		for (int f = 0; f < 300; ++f) { other.Step(); hashes.push_back(other.StateHash()); }
		endPos = other.GetUnit(uid)->pos;
		if (!withScripts) {
			CHECK(other.UnitScript(uid) == nullptr);
			CHECK_EQ(other.Scripts().ScriptCount(), 0);
		}
		// destroying the unit takes its script and threads with it
		CHECK(other.DestroyUnit(uid));
		CHECK(other.UnitScript(uid) == nullptr);
		other.Step();
	};
	std::vector<uint64_t> h1, h2, h3;
	Vec3 e1, e2, e3;
	run(true, h1, e1);
	run(true, h2, e2);
	run(false, h3, e3);
	CHECK(h1 == h2);
	CHECK(h1 != h3);
	CHECK(e1.x == e3.x && e1.y == e3.y && e1.z == e3.z);

	// AdvanceScripts ages the scripts without stepping the world
	Sim aged;
	makeSim(aged, true);
	const int aid = aged.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const uint64_t before = aged.StateHash();
	aged.AdvanceScripts(10);
	CHECK_EQ(aged.Frame(), -1);
	CHECK(aged.StateHash() != before);           // the script clock moved
	CHECK(aged.GetUnit(aid)->pos.x == 200.0f);
}

// ---- BAR's real scripts -------------------------------------------------------

// (as the game reads its data files: packed ones unpacked, barsim/data_file.h)
bool ReadFile(const std::string& path, std::string& out) {
	return barsim::ReadDataFile(path, out);
}

// The script index: which .cob scripts BAR's unit_script gadget replaces with
// a Lua script (NOT RECOIL bookkeeping for the stand-ins in the core).
void TestLuaShadowIndex() {
	ScriptLibrary lib;
	std::string error;
	CHECK(!lib.LoadScriptsIndexJsonText(R"({"schema": "other", "units": {}})", error));
	CHECK(!lib.LoadScriptsIndexJsonText(R"({"schema": "barsim.scripts_index.v1"})", error));
	CHECK(lib.LoadScriptsIndexJsonText(R"({"schema": "barsim.scripts_index.v1", "units": {
		"lab": {"script": "scripts/Units/LAB.cob", "model": "objects3d/units/lab.s3o", "luaScript": "scripts/units/lab.lua", "luaShadowsCob": true},
		"com": {"script": "scripts/units/com_lus.lua", "model": "objects3d/units/com.s3o", "luaScript": "scripts/units/com_lus.lua"},
		"bot": {"script": "scripts/units/bot.cob", "model": "objects3d/units/bot.s3o"}}})", error));
	CHECK_EQ(int(lib.LuaShadowCount()), 1);
	CHECK(lib.LuaShadow("scripts/units/lab.cob") != nullptr && *lib.LuaShadow("Scripts/Units/Lab.COB") == "scripts/units/lab.lua");
	CHECK(lib.LuaShadow("scripts/units/bot.cob") == nullptr && lib.LuaShadow("scripts/units/com_lus.lua") == nullptr);
	// an index written before the export recorded Lua scripts marks nothing
	ScriptLibrary old;
	CHECK(old.LoadScriptsIndexJsonText(R"({"schema": "barsim.scripts_index.v1", "units": {"lab": {"script": "scripts/units/lab.cob"}}})", error));
	CHECK_EQ(int(old.LuaShadowCount()), 0);
}

// NOT RECOIL: the stand-in for the two factories whose Lua script BAR runs in
// place of the .cob the sim runs (factory.cpp, UnitDef::scriptedFactory). Frames
// from a build order to the unit's creation, for a lab that was closed: the
// .cob script's own time without the script index, the Lua script's with it
// (97 and 52: what Recoil takes in the recordings fac_corlab and fac_coralab).
void TestLuaShadowedFactories(const DefTable& defs, const std::shared_ptr<ScriptLibrary>& lib, const std::string& dataDir) {
	std::string indexText, error;
	if (defs.FindByName("corlab") == nullptr || defs.FindByName("coralab") == nullptr || !ReadFile(dataDir + "/scripts_index.json", indexText)) {
		std::printf("BARSIM_COB_DATA_LUA_SHADOW_SKIPPED no corlab / coralab / scripts_index.json\n");
		return;
	}
	CHECK_EQ(int(lib->LuaShadowCount()), 0);

	struct Lab {
		Sim sim;
		int fac = -1;
		int unitDefId = 0;
	};
	auto makeLab = [&](Lab& lab, const char* factory, const char* unit) {
		DefTable copy = defs;
		CHECK(lab.sim.Init(Map::Flat(256, 256, 10.0f), std::move(copy), error));
		lab.sim.SetScriptLibrary(lib);
		lab.sim.SetFactoryUnblocking(true);
		lab.fac = lab.sim.CreateUnit(defs.FindByName(factory)->id, 0, 1000.0f, 1000.0f, 0);
		lab.unitDefId = defs.FindByName(unit)->id;
		CHECK(lab.fac >= 0);
		for (const char* what : {"ms", "es", "m", "e"}) CHECK(lab.sim.SetTeamResource(0, what, 100000.0f));
		for (int i = 0; i < 30; ++i) lab.sim.Step();
	};
	// frames from the order until the factory has started the unit: 0 when
	// that happens on the first frame simulated after the order
	auto orderAndCount = [&](Lab& lab) {
		const size_t before = lab.sim.UnitCount();
		CHECK(lab.sim.GiveOrder(lab.fac, Command::Produce(lab.unitDefId)));
		const int first = lab.sim.Frame() + 1;
		while (lab.sim.UnitCount() == before && lab.sim.Frame() < first + 400) lab.sim.Step();
		return lab.sim.Frame() - first;
	};
	auto firstUnit = [&](const char* factory, const char* unit) {
		Lab lab;
		makeLab(lab, factory, unit);
		return orderAndCount(lab);
	};

	const int corlabCob = firstUnit("corlab", "corak");
	const int coralabCob = firstUnit("coralab", "corfast");
	const int armlabCob = firstUnit("armlab", "armpw");

	CHECK(lib->LoadScriptsIndexJsonText(indexText, error));
	if (lib->LuaShadowCount() == 0) {
		std::printf("BARSIM_COB_DATA_LUA_SHADOW_SKIPPED scripts_index.json names no Lua scripts (re-run sim/oracle/export_scripts.py)\n");
		return;
	}
	CHECK(lib->LuaShadow(defs.FindByName("corlab")->scriptName) != nullptr);
	CHECK(lib->LuaShadow(defs.FindByName("coralab")->scriptName) != nullptr);
	CHECK(lib->LuaShadow(defs.FindByName("armlab")->scriptName) == nullptr);
	CHECK(lib->LuaShadow(defs.FindByName("corvp")->scriptName) == nullptr);

	const int corlabLua = firstUnit("corlab", "corak");
	const int coralabLua = firstUnit("coralab", "corfast");
	CHECK_EQ(corlabLua, 97);
	CHECK_EQ(coralabLua, 52);
	CHECK_EQ(firstUnit("armlab", "armpw"), armlabCob);       // a lab with a COB script only: unchanged
	CHECK(corlabCob != corlabLua && coralabCob != coralabLua);
	std::printf("BARSIM_COB_DATA lua-shadowed factories, frames from order to creation: corlab %d (its .cob alone: %d), coralab %d (its .cob alone: %d)\n",
		corlabLua, corlabCob, coralabLua, coralabCob);

	// Closing and re-opening. The factory deactivates after 210 idle frames;
	// the Lua script keeps its stance for another 151 (Sleep(5000)), so an
	// order within that time starts at once and a later one opens again.
	// (the doors back to -17, 14 crane ticks from 2 to 21, the sleep of 30)
	const int reopenExpected = 81;
	for (const int wait : {100, 200, 400}) {
		Lab lab;
		makeLab(lab, "corlab", "corak");
		CHECK_EQ(orderAndCount(lab), 97);
		const Unit* f = lab.sim.GetUnit(lab.fac);
		CHECK(f->factory.luaWaitsOnMoves && f->factory.luaInBuildStance && f->yardOpen);
		int frames = 0;
		while (f->yardOpen && frames < 3000) { lab.sim.Step(); ++frames; }
		CHECK(!f->yardOpen && f->factory.curBuild == -1 && f->factory.luaInBuildStance && f->factory.luaCloseFrame == lab.sim.Frame() + 151);
		for (int i = 0; i < wait; ++i) lab.sim.Step();
		const int again = orderAndCount(lab);
		if (wait >= 400) {
			CHECK_EQ(again, 95);                            // closed again: the cranes rest at 2, not at 0
		} else if (wait < 151) {
			CHECK(again <= 1);
			CHECK(f->factory.luaCloseFrame == -1 && f->factory.luaInBuildStance);
		} else {
			// 49 frames into close(): the cranes are back (28 ticks from where
			// StopBuilding parked them, at 20), the doors have been closing
			// for 21; opening again takes that much less than from closed
			std::printf("BARSIM_COB_DATA corlab re-opened %d frames into its close(): %d frames (95 from closed)\n", wait - 151, again);
			CHECK(again > 60 && again < 95);
			CHECK_EQ(again, reopenExpected);
		}
	}

	// the stand-in's state is part of the hash: same run, same hashes
	std::vector<uint64_t> h1, h2;
	for (std::vector<uint64_t>* hashes : {&h1, &h2}) {
		Lab lab;
		makeLab(lab, "corlab", "corak");
		CHECK(lab.sim.GiveOrder(lab.fac, Command::Produce(lab.unitDefId)));
		for (int i = 0; i < 150; ++i) { lab.sim.Step(); hashes->push_back(lab.sim.StateHash()); }
	}
	CHECK(h1 == h2);
	CHECK(h1.size() == 150 && h1[96] != h1[97]);

	// The Armada commander runs a Lua script: the stand-in follows the threads
	// of ARMCOM_lus.lua that turn its right upper arm (builder.cpp, "Lua
	// commander").
	if (const UnitDef* armcom = defs.FindByName("armcom"); armcom != nullptr && defs.FindByName("armsolar") != nullptr) {
		Sim sim;
		DefTable copy = defs;
		CHECK(sim.Init(Map::Flat(256, 256, 10.0f), std::move(copy), error));
		sim.SetScriptLibrary(lib);
		const int com = sim.CreateUnit(armcom->id, 0, 1000.0f, 1000.0f, 0);
		CHECK(com >= 0);
		for (const char* what : {"ms", "es", "m", "e"}) CHECK(sim.SetTeamResource(0, what, 100000.0f));
		const Unit* u = sim.GetUnit(com);
		const BuilderState::LuaArmScript& lua = u->builder.lua;
		const float deg = 180.0f / PI;
		CHECK(u->builder.arm != nullptr && lua.created);
		// script.Create: UnitSpeed has set animSpeed for a standing unit and
		// sleeps 3 frames; StopWalking turns the arm to 24.69 degrees at 39.6
		// a second, 19 ticks
		CHECK(lua.animSpeed == 8.0f && lua.sleepers.size() == 1 && lua.sleepers[0].kind == 0 && lua.sleepers[0].wake == 3);
		CHECK(lua.armMoving && !lua.armWaited);
		for (int i = 0; i < 18; ++i) sim.Step();
		CHECK(lua.armMoving);
		sim.Step();
		CHECK(!lua.armMoving);
		CHECK_NEAR(lua.armCur * deg, 24.693159f, 1e-3f);
		CHECK(!sim.UnitScript(com)->InBuildStance());

		// a build in reach: StartBuilding turns the arm to -55 degrees at 390 a
		// second (79.7 degrees: 7 ticks) and the thread that waits for the turn
		// sets INBUILDSTANCE
		CHECK(sim.GiveOrder(com, Command::Build(defs.FindByName("armsolar")->id, 1120.0f, 10.0f, 1000.0f, 0)));
		int frames = 0;
		while (!lua.armWaited && frames < 40) { sim.Step(); ++frames; }
		CHECK(lua.armWaited && frames < 40);
		// (the step on which StartBuilding was called has ticked the arm once)
		for (int i = 0; i < 5; ++i) { sim.Step(); CHECK(!sim.UnitScript(com)->InBuildStance()); }
		sim.Step();
		CHECK(sim.UnitScript(com)->InBuildStance() && !lua.armMoving && !lua.armWaited);
		// -55 degrees less the pitch to the site (about -10 here), kept in [0, 360)
		CHECK(lua.armCur * deg > 300.0f && lua.armCur * deg < 325.0f);
		const size_t before = sim.UnitCount();
		for (int i = 0; i < 20 && sim.UnitCount() == before; ++i) sim.Step();
		CHECK(sim.UnitCount() == before + 1);                // the build frame, on the builder's next slow update

		// StopBuilding: the stance goes at once; Restore sleeps 3000 ms (90
		// frames), then turns the arm to 0 at 95 degrees a second
		CHECK(sim.GiveOrder(com, Command::Stop()));
		sim.Step();
		CHECK(!sim.UnitScript(com)->InBuildStance());
		bool restore = false;
		for (const BuilderState::LuaSleeper& sl : lua.sleepers) restore = restore || (sl.kind == 2 && sl.wake >= lua.clock + 88);
		CHECK(restore);
		for (int i = 0; i < 86; ++i) sim.Step();
		CHECK(!lua.armMoving);
		for (int i = 0; i < 5; ++i) sim.Step();
		CHECK(lua.armMoving && lua.armDest == 0.0f);

		// walking: StartMoving starts the walk thread, whose keyframes turn the
		// arm every Sleep(33 * animSpeed - 1); UnitSpeed brings animSpeed down
		// from 8 as the unit speeds up; StopMoving ends in the StopWalking pose
		CHECK(sim.GiveOrder(com, Command::Move(1400.0f, 10.0f, 1000.0f)));
		frames = 0;
		while (!lua.bMoving && frames < 60) { sim.Step(); ++frames; }
		CHECK(lua.bMoving);
		int walkers = 0;
		for (const BuilderState::LuaSleeper& sl : lua.sleepers) walkers += int(sl.kind == 1);
		CHECK(walkers == 1);
		for (int i = 0; i < 150; ++i) sim.Step();
		CHECK(lua.bMoving && lua.animSpeed >= 4.0f && lua.animSpeed < 5.0f);    // 4.5 at top speed
		const uint64_t walking = sim.StateHash();
		frames = 0;
		while (lua.bMoving && frames < 600) { sim.Step(); ++frames; }
		CHECK(!lua.bMoving && frames < 600);
		for (int i = 0; i < 60; ++i) sim.Step();
		CHECK(!lua.armMoving);
		CHECK_NEAR(lua.armCur * deg, 24.693159f, 1e-3f);
		CHECK(sim.StateHash() != walking);
		std::printf("BARSIM_COB_DATA lua commander: arm at rest %.3f degrees, animSpeed %.3f\n", double(lua.armCur * deg), double(lua.animSpeed));
	}
}

// (P8d) Every BAR COB unit through the same callins twice, one engine
// translated and one interpreting (the switch flipped between them): the
// script state hash after each phase, and the counts, must be equal.
void TestBarTranslation(const DefTable& defs, const std::shared_ptr<ScriptLibrary>& lib) {
	struct Side { RecordingHost host; UnitScriptEngine engine; CUnitScript* s = nullptr; bool translated = false; };
	Side sides[2];
	for (int k = 0; k < 2; ++k) {
		sides[k].host.info.pos = Vec3(1000.0f, 100.0f, 1000.0f);
		sides[k].host.info.maxSpeed = 2.0f;
		sides[k].host.info.speedLen = 2.0f;
		sides[k].engine.Init(&sides[k].host);
		sides[k].engine.SetLibrary(lib);
		sides[k].translated = k == 0;
	}
	int units = 0, differ = 0;
	std::string firstDiffer;
	for (const UnitDef& ud : defs.unitDefs) {
		if (lib->FindCobFile(ScriptLibrary::ScriptKey(ud.scriptName)) == nullptr) continue;
		auto phase = [&](const std::function<void(Side&)>& f) {
			uint64_t h[2];
			for (int k = 0; k < 2; ++k) {
				SetCobTranslation(sides[k].translated);
				f(sides[k]);
				StateSink sink;
				sides[k].engine.HashState(sink);
				h[k] = sink.Finish();
			}
			SetCobTranslation(true);
			return h[0] == h[1];
		};
		bool same = true;
		same &= phase([&](Side& x) { x.s = x.engine.CreateScript(7, ud.scriptName, ud.modelName); if (x.s) x.s->Create(); });
		if (sides[0].s == nullptr || !sides[0].s->IsCob()) { for (Side& x : sides) x.engine.DestroyScript(7); continue; }
		++units;
		auto ticks = [](Side& x, int n) { for (int i = 0; i < n; ++i) x.engine.Tick(33); };
		same &= phase([&](Side& x) { ticks(x, 60); });
		same &= phase([&](Side& x) { x.s->StartMoving(false); ticks(x, 90); });
		same &= phase([&](Side& x) { x.s->StopMoving(); x.s->SetActivated(true); ticks(x, 120); });
		same &= phase([&](Side& x) { x.s->QueryBuildInfo(); x.s->QueryNanoPiece(); if (x.s->HasStartBuilding()) x.s->StartBuilding(0.5f, 0.1f); ticks(x, 60); });
		same &= phase([&](Side& x) { if (x.s->HasStartBuilding()) x.s->StopBuilding(); x.s->SetActivated(false); ticks(x, 60); });
		same &= phase([&](Side& x) { x.s->Killed(10.0f, 100.0f); ticks(x, 40); });
		same &= phase([&](Side& x) { x.engine.DestroyScript(7); });
		if (!same && differ++ == 0) firstDiffer = ud.name;
	}
	const ScriptStats& a = sides[0].engine.Stats();
	const ScriptStats& b = sides[1].engine.Stats();
	CHECK(units > 0);
	CHECK_EQ(differ, 0);
	CHECK_EQ(a.opcodesRun, b.opcodesRun);
	CHECK_EQ(a.threadsStarted, b.threadsStarted);
	CHECK_EQ(a.randCalls, b.randCalls);
	CHECK_EQ(a.scriptErrors, b.scriptErrors);
	CHECK_EQ(sides[0].host.events.size(), sides[1].host.events.size());
	std::printf("BARSIM_COB_DATA translated against interpreted: %d units, %d differ%s%s, opcodes %llu and %llu\n", units, differ,
		differ ? ", first " : "", firstDiffer.c_str(), (unsigned long long)a.opcodesRun, (unsigned long long)b.opcodesRun);
}

// NE-4: BAR's scripts with words changed at random (seeded; BARSIM_COB_FUZZ=n
// mutants, default 200): a damaged file is refused or runs, translated and
// interpreted the same, without reading outside the script (ASan builds) and
// without hanging (the runaway limits). Also the most opcodes the unchanged
// scripts run in one call or tick, against kCobTickOpBudget.
void TestBarFuzz(const DefTable& defs, const std::shared_ptr<ScriptLibrary>& lib, const std::string& dataDir) {
	std::vector<const UnitDef*> units;
	for (const UnitDef& ud : defs.unitDefs) {
		if (lib->FindCobFile(ScriptLibrary::ScriptKey(ud.scriptName)) != nullptr) units.push_back(&ud);
	}
	if (units.empty()) return;
	const char* env = std::getenv("BARSIM_COB_FUZZ");
	const int mutants = env != nullptr ? std::atoi(env) : 200;
	uint64_t rng = 0x9e3779b97f4a7c15ull;
	auto next = [&rng] { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; };
	static const int kWords[] = {0, 1, -1, 2, 3, 7, 16, 100, 1000, 65536, 0x7fffffff, int(0x80000000u), -100000};

	struct Side { RecordingHost host; UnitScriptEngine engine; bool translated = false; };
	uint64_t mostInOneStep = 0;
	int refused = 0, ran = 0, differ = 0;
	std::string firstDiffer;
	for (int m = -int(units.size()); m < mutants; ++m) {
		// first every script unchanged (the measure), then the mutants (each its own
		// file in the library)
		const UnitDef& ud = *units[m < 0 ? size_t(m + int(units.size())) : size_t(next() % units.size())];
		std::string bytes;
		if (!ReadFile(dataDir + "/" + ScriptLibrary::ScriptKey(ud.scriptName), bytes) || bytes.size() < 64) continue;
		if (m >= 0) {
			const int changes = 1 + int(next() % 4);
			for (int c = 0; c < changes; ++c) {
				const size_t at = 4 * (size_t(next() % (bytes.size() / 4)));
				const int w = (next() & 1) ? kWords[next() % (sizeof(kWords) / sizeof(kWords[0]))] : int(next() % 0x60) * 0x1000 + 0x10000000;
				std::memcpy(&bytes[at], &w, 4);
			}
		}
		std::string error;
		const std::string key = "scripts/fuzz/m" + std::to_string(m + 100000) + ".cob";
		if (!lib->AddCobFile(key, bytes, error)) { ++refused; continue; }
		Side sides[2];
		uint64_t hashes[2] = {0, 0};
		for (int k = 0; k < 2; ++k) {
			Side& x = sides[k];
			x.translated = k == 0;
			SetCobTranslation(x.translated);
			x.host.info.pos = Vec3(1000.0f, 100.0f, 1000.0f);
			x.host.info.maxSpeed = 2.0f;
			x.host.info.speedLen = 2.0f;
			x.engine.Init(&x.host);
			x.engine.SetLibrary(lib);
			uint64_t before = 0;
			auto step = [&](const std::function<void()>& f) {
				f();
				const uint64_t now = x.engine.Stats().opcodesRun;
				if (m < 0) mostInOneStep = std::max(mostInOneStep, now - before);
				before = now;
			};
			CUnitScript* s = nullptr;
			step([&] { s = x.engine.CreateScript(7, key, ud.modelName); if (s) s->Create(); });
			if (s != nullptr) {
				auto ticks = [&](int n) { for (int i = 0; i < n; ++i) step([&] { x.engine.Tick(33); }); };
				ticks(30);
				step([&] { s->StartMoving(false); });
				ticks(30);
				step([&] { s->StopMoving(); s->SetActivated(true); });
				ticks(30);
				step([&] { s->QueryBuildInfo(); s->QueryNanoPiece(); if (s->HasStartBuilding()) s->StartBuilding(0.5f, 0.1f); });
				ticks(30);
				step([&] { s->Killed(10.0f, 100.0f); });
				ticks(30);
			}
			StateSink sink;
			x.engine.HashState(sink);
			hashes[k] = sink.Finish() ^ x.engine.Stats().opcodesRun ^ (x.engine.Stats().scriptErrors << 40);
			x.engine.DestroyScript(7);
		}
		SetCobTranslation(true);
		++ran;
		if (hashes[0] != hashes[1] && differ++ == 0) firstDiffer = ud.name + " mutant " + std::to_string(m);
	}
	CHECK_EQ(differ, 0);
	CHECK(mostInOneStep * 100 < kCobTickOpBudget);
	std::printf("BARSIM_COB_FUZZ %d scripts unchanged and %d mutants: %d refused, %d ran, %d differ%s%s; most opcodes in one call or tick %llu\n",
		int(units.size()), mutants, refused, ran, differ, differ ? ", first " : "", firstDiffer.c_str(), (unsigned long long)mostInOneStep);
}

void TestBarScripts(const std::string& dataDir) {
	std::string defsText, modelsText, error;
	if (!ReadFile(dataDir + "/defs.json", defsText) || !ReadFile(dataDir + "/model_pieces.json", modelsText)) {
		std::printf("BARSIM_COB_DATA_TESTS_SKIPPED no defs.json / model_pieces.json under %s\n", dataDir.c_str());
		return;
	}
	DefTable defs;
	CHECK(defs.LoadJsonText(defsText, error));
	GiveCommandUnits(defs);
	auto lib = std::make_shared<ScriptLibrary>();
	CHECK(lib->LoadModelsJsonText(modelsText, error));
	if (!error.empty()) std::printf("  %s\n", error.c_str());

	int withCob = 0, loaded = 0, luaScripted = 0, noModel = 0;
	std::vector<std::string> notInPackage;
	for (const UnitDef& ud : defs.unitDefs) {
		const std::string key = ScriptLibrary::ScriptKey(ud.scriptName);
		if (key.size() < 4 || key.compare(key.size() - 4, 4, ".cob") != 0) { luaScripted += !key.empty(); continue; }
		++withCob;
		if (lib->FindModel(ud.modelName) == nullptr) ++noModel;
		if (lib->FindCobFile(key) != nullptr) { ++loaded; continue; }
		std::string bytes;
		// scripts/units/x.cob -> <data>/scripts/units/x.cob
		if (!ReadFile(dataDir + "/" + key, bytes)) { notInPackage.push_back(ud.name); continue; }
		if (lib->AddCobFile(key, bytes, error)) ++loaded; else std::printf("  %s\n", error.c_str());
	}
	if (withCob == 0) {
		std::printf("BARSIM_COB_DATA_TESTS_SKIPPED defs.json has no scriptName fields (re-run sim/oracle/run_oracle.py export)\n");
		return;
	}
	if (loaded == 0) {
		std::printf("BARSIM_COB_DATA_TESTS_SKIPPED no .cob files under %s/scripts (run sim/oracle/export_scripts.py)\n", dataDir.c_str());
		return;
	}
	// a few debug units name scripts BAR does not ship; Recoil gives those a null script too
	CHECK_EQ(loaded + int(notInPackage.size()), withCob);
	CHECK(notInPackage.size() * 50 < size_t(withCob));
	CHECK_EQ(noModel, 0);

	// Every COB unit: create it, let it idle, walk it, stop it, switch it on
	// and off, ask the builder and factory questions. Nothing may crash, hang
	// or run off the end of its bytecode.
	RecordingHost host;
	host.info.pos = Vec3(1000.0f, 100.0f, 1000.0f);
	host.info.maxSpeed = 2.0f;                // scripts divide by what they derive from it
	host.info.speedLen = 2.0f;
	UnitScriptEngine engine;
	engine.Init(&host);
	engine.SetLibrary(lib);
	int created = 0, unmappedPieces = 0, withBuildInfo = 0, withNano = 0, buildStance = 0, yardOpened = 0;
	uint64_t worstErrors = 0;
	std::map<std::string, int> errorKinds;
	std::map<std::string, std::string> errorExample;
	std::string worstName;
	for (const UnitDef& ud : defs.unitDefs) {
		const std::string key = ScriptLibrary::ScriptKey(ud.scriptName);
		if (lib->FindCobFile(key) == nullptr) continue;
		const uint64_t errorsBefore = engine.Stats().scriptErrors;
		CUnitScript* s = engine.CreateScript(7, ud.scriptName, ud.modelName);
		if (s == nullptr || !s->IsCob()) continue;
		++created;
		for (int piece : s->pieces) unmappedPieces += (piece < 0);
		s->Create();
		for (int i = 0; i < 90; ++i) engine.Tick(33);
		s->StartMoving(false);
		for (int i = 0; i < 150; ++i) engine.Tick(33);
		s->StopMoving();
		for (int i = 0; i < 60; ++i) engine.Tick(33);
		s->SetActivated(true);
		for (int i = 0; i < 300; ++i) engine.Tick(33);
		yardOpened += s->YardOpen();
		const int buildPiece = s->QueryBuildInfo();
		const int nanoPiece = s->QueryNanoPiece();
		withBuildInfo += (ud.isFactory && static_cast<CobInstance*>(s)->HasFunction(COBFN_QueryBuildInfo) && s->PieceExists(buildPiece));
		withNano += (static_cast<CobInstance*>(s)->HasFunction(COBFN_QueryNanoPiece) && s->PieceExists(nanoPiece));
		if (s->HasStartBuilding()) {
			if (ud.isFactory) s->StartBuilding(); else s->StartBuilding(0.5f, 0.1f);
			for (int i = 0; i < 150; ++i) engine.Tick(33);
			buildStance += s->InBuildStance();
			s->StopBuilding();
		}
		s->SetActivated(false);
		for (int i = 0; i < 150; ++i) engine.Tick(33);
		s->Killed(10.0f, 100.0f);
		for (int i = 0; i < 60; ++i) engine.Tick(33);
		const uint64_t errors = engine.Stats().scriptErrors - errorsBefore;
		for (const ScriptEvent& e : host.events) {
			if (e.type != ScriptEvent::ScriptError) continue;
			const size_t at = e.name.find("error=");
			std::string kind = (at == std::string::npos) ? e.name : e.name.substr(at);
			const size_t in = kind.find(" (in ");
			if (in != std::string::npos) kind.resize(in);
			errorKinds[kind]++;
			errorExample[kind] = ud.name + ": " + e.name;
		}
		host.events.clear();
		if (errors > worstErrors) { worstErrors = errors; worstName = ud.name; }
		engine.DestroyScript(7);
		CHECK_EQ(engine.Cob().ThreadCount(), 0);
	}
	CHECK_EQ(created, loaded);
	const ScriptStats& stats = engine.Stats();
	std::printf("BARSIM_COB_DATA unit_defs=%zu cob=%d lua_or_other=%d created=%d models=%zu\n",
		defs.unitDefs.size(), withCob, luaScripted, created, lib->ModelCount());
	std::printf("BARSIM_COB_DATA opcodes=%llu threads=%llu rand_calls=%llu script_errors=%llu (worst: %s, %llu) unmapped_script_pieces=%d\n",
		(unsigned long long)stats.opcodesRun, (unsigned long long)stats.threadsStarted, (unsigned long long)stats.randCalls,
		(unsigned long long)stats.scriptErrors, worstName.c_str(), (unsigned long long)worstErrors, unmappedPieces);
	std::printf("BARSIM_COB_DATA factories_with_build_piece=%d units_with_nano_piece=%d reached_build_stance=%d yards_opened=%d\n",
		withBuildInfo, withNano, buildStance, yardOpened);
	std::printf("BARSIM_COB_DATA events:");
	static const char* names[] = {"emit_sfx", "explode", "show_flare", "play_sound", "lua_call", "deferred_lua_call", "attach", "drop",
		"kill_unit", "yard_open", "bugger_off", "seismic_ping", "print", "killed_finished", "aim_finished", "aim_shield_finished", "script_error"};
	for (size_t i = 0; i < stats.events.size(); ++i) std::printf(" %s=%llu", names[i], (unsigned long long)stats.events[i]);
	std::printf("\nBARSIM_COB_DATA unit values answered with a placeholder (id:count):");
	for (const auto& kv : stats.unimplementedGets) std::printf(" %d:%llu", kv.first, (unsigned long long)kv.second);
	std::printf("\nBARSIM_COB_DATA unit values only remembered on SET (id:count):");
	for (const auto& kv : stats.unimplementedSets) std::printf(" %d:%llu", kv.first, (unsigned long long)kv.second);
	std::printf("\n");
	for (const auto& kv : errorKinds) std::printf("BARSIM_COB_DATA script error x%d: %s   e.g. %s\n", kv.second, kv.first.c_str(), errorExample[kv.first].c_str());
	for (const std::string& name : notInPackage) std::printf("BARSIM_COB_DATA script file not in the package: %s\n", name.c_str());
	CHECK(withBuildInfo > 0);
	CHECK(buildStance > 0);

	// What the construction slice will lean on, on two real units: a builder
	// reaches its build stance through StartBuilding(heading, pitch) and leaves
	// it on StopBuilding; a factory opens its yard and reaches the stance
	// through Activate (CFactory calls the callin itself) and names its build
	// piece. Frame counts are printed, not asserted: they are BAR's to change.
	const UnitDef* builder = defs.FindByName("armck");
	const UnitDef* factory = defs.FindByName("armlab");
	if (builder != nullptr && factory != nullptr) {
		CUnitScript* b = engine.CreateScript(7, builder->scriptName, builder->modelName);
		CHECK(b->IsCob() && b->HasStartBuilding());
		b->Create();
		for (int i = 0; i < 30; ++i) engine.Tick(33);
		CHECK(!b->InBuildStance());
		b->StartBuilding(0.3f, 0.0f);
		int frames = 0;
		while (!b->InBuildStance() && frames < 300) { engine.Tick(33); ++frames; }
		CHECK(b->InBuildStance());
		const int nano = b->QueryNanoPiece();
		CHECK(b->PieceExists(nano));
		const Vec3 nanoPos = b->GetPieceWorldPos(nano, host.info);
		std::printf("BARSIM_COB_DATA armck: build stance %d frames after StartBuilding; nano piece %d (%s) at unit-space %.3f %.3f %.3f\n",
			frames, nano, static_cast<CobInstance*>(b)->GetFile()->pieceNames[size_t(nano)].c_str(),
			double(nanoPos.x - host.info.pos.x), double(nanoPos.y - host.info.pos.y), double(nanoPos.z - host.info.pos.z));
		b->StopBuilding();
		for (int i = 0; i < 300 && b->InBuildStance(); ++i) engine.Tick(33);
		CHECK(!b->InBuildStance());
		engine.DestroyScript(7);

		CUnitScript* f = engine.CreateScript(7, factory->scriptName, factory->modelName);
		CHECK(f->IsCob());
		f->Create();
		for (int i = 0; i < 30; ++i) engine.Tick(33);
		CHECK(!f->InBuildStance() && !f->YardOpen());
		f->Activate();
		frames = 0;
		while (!(f->InBuildStance() && f->YardOpen()) && frames < 600) { engine.Tick(33); ++frames; }
		CHECK(f->InBuildStance() && f->YardOpen());
		const int pad = f->QueryBuildInfo();
		CHECK(f->PieceExists(pad));
		const Vec3 padPos = f->GetPiecePos(pad);
		std::printf("BARSIM_COB_DATA armlab: yard open and build stance %d frames after Activate (%d BUGGER_OFF requests); build piece %d (%s) at unit-space %.3f %.3f %.3f\n",
			frames, f->State().buggerOffRequests, pad, static_cast<CobInstance*>(f)->GetFile()->pieceNames[size_t(pad)].c_str(),
			double(padPos.x), double(padPos.y), double(padPos.z));
		f->StartBuilding();
		for (int i = 0; i < 60; ++i) engine.Tick(33);
		f->StopBuilding();
		f->Deactivate();
		frames = 0;
		while ((f->InBuildStance() || f->YardOpen()) && frames < 600) { engine.Tick(33); ++frames; }
		CHECK(!f->InBuildStance() && !f->YardOpen());
		std::printf("BARSIM_COB_DATA armlab: closed %d frames after Deactivate\n", frames);
		engine.DestroyScript(7);
	}

	TestBarTranslation(defs, lib);
	TestBarFuzz(defs, lib, dataDir);
	TestLuaShadowedFactories(defs, lib, dataDir);
}

}  // namespace

int main(int argc, char** argv) {
	TestLoader();
	TestArithmetic();
	TestCallinsAndReturnValues();
	TestReportOrder();
	TestKilledInItsOwnTick();
	TestThreadsAndScheduling();
	TestAnimation();
	TestFusedTurn();
	TestUnitValuesAndLua();
	TestNullScriptAndMissingPieces();
	TestSimHookup();
	TestLuaShadowIndex();
	TestTranslation();
	TestRunaway();
	TestRunawayFusedBoundary();
	// (P8d) the same again with the interpreter only
	SetCobTranslation(false);
	TestLoader(); TestArithmetic(); TestCallinsAndReturnValues(); TestReportOrder(); TestKilledInItsOwnTick();
	TestThreadsAndScheduling(); TestAnimation(); TestFusedTurn(); TestUnitValuesAndLua(); TestNullScriptAndMissingPieces();
	TestSimHookup(); TestLuaShadowIndex();
	SetCobTranslation(true);
	const int syntheticChecks = gChecks;
	std::string dataDir = (argc > 1) ? argv[1] : "";
	if (dataDir.empty()) {
		const char* env = std::getenv("BARSIM_DATA_DIR");
		dataDir = (env != nullptr && *env) ? env : "sim/data.nosync";
	}
	TestBarScripts(dataDir);
	std::printf("BARSIM_COB_TESTS %s checks=%d (hand-assembled: %d) failures=%d\n", gFailures == 0 ? "PASS" : "FAIL", gChecks, syntheticChecks, gFailures);
	return gFailures == 0 ? 0 : 1;
}
