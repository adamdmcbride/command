// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
//
// The synced LuaRules state: its environment as CSyncedLuaHandle::Init builds
// it, loading luarules/main.lua, and the call-ins.
#include "barsim_lua/host.h"

#include "barsim/profile.h"
#include "barsim/data_file.h"

#include <cctype>
#include <cstdlib>
#include <tuple>
#include <type_traits>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "LuaUser.h"
#include "lua_clone.h"
#include "streflop_cond.h"
#include "host_impl.h"
#include "barsim/profile.h"

#include "cob_constants.inc"

namespace barsim::lua {

namespace {

constexpr int COBSCALE = 65536;

bool ReadFile(const std::string& path, std::string& out) {
	return ReadDataFile(path, out);
}

void SetFunc(lua_State* L, const char* name, lua_CFunction fn) {
	lua_pushstring(L, name);
	lua_pushcfunction(L, fn);
	lua_rawset(L, -3);
}

void SetNumber(lua_State* L, const char* name, lua_Number v) {
	lua_pushstring(L, name);
	lua_pushnumber(L, v);
	lua_rawset(L, -3);
}

void SetString(lua_State* L, const char* name, const char* v) {
	lua_pushstring(L, name);
	lua_pushstring(L, v);
	lua_rawset(L, -3);
}

// LuaUtils::PushCurrentFuncEnv: the environment of the Lua function that
// called the C function now running
void PushCurrentFuncEnv(lua_State* L) {
	lua_Debug ar;
	if (lua_getstack(L, 1, &ar) == 0) {
		lua_pushvalue(L, LUA_GLOBALSINDEX);
		return;
	}
	lua_getinfo(L, "f", &ar);
	lua_getfenv(L, -1);
	lua_remove(L, -2);
	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		lua_pushvalue(L, LUA_GLOBALSINDEX);
	}
}

// ---- base library replacements (CSyncedLuaHandle::Init) ----

// CLuaHandle::LoadStringData
int LoadStringData(lua_State* L) {
	size_t len;
	const char* str = luaL_checklstring(L, 1, &len);
	const char* chunkname = luaL_optstring(L, 2, str);
	if (luaL_loadbuffer(L, str, len, chunkname) != 0) {
		lua_pushnil(L);
		lua_insert(L, -2);
		return 2;
	}
	if (lua_istable(L, 3)) {
		lua_pushvalue(L, 3);
	} else {
		PushCurrentFuncEnv(L);
	}
	if (lua_setfenv(L, -2) == 0) luaL_error(L, "[LoadStringData] error with setfenv");
	return 1;
}

// CSyncedLuaHandle::SyncedRandom: the Sim's synced stream (Recoil's gsRNG)
int SyncedRandom(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	SyncedRNG& rng = (impl->sim != nullptr) ? impl->sim->SyncedRandom() : impl->parserRandom;
	// (for finding who draws: one line per call with the frame and the calling file)
	if (impl->config.traceRandom && impl->sim != nullptr) {
		std::fprintf(stderr, "[lua rng] frame %d at %llu args %d %s\n", impl->sim->Frame(), static_cast<unsigned long long>(impl->sim->SyncedRandomPosition()),
		             lua_gettop(L), CallerChunk(L).c_str());
	}
	switch (lua_gettop(L)) {
		case 0: {
			lua_pushnumber(L, rng.NextFloat());
			return 1;
		}
		case 1: {
			if (lua_isnumber(L, 1)) {
				const int u = LuaToInt(L, 1);
				if (u < 1) luaL_error(L, "error: too small upper limit (%d) given to math.random(), should be >= 1 {synced}", u);
				lua_pushnumber(L, 1 + rng.NextInt(uint32_t(u)));
				return 1;
			}
		} break;
		case 2: {
			if (lua_isnumber(L, 1) && lua_isnumber(L, 2)) {
				const int lower = LuaToInt(L, 1);
				const int upper = LuaToInt(L, 2);
				if (lower > upper) luaL_error(L, "Empty interval in math.random() {synced}");
				// (all of it wraps, as Recoil's does in practice: -2^31 to 2^31 is an interval too)
				const float diff = float(int32_t(uint32_t(upper) - uint32_t(lower)));
				const float r = rng.NextFloat();
				lua_pushnumber(L, std::clamp(int32_t(uint32_t(lower) + uint32_t(ToInt(r * (diff + 1)))), lower, upper));
				return 1;
			}
		} break;
		default: break;
	}
	luaL_error(L, "Incorrect arguments to math.random() {synced}");
	return 0;
}

int SyncedRandomSeed(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	SyncedRNG& rng = (impl->sim != nullptr) ? impl->sim->SyncedRandom() : impl->parserRandom;
	rng.SetSeed(uint64_t(luaL_checkint(L, -1)));
	return 0;
}

// ---- math extras (LuaMathExtra) ----

inline lua_Number Num(lua_State* L, int i) { return luaL_checknumber(L, i); }

int MathHypot(lua_State* L) { lua_pushnumber(L, math::hypot(Num(L, 1), Num(L, 2))); return 1; }
int MathDiag(lua_State* L) {
	lua_Number res = 0.0f;
	for (int i = lua_gettop(L); i >= 1; i--) { const lua_Number v = Num(L, i); res += v * v; }
	lua_pushnumber(L, math::sqrt(res));
	return 1;
}
int MathClamp(lua_State* L) {
	const lua_Number lbound = Num(L, 2), ubound = Num(L, 3);
	if (lbound > ubound) return luaL_error(L, "Invalid math.clamp parameters, lower bound(%f) is greater than upper bound(%f)", lbound, ubound);
	lua_pushnumber(L, std::clamp(Num(L, 1), lbound, ubound));
	return 1;
}
int MathSgn(lua_State* L) {
	const lua_Number x = Num(L, 1);
	lua_pushnumber(L, (x != 0.0f) ? lua_Number((x > 0.0f) - (x < 0.0f)) : 0.0f);
	return 1;
}
int MathMix(lua_State* L) {
	const lua_Number x = Num(L, 1), y = Num(L, 2), a = Num(L, 3);
	lua_pushnumber(L, x + (y - x) * a);
	return 1;
}
int MathRound(lua_State* L) {
	static const lua_Number POWERS_OF_TEN[] = {1.0f, 10.0f, 100.0f, 1000.0f, 10000.0f, 100000.0f, 1000000.0f, 10000000.0f};
	const lua_Number x = Num(L, 1);
	if (lua_gettop(L) > 1) {
		const int n = std::clamp(luaL_checkint(L, 2), 0, 7);
		const lua_Number xinteg = math::floor(x);
		const lua_Number xfract = x - xinteg;
		lua_pushnumber(L, xinteg + math::floor((xfract * POWERS_OF_TEN[n]) + 0.5f) / POWERS_OF_TEN[n]);
	} else {
		lua_pushnumber(L, math::floor(x + 0.5f));
	}
	return 1;
}
int MathErf(lua_State* L) { lua_pushnumber(L, math::erf(Num(L, 1))); return 1; }
int MathSmoothstep(lua_State* L) {
	const float edge0 = Num(L, 1), edge1 = Num(L, 2), value = Num(L, 3);
	if (value <= edge0) { lua_pushnumber(L, 0.0f); return 1; }
	if (value >= edge1) { lua_pushnumber(L, 1.0f); return 1; }
	const float x = (value - edge0) / (edge1 - edge0);
	const float t = std::clamp(x, 0.0f, 1.0f);
	lua_pushnumber(L, t * t * (3.0f - 2.0f * t));
	return 1;
}
int MathNormalize(lua_State* L) {
	lua_Number res = 0.0f;
	const int param = lua_gettop(L);
	for (int i = param; i >= 1; i--) { const lua_Number v = Num(L, i); res += v * v; }
	if (res > 1e-6f) {
		res = math::sqrt(res);
	} else {
		for (int i = 1; i <= param; ++i) lua_pushnumber(L, 0);
		return param;
	}
	for (int i = 1; i <= param; ++i) {
		float tmp = Num(L, i);
		tmp = tmp / res;
		lua_pushnumber(L, tmp);
	}
	return param;
}
// LuaMathExtra bit ops work on 24-bit masks of the float's integer range
constexpr unsigned kBitMask = 0x00FFFFFF;
int MathBitOr(lua_State* L) {
	unsigned result = 0;
	for (int i = 1; !lua_isnone(L, i); i++) result |= unsigned(luaL_checkint(L, i));
	lua_pushnumber(L, result & kBitMask);
	return 1;
}
int MathBitAnd(lua_State* L) {
	unsigned result = 0xFFFFFFFF;
	for (int i = 1; !lua_isnone(L, i); i++) result &= unsigned(luaL_checkint(L, i));
	lua_pushnumber(L, result & kBitMask);
	return 1;
}
int MathBitXor(lua_State* L) {
	unsigned result = 0;
	for (int i = 1; !lua_isnone(L, i); i++) result ^= unsigned(luaL_checkint(L, i));
	lua_pushnumber(L, result & kBitMask);
	return 1;
}
int MathBitInv(lua_State* L) {
	const unsigned result = ~unsigned(luaL_checkint(L, 1));
	lua_pushnumber(L, result & kBitMask);
	return 1;
}
int MathBitBits(lua_State* L) {
	unsigned result = 0;
	for (int i = 1; !lua_isnone(L, i); i++) {
		const int bit = luaL_checkint(L, i);
		result |= (1u << unsigned(bit));
	}
	lua_pushnumber(L, result & kBitMask);
	return 1;
}

// LuaTableExtra: table.new(narr, nrec)
int TableNew(lua_State* L) {
	lua_createtable(L, luaL_optint(L, 1, 0), luaL_optint(L, 2, 0));
	return 1;
}

// ---- Script.* (CLuaHandle::AddBasicCalls and the synced additions) ----

int ScriptGetName(lua_State* L) {
	const std::string& name = LuaHost::Impl::Get(L)->config.handle;
	lua_pushlstring(L, name.data(), name.size());
	return 1;
}
int ScriptGetSynced(lua_State* L) { lua_pushboolean(L, 1); return 1; }
// CLuaHandle::CallOutGetFullCtrl ... CallOutGetSelectTeam: the handle's access
// (all access, except inside CallAsTeam)
int ScriptGetFullCtrl(lua_State* L) { lua_pushboolean(L, HandleAccess(L).fullCtrl); return 1; }
int ScriptGetFullRead(lua_State* L) { lua_pushboolean(L, HandleAccess(L).fullRead); return 1; }
int ScriptGetCtrlTeam(lua_State* L) { lua_pushnumber(L, HandleAccess(L).ctrlTeam); return 1; }
int ScriptGetReadTeam(lua_State* L) { lua_pushnumber(L, HandleAccess(L).readTeam); return 1; }
int ScriptGetReadAllyTeam(lua_State* L) { lua_pushnumber(L, HandleAccess(L).readAllyTeam); return 1; }
int ScriptGetSelectTeam(lua_State* L) { lua_pushnumber(L, HandleAccess(L).selectTeam); return 1; }
int ScriptUpdateCallIn(lua_State*) { return 0; }   // call-ins are looked up by name each time
int ScriptNop(lua_State*) { return 0; }
int ScriptKill(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	impl->NoteError("Script.Kill", luaL_optstring(L, 1, ""));
	return 0;
}
int ScriptGetGlobal(lua_State* L) { lua_pushvalue(L, LUA_GLOBALSINDEX); return 1; }
// LuaUtils::IsEngineMinVersion: (major, minor, commits) of the engine the Sim
// follows (Sim::EngineVersion) >= the arguments. SpringVersion's minor is the
// tag's month ("2026.09.03": 2026, 9); a release has 0 commits after its tag.
// The master oracle (07086f19b) is the 2026.11.06 tag plus RecoilMasterCommits.
constexpr int kRecoilMasterCommits = 3;   // `git describe`: 2026.11.06-3-g07086f19b
int ScriptIsEngineMinVersion(lua_State* L) {
	const int minMajor = luaL_checkint(L, 1), minMinor = luaL_optint(L, 2, 0), minCommits = luaL_optint(L, 3, 0);
	const int v = LuaHost::Impl::Get(L)->sim->EngineVersion();
	int major = 2026, minor = 6, commits = 0;
	if (v == Sim::kEngine2026_09_03) minor = 9;
	else if (v == Sim::kEngine2026_11_06) minor = 11;
	else if (v == Sim::kEngineMaster) { minor = 11; commits = kRecoilMasterCommits; }
	lua_pushboolean(L, std::tuple(major, minor, commits) >= std::tuple(minMajor, minMinor, minCommits));
	return 1;
}
int ScriptGetCallInList(lua_State* L) {
	lua_newtable(L);
	return 1;
}
// CSyncedLuaHandle::SetWatch*Def / GetWatch*Def. Kinds: 0 unit, 1 feature,
// 2 explosion, 3 projectile, 4 allow-target, 5 weapon (Script.SetWatchWeapon
// sets 2, 3 and 4; Script.GetWatchWeapon answers whether any is set). A
// definition id out of range is ignored; -1 for projectiles is the pieces of
// dead units.
enum { WATCH_UNIT = 0, WATCH_FEATURE, WATCH_EXPLOSION, WATCH_PROJECTILE, WATCH_ALLOW_TARGET, WATCH_WEAPON };
std::set<int>* WatchSet(LuaHost::Impl* impl, int kind) {
	switch (kind) {
		case WATCH_UNIT: return &impl->watchUnitDefs;
		case WATCH_FEATURE: return &impl->watchFeatureDefs;
		case WATCH_EXPLOSION: return &impl->watchExplosionDefs;
		case WATCH_PROJECTILE: return &impl->watchProjectileDefs;
		default: return &impl->watchAllowTargetDefs;
	}
}
size_t WatchSize(LuaHost::Impl* impl, int kind) {
	// (the vectors hold one more than there are definitions)
	if (kind == WATCH_UNIT) return impl->defsJson[0].array.size() + 1;
	if (kind == WATCH_FEATURE) return impl->defsJson[1].array.size() + 1;
	return impl->defsJson[2].array.size() + 1;
}
void SetWatchOne(LuaHost::Impl* impl, int kind, int id, bool on) {
	if (kind == WATCH_PROJECTILE && id == -1) { impl->watchPieceProjectiles = on; return; }
	if (id < 0 || size_t(id) >= WatchSize(impl, kind)) return;
	std::set<int>* set = WatchSet(impl, kind);
	if (on) set->insert(id); else set->erase(id);
}
bool GetWatchOne(LuaHost::Impl* impl, int kind, int id, bool& known) {
	known = true;
	if (kind == WATCH_PROJECTILE && id == -1) return impl->watchPieceProjectiles;
	if (id < 0 || size_t(id) >= WatchSize(impl, kind)) { known = false; return false; }
	return WatchSet(impl, kind)->count(id) != 0;
}
int ScriptSetWatch(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	const int kind = lua_tointeger(L, lua_upvalueindex(1));
	const int id = luaL_checkint(L, 1);
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	const bool on = lua_toboolean(L, 2);
	if (kind == WATCH_WEAPON) {
		for (const int k : {WATCH_EXPLOSION, WATCH_PROJECTILE, WATCH_ALLOW_TARGET}) SetWatchOne(impl, k, id, on);
	} else {
		SetWatchOne(impl, kind, id, on);
	}
	// (lane L) the Sim records unit and feature contacts only while a unit definition is watched
	if (kind == WATCH_UNIT && !impl->config.secondary && impl->sim != nullptr) impl->sim->SetCollisionCallins(!impl->watchUnitDefs.empty());
	return 0;
}
int ScriptGetWatch(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	const int kind = lua_tointeger(L, lua_upvalueindex(1));
	const int id = luaL_checkint(L, 1);
	bool known = false;
	if (kind == WATCH_WEAPON) {
		bool watched = false;
		for (const int k : {WATCH_EXPLOSION, WATCH_PROJECTILE, WATCH_ALLOW_TARGET}) {
			const bool w = GetWatchOne(impl, k, id, known);
			if (!known) return luaL_error(L, "bad weapon definition id");   // (luaL_checkboolean on nothing)
			watched |= w;
		}
		lua_pushboolean(L, watched);
		return 1;
	}
	const bool watched = GetWatchOne(impl, kind, id, known);
	if (!known) return 0;
	lua_pushboolean(L, watched);
	return 1;
}

// LuaInterCall: Script.LuaRules / Script.LuaGaia. Called as a function with a
// name it says whether that global function exists; indexed, it hands back a
// function that calls it (an absent one does nothing).
int InterCallIndexCall(lua_State* L) {
	lua_pushvalue(L, lua_upvalueindex(1));
	lua_rawget(L, LUA_GLOBALSINDEX);
	if (!lua_isfunction(L, -1)) return 0;
	lua_insert(L, 1);
	lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
	return lua_gettop(L);
}
int InterCallIndex(lua_State* L) {
	lua_pushvalue(L, 2);
	lua_pushcclosure(L, InterCallIndexCall, 1);
	return 1;
}
int InterCallCall(lua_State* L) {
	if (!lua_isstring(L, 2)) { lua_pushboolean(L, 0); return 1; }
	lua_pushvalue(L, 2);
	lua_rawget(L, LUA_GLOBALSINDEX);
	lua_pushboolean(L, lua_isfunction(L, -1));
	return 1;
}
int InterCallAbsentIndex(lua_State* L) { lua_pushcfunction(L, ScriptNop); return 1; }
int InterCallAbsentCall(lua_State* L) { lua_pushboolean(L, 0); return 1; }

void PushInterCall(lua_State* L, const char* name, bool present) {
	lua_pushstring(L, name);
	lua_newtable(L);
	lua_newtable(L);
	SetFunc(L, "__index", present ? InterCallIndex : InterCallAbsentIndex);
	SetFunc(L, "__call", present ? InterCallCall : InterCallAbsentCall);
	lua_pushliteral(L, "__metatable");
	lua_pushliteral(L, "can't touch this");
	lua_rawset(L, -3);
	lua_setmetatable(L, -2);
	lua_rawset(L, -3);
}

// ---- globals ----

int SendToUnsynced(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	impl->sendToUnsynced++;
	// (what was sent is synced output; a cheap digest of it is hashed)
	const int args = lua_gettop(L);
	uint64_t h = impl->sendToUnsyncedDigest;
	for (int i = 1; i <= args; i++) {
		const int t = lua_type(L, i);
		if (t == LUA_TNUMBER) {
			const float f = lua_tonumber(L, i);
			uint32_t bits;
			std::memcpy(&bits, &f, sizeof bits);
			h = (h ^ bits) * 1099511628211ull;
		} else if (t == LUA_TSTRING) {
			size_t len;
			const char* s = lua_tolstring(L, i, &len);
			for (size_t k = 0; k < len; k++) h = (h ^ uint8_t(s[k])) * 1099511628211ull;
		} else if (t == LUA_TBOOLEAN) {
			h = (h ^ uint64_t(lua_toboolean(L, i) + 2)) * 1099511628211ull;
		} else if (t == LUA_TTABLE && impl->sim != nullptr && impl->sim->EngineAtLeast(Sim::kEngine2026_09_03)) {
			// Recoil takes tables (LUA_TTABLE is a supported type, in 2026.06.08 too; native's
			// 2026.06.08 profile keeps its recorded refusal): the array part's numbers, strings
			// and booleans go into the digest, anything else as its type
			const size_t n = lua_objlen(L, i);
			h = (h ^ (uint64_t(n) + 0x7461626cull)) * 1099511628211ull;
			for (size_t k = 1; k <= n; k++) {
				lua_rawgeti(L, i, int(k));
				const int et = lua_type(L, -1);
				uint64_t v = uint64_t(et) << 40;
				if (et == LUA_TNUMBER) {
					const float f = lua_tonumber(L, -1);
					uint32_t bits;
					std::memcpy(&bits, &f, sizeof bits);
					v ^= bits;
				} else if (et == LUA_TBOOLEAN) {
					v ^= uint64_t(lua_toboolean(L, -1));
				} else if (et == LUA_TSTRING) {
					size_t len;
					const char* str = lua_tolstring(L, -1, &len);
					for (size_t c = 0; c < len; c++) v = (v ^ uint8_t(str[c])) * 1099511628211ull;
				}
				lua_pop(L, 1);
				h = (h ^ v) * 1099511628211ull;
			}
		} else if (t != LUA_TNIL) {
			luaL_error(L, "Incorrect data type for SendToUnsynced(), arg %d", i);
		}
	}
	impl->sendToUnsyncedDigest = h;
	// (FX-26: what BAR's gfx_unit_script_lights sends its unsynced half, kept for the client to
	// draw: the unit, which of its kind's lights, a parameter; nothing synced reads it)
	if (args >= 4 && lua_type(L, 1) == LUA_TSTRING) {
		size_t len;
		const char* name = lua_tolstring(L, 1, &len);
		const bool light = std::strncmp(name, "cob_UnitScriptLight", len) == 0 && len == 19;
		const bool distortion = !light && std::strncmp(name, "cob_UnitScriptDistortion", len) == 0 && len == 24;
		if ((light || distortion) && lua_isnumber(L, 2) && lua_isnumber(L, 4)) {
			ScriptFxEvent ev;
			ev.unit = int(lua_tonumber(L, 2));
			ev.index = int(lua_tonumber(L, 4));
			ev.param = args >= 5 && lua_isnumber(L, 5) ? float(lua_tonumber(L, 5)) : 0.0f;
			ev.distortion = distortion;
			if (impl->scriptFxEvents.size() >= 4096) impl->scriptFxEvents.erase(impl->scriptFxEvents.begin(), impl->scriptFxEvents.begin() + 2048);
			impl->scriptFxEvents.push_back(ev);
		}
	}
	return 0;
}

// CSplitLuaHandle::CallAsTeam (Recoil 2026.06.08, LuaHandleSynced.cpp): calls
// the function with the handle's control, read and select access narrowed to a
// team (a number) or set per kind ({ctrl=, read=, select=}); the access is put
// back even when the function fails, and the error goes on.
int CallAsTeam(lua_State* L) {
	const int args = lua_gettop(L);
	if (args < 2 || !lua_isfunction(L, 2)) return luaL_error(L, "[%s] incorrect arguments", "CallAsTeam");
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	const LuaHost::Impl::Access prev = impl->access;
	LuaHost::Impl::Access& a = impl->access;
	const auto checkTeam = [&](int teamID) {
		// (teamID < MinSpecialTeam) || (teamID >= teamHandler.ActiveTeams())
		if (teamID < kAllAccessTeam || (teamID >= 0 && impl->sim->GetTeam(teamID) == nullptr && !impl->TeamExists(teamID)))
			luaL_error(L, "[%s] bad teamID %d", "CallAsTeam", teamID);
	};
	const auto setRead = [&](int teamID) {
		a.readTeam = teamID;
		a.readAllyTeam = (teamID < 0) ? teamID : impl->sim->AllyTeamOf(teamID);
		a.fullRead = (teamID == kAllAccessTeam);
	};
	const auto setCtrl = [&](int teamID) {
		a.ctrlTeam = teamID;
		a.fullCtrl = (teamID == kAllAccessTeam);
	};
	if (lua_isnumber(L, 1)) {
		const int teamID = LuaToInt(L, 1);
		checkTeam(teamID);
		setCtrl(teamID);
		setRead(teamID);
		a.selectTeam = teamID;
	} else if (lua_istable(L, 1)) {
		for (lua_pushnil(L); lua_next(L, 1) != 0; lua_pop(L, 1)) {
			if (lua_type(L, -2) != LUA_TSTRING || !lua_isnumber(L, -1)) continue;
			const int teamID = LuaToInt(L, -1);
			if (teamID < kAllAccessTeam || (teamID >= 0 && impl->sim->GetTeam(teamID) == nullptr && !impl->TeamExists(teamID))) {
				impl->access = prev;
				luaL_error(L, "[%s] bad teamID %d", "CallAsTeam", teamID);
			}
			const char* key = lua_tostring(L, -2);
			if (std::strcmp(key, "ctrl") == 0) setCtrl(teamID);
			else if (std::strcmp(key, "read") == 0) setRead(teamID);
			else if (std::strcmp(key, "select") == 0) a.selectTeam = teamID;
		}
	} else {
		return luaL_error(L, "Incorrect arguments to CallAsTeam()");
	}
	// protected call so that the permissions are always reverted
	const int error = lua_pcall(L, lua_gettop(L) - 2, LUA_MULTRET, 0);
	impl->access = prev;
	if (error != 0) lua_error(L);
	return lua_gettop(L) - 1;   // the teamID/table is still on the stack
}

// ---- VFS (LuaVFS, synced) ----

std::string ModesArg(lua_State* L, int index) {
	return Vfs::SyncedModes(lua_isstring(L, index) ? lua_tostring(L, index) : nullptr);
}

// Error handler of VFS.Include's protected call: while the stack is still
// whole, notes which gadget file the failing code belongs to (the innermost
// function loaded from <handler>/Gadgets/). The message is passed on.
int IncludeErrorHandler(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	if (!impl->errorGadget.empty()) return 1;
	lua_Debug ar;
	for (int level = 0; level < 64 && lua_getstack(L, level, &ar) != 0; level++) {
		lua_getinfo(L, "S", &ar);
		if (ar.source == nullptr) continue;
		std::string src = Vfs::Normalize(ar.source);
		const std::string::size_type at = src.rfind("/gadgets/");
		if (at == std::string::npos || src.size() < 4 || src.compare(src.size() - 4, 4, ".lua") != 0) continue;
		const std::string name = src.substr(at + 9, src.size() - 4 - (at + 9));
		if (name.find('/') != std::string::npos) continue;
		impl->errorGadget = name;
		break;
	}
	return 1;
}

int VfsInclude(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	const std::string fileName = luaL_checkstring(L, 1);
	const bool hasCustomEnv = !lua_isnoneornil(L, 2);
	if (hasCustomEnv) luaL_checktype(L, 2, LUA_TTABLE);
	const std::string modes = ModesArg(L, 3);
	std::string data;
	if (!impl->vfs.Load(fileName, modes, data)) {
		return luaL_error(L, "[LuaVFS::Include(synced=1)][loadvfs] file=%s status=-1 cenv=%d vfsmode=%s File not seen by VFS (missing or in different VFS mode)",
		                  fileName.c_str(), int(hasCustomEnv), modes.c_str());
	}
	if (luaL_loadbuffer(L, data.c_str(), data.size(), fileName.c_str()) != 0) {
		return luaL_error(L, "[LuaVFS::Include(synced=1)][loadbuf] file=%s error=(%s) cenv=%d vfsmode=%s", fileName.c_str(), lua_tostring(L, -1), int(hasCustomEnv), modes.c_str());
	}
	if (hasCustomEnv) {
		lua_pushvalue(L, 2);
	} else {
		PushCurrentFuncEnv(L);
	}
	if (lua_setfenv(L, -2) == 0) return luaL_error(L, "[LuaVFS::Include(synced=1)][setfenv] file=%s", fileName.c_str());
	lua_pushcfunction(L, IncludeErrorHandler);
	lua_insert(L, -2);
	const int handler = lua_gettop(L) - 1;
	if (lua_pcall(L, 0, LUA_MULTRET, handler) != 0) {
		return luaL_error(L, "[LuaVFS::Include(synced=1)][pcall] file=%s error=(%s) cenv=%d vfsmode=%s", fileName.c_str(), lua_tostring(L, -1), int(hasCustomEnv), modes.c_str());
	}
	lua_remove(L, handler);
	return lua_gettop(L) - handler + 1;
}

int VfsLoadFile(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	std::string data;
	if (impl->vfs.Load(luaL_checkstring(L, 1), ModesArg(L, 2), data)) {
		lua_pushlstring(L, data.data(), data.size());
		return 1;
	}
	return 0;
}

int VfsFileExists(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	lua_pushboolean(L, impl->vfs.Exists(luaL_checkstring(L, 1), ModesArg(L, 2)));
	return 1;
}

void PushStrings(lua_State* L, const std::vector<std::string>& list) {
	lua_createtable(L, int(list.size()), 0);
	for (size_t i = 0; i < list.size(); i++) {
		lua_pushlstring(L, list[i].data(), list[i].size());
		lua_rawseti(L, -2, int(i + 1));
	}
}

int VfsDirList(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	const std::string dir = luaL_checkstring(L, 1);
	const std::string pattern = luaL_optstring(L, 2, "*");
	PushStrings(L, impl->vfs.DirList(dir, pattern, ModesArg(L, 3), lua_toboolean(L, 4)));
	return 1;
}

int VfsSubDirs(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	const std::string dir = luaL_checkstring(L, 1);
	const std::string pattern = luaL_optstring(L, 2, "*");
	PushStrings(L, impl->vfs.SubDirs(dir, pattern, ModesArg(L, 3), lua_toboolean(L, 4)));
	return 1;
}

// LuaVFS Pack / Unpack: little-endian values <-> strings. (What a number out of
// the type's range packs to is x86-64's answer on every machine; a NaN has one
// set of bits.)
template <typename T>
T PackValue(lua_Number n) {
	if constexpr (std::is_same_v<T, float>) {
		if (n != n) { const uint32_t bits = HashBits(n); T v; std::memcpy(&v, &bits, sizeof v); return v; }
		return n;
	} else if constexpr (sizeof(T) == 4 && std::is_unsigned_v<T>) {
		return T(ToInt64(n));
	} else {
		return T(ToInt(n));
	}
}

template <typename T>
int PackType(lua_State* L) {
	std::string out;
	const auto add = [&out](lua_Number n) {
		const T v = PackValue<T>(n);
		char buf[sizeof(T)];
		std::memcpy(buf, &v, sizeof(T));
		out.append(buf, sizeof(T));
	};
	if (lua_istable(L, 1)) {
		for (int i = 1;; i++) {
			lua_rawgeti(L, 1, i);
			if (!lua_isnumber(L, -1)) { lua_pop(L, 1); break; }
			add(lua_tonumber(L, -1));
			lua_pop(L, 1);
		}
	} else {
		const int args = lua_gettop(L);
		for (int i = 1; i <= args; i++) {
			if (!lua_isnumber(L, i)) break;
			add(lua_tonumber(L, i));
		}
	}
	lua_pushlstring(L, out.data(), out.size());
	return 1;
}

template <typename T>
int UnpackType(lua_State* L) {
	if (!lua_isstring(L, 1)) return 0;
	size_t len;
	const char* str = lua_tolstring(L, 1, &len);
	if (lua_isnumber(L, 2)) {
		const int pos = lua_tointeger(L, 2);
		if (pos < 1 || size_t(pos) > len) return 0;
		const int offset = pos - 1;
		str += offset;
		len -= size_t(offset);
	}
	const size_t eSize = sizeof(T);
	if (len < eSize) return 0;
	if (!lua_isnumber(L, 3)) {
		T v;
		std::memcpy(&v, str, eSize);
		lua_pushnumber(L, lua_Number(v));
		return 1;
	}
	const size_t maxCount = len / eSize;
	int tableCount = lua_tointeger(L, 3);
	if (tableCount < 0) tableCount = int(maxCount);
	tableCount = int(std::min(maxCount, size_t(tableCount)));
	lua_newtable(L);
	for (int i = 0; i < tableCount; i++) {
		T v;
		std::memcpy(&v, str + size_t(i) * eSize, eSize);
		lua_pushnumber(L, lua_Number(v));
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

#ifdef BARSIM_ZONES
// ---- tracy.* (LuaTracyExtra): BAR's gadget handler marks every gadget with it ----
int TracyZoneBeginN(lua_State* L) {
	size_t n = 0;
	const char* name = luaL_checklstring(L, 1, &n);
	ProfileZoneBegin(name, n);
	return 0;
}
int TracyZoneBegin(lua_State* L) {
	const std::string where = CallerChunk(L);
	ProfileZoneBegin(where.data(), where.size());
	return 0;
}
int TracyZoneEnd(lua_State*) { ProfileZoneEnd(); return 0; }
int TracyMessage(lua_State* L) {
	size_t n = 0;
	const char* text = luaL_checklstring(L, 1, &n);
	ProfileMessage(text, n);
	return 0;
}
#endif

// ---- stubs for names the host lacks ----

int MissingApi(lua_State* L) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	impl->NoteGap(lua_tostring(L, lua_upvalueindex(1)), false);
	return 0;
}

}  // namespace

// ---------------------------------------------------------------------------

std::string CallerChunk(lua_State* L) {
	lua_Debug ar;
	for (int level = 1; level < 6 && lua_getstack(L, level, &ar) != 0; level++) {
		lua_getinfo(L, "S", &ar);
		if (ar.source == nullptr || ar.source[0] == '=' || std::strcmp(ar.what, "C") == 0) continue;
		std::string src = ar.source;
		if (!src.empty() && src[0] == '@') src.erase(0, 1);
		const std::string::size_type nl = src.find('\n');
		if (nl != std::string::npos) src.erase(nl);
		const std::string::size_type slash = src.find_last_of("/\\");
		if (slash != std::string::npos) src.erase(0, slash + 1);
		if (src.size() > 60) src.erase(60);
		return src;
	}
	return "?";
}

void PushJson(lua_State* L, const Json& v, bool special) {
	switch (v.type) {
		case Json::Type::Null: lua_pushnil(L); break;
		case Json::Type::Bool: lua_pushboolean(L, v.boolean); break;
		case Json::Type::Number: lua_pushnumber(L, lua_Number(v.number)); break;
		case Json::Type::String: {
			if (special && v.string == "inf") lua_pushnumber(L, HUGE_VALF);
			else if (special && v.string == "-inf") lua_pushnumber(L, -HUGE_VALF);
			else if (special && v.string == "nan") lua_pushnumber(L, std::nanf(""));
			else lua_pushlstring(L, v.string.data(), v.string.size());
		} break;
		case Json::Type::Array: {
			lua_createtable(L, int(v.array.size()), 0);
			for (size_t i = 0; i < v.array.size(); i++) {
				PushJson(L, v.array[i], special);
				lua_rawseti(L, -2, int(i + 1));
			}
		} break;
		case Json::Type::Object: {
			lua_createtable(L, 0, int(v.object.size()));
			for (const auto& kv : v.object) {
				if (kv.first.size() > 1 && kv.first[0] == '#') {
					lua_pushnumber(L, lua_Number(std::atof(kv.first.c_str() + 1)));
				} else {
					lua_pushlstring(L, kv.first.data(), kv.first.size());
				}
				PushJson(L, kv.second, special);
				lua_rawset(L, -3);
			}
		} break;
	}
}

LuaHost::Impl* LuaHost::Impl::Get(lua_State* L) {
	void* ud = nullptr;
	lua_getallocf(L, &ud);
	return static_cast<Impl*>(ud);
}

LuaHost::Impl::~Impl() {
	DetachLuaUnitScripts(*this);
	if (unsyncedL != nullptr) lua_close(unsyncedL);
	if (L != nullptr) lua_close(L);
}

void LuaHost::Impl::NoteGap(const char* name, bool stubbed) {
	Gap& gap = gaps[name != nullptr ? name : "?"];
	gap.stubbed = stubbed;
	gap.calls++;
	gap.callers[CallerChunk(L)]++;
}

void LuaHost::Impl::NoteError(const std::string& givenWhere, const char* message) {
	const std::string where = inUnsynced ? "unsynced " + givenWhere : givenWhere;
	if (errors.size() < 500) errors.push_back(where + ": " + (message != nullptr ? message : "(no message)"));
	if (config.echo) std::fprintf(stderr, "[lua error] %s: %s\n", where.c_str(), message != nullptr ? message : "");
}

TeamInfo& LuaHost::Impl::Team(int team) {
	auto it = teams.find(team);
	if (it == teams.end()) {
		TeamInfo info;
		info.team = team;
		info.allyTeam = sim->AllyTeamOf(team);
		it = teams.emplace(team, info).first;
	}
	return it->second;
}

void LuaHost::Impl::TeamUnitAdded(int unitId, int team) {
	TeamUnitRemoved(unitId);
	teamUnits[team].push_back(unitId);
	teamOfUnit[unitId] = team;
	if (const Unit* u = sim->GetUnit(unitId)) {
		teamDefUnits[{team, u->def->id}].push_back(unitId);
		defOfUnit[unitId] = u->def->id;
	}
}

void LuaHost::Impl::TeamUnitRemoved(int unitId) {
	const auto it = teamOfUnit.find(unitId);
	if (it == teamOfUnit.end()) return;
	std::vector<int>& list = teamUnits[it->second];
	const auto at = std::find(list.begin(), list.end(), unitId);
	if (at != list.end()) {             // spring::VectorErase
		*at = list.back();
		list.pop_back();
	}
	const auto def = defOfUnit.find(unitId);
	if (def != defOfUnit.end()) {
		std::vector<int>& byDef = teamDefUnits[{it->second, def->second}];
		const auto d = std::find(byDef.begin(), byDef.end(), unitId);
		if (d != byDef.end()) {
			*d = byDef.back();
			byDef.pop_back();
		}
		defOfUnit.erase(def);
	}
	teamOfUnit.erase(it);
}

const std::vector<int>& LuaHost::Impl::TeamUnits(int team) {
	// units the host never heard of (created before it took the Sim's
	// listener, or while another listener had it) join in creation order;
	// units that are gone or changed team without a word leave
	if (inUnsynced) {
		// (asking must not change the list: not every machine asks)
		unsyncedTeamUnits.clear();
		const auto kept = teamUnits.find(team);
		if (kept != teamUnits.end()) {
			for (const int id : kept->second) {
				const Unit* u = sim->GetUnit(id);
				if (u != nullptr && u->team == team) unsyncedTeamUnits.push_back(id);
			}
		}
		for (const int id : sim->ActiveUnits()) {
			const auto it = teamOfUnit.find(id);
			if (sim->GetUnit(id)->team == team && (it == teamOfUnit.end() || it->second != team)) unsyncedTeamUnits.push_back(id);
		}
		return unsyncedTeamUnits;
	}
	std::vector<int>& list = teamUnits[team];
	size_t live = 0;
	for (const int id : sim->ActiveUnits()) {
		const Unit* u = sim->GetUnit(id);
		if (u->team != team) continue;
		++live;
		const auto it = teamOfUnit.find(id);
		if (it == teamOfUnit.end() || it->second != team) TeamUnitAdded(id, team);
	}
	if (list.size() != live) {
		for (size_t i = 0; i < list.size();) {
			const Unit* u = sim->GetUnit(list[i]);
			if (u == nullptr || u->team != team) TeamUnitRemoved(list[i]); else ++i;
		}
	}
	return list;
}

bool LuaHost::Impl::TeamExists(int team) const { return teams.count(team) != 0; }

int LuaHost::Impl::AllyTeamOf(int team) const {
	const auto it = teams.find(team);
	return it != teams.end() ? it->second.allyTeam : (sim != nullptr ? sim->AllyTeamOf(team) : -1);
}

// The teams of the match: the Sim's, with what the scenario's constants say of
// them (side, leader); Gaia is the highest team number, as in Recoil.
void LuaHost::Impl::SyncTeams() {
	if (sim == nullptr) return;           // (the defs parser: the teams as set up)
	for (int team : sim->TeamIds()) {
		TeamInfo& info = Team(team);
		info.allyTeam = sim->AllyTeamOf(team);
	}
}

// CGameSetup::LoadStartPositions with fixed start positions (the start
// script's default): team n starts at the map's n-th start position
// (MapParser::GetStartPos: mapinfo.lua, teams[n].startPos; y is 0). Teams
// that were given one keep it; Gaia has none.
void LuaHost::Impl::LoadMapStartPositions() {
	if (config.startPosType > 1) return;
	std::string data;
	if (!vfs.Load("mapinfo.lua", Vfs::SyncedModes(nullptr), data)) return;
	const int top = lua_gettop(L);
	if (luaL_loadbuffer(L, data.data(), data.size(), "mapinfo.lua") == 0 && lua_pcall(L, 0, 1, 0) == 0 && lua_istable(L, -1)) {
		lua_getfield(L, -1, "teams");
		if (lua_istable(L, -1)) {
			for (auto& kv : teams) {
				TeamInfo& info = kv.second;
				if (info.hasStartPos || info.team == gaiaTeam) continue;
				lua_rawgeti(L, -1, info.team);
				if (lua_istable(L, -1)) {
					// (mapinfo.lua lower-cases its own keys)
					lua_getfield(L, -1, "startPos");
					if (!lua_istable(L, -1)) { lua_pop(L, 1); lua_getfield(L, -1, "startpos"); }
					if (lua_istable(L, -1)) {
						lua_getfield(L, -1, "x");
						lua_getfield(L, -2, "z");
						if (lua_isnumber(L, -2) && lua_isnumber(L, -1)) {
							info.hasStartPos = true;
							info.startPos[0] = float(lua_tonumber(L, -2));
							info.startPos[1] = 0.0f;
							info.startPos[2] = float(lua_tonumber(L, -1));
						}
						lua_pop(L, 2);
					}
					lua_pop(L, 1);
				}
				lua_pop(L, 1);
			}
		}
	}
	lua_settop(L, top);
}

// SideParser::Load: gamedata/sidedata.lua answers a list of {name, startunit};
// side and start unit names are kept lower-case, the name also as written.
void LuaHost::Impl::LoadSides() {
	sides.clear();
	std::string data;
	if (!vfs.Load("gamedata/sidedata.lua", Vfs::SyncedModes(nullptr), data)) return;
	const int top = lua_gettop(L);
	if (luaL_loadbuffer(L, data.data(), data.size(), "gamedata/sidedata.lua") == 0 && lua_pcall(L, 0, 1, 0) == 0 && lua_istable(L, -1)) {
		for (int i = 1; ; i++) {
			lua_rawgeti(L, -1, i);
			if (!lua_istable(L, -1)) { lua_pop(L, 1); break; }
			Side side;
			lua_getfield(L, -1, "name");
			if (lua_isstring(L, -1)) side.caseName = lua_tostring(L, -1);
			lua_pop(L, 1);
			lua_getfield(L, -1, "startunit");
			if (!lua_isstring(L, -1)) { lua_pop(L, 1); lua_getfield(L, -1, "startUnit"); }
			if (lua_isstring(L, -1)) side.startUnit = Vfs::Normalize(lua_tostring(L, -1));
			lua_pop(L, 2);
			side.sideName = side.caseName;
			for (char& c : side.sideName) c = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c;
			if (!side.caseName.empty()) sides.push_back(side);
		}
	}
	lua_settop(L, top);
}

static int Traceback(lua_State*) {
	// LuaUtils::PushDebugTraceback is debug.traceback, which synced states lack;
	// the message is passed on as it is
	return 1;
}

// What reads a definition's field (UnitDefs[id].name): `proto[k]`, a table as a
// fresh copy, else one of the methods. In C because gadgets do it all the time.
// What it is a copy of nobody else has (the table behind a proxy), so it never changes.
// The copy is made in the order `next` walks, as a Lua loop would: what it is
// iterated in is the same.
static void PushDeepCopy(lua_State* L, int index) {
	if (!lua_istable(L, index)) { lua_pushvalue(L, index); return; }
	luaL_checkstack(L, 6, "definition copy");
	lua_newtable(L);
	const int to = lua_gettop(L);
	lua_pushnil(L);
	while (lua_next(L, index) != 0) {
		const int value = lua_gettop(L);
		lua_pushvalue(L, value - 1);
		PushDeepCopy(L, value);
		lua_rawset(L, to);
		lua_settop(L, value - 1);
	}
}
static int DefIndex(lua_State* L) {
	lua_settop(L, 2);                  // (the proxy, the key)
	lua_pushvalue(L, 2);
	lua_rawget(L, lua_upvalueindex(1));
	if (lua_isnil(L, 3)) {
		lua_pushvalue(L, 2);
		lua_rawget(L, lua_upvalueindex(2));
		return 1;
	}
	if (!lua_istable(L, 3)) return 1;
	// (the first copy of a table is kept; the others are of that one, place by place)
	lua_pushvalue(L, 3);
	lua_rawget(L, lua_upvalueindex(3));
	if (lua_isnil(L, 4)) {
		lua_settop(L, 3);
		PushDeepCopy(L, 3);
		lua_pushvalue(L, 3);
		lua_pushvalue(L, 4);
		lua_rawset(L, lua_upvalueindex(3));
	}
	lua_clonetable(L, 4);
	return 1;
}
// index(proto, methods): the function above over the two
static int DefIndexOf(lua_State* L) {
	lua_settop(L, 2);
	lua_newtable(L);
	lua_pushcclosure(L, DefIndex, 3);
	return 1;
}

bool LuaHost::Impl::PushCallin(const char* name) {
	lua_getglobal(L, name);
	if (!lua_isfunction(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	return true;
}

// CLuaHandle::RunCallIn: the function and its arguments are on the stack
bool LuaHost::Impl::Call(const char* name, int nargs, int nresults) {
	CountCallin(name);
	// debugging aid: BARSIM_LUA_CALLIN_TRACE="first-last" prints every call-in
	// made on those frames with its first argument and the synced stream's
	// position before it (who draws between two call-ins)
	static const char* traceEnv = std::getenv("BARSIM_LUA_CALLIN_TRACE");
	if (traceEnv != nullptr && *traceEnv != 0 && std::strcmp(name, "AllowFeatureBuildStep") != 0 && std::strcmp(name, "AllowUnitBuildStep") != 0) {
		int first = 0, last = 0;
		if (std::sscanf(traceEnv, "%d-%d", &first, &last) == 2 && sim->Frame() >= first && sim->Frame() <= last) {
			std::fprintf(stderr, "[lua callin] frame %d rng %llu %s(%s)\n", sim->Frame(), static_cast<unsigned long long>(sim->SyncedRandomPosition()),
			             name, (nargs > 0 && lua_isnumber(L, -nargs)) ? std::to_string(lua_tonumber(L, -nargs)).c_str() : "");
		}
	}
	BARSIM_ZONE_TEXT(name);
	const int base = lua_gettop(L) - nargs;
	lua_pushcfunction(L, Traceback);
	lua_insert(L, base);
	const BudgetScope budgetScope(*this, L, name);
	callDepth++;
	const int status = lua_pcall(L, nargs, nresults, base);
	callDepth--;
	if (status != 0) {
		NoteError(name, lua_tostring(L, -1));
		lua_pop(L, 1);
		lua_remove(L, base);
		return false;
	}
	lua_remove(L, base);
	return true;
}

void LuaHost::Impl::PushCommandParams(const Command& cmd) {
	lua_createtable(L, cmd.numParams, 0);
	for (int p = 0; p < cmd.numParams; p++) {
		lua_pushnumber(L, cmd.params[p]);
		lua_rawseti(L, -2, p + 1);
	}
}

void LuaHost::Impl::PushCommandOptions(const Command& cmd) {
	// (the keys are kept as Lua strings: an order passes here several times)
	static constexpr const char* names[] = {"coded", "alt", "ctrl", "shift", "right", "meta", "internal"};
	static constexpr int bits[] = {0, OPT_ALT, OPT_CONTROL, OPT_SHIFT, OPT_RIGHT, OPT_META, OPT_INTERNAL};
	// (a table of each options value there has been is kept; a command gets a copy)
	if (optionTables < 0) {
		lua_newtable(L);
		optionTables = luaL_ref(L, LUA_REGISTRYINDEX);
	}
	lua_rawgeti(L, LUA_REGISTRYINDEX, optionTables);
	lua_rawgeti(L, -1, int(cmd.options));
	if (lua_istable(L, -1)) {
		lua_clonetable(L, -1);
		lua_replace(L, -3);
		lua_pop(L, 1);
		return;
	}
	lua_pop(L, 1);
	if (optionKeys[0] < 0) {
		for (int i = 0; i < 7; i++) {
			lua_pushstring(L, names[i]);
			optionKeys[i] = luaL_ref(L, LUA_REGISTRYINDEX);
		}
	}
	lua_createtable(L, 0, 7);
	for (int i = 0; i < 7; i++) {
		lua_rawgeti(L, LUA_REGISTRYINDEX, optionKeys[i]);
		if (i == 0) lua_pushnumber(L, cmd.options);
		else lua_pushboolean(L, (cmd.options & bits[i]) != 0);
		lua_rawset(L, -3);
	}
	lua_pushvalue(L, -1);
	lua_rawseti(L, -3, int(cmd.options));
	lua_clonetable(L, -1);
	lua_replace(L, -3);
	lua_pop(L, 1);
}

// Sim::SettleTargeting: whoever waits has their turn before Lua changes anything. Every
// function of the table on top of the stack that does more than look is called through
// SettleFirst.
namespace {
int SettleFirst(lua_State* L) {
	const LuaHost::Impl* s = LuaHost::Impl::Get(L);
	if (s != nullptr && s->sim != nullptr) s->sim->SettleTargeting();
	if (const lua_CFunction fn = lua_tocfunction(L, lua_upvalueindex(2))) return fn(L);
	lua_pushvalue(L, lua_upvalueindex(1));
	lua_insert(L, 1);
	lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
	return lua_gettop(L);
}

void SettleBeforeChanges(lua_State* L) {
	static const char* kLooks[] = {"Get", "Valid", "Are", "Is", "Test", "Pos2Build", "Trace", "Echo", "Log"};
	// (nothing a weapon aims by)
	static const char* kHarmless[] = {"SetGameRulesParam", "SetTeamRulesParam", "SetPlayerRulesParam", "SetUnitRulesParam", "SetFeatureRulesParam",
	                                  "SetUnitTooltip", "SendMessage", "SendMessageToPlayer", "SendMessageToTeam", "SendMessageToAllyTeam", "PlaySoundFile", "SpawnCEG"};
	const int table = lua_gettop(L);
	std::vector<std::string> names, tables;
	for (lua_pushnil(L); lua_next(L, table) != 0; lua_pop(L, 1)) {
		if (lua_type(L, -2) != LUA_TSTRING) continue;
		const std::string name = lua_tostring(L, -2);
		if (lua_istable(L, -1) && (name == "MoveCtrl" || name == "UnitScript")) tables.push_back(name);
		if (!lua_iscfunction(L, -1)) continue;
		if (std::any_of(std::begin(kLooks), std::end(kLooks), [&](const char* p) { return name.compare(0, std::strlen(p), p) == 0; })) continue;
		if (std::any_of(std::begin(kHarmless), std::end(kHarmless), [&](const char* p) { return name == p; })) continue;
		names.push_back(name);
	}
	for (const std::string& name : names) {
		lua_pushstring(L, name.c_str());
		lua_pushvalue(L, -1);
		lua_rawget(L, table);                            // name, function
		const bool closure = lua_getupvalue(L, -1, 1) != nullptr;
		if (closure) lua_pop(L, 1);
		if (closure) lua_pushnil(L); else lua_pushvalue(L, -1);
		lua_pushcclosure(L, SettleFirst, 2);
		lua_rawset(L, table);
	}
	for (const std::string& name : tables) {
		lua_getfield(L, table, name.c_str());
		SettleBeforeChanges(L);
		lua_pop(L, 1);
	}
}
}  // namespace

void LuaHost::Impl::RegisterStubs() {
	// (called with the Spring table on top of the stack)
#include "command_engine_api_names.inc"
	const auto fill = [this](const char* const* names, size_t count, const char* prefix) {
		for (size_t i = 0; i < count; i++) {
			lua_pushstring(L, names[i]);
			lua_rawget(L, -2);
			const bool have = !lua_isnil(L, -1);
			lua_pop(L, 1);
			if (have) continue;
			lua_pushstring(L, names[i]);
			lua_pushstring(L, (std::string(prefix) + names[i]).c_str());
			lua_pushcclosure(L, MissingApi, 1);
			lua_rawset(L, -3);
		}
	};
	fill(kRecoilSpringNames, sizeof(kRecoilSpringNames) / sizeof(kRecoilSpringNames[0]), "Spring.");
	for (const char* sub : {"MoveCtrl", "UnitScript"}) {
		lua_pushstring(L, sub);
		lua_rawget(L, -2);
		if (!lua_istable(L, -1)) {
			lua_pop(L, 1);
			lua_newtable(L);
			lua_pushstring(L, sub);
			lua_pushvalue(L, -2);
			lua_rawset(L, -4);
		}
		if (std::strcmp(sub, "MoveCtrl") == 0) {
			fill(kRecoilMoveCtrlNames, sizeof(kRecoilMoveCtrlNames) / sizeof(kRecoilMoveCtrlNames[0]), "Spring.MoveCtrl.");
		} else {
			fill(kRecoilUnitScriptNames, sizeof(kRecoilUnitScriptNames) / sizeof(kRecoilUnitScriptNames[0]), "Spring.UnitScript.");
		}
		lua_pop(L, 1);
	}
}

// UPSTREAM-SYNC: the Spring.* names Recoil added after 2026.06.08 (REGISTER_LUA_CFUNC in
// LuaSyncedCtrl, LuaSyncedRead, LuaUnsyncedCtrl, LuaUICommand, LuaSyncedMoveCtrl of each
// tag; docs/UPSTREAM_SYNC_2026-11.md). A name the Sim's engine version does not have yet is
// taken out, so that `if Spring.X then` answers as that engine does; one it has and the
// host does not implement is a counting stub, as the 2026.06.08 names are.
void LuaHost::Impl::ApplyEngineVersionNames() {
	// (called with the Spring table on top of the stack)
	static const struct { const char* name; int since; } kLater[] = {
		{"AddTeamResourceExcessStats", Sim::kEngine2026_09_03}, {"GetClosestEnemyUnit", Sim::kEngine2026_09_03},
		{"SetCustomPaletteColor", Sim::kEngine2026_09_03}, {"SetEngineBuildSquareRendering", Sim::kEngine2026_09_03},
		{"SetFeaturePaletteIndex", Sim::kEngine2026_09_03}, {"SetUnitPaletteIndex", Sim::kEngine2026_09_03},
		{"TraceRayBetweenPositions", Sim::kEngine2026_09_03}, {"TraceRayInDirection", Sim::kEngine2026_09_03},
		{"GetUnitMaxWantedSpeed", Sim::kEngine2026_11_06}, {"SetUnitSelfDTime", Sim::kEngine2026_11_06}, {"TestBuildOrderOverlap", Sim::kEngine2026_11_06},
		{"TestBuildOrderOverlap", Sim::kEngine2026_11_06}, {"UnbindAll", Sim::kEngine2026_11_06},
		{"StopSoundByFilename", Sim::kEngineMaster},
	};
	const int version = sim->EngineVersion();
	for (const auto& n : kLater) {
		lua_pushstring(L, n.name);
		if (version < n.since) {
			lua_pushnil(L);
			lua_rawset(L, -3);
			continue;
		}
		lua_rawget(L, -2);
		const bool have = !lua_isnil(L, -1);
		lua_pop(L, 1);
		if (have) continue;
		lua_pushstring(L, n.name);
		lua_pushstring(L, (std::string("Spring.") + n.name).c_str());
		lua_pushcclosure(L, MissingApi, 1);
		lua_rawset(L, -3);
	}
}

bool LuaHost::Impl::CreateState(std::string& error) {
	std::fill(std::begin(optionKeys), std::end(optionKeys), -1);
	optionTables = -1;
	pool.Perturb(config.allocSeed);
	{
		// (LIM-1: the allocator counts the heap for the budgets; see budget.cpp)
		LuaBudget& b = inUnsynced ? unsyncedBudget : budget;
		b.bytes = b.peak = 0;
		b.instructions = config.budgets.instructions;
		b.loadInstructions = config.budgets.loadInstructions;
		b.memory = config.budgets.memory;
		b.memoryHard = config.budgets.memoryHard;
		b.seconds = inUnsynced ? unsynced.seconds : 0.0;
		if (inUnsynced) b.instructions = b.loadInstructions = 0;
	}
	L = lua_newstate(BudgetAllocator(inUnsynced), this);
	if (L != nullptr) InstallBudget(*this, L, inUnsynced);
	if (L != nullptr && config.allocSeed != 0) {           // (tests: collected at other times, too)
		lua_gc(L, LUA_GCSETPAUSE, 110 + int(config.allocSeed * 37 % 200));
		lua_gc(L, LUA_GCSETSTEPMUL, 120 + int(config.allocSeed * 53 % 400));
	}
	if (L == nullptr) {
		error = "lua_newstate failed";
		return false;
	}
	// CSyncedLuaHandle::Init: the standard libraries a synced state gets
	lua_pushcfunction(L, luaopen_base); lua_call(L, 0, 0);
	lua_pushcfunction(L, luaopen_math); lua_call(L, 0, 0);
	lua_pushcfunction(L, luaopen_table); lua_call(L, 0, 0);
	lua_pushcfunction(L, luaopen_string); lua_call(L, 0, 0);

	// delete/replace some dangerous functions
	for (const char* name : {"dofile", "loadfile", "loadlib", "require", "rawequal", "rawget", "rawset", "newproxy", "gcinfo", "collectgarbage"}) {
		// (LuaParser::SetupEnv keeps the raw functions)
		if (parserState && std::strncmp(name, "raw", 3) == 0) continue;
		lua_pushnil(L);
		lua_setglobal(L, name);
	}
	// (Recoil's SyncedPairs / SyncedNext are the stock functions plus a warning
	// when a key is not a string, number or boolean; the stock ones stay)
	lua_pushcfunction(L, LoadStringData);
	lua_setglobal(L, "loadstring");

	// CLuaHandle::AddBasicCalls
	lua_newtable(L);
	SetFunc(L, "Kill", ScriptKill);
	SetFunc(L, "UpdateCallIn", ScriptUpdateCallIn);
	SetFunc(L, "GetName", ScriptGetName);
	SetFunc(L, "GetSynced", ScriptGetSynced);
	SetFunc(L, "GetFullCtrl", ScriptGetFullCtrl);
	SetFunc(L, "GetFullRead", ScriptGetFullRead);
	SetFunc(L, "GetCtrlTeam", ScriptGetCtrlTeam);
	SetFunc(L, "GetReadTeam", ScriptGetReadTeam);
	SetFunc(L, "GetReadAllyTeam", ScriptGetReadAllyTeam);
	SetFunc(L, "GetSelectTeam", ScriptGetSelectTeam);
	SetFunc(L, "GetGlobal", ScriptGetGlobal);
	SetFunc(L, "GetRegistry", ScriptNop);
	SetFunc(L, "GetCallInList", ScriptGetCallInList);
	SetFunc(L, "DelayByFrames", ScriptNop);
	SetFunc(L, "IsEngineMinVersion", ScriptIsEngineMinVersion);
	SetNumber(L, "NO_ACCESS_TEAM", -1);
	SetNumber(L, "ALL_ACCESS_TEAM", -2);
	// CSyncedLuaHandle::Init
	SetFunc(L, "AddActionFallback", ScriptNop);
	SetFunc(L, "RemoveActionFallback", ScriptNop);
	static const struct { const char* get; const char* set; int kind; } kWatch[] = {
		{"GetWatchUnit", "SetWatchUnit", WATCH_UNIT}, {"GetWatchFeature", "SetWatchFeature", WATCH_FEATURE},
		{"GetWatchExplosion", "SetWatchExplosion", WATCH_EXPLOSION}, {"GetWatchProjectile", "SetWatchProjectile", WATCH_PROJECTILE},
		{"GetWatchAllowTarget", "SetWatchAllowTarget", WATCH_ALLOW_TARGET}, {"GetWatchWeapon", "SetWatchWeapon", WATCH_WEAPON},
	};
	for (const auto& w : kWatch) {
		lua_pushstring(L, w.get); lua_pushinteger(L, w.kind); lua_pushcclosure(L, ScriptGetWatch, 1); lua_rawset(L, -3);
		lua_pushstring(L, w.set); lua_pushinteger(L, w.kind); lua_pushcclosure(L, ScriptSetWatch, 1); lua_rawset(L, -3);
	}
	// CLuaRules::AddSyncedCode
	SetFunc(L, "PermitHelperAIs", ScriptNop);
	// LuaInterCall::PushEntriesSynced (no LuaGaia state yet; LuaUI does not exist for synced code)
	PushInterCall(L, "LuaRules", true);
	PushInterCall(L, "LuaGaia", false);
	lua_setglobal(L, "Script");

	lua_getglobal(L, "table");
	SetFunc(L, "new", TableNew);
	lua_pop(L, 1);

	// CLuaHandle::AddCommonModules: math extras (Encoding is left to the stubs)
	lua_getglobal(L, "math");
	SetFunc(L, "random", SyncedRandom);
	SetFunc(L, "randomseed", SyncedRandomSeed);
	SetFunc(L, "hypot", MathHypot);
	SetFunc(L, "diag", MathDiag);
	SetFunc(L, "clamp", MathClamp);
	SetFunc(L, "sgn", MathSgn);
	SetFunc(L, "mix", MathMix);
	SetFunc(L, "round", MathRound);
	SetFunc(L, "erf", MathErf);
	SetFunc(L, "smoothstep", MathSmoothstep);
	SetFunc(L, "normalize", MathNormalize);
	SetFunc(L, "bit_or", MathBitOr);
	SetFunc(L, "bit_and", MathBitAnd);
	SetFunc(L, "bit_xor", MathBitXor);
	SetFunc(L, "bit_inv", MathBitInv);
	SetFunc(L, "bit_bits", MathBitBits);
	lua_pop(L, 1);

	// tracy.*: Recoil registers the table in every Lua state (tracy::LuaRegister, no-ops
	// without TRACY_ENABLE), so BAR never takes its "no support" branch; BAR master's
	// branch would call rawset, which synced Lua does not have
	lua_newtable(L);
#ifdef BARSIM_ZONES
	SetFunc(L, "ZoneBeginN", TracyZoneBeginN);
	SetFunc(L, "ZoneBegin", TracyZoneBegin);
	SetFunc(L, "ZoneBeginS", TracyZoneBegin);
	SetFunc(L, "ZoneBeginNS", TracyZoneBeginN);
	SetFunc(L, "ZoneEnd", TracyZoneEnd);
	SetFunc(L, "Message", TracyMessage);
#else
	for (const char* name : {"ZoneBeginN", "ZoneBegin", "ZoneBeginS", "ZoneBeginNS", "ZoneEnd", "Message"}) SetFunc(L, name, ScriptNop);
#endif
	SetFunc(L, "ZoneName", ScriptNop);
	SetFunc(L, "ZoneText", ScriptNop);
	lua_setglobal(L, "tracy");

	lua_pushcfunction(L, SendToUnsynced); lua_setglobal(L, "SendToUnsynced");
	lua_pushcfunction(L, CallAsTeam); lua_setglobal(L, "CallAsTeam");
	lua_pushnumber(L, COBSCALE); lua_setglobal(L, "COBSCALE");

	// VFS
	lua_newtable(L);
	SetString(L, "RAW", "r");
	SetString(L, "GAME", "M");
	SetString(L, "MAP", "m");
	SetString(L, "BASE", "b");
	SetString(L, "MENU", "e");
	SetString(L, "ZIP", "Mmeb");
	SetString(L, "RAW_FIRST", "rMmeb");
	SetString(L, "ZIP_FIRST", "Mmebr");
	SetString(L, "MOD", "M");
	SetString(L, "RAW_ONLY", "r");
	SetString(L, "ZIP_ONLY", "Mmeb");
	SetFunc(L, "Include", VfsInclude);
	SetFunc(L, "LoadFile", VfsLoadFile);
	SetFunc(L, "FileExists", VfsFileExists);
	SetFunc(L, "DirList", VfsDirList);
	SetFunc(L, "SubDirs", VfsSubDirs);
	SetFunc(L, "PackU8", PackType<uint8_t>);
	SetFunc(L, "PackU16", PackType<uint16_t>);
	SetFunc(L, "PackU32", PackType<uint32_t>);
	SetFunc(L, "PackS8", PackType<int8_t>);
	SetFunc(L, "PackS16", PackType<int16_t>);
	SetFunc(L, "PackS32", PackType<int32_t>);
	SetFunc(L, "PackF32", PackType<float>);
	SetFunc(L, "UnpackU8", UnpackType<uint8_t>);
	SetFunc(L, "UnpackU16", UnpackType<uint16_t>);
	SetFunc(L, "UnpackU32", UnpackType<uint32_t>);
	SetFunc(L, "UnpackS8", UnpackType<int8_t>);
	SetFunc(L, "UnpackS16", UnpackType<int16_t>);
	SetFunc(L, "UnpackS32", UnpackType<int32_t>);
	SetFunc(L, "UnpackF32", UnpackType<float>);
	lua_setglobal(L, "VFS");

	// COB, SFX, LOG
	lua_newtable(L);
	for (const auto& c : kCobConstants) SetNumber(L, c.name, c.value);
	lua_setglobal(L, "COB");
	lua_newtable(L);
	for (const auto& c : kSfxConstants) SetNumber(L, c.name, c.value);
	lua_setglobal(L, "SFX");
	lua_newtable(L);
	SetNumber(L, "DEBUG", 20);
	SetNumber(L, "INFO", 30);
	SetNumber(L, "NOTICE", 35);
	SetNumber(L, "DEPRECATED", 37);
	SetNumber(L, "WARNING", 40);
	SetNumber(L, "ERROR", 50);
	SetNumber(L, "FATAL", 60);
	lua_setglobal(L, "LOG");
	return true;
}

bool LuaHost::Impl::PushDefTables(std::string& error) {
	const auto load = [&](const char* file, Json& out) {
		std::string text, err;
		if (!ReadFile(config.luaDefsDir + "/" + file, text)) {
			error = "missing " + config.luaDefsDir + "/" + file + " (run sim/lua/oracle/run_lua_oracle.py defs)";
			return false;
		}
		if (!Json::Parse(text, out, err)) {
			error = std::string(file) + ": " + err;
			return false;
		}
		return true;
	};
	if (constants.IsNull() && !load("lua_constants.json", constants)) return false;

	// Engine, Game, CMD, CMDTYPE
	for (const char* name : {"Engine", "Game", "CMD", "CMDTYPE"}) {
		PushJson(L, constants[name], true);
		if (std::strcmp(name, "Game") == 0 && config.startPosType != 0) {
			lua_pushnumber(L, config.startPosType);
			lua_setfield(L, -2, "startPosType");
		}
		// Game.waterDamage is the match's (a map option can set it; BAR's lava
		// module reads it), not the recorded constants' 0 (SIM-FULL; BAR's maps: 0)
		if (std::strcmp(name, "Game") == 0 && sim != nullptr && sim->GetMap().waterDamage != 0.0f) {
			lua_pushnumber(L, double(sim->GetMap().waterDamage));
			lua_setfield(L, -2, "waterDamage");
		}
		// 3929fd229 (2026.11.06): Game.useYardmapsForQueuedBuildOverlap
		if (std::strcmp(name, "Game") == 0 && sim != nullptr && sim->EngineAtLeast(Sim::kEngine2026_11_06)) {
			lua_pushboolean(L, sim->Rules().useYardmapsForQueuedBuildOverlap);
			lua_setfield(L, -2, "useYardmapsForQueuedBuildOverlap");
		}
		lua_setglobal(L, name);
	}

	// UnitDefs[id], FeatureDefs[id], WeaponDefs[id] as LuaUnitDefs & co. make
	// them: a table that is empty itself, whose metatable answers every field
	// Recoil's Lua sees. A table-valued field (weapons, customParams,
	// buildOptions, ...) is a fresh table on every read, as in Recoil, where
	// gadgets do write into what they were handed; a field a gadget sets
	// (setupdefs.lua: ud.cost) is stored on the definition itself. def:pairs()
	// walks the fields.
	if (luaL_loadstring(L,
		"local index = ...\n"
		"local function copy(v)\n"
		"	if type(v) ~= 'table' then return v end\n"
		"	local t = {}\n"
		"	for k, x in next, v do t[k] = copy(x) end\n"
		"	return t\n"
		"end\n"
		"return function(proto)\n"
		"	local function nextField(_, k)\n"
		"		local v\n"
		"		k, v = next(proto, k)\n"
		"		return k, copy(v)\n"
		"	end\n"
		"	local methods = {pairs = function() return nextField, nil, nil end, next = nextField}\n"
		"	return setmetatable({}, {__index = index(proto, methods), __metatable = false})\n"
		"end") != 0 || (lua_pushcfunction(L, DefIndexOf), lua_pcall(L, 1, 1, 0)) != 0) {
		error = std::string("defs: ") + lua_tostring(L, -1);
		return false;
	}
	const int meta = lua_gettop(L);
	int defsIndex = 0;
	for (const auto& spec : {std::pair<const char*, const char*>{"lua_unitdefs.json", "UnitDefs"},
	                         {"lua_featuredefs.json", "FeatureDefs"}, {"lua_weapondefs.json", "WeaponDefs"}}) {
		// (parsed once: a host that reloads after a gadget failed reuses them)
		Json& defs = defsJson[defsIndex++];
		if (defs.IsNull() && !load(spec.first, defs)) return false;
		lua_createtable(L, int(defs.array.size()), 0);
		for (const Json& def : defs.array) {
			const int id = def.Int("id", -1);
			if (id < 0) continue;
			lua_pushvalue(L, meta);
			PushJson(L, def, true);
			lua_call(L, 1, 1);
			lua_rawseti(L, -2, id);
		}
		lua_setglobal(L, spec.second);
	}
	lua_settop(L, meta - 1);
	return true;
}

bool LuaHost::Impl::LoadDefs(std::string& error) {
	if (!PushDefTables(error)) return false;

	// teams as the recorded match had them (side, leader); the Sim's own teams
	// are added as they appear
	for (const Json& t : constants["teams"].array) {
		TeamInfo info;
		info.team = t.Int("team", 0);
		info.leader = t.Int("leader", -1);
		info.isAI = t.Bool("isAI", false);
		info.side = t.Str("side", "");
		info.allyTeam = t.Int("allyTeam", info.team);
		info.incomeMultiplier = t.Float("incomeMultiplier", 1.0f);
		const Json& sp = t["startPos"];
		if (sp.IsArray() && sp.array.size() >= 3) {
			info.hasStartPos = true;
			for (int i = 0; i < 3; i++) info.startPos[i] = float(sp.array[size_t(i)].number);
		}
		teams[info.team] = info;
	}
	gaiaTeam = constants.Int("gaiaTeam", -1);
	if (!config.teams.empty()) {
		teams.clear();
		for (const TeamSetup& t : config.teams) {
			TeamInfo info;
			info.team = t.team;
			info.allyTeam = t.allyTeam;
			info.side = t.side;
			info.leader = t.leader;
			info.isAI = t.isAI;
			info.aiId = t.aiId;
			info.aiHost = t.aiHost;
			info.luaAI = t.luaAI;
			info.aiName = t.aiName.empty() ? t.luaAI : t.aiName;
			info.incomeMultiplier = t.incomeMultiplier;
			if (t.hasStartPos) {
				info.hasStartPos = true;
				info.startPos[0] = t.startX;
				info.startPos[2] = t.startZ;
			}
			teams[info.team] = info;
		}
		gaiaTeam = config.gaiaTeam;
	}
	// every team of the match exists in the engine from the start. (A second
	// handle, LuaGaia, set up without the match's teams has only the recorded
	// constants' two; which side the engine's teams are on is settled by then.)
	const bool teamsSettled = config.teams.empty() && config.handle == "LuaGaia";
	for (auto& kv : teams) {
		if (teamsSettled && sim->GetTeam(kv.first) != nullptr) {
			kv.second.allyTeam = sim->AllyTeamOf(kv.first);
			continue;
		}
		sim->SetAllyTeam(kv.first, kv.second.allyTeam);
		sim->AddTeam(kv.first);
		if (kv.second.incomeMultiplier != 1.0f && !config.teams.empty()) {
			struct Team state = *sim->GetTeam(kv.first);
			state.incomeMultiplier = kv.second.incomeMultiplier;
			sim->SetTeamState(kv.first, state);
		}
	}
	// CTeamHandler::LoadFromSetup: every team may have min(the MaxUnits mod
	// option, MAX_UNITS / number of teams) units, Gaia what is left of
	// MAX_UNITS (32,000). BAR's game_dynamic_maxunits moves the limits about
	// from there (Spring.TransferTeamMaxUnits). Only for a match the caller
	// set up (config.teams) with a Gaia team.
	if (!config.teams.empty() && gaiaTeam >= 0 && teams.count(gaiaTeam) != 0 && teams.size() > 1) {
		constexpr int MAX_UNITS = 32000;
		int setupMax = MAX_UNITS;
		const auto opt = config.modOptions.find("maxunits");
		if (opt != config.modOptions.end() && !opt->second.empty()) setupMax = std::atoi(opt->second.c_str());
		const int numTeams = int(teams.size());
		const int perTeam = std::min(setupMax, MAX_UNITS / numTeams);
		for (const auto& kv : teams) {
			sim->SetTeamMaxUnits(kv.first, (kv.first == gaiaTeam) ? MAX_UNITS - (numTeams - 1) * perTeam : perTeam);
		}
	}
	return true;
}

bool LuaHost::Impl::LoadMain(std::string& error) {
	std::string code;
	const std::string file = config.handle + "/main.lua";
	// CSplitLuaHandle::InitSynced: LoadFile with GetInitFileModes(), which is
	// SPRING_VFS_MOD_BASE for LuaRules and SPRING_VFS_MAP_BASE for LuaGaia
	if (!vfs.Load(file, (config.handle == "LuaGaia") ? "mb" : "Mb", code)) {
		error = file + " not found in the unpacked archives";
		return false;
	}
	if (luaL_loadbuffer(L, code.c_str(), code.size(), file.c_str()) != 0) {
		error = file + ": " + lua_tostring(L, -1);
		lua_pop(L, 1);
		return false;
	}
	int status = 0;
	{
		const BudgetScope budgetScope(*this, L, "main.lua", true);
		callDepth++;
		status = lua_pcall(L, 0, 0, 0);
		callDepth--;
	}
	if (status != 0) {
		error = file + ": " + lua_tostring(L, -1);
		lua_pop(L, 1);
		return false;
	}
	return true;
}

// ---------------------------------------------------------------------------
// The definitions parser (LuaHost::RunDefsParser)

namespace {

// LuaParser::DontMessWithMyCase: the keys stay as the Lua wrote them
int ParserDontMessWithMyCase(lua_State* L) {
	lua_pushboolean(L, 1);
	lua_setfield(L, LUA_REGISTRYINDEX, "barsim.parser.keepcase");
	return 0;
}

// LuaParser's Spring.TimeCheck(name, func): calls func
int ParserTimeCheck(lua_State* L) {
	if (!lua_isstring(L, 1) || !lua_isfunction(L, 2)) return luaL_error(L, "Invalid arguments to TimeCheck('string', func, ...)");
	lua_call(L, lua_gettop(L) - 2, 0);
	return 0;
}

// The table at `index` as Json: string keys (lower-cased unless `keepCase`),
// number keys written as integers; functions and other values are left out. In
// a customParams table numbers are strings as lua_tostring makes them (UnitDef
// and WeaponDef read customParams as strings).
void ParserTableToJson(lua_State* L, int index, bool keepCase, Json& out, int depth, bool numbersAsStrings = false) {
	out = Json();
	out.type = Json::Type::Object;
	if (depth > 64) return;
	index = (index < 0) ? lua_gettop(L) + index + 1 : index;
	for (lua_pushnil(L); lua_next(L, index) != 0; lua_pop(L, 1)) {
		std::string key;
		if (lua_type(L, -2) == LUA_TSTRING) {
			key = lua_tostring(L, -2);
			if (!keepCase) for (char& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
		} else if (lua_type(L, -2) == LUA_TNUMBER) {
			char buf[48];
			const double n = lua_tonumber(L, -2);
			if (n == std::floor(n)) std::snprintf(buf, sizeof(buf), "%.0f", n);
			else std::snprintf(buf, sizeof(buf), "%.9g", n);
			key = buf;
		} else {
			continue;
		}
		Json value;
		switch (lua_type(L, -1)) {
			case LUA_TNUMBER:
				if (numbersAsStrings) {
					lua_pushvalue(L, -1);
					value.type = Json::Type::String;
					value.string = lua_tostring(L, -1);
					lua_pop(L, 1);
				} else {
					value.type = Json::Type::Number;
					value.number = double(lua_tonumber(L, -1));
				}
				break;
			case LUA_TBOOLEAN: value.type = Json::Type::Bool; value.boolean = lua_toboolean(L, -1) != 0; break;
			case LUA_TSTRING: {
				size_t len = 0;
				const char* str = lua_tolstring(L, -1, &len);
				value.type = Json::Type::String;
				value.string.assign(str, len);
				break;
			}
			case LUA_TTABLE: {
				std::string lower = key;
				for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
				ParserTableToJson(L, -1, keepCase, value, depth + 1, lower == "customparams");
				break;
			}
			default: continue;
		}
		// (LuaParser's LowerKeys: of two keys that differ in case, the one met last)
		bool replaced = false;
		for (auto& kv : out.object) {
			if (kv.first == key) { kv.second = std::move(value); replaced = true; break; }
		}
		if (!replaced) out.object.emplace_back(std::move(key), std::move(value));
	}
}

}  // namespace

bool LuaHost::RunDefsParser(const HostConfig& config, Json& out, std::string& error) {
	Impl s;
	s.config = config;
	s.parserState = true;
	s.parserRandom.SetSeed(SyncedRNG::DEFAULT_SEED);
	s.config.budgets.instructions = 0;          // (one load, as Recoil's: no budget)
	s.config.budgets.loadInstructions = 0;
	if (!s.vfs.Open(config.vfsDir, error)) return false;
	for (const auto& kv : config.addedFiles) s.vfs.AddFile(kv.first, kv.second);
	if (!s.CreateState(error)) return false;
	lua_State* L = s.L;

	// the teams as the start script sets them up (CGame::LoadDefs runs after
	// the team handler is loaded)
	for (const TeamSetup& t : config.teams) {
		TeamInfo info;
		info.team = t.team;
		info.allyTeam = t.allyTeam;
		info.side = t.side;
		info.leader = t.leader;
		info.isAI = t.isAI;
		info.aiId = t.aiId;
		info.aiHost = t.aiHost;
		info.luaAI = t.luaAI;
		info.aiName = t.aiName.empty() ? t.luaAI : t.aiName;
		info.incomeMultiplier = t.incomeMultiplier;
		s.teams[info.team] = info;
	}
	s.gaiaTeam = config.gaiaTeam;
	for (const PlayerSetup& setup : config.players) {
		s.players.push_back({setup.team, setup.name, setup.spectator, setup.spectator, true, setup.countryCode, setup.rank, setup.customKeys});
	}
	if (s.players.empty()) s.players.push_back({config.playerTeam, "UnnamedPlayer", config.spectator, config.spectator, true, "", 0, {}});
	s.LoadSides();

	// LuaParser::SetupEnv: no synced handle's globals
	for (const char* name : {"SendToUnsynced", "CallAsTeam", "COBSCALE", "COB", "SFX"}) {
		lua_pushnil(L);
		lua_setglobal(L, name);
	}
	lua_newtable(L);
	SetFunc(L, "IsEngineMinVersion", ScriptIsEngineMinVersion);
	lua_setglobal(L, "Script");
	lua_pushcfunction(L, ParserDontMessWithMyCase);
	lua_setglobal(L, "DontMessWithMyCase");
	lua_newtable(L);                            // (Encoding: nothing of it is used by the defs)
	lua_setglobal(L, "Encoding");

	// Game (LuaConstGame) and Engine as the match's Lua sees them
	{
		std::string text, err;
		Json constants;
		if (!ReadFile(config.luaDefsDir + "/lua_constants.json", text) || !Json::Parse(text, constants, err)) {
			error = "defs parser: no " + config.luaDefsDir + "/lua_constants.json " + err;
			return false;
		}
		for (const char* name : {"Engine", "Game"}) {
			PushJson(L, constants[name], true);
			lua_setglobal(L, name);
		}
	}

	// Spring: what LuaParser and CGame::LoadDefs give it
	lua_newtable(L);
	lua_setglobal(L, "Spring");
	s.RegisterSpringApi();
	s.RegisterGameApi();                        // (GetAllyTeamInfo)
	lua_getglobal(L, "Spring");
	const int full = lua_gettop(L);
	lua_newtable(L);
	const int parser = lua_gettop(L);
	for (const char* name : {"Echo", "Log", "GetModOptions", "GetModOption", "GetMapOptions", "GetMapOption",
	                         "GetTeamLuaAI", "GetTeamList", "GetGaiaTeamID", "GetPlayerList", "GetAllyTeamList",
	                         "GetTeamInfo", "GetAllyTeamInfo", "GetAIInfo", "GetTeamAllyTeamID", "AreTeamsAllied",
	                         "ArePlayersAllied", "GetSideData"}) {
		lua_getfield(L, full, name);
		if (lua_isnil(L, -1)) {
			lua_pop(L, 1);
			error = std::string("defs parser: no Spring.") + name;
			return false;
		}
		lua_setfield(L, parser, name);
	}
	SetFunc(L, "TimeCheck", ParserTimeCheck);
	lua_setglobal(L, "Spring");
	lua_settop(L, 0);

	// LuaParser baseDefsParser("gamedata/defs.lua", SPRING_VFS_MOD_BASE, ...)
	std::string code;
	if (!s.vfs.Load("gamedata/defs.lua", "Mb", code)) {
		error = "defs parser: gamedata/defs.lua not found in the unpacked archives";
		return false;
	}
	if (luaL_loadbuffer(L, code.c_str(), code.size(), "gamedata/defs.lua") != 0 || lua_pcall(L, 0, 1, 0) != 0) {
		error = std::string("defs parser: ") + lua_tostring(L, -1);
		return false;
	}
	if (!lua_istable(L, -1)) {
		error = "defs parser: gamedata/defs.lua returned no table";
		return false;
	}
	lua_getfield(L, LUA_REGISTRYINDEX, "barsim.parser.keepcase");
	const bool keepCase = lua_toboolean(L, -1) != 0;
	lua_pop(L, 1);
	ParserTableToJson(L, -1, keepCase, out, 0);
	lua_settop(L, 0);
	return true;
}

// ---------------------------------------------------------------------------

LuaHost::LuaHost() : impl_(new Impl) {}

LuaHost::~LuaHost() {
	if (impl_->sim != nullptr && impl_->sim->GetListener() == this) {
		impl_->sim->SetListener(nullptr);
		// (the Sim's call-ins pointed into this host; the caller's own stay)
		impl_->sim->SetConstructionCallins(impl_->extra);
	}
}

bool LuaHost::Ready() const { return impl_->ready; }

void LuaHost::SetExtraCallins(const Sim::ConstructionCallins& extra) {
	impl_->extra = extra;
	// buildeeOrderPos is the Sim's alone: no gadget has a say in it
	if (impl_->sim != nullptr && !impl_->config.secondary) {
		Sim::ConstructionCallins callins = impl_->installed;
		callins.buildeeOrderPos = extra.buildeeOrderPos;
		// (the gadgets hear of these through the listener; the caller's own
		// hooks, e.g. a stand-in for a gadget that is not loaded, stay)
		// (featureDestroyed already asks impl_->extra, see Init)
		callins.unitDestroyed = extra.unitDestroyed;
		impl_->installed = callins;
		impl_->sim->SetConstructionCallins(callins);
	}
}

bool LuaHost::Init(Sim& sim, const HostConfig& config, std::string& error, const Sim::ConstructionCallins& extra) {
	Impl& s = *impl_;
	s.sim = &sim;
	s.config = config;
	s.extra = extra;
	s.players.clear();
	for (const PlayerSetup& setup : config.players) {
		// (a player number is its place in the list)
		if (setup.id != int(s.players.size())) { error = "players: ids must be 0, 1, ... in order"; return false; }
		s.players.push_back({setup.team, setup.name, setup.spectator, setup.spectator, true, setup.countryCode, setup.rank, setup.customKeys});
	}
	if (s.players.empty()) s.players.push_back({config.playerTeam, "UnnamedPlayer", config.spectator, config.spectator, true, "", 0, {}});
	s.actingPlayer = 0;
	s.startBoxes = config.startBoxes;
	if (!s.vfs.Open(config.vfsDir, error)) return false;
	for (const auto& kv : config.addedFiles) s.vfs.AddFile(kv.first, kv.second);
	if (!config.allGadgets || !config.gadgets.empty()) {
		std::set<std::string> names;
		for (const std::string& g : config.gadgets) names.insert(Vfs::Normalize(g));
		s.vfs.SetDirFilter("luarules/gadgets/", names);
	}
	// the Sim asks the gadgets from now on (once they are loaded: `ready`)
	if (!config.secondary) sim.SetListener(this);
	Sim::ConstructionCallins callins = extra;
	Impl* const impl = impl_.get();
	callins.allowUnitBuildStep = [impl](int builderId, int unitId, float step) {
		if (impl->extra.allowUnitBuildStep && !impl->extra.allowUnitBuildStep(builderId, unitId, step)) return false;
		const Unit* builder = impl->sim->GetUnit(builderId);
		const Unit* unit = impl->sim->GetUnit(unitId);
		if (!impl->ready || builder == nullptr || unit == nullptr || !impl->PushCallin("AllowUnitBuildStep")) return true;
		lua_State* L = impl->L;
		lua_pushnumber(L, builderId);
		lua_pushnumber(L, builder->team);
		lua_pushnumber(L, unitId);
		lua_pushnumber(L, unit->def->id);
		lua_pushnumber(L, step);
		if (!impl->Call("AllowUnitBuildStep", 5, 1)) return true;
		const bool allow = lua_isboolean(L, -1) ? lua_toboolean(L, -1) : true;
		lua_pop(L, 1);
		return allow;
	};
	callins.allowFeatureBuildStep = [impl](int builderId, int featureId, float step) {
		if (impl->extra.allowFeatureBuildStep && !impl->extra.allowFeatureBuildStep(builderId, featureId, step)) return false;
		const Unit* builder = impl->sim->GetUnit(builderId);
		const Feature* feature = impl->sim->GetFeature(featureId);
		if (!impl->ready || builder == nullptr || feature == nullptr || !impl->PushCallin("AllowFeatureBuildStep")) return true;
		lua_State* L = impl->L;
		lua_pushnumber(L, builderId);
		lua_pushnumber(L, builder->team);
		lua_pushnumber(L, featureId);
		lua_pushnumber(L, feature->def->id);
		lua_pushnumber(L, step);
		if (!impl->Call("AllowFeatureBuildStep", 5, 1)) return true;
		const bool allow = lua_isboolean(L, -1) ? lua_toboolean(L, -1) : true;
		lua_pop(L, 1);
		return allow;
	};
	callins.allowUnitCreation = [impl](int unitDefId, int builderId, bool& drop) {
		if (impl->extra.allowUnitCreation && !impl->extra.allowUnitCreation(unitDefId, builderId, drop)) return false;
		const Unit* builder = impl->sim->GetUnit(builderId);
		if (!impl->ready || builder == nullptr || !impl->PushCallin("AllowUnitCreation")) return true;
		lua_State* L = impl->L;
		lua_pushnumber(L, unitDefId);
		lua_pushnumber(L, builderId);
		lua_pushnumber(L, builder->team);
		// CBuilder::StartBuild passes the build position and facing (a factory
		// passes none): the build order in front of the builder's queue
		int argc = 3;
		if (!builder->def->isFactory && !builder->queue.empty() && builder->queue.front().id == -unitDefId && builder->queue.front().numParams >= 3) {
			const Command& c = builder->queue.front();
			const int facing = (c.numParams >= 4) ? (ToInt(c.params[3]) & 3) : 0;
			const Vec3 pos = impl->sim->Pos2BuildPos(unitDefId, c.params[0], c.params[2], facing);
			lua_pushnumber(L, pos.x);
			lua_pushnumber(L, pos.y);
			lua_pushnumber(L, pos.z);
			lua_pushnumber(L, facing);
			argc = 7;
		}
		if (!impl->Call("AllowUnitCreation", argc, 2)) return true;
		const bool allow = lua_isboolean(L, -2) ? lua_toboolean(L, -2) : true;
		drop = lua_isboolean(L, -1) ? lua_toboolean(L, -1) : true;
		lua_pop(L, 2);
		return allow;
	};
	callins.unitDestroyed = s.extra.unitDestroyed;
	// The Sim fells a crushed tree itself (BAR's gfx_tree_feller, which
	// destroys the tree and puts a copy in its place; the Sim keeps the tree)
	// and reports the destruction other gadgets hear of through this hook
	// only. A feature that really goes reaches the gadgets through the
	// listener, so only the felled tree is passed on here.
	callins.featureDestroyed = [this, impl](int featureId) {
		if (impl->extra.featureDestroyed) impl->extra.featureDestroyed(featureId);
		const Feature* f = impl->sim->GetFeature(featureId);
		if (f != nullptr && !f->deleteMe) {
			FeatureDestroyed(featureId);
			impl->felledFeatures.insert(featureId);
		}
	};
	s.installed = callins;
	if (!config.secondary) sim.SetConstructionCallins(callins);

	// A gadget whose own file fails while the handler loads (an API the host
	// lacks, say) would take the whole handler with it, as it would in Recoil.
	// The host loads again without that gadget and notes it, so that one
	// missing function does not hide what the other gadgets do.
	std::set<std::string> excluded;
	for (;;) {
		if (s.L != nullptr) {
			DetachLuaUnitScripts(s);
			lua_close(s.L);
			s.L = nullptr;
		}
		s.gameRules.clear();
		s.teamRules.clear();
		s.unitRules.clear();
		s.featureRules.clear();
		s.felledFeatures.clear();
		s.unitExtra.clear();
		s.laneL = Impl::LaneLState();
		if (!s.CreateState(error)) return false;
		if (!s.LoadDefs(error)) return false;
		s.SyncTeams();

		lua_newtable(s.L);
		lua_setglobal(s.L, "Spring");
		s.RegisterSpringApi();
		lua_getglobal(s.L, "Spring");
		s.RegisterUnitScriptApi();
		s.RegisterRotationApi();
		s.RegisterStubs();
		lua_pop(s.L, 1);
		s.RegisterAirApi();   // api_air.cpp
		s.RegisterTransportApi();   // api_transport.cpp
		s.RegisterMatchApi(); // api_match.cpp
		s.RegisterPieceApi(); // api_pieces.cpp
		s.RegisterProjectileApi(); // api_projectile.cpp
		s.RegisterWeaponLaneApi(); // api_weapon_lane.cpp (SIM-WEAP)
		s.RegisterTeamStatsApi(); // api_team_stats.cpp
		s.RegisterGameApi();       // lane L: api_game.cpp
		s.RegisterObjectsApi();    // api_objects.cpp
		s.RegisterTerrainApi();    // api_terrain.cpp
		s.RegisterMoveCtrlApi();   // api_movectrl.cpp
		s.RegisterLosApi();   // api_los.cpp: only when the Sim has line of sight on
		lua_getglobal(s.L, "Spring");
		s.ApplyEngineVersionNames();   // UPSTREAM-SYNC: the Spring.* names of the Sim's engine version
		s.InstallAccessGates();        // access.cpp: CallAsTeam's read and control tests
		SettleBeforeChanges(s.L);
		lua_pop(s.L, 1);
		lua_settop(s.L, 0);

		s.LoadMapStartPositions();
		s.LoadSides();
		s.errorGadget.clear();
		if (s.LoadMain(error)) break;

		// the gadget whose code was running (IncludeErrorHandler)
		const std::string gadget = s.errorGadget;
		if (gadget.empty() || gadget.find('/') != std::string::npos || excluded.count(gadget) != 0 || excluded.size() >= 400) return false;
		excluded.insert(gadget);
		s.loadFailures.emplace_back(gadget, error);
		s.vfs.SetDirExclude("luarules/gadgets/", excluded);
		error.clear();
	}
	lua_settop(s.L, 0);
	s.ready = true;
	// which gadgets run here (a secondary host answers for none: the Sim's
	// listener is the LuaRules host)
	s.loadedGadgets.clear();
	for (const GadgetStatus& g : Gadgets()) {
		std::string name = Vfs::Normalize(g.file);
		if (name.size() > 4 && name.compare(name.size() - 4, 4, ".lua") == 0) name.resize(name.size() - 4);
		s.loadedGadgets.insert(name);
	}
	return true;
}

bool LuaHost::Runs(std::string_view fileBaseName) const {
	return impl_->ready && impl_->loadedGadgets.count(std::string(fileBaseName)) != 0;
}

const std::vector<std::pair<std::string, std::string>>& LuaHost::LoadFailures() const { return impl_->loadFailures; }

void LuaHost::GamePreload() {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { GamePreload(); });
	if (!s.ready || !s.PushCallin("GamePreload")) return;
	s.Call("GamePreload", 0, 0);
}

void LuaHost::GameStart() {
	Impl& s = *impl_;
	// CTeamHandler::SetDefaultStartPositions: who never chose one starts near
	// the middle of the start box
	if (s.config.startPosType == 2 && !s.gameStarted) {
		const float w = float(s.sim->GetMap().mapx * SQUARE_SIZE), h = float(s.sim->GetMap().mapy * SQUARE_SIZE);
		for (auto& kv : s.teams) {
			TeamInfo& info = kv.second;
			if (info.team == s.gaiaTeam || info.hasStartPos) continue;
			std::array<float, 4> box{0.0f, 0.0f, 1.0f, 1.0f};
			const auto it = s.startBoxes.find(info.allyTeam);
			if (it != s.startBoxes.end()) box = it->second;
			const float offset = float((info.team - int(s.teams.size())) * 4 * SQUARE_SIZE);
			info.startPos[0] = offset + (w * box[0] + w * box[2]) * 0.5f;
			info.startPos[2] = offset + (h * box[1] + h * box[3]) * 0.5f;
			info.hasStartPos = true;
		}
	}
	const UnsyncedAfter again(s, [&, this] { GameStart(); });
	s.gameStarted = true;
	if (!s.ready || !s.PushCallin("GameStart")) return;
	s.Call("GameStart", 0, 0);
}

void LuaHost::Shutdown() {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("Shutdown")) return;
	s.Call("Shutdown", 0, 0);
}

// CLuaHandle::GameFramePost(frameNum)
void LuaHost::GameFramePost(int frame) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { GameFramePost(frame); });
	if (!s.ready || !s.PushCallin("GameFramePost")) return;
	lua_pushnumber(s.L, frame);
	s.Call("GameFramePost", 1, 0);
}

