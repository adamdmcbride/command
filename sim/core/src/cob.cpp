// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The COB virtual machine: a port of Recoil's CobFile.cpp, CobScriptNames.cpp,
// CobThread.cpp, CobEngine.cpp and CobInstance.cpp. Thread scheduling order is
// part of the simulation's result; keep it as it is.
#include "barsim/cob.h"

#include <algorithm>
#include <functional>
#include <climits>
#include <cstdlib>
#include <cstring>

namespace barsim {

namespace {


// The interpreter's own numbering of the opcodes: dense, so that its switch is
// one table jump (the file's values are far apart).
#define COB_OPS(X) \
	X(PUSH_CONSTANT) X(SLEEP) X(SPIN) X(STOP_SPIN) X(RETURN) X(SHADE) \
	X(DONT_SHADE) X(CACHE) X(DONT_CACHE) X(SIGNATURE_LUA) X(BATCH_LUA) X(CALL) \
	X(REAL_CALL) X(LUA_CALL) X(POP_STATIC) X(POP_STACK) X(START) X(CREATE_LOCAL_VAR) \
	X(GET_UNIT_VALUE) X(JUMP_NOT_EQUAL) X(JUMP) X(POP_LOCAL_VAR) X(PUSH_LOCAL_VAR) X(BITWISE_AND) \
	X(BITWISE_OR) X(BITWISE_XOR) X(BITWISE_NOT) X(EXPLODE) X(PLAY_SOUND) X(PUSH_STATIC) \
	X(SET_NOT_EQUAL) X(SET_EQUAL) X(SET_LESS) X(SET_LESS_OR_EQUAL) X(SET_GREATER) X(SET_GREATER_OR_EQUAL) \
	X(RAND) X(EMIT_SFX) X(MUL) X(SIGNAL) X(SET_SIGNAL_MASK) X(TURN) \
	X(GET) X(ADD) X(SUB) X(DIV) X(MOD) X(MOVE) \
	X(MOVE_NOW) X(TURN_NOW) X(SCALE) X(SCALE_NOW) X(WAIT_TURN) X(WAIT_MOVE) \
	X(WAIT_SCALE) X(SET) X(ATTACH) X(DROP) X(LOGICAL_NOT) X(LOGICAL_AND) \
	X(LOGICAL_OR) X(LOGICAL_XOR) X(HIDE) X(SHOW)

enum CobOp : uint8_t {
	OP_UNKNOWN,
#define COB_OP(name) OP_##name,
	COB_OPS(COB_OP)
#undef COB_OP
	// (CPU-2, P8b) the first word of a run of five that BAR's scripts have for each
	// "turn p to axis <a> speed <s> / animSpeed": PUSH_CONSTANT s, PUSH_STATIC v, DIV,
	// PUSH_CONSTANT a, TURN p axis; done as one when the static is there and not 0,
	// as PUSH_CONSTANT otherwise. In fight 800 a third of all opcodes run are these.
	OP_FUSED_TURN_SPEED_BY_STATIC,
};

uint8_t DenseOp(int opcode) {
	switch (opcode) {
#define COB_OP(name) case cobop::name: return OP_##name;
		COB_OPS(COB_OP)
#undef COB_OP
		default: return OP_UNKNOWN;
	}
}

int32_t ReadLE32(std::string_view bytes, size_t ofs) {
	uint32_t v = 0;
	for (int i = 0; i < 4; ++i) v |= uint32_t(uint8_t(bytes[ofs + size_t(i)])) << (8 * i);
	return int32_t(v);
}

// ---- (SPEED-3, P8d) translation at load ---------------------------------------

// What a translated block holds (CobUop::op). U_END: the next opcode is the
// interpreter's.
#define COB_UOPS(X) \
	X(U_END) X(U_NOP) X(U_PUSHK) X(U_PUSHS) X(U_PUSHL) X(U_POPL) X(U_POPS) X(U_POP) \
	X(U_ADD) X(U_SUB) X(U_MUL) X(U_DIV) X(U_MOD) X(U_BAND) X(U_BOR) X(U_BXOR) X(U_BNOT) X(U_LAND) X(U_LOR) X(U_LXOR) X(U_LNOT) \
	X(U_SLT) X(U_SLE) X(U_SGT) X(U_SGE) X(U_SEQ) X(U_SNE) X(U_SIGMASK) X(U_JMP) X(U_JNE) \
	X(U_GUV) X(U_GET) X(U_TURN) X(U_FTURN) X(U_MOVE) X(U_SPIN) X(U_STOPSPIN) X(U_TURNNOW) X(U_MOVENOW) \
	X(U_EMITSFX) X(U_SIGNAL) X(U_HIDE) X(U_SHOW) X(U_EXPLODE) X(U_SLEEP) X(U_WAITTURN) X(U_WAITMOVE) \
	/* two or three opcodes as one: PUSH_CONSTANT (K), PUSH_STATIC (S) or PUSH_LOCAL_VAR (L) and what uses it, */ \
	/* a comparison and the JUMP_NOT_EQUAL after it (J..) */ \
	X(U_ADDK) X(U_SUBK) X(U_MULK) X(U_DIVK) X(U_MODK) X(U_BANDK) \
	X(U_SLTK) X(U_SLEK) X(U_SGTK) X(U_SGEK) X(U_SEQK) X(U_SNEK) \
	X(U_ADDS) X(U_SUBS) X(U_MULS) X(U_DIVS) X(U_ADDL) X(U_SUBL) X(U_MULL) X(U_SEQL) X(U_SNEL) \
	X(U_JLT) X(U_JLE) X(U_JGT) X(U_JGE) X(U_JEQ) X(U_JNEQ) X(U_JLTK) X(U_JLEK) X(U_JGTK) X(U_JGEK) X(U_JEQK) X(U_JNEK) \
	X(U_JEQL) X(U_JNEL) X(U_JNZ) X(U_JMP2) X(U_GUVK) X(U_SLEEPK)

// What a translated block holds (CobUop::op). U_END: the next opcode is the
// interpreter's.
enum CobUopCode : uint8_t {
#define COB_UOP(name) name,
	COB_UOPS(COB_UOP)
#undef COB_UOP
	U_COUNT_
};

// (P8d) Two or three opcodes in a row done as one, when the second (and third)
// takes what the first left: `last` is the block's last uop so far, `u` the
// next. Chosen by the pairs fight 800 runs most (speed3-logs/pairs-fight.txt).
bool FuseUop(CobUop& last, const CobUop& u) {
	auto into = [&](uint8_t op) { last.op = op; last.next = u.next; if (op >= U_JLT && op <= U_JMP2) last.b = u.a; return true; };
	switch (last.op) {
		case U_PUSHK:
			switch (u.op) {
				case U_ADD: return into(U_ADDK);
				case U_SUB: return into(U_SUBK);
				case U_MUL: return into(U_MULK);
				case U_DIV: return last.a != 0 && into(U_DIVK);
				case U_MOD: return last.a != 0 && into(U_MODK);
				case U_BAND: return into(U_BANDK);
				case U_SLT: return into(U_SLTK);
				case U_SLE: return into(U_SLEK);
				case U_SGT: return into(U_SGTK);
				case U_SGE: return into(U_SGEK);
				case U_SEQ: return into(U_SEQK);
				case U_SNE: return into(U_SNEK);
				case U_GUV: return into(U_GUVK);
				case U_SLEEP: return into(U_SLEEPK);
				case U_JNE: { const int32_t to = last.a == 0 ? u.a : u.next; into(U_JMP2); last.b = to; return true; }
				default: return false;
			}
		case U_PUSHS:
			switch (u.op) {
				case U_ADD: return into(U_ADDS);
				case U_SUB: return into(U_SUBS);
				case U_MUL: return into(U_MULS);
				case U_DIV: return into(U_DIVS);
				default: return false;
			}
		case U_PUSHL:
			switch (u.op) {
				case U_ADD: return into(U_ADDL);
				case U_SUB: return into(U_SUBL);
				case U_MUL: return into(U_MULL);
				case U_SEQ: return into(U_SEQL);
				case U_SNE: return into(U_SNEL);
				default: return false;
			}
		default:
			break;
	}
	if (u.op != U_JNE) return false;
	switch (last.op) {
		case U_SLT: return into(U_JLT);
		case U_SLE: return into(U_JLE);
		case U_SGT: return into(U_JGT);
		case U_SGE: return into(U_JGE);
		case U_SEQ: return into(U_JEQ);
		case U_SNE: return into(U_JNEQ);
		case U_SLTK: return into(U_JLTK);
		case U_SLEK: return into(U_JLEK);
		case U_SGTK: return into(U_JGTK);
		case U_SGEK: return into(U_JGEK);
		case U_SEQK: return into(U_JEQK);
		case U_SNEK: return into(U_JNEK);
		case U_SEQL: return into(U_JEQL);
		case U_SNEL: return into(U_JNEL);
		case U_LNOT: return into(U_JNZ);
		default: return false;
	}
}

// Operand words each opcode reads (as Tick reads them), -1 = not translated.
int OperandWords(uint8_t op) {
	switch (op) {
		case OP_PUSH_CONSTANT: case OP_PUSH_STATIC: case OP_POP_STATIC: case OP_PUSH_LOCAL_VAR: case OP_POP_LOCAL_VAR:
		case OP_JUMP: case OP_JUMP_NOT_EQUAL: case OP_EMIT_SFX: case OP_HIDE: case OP_SHOW: case OP_EXPLODE:
		case OP_SHADE: case OP_DONT_SHADE: case OP_CACHE: case OP_DONT_CACHE: case OP_PLAY_SOUND: case OP_SCALE: case OP_SCALE_NOW:
		case OP_WAIT_SCALE:
			return 1;
		case OP_TURN: case OP_MOVE: case OP_SPIN: case OP_STOP_SPIN: case OP_TURN_NOW: case OP_MOVE_NOW:
		case OP_WAIT_TURN: case OP_WAIT_MOVE: case OP_CALL: case OP_REAL_CALL: case OP_LUA_CALL: case OP_BATCH_LUA: case OP_START:
			return 2;
		case OP_FUSED_TURN_SPEED_BY_STATIC:
			return 9;
		case OP_UNKNOWN: case OP_SIGNATURE_LUA:
			return -1;
		default:
			return 0;
	}
}

void BuildProgram(CobFile& f) {
	CobProgram& P = f.program;
	P = CobProgram();
	const size_t size = f.code.size();
	P.blockAt.assign(size, -1);
	std::vector<uint8_t> seen(size, 0);
	std::vector<int32_t> work;
	for (const int ofs : f.scriptOffsets) work.push_back(ofs);
	const int numStatics = std::max(f.numStaticVars, 0);
	constexpr int kMaxOps = 512;

	auto leader = [&](int64_t w) { if (w >= 0 && size_t(w) < size && !seen[size_t(w)]) work.push_back(int32_t(w)); };
	while (!work.empty()) {
		const int32_t start = work.back();
		work.pop_back();
		if (start < 0 || size_t(start) >= size || seen[size_t(start)]) continue;
		seen[size_t(start)] = 1;

		CobBlock B;
		B.first = int32_t(P.uops.size());
		B.localMin = INT32_MAX;
		B.localNeed = INT32_MIN;
		int depth = 0;          // stack size relative to the block's entry
		int nOps = 0;
		int32_t at = start;
		bool open = true;
		auto need = [&](int pops) { B.minDepth = std::max(B.minDepth, pops - depth); };
		auto grew = [&] { B.maxGrowth = std::max(B.maxGrowth, depth); };
		while (open) {
			if (size_t(at) >= size || nOps >= kMaxOps) { leader(at); P.uops.push_back({U_END, at, at, 0, 0}); break; }
			const uint8_t op = f.ops[size_t(at)];
			const int nw = OperandWords(op);
			// operands in the code, none of them a word the interpreter could rewrite (CALL)
			bool ok = nw >= 0 && size_t(at) + 1 + size_t(nw) <= size;
			for (int k = 1; ok && k <= nw; ++k) ok = f.code[size_t(at + k)] != cobop::CALL;
			const int32_t next = at + 1 + std::max(nw, 0);
			const int x = ok && nw >= 1 ? f.code[size_t(at + 1)] : 0;
			const int y = ok && nw >= 2 ? f.code[size_t(at + 2)] : 0;
			CobUop u{U_END, at, next, x, y};
			auto pure = [&](uint8_t code, int pops, int pushes) { need(pops); depth += pushes - pops; grew(); u.op = code; };
			auto local = [&](int deltaAfter) {
				B.locals = true;
				B.localMin = std::min(B.localMin, x);
				B.localNeed = std::max(B.localNeed, x - deltaAfter);
			};
			if (ok) {
				switch (op) {
					case OP_PUSH_CONSTANT: pure(U_PUSHK, 0, 1); break;
					case OP_PUSH_STATIC: if (x >= 0 && x < numStatics) pure(U_PUSHS, 0, 1); break;
					case OP_POP_STATIC: if (x >= 0 && x < numStatics) pure(U_POPS, 1, 0); break;
					case OP_PUSH_LOCAL_VAR: local(depth); pure(U_PUSHL, 0, 1); break;
					case OP_POP_LOCAL_VAR: pure(U_POPL, 1, 0); local(depth); break;
					case OP_POP_STACK: pure(U_POP, 1, 0); break;
					case OP_ADD: pure(U_ADD, 2, 1); break;
					case OP_SUB: pure(U_SUB, 2, 1); break;
					case OP_MUL: pure(U_MUL, 2, 1); break;
					case OP_DIV: pure(U_DIV, 2, 1); break;
					case OP_MOD: pure(U_MOD, 2, 1); break;
					case OP_BITWISE_AND: pure(U_BAND, 2, 1); break;
					case OP_BITWISE_OR: pure(U_BOR, 2, 1); break;
					case OP_BITWISE_XOR: pure(U_BXOR, 2, 1); break;
					case OP_BITWISE_NOT: pure(U_BNOT, 1, 1); break;
					case OP_LOGICAL_AND: pure(U_LAND, 2, 1); break;
					case OP_LOGICAL_OR: pure(U_LOR, 2, 1); break;
					case OP_LOGICAL_XOR: pure(U_LXOR, 2, 1); break;
					case OP_LOGICAL_NOT: pure(U_LNOT, 1, 1); break;
					case OP_SET_LESS: pure(U_SLT, 2, 1); break;
					case OP_SET_LESS_OR_EQUAL: pure(U_SLE, 2, 1); break;
					case OP_SET_GREATER: pure(U_SGT, 2, 1); break;
					case OP_SET_GREATER_OR_EQUAL: pure(U_SGE, 2, 1); break;
					case OP_SET_EQUAL: pure(U_SEQ, 2, 1); break;
					case OP_SET_NOT_EQUAL: pure(U_SNE, 2, 1); break;
					case OP_SET_SIGNAL_MASK: pure(U_SIGMASK, 1, 0); break;
					case OP_SHADE: case OP_DONT_SHADE: case OP_CACHE: case OP_DONT_CACHE: pure(U_NOP, 0, 0); break;
					case OP_JUMP: pure(U_JMP, 0, 0); open = false; leader(x); break;
					case OP_JUMP_NOT_EQUAL: pure(U_JNE, 1, 0); open = false; leader(x); leader(next); break;
					case OP_GET_UNIT_VALUE: pure(U_GUV, 1, 1); break;
					case OP_GET: pure(U_GET, 5, 1); break;
					case OP_TURN: pure(U_TURN, 2, 0); break;
					case OP_MOVE: pure(U_MOVE, 2, 0); break;
					case OP_SPIN: pure(U_SPIN, 2, 0); break;
					case OP_STOP_SPIN: pure(U_STOPSPIN, 1, 0); break;
					case OP_TURN_NOW: pure(U_TURNNOW, 1, 0); break;
					case OP_MOVE_NOW: pure(U_MOVENOW, 1, 0); break;
					case OP_EMIT_SFX: pure(U_EMITSFX, 1, 0); break;
					case OP_SIGNAL: pure(U_SIGNAL, 1, 0); break;
					case OP_HIDE: pure(U_HIDE, 0, 0); break;
					case OP_SHOW: pure(U_SHOW, 0, 0); break;
					case OP_EXPLODE: pure(U_EXPLODE, 1, 0); break;
					case OP_SLEEP: pure(U_SLEEP, 1, 0); open = false; leader(next); break;
					case OP_WAIT_TURN: pure(U_WAITTURN, 0, 0); leader(next); break;
					case OP_WAIT_MOVE: pure(U_WAITMOVE, 0, 0); leader(next); break;
					case OP_FUSED_TURN_SPEED_BY_STATIC: {
						const int v = f.code[size_t(at + 2)];
						if (v < 0 || v >= numStatics) break;
						u.a = int32_t(P.extra.size());
						// static, speed, destination, piece, axis
						P.extra.insert(P.extra.end(), {v, f.code[size_t(at + 1)], f.code[size_t(at + 6)], f.code[size_t(at + 8)], f.code[size_t(at + 9)]});
						u.op = U_FTURN;
						// (a static of 0: the interpreter's way, from here)
						leader(at + 2);
					} break;
					default: break;
				}
			}
			if (u.op == U_END) {
				// not translated: the interpreter runs it, then a block may follow
				if (nw >= 0) leader(next);
				if (nOps == 0) { P.uops.resize(size_t(B.first)); B.first = -1; break; }
				u.next = at;
				P.uops.push_back(u);
				break;
			}
			if (!(nOps > 0 && FuseUop(P.uops.back(), u))) P.uops.push_back(u);
			// Load already collapsed five source instructions into one decoded turn.
			// FuseUop above combines ordinary instructions counted on separate iterations.
			B.opcodeCost += (u.op == U_FTURN) ? 5 : 1;
			++nOps;
			at = next;
		}
		if (B.first < 0) continue;
		if (!B.locals) { B.localMin = 0; B.localNeed = 0; }
		P.blockAt[size_t(start)] = int32_t(P.blocks.size());
		P.blocks.push_back(B);
	}
}

bool g_cobTranslation = [] {
	const char* e = std::getenv("BARSIM_COB");
	return !(e != nullptr && std::strcmp(e, "interp") == 0);
}();

struct ScriptNameTables {
	std::array<std::string, COBFN_NumUnitFuncs> names;
	std::vector<std::pair<std::string, int>> map;   // canonical names first, then the old naming scheme