// Messages for LuaRules travel over the net in Recoil and arrive between
// frames (CLuaHandle::RecvLuaMsg(msg, playerID)): Spring.GetGameFrame() is the
// frame before. What is sent meanwhile comes a frame later.
void LuaHost::BetweenFrames() {
	Impl& s = *impl_;
	if (!s.ready || s.inUnsynced) return;
	s.messagesHeardFor = s.sim->Frame() + 1;
	if (s.luaRulesMsgs.empty()) return;
	std::vector<std::pair<std::string, int>> msgs;
	msgs.swap(s.luaRulesMsgs);
	for (const auto& m : msgs) {
		if (!s.PushCallin("RecvLuaMsg")) break;
		lua_pushlstring(s.L, m.first.data(), m.first.size());
		lua_pushnumber(s.L, m.second);
		if (s.Call("RecvLuaMsg", 2, 1)) lua_pop(s.L, 1);
	}
}

void LuaHost::GameFrame(int frame) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { GameFrame(frame); });
	if (s.messagesHeardFor != frame) BetweenFrames();          // (frames nobody stepped: AdvanceIdleFrames)
	if (s.config.allocSeed != 0 && s.L != nullptr && frame % int(97 + s.config.allocSeed % 101) == 0) lua_gc(s.L, LUA_GCCOLLECT, 0);
	if (!s.ready || !s.PushCallin("GameFrame")) return;
	lua_pushnumber(s.L, frame);
	s.Call("GameFrame", 1, 0);
	// debugging aid: BARSIM_LUA_FRAME_EVAL="return ..." runs after every
	// GameFrame and prints what it returns (nothing printed for no result)
	static const char* frameEval = std::getenv("BARSIM_LUA_FRAME_EVAL");
	if (frameEval != nullptr && *frameEval != 0 && !s.inUnsynced) {
		std::string result;
		const bool ok = RunString(frameEval, result);
		if (!ok || !result.empty()) std::fprintf(stderr, "[lua frame %d] %s\n", frame, result.c_str());
	}
}

void LuaHost::OnUnitEvent(const Sim::UnitEvent& ev) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { OnUnitEvent(ev); });
	if (!s.ready) return;
	lua_State* L = s.L;
	switch (ev.type) {
		case Sim::UnitEvent::Created: {
			// a new unit starts clean (its id may have been used before)
			if (!s.inUnsynced) {
				s.unitRules.erase(ev.id);
				if (s.unitExtra.erase(ev.id) != 0) ++s.cmdDescsRevision;
				s.laneL.unitTooltips.erase(ev.id);   // (CUnit::PostInit: unitToolTipMap.Set(id, humanName - tooltip))
				s.TeamUnitAdded(ev.id, ev.team);
			}
			if (!s.PushCallin("UnitCreated")) break;
			lua_pushnumber(L, ev.id);
			lua_pushnumber(L, ev.defId);
			lua_pushnumber(L, ev.team);
			if (ev.builder >= 0) lua_pushnumber(L, ev.builder);
			s.Call("UnitCreated", (ev.builder >= 0) ? 4 : 3, 0);
		} break;
		case Sim::UnitEvent::Finished: {
			if (!s.PushCallin("UnitFinished")) break;
			lua_pushnumber(L, ev.id);
			lua_pushnumber(L, ev.defId);
			lua_pushnumber(L, ev.team);
			s.Call("UnitFinished", 3, 0);
		} break;
		case Sim::UnitEvent::Destroyed: {
			if (s.PushCallin("UnitDestroyed")) {
				lua_pushnumber(L, ev.id);
				lua_pushnumber(L, ev.defId);
				lua_pushnumber(L, ev.team);
				// LuaUtils::PushAttackerInfo
				const Unit* attacker = s.sim->GetUnit(ev.attacker);
				if (attacker != nullptr) {
					lua_pushnumber(L, attacker->id);
					lua_pushnumber(L, attacker->def->id);
					lua_pushnumber(L, attacker->team);
				} else {
					lua_pushnil(L); lua_pushnil(L); lua_pushnil(L);
				}
				// weaponDefID as CUnit::KillUnit was given it: a weapon definition
				// id, -DAMAGE_* (reclaimed -12, self-destruct -10, Lua -21, ...), or
				// 0 when the engine names nothing
				lua_pushnumber(L, ev.weaponDefId);
				s.Call("UnitDestroyed", 7, 0);
			}
			// what Lua kept for the unit goes with it (the rules params when
			// the unit is deleted, as in Recoil; the host keeps them until the
			// id is used again: see OnUnitEvent Created)
		} break;
	}
}