	ScriptNameTables() {
		names[COBFN_Create] = "Create";
		names[COBFN_Destroy] = "Destroy";
		names[COBFN_StartMoving] = "StartMoving";
		names[COBFN_StopMoving] = "StopMoving";
		names[COBFN_Activate] = "Activate";
		names[COBFN_Killed] = "Killed";
		names[COBFN_Deactivate] = "Deactivate";
		names[COBFN_SetDirection] = "SetDirection";
		names[COBFN_SetSpeed] = "SetSpeed";
		names[COBFN_RockUnit] = "RockUnit";
		names[COBFN_HitByWeapon] = "HitByWeapon";
		names[COBFN_MoveRate0] = "MoveRate0";
		names[COBFN_MoveRate1] = "MoveRate1";
		names[COBFN_MoveRate2] = "MoveRate2";
		names[COBFN_MoveRate3] = "MoveRate3";
		names[COBFN_SetSFXOccupy] = "setSFXoccupy";
		names[COBFN_HitByWeaponId] = "HitByWeaponId";
		names[COBFN_QueryLandingPadCount] = "QueryLandingPadCount";
		names[COBFN_QueryLandingPad] = "QueryLandingPad";
		names[COBFN_Falling] = "Falling";
		names[COBFN_Landed] = "Landed";
		names[COBFN_BeginTransport] = "BeginTransport";
		names[COBFN_QueryTransport] = "QueryTransport";
		names[COBFN_TransportPickup] = "TransportPickup";
		names[COBFN_StartUnload] = "StartUnload";
		names[COBFN_EndTransport] = "EndTransport";
		names[COBFN_TransportDrop] = "TransportDrop";
		names[COBFN_SetMaxReloadTime] = "SetMaxReloadTime";
		names[COBFN_StartBuilding] = "StartBuilding";
		names[COBFN_StopBuilding] = "StopBuilding";
		names[COBFN_QueryNanoPiece] = "QueryNanoPiece";
		names[COBFN_QueryBuildInfo] = "QueryBuildInfo";
		names[COBFN_Go] = "Go";

		// Also add the weapon aiming stuff
		for (int i = 0; i < MAX_WEAPONS_PER_UNIT; ++i) {
			const std::string wn = std::to_string(i + 1);
			const int n = COBFN_Weapon_Funcs * i;
			names[size_t(COBFN_QueryPrimary + n)] = "QueryWeapon" + wn;
			names[size_t(COBFN_AimPrimary + n)] = "AimWeapon" + wn;
			names[size_t(COBFN_AimFromPrimary + n)] = "AimFromWeapon" + wn;
			names[size_t(COBFN_FirePrimary + n)] = "FireWeapon" + wn;
			names[size_t(COBFN_EndBurst + n)] = "EndBurst" + wn;
			names[size_t(COBFN_Shot + n)] = "Shot" + wn;
			names[size_t(COBFN_BlockShot + n)] = "BlockShot" + wn;
			names[size_t(COBFN_TargetWeight + n)] = "TargetWeight" + wn;
		}

		for (size_t i = 0; i < names.size(); ++i) map.emplace_back(names[i], int(i));

		// support the old naming scheme
		map.emplace_back("QueryPrimary", COBFN_QueryPrimary);
		map.emplace_back("QuerySecondary", COBFN_QueryPrimary + COBFN_Weapon_Funcs * 1);
		map.emplace_back("QueryTertiary", COBFN_QueryPrimary + COBFN_Weapon_Funcs * 2);
		map.emplace_back("AimPrimary", COBFN_AimPrimary);
		map.emplace_back("AimSecondary", COBFN_AimPrimary + COBFN_Weapon_Funcs * 1);
		map.emplace_back("AimTertiary", COBFN_AimPrimary + COBFN_Weapon_Funcs * 2);
		map.emplace_back("AimFromPrimary", COBFN_AimFromPrimary);
		map.emplace_back("AimFromSecondary", COBFN_AimFromPrimary + COBFN_Weapon_Funcs * 1);
		map.emplace_back("AimFromTertiary", COBFN_AimFromPrimary + COBFN_Weapon_Funcs * 2);
		map.emplace_back("FirePrimary", COBFN_FirePrimary);
		map.emplace_back("FireSecondary", COBFN_FirePrimary + COBFN_Weapon_Funcs * 1);
		map.emplace_back("FireTertiary", COBFN_FirePrimary + COBFN_Weapon_Funcs * 2);
	}
};

const ScriptNameTables& NameTables() {
	static const ScriptNameTables tables;
	return tables;
}

}  // namespace

// ---- CCobUnitScriptNames -------------------------------------------------------

const std::string& CobScriptName(unsigned int num) {
	static const std::string empty;
	const ScriptNameTables& t = NameTables();
	return num < t.names.size() ? t.names[num] : empty;
}

int CobScriptNumber(std::string_view fname) {
	for (const auto& kv : NameTables().map) {
		if (kv.first == fname) return kv.second;
	}
	return -1;
}

const std::vector<std::pair<std::string, int>>& CobScriptMap() { return NameTables().map; }

void SetCobTranslation(bool on) { g_cobTranslation = on; }
bool CobTranslation() { return g_cobTranslation; }

// ---- CCobFile ----------------------------------------------------------------------

// The header is 13 little-endian ints (http://visualta.tauniverse.com/Downloads/ta-cob-fmt.txt):
// VersionSignature, NumberOfScripts, NumberOfPieces, TotalScriptLen,
// NumberOfStaticVars, Unknown_2, OffsetToScriptCodeIndexArray,
// OffsetToScriptNameOffsetArray, OffsetToPieceNameOffsetArray,
// OffsetToScriptCode, Unknown_3, OffsetToSoundNameArray, NumberOfSounds.
bool CobFile::Load(std::string_view scriptName, std::string_view bytes, std::string& error) {
	name.assign(scriptName);
	scriptIndex.fill(-1);
	code.clear(); ops.clear(); program = CobProgram(); constantAnswer.clear(); constantReturn.clear(); scriptNames.clear(); scriptOffsets.clear(); scriptLengths.clear();
	pieceNames.clear(); luaScripts.clear(); scriptMap.clear();
	numStaticVars = 0;

	auto fail = [&](const char* why) { error = "cob " + name + ": " + why; return false; };
	if (bytes.size() < 13 * 4) return fail("file is shorter than its header");

	const int numberOfScripts = ReadLE32(bytes, 4);
	const int numberOfPieces = ReadLE32(bytes, 8);
	const int totalScriptLen = ReadLE32(bytes, 12);
	const int numberOfStaticVars = ReadLE32(bytes, 16);
	const int offsetToScriptCodeIndexArray = ReadLE32(bytes, 24);
	const int offsetToScriptNameOffsetArray = ReadLE32(bytes, 28);
	const int offsetToPieceNameOffsetArray = ReadLE32(bytes, 32);
	const int offsetToScriptCode = ReadLE32(bytes, 36);

	// Recoil only warns here and leaves the file without scripts
	if (numberOfScripts == 0) return true;

	const size_t size = bytes.size();
	auto tableOk = [&](int ofs, int count) {
		return ofs >= 0 && count >= 0 && size_t(ofs) <= size && size_t(count) <= (size - size_t(ofs)) / 4;
	};
	auto cstr = [&](int ofs, std::string& out) {
		if (ofs < 0 || size_t(ofs) >= size) return false;
		const void* end = std::memchr(bytes.data() + ofs, 0, size - size_t(ofs));
		if (end == nullptr) return false;
		out.assign(bytes.data() + ofs, size_t(static_cast<const char*>(end) - (bytes.data() + ofs)));
		return true;
	};
	if (numberOfScripts < 0 || numberOfPieces < 0 || numberOfStaticVars < 0) return fail("negative count in header");
	if (!tableOk(offsetToScriptCodeIndexArray, numberOfScripts) || !tableOk(offsetToScriptNameOffsetArray, numberOfScripts)
		|| !tableOk(offsetToPieceNameOffsetArray, numberOfPieces) || offsetToScriptCode < 0 || size_t(offsetToScriptCode) > size)
		return fail("a table points outside the file");

	const int codeBytes = int(size) - offsetToScriptCode;
	const int codeWords = codeBytes / 4 + 4;

	for (int i = 0; i < numberOfScripts; ++i) {
		std::string scriptFnName;
		if (!cstr(ReadLE32(bytes, size_t(offsetToScriptNameOffsetArray + i * 4)), scriptFnName)) return fail("script name outside the file");
		scriptNames.push_back(scriptFnName);

		const int ofs = ReadLE32(bytes, size_t(offsetToScriptCodeIndexArray + i * 4));
		if (ofs < 0 || ofs >= codeWords) return fail("script code outside the file");

		const size_t firstWord = size_t(offsetToScriptCode) + size_t(ofs) * 4;
		if (scriptFnName.find("lua_") == 0) {
			luaScripts.emplace_back(scriptFnName.c_str() + sizeof("lua_") - 1);
		} else if (firstWord + 4 <= size && ReadLE32(bytes, firstWord) == cobop::SIGNATURE_LUA) {
			luaScripts.emplace_back(scriptFnName);
		} else {
			luaScripts.emplace_back("");
		}

		scriptOffsets.push_back(ofs);
	}

	// check for zero-length scripts
	for (int i = 0; i < numberOfScripts - 1; ++i) {
		scriptLengths.push_back(scriptOffsets[size_t(i + 1)] - scriptOffsets[size_t(i)]);
	}
	scriptLengths.push_back(totalScriptLen - scriptOffsets[size_t(numberOfScripts - 1)]);

	for (int i = 0; i < numberOfPieces; ++i) {
		std::string pieceName;
		if (!cstr(ReadLE32(bytes, size_t(offsetToPieceNameOffsetArray + i * 4)), pieceName)) return fail("piece name outside the file");
		pieceNames.push_back(ScriptLibrary::Lower(pieceName));
	}

	code.assign(size_t(codeWords), 0);
	for (int i = 0; i < codeBytes / 4; ++i) code[size_t(i)] = ReadLE32(bytes, size_t(offsetToScriptCode) + size_t(i) * 4);

	ops.resize(code.size());
	for (size_t i = 0; i < code.size(); ++i) ops[i] = DenseOp(code[i]);
	constantAnswer.assign(scriptNames.size(), {false, 0});
	for (size_t f = 0; f < scriptNames.size(); ++f) {
		// CREATE_LOCAL_VAR, PUSH_CONSTANT n, POP_LOCAL_VAR 0, PUSH_CONSTANT r, RETURN
		const size_t at = size_t(scriptOffsets[f]);
		if (at + 8 > code.size() || ops[at] != OP_CREATE_LOCAL_VAR || ops[at + 1] != OP_PUSH_CONSTANT || ops[at + 3] != OP_POP_LOCAL_VAR
		    || code[at + 4] != 0 || ops[at + 5] != OP_PUSH_CONSTANT || ops[at + 7] != OP_RETURN) continue;
		constantAnswer[f] = {true, code[at + 2]};
		constantReturn.resize(scriptNames.size(), 0);
		constantReturn[f] = code[at + 6];
	}
	// (after the pass above, which reads PUSH_CONSTANT there) the fused turns: a word
	// is only ever an opcode if the first is, since the run decodes one way. A jump
	// into the run's middle finds that word's own opcode.
	for (size_t at = 0; at + 10 <= code.size(); ++at) {
		if (code[at] == cobop::PUSH_CONSTANT && code[at + 2] == cobop::PUSH_STATIC && code[at + 4] == cobop::DIV
		    && code[at + 5] == cobop::PUSH_CONSTANT && code[at + 7] == cobop::TURN)
			ops[at] = OP_FUSED_TURN_SPEED_BY_STATIC;
	}

	numStaticVars = numberOfStaticVars;
	BuildProgram(*this);
	// (TA:K sound names, VersionSignature 6, are not read: BAR has none)

	// create a reverse mapping (name->int)
	for (size_t i = 0, n = scriptNames.size(); i < n; ++i) {
		scriptMap[scriptNames[i]] = int(i);
	}

	// map common function names to indices. Recoil walks a hash map here, so
	// which of "QueryWeapon1" and "QueryPrimary" wins when a file has both is
	// arbitrary there; here the old name (listed last) wins.
	for (const auto& pair : CobScriptMap()) {
		const int fn = GetFunctionId(pair.first);

		if (fn < 0)
			continue;

		scriptIndex[size_t(pair.second)] = fn;
	}
	return true;
}

int CobFile::GetFunctionId(std::string_view fname) const {
	const auto i = scriptMap.find(fname);

	if (i != scriptMap.end())
		return i->second;

	return -1;
}

// ---- CCobThread --------------------------------------------------------------------

CobThread::CobThread(CobInstance* _cobInst) : cobInst(_cobInst), cobFile(_cobInst->cobFile) {
}

CobThread::~CobThread() {
	Stop();
}

CobThread& CobThread::operator=(CobThread&& t) noexcept {
	id = t.id;
	pc = t.pc;

	wakeTime = t.wakeTime;
	paramCount = t.paramCount;
	retCode = t.retCode;
	cbParam = t.cbParam;
	signalMask = t.signalMask;

	waitAxis = t.waitAxis;
	waitPiece = t.waitPiece;

	std::memcpy(luaArgs, t.luaArgs, sizeof(luaArgs));

	callStack = std::move(t.callStack);
	dataStack = std::move(t.dataStack);

	state = t.state;
	cbType = t.cbType;

	cobInst = t.cobInst; t.cobInst = nullptr;
	cobFile = t.cobFile; t.cobFile = nullptr;
	return *this;
}

void CobThread::Start(int functionId, int sigMask, const CobArgs& args, bool schedule) {
	state = Run;
	pc = cobFile->scriptOffsets[size_t(functionId)];

	paramCount = args[0];
	signalMask = sigMask;

	callStack.push_back({functionId, -1, 0});

	// copy arguments; args[0] holds the count
	// handled by InitStack if thread has a parent that STARTs it,
	// in which case args[0] is 0 and stack already contains data
	if (paramCount > 0) {
		const int n = std::min(paramCount, MAX_COB_ARGS);
		dataStack.assign(args.begin() + 1, args.begin() + 1 + n);
	}

	cobInst->Engine()->Stats().threadsStarted++;

	// add to scheduler
	if (schedule)
		cobInst->Engine()->Cob().ScheduleThread(this);
}

void CobThread::Stop() {
	if (cobInst == nullptr)
		return;

	if (cbType != CBNone)
		cobInst->ThreadCallback(cbType, retCode, cbParam);

	cobInst->RemoveThreadID(id);
	SetState(Dead);

	cobInst = nullptr;
	cobFile = nullptr;
}

const std::string& CobThread::GetName() const {
	return cobFile->scriptNames[size_t(callStack[0].functionId)];
}

int CobThread::CheckStack(unsigned int size, bool warn) {
	if (size <= dataStack.size())
		return int(size);

	if (warn) {
		const std::string msg = "stack-size mismatch: need " + std::to_string(size) + " but have " + std::to_string(dataStack.size())
			+ " arguments (too many passed to function or too few returned?)";
		ShowError(msg.c_str());
	}

	return int(dataStack.size());
}

void CobThread::InitStack(unsigned int n, CobThread* t) {
	// move n arguments from caller's stack onto our own
	for (unsigned int i = 0; i < n; ++i) {
		PushDataStack(t->PopDataStack());
	}
}

bool CobThread::Reschedule(CUnitScript::AnimType type) const {
	return ((state == WaitMove && type == CUnitScript::AMove) || (state == WaitTurn && type == CUnitScript::ATurn)
		|| (state == WaitScale && type == CUnitScript::AScale));
}

// GET_LONG_PC: Recoil reads with vector::at and would throw past the end;
// here the thread dies with a script error instead.
bool CobThread::GetLongPC(int& out) {
	if (pc < 0 || size_t(pc) >= cobFile->code.size()) {
		ShowError("program counter outside the script");
		state = Dead;
		return false;
	}
	out = cobFile->code[size_t(pc++)];
	return true;
}

// RunTranslated's answers to Tick
constexpr int kRunLoop = 0;         // look at the thread's state and place again
constexpr int kRunInterpret = 1;    // the interpreter runs the opcode at pc
constexpr int kRunTrue = 2;         // Tick returns true
[[maybe_unused]] constexpr int kRunFalse = 3;   // Tick returns false

#define GET_LONG_PC(var) do { if (!GetLongPC(var)) return false; } while (0)
// (in Tick: the same read from the script's code held in locals; the code
// never moves or changes size while a thread runs, only two opcodes are
// rewritten in place)
#define GET_LONG_PC_FAST(var) do { \
		if (size_t(pc) >= codeSize) { ShowError("program counter outside the script"); state = Dead; return false; } \
		(var) = code[size_t(pc++)]; \
	} while (0)