void LuaHost::OnFactoryEvent(const Sim::FactoryEvent& ev) {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("UnitFromFactory")) return;
	const Unit* unit = s.sim->GetUnit(ev.unitId);
	const Unit* factory = s.sim->GetUnit(ev.factoryId);
	if (unit == nullptr || factory == nullptr) { lua_pop(s.L, 1); return; }
	lua_State* L = s.L;
	lua_pushnumber(L, unit->id);
	lua_pushnumber(L, unit->def->id);
	lua_pushnumber(L, unit->team);
	lua_pushnumber(L, factory->id);
	lua_pushnumber(L, factory->def->id);
	lua_pushboolean(L, ev.userOrders);
	s.Call("UnitFromFactory", 6, 0);
}

void LuaHost::RenderUnitDestroyed(int unitId) {
	Impl& s = *impl_;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (s.ready && unit != nullptr && s.PushCallin("RenderUnitDestroyed")) {
		lua_pushnumber(s.L, unit->id);
		lua_pushnumber(s.L, unit->def->id);
		lua_pushnumber(s.L, unit->team);
		s.Call("RenderUnitDestroyed", 3, 0);
	}
	// CUnit::~CUnit: the unit's rules params go with it
	s.unitRules.erase(unitId);
	if (s.unitExtra.erase(unitId) != 0) ++s.cmdDescsRevision;
	// CUnitHandler::DeleteUnit
	s.TeamUnitRemoved(unitId);
}

void LuaHost::FeatureCreated(int featureId) {
	Impl& s = *impl_;
	s.featureDirs.erase(featureId);     // (the id of a feature that is gone may come again)
	s.laneL.featureAirLos.erase(featureId);
	s.laneL.featureNoSelect.erase(featureId);
	if (!s.ready || !s.PushCallin("FeatureCreated")) return;
	const Feature* f = s.sim->GetFeature(featureId);
	lua_pushnumber(s.L, featureId);
	lua_pushnumber(s.L, (f != nullptr && f->team >= 0) ? s.AllyTeamOf(f->team) : -1);
	s.Call("FeatureCreated", 2, 0);
}

void LuaHost::FeatureDestroyed(int featureId) {
	Impl& s = *impl_;
	// A felled tree goes for good: the gadgets heard of its destruction when
	// it was felled (see Init). In Recoil they also hear the copy the tree
	// feller put in its place go, by then sunk below the ground; that second
	// call is not made.
	if (!s.inUnsynced && s.felledFeatures.erase(featureId) != 0) {
		s.featureRules.erase(featureId);
		s.featureDirs.erase(featureId);
		return;
	}
	const UnsyncedAfter again(s, [&, this] { FeatureDestroyed(featureId); });
	if (s.ready && s.PushCallin("FeatureDestroyed")) {
		const Feature* f = s.sim->GetFeature(featureId);
		lua_pushnumber(s.L, featureId);
		lua_pushnumber(s.L, (f != nullptr && f->team >= 0) ? s.AllyTeamOf(f->team) : -1);
		s.Call("FeatureDestroyed", 2, 0);
	}
	s.featureRules.erase(featureId);
	s.featureDirs.erase(featureId);
}