// script and piece tables are indexed unchecked in Recoil
#define CHECK_FUNCTION(fn) do { if ((fn) < 0 || size_t(fn) >= cobFile->scriptNames.size()) { ShowError("call of a script that does not exist"); state = Dead; return false; } } while (0)

bool CobThread::Tick() {
	using namespace cobop;

	if (IsDead())
		return false;

	state = Run;

	int r1 = 0, r2 = 0, r3 = 0, r4 = 0, r5 = 0, r6 = 0;
	CobEngine& cobEngine = cobInst->Engine()->Cob();
	ScriptStats& stats = cobInst->Engine()->Stats();
	const int* const code = cobFile->code.data();
	const uint8_t* const ops = cobFile->ops.data();
	const size_t codeSize = cobFile->code.size();
	// (counted here and added once, whichever way the thread leaves)
	struct OpCount {
		ScriptStats& stats;
		uint64_t n = 0;
		~OpCount() { stats.opcodesRun += n; }
	} opCount{stats};

	const int32_t* const blockAt = g_cobTranslation ? cobFile->program.blockAt.data() : nullptr;
	bool interpretOne = false;
	while (state == Run) {
		// (P8d) a translated block where the thread is, unless the last one sent it here
		if (blockAt != nullptr && !interpretOne && size_t(pc) < codeSize && blockAt[size_t(pc)] >= 0) {
			switch (RunTranslated(blockAt[size_t(pc)], opCount.n)) {
				case kRunLoop: continue;
				case kRunInterpret: interpretOne = true; break;
				case kRunTrue: return true;
				default: return false;
			}
		}
		interpretOne = false;
		if (size_t(pc) >= codeSize) {   // (also a negative pc)
			ShowError("program counter outside the script");
			state = Dead;
			return false;
		}
		if (opCount.n >= kCobTickOpBudget) {
			ShowError("runaway thread: opcode limit reached in one tick");
			state = Dead;
			return false;
		}
		const uint8_t op = ops[size_t(pc++)];
		opCount.n++;

		switch (op) {
			case OP_PUSH_CONSTANT: {
				GET_LONG_PC_FAST(r1);
				PushDataStack(r1);
			} break;
			case OP_SLEEP: {
				r1 = PopDataStack();
				wakeTime = cobEngine.GetCurrTime() + r1;
				state = Sleep;

				cobEngine.ScheduleThread(this);
				return true;
			} break;
			case OP_SPIN: {
				GET_LONG_PC_FAST(r1);
				GET_LONG_PC_FAST(r2);
				r3 = PopDataStack();         // speed
				r4 = PopDataStack();         // accel
				cobInst->Spin(r1, r2, r3, r4);
			} break;
			case OP_STOP_SPIN: {
				GET_LONG_PC_FAST(r1);
				GET_LONG_PC_FAST(r2);
				r3 = PopDataStack();         // decel

				cobInst->StopSpin(r1, r2, r3);
			} break;
			case OP_RETURN: {
				retCode = PopDataStack();

				if (LocalReturnAddr() == -1) {
					state = Dead;

					// leave values intact on stack in case caller wants to check them
					return false;
				}

				// return to caller
				pc = LocalReturnAddr();
				if (int(dataStack.size()) > LocalStackFrame())
					dataStack.shrink(size_t(std::max(LocalStackFrame(), 0)));

				callStack.pop_back();
			} break;

			case OP_SHADE: {
				GET_LONG_PC_FAST(r1);
			} break;
			case OP_DONT_SHADE: {
				GET_LONG_PC_FAST(r1);
			} break;
			case OP_CACHE: {
				GET_LONG_PC_FAST(r1);
			} break;
			case OP_DONT_CACHE: {
				GET_LONG_PC_FAST(r1);
			} break;

			case OP_SIGNATURE_LUA: {
				ShowError("BAD ACCESS: Entered a lua method reference.");
				state = Dead;
				return false;
			} break;

			case OP_BATCH_LUA: {
				DeferredCall();
				if (state == Dead) return false;
			} break;

			case OP_CALL: {
				GET_LONG_PC_FAST(r1);
				pc--;
				CHECK_FUNCTION(r1);

				if (cobFile->scriptNames[size_t(r1)].find("lua_") == 0) {
					cobFile->code[size_t(pc - 1)] = LUA_CALL;
					cobFile->ops[size_t(pc - 1)] = OP_LUA_CALL;
					LuaCall();
					if (state == Dead) return false;
					break;
				}

				cobFile->code[size_t(pc - 1)] = REAL_CALL;
				cobFile->ops[size_t(pc - 1)] = OP_REAL_CALL;

			} [[fallthrough]];
			case OP_REAL_CALL: {
				GET_LONG_PC_FAST(r1);
				GET_LONG_PC_FAST(r2);
				CHECK_FUNCTION(r1);

				// do not call zero-length functions
				if (cobFile->scriptLengths[size_t(r1)] == 0)
					break;

				if (callStack.size() >= kCobMaxCallDepth) {
					ShowError("call stack overflow: nested COB call limit reached");
					state = Dead;
					return false;
				}

				callStack.push_back({r1, pc, int(dataStack.size()) - r2});

				paramCount = r2;

				// call cobFile->scriptNames[r1]
				pc = cobFile->scriptOffsets[size_t(r1)];
			} break;
			case OP_LUA_CALL: {
				LuaCall();
				if (state == Dead) return false;
			} break;

			case OP_POP_STATIC: {
				GET_LONG_PC_FAST(r1);
				r2 = PopDataStack();

				if (static_cast<size_t>(r1) < cobInst->staticVars.size())
					cobInst->staticVars[size_t(r1)] = r2;
			} break;
			case OP_POP_STACK: {
				PopDataStack();
			} break;

			case OP_START: {
				GET_LONG_PC_FAST(r1);
				GET_LONG_PC_FAST(r2);
				CHECK_FUNCTION(r1);

				if (cobFile->scriptLengths[size_t(r1)] == 0)
					break;

				CobThread t(cobInst);

				t.SetID(cobEngine.GenThreadID());
				t.InitStack(unsigned(std::max(r2, 0)), this);
				t.Start(r1, signalMask, {{0}}, true);

				// calling AddThread directly might move <this>, defer it
				cobEngine.QueueAddThread(std::move(t));
			} break;

			case OP_CREATE_LOCAL_VAR: {
				if (paramCount == 0) {
					PushDataStack(0);
				} else {
					paramCount--;
				}
			} break;
			case OP_GET_UNIT_VALUE: {
				r1 = PopDataStack();
				if ((r1 >= cobval::LUA0) && (r1 <= cobval::LUA9)) {
					PushDataStack(luaArgs[r1 - cobval::LUA0]);
					break;
				}
				r1 = cobInst->GetUnitVal(r1, 0, 0, 0, 0);
				PushDataStack(r1);
			} break;

			case OP_JUMP_NOT_EQUAL: {
				GET_LONG_PC_FAST(r1);
				r2 = PopDataStack();

				if (r2 == 0)
					pc = r1;

			} break;
			case OP_JUMP: {
				GET_LONG_PC_FAST(r1);
				pc = r1;
			} break;

			case OP_POP_LOCAL_VAR: {
				GET_LONG_PC_FAST(r1);
				r2 = PopDataStack();
				const int slot = LocalStackFrame() + r1;
				if (slot < 0 || size_t(slot) >= dataStack.size()) {   // unchecked in Recoil
					ShowError("local variable outside the stack");
					state = Dead;
					return false;
				}
				dataStack[size_t(slot)] = r2;
			} break;
			case OP_PUSH_LOCAL_VAR: {
				GET_LONG_PC_FAST(r1);
				const int slot = LocalStackFrame() + r1;
				if (slot < 0 || size_t(slot) >= dataStack.size()) {
					ShowError("local variable outside the stack");
					state = Dead;
					return false;
				}
				r2 = dataStack[size_t(slot)];
				PushDataStack(r2);
			} break;

			case OP_BITWISE_AND: {
				r1 = PopDataStack();
				r2 = PopDataStack();
				PushDataStack(r1 & r2);
			} break;
			case OP_BITWISE_OR: {
				r1 = PopDataStack();
				r2 = PopDataStack();
				PushDataStack(r1 | r2);
			} break;
			case OP_BITWISE_XOR: {
				r1 = PopDataStack();
				r2 = PopDataStack();
				PushDataStack(r1 ^ r2);
			} break;
			case OP_BITWISE_NOT: {
				r1 = PopDataStack();
				PushDataStack(~r1);
			} break;

			case OP_EXPLODE: {
				GET_LONG_PC_FAST(r1);
				r2 = PopDataStack();
				cobInst->Explode(r1, r2);
			} break;

			case OP_PLAY_SOUND: {
				GET_LONG_PC_FAST(r1);
				r2 = PopDataStack();
				cobInst->PlayUnitSound(r1, r2);
			} break;

			case OP_PUSH_STATIC: {
				GET_LONG_PC_FAST(r1);

				if (static_cast<size_t>(r1) < cobInst->staticVars.size())
					PushDataStack(cobInst->staticVars[size_t(r1)]);
			} break;

			case OP_SET_NOT_EQUAL: {
				r1 = PopDataStack();
				r2 = PopDataStack();

				PushDataStack(int(r1 != r2));
			} break;
			case OP_SET_EQUAL: {
				r1 = PopDataStack();
				r2 = PopDataStack();

				PushDataStack(int(r1 == r2));
			} break;

			case OP_SET_LESS: {
				r2 = PopDataStack();
				r1 = PopDataStack();

				PushDataStack(int(r1 < r2));
			} break;
			case OP_SET_LESS_OR_EQUAL: {
				r2 = PopDataStack();
				r1 = PopDataStack();

				PushDataStack(int(r1 <= r2));
			} break;

			case OP_SET_GREATER: {
				r2 = PopDataStack();
				r1 = PopDataStack();

				PushDataStack(int(r1 > r2));
			} break;
			case OP_SET_GREATER_OR_EQUAL: {
				r2 = PopDataStack();
				r1 = PopDataStack();

				PushDataStack(int(r1 >= r2));
			} break;

			case OP_RAND: {
				r2 = PopDataStack();
				r1 = PopDataStack();
				stats.randCalls++;
				// gsRNG.NextInt(r2 - r1 + 1) + r1, in unsigned arithmetic as there
				r3 = int(cobInst->Engine()->Host().RandInt(uint32_t(r2) - uint32_t(r1) + 1u) + uint32_t(r1));
				PushDataStack(r3);
			} break;
			case OP_EMIT_SFX: {
				r1 = PopDataStack();
				GET_LONG_PC_FAST(r2);
				cobInst->EmitSfx(r1, r2);
			} break;
			case OP_MUL: {
				r1 = PopDataStack();
				r2 = PopDataStack();
				PushDataStack(int(uint32_t(r1) * uint32_t(r2)));
			} break;

			case OP_SIGNAL: {
				r1 = PopDataStack();
				cobInst->Signal(r1);
			} break;
			case OP_SET_SIGNAL_MASK: {
				r1 = PopDataStack();
				signalMask = r1;
			} break;

			case OP_TURN: {
				r2 = PopDataStack();
				r1 = PopDataStack();
				GET_LONG_PC_FAST(r3); // piece
				GET_LONG_PC_FAST(r4); // axis

				cobInst->Turn(r3, r4, r1, r2);
			} break;
			case OP_GET: {
				r5 = PopDataStack();
				r4 = PopDataStack();
				r3 = PopDataStack();
				r2 = PopDataStack();
				r1 = PopDataStack();
				if ((r1 >= cobval::LUA0) && (r1 <= cobval::LUA9)) {
					PushDataStack(luaArgs[r1 - cobval::LUA0]);
					break;
				}
				r6 = cobInst->GetUnitVal(r1, r2, r3, r4, r5);
				PushDataStack(r6);
			} break;
			case OP_ADD: {
				r2 = PopDataStack();
				r1 = PopDataStack();
				PushDataStack(int(uint32_t(r1) + uint32_t(r2)));
			} break;
			case OP_SUB: {
				r2 = PopDataStack();
				r1 = PopDataStack();
				r3 = int(uint32_t(r1) - uint32_t(r2));
				PushDataStack(r3);
			} break;

			case OP_DIV: {
				r2 = PopDataStack();
				r1 = PopDataStack();

				if (r2 != 0) {
					r3 = (r2 == -1) ? int(0u - uint32_t(r1)) : r1 / r2;
				} else {
					r3 = 1000; // infinity!
					ShowError("division by zero");
				}
				PushDataStack(r3);
			} break;
			case OP_MOD: {
				r2 = PopDataStack();
				r1 = PopDataStack();

				if (r2 != 0) {
					PushDataStack((r2 == -1) ? 0 : r1 % r2);
				} else {
					PushDataStack(0);
					ShowError("modulo division by zero");
				}
			} break;

			case OP_MOVE: {
				GET_LONG_PC_FAST(r1);
				GET_LONG_PC_FAST(r2);
				r4 = PopDataStack();
				r3 = PopDataStack();
				cobInst->Move(r1, r2, r3, r4);
			} break;
			case OP_MOVE_NOW: {
				GET_LONG_PC_FAST(r1);
				GET_LONG_PC_FAST(r2);
				r3 = PopDataStack();
				cobInst->MoveNow(r1, r2, r3);
			} break;
			case OP_TURN_NOW: {
				GET_LONG_PC_FAST(r1);
				GET_LONG_PC_FAST(r2);
				r3 = PopDataStack();
				cobInst->TurnNow(r1, r2, r3);
			} break;
			case OP_SCALE: {
				GET_LONG_PC_FAST(r1);
				r3 = PopDataStack();
				r2 = PopDataStack();
				cobInst->Scale(r1, r2, r3);
			} break;
			case OP_SCALE_NOW: {
				GET_LONG_PC_FAST(r1);
				r2 = PopDataStack();
				cobInst->ScaleNow(r1, r2);
			} break;

			case OP_WAIT_TURN: {
				GET_LONG_PC_FAST(r1);
				GET_LONG_PC_FAST(r2);

				if (cobInst->NeedsWait(CUnitScript::ATurn, r1, r2)) {
					state = WaitTurn;
					waitPiece = r1;
					waitAxis = r2;
					return true;
				}
			} break;
			case OP_WAIT_MOVE: {
				GET_LONG_PC_FAST(r1);
				GET_LONG_PC_FAST(r2);

				if (cobInst->NeedsWait(CUnitScript::AMove, r1, r2)) {
					state = WaitMove;
					waitPiece = r1;
					waitAxis = r2;
					return true;
				}
			} break;
			case OP_WAIT_SCALE: {
				GET_LONG_PC_FAST(r1);

				if (cobInst->NeedsWait(CUnitScript::AScale, r1, -1)) {
					state = WaitScale;
					waitPiece = r1;
					waitAxis = -1;
					return true;
				}
			} break;

			case OP_SET: {
				r2 = PopDataStack();
				r1 = PopDataStack();

				if ((r1 >= cobval::LUA0) && (r1 <= cobval::LUA9)) {
					luaArgs[r1 - cobval::LUA0] = r2;
					break;
				}

				cobInst->SetUnitVal(r1, r2);
			} break;

			case OP_ATTACH: {
				r3 = PopDataStack();
				r2 = PopDataStack();
				r1 = PopDataStack();
				cobInst->AttachUnit(r2, r1);
			} break;
			case OP_DROP: {
				r1 = PopDataStack();
				cobInst->DropUnit(r1);
			} break;

			// like bitwise ops, but only on values 1 and 0
			case OP_LOGICAL_NOT: {
				r1 = PopDataStack();
				PushDataStack(int(r1 == 0));
			} break;
			case OP_LOGICAL_AND: {
				r1 = PopDataStack();
				r2 = PopDataStack();
				PushDataStack(int(r1 && r2));
			} break;
			case OP_LOGICAL_OR: {
				r1 = PopDataStack();
				r2 = PopDataStack();
				PushDataStack(int(r1 || r2));
			} break;
			case OP_LOGICAL_XOR: {
				r1 = PopDataStack();
				r2 = PopDataStack();
				PushDataStack(int((!!r1) ^ (!!r2)));
			} break;

			case OP_HIDE: {
				GET_LONG_PC_FAST(r1);
				cobInst->SetVisibility(r1, false);
			} break;

			case OP_SHOW: {
				GET_LONG_PC_FAST(r1);

				int i;
				for (i = 0; i < MAX_WEAPONS_PER_UNIT; ++i)
					if (LocalFunctionID() == cobFile->scriptIndex[size_t(COBFN_FirePrimary + COBFN_Weapon_Funcs * i)])
						break;

				// if true, we are in a Fire-script and should show a special flare effect
				if (i < MAX_WEAPONS_PER_UNIT) {
					cobInst->ShowFlare(r1);
				} else {
					cobInst->SetVisibility(r1, true);
				}
			} break;

			case OP_FUSED_TURN_SPEED_BY_STATIC: {
				// PUSH_CONSTANT s, PUSH_STATIC v, DIV, PUSH_CONSTANT a, TURN p axis (in range: Load)
				const int v = code[size_t(pc) + 2];
				// The first push was charged above. Near the boundary decode the rest separately.
				if (opCount.n + 4 <= kCobTickOpBudget && static_cast<size_t>(v) < cobInst->staticVars.size() && cobInst->staticVars[size_t(v)] != 0) {
					const int by = cobInst->staticVars[size_t(v)];
					const int speed = code[size_t(pc)];
					r1 = (by == -1) ? int(0u - uint32_t(speed)) : speed / by;   // (DIV's r3, TURN's r1)
					r2 = code[size_t(pc) + 5];                                   // destination
					r3 = code[size_t(pc) + 7];                                   // piece
					r4 = code[size_t(pc) + 8];                                   // axis
					pc += 9;
					opCount.n += 4;
					cobInst->Turn(r3, r4, r1, r2);
					break;
				}
				GET_LONG_PC_FAST(r1);    // Interpret the first push and continue at the next opcode.
				PushDataStack(r1);
			} break;

			default: {
				ShowError("unknown opcode");
				state = Dead;
				return false;
			} break;
		}
	}

	// can arrive here as dead, through CobInstance::Signal()
	return (state != Dead);
}