static int PushUnitAndCommand(LuaHost::Impl& s, const Unit& unit, const Command& cmd) {
	lua_State* L = s.L;
	lua_pushnumber(L, unit.id);
	lua_pushnumber(L, unit.def->id);
	lua_pushnumber(L, unit.team);
	lua_pushnumber(L, cmd.id);
	s.PushCommandParams(cmd);
	s.PushCommandOptions(cmd);
	lua_pushnumber(L, cmd.tag);
	return 7;
}

bool LuaHost::AllowCommand(int unitId, const Command& cmd, bool engineOrder, bool) {
	Impl& s = *impl_;
	// an order Lua gives (Spring.GiveOrderToUnit) is fromSynced and fromLua with
	// player -1; one a player gives comes over the net and is fromSynced too
	// (CSelectedUnitsHandlerAI::GiveCommandNet, AINetOrder: true, false); one the
	// engine gives itself (a factory's orders for a finished unit:
	// CCommandAI::GiveCommand(c)) has the team's leader as its player
	const bool fromLua = s.inGiveOrder > 0 && !engineOrder;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("AllowCommand")) return true;
	const int argc = PushUnitAndCommand(s, *unit, cmd);
	lua_pushnumber(s.L, fromLua ? -1 : (engineOrder ? s.Team(unit->team).leader : s.actingPlayer));   // playerNum
	lua_pushboolean(s.L, true);
	lua_pushboolean(s.L, fromLua);
	if (!s.Call("AllowCommand", argc + 3, 1)) return true;
	const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : true;
	lua_pop(s.L, 1);
	return allow;
}

// CLuaHandle::Cob2Lua
bool LuaHost::Cob2Lua(const std::string& name, int unitId, int argCount, int* args) {
	Impl& s = *impl_;
	static int cob2LuaDepth = 0;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr) return false;
	if (cob2LuaDepth >= 16) return false;   // ("Cob2Lua() call overflow")
	lua_State* L = s.L;
	const int top = lua_gettop(L);
	if (!s.PushCallin(name.c_str())) return false;   // ("missing function")
	lua_pushnumber(L, unit->id);
	lua_pushnumber(L, unit->def->id);
	lua_pushnumber(L, unit->team);
	for (int a = 0; a < argCount; a++) lua_pushnumber(L, args[a]);
	cob2LuaDepth++;
	const bool ok = s.Call(name.c_str(), 3 + argCount, LUA_MULTRET);
	cob2LuaDepth--;
	if (!ok) {
		lua_settop(L, top);
		return false;
	}
	const int retArgs = std::min(lua_gettop(L) - top, MAX_LUA_COB_ARGS - 1);
	args[0] = 1;   // success
	for (int a = 1; a <= retArgs; a++) {
		const int index = a + top;
		if (lua_isnumber(L, index)) {
			args[a] = LuaToInt(L, index);
		} else if (lua_isboolean(L, index)) {
			args[a] = lua_toboolean(L, index) ? 1 : 0;
		} else if (lua_istable(L, index)) {
			lua_rawgeti(L, index, 1);
			lua_rawgeti(L, index, 2);
			if (lua_isnumber(L, -2) && lua_isnumber(L, -1)) {
				const int x = LuaToInt(L, -2), z = LuaToInt(L, -1);
				args[a] = ((x << 16) | (z & 0xffff));   // PACKXZ
			} else {
				args[a] = 0;
			}
			lua_pop(L, 2);
		} else {
			args[a] = 0;
		}
	}
	lua_settop(L, top);
	return true;
}

bool LuaHost::CommandFallback(int unitId, const Command& cmd) {
	Impl& s = *impl_;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("CommandFallback")) return true;
	if (!s.Call("CommandFallback", PushUnitAndCommand(s, *unit, cmd), 1)) return true;
	const bool remove = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : true;
	lua_pop(s.L, 1);
	return remove;
}

bool LuaHost::UnitCommandDescriptions(int unitId, std::vector<CommandDescription>& out) const {
	out.clear();
	const auto extra = impl_->unitExtra.find(unitId);
	if (extra == impl_->unitExtra.end() || !extra->second.hasCmdDescs) return false;
	out.reserve(extra->second.cmdDescs.size());
	for (const CmdDesc& d : extra->second.cmdDescs) {
		CommandDescription c;
		c.id = d.id; c.type = d.type;
		c.name = d.name; c.action = d.action; c.cursor = d.cursor; c.texture = d.texture; c.tooltip = d.tooltip;
		c.queueing = d.queueing; c.hidden = d.hidden; c.disabled = d.disabled; c.showUnique = d.showUnique; c.onlyTexture = d.onlyTexture;
		c.params = d.params;
		out.push_back(std::move(c));
	}
	return true;
}

uint64_t LuaHost::CommandDescriptionsRevision() const { return impl_->cmdDescsRevision; }

bool LuaHost::CustomCommandIsState(int unitId, int cmdId) {
	const auto extra = impl_->unitExtra.find(unitId);
	if (extra == impl_->unitExtra.end()) return false;
	for (const CmdDesc& d : extra->second.cmdDescs) {
		if (d.id == cmdId && !d.queueing) return true;
	}
	return false;
}

void LuaHost::UnitCommand(int unitId, const Command& cmd, bool engineOrder, bool) {
	Impl& s = *impl_;
	const bool fromLua = s.inGiveOrder > 0 && !engineOrder;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("UnitCommand")) return;
	const int argc = PushUnitAndCommand(s, *unit, cmd);
	lua_pushnumber(s.L, fromLua ? -1 : (engineOrder ? s.Team(unit->team).leader : s.actingPlayer));
	lua_pushboolean(s.L, true);
	lua_pushboolean(s.L, fromLua);
	s.Call("UnitCommand", argc + 3, 0);
}

// CTeam::Died: the team's players are demoted to spectators
// (CPlayer::StartSpectating: eventHandler.PlayerChanged), then
// eventHandler.TeamDied; the team is not dead yet while the gadgets hear it.
void LuaHost::TeamDied(int team) {
	Impl& s = *impl_;
	for (size_t i = 0; i < s.players.size(); ++i) {
		if (s.players[i].spectator || s.players[i].team != team) continue;
		s.players[i].spectator = true;
		s.PlayerChanged(int(i));
	}
	if (!s.ready || !s.PushCallin("TeamDied")) return;
	lua_pushnumber(s.L, team);
	s.Call("TeamDied", 1, 0);
}

// CLuaHandle::GameOver
void LuaHost::GameOver(const std::vector<int>& winningAllyTeams) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { GameOver(winningAllyTeams); });
	s.gameOver = true;
	if (!s.ready || !s.PushCallin("GameOver")) return;
	lua_createtable(s.L, int(winningAllyTeams.size()), 0);
	for (size_t i = 0; i < winningAllyTeams.size(); i++) {
		lua_pushnumber(s.L, winningAllyTeams[i]);
		lua_rawseti(s.L, -2, int(i + 1));
	}
	s.Call("GameOver", 1, 0);
}

// ---- CCommandAI::FinishCommand ---------------------------------------------

// CLuaHandle::UnitCmdDone: LuaUtils::PushUnitAndCommand
void LuaHost::UnitCmdDone(int unitId, const Command& cmd) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { UnitCmdDone(unitId, cmd); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("UnitCmdDone")) return;
	const int argc = PushUnitAndCommand(s, *unit, cmd);
	s.Call("UnitCmdDone", argc, 0);
}

// CLuaHandle::UnitIdle (UnitCallIn: unitID, unitDefID, unitTeam)
void LuaHost::UnitIdle(int unitId) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { UnitIdle(unitId); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("UnitIdle")) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, unit->team);
	s.Call("UnitIdle", 3, 0);
}

// ---- projectiles, damage, explosions ----------------------------------------

static const Projectile* FindProjectile(const Sim& sim, int projectileId) {
	for (const Projectile& p : sim.Projectiles()) if (p.id == projectileId) return &p;
	return nullptr;
}

// CLuaHandle::ProjectileCreated(projectileID, ownerID, weaponDefID): weapon
// projectiles of a watched weapon definition, and the pieces of dead units
// when those are watched (weaponDefID -1)
void LuaHost::ProjectileCreated(int projectileId) {
	Impl& s = *impl_;
	if (!s.ready) return;
	const Projectile* p = FindProjectile(*s.sim, projectileId);
	if (p == nullptr) return;
	const bool piece = (p->type == ProjectileType::Piece);
	if (!p->weapon && !piece) return;
	if (p->weapon && s.watchProjectileDefs.count(p->weaponDef) == 0) return;
	if (piece && !s.watchPieceProjectiles) return;
	if (!s.PushCallin("ProjectileCreated")) return;
	lua_pushnumber(s.L, p->id);
	lua_pushnumber(s.L, (s.sim->GetUnit(p->ownerId) != nullptr) ? p->ownerId : -1);
	lua_pushnumber(s.L, p->weapon ? p->weaponDef : -1);
	s.Call("ProjectileCreated", 3, 0);
}

// CLuaHandle::ProjectileDestroyed(projectileID, ownerID, weaponDefID)
void LuaHost::ProjectileDestroyed(int projectileId) {
	Impl& s = *impl_;
	if (s.laneL.touched) {
		s.laneL.projectileAirLos.erase(projectileId);
		s.laneL.projectileAlwaysVisible.erase(projectileId);
		s.laneL.projectileCeg.erase(projectileId);
	}
	if (!s.ready) return;
	const Projectile* p = FindProjectile(*s.sim, projectileId);
	if (p == nullptr) return;
	const bool piece = (p->type == ProjectileType::Piece);
	if (!p->weapon && !piece) return;
	if (p->weapon && s.watchProjectileDefs.count(p->weaponDef) == 0) return;
	if (piece && !s.watchPieceProjectiles) return;
	if (!s.PushCallin("ProjectileDestroyed")) return;
	lua_pushnumber(s.L, p->id);
	lua_pushnumber(s.L, p->ownerId);          // CProjectile::GetOwnerID: the id, alive or not
	lua_pushnumber(s.L, p->weapon ? p->weaponDef : -1);
	s.Call("ProjectileDestroyed", 3, 0);
}

// What the two pre-damage call-ins answer (CSyncedLuaHandle): newDamage is
// obligatory, impulseMult optional; true (drop the damage) when both are 0.
static bool ReadPreDamaged(lua_State* L, float* newDamage, float* impulseMult) {
	if (lua_isnumber(L, -2)) *newDamage = float(lua_tonumber(L, -2));
	if (lua_isnumber(L, -1)) *impulseMult = float(lua_tonumber(L, -1));
	lua_pop(L, 2);
	return (*newDamage == 0.0f && *impulseMult == 0.0f);
}

// CSyncedLuaHandle::UnitPreDamaged(unitID, unitDefID, unitTeam, damage,
// paralyzer, weaponDefID, projectileID[, attackerID, attackerDefID,
// attackerTeam]) -> newDamage, impulseMult
bool LuaHost::UnitPreDamaged(int unitId, int attackerId, float damage, int weaponDefId, int projectileId, bool paralyzer,
                             float* newDamage, float* impulseMult) {
	Impl& s = *impl_;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("UnitPreDamaged")) return false;
	lua_State* L = s.L;
	int argc = 7;
	lua_pushnumber(L, unit->id);
	lua_pushnumber(L, unit->def->id);
	lua_pushnumber(L, unit->team);
	lua_pushnumber(L, damage);
	lua_pushboolean(L, paralyzer);
	lua_pushnumber(L, weaponDefId);
	lua_pushnumber(L, projectileId);
	if (const Unit* attacker = s.sim->GetUnit(attackerId)) {
		lua_pushnumber(L, attacker->id);
		lua_pushnumber(L, attacker->def->id);
		lua_pushnumber(L, attacker->team);
		argc += 3;
	}
	if (!s.Call("UnitPreDamaged", argc, 2)) return false;
	return ReadPreDamaged(L, newDamage, impulseMult);
}

// CLuaHandle::UnitDamaged(unitID, unitDefID, unitTeam, damage, paralyzer,
// weaponDefID, projectileID, attackerID, attackerDefID, attackerTeam)
void LuaHost::UnitDamaged(int unitId, int attackerId, float damage, int weaponDefId, int projectileId, bool paralyzer) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { UnitDamaged(unitId, attackerId, damage, weaponDefId, projectileId, paralyzer); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("UnitDamaged")) return;
	lua_State* L = s.L;
	lua_pushnumber(L, unit->id);
	lua_pushnumber(L, unit->def->id);
	lua_pushnumber(L, unit->team);
	lua_pushnumber(L, damage);
	lua_pushboolean(L, paralyzer);
	lua_pushnumber(L, weaponDefId);
	lua_pushnumber(L, projectileId);
	// LuaUtils::PushAttackerInfo
	if (const Unit* attacker = s.sim->GetUnit(attackerId)) {
		lua_pushnumber(L, attacker->id);
		lua_pushnumber(L, attacker->def->id);
		lua_pushnumber(L, attacker->team);
	} else {
		lua_pushnil(L); lua_pushnil(L); lua_pushnil(L);
	}
	s.Call("UnitDamaged", 10, 0);
}

// CSyncedLuaHandle::FeaturePreDamaged(featureID, featureDefID, featureTeam,
// damage, weaponDefID, projectileID[, attackerID, attackerDefID,
// attackerTeam]) -> newDamage, impulseMult
bool LuaHost::FeaturePreDamaged(int featureId, int attackerId, float damage, int weaponDefId, int projectileId,
                                float* newDamage, float* impulseMult) {
	Impl& s = *impl_;
	const Feature* feature = s.sim->GetFeature(featureId);
	if (!s.ready || feature == nullptr || !s.PushCallin("FeaturePreDamaged")) return false;
	lua_State* L = s.L;
	int argc = 6;
	lua_pushnumber(L, feature->id);
	lua_pushnumber(L, feature->def->id);
	lua_pushnumber(L, feature->team);
	lua_pushnumber(L, damage);
	lua_pushnumber(L, weaponDefId);
	lua_pushnumber(L, projectileId);
	if (const Unit* attacker = s.sim->GetUnit(attackerId)) {
		lua_pushnumber(L, attacker->id);
		lua_pushnumber(L, attacker->def->id);
		lua_pushnumber(L, attacker->team);
		argc += 3;
	}
	if (!s.Call("FeaturePreDamaged", argc, 2)) return false;
	return ReadPreDamaged(L, newDamage, impulseMult);
}

// CLuaHandle::FeatureDamaged(featureID, featureDefID, featureTeam, damage,
// weaponDefID, projectileID, attackerID, attackerDefID, attackerTeam)
void LuaHost::FeatureDamaged(int featureId, int attackerId, float damage, int weaponDefId, int projectileId) {
	Impl& s = *impl_;
	const Feature* feature = s.sim->GetFeature(featureId);
	if (!s.ready || feature == nullptr || !s.PushCallin("FeatureDamaged")) return;
	lua_State* L = s.L;
	lua_pushnumber(L, feature->id);
	lua_pushnumber(L, feature->def->id);
	lua_pushnumber(L, feature->team);
	lua_pushnumber(L, damage);
	lua_pushnumber(L, weaponDefId);
	lua_pushnumber(L, projectileId);
	if (const Unit* attacker = s.sim->GetUnit(attackerId)) {
		lua_pushnumber(L, attacker->id);
		lua_pushnumber(L, attacker->def->id);
		lua_pushnumber(L, attacker->team);
	} else {
		lua_pushnil(L); lua_pushnil(L); lua_pushnil(L);
	}
	s.Call("FeatureDamaged", 9, 0);
}

// CLuaHandle::Explosion(weaponDefID, px, py, pz, ownerID, projectileID): only
// for watched weapon definitions, never for a piece of debris (a negative
// id). What it answers (whether the engine's effect is skipped) is a client's
// business and is dropped.
void LuaHost::Explosion(int weaponDefId, const ExplosionParams& params) {
	Impl& s = *impl_;
	if (!s.ready || weaponDefId < 0 || s.watchExplosionDefs.count(weaponDefId) == 0) return;
	if (!s.PushCallin("Explosion")) return;
	lua_State* L = s.L;
	lua_pushnumber(L, weaponDefId);
	lua_pushnumber(L, params.pos.x);
	lua_pushnumber(L, params.pos.y);
	lua_pushnumber(L, params.pos.z);
	if (s.sim->GetUnit(params.ownerId) != nullptr) lua_pushnumber(L, params.ownerId); else lua_pushnil(L);
	lua_pushnumber(L, params.projectileId);
	if (s.Call("Explosion", 6, 1)) lua_pop(L, 1);
}

// CSyncedLuaHandle::AllowFeatureCreation(featureDefID, teamID, x, y, z)
bool LuaHost::AllowFeatureCreation(int featureDefIndex, int team, const Vec3& pos) {
	Impl& s = *impl_;
	if (!s.ready || featureDefIndex < 0 || size_t(featureDefIndex) >= s.sim->Defs().featureDefs.size()) return true;
	if (!s.PushCallin("AllowFeatureCreation")) return true;
	lua_State* L = s.L;
	lua_pushnumber(L, s.sim->Defs().featureDefs[size_t(featureDefIndex)].id);
	lua_pushnumber(L, team);
	lua_pushnumber(L, pos.x);
	lua_pushnumber(L, pos.y);
	lua_pushnumber(L, pos.z);
	if (!s.Call("AllowFeatureCreation", 5, 1)) return true;
	const bool allow = lua_isboolean(L, -1) ? lua_toboolean(L, -1) : true;
	lua_pop(L, 1);
	return allow;
}

// CSyncedLuaHandle::AllowWeaponTargetCheck(attackerID, attackerWeaponNum,
// attackerWeaponDefID) -> -1 (the engine decides), 0 or 1; watched weapon
// definitions only. Weapon numbers count from 1 in Lua.
bool LuaHost::WatchesWeaponTargets(int weaponDefId) const { return impl_->watchAllowTargetDefs.count(weaponDefId) != 0; }

int LuaHost::AllowWeaponTargetCheck(int unitId, int weaponNum, int weaponDefId) {
	Impl& s = *impl_;
	if (!s.ready || s.watchAllowTargetDefs.count(weaponDefId) == 0) return -1;
	if (!s.PushCallin("AllowWeaponTargetCheck")) return -1;
	lua_State* L = s.L;
	if (s.sim->AskLater()) { lua_pop(L, 1); return 0; }
	lua_pushnumber(L, unitId);
	lua_pushnumber(L, weaponNum + 1);
	lua_pushnumber(L, weaponDefId);
	if (!s.Call("AllowWeaponTargetCheck", 3, 1)) return -1;
	// (lua_toint of what came back: a boolean reads as 0)
	const int ret = LuaToInt(L, -1);
	lua_pop(L, 1);
	return ret;
}

// CSyncedLuaHandle::AllowWeaponTarget(attackerID, targetID, attackerWeaponNum,
// attackerWeaponDefID, defPriority) -> allowed, newPriority
bool LuaHost::AllowWeaponTarget(int unitId, int targetId, int weaponNum, int weaponDefId, float* priority) {
	Impl& s = *impl_;
	if (!s.ready || s.watchAllowTargetDefs.count(weaponDefId) == 0) return true;
	if (!s.PushCallin("AllowWeaponTarget")) return true;
	lua_State* L = s.L;
	if (s.sim->AskLater()) { lua_pop(L, 1); return false; }
	lua_pushnumber(L, unitId);
	lua_pushnumber(L, targetId);
	lua_pushnumber(L, weaponNum + 1);
	lua_pushnumber(L, weaponDefId);
	if (priority != nullptr) lua_pushnumber(L, *priority); else lua_pushnil(L);
	if (!s.Call("AllowWeaponTarget", 5, 2)) return true;
	const bool allow = lua_isboolean(L, -2) ? lua_toboolean(L, -2) : true;
	if (priority != nullptr && lua_isnumber(L, -1)) *priority = float(lua_tonumber(L, -1));
	lua_pop(L, 2);
	return allow;
}

// CLuaHandle::StockpileChanged(unitID, unitDefID, teamID, weaponNum, oldCount, newCount)
void LuaHost::StockpileChanged(int unitId, int weaponNum, int oldCount, int newCount) {
	Impl& s = *impl_;
	const Unit* u = s.sim->GetUnit(unitId);
	if (!s.ready || u == nullptr || !s.PushCallin("StockpileChanged")) return;
	lua_pushnumber(s.L, unitId);
	lua_pushnumber(s.L, u->def->id);
	lua_pushnumber(s.L, u->team);
	lua_pushnumber(s.L, weaponNum + 1);
	lua_pushnumber(s.L, oldCount);
	lua_pushnumber(s.L, newCount);
	s.Call("StockpileChanged", 6, 0);
}

// CSyncedLuaHandle::ShieldPreDamaged
bool LuaHost::ShieldPreDamaged(int projectileId, int projectileOwnerId, int shieldWeaponNum, int shieldUnitId, bool bounce, int beamWeaponNum, int beamUnitId,
                               const Vec3& startPos, const Vec3& hitPos) {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("ShieldPreDamaged")) return false;
	lua_State* L = s.L;
	lua_pushnumber(L, projectileId);
	lua_pushnumber(L, projectileOwnerId);
	lua_pushnumber(L, shieldWeaponNum + 1);
	lua_pushnumber(L, shieldUnitId);
	lua_pushboolean(L, bounce);
	if (projectileId >= 0) {
		lua_pushnil(L);
		lua_pushnil(L);
	} else {
		lua_pushnumber(L, beamWeaponNum + 1);
		lua_pushnumber(L, beamUnitId);
	}
	lua_pushnumber(L, startPos.x);
	lua_pushnumber(L, startPos.y);
	lua_pushnumber(L, startPos.z);
	lua_pushnumber(L, hitPos.x);
	lua_pushnumber(L, hitPos.y);
	lua_pushnumber(L, hitPos.z);
	if (!s.Call("ShieldPreDamaged", 13, 1)) return false;
	const bool ret = lua_isboolean(L, -1) ? lua_toboolean(L, -1) : false;
	lua_pop(L, 1);
	return ret;
}

// CSyncedLuaHandle::AllowWeaponInterceptTarget(interceptorUnitID,
// interceptorWeaponNum, interceptorTargetID); watched weapon definitions only
bool LuaHost::AllowWeaponInterceptTarget(int unitId, int weaponNum, int weaponDefId, int projectileId) {
	Impl& s = *impl_;
	if (!s.ready || s.watchAllowTargetDefs.count(weaponDefId) == 0) return true;
	if (!s.PushCallin("AllowWeaponInterceptTarget")) return true;
	lua_pushnumber(s.L, unitId);
	lua_pushnumber(s.L, weaponNum + 1);
	lua_pushnumber(s.L, projectileId);
	if (!s.Call("AllowWeaponInterceptTarget", 3, 1)) return true;
	const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : false;
	lua_pop(s.L, 1);
	return allow;
}

// ---- what a player sends ------------------------------------------------------

void LuaHost::SendLuaRulesMsg(const std::string& msg, int playerId) {
	impl_->luaRulesMsgs.emplace_back(msg, playerId);
}

void LuaHost::PlayerPresence(int playerId, bool away) {
	Impl& s = *impl_;
	if (!s.ready) return;
	// (read raw: no metamethod of BAR's runs, nothing in the state changes)
	lua_pushliteral(s.L, "validationIdle");
	lua_rawget(s.L, LUA_GLOBALSINDEX);
	size_t size = 0;
	const char* token = lua_type(s.L, -1) == LUA_TSTRING ? lua_tolstring(s.L, -1, &size) : nullptr;
	std::string msg = token != nullptr ? std::string(token, size) : std::string();
	lua_pop(s.L, 1);
	if (token == nullptr) return;
	msg += away ? "idleplayers 1" : "idleplayers 0";
	SendLuaRulesMsg(msg, playerId);
}

void LuaHost::SetActingPlayer(int playerId) { impl_->actingPlayer = playerId; }