#undef GET_LONG_PC
#undef GET_LONG_PC_FAST
#undef CHECK_FUNCTION

// (P8d) Runs translated blocks from `block` on, chaining through jumps, until a
// block ends at an opcode left to the interpreter, the thread yields or stops,
// or something is unusual; then pc and the data stack are as the interpreter
// would have them. Opcodes run are added to `opcodes` as Tick counts them.
// (Direct threading with labels as values ran the same instructions in the
// counters build, and its time could not be told apart here: a switch.)
int CobThread::RunTranslated(int32_t block, uint64_t& opcodes) {
	const CobProgram& prog = cobFile->program;
	const CobBlock* const blocks = prog.blocks.data();
	const CobUop* const uops = prog.uops.data();
	const int32_t* const blockAt = prog.blockAt.data();
	const size_t codeSize = prog.blockAt.size();
	CobEngine& cobEngine = cobInst->Engine()->Cob();

	int* d = dataStack.data();
	size_t n = dataStack.size();
	int* st = cobInst->staticVars.data();
	int64_t frame = 0;
	uint64_t count = 0;
	const CobUop* u = nullptr;
	int r1 = 0, r2 = 0, r3 = 0, r4 = 0, r5 = 0;
	int32_t to = 0;

#define COB_CASE(name) case name:
#define COB_DISPATCH() goto dispatch
	// the next uop, after w of the interpreter's opcodes
#define COB_NEXT(w) do { count += (w); ++u; COB_DISPATCH(); } while (0)
	// leave with pc and the stack's size set
#define COB_LEAVE(newPc, code) do { pc = (newPc); dataStack.set_size(n); opcodes += count; return (code); } while (0)
	// to a word: the block there, or the interpreter's loop
#define COB_JUMP(target, w) do { \
		to = (target); count += (w); \
		if (size_t(to) < codeSize && blockAt[size_t(to)] >= 0) { pc = to; block = blockAt[size_t(to)]; goto enter; } \
		COB_LEAVE(to, kRunLoop); \
	} while (0)
	// before a call out of the block (its opcodes counted): the thread as the
	// interpreter has it then
#define COB_SYNC(w) do { count += (w); pc = u->next; dataStack.set_size(n); } while (0)
	// after it: stop when the thread is no longer running; go back to the
	// interpreter's loop when the call changed the stack
#define COB_AFTER() do { \
		if (state != Run || dataStack.data() != d || dataStack.size() != n) { opcodes += count; return kRunLoop; } \
		st = cobInst->staticVars.data(); \
	} while (0)
#define COB_GO() do { ++u; COB_DISPATCH(); } while (0)

enter:
	{
		const CobBlock& B = blocks[block];
		// Includes direct block-to-block jumps. Fall back before any side effects.
		if (opcodes + count + uint64_t(B.opcodeCost) > kCobTickOpBudget) COB_LEAVE(pc, kRunInterpret);
		if (n < size_t(B.minDepth) || n + size_t(B.maxGrowth) > dataStack.capacity()) COB_LEAVE(pc, kRunInterpret);
		if (B.locals) {
			if (callStack.empty()) COB_LEAVE(pc, kRunInterpret);
			frame = callStack.back().stackTop;
			if (frame + B.localMin < 0 || int64_t(n) - frame <= int64_t(B.localNeed)) COB_LEAVE(pc, kRunInterpret);
		}
		u = uops + B.first;
	}
dispatch:
	switch (u->op) {
		COB_CASE(U_END) COB_LEAVE(u->at, kRunLoop);
		COB_CASE(U_NOP) COB_NEXT(1);
		COB_CASE(U_PUSHK) d[n++] = u->a; COB_NEXT(1);
		COB_CASE(U_PUSHS) d[n++] = st[u->a]; COB_NEXT(1);
		COB_CASE(U_PUSHL) d[n] = d[frame + u->a]; ++n; COB_NEXT(1);
		COB_CASE(U_POPL) --n; d[frame + u->a] = d[n]; COB_NEXT(1);
		COB_CASE(U_POPS) st[u->a] = d[--n]; COB_NEXT(1);
		COB_CASE(U_POP) --n; COB_NEXT(1);
		COB_CASE(U_ADD) --n; d[n - 1] = int(uint32_t(d[n - 1]) + uint32_t(d[n])); COB_NEXT(1);
		COB_CASE(U_SUB) --n; d[n - 1] = int(uint32_t(d[n - 1]) - uint32_t(d[n])); COB_NEXT(1);
		COB_CASE(U_MUL) --n; d[n - 1] = int(uint32_t(d[n]) * uint32_t(d[n - 1])); COB_NEXT(1);
		COB_CASE(U_DIV)
			r2 = d[n - 1]; r1 = d[n - 2];
			if (r2 == 0) COB_LEAVE(u->at, kRunInterpret);      // (its error message)
			--n; d[n - 1] = (r2 == -1) ? int(0u - uint32_t(r1)) : r1 / r2;
			COB_NEXT(1);
		COB_CASE(U_MOD)
			r2 = d[n - 1]; r1 = d[n - 2];
			if (r2 == 0) COB_LEAVE(u->at, kRunInterpret);
			--n; d[n - 1] = (r2 == -1) ? 0 : r1 % r2;
			COB_NEXT(1);
		COB_CASE(U_BAND) --n; d[n - 1] = d[n] & d[n - 1]; COB_NEXT(1);
		COB_CASE(U_BOR) --n; d[n - 1] = d[n] | d[n - 1]; COB_NEXT(1);
		COB_CASE(U_BXOR) --n; d[n - 1] = d[n] ^ d[n - 1]; COB_NEXT(1);
		COB_CASE(U_BNOT) d[n - 1] = ~d[n - 1]; COB_NEXT(1);
		COB_CASE(U_LAND) --n; d[n - 1] = int(d[n] && d[n - 1]); COB_NEXT(1);
		COB_CASE(U_LOR) --n; d[n - 1] = int(d[n] || d[n - 1]); COB_NEXT(1);
		COB_CASE(U_LXOR) --n; d[n - 1] = int((!!d[n]) ^ (!!d[n - 1])); COB_NEXT(1);
		COB_CASE(U_LNOT) d[n - 1] = int(d[n - 1] == 0); COB_NEXT(1);
		COB_CASE(U_SLT) --n; d[n - 1] = int(d[n - 1] < d[n]); COB_NEXT(1);
		COB_CASE(U_SLE) --n; d[n - 1] = int(d[n - 1] <= d[n]); COB_NEXT(1);
		COB_CASE(U_SGT) --n; d[n - 1] = int(d[n - 1] > d[n]); COB_NEXT(1);
		COB_CASE(U_SGE) --n; d[n - 1] = int(d[n - 1] >= d[n]); COB_NEXT(1);
		COB_CASE(U_SEQ) --n; d[n - 1] = int(d[n] == d[n - 1]); COB_NEXT(1);
		COB_CASE(U_SNE) --n; d[n - 1] = int(d[n] != d[n - 1]); COB_NEXT(1);
		COB_CASE(U_SIGMASK) signalMask = d[--n]; COB_NEXT(1);

		// PUSH_CONSTANT k / PUSH_STATIC v / PUSH_LOCAL_VAR x, then an operator (the pushed value is its right side)
		COB_CASE(U_ADDK) d[n - 1] = int(uint32_t(d[n - 1]) + uint32_t(u->a)); COB_NEXT(2);
		COB_CASE(U_SUBK) d[n - 1] = int(uint32_t(d[n - 1]) - uint32_t(u->a)); COB_NEXT(2);
		COB_CASE(U_MULK) d[n - 1] = int(uint32_t(u->a) * uint32_t(d[n - 1])); COB_NEXT(2);
		COB_CASE(U_DIVK) r1 = d[n - 1]; d[n - 1] = (u->a == -1) ? int(0u - uint32_t(r1)) : r1 / u->a; COB_NEXT(2);
		COB_CASE(U_MODK) d[n - 1] = (u->a == -1) ? 0 : d[n - 1] % u->a; COB_NEXT(2);
		COB_CASE(U_BANDK) d[n - 1] = u->a & d[n - 1]; COB_NEXT(2);
		COB_CASE(U_SLTK) d[n - 1] = int(d[n - 1] < u->a); COB_NEXT(2);
		COB_CASE(U_SLEK) d[n - 1] = int(d[n - 1] <= u->a); COB_NEXT(2);
		COB_CASE(U_SGTK) d[n - 1] = int(d[n - 1] > u->a); COB_NEXT(2);
		COB_CASE(U_SGEK) d[n - 1] = int(d[n - 1] >= u->a); COB_NEXT(2);
		COB_CASE(U_SEQK) d[n - 1] = int(u->a == d[n - 1]); COB_NEXT(2);
		COB_CASE(U_SNEK) d[n - 1] = int(u->a != d[n - 1]); COB_NEXT(2);
		COB_CASE(U_ADDS) d[n - 1] = int(uint32_t(d[n - 1]) + uint32_t(st[u->a])); COB_NEXT(2);
		COB_CASE(U_SUBS) d[n - 1] = int(uint32_t(d[n - 1]) - uint32_t(st[u->a])); COB_NEXT(2);
		COB_CASE(U_MULS) d[n - 1] = int(uint32_t(st[u->a]) * uint32_t(d[n - 1])); COB_NEXT(2);
		COB_CASE(U_DIVS)
			r2 = st[u->a]; r1 = d[n - 1];
			if (r2 == 0) COB_LEAVE(u->at, kRunInterpret);      // (PUSH_STATIC, then DIV's error)
			d[n - 1] = (r2 == -1) ? int(0u - uint32_t(r1)) : r1 / r2;
			COB_NEXT(2);
		COB_CASE(U_ADDL) d[n - 1] = int(uint32_t(d[n - 1]) + uint32_t(d[frame + u->a])); COB_NEXT(2);
		COB_CASE(U_SUBL) d[n - 1] = int(uint32_t(d[n - 1]) - uint32_t(d[frame + u->a])); COB_NEXT(2);
		COB_CASE(U_MULL) d[n - 1] = int(uint32_t(d[frame + u->a]) * uint32_t(d[n - 1])); COB_NEXT(2);
		COB_CASE(U_SEQL) d[n - 1] = int(d[frame + u->a] == d[n - 1]); COB_NEXT(2);
		COB_CASE(U_SNEL) d[n - 1] = int(d[frame + u->a] != d[n - 1]); COB_NEXT(2);

		COB_CASE(U_JMP) COB_JUMP(u->a, 1);
		COB_CASE(U_JMP2) COB_JUMP(u->b, 2);                     // PUSH_CONSTANT, JUMP_NOT_EQUAL: where it goes is known
		COB_CASE(U_JNE) COB_JUMP(d[--n] == 0 ? u->a : u->next, 1);
		// a comparison and JUMP_NOT_EQUAL: to b when it is false
		COB_CASE(U_JLT) n -= 2; COB_JUMP(d[n] < d[n + 1] ? u->next : u->b, 2);
		COB_CASE(U_JLE) n -= 2; COB_JUMP(d[n] <= d[n + 1] ? u->next : u->b, 2);
		COB_CASE(U_JGT) n -= 2; COB_JUMP(d[n] > d[n + 1] ? u->next : u->b, 2);
		COB_CASE(U_JGE) n -= 2; COB_JUMP(d[n] >= d[n + 1] ? u->next : u->b, 2);
		COB_CASE(U_JEQ) n -= 2; COB_JUMP(d[n] == d[n + 1] ? u->next : u->b, 2);
		COB_CASE(U_JNEQ) n -= 2; COB_JUMP(d[n] != d[n + 1] ? u->next : u->b, 2);
		COB_CASE(U_JLTK) --n; COB_JUMP(d[n] < u->a ? u->next : u->b, 3);
		COB_CASE(U_JLEK) --n; COB_JUMP(d[n] <= u->a ? u->next : u->b, 3);
		COB_CASE(U_JGTK) --n; COB_JUMP(d[n] > u->a ? u->next : u->b, 3);
		COB_CASE(U_JGEK) --n; COB_JUMP(d[n] >= u->a ? u->next : u->b, 3);
		COB_CASE(U_JEQK) --n; COB_JUMP(d[n] == u->a ? u->next : u->b, 3);
		COB_CASE(U_JNEK) --n; COB_JUMP(d[n] != u->a ? u->next : u->b, 3);
		COB_CASE(U_JEQL) --n; COB_JUMP(d[frame + u->a] == d[n] ? u->next : u->b, 3);
		COB_CASE(U_JNEL) --n; COB_JUMP(d[frame + u->a] != d[n] ? u->next : u->b, 3);
		COB_CASE(U_JNZ) --n; COB_JUMP(d[n] == 0 ? u->next : u->b, 2);   // LOGICAL_NOT, JUMP_NOT_EQUAL

		COB_CASE(U_GUVK)
			r1 = u->a;
			if ((r1 >= cobval::LUA0) && (r1 <= cobval::LUA9)) { d[n++] = luaArgs[r1 - cobval::LUA0]; COB_NEXT(2); }
			COB_SYNC(2);
			goto unitValue;
		COB_CASE(U_GUV)
			r1 = d[--n];
			if ((r1 >= cobval::LUA0) && (r1 <= cobval::LUA9)) { d[n++] = luaArgs[r1 - cobval::LUA0]; COB_NEXT(1); }
			COB_SYNC(1);
		unitValue:
			r1 = cobInst->GetUnitVal(r1, 0, 0, 0, 0);
			if (state != Run || dataStack.data() != d || dataStack.size() != n) { PushDataStack(r1); opcodes += count; return kRunLoop; }
			st = cobInst->staticVars.data();
			d[n++] = r1;
			COB_GO();
		COB_CASE(U_GET)
			r5 = d[n - 1]; r4 = d[n - 2]; r3 = d[n - 3]; r2 = d[n - 4]; r1 = d[n - 5]; n -= 5;
			if ((r1 >= cobval::LUA0) && (r1 <= cobval::LUA9)) { d[n++] = luaArgs[r1 - cobval::LUA0]; COB_NEXT(1); }
			COB_SYNC(1);
			r1 = cobInst->GetUnitVal(r1, r2, r3, r4, r5);
			if (state != Run || dataStack.data() != d || dataStack.size() != n) { PushDataStack(r1); opcodes += count; return kRunLoop; }
			st = cobInst->staticVars.data();
			d[n++] = r1;
			COB_GO();
		COB_CASE(U_TURN)
			r2 = d[n - 1]; r1 = d[n - 2]; n -= 2;
			COB_SYNC(1);
			cobInst->Turn(u->a, u->b, r1, r2);
			COB_AFTER(); COB_GO();
		COB_CASE(U_FTURN) {
			const int32_t* e = prog.extra.data() + u->a;     // static, speed, destination, piece, axis
			const int by = st[e[0]];
			if (by == 0) COB_LEAVE(u->at, kRunInterpret);    // the five one by one
			r1 = (by == -1) ? int(0u - uint32_t(e[1])) : e[1] / by;
			COB_SYNC(5);
			cobInst->Turn(e[3], e[4], r1, e[2]);
			COB_AFTER(); COB_GO();
		}
		COB_CASE(U_MOVE)
			r4 = d[n - 1]; r3 = d[n - 2]; n -= 2;
			COB_SYNC(1);
			cobInst->Move(u->a, u->b, r3, r4);
			COB_AFTER(); COB_GO();
		COB_CASE(U_SPIN)
			r3 = d[n - 1]; r4 = d[n - 2]; n -= 2;
			COB_SYNC(1);
			cobInst->Spin(u->a, u->b, r3, r4);
			COB_AFTER(); COB_GO();
		COB_CASE(U_STOPSPIN)
			r3 = d[--n];
			COB_SYNC(1);
			cobInst->StopSpin(u->a, u->b, r3);
			COB_AFTER(); COB_GO();
		COB_CASE(U_TURNNOW)
			r3 = d[--n];
			COB_SYNC(1);
			cobInst->TurnNow(u->a, u->b, r3);
			COB_AFTER(); COB_GO();
		COB_CASE(U_MOVENOW)
			r3 = d[--n];
			COB_SYNC(1);
			cobInst->MoveNow(u->a, u->b, r3);
			COB_AFTER(); COB_GO();
		COB_CASE(U_EMITSFX)
			r1 = d[--n];
			COB_SYNC(1);
			cobInst->EmitSfx(r1, u->a);
			COB_AFTER(); COB_GO();
		COB_CASE(U_SIGNAL)
			r1 = d[--n];
			COB_SYNC(1);
			cobInst->Signal(r1);
			COB_AFTER(); COB_GO();
		COB_CASE(U_HIDE)
			COB_SYNC(1);
			cobInst->SetVisibility(u->a, false);
			COB_AFTER(); COB_GO();
		COB_CASE(U_SHOW) {
			COB_SYNC(1);
			int i;
			for (i = 0; i < MAX_WEAPONS_PER_UNIT; ++i)
				if (LocalFunctionID() == cobFile->scriptIndex[size_t(COBFN_FirePrimary + COBFN_Weapon_Funcs * i)])
					break;
			if (i < MAX_WEAPONS_PER_UNIT) cobInst->ShowFlare(u->a); else cobInst->SetVisibility(u->a, true);
			COB_AFTER(); COB_GO();
		}
		COB_CASE(U_EXPLODE)
			r2 = d[--n];
			COB_SYNC(1);
			cobInst->Explode(u->a, r2);
			COB_AFTER(); COB_GO();
		COB_CASE(U_SLEEPK)
			r1 = u->a;
			COB_SYNC(2);
			goto sleep;
		COB_CASE(U_SLEEP)
			r1 = d[--n];
			COB_SYNC(1);
		sleep:
			wakeTime = cobEngine.GetCurrTime() + r1;
			state = Sleep;
			cobEngine.ScheduleThread(this);
			opcodes += count;
			return kRunTrue;
		COB_CASE(U_WAITTURN) COB_CASE(U_WAITMOVE) {
			COB_SYNC(1);
			const bool turn = u->op == U_WAITTURN;
			if (cobInst->NeedsWait(turn ? CUnitScript::ATurn : CUnitScript::AMove, u->a, u->b)) {
				state = turn ? WaitTurn : WaitMove;
				waitPiece = u->a;
				waitAxis = u->b;
				opcodes += count;
				return kRunTrue;
			}
			COB_AFTER(); COB_GO();
		}
		default: COB_LEAVE(u->at, kRunInterpret);
	}