void LuaHost::Impl::PlayerChanged(int playerId) {
	if (!ready || !PushCallin("PlayerChanged")) return;
	lua_pushnumber(L, playerId);
	Call("PlayerChanged", 1, 0);
}

void LuaHost::PlayerResigned() { PlayerResigned(0); }
void LuaHost::PlayerLeft(int reason) { PlayerLeft(0, reason); }

// CLuaHandle::RecvLuaMsg
void LuaHost::RecvLuaMsg(const std::string& msg, int playerId) {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("RecvLuaMsg")) return;
	lua_pushlstring(s.L, msg.data(), msg.size());
	lua_pushnumber(s.L, playerId);
	if (s.Call("RecvLuaMsg", 2, 1)) lua_pop(s.L, 1);
}

// CSyncedLuaHandle::GotChatMsg
void LuaHost::GotChatMsg(const std::string& msg, int playerId) {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("GotChatMsg")) return;
	lua_pushlstring(s.L, msg.data(), msg.size());
	lua_pushnumber(s.L, playerId);
	if (s.Call("GotChatMsg", 2, 1)) lua_pop(s.L, 1);
}

// NetCommands.cpp, NETMSG_STARTPOS; CTeam::ClampStartPosInStartBox
bool LuaHost::StartPosition(int playerId, int team, int readyState, const Vec3& pos) {
	Impl& s = *impl_;
	if (s.gameStarted || !s.TeamExists(team) || (playerId != 255 && (playerId < 0 || size_t(playerId) >= s.players.size()))) return false;
	if (!(std::fabs(pos.x) < 1e6f) || !(std::fabs(pos.z) < 1e6f)) return false;
	TeamInfo& info = s.Team(team);
	std::array<float, 4> box{0.0f, 0.0f, 1.0f, 1.0f};
	const auto it = s.startBoxes.find(info.allyTeam);
	if (it != s.startBoxes.end()) box = it->second;
	const Map& map = s.sim->GetMap();
	const int x1 = int(box[0] * float(map.mapx) * float(SQUARE_SIZE)), z1 = int(box[1] * float(map.mapy) * float(SQUARE_SIZE));
	const int x2 = int(box[2] * float(map.mapx) * float(SQUARE_SIZE)), z2 = int(box[3] * float(map.mapy) * float(SQUARE_SIZE));
	const Vec3 clamped(float(std::max(x1, std::min(ToInt(pos.x), x2))), pos.y, float(std::max(z1, std::min(ToInt(pos.z), z2))));
	if (s.ready && s.PushCallin("AllowStartPosition")) {
		lua_pushnumber(s.L, playerId);
		lua_pushnumber(s.L, team);
		lua_pushnumber(s.L, readyState);
		for (const Vec3* v : {&clamped, &pos}) {
			lua_pushnumber(s.L, v->x);
			lua_pushnumber(s.L, v->y);
			lua_pushnumber(s.L, v->z);
		}
		if (s.Call("AllowStartPosition", 9, 1)) {
			const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : true;
			lua_pop(s.L, 1);
			if (!allow) return false;
		}
	}
	info.startPos[0] = clamped.x;
	info.startPos[1] = clamped.y;
	info.startPos[2] = clamped.z;
	// TeamBase::HasValidStartPos
	info.hasStartPos = !(clamped.x == 0.0f && clamped.y == 0.0f && clamped.z == 0.0f) && clamped.x >= 0.0f && clamped.z >= 0.0f &&
		clamped.x <= float(map.mapx * SQUARE_SIZE) && clamped.z <= float(map.mapy * SQUARE_SIZE);
	return true;
}

// NetCommands.cpp, TEAMMSG_RESIGN
void LuaHost::PlayerResigned(int playerId) {
	Impl& s = *impl_;
	if (playerId < 0 || size_t(playerId) >= s.players.size() || s.players[size_t(playerId)].spectator) return;
	s.players[size_t(playerId)].spectator = true;
	s.PlayerChanged(playerId);
	// every team the player leads that nobody else plays: the next of its
	// players leads it, and one without any has no leader (one an AI plays
	// keeps its host)
	s.SyncTeams();
	for (auto& kv : s.teams) {
		TeamInfo& info = kv.second;
		if (info.leader != playerId || info.isAI || kv.first == s.gaiaTeam) continue;
		info.leader = -1;
		for (size_t i = 0; i < s.players.size(); ++i) {
			if (!s.players[i].active || s.players[i].spectator || s.players[i].team != kv.first) continue;
			info.leader = int(i);
			break;
		}
	}
}

// NETMSG_AI_CREATED and a final (non-reload) NETMSG_AI_STATE_CHANGED.
void LuaHost::TeamAIChanged(int team, int firstAI, int firstHost, const std::string& name,
                            const std::string& luaAI, int player, bool created) {
	Impl& s = *impl_;
	auto it = s.teams.find(team);
	if (it == s.teams.end()) return;
	TeamInfo& info = it->second;
	info.isAI = firstAI >= 0;
	info.aiId = firstAI;
	info.aiHost = firstHost;
	info.aiName = name;
	info.luaAI = luaAI;
	if (created && info.leader < 0) info.leader = player;
	if (!info.isAI && std::none_of(s.players.begin(), s.players.end(), [team](const Impl::Player& p) {
		return p.active && !p.spectator && p.team == team;
	})) info.leader = -1;
	s.PlayerChanged(player);
}

// NetCommands.cpp, NETMSG_PLAYERLEFT
void LuaHost::PlayerLeft(int playerId, int reason) {
	Impl& s = *impl_;
	if (playerId < 0 || size_t(playerId) >= s.players.size() || !s.players[size_t(playerId)].active) return;
	s.players[size_t(playerId)].active = false;
	if (!s.ready || !s.PushCallin("PlayerRemoved")) return;
	lua_pushnumber(s.L, playerId);
	lua_pushnumber(s.L, reason);
	s.Call("PlayerRemoved", 2, 0);
}

// GameServer.cpp, BindConnection: SendJoinTeam for who is no spectator
// (CTeam::AddPlayer, CPlayer::JoinTeam), then his SendPlayerName
// (NetCommands.cpp, NETMSG_PLAYERNAME: active).
void LuaHost::PlayerReturned(int playerId) {
	Impl& s = *impl_;
	if (playerId < 0 || size_t(playerId) >= s.players.size() || s.players[size_t(playerId)].active) return;
	Impl::Player& p = s.players[size_t(playerId)];
	if (!p.spectator) {
		s.SyncTeams();
		const auto team = s.teams.find(p.team);
		if (team != s.teams.end() && team->second.leader < 0) team->second.leader = playerId;
		s.PlayerChanged(playerId);
	}
	s.players[size_t(playerId)].active = true;
}

// CTeam / NetCommands NETMSG_SHARE: each resource is asked about on its own
SResourcePack LuaHost::ShareResources(int fromTeam, int toTeam, float metal, float energy) {
	Impl& s = *impl_;
	SResourcePack moved;
	const Team* from = s.sim->GetTeam(fromTeam);
	const Team* to = s.sim->GetTeam(toTeam);
	if (from == nullptr || to == nullptr) return moved;
	const auto allowed = [&s, fromTeam, toTeam](const char* type, float amount) {
		if (!s.ready || !s.PushCallin("AllowResourceTransfer")) return true;
		lua_pushnumber(s.L, fromTeam);
		lua_pushnumber(s.L, toTeam);
		lua_pushstring(s.L, type);
		lua_pushnumber(s.L, amount);
		if (!s.Call("AllowResourceTransfer", 4, 1)) return true;
		const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : true;
		lua_pop(s.L, 1);
		return allow;
	};
	// (clamped to what the giver has, as NetCommands does)
	metal = std::min(std::max(0.0f, metal), from->res.metal);
	energy = std::min(std::max(0.0f, energy), from->res.energy);
	if (metal > 0.0f && allowed("m", metal) && s.sim->ShareTeamResource(fromTeam, toTeam, 'm', metal)) {
		moved.metal = metal;
	}
	if (energy > 0.0f && allowed("e", energy) && s.sim->ShareTeamResource(fromTeam, toTeam, 'e', energy)) {
		moved.energy = energy;
	}
	return moved;
}

void LuaHost::SetShareLevel(int team, float metalLevel, float energyLevel) {
	Impl& s = *impl_;
	const auto allowed = [&s, team](const char* type, float level) {
		if (!s.ready || !s.PushCallin("AllowResourceLevel")) return true;
		lua_pushnumber(s.L, team);
		lua_pushstring(s.L, type);
		lua_pushnumber(s.L, level);
		if (!s.Call("AllowResourceLevel", 3, 1)) return true;
		const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : true;
		lua_pop(s.L, 1);
		return allow;
	};
	if (allowed("m", metalLevel)) s.sim->SetTeamShareLevel(team, "m", metalLevel);
	if (allowed("e", energyLevel)) s.sim->SetTeamShareLevel(team, "e", energyLevel);
}

// What the host holds of synced Lua state. The Lua heap itself is not hashed:
// gadget-local tables are reached only through what they do to the Sim, the
// rules params and SendToUnsynced, all of which are.
void LuaHost::HashState(StateSink& sink) const {
	const Impl& s = *impl_;
	sink.Count(s.felledFeatures.size());
	for (const int id : s.felledFeatures) sink.Put(id);
	for (const auto& kv : s.teamUnits) {
		if (kv.second.empty()) continue;
		sink.Put(kv.first);
		sink.Count(kv.second.size());
		for (const int id : kv.second) sink.Put(id);
	}
	sink.Count(0xffffffffu);
	sink.Count(s.startBoxes.size());
	for (const auto& kv : s.startBoxes) {
		sink.Put(kv.first);
		for (const float v : kv.second) sink.Put(FloatBits(v));
	}
	sink.Count(s.featureDirs.size());
	for (const auto& kv : s.featureDirs) {
		sink.Put(kv.first);
		sink.Put(kv.second.front, kv.second.right, kv.second.up);
	}
	const auto str = [&sink](const std::string& v) { sink.Text(v); };
	const auto params = [&](const RulesParams& p) {
		sink.Put(uint32_t(p.size()));
		for (const auto& kv : p) {
			str(kv.first);
			sink.Byte(kv.second.isString);
			if (kv.second.isString) { str(kv.second.string); } else { sink.Put(kv.second.number); }
		}
	};
	params(s.gameRules);
	for (const auto* table : {&s.teamRules, &s.unitRules, &s.featureRules}) {
		// (an object whose params were all removed again counts as one that never had any)
		for (const auto& kv : *table) {
			if (kv.second.empty()) continue;
			sink.Put(kv.first);
			params(kv.second);
		}
		sink.Put(0xffffffffu);
	}
	sink.Count(s.unitExtra.size());
	for (const auto& kv : s.unitExtra) {
		sink.Put(kv.first);
		const uint8_t flags = uint8_t(kv.second.noSelect) | uint8_t(kv.second.neutral << 1);
		sink.Byte(flags);
		sink.Put(uint32_t(kv.second.cmdDescs.size()));
		for (const CmdDesc& d : kv.second.cmdDescs) {
			sink.Put(d.id, d.type);
			const uint8_t f = uint8_t(d.disabled) | uint8_t(d.hidden << 1) | uint8_t(d.queueing << 2);
			sink.Byte(f);
			sink.Count(d.params.size());
			for (const std::string& p : d.params) str(p);
		}
	}
	sink.Put(s.sendToUnsynced, s.sendToUnsyncedDigest);
	// (player 0 in the bits it has always had)
	const auto playerFlags = [](const Impl::Player& p) { return uint8_t((p.spectator != p.startSpectator) << 2) | uint8_t(!p.active << 3); };
	const uint8_t flags = uint8_t(s.gameStarted) | uint8_t(s.gameOver << 1) | (s.players.empty() ? uint8_t(0) : playerFlags(s.players[0]));
	sink.Byte(flags);
	sink.Count(s.players.size());
	for (size_t i = 1; i < s.players.size(); ++i) {
		const uint8_t more = playerFlags(s.players[i]);
		sink.Byte(more);
	}
	// lane L: only once a gadget has set any of it (a match that never does hashes as before)
	if (s.laneL.touched) {
		const Impl::LaneLState& l = s.laneL;
		sink.Put(0x4c414e45u);   // "LANE"
		for (const auto& kv : l.playerRules) {
			if (kv.second.empty()) continue;
			sink.Put(kv.first);
			params(kv.second);
		}
		sink.Put(0xffffffffu);
		sink.Count(l.unitTooltips.size());
		for (const auto& kv : l.unitTooltips) { sink.Put(kv.first); str(kv.second); }
		sink.Byte(uint8_t(l.cheatEnabled) | uint8_t(l.noPause << 1) | uint8_t(l.godMode << 2));
		sink.Count(l.playerReady.size());
		for (const auto& kv : l.playerReady) { sink.Put(kv.first); sink.Byte(kv.second); }
		for (const std::set<int>* ids : {&l.featureAirLos, &l.projectileAirLos, &l.projectileAlwaysVisible}) {
			sink.Count(ids->size());
			for (const int id : *ids) sink.Put(id);
		}
		sink.Count(l.projectileCeg.size());
		for (const auto& kv : l.projectileCeg) sink.Put(kv.first, kv.second);
	}
}

std::vector<ScriptFxEvent> LuaHost::TakeScriptFxEvents() {
	std::vector<ScriptFxEvent> out;
	out.swap(impl_->scriptFxEvents);
	return out;
}

std::vector<EffectEvent> LuaHost::TakeEffectEvents() {
	std::vector<EffectEvent> out;
	out.swap(impl_->effectEvents);
	return out;
}

size_t LuaHost::HeapBytes() const {
	return (impl_->L == nullptr) ? 0 : size_t(lua_gc(impl_->L, LUA_GCCOUNT, 0)) * 1024 + size_t(lua_gc(impl_->L, LUA_GCCOUNTB, 0));
}

void LuaHost::CollectGarbage() {
	if (impl_->L != nullptr) lua_gc(impl_->L, LUA_GCCOLLECT, 0);
}

bool LuaHost::RunString(const std::string& code, std::string& result) {
	Impl& s = *impl_;
	if (s.L == nullptr) { result = "no state"; return false; }
	lua_State* L = s.L;
	const int top = lua_gettop(L);
	bool ok = luaL_loadbuffer(L, code.c_str(), code.size(), "=RunString") == 0;
	if (ok) {
		const BudgetScope budgetScope(s, L, "RunString");
		ok = lua_pcall(L, 0, LUA_MULTRET, 0) == 0;
	}
	if (!ok) {
		result = lua_tostring(L, -1) != nullptr ? lua_tostring(L, -1) : "error";
		lua_settop(L, top);
		return false;
	}
	result.clear();
	lua_getglobal(L, "tostring");
	const int tostr = lua_gettop(L);
	for (int i = top + 1; i < tostr; i++) {
		lua_pushvalue(L, tostr);
		lua_pushvalue(L, i);
		lua_call(L, 1, 1);
		if (i > top + 1) result += "\t";
		size_t len = 0;
		const char* str = lua_tolstring(L, -1, &len);
		if (str != nullptr) result.append(str, len);
		lua_pop(L, 1);
	}
	lua_settop(L, top);
	return true;
}

std::vector<ApiGap> LuaHost::ApiGaps() const {
	std::vector<ApiGap> out;
	for (const auto& kv : impl_->gaps) {
		ApiGap gap;
		gap.name = kv.first;
		gap.stubbed = kv.second.stubbed;
		gap.calls = kv.second.calls;
		gap.callers = kv.second.callers;
		out.push_back(std::move(gap));
	}
	std::stable_sort(out.begin(), out.end(), [](const ApiGap& a, const ApiGap& b) { return a.calls > b.calls; });
	return out;
}

std::string LuaHost::ApiGapReport() const {
	std::ostringstream out;
	out << "# Spring API calls from BAR's Lua that the native host does not implement (missing)\n"
	       "# or answers with a neutral value (stubbed). calls, kind, name; callers indented.\n";
	for (const ApiGap& gap : ApiGaps()) {
		out << gap.calls << "\t" << (gap.stubbed ? "stubbed" : "missing") << "\t" << gap.name << "\n";
		std::vector<std::pair<uint64_t, std::string>> callers;
		for (const auto& c : gap.callers) callers.emplace_back(c.second, c.first);
		std::sort(callers.begin(), callers.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
		for (const auto& c : callers) out << "\t" << c.first << "\t" << c.second << "\n";
	}
	return out.str();
}

const std::vector<std::string>& LuaHost::Errors() const { return impl_->errors; }
const std::map<std::string, uint64_t>& LuaHost::CallinCounts() const {
	impl_->callinCounts.clear();
	for (const auto& t : impl_->callinTally) impl_->callinCounts[(t.unsynced ? "unsynced " : "") + std::string(t.name)] += t.count;
	return impl_->callinCounts;
}
uint64_t LuaHost::SendToUnsyncedCount() const { return impl_->sendToUnsynced; }

std::vector<GadgetStatus> LuaHost::Gadgets() {
	std::vector<GadgetStatus> out;
	Impl& s = *impl_;
	if (s.L == nullptr) return out;
	lua_State* L = s.L;
	const int top = lua_gettop(L);
	lua_getglobal(L, "gadgetHandler");
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "gadgets");
		if (lua_istable(L, -1)) {
			for (int i = 1;; i++) {
				lua_rawgeti(L, -1, i);
				if (!lua_istable(L, -1)) { lua_pop(L, 1); break; }
				lua_getfield(L, -1, "ghInfo");
				if (lua_istable(L, -1)) {
					GadgetStatus g;
					lua_getfield(L, -1, "name"); if (lua_isstring(L, -1)) g.name = lua_tostring(L, -1); lua_pop(L, 1);
					lua_getfield(L, -1, "basename"); if (lua_isstring(L, -1)) g.file = lua_tostring(L, -1); lua_pop(L, 1);
					lua_getfield(L, -1, "layer"); g.layer = int(lua_tonumber(L, -1)); lua_pop(L, 1);
					g.loaded = true;
					out.push_back(std::move(g));
				}
				lua_pop(L, 2);
			}
		}
	}
	lua_settop(L, top);
	return out;
}

}  // namespace barsim::lua