#undef COB_CASE
#undef COB_DISPATCH
#undef COB_NEXT
#undef COB_LEAVE
#undef COB_JUMP
#undef COB_SYNC
#undef COB_AFTER
#undef COB_GO
}

void CobThread::ShowError(const char* msg) {
	if ((errorCounter = std::max(errorCounter - 1, 0)) == 0)
		return;
	if (cobInst == nullptr) return;

	std::string text = msg;
	if (!callStack.empty() && cobFile != nullptr) {
		const int fn = LocalFunctionID();
		const std::string func = (fn >= 0 && size_t(fn) < cobFile->scriptNames.size()) ? cobFile->scriptNames[size_t(fn)] : "?";
		text += " (in " + cobFile->name + ":" + func + " at " + std::to_string(pc - 1) + ")";
	}
	cobInst->ReportError(text);
}

// BATCH_LUA: a call into unsynced Lua, run after the script tick in Recoil.
void CobThread::DeferredCall() {
	int r1 = 0, r2 = 0;   // script id, arg count
	if (!GetLongPC(r1) || !GetLongPC(r2)) return;

	// check script index validity
	if (static_cast<size_t>(r1) >= cobFile->luaScripts.size()) {
		retCode = 0;
	} else {
		cobInst->Emit(ScriptEvent::DeferredLuaCall, r2, 0, 0, 0, cobFile->luaScripts[size_t(r1)]);
		// always succeeds
		retCode = 1;
	}

	// CCobStackGuard: clean the arguments from the stack on exit
	const int size = int(dataStack.size());
	if (r2 >= size) dataStack.clear(); else if (r2 > 0) dataStack.shrink(size_t(size - r2));
}

// call-script lua_X(...): a synchronous call into BAR's synced Lua.
void CobThread::LuaCall() {
	int r1 = 0, r2 = 0;   // script id, arg count
	if (!GetLongPC(r1) || !GetLongPC(r2)) return;

	// setup the parameter array
	const int size = static_cast<int>(dataStack.size());
	const int argCount = std::min(r2, MAX_LUA_COB_ARGS);
	const int start = std::max(0, size - r2);
	const int end = std::min(size, start + argCount);

	for (int a = 0, i = start; i < end; i++) {
		luaArgs[a++] = dataStack[size_t(i)];
	}

	// check script index validity
	if (static_cast<size_t>(r1) >= cobFile->luaScripts.size()) {
		luaArgs[0] = 0; // failure
	} else {
		const std::string& fn = cobFile->luaScripts[size_t(r1)];
		// (b, c: its first two arguments, for a client: FX-26's script lights)
		cobInst->Emit(ScriptEvent::LuaCall, argCount, argCount > 0 ? luaArgs[0] : 0, argCount > 1 ? luaArgs[1] : 0, 0, fn);
		// CLuaHandle::Cob2Lua: a missing function or an error leaves status 0
		if (!cobInst->Engine()->Host().LuaCall(fn, cobInst->GetUnitId(), argCount, luaArgs))
			luaArgs[0] = 0;
		retCode = luaArgs[0];
	}

	// CCobStackGuard
	const int sizeNow = int(dataStack.size());
	if (r2 >= sizeNow) dataStack.clear(); else if (r2 > 0) dataStack.shrink(size_t(sizeNow - r2));
}

void CobThread::AnimFinished(CUnitScript::AnimType type, int piece, int axis) {
	if (piece != waitPiece || axis != waitAxis)
		return;

	if (!Reschedule(type))
		return;

	state = Run;
	waitPiece = -1;
	waitAxis = -1;

	cobInst->Engine()->Cob().ScheduleThread(this);
}

void CobThread::HashState(StateSink& sink) const {
	sink.Put(id,
	         cobInst != nullptr ? cobInst->GetUnitId() : -1,
	         pc, wakeTime, paramCount, retCode,
	         cbParam, signalMask, waitAxis, waitPiece,
	         int(state), int(cbType));
	for (int a : luaArgs) sink.Put(a);
	sink.Put(int32_t(callStack.size()));
	for (const CallInfo& ci : callStack) { sink.Put(ci.functionId); sink.Put(ci.returnAddr); sink.Put(ci.stackTop); }
	sink.Put(int32_t(dataStack.size()));
	for (int v : dataStack) sink.Put(v);
}

// ---- the threads ----

CobThread& CobThreadTable::Get(int id) {
	if (CobThread* t = Find(id)) return *t;
	if ((count_ + 1) * 2 > cells_.size()) {
		std::vector<Cell> old(std::max<size_t>(64, cells_.size() * 2));
		old.swap(cells_);
		for (const Cell& c : old) {
			if (c.thread == nullptr) continue;
			size_t i = Home(c.id);
			while (cells_[i].thread != nullptr) i = (i + 1) & (cells_.size() - 1);
			cells_[i] = c;
		}
	}
	if (free_.empty()) {
		pool_.push_back(std::make_unique<CobThread>());
		free_.push_back(pool_.back().get());
	}
	CobThread* const t = free_.back();
	free_.pop_back();
	size_t i = Home(id);
	while (cells_[i].thread != nullptr) i = (i + 1) & (cells_.size() - 1);
	cells_[i] = {id, t};
	++count_;
	return *t;
}

void CobThreadTable::Erase(int id) {
	if (cells_.empty()) return;
	const size_t mask = cells_.size() - 1;
	size_t i = Home(id);
	while (cells_[i].id != id || cells_[i].thread == nullptr) {
		if (cells_[i].thread == nullptr) return;
		i = (i + 1) & mask;
	}
	CobThread* const t = cells_[i].thread;
	// close the gap: whatever probed past it moves up
	for (size_t j = (i + 1) & mask; cells_[j].thread != nullptr; j = (j + 1) & mask) {
		const size_t home = Home(cells_[j].id);
		if (((j - home) & mask) >= ((j - i) & mask)) { cells_[i] = cells_[j]; i = j; }
	}
	cells_[i] = Cell();
	--count_;
	t->Stop();
	*t = CobThread();
	t->errorCounter = 100;
	free_.push_back(t);
}

void CobThreadTable::Clear() {
	cells_.clear();
	count_ = 0;
	free_.clear();
	pool_.clear();
}

std::vector<const CobThread*> CobThreadTable::InOrder() const {
	std::vector<const CobThread*> all;
	all.reserve(count_);
	for (const Cell& c : cells_) if (c.thread != nullptr) all.push_back(c.thread);
	std::sort(all.begin(), all.end(), [](const CobThread* a, const CobThread* b) { return a->id < b->id; });
	return all;
}

// ---- CCobEngine --------------------------------------------------------------------

void CobEngine::Init() {
	// owners may already be gone; make sure no callback runs
	threads_.ForEach([](CobThread& t) { t.MakeGarbage(); });
	for (CobThread& t : tickAddedThreads_) t.MakeGarbage();
	threads_.Clear();
	tickAddedThreads_.clear();
	tickRemovedThreads_.clear();
	runningThreadIDs_.clear();
	waitingThreadIDs_.clear();
	sleepingThreadIDs_.clear();
	curThread_ = nullptr;
	currentTime_ = 0;
	threadCounter_ = 0;
}

CobThread* CobEngine::GetThread(int threadID) {
	return threads_.Find(threadID);
}

int CobEngine::AddThread(CobThread&& thread) {
	if (thread.GetID() == -1)
		thread.SetID(GenThreadID());

	CobInstance* o = thread.cobInst;
	CobThread& t = threads_.Get(thread.GetID());

	// move thread into registry, hand its ID to owner
	t = std::move(thread);
	if (o != nullptr) o->AddThreadID(t.GetID());

	return (t.GetID());
}

bool CobEngine::RemoveThread(int threadID) {
	CobThread* const thread = threads_.Find(threadID);

	if (thread != nullptr) {
		if (curThread_ == thread) curThread_ = nullptr;
		if (threadID == tickingThreadID_) {
			// A thread removed from inside its own Tick: "set ACTIVATION to 0"
			// calls Deactivate, which signals the caller; CCobInstance::RealCall
			// ends in ProcessQueuedThreads, which erases what was signalled.
			// Recoil's erase runs the destructor (the callback, off the owner's
			// list, Dead) and leaves the slot of its hash map in place; Tick
			// then reads Dead there and stops after this opcode, unless another
			// thread took the slot meanwhile (undefined). The same here, with the
			// memory kept until the Tick is over (TickThread).
			thread->Stop();
			thread->SetState(CobThread::Dead);      // (Stop does nothing without an owner)
			return true;
		}
		threads_.Erase(threadID);
		return true;
	}

	return false;
}

void CobEngine::ProcessQueuedThreads() {
	// Remove threads killed during Tick by other thread (SIGNAL), we do it
	// here as nothing is actively referencing any thread's memory here.
	// (that does not hold for a script call made from inside a thread's own
	// Tick, which gets here too: see RemoveThread)
	if (tickRemovedThreads_.empty() && tickAddedThreads_.empty()) return;
	std::vector<int> removed;
	removed.swap(tickRemovedThreads_);
	for (const int threadID : removed) RemoveThread(threadID);

	// move new threads spawned by START into threadInstances;
	// their ID's will already have been scheduled into either
	// waitingThreadIDs or sleepingThreadIDs
	for (size_t i = 0; i < tickAddedThreads_.size(); ++i) {
		// the owner may have been destroyed since the thread was queued
		if (tickAddedThreads_[i].cobInst == nullptr) continue;
		AddThread(std::move(tickAddedThreads_[i]));
	}

	tickAddedThreads_.clear();
}

// a thread wants to continue running at a later time, and adds itself to the scheduler
void CobEngine::ScheduleThread(const CobThread* thread) {
	switch (thread->GetState()) {
		case CobThread::Run: {
			waitingThreadIDs_.push_back(thread->GetID());
		} break;
		case CobThread::Sleep: {
			sleepingThreadIDs_.emplace_back(thread->GetWakeTime(), thread->GetID());
			std::push_heap(sleepingThreadIDs_.begin(), sleepingThreadIDs_.end(), std::greater<>());
		} break;
		default: {
		} break;
	}
}

void CobEngine::TickThread(CobThread* thread) {
	// for error messages originating in CUnitScript
	curThread_ = thread;

	// NB: threadID is still in <runningThreadIDs> here, TickRunningThreads clears it
	if (thread != nullptr) {
		const int threadID = thread->GetID();
		tickingThreadID_ = threadID;               // (threads of the engine's lists do not nest)
		const bool alive = thread->Tick();
		tickingThreadID_ = -1;
		if (!alive) RemoveThread(threadID);
	}

	curThread_ = nullptr;
}

void CobEngine::WakeSleepingThreads() {
	const auto popFirst = [this] {
		std::pop_heap(sleepingThreadIDs_.begin(), sleepingThreadIDs_.end(), std::greater<>());
		sleepingThreadIDs_.pop_back();
	};
	// check on the sleeping threads, remove any whose owner died
	while (!sleepingThreadIDs_.empty()) {
		CobThread* zzzThread = GetThread(sleepingThreadIDs_.front().second);

		if (zzzThread == nullptr) {
			popFirst();
			continue;
		}

		// not yet time to execute this thread or any subsequent sleepers
		if (zzzThread->GetWakeTime() >= currentTime_)
			break;

		// remove executing thread from the queue
		popFirst();

		// wake up the thread and tick it (if not dead)
		// this can quite possibly re-add the thread to <sleepingThreadIDs>
		// again, but any thread is guaranteed to sleep for at least 1 tick
		switch (zzzThread->GetState()) {
			case CobThread::Sleep: {
				zzzThread->SetState(CobThread::Run);
				TickThread(zzzThread);
			} break;
			case CobThread::Dead: {
				RemoveThread(zzzThread->GetID());
			} break;
			default: {
			} break;
		}
	}
}

void CobEngine::TickRunningThreads() {
	// advance all currently running threads
	for (size_t i = 0; i < runningThreadIDs_.size(); ++i) {
		TickThread(GetThread(runningThreadIDs_[i]));
	}

	// a thread can never go from running->running, so clear the list
	runningThreadIDs_.clear();

	// prepare threads that will run next frame
	std::swap(runningThreadIDs_, waitingThreadIDs_);
}

void CobEngine::Tick(int deltaTime) {
	currentTime_ += deltaTime;

	TickRunningThreads();
	ProcessQueuedThreads();

	WakeSleepingThreads();
	ProcessQueuedThreads();
}

void CobEngine::ShowScriptError(const std::string& msg) {
	if (curThread_ != nullptr) {
		curThread_->ShowError(msg.c_str());
		return;
	}
	ScriptStats& stats = owner_->Stats();
	stats.scriptErrors++;
	stats.lastError = msg + " (outside script execution)";
}

void CobEngine::HashState(StateSink& sink) const {
	sink.Put(currentTime_,
	         threadCounter_,
	         int32_t(threads_.Size()));
	if (sink.Old()) {
		for (const CobThread* t : threads_.InOrder()) t->HashState(sink);
	} else {                                        // (in no order: an id is one thread's)
		threads_.ForEach([&sink](const CobThread& t) {
			StateSink one(STATE_HASH_VERSION);
			t.HashState(one);
			sink.Add(one);
		});
		sink.Added();
	}
	sink.Put(int32_t(tickAddedThreads_.size()));
	for (const CobThread& t : tickAddedThreads_) t.HashState(sink);
	sink.Put(int32_t(runningThreadIDs_.size()));
	for (int id : runningThreadIDs_) sink.Put(id);
	sink.Put(int32_t(waitingThreadIDs_.size()));
	for (int id : waitingThreadIDs_) sink.Put(id);
	sink.Put(int32_t(sleepingThreadIDs_.size()));
	if (sink.Old()) {
		std::vector<std::pair<int, int>> sleeping = sleepingThreadIDs_;
		std::sort(sleeping.begin(), sleeping.end());
		for (const auto& s : sleeping) { sink.Put(s.first); sink.Put(s.second); }
	} else {
		for (const auto& sleeper : sleepingThreadIDs_) sink.AddPair(sleeper.first, sleeper.second);
		sink.Added();
	}
}

// ---- CCobInstance ------------------------------------------------------------------

CobInstance::CobInstance(UnitScriptEngine* engine, CobFile* cob, int unitId, const ModelDef* model)
	: CUnitScript(engine, unitId), cobFile(cob) {
	localModel.SetModel(model);

	// InitCommon
	MapScriptToModelPieces();
	hasSetSFXOccupy_ = HasFunction(COBFN_SetSFXOccupy);
	hasRockUnit_ = HasFunction(COBFN_RockUnit);
	hasStartBuilding_ = HasFunction(COBFN_StartBuilding);

	staticVars.assign(size_t(std::max(cobFile->numStaticVars, 0)), 0);
}

CobInstance::~CobInstance() {
	CobEngine& cobEngine = engine_->Cob();
	// delete our threads, make sure callbacks do not run
	while (!threadIDs.empty()) {
		CobThread* t = cobEngine.GetThread(threadIDs.back());

		if (t != nullptr) {
			t->MakeGarbage();
			cobEngine.RemoveThread(t->GetID());
		}

		threadIDs.pop_back();
	}
}

bool CobInstance::RemoveThreadID(int threadID) {
	const auto it = std::find(threadIDs.begin(), threadIDs.end(), threadID);

	if (it == threadIDs.end())
		return false;

	threadIDs.erase(it);
	return true;
}

bool CobInstance::HasFunction(int id) const {
	return (id >= 0 && int(cobFile->scriptIndex.size()) > id && cobFile->scriptIndex[size_t(id)] >= 0);
}

void CobInstance::MapScriptToModelPieces() {
	const std::vector<std::string>& pieceNames = cobFile->pieceNames; // already in lowercase!
	std::vector<LocalModelPiece>& lmodelPieces = localModel.pieces;

	pieces.clear();
	pieces.reserve(pieceNames.size());

	// clear the default assumed 1:1 mapping
	for (LocalModelPiece& lp : lmodelPieces) lp.scriptPieceIndex = -1;

	for (size_t scriptPieceNum = 0; scriptPieceNum < pieceNames.size(); scriptPieceNum++) {
		size_t lmodelPieceNum;

		// Map this piecename to an index in the script's pieceinfo
		for (lmodelPieceNum = 0; lmodelPieceNum < lmodelPieces.size(); lmodelPieceNum++) {
			if (localModel.def->pieces[lmodelPieceNum].name == pieceNames[scriptPieceNum])
				break;
		}

		// Not found? Try lowercase
		if (lmodelPieceNum == lmodelPieces.size()) {
			for (lmodelPieceNum = 0; lmodelPieceNum < lmodelPieces.size(); lmodelPieceNum++) {
				if (ScriptLibrary::Lower(localModel.def->pieces[lmodelPieceNum].name) == pieceNames[scriptPieceNum])
					break;
			}
		}

		// Did we find it?
		if (lmodelPieceNum < lmodelPieces.size()) {
			lmodelPieces[lmodelPieceNum].scriptPieceIndex = int16_t(scriptPieceNum);
			pieces.push_back(int(lmodelPieceNum));
		} else {
			pieces.push_back(-1);
		}
	}
}

int CobInstance::GetFunctionId(std::string_view fname) const {
	return cobFile->GetFunctionId(fname);
}

bool CobInstance::HasBlockShot(int weaponNum) const {
	return HasFunction(COBFN_BlockShot + COBFN_Weapon_Funcs * weaponNum);
}

bool CobInstance::HasTargetWeight(int weaponNum) const {
	return HasFunction(COBFN_TargetWeight + COBFN_Weapon_Funcs * weaponNum);
}

// COB units and axes -> CUnitScript (the "COBWTF" sign flips are Recoil's)
void CobInstance::Spin(int piece, int axis, int speed, int accel) {
	if (axis == 2)
		speed = -speed;
	CUnitScript::Spin(piece, axis, speed * TAANG2RAD, accel * TAANG2RAD);
}
void CobInstance::StopSpin(int piece, int axis, int decel) {
	CUnitScript::StopSpin(piece, axis, decel * TAANG2RAD);
}
void CobInstance::Turn(int piece, int axis, int speed, int destination) {
	if (axis == 2)
		destination = -destination;
	CUnitScript::Turn(piece, axis, speed * TAANG2RAD, destination * TAANG2RAD);
}
void CobInstance::TurnNow(int piece, int axis, int destination) {
	if (axis == 2)
		destination = -destination;
	CUnitScript::TurnNow(piece, axis, destination * TAANG2RAD);
}
void CobInstance::Move(int piece, int axis, int speed, int destination) {
	if (axis == 0)
		destination = -destination;
	CUnitScript::Move(piece, axis, speed * COBSCALE_INV, destination * COBSCALE_INV);
}
void CobInstance::MoveNow(int piece, int axis, int destination) {
	if (axis == 0)
		destination = -destination;
	CUnitScript::MoveNow(piece, axis, destination * COBSCALE_INV);
}
void CobInstance::Scale(int piece, int speed, int destination) {
	CUnitScript::Scale(piece, speed * COBSCALE_INV, destination * COBSCALE_INV);
}
void CobInstance::ScaleNow(int piece, int destination) {
	CUnitScript::ScaleNow(piece, destination * COBSCALE_INV);
}

void CobInstance::Create() {
	const int maxReloadMs = 1000 * maxReloadFrames / GAME_SPEED;

	Call(COBFN_Create);
	Call(COBFN_SetMaxReloadTime, maxReloadMs);
}

void CobInstance::Killed(float recentDamage, float maxHealth) {
	CobArgs callinArgs;

	callinArgs[0] = 2;
	callinArgs[1] = ToInt(recentDamage / maxHealth * 100);
	callinArgs[2] = 0;

	Call(COBFN_Killed, callinArgs, CobThread::CBKilled, 0, nullptr);
}

void CobInstance::WindChanged(float heading, float speed) {
	Call(COBFN_SetSpeed, ToInt(speed * 3000.0f));
	Call(COBFN_SetDirection, int16_t(ToInt(heading * RAD2TAANG)));
}

void CobInstance::ExtractionRateChanged(float speed) {
	Call(COBFN_SetSpeed, ToInt(speed * 500.0f));

	if (!state_.activated)
		return;

	Call(COBFN_Go);
}

// rockDir: in the unit's space, already scaled by 500 (CCobInstance::WorldRockUnit)
void CobInstance::RockUnit(const Vec3& rockDir) {
	CobArgs callinArgs;

	callinArgs[0] = 2;
	callinArgs[1] = ToInt(rockDir.z);
	callinArgs[2] = ToInt(rockDir.x);

	Call(COBFN_RockUnit, callinArgs);
}

// hitDir: in the unit's space, already scaled by 500 (CCobInstance::WorldHitByWeapon)
void CobInstance::HitByWeapon(const Vec3& hitDir, int weaponDefId, float& inoutDamage) {
	CobArgs callinArgs;

	callinArgs[0] = 2;
	callinArgs[1] = ToInt(hitDir.z);
	callinArgs[2] = ToInt(hitDir.x);

	if (HasFunction(COBFN_HitByWeaponId)) {
		callinArgs[0] = 4;
		callinArgs[3] = weaponDefId;
		callinArgs[4] = ToInt(100 * inoutDamage);
		// weaponHitMod, not an actual arg
		callinArgs[MAX_COB_ARGS] = 1;

		Call(COBFN_HitByWeaponId, callinArgs, CobThread::CBNone, 0, &callinArgs[MAX_COB_ARGS]);

		inoutDamage *= (callinArgs[MAX_COB_ARGS] * 0.01f);
	} else {
		Call(COBFN_HitByWeapon, callinArgs);
	}
}

void CobInstance::SetSFXOccupy(int curTerrainType) {
	Call(COBFN_SetSFXOccupy, curTerrainType);
}

void CobInstance::QueryLandingPads(std::vector<int>& outPieces) {
	CobArgs callinArgs;
	callinArgs.fill(0);

	callinArgs[0] = 1;
	callinArgs[1] = MAX_COB_ARGS; // default max pad count

	if (HasFunction(COBFN_QueryLandingPadCount)) {
		// query the count
		Call(COBFN_QueryLandingPadCount, callinArgs);

		// setup count as first arg for next query
		callinArgs[1] = callinArgs[0];
		callinArgs[0] = 1;
	}

	const int maxPadCount = std::clamp(callinArgs[1], 0, int(MAX_COB_ARGS));

	// query the pieces
	Call(COBFN_QueryLandingPad, callinArgs);

	outPieces.assign(callinArgs.begin(), callinArgs.begin() + maxPadCount);
}

void CobInstance::BeginTransport(float transporteeModelHeight) {
	// COB uses model height to identify units
	Call(COBFN_BeginTransport, ToInt(transporteeModelHeight * 65536));
}

int CobInstance::QueryTransport(float transporteeModelHeight) {
	CobArgs callinArgs;

	callinArgs[0] = 2;
	callinArgs[1] = 0;
	callinArgs[2] = ToInt(transporteeModelHeight * 65536);

	Call(COBFN_QueryTransport, callinArgs);
	return callinArgs[0];
}

void CobInstance::TransportPickup(int transporteeId) {
	// here COB uses unitIDs instead of model height
	Call(COBFN_TransportPickup, transporteeId);
}

void CobInstance::TransportDrop(int transporteeId, const Vec3& pos) {
	CobArgs callinArgs;

	callinArgs[0] = 2;
	callinArgs[1] = transporteeId;
	callinArgs[2] = PackXZ(pos.x, pos.z);

	Call(COBFN_TransportDrop, callinArgs);
}

void CobInstance::StartBuilding(float heading, float pitch) {
	CobArgs callinArgs;

	callinArgs[0] = 2;
	callinArgs[1] = int16_t(ToInt(heading * RAD2TAANG));
	callinArgs[2] = int16_t(ToInt(pitch * RAD2TAANG));

	Call(COBFN_StartBuilding, callinArgs);
}

int CobInstance::QueryNanoPiece() {
	CobArgs callinArgs;

	callinArgs[0] = 1;
	callinArgs[1] = -1;

	Call(COBFN_QueryNanoPiece, callinArgs);
	return callinArgs[0];
}

int CobInstance::QueryBuildInfo() {
	CobArgs callinArgs;

	callinArgs[0] = 1;
	callinArgs[1] = -1;

	Call(COBFN_QueryBuildInfo, callinArgs);
	return callinArgs[0];
}

int CobInstance::QueryWeapon(int weaponNum) {
	CobArgs callinArgs;

	callinArgs[0] = 1;
	callinArgs[1] = -1;

	Call(COBFN_QueryPrimary + COBFN_Weapon_Funcs * weaponNum, callinArgs);
	return callinArgs[0];
}

void CobInstance::AimWeapon(int weaponNum, float heading, float pitch) {
	CobArgs callinArgs;

	callinArgs[0] = 2;
	callinArgs[1] = int16_t(ToInt(heading * RAD2TAANG));
	callinArgs[2] = int16_t(ToInt(pitch * RAD2TAANG));

	Call(COBFN_AimPrimary + COBFN_Weapon_Funcs * weaponNum, callinArgs, CobThread::CBAimWeapon, weaponNum, nullptr);
}

void CobInstance::AimShieldWeapon(int weaponNum) {
	CobArgs callinArgs;

	callinArgs[0] = 2;
	callinArgs[1] = 0; // heading - compat with AimWeapon (same script is called)
	callinArgs[2] = 0; //   pitch - compat with AimWeapon (same script is called)

	Call(COBFN_AimPrimary + COBFN_Weapon_Funcs * weaponNum, callinArgs, CobThread::CBAimShield, weaponNum, nullptr);
}

int CobInstance::AimFromWeapon(int weaponNum) {
	CobArgs callinArgs;

	callinArgs[0] = 1;
	callinArgs[1] = -1;

	Call(COBFN_AimFromPrimary + COBFN_Weapon_Funcs * weaponNum, callinArgs);
	return callinArgs[0];
}

void CobInstance::Shot(int weaponNum) {
	Call(COBFN_Shot + COBFN_Weapon_Funcs * weaponNum, 0); // why the 0 argument?
}

bool CobInstance::BlockShot(int weaponNum, int targetUnitId, bool userTarget) {
	CobArgs callinArgs;

	callinArgs[0] = 3;
	callinArgs[1] = (targetUnitId >= 0) ? targetUnitId : 0;   // (targetUnit != nullptr)? targetUnit->id : 0
	callinArgs[2] = 0; // return value; default is to not block the shot
	callinArgs[3] = userTarget;

	Call(COBFN_BlockShot + COBFN_Weapon_Funcs * weaponNum, callinArgs);

	return (callinArgs[1] != 0);
}

float CobInstance::TargetWeight(int weaponNum, int targetUnitId) {
	CobArgs callinArgs;

	callinArgs[0] = 2;
	callinArgs[1] = targetUnitId;
	callinArgs[2] = COBSCALE; // return value; default is 1.0

	Call(COBFN_TargetWeight + COBFN_Weapon_Funcs * weaponNum, callinArgs);

	return (callinArgs[1] * 1.0f / COBSCALE);
}

void CobInstance::AnimFinished(AnimType type, int piece, int axis) {
	CobEngine& cobEngine = engine_->Cob();
	for (size_t i = 0; i < threadIDs.size(); ++i) {
		CobThread* t = cobEngine.GetThread(threadIDs[i]);
		if (t != nullptr) t->AnimFinished(type, piece, axis);
	}
}

void CobInstance::Destroy() { Call(COBFN_Destroy); }
void CobInstance::StartMoving(bool reversing) { Call(COBFN_StartMoving, reversing); }
void CobInstance::StopMoving() { Call(COBFN_StopMoving); }
void CobInstance::StartUnload() { Call(COBFN_StartUnload); }
void CobInstance::EndTransport() { Call(COBFN_EndTransport); }
void CobInstance::StartBuilding() { Call(COBFN_StartBuilding); }
void CobInstance::StopBuilding() { Call(COBFN_StopBuilding); }
void CobInstance::Falling() { Call(COBFN_Falling); }
void CobInstance::Landed() { Call(COBFN_Landed); }
void CobInstance::Activate() { Call(COBFN_Activate); }
void CobInstance::Deactivate() { Call(COBFN_Deactivate); }
void CobInstance::MoveRate(int curRate) { Call(COBFN_MoveRate0 + curRate); }
void CobInstance::FireWeapon(int weaponNum) { Call(COBFN_FirePrimary + COBFN_Weapon_Funcs * weaponNum); }
void CobInstance::EndBurst(int weaponNum) { Call(COBFN_EndBurst + COBFN_Weapon_Funcs * weaponNum); }

/**
 * @brief Calls a cob script function
 * @param functionId int cob script function id
 * @param args function arguments
 * @param cb Callback action
 * @param cbParam int callback argument
 * @return 0 if the call terminated. If the caller provides a callback and the thread does not terminate,
 *  it will continue to run. Otherwise it will be killed. Returns 1 in this case.
 */
int CobInstance::RealCall(int functionId, CobArgs& args, CobThread::CallbackType cb, int cbParam, int* retCode) {
	int ret = -1;
	CobEngine& cobEngine = engine_->Cob();

	if (size_t(functionId) >= cobFile->scriptNames.size()) {
		if (retCode != nullptr)
			*retCode = ret;

		// in case the function does not exist the callback should
		// still be called; -1 is the default CobThread return code
		if (cb != CobThread::CBNone)
			ThreadCallback(cb, -1, cbParam);

		return ret;
	}

	// A function that only names a piece: what the thread below would do,
	// counted as it is, without the thread. (One argument in, and it is the
	// local the function writes.)
	if (args[0] == 1 && cb == CobThread::CBNone && cobFile->constantAnswer[size_t(functionId)].first) {
		cobEngine.GenThreadID();
		engine_->Stats().threadsStarted++;
		engine_->Stats().opcodesRun += 5;
		args[0] = cobFile->constantAnswer[size_t(functionId)].second;
		if (retCode != nullptr) *retCode = cobFile->constantReturn[size_t(functionId)];
		cobEngine.ProcessQueuedThreads();
		return 0;
	}

	{
		// tick the thread locally in case we're recursively running this function and then the threads may reallocate
		CobThread newThread(this);
		newThread.SetID(cobEngine.GenThreadID());

		// make sure this is run even if the call terminates instantly
		if (cb != CobThread::CBNone)
			newThread.SetCallback(cb, cbParam);

		newThread.Start(functionId, 0, args, false);

		if ((ret = newThread.Tick()) == 0) {
			// thread died already after one tick
			//
			//   the StartMoving callin takes an argument which means
			//   there will be a mismatch between the number of arguments
			//   passed in (1) and the number returned (0), so
			//   prevent error-spam by checking functionId
			//
			//   args[0] holds the number of input args
			const unsigned int numArgs = unsigned(std::clamp(args[0], 0, MAX_COB_ARGS));
			const unsigned int retArgs = unsigned(newThread.CheckStack(numArgs, functionId != cobFile->scriptIndex[COBFN_StartMoving]));

			// retrieve output parameter values from stack
			for (unsigned int i = 0, n = std::min(retArgs, unsigned(MAX_COB_ARGS)); i < n; ++i)
				args[i] = newThread.GetStackVal(int(i));

			// set erroneous parameters to 0
			for (unsigned int i = std::min(retArgs, unsigned(MAX_COB_ARGS)); i < numArgs; ++i)
				args[i] = 0;

			// dtor runs the callback
			if (retCode != nullptr)
				*retCode = newThread.GetRetCode();
		} else {
			cobEngine.AddThread(std::move(newThread));
		}

		// handle any spawned threads. This comes before newThread goes out of
		// scope, as in Recoil (where it lives to the end of the function): a
		// thread this call killed with a signal reports first (an aim thread:
		// "not aimed"), then the call's own result. The other way round an
		// AimWeapon that kills its predecessor and returns 1 at once would
		// leave the weapon not aimed.
		cobEngine.ProcessQueuedThreads();
	}

	return ret;
}

int CobInstance::Call(std::string_view fname) {
	CobArgs callinArgs = {{0}};

	return Call(fname, callinArgs, CobThread::CBNone, 0, nullptr);
}

int CobInstance::Call(std::string_view fname, CobArgs& args) {
	return Call(fname, args, CobThread::CBNone, 0, nullptr);
}

int CobInstance::Call(std::string_view fname, int arg1) {
	CobArgs callinArgs = {{0}};

	callinArgs[0] = 1;
	callinArgs[1] = arg1;

	return Call(fname, callinArgs, CobThread::CBNone, 0, nullptr);
}

int CobInstance::Call(std::string_view fname, CobArgs& args, CobThread::CallbackType cb, int cbParam, int* retCode) {
	return RealCall(GetFunctionId(fname), args, cb, cbParam, retCode);
}

int CobInstance::Call(int id) {
	CobArgs callinArgs = {{0}};

	return Call(id, callinArgs, CobThread::CBNone, 0, nullptr);
}

int CobInstance::Call(int id, int arg1) {
	CobArgs callinArgs = {{0}};

	callinArgs[0] = 1;
	callinArgs[1] = arg1;

	return Call(id, callinArgs, CobThread::CBNone, 0, nullptr);
}

int CobInstance::Call(int id, CobArgs& args) {
	return Call(id, args, CobThread::CBNone, 0, nullptr);
}

int CobInstance::Call(int id, CobArgs& args, CobThread::CallbackType cb, int cbParam, int* retCode) {
	const int fn = (id >= 0 && id < COBFN_NumUnitFuncs) ? cobFile->scriptIndex[size_t(id)] : -1;
	return RealCall(fn, args, cb, cbParam, retCode);
}

void CobInstance::RawCall(int fn) {
	CobArgs callinArgs = {{0}};

	RealCall(fn, callinArgs, CobThread::CBNone, 0, nullptr);
}

int CobInstance::RawCall(int fn, CobArgs& args) {
	return RealCall(fn, args, CobThread::CBNone, 0, nullptr);
}

void CobInstance::ThreadCallback(CobThread::CallbackType type, int retCode, int cbParam) {
	switch (type) {
		// note: this callback is always called, even if Killed does not exist
		// however, retCode is only set if the function has a return statement
		// (otherwise its value is -1 regardless of Killed being present which
		// means *no* wreck will be spawned)
		case CobThread::CBKilled: {
			Emit(ScriptEvent::KilledFinished, retCode);
		} break;
		case CobThread::CBAimWeapon: {
			Emit(ScriptEvent::AimFinished, cbParam, retCode == 1);
		} break;
		case CobThread::CBAimShield: {
			Emit(ScriptEvent::AimShieldFinished, cbParam, retCode != 0);
		} break;
		default: {
		} break;
	}
}

void CobInstance::Signal(int signal) {
	CobEngine& cobEngine = engine_->Cob();
	for (size_t i = 0; i < threadIDs.size(); ++i) {
		CobThread* t = cobEngine.GetThread(threadIDs[i]);
		if (t == nullptr) continue;

		if ((signal & t->GetSignalMask()) == 0)
			continue;

		t->SetState(CobThread::Dead);
		cobEngine.QueueRemoveThread(t->GetID());
	}
}

void CobInstance::PlayUnitSound(int snr, int attr) {
	Emit(ScriptEvent::PlaySound, snr, attr);
}

void CobInstance::ShowScriptError(const std::string& msg) {
	engine_->Cob().ShowScriptError(msg);
}

void CobInstance::HashState(StateSink& sink) const {
	CUnitScript::HashState(sink);
	sink.Put(int32_t(staticVars.size()));
	for (int v : staticVars) sink.Put(v);
	sink.Put(int32_t(threadIDs.size()));
	for (int id : threadIDs) sink.Put(id);
}

}  // namespace barsim
