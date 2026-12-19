// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
//
// Lua unit scripts: Recoil's CLuaUnitScript (Sim/Units/Scripts/
// LuaUnitScript.cpp, LuaScriptNames.cpp) on the core's CUnitScript. A unit
// gets one when BAR's unit_script gadget calls Spring.UnitScript.CreateScript
// with its table of call-ins; from then on the Sim's script call-ins (the same
// virtuals a COB script answers) run those Lua functions, and the functions
// animate the unit's pieces through the same CUnitScript animation code COB
// uses. Threads, Sleep, signals and the wait-for functions are BAR's own Lua
// (luarules/gadgets/unit_script.lua); only what Recoil has in C++ is here.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

#include "barsim/cob.h"
#include "host_impl.h"

namespace barsim::lua {

namespace {

// a piece number of Lua's (from 1) as the script's (from 0)
int ScriptIndex(float n) { return int32_t(uint32_t(ToInt(n)) - 1u); }

using Impl = LuaHost::Impl;

// LuaScriptNames.h: indices into each script's array of registry references
enum {
	LUAFN_Destroy,
	LUAFN_StartMoving,
	LUAFN_StopMoving,
	LUAFN_StartSkidding,
	LUAFN_StopSkidding,
	LUAFN_ChangeHeading,
	LUAFN_Activate,
	LUAFN_Killed,
	LUAFN_Deactivate,
	LUAFN_WindChanged,
	LUAFN_ExtractionRateChanged,
	LUAFN_RockUnit,
	LUAFN_MoveRate,
	LUAFN_SetSFXOccupy,
	LUAFN_HitByWeapon,
	LUAFN_QueryLandingPads,
	LUAFN_Falling,
	LUAFN_Landed,
	LUAFN_BeginTransport,
	LUAFN_QueryTransport,
	LUAFN_TransportPickup,
	LUAFN_StartUnload,
	LUAFN_EndTransport,
	LUAFN_TransportDrop,
	LUAFN_StartBuilding,
	LUAFN_StopBuilding,
	LUAFN_QueryNanoPiece,
	LUAFN_QueryBuildInfo,
	LUAFN_MoveFinished,
	LUAFN_TurnFinished,
	LUAFN_ScaleFinished,
	LUAFN_QueryWeapon,
	LUAFN_AimWeapon,
	LUAFN_AimShield,
	LUAFN_AimFromWeapon,
	LUAFN_FireWeapon,
	LUAFN_EndBurst,
	LUAFN_Shot,
	LUAFN_BlockShot,
	LUAFN_TargetWeight,
	LUAFN_Last,
};

const char* const kScriptNames[LUAFN_Last] = {
	"Destroy", "StartMoving", "StopMoving", "StartSkidding", "StopSkidding", "ChangeHeading", "Activate", "Killed",
	"Deactivate", "WindChanged", "ExtractionRateChanged", "RockUnit", "MoveRate", "setSFXoccupy", "HitByWeapon",
	"QueryLandingPads", "Falling", "Landed", "BeginTransport", "QueryTransport", "TransportPickup", "StartUnload",
	"EndTransport", "TransportDrop", "StartBuilding", "StopBuilding", "QueryNanoPiece", "QueryBuildInfo",
	"MoveFinished", "TurnFinished", "ScaleFinished",
	"QueryWeapon", "AimWeapon", "AimShield", "AimFromWeapon", "FireWeapon", "EndBurst", "Shot", "BlockShot", "TargetWeight",
};

int GetScriptNumber(const std::string& fname) {
	for (int i = 0; i < LUAFN_Last; i++) {
		if (fname == kScriptNames[i]) return i;
	}
	return -1;
}

constexpr int LUA_WEAPON_BASE_INDEX = 1;
constexpr int SFX_GLOBAL = 16384;

inline bool IsRawNumber(lua_State* L, int index) { return lua_type(L, index) == LUA_TNUMBER; }
inline bool IsRawString(lua_State* L, int index) { return lua_type(L, index) == LUA_TSTRING; }

}  // namespace

// CLuaUnitScript
class LuaUnitScript final : public CUnitScript {
public:
	// (the table of call-ins is at stack index 2, as in CreateScript)
	LuaUnitScript(Impl* host, lua_State* state, UnitScriptEngine* engine, int unitId)
		: CUnitScript(engine, unitId), host_(host), L(state) {
		scriptIndex.fill(LUA_NOREF);
		for (lua_pushnil(L); lua_next(L, 2) != 0; /*lua_pop(L, 1)*/) {
			const std::string fname = lua_tostring(L, -2);
			const int r = luaL_ref(L, LUA_REGISTRYINDEX);
			scriptNames.emplace(fname, r);
			UpdateCallIn(fname, r);
		}
		host_->luaUnitScripts.insert(this);
	}

	~LuaUnitScript() override {
		// if L is null the lua_State is closed or closing (HandleFreed)
		if (L == nullptr) return;
		// notify Lua the script is going down
		Destroy();
		for (const auto& kv : scriptNames) luaL_unref(L, LUA_REGISTRYINDEX, kv.second);
		host_->luaUnitScripts.erase(this);
	}

	bool IsLua() const override { return true; }
	// CLuaUnitScript::HandleFreed: the state is going away
	void HandleFreed() { L = nullptr; }
	lua_State* State() const { return L; }
	bool InKilled() const { return inKilled; }
	void KilledScriptFinished(int wreckLevel) { Emit(ScriptEvent::KilledFinished, wreckLevel); }

	// Spring.UnitScript.UpdateCallIn(unitID, fname[, callIn]); arguments on the stack
	int UpdateCallIn() {
		const std::string fname = lua_tostring(L, 2);
		const bool remove = lua_isnoneornil(L, 3);

		auto it = scriptNames.find(fname);
		int r = LUA_NOREF;

		if (it != scriptNames.end()) {
			luaL_unref(L, LUA_REGISTRYINDEX, it->second);
			if (remove) {
				// removing existing callIn
				scriptNames.erase(it);
				lua_pushboolean(L, 1);
			} else {
				// replacing existing callIn
				r = luaL_ref(L, LUA_REGISTRYINDEX);
				it->second = r;
			}
		} else if (remove) {
			// removing nonexisting callIn (== no-op)
			lua_pushboolean(L, 0);
		} else {
			// adding new callIn
			r = luaL_ref(L, LUA_REGISTRYINDEX);
			scriptNames.emplace(fname, r);
		}

		UpdateCallIn(fname, r);

		if (!remove) {
			// the reference doubles as the functionId, as expected by RawCall
			lua_pushnumber(L, r);
		}
		return 1;
	}

	bool HasBlockShot(int) const override { return HasFunction(LUAFN_BlockShot); }
	bool HasTargetWeight(int) const override { return HasFunction(LUAFN_TargetWeight); }

	// ---- callins ------------------------------------------------------------
	void RawCall(int functionId) override {
		if (functionId < 0 || L == nullptr) return;
		lua_checkstack(L, 1);
		RawPushFunction(functionId);
		RawRunCallIn(functionId, 0, 0);
	}

	// There is no use for Create (Lua code can just call it after
	// Spring.UnitScript.CreateScript(...))
	void Create() override {}

	void Killed(float recentDamage, float maxHealth) override {
		const int fn = LUAFN_Killed;
		if (!HasFunction(fn) || L == nullptr) {
			KilledScriptFinished(DelayedWreckLevel());
			return;
		}
		lua_checkstack(L, 3);
		PushFunction(fn);
		lua_pushnumber(L, recentDamage);
		lua_pushnumber(L, maxHealth);

		inKilled = true;

		if (!RunCallIn(fn, 2, 1)) return;

		// If Killed returns an integer, it signals it hasn't started a thread.
		// In this case the return value is the delayedWreckLevel.
		if (IsRawNumber(L, -1)) {
			inKilled = false;
			KilledScriptFinished(LuaToInt(L, -1));
		} else if (!lua_isnoneornil(L, -1)) {
			host_->NoteError("LuaUnitScript", "Killed: bad return value, expected number or nil");
			RemoveCallIn(kScriptNames[fn]);
			// without this we would end up with zombie units
			KilledScriptFinished(DelayedWreckLevel());
		}
		lua_pop(L, 1);
	}

	void WindChanged(float heading, float speed) override { Call(LUAFN_WindChanged, heading, speed); }
	void ExtractionRateChanged(float speed) override { Call(LUAFN_ExtractionRateChanged, speed); }
	void RockUnit(const Vec3& rockDir) override { Call(LUAFN_RockUnit, rockDir.x, rockDir.z); }

	void HitByWeapon(const Vec3& hitDir, int weaponDefId, float& inoutDamage) override {
		const int fn = LUAFN_HitByWeapon;
		if (!HasFunction(fn) || L == nullptr) return;
		lua_checkstack(L, 5);
		PushFunction(fn);
		lua_pushnumber(L, hitDir.x);
		lua_pushnumber(L, hitDir.z);
		lua_pushnumber(L, weaponDefId);
		lua_pushnumber(L, inoutDamage);

		if (!RunCallIn(fn, 4, 1)) return;

		if (IsRawNumber(L, -1)) {
			inoutDamage = lua_tonumber(L, -1);
		} else if (!lua_isnoneornil(L, -1)) {
			host_->NoteError("LuaUnitScript", "HitByWeapon: bad return value, expected number or nil");
			RemoveCallIn(kScriptNames[fn]);
		}
		lua_pop(L, 1);
	}

	void SetSFXOccupy(int curTerrainType) override { Call(LUAFN_SetSFXOccupy, float(curTerrainType)); }

	void QueryLandingPads(std::vector<int>& outPieces) override {
		const int fn = LUAFN_QueryLandingPads;
		if (!HasFunction(fn) || L == nullptr) return;
		lua_checkstack(L, 2);
		PushFunction(fn);
		if (!RunCallIn(fn, 0, 1)) return;

		if (lua_istable(L, -1)) {
			int n = 1;
			// t = {[1] = piece_number_1, [2] = piece_number_2, ...}
			lua_rawgeti(L, -1, n);
			while (IsRawNumber(L, -1)) {
				outPieces.push_back(LuaMinusOne(LuaToInt(L, -1)));
				lua_pop(L, 1);
				lua_rawgeti(L, -1, ++n);
			}
			lua_pop(L, 1);
		} else {
			host_->NoteError("LuaUnitScript", "QueryLandingPads: bad return value, expected table");
			RemoveCallIn(kScriptNames[fn]);
		}
		lua_pop(L, 1);
	}

	// (Recoil hands the Lua transport call-ins the passenger's id. The core's
	// interface carries COB's argument, the passenger's model height, for the
	// first two; the Sim has no transports yet, so nothing calls them.)
	void BeginTransport(float transportee) override { Call(LUAFN_BeginTransport, transportee); }
	int QueryTransport(float transportee) override { return RunQueryCallIn(LUAFN_QueryTransport, transportee); }
	void TransportPickup(int transporteeId) override { Call(LUAFN_TransportPickup, float(transporteeId)); }
	void TransportDrop(int transporteeId, const Vec3& pos) override {
		const int fn = LUAFN_TransportDrop;
		if (!HasFunction(fn) || L == nullptr) return;
		lua_checkstack(L, 5);
		PushFunction(fn);
		lua_pushnumber(L, transporteeId);
		lua_pushnumber(L, pos.x);
		lua_pushnumber(L, pos.y);
		lua_pushnumber(L, pos.z);
		RunCallIn(fn, 4, 0);
	}

	void StartBuilding(float heading, float pitch) override { Call(LUAFN_StartBuilding, heading, pitch); }
	int QueryNanoPiece() override { return RunQueryCallIn(LUAFN_QueryNanoPiece); }
	int QueryBuildInfo() override { return RunQueryCallIn(LUAFN_QueryBuildInfo); }

	int QueryWeapon(int weaponNum) override { return RunQueryCallIn(LUAFN_QueryWeapon, float(weaponNum + LUA_WEAPON_BASE_INDEX)); }
	void AimWeapon(int weaponNum, float heading, float pitch) override { Call(LUAFN_AimWeapon, float(weaponNum + LUA_WEAPON_BASE_INDEX), heading, pitch); }
	void AimShieldWeapon(int weaponNum) override { Call(LUAFN_AimShield, float(weaponNum + LUA_WEAPON_BASE_INDEX)); }
	int AimFromWeapon(int weaponNum) override { return RunQueryCallIn(LUAFN_AimFromWeapon, float(weaponNum + LUA_WEAPON_BASE_INDEX)); }
	void Shot(int weaponNum) override { Call(LUAFN_Shot, float(weaponNum + LUA_WEAPON_BASE_INDEX)); }

	bool BlockShot(int weaponNum, int targetUnitId, bool userTarget) override {
		const int fn = LUAFN_BlockShot;
		if (!HasFunction(fn) || L == nullptr) return false;
		lua_checkstack(L, 4);
		PushFunction(fn);
		lua_pushnumber(L, weaponNum + LUA_WEAPON_BASE_INDEX);
		PushUnit(targetUnitId);
		lua_pushboolean(L, userTarget);
		if (!RunCallIn(fn, 3, 1)) return false;
		return PopBoolean(fn, false);
	}

	float TargetWeight(int weaponNum, int targetUnitId) override {
		const int fn = LUAFN_TargetWeight;
		if (!HasFunction(fn) || L == nullptr) return 1.0f;
		lua_checkstack(L, 3);
		PushFunction(fn);
		lua_pushnumber(L, weaponNum + LUA_WEAPON_BASE_INDEX);
		PushUnit(targetUnitId);
		if (!RunCallIn(fn, 2, 1)) return 1.0f;
		return PopNumber(fn, 1.0f);
	}

	void AnimFinished(AnimType type, int piece, int axis) override {
		switch (type) {
			case ATurn: Call(LUAFN_TurnFinished, float(piece + 1), float(axis + 1)); break;
			case AMove: Call(LUAFN_MoveFinished, float(piece + 1), float(axis + 1)); break;
			case AScale: Call(LUAFN_ScaleFinished, float(piece + 1)); break;
			default: break;
		}
	}

	void Destroy() override { Call(LUAFN_Destroy); }
	void StartMoving(bool reversing) override { Call(LUAFN_StartMoving, reversing * 1.0f); }
	void StopMoving() override { Call(LUAFN_StopMoving); }
	void StartUnload() override { Call(LUAFN_StartUnload); }
	void EndTransport() override { Call(LUAFN_EndTransport); }
	void StartBuilding() override { Call(LUAFN_StartBuilding); }
	void StopBuilding() override { Call(LUAFN_StopBuilding); }
	void Falling() override { Call(LUAFN_Falling); }
	void Landed() override { Call(LUAFN_Landed); }
	void Activate() override { Call(LUAFN_Activate); }
	void Deactivate() override { Call(LUAFN_Deactivate); }
	void MoveRate(int curRate) override { Call(LUAFN_MoveRate, float(curRate)); }
	void FireWeapon(int weaponNum) override { Call(LUAFN_FireWeapon, float(weaponNum + LUA_WEAPON_BASE_INDEX)); }
	void EndBurst(int weaponNum) override { Call(LUAFN_EndBurst, float(weaponNum + LUA_WEAPON_BASE_INDEX)); }

protected:
	void ShowScriptError(const std::string& msg) override {
		// if we are in the same handle, we can truly raise an error
		if (L != nullptr && (host_->callDepth > 0 || host_->activeScript != nullptr)) {
			luaL_error(L, "Lua UnitScript error: %s", msg.c_str());
		} else {
			host_->NoteError("LuaUnitScript", msg.c_str());
		}
	}

private:
	bool HasFunction(int id) const { return scriptIndex[size_t(id)] >= 0; }

	void UpdateCallIn(const std::string& fname, int ref) {
		// Map common function names to indices
		const int num = GetScriptNumber(fname);
		if (num >= 0 && num < int(scriptIndex.size())) scriptIndex[size_t(num)] = ref;

		switch (num) {
			case LUAFN_SetSFXOccupy:  hasSetSFXOccupy_  = (ref != LUA_NOREF); break;
			case LUAFN_RockUnit:      hasRockUnit_      = (ref != LUA_NOREF); break;
			case LUAFN_StartBuilding: hasStartBuilding_ = (ref != LUA_NOREF); break;
			default: break;
		}
	}

	void RemoveCallIn(const std::string& fname) {
		const auto it = scriptNames.find(fname);
		if (it != scriptNames.end()) {
			luaL_unref(L, LUA_REGISTRYINDEX, it->second);
			scriptNames.erase(it);
			UpdateCallIn(fname, LUA_NOREF);
		}
	}

	int DelayedWreckLevel() const {
		const Unit* u = host_->sim->GetUnit(unitId_);
		return (u != nullptr) ? u->cs.delayedWreckLevel : -1;
	}

	float PopNumber(int fn, float def) {
		if (!IsRawNumber(L, -1)) {
			host_->NoteError("LuaUnitScript", (std::string(kScriptNames[fn]) + ": bad return value, expected number").c_str());
			RemoveCallIn(kScriptNames[fn]);
			lua_pop(L, 1);
			return def;
		}
		const float ret = lua_tonumber(L, -1);
		lua_pop(L, 1);
		return ret;
	}

	bool PopBoolean(int fn, bool def) {
		if (!lua_isboolean(L, -1)) {
			host_->NoteError("LuaUnitScript", (std::string(kScriptNames[fn]) + ": bad return value, expected boolean").c_str());
			RemoveCallIn(kScriptNames[fn]);
			lua_pop(L, 1);
			return def;
		}
		const bool ret = lua_toboolean(L, -1);
		lua_pop(L, 1);
		return ret;
	}

	void RawPushFunction(int functionId) { lua_rawgeti(L, LUA_REGISTRYINDEX, functionId); }
	void PushFunction(int id) { RawPushFunction(scriptIndex[size_t(id)]); }
	void PushUnit(int targetUnitId) {
		if (targetUnitId >= 0 && host_->sim->GetUnit(targetUnitId) != nullptr) lua_pushnumber(L, targetUnitId); else lua_pushnil(L);
	}

	bool RunCallIn(int id, int inArgs, int outArgs) { return RawRunCallIn(scriptIndex[size_t(id)], inArgs, outArgs); }

	int RunQueryCallIn(int fn) {
		if (!HasFunction(fn) || L == nullptr) return -1;
		lua_checkstack(L, 1);
		PushFunction(fn);
		if (!RunCallIn(fn, 0, 1)) return -1;
		return ScriptIndex(PopNumber(fn, 0));
	}

	int RunQueryCallIn(int fn, float arg1) {
		if (!HasFunction(fn) || L == nullptr) return -1;
		lua_checkstack(L, 2);
		PushFunction(fn);
		lua_pushnumber(L, arg1);
		if (!RunCallIn(fn, 1, 1)) return -1;
		return ScriptIndex(PopNumber(fn, 0));
	}

	void Call(int fn) { RawCall(scriptIndex[size_t(fn)]); }

	void Call(int fn, float arg1) {
		if (!HasFunction(fn) || L == nullptr) return;
		lua_checkstack(L, 2);
		PushFunction(fn);
		lua_pushnumber(L, arg1);
		RunCallIn(fn, 1, 0);
	}

	void Call(int fn, float arg1, float arg2) {
		if (!HasFunction(fn) || L == nullptr) return;
		lua_checkstack(L, 3);
		PushFunction(fn);
		lua_pushnumber(L, arg1);
		lua_pushnumber(L, arg2);
		RunCallIn(fn, 2, 0);
	}

	void Call(int fn, float arg1, float arg2, float arg3) {
		if (!HasFunction(fn) || L == nullptr) return;
		lua_checkstack(L, 4);
		PushFunction(fn);
		lua_pushnumber(L, arg1);
		lua_pushnumber(L, arg2);
		lua_pushnumber(L, arg3);
		RunCallIn(fn, 3, 0);
	}

	std::string GetScriptName(int functionId) const {
		for (const auto& kv : scriptNames) {
			if (kv.second == functionId) return kv.first;
		}
		return "<unnamed: " + std::to_string(functionId) + ">";
	}

	// CLuaUnitScript::RawRunCallIn / CLuaHandle::RunCallInLUS: the function
	// and its arguments are on the stack
	bool RawRunCallIn(int functionId, int inArgs, int outArgs) {
		CUnitScript* oldActiveScript = host_->activeScript;
		const int oldActiveUnit = host_->activeUnit;

		host_->activeUnit = unitId_;
		host_->activeScript = this;

		int error = 0;
		{
			const BudgetScope budgetScope(*host_, L, "LuaUnitScript");
			if (host_->sim != nullptr) host_->sim->SettleTargeting(false);
			host_->callDepth++;
			error = lua_pcall(L, inArgs, outArgs, 0);
			host_->callDepth--;
		}

		host_->activeUnit = oldActiveUnit;
		host_->activeScript = oldActiveScript;

		if (error == 0) return true;

		const std::string fname = GetScriptName(functionId);
		host_->NoteError("LuaUnitScript::" + fname, lua_tostring(L, -1));
		lua_pop(L, 1);
		RemoveCallIn(fname);
		return false;
	}

	Impl* host_;
	lua_State* L;
	std::array<int, LUAFN_Last> scriptIndex;
	std::map<std::string, int> scriptNames;
	bool inKilled = false;
};

void DetachLuaUnitScripts(Impl& impl) {
	for (void* p : impl.luaUnitScripts) static_cast<LuaUnitScript*>(p)->HandleFreed();
	impl.luaUnitScripts.clear();
}

namespace {

inline Impl* I(lua_State* L) { return Impl::Get(L); }

inline float CheckFloat(lua_State* L, int index) { return float(luaL_checknumber(L, index)); }
inline float OptFloat(lua_State* L, int index, float def) { return float(luaL_optnumber(L, index, def)); }

// ParseRawUnit / ParseUnit (LuaUnitScript.cpp; a synced state has full control)
const Unit* ParseUnit(lua_State* L, const char* caller, int index) {
	if (!IsRawNumber(L, index)) luaL_error(L, "%s(): Bad unitID", caller);
	const Unit* u = I(L)->sim->GetUnit(LuaToInt(L, index));
	if (u == nullptr) luaL_error(L, "%s(): Bad unitID: %d", caller, LuaToInt(L, index));
	return u;
}

int ParseAxis(lua_State* L, const char* caller, int index) {
	if (!IsRawNumber(L, index)) luaL_error(L, "%s(): Bad axis", caller);
	const int axis = LuaMinusOne(LuaToInt(L, index));
	if ((axis < 0) || (axis > 2)) luaL_error(L, "%s(): Bad axis", caller);
	return axis;
}

LuaUnitScript* AsLua(CUnitScript* script) {
	return (script != nullptr && script->IsLua()) ? static_cast<LuaUnitScript*>(script) : nullptr;
}

// ParseLocalModelPiece (LuaUtils.cpp): the model piece of script piece arg 1
int ParseLocalModelPiece(lua_State* L, CUnitScript* script, const char* caller) {
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	if (!script->PieceExists(piece)) luaL_error(L, "%s(): Invalid piecenumber", caller);
	return script->ScriptToModel(piece);
}

int PushVec3(lua_State* L, const Vec3& v) {
	lua_pushnumber(L, v.x);
	lua_pushnumber(L, v.y);
	lua_pushnumber(L, v.z);
	return 3;
}

int CreateScript(lua_State* L) {
	Impl* impl = I(L);
	const Unit* unit = ParseUnit(L, "CreateScript", 1);
	if (unit == nullptr) return 0;

	// check table of callIns
	// (we might not get a chance to clean up later on, if something is wrong)
	if (!lua_istable(L, 2)) luaL_error(L, "%s(): error parsing callIn table", "CreateScript");

	for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
		if (!IsRawString(L, -2) || !lua_isfunction(L, -1)) luaL_error(L, "%s(): error parsing callIn table", "CreateScript");
	}

	if (impl->sim->UnitScript(unit->id) == nullptr) {
		// (a Sim without a script library has no scripts and no models)
		impl->NoteGap("Spring.UnitScript.CreateScript(no script library)", true);
		return 0;
	}
	// replace the unit's script (ctor parses callIn table)
	auto script = std::make_unique<LuaUnitScript>(impl, L, &impl->sim->Scripts(), unit->id);
	impl->sim->ReplaceUnitScript(unit->id, std::move(script));
	return 0;
}

int UpdateCallIn(lua_State* L) {
	const Unit* unit = ParseUnit(L, "UpdateCallIn", 1);
	if (unit == nullptr) return 0;
	LuaUnitScript* script = AsLua(I(L)->sim->UnitScript(unit->id));
	if (script == nullptr) luaL_error(L, "%s(): not a Lua unit script", "UpdateCallIn");
	// we would get confused if our refs aren't together in a single state
	if (L != script->State()) luaL_error(L, "%s(): incorrect lua_State", "UpdateCallIn");
	if (!IsRawString(L, 2) || (!lua_isfunction(L, 3) && !lua_isnoneornil(L, 3))) luaL_error(L, "Incorrect arguments to %s()", "UpdateCallIn");
	return script->UpdateCallIn();
}

int CallAsUnit(lua_State* L) {
	Impl* impl = I(L);
	const Unit* unit = ParseUnit(L, "CallAsUnit", 1);
	if (unit == nullptr) return 0;

	const int funcIndex = 2;
	if (!lua_isfunction(L, funcIndex)) luaL_error(L, "Incorrect arguments to %s()", "CallAsUnit");

	CUnitScript* oldActiveScript = impl->activeScript;
	const int oldActiveUnit = impl->activeUnit;

	impl->activeUnit = unit->id;
	impl->activeScript = impl->sim->UnitScript(unit->id);

	const int error = lua_pcall(L, lua_gettop(L) - funcIndex, LUA_MULTRET, 0);

	impl->activeUnit = oldActiveUnit;
	impl->activeScript = oldActiveScript;

	if (error != 0) lua_error(L);

	return (lua_gettop(L) - funcIndex + 1);
}

int GetUnitValueOf(lua_State* L, CUnitScript* script, int arg) {
	bool splitData = false;
	if (lua_isboolean(L, arg)) {
		splitData = lua_toboolean(L, arg);
		arg++;
	}

	const int val = luaL_checkint(L, arg); arg++;

	int p[4];
	for (int a = 0; a < 4; a++, arg++) {
		if (lua_istable(L, arg)) {
			int x, z;
			lua_rawgeti(L, arg, 1); x = luaL_checkint(L, -1); lua_pop(L, 1);
			lua_rawgeti(L, arg, 2); z = luaL_checkint(L, -1); lua_pop(L, 1);
			p[a] = PackXZ(float(x), float(z));
		} else {
			p[a] = ToInt(luaL_optnumber(L, arg, 0));
		}
	}

	const int result = script->GetUnitVal(val, p[0], p[1], p[2], p[3]);
	if (!splitData) {
		lua_pushnumber(L, result);
		return 1;
	}
	lua_pushnumber(L, UnpackX(result));
	lua_pushnumber(L, UnpackZ(result));
	return 2;
}

int GetUnitValue(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	return GetUnitValueOf(L, script, 1);
}

int SetUnitValueOf(lua_State* L, CUnitScript* script, int arg) {
	const int args = lua_gettop(L) - arg; // number of arguments
	const int val = luaL_checkint(L, arg++);
	int param;
	if (args == 1) {
		param = lua_isboolean(L, arg) ? int(lua_toboolean(L, arg)) : luaL_checkint(L, arg);
	} else {
		const int x = luaL_checkint(L, arg++);
		const int z = luaL_checkint(L, arg++);
		param = PackXZ(float(x), float(z));
	}
	script->SetUnitVal(val, param);
	return 0;
}

int SetUnitValue(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	return SetUnitValueOf(L, script, 1);
}

int SetPieceVisibility(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	const bool visible = lua_toboolean(L, 2);
	script->SetVisibility(piece, visible);
	return 0;
}

int EmitSfx(lua_State* L) {
	Impl* impl = I(L);
	CUnitScript* script = impl->activeScript;
	if (script == nullptr) return 0;
	// note: the arguments are reversed compared to the C++ (and COB?) function
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	int type = 0;
	if (lua_isnumber(L, 2)) {
		type = luaL_checkint(L, 2);
	} else {
		// explGenHandler.LoadCustomGeneratorID(name) | SFX_GLOBAL: the Sim has
		// no explosion generators; the host numbers the names it meets
		const char* name = lua_tostring(L, 2);
		const std::string key = (name != nullptr) ? name : "";
		auto it = impl->cegIds.find(key);
		if (it == impl->cegIds.end()) it = impl->cegIds.emplace(key, int(impl->cegIds.size())).first;
		type = it->second | SFX_GLOBAL;
	}
	script->EmitSfx(type, piece);
	return 0;
}

int AttachUnit(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const Unit* transportee = ParseUnit(L, "AttachUnit", 2);
	if (transportee == nullptr) return 0;
	script->AttachUnit(LuaMinusOne(luaL_checkint(L, 1)), transportee->id);
	return 0;
}

int DropUnit(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const Unit* transportee = ParseUnit(L, "DropUnit", 1);
	if (transportee == nullptr) return 0;
	script->DropUnit(transportee->id);
	return 0;
}

int Explode(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	const int flags = luaL_checkint(L, 2);
	script->Explode(piece, flags);
	return 0;
}

int ShowFlare(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	script->ShowFlare(LuaMinusOne(luaL_checkint(L, 1)));
	return 0;
}

int Spin(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	const int axis = ParseAxis(L, "Spin", 2);
	const float speed = CheckFloat(L, 3);
	const float accel = OptFloat(L, 4, 0.0f); // accel == 0 -> start at desired speed immediately
	script->Spin(piece, axis, speed, accel);
	return 0;
}

int StopSpin(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	const int axis = ParseAxis(L, "StopSpin", 2);
	const float decel = OptFloat(L, 3, 0.0f); // decel == 0 -> stop immediately
	script->StopSpin(piece, axis, decel);
	return 0;
}

int Turn(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	const int axis = ParseAxis(L, "Turn", 2);
	const float dest = CheckFloat(L, 3);
	const float speed = OptFloat(L, 4, 0.0f); // speed == 0 -> TurnNow
	if (speed == 0.0f) {
		script->TurnNow(piece, axis, dest);
	} else {
		script->Turn(piece, axis, speed, dest);
	}
	return 0;
}

int Move(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	const int axis = ParseAxis(L, "Move", 2);
	const float dest = CheckFloat(L, 3);
	const float speed = OptFloat(L, 4, 0.0f); // speed == 0 -> MoveNow
	if (speed == 0.0f) {
		script->MoveNow(piece, axis, dest);
	} else {
		script->Move(piece, axis, speed, dest);
	}
	return 0;
}

int Scale(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	const float dest = CheckFloat(L, 2);
	const float speed = OptFloat(L, 3, 0.0f); // speed == 0 -> ScaleNow
	if (speed == 0.0f) {
		script->ScaleNow(piece, dest);
	} else {
		script->Scale(piece, speed, dest);
	}
	return 0;
}

// Do not call with a function that returns values to lua
int MultiExec(lua_State* L, int (*const func)(lua_State*), const int expectedArgs) {
	int numArgs = lua_gettop(L);
	if (numArgs % expectedArgs != 0 && numArgs > 0) {
		luaL_error(L, "%s(): requires a multiple of %d arguments", "MultiExec", expectedArgs);
		return 0;
	}
	while (numArgs > 0) {
		func(L);
		for (int x = expectedArgs; x > 0; x--) lua_replace(L, x);
		numArgs -= expectedArgs;
	}
	return 0;
}

int MultiSetPieceVisibility(lua_State* L) { return MultiExec(L, &SetPieceVisibility, 2); }
int MultiSpin(lua_State* L) { return MultiExec(L, &Spin, 4); }
int MultiStopSpin(lua_State* L) { return MultiExec(L, &StopSpin, 3); }
int MultiTurn(lua_State* L) { return MultiExec(L, &Turn, 4); }
int MultiExplode(lua_State* L) { return MultiExec(L, &Explode, 2); }
int MultiMove(lua_State* L) { return MultiExec(L, &Move, 4); }
int MultiScale(lua_State* L) { return MultiExec(L, &Scale, 3); }

int IsInAnimation(lua_State* L, const char* caller, CUnitScript::AnimType type) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	const int axis = ParseAxis(L, caller, 2);
	lua_pushboolean(L, script->IsInAnimation(type, piece, axis));
	return 1;
}

int IsInTurn(lua_State* L) { return IsInAnimation(L, "IsInTurn", CUnitScript::ATurn); }
int IsInMove(lua_State* L) { return IsInAnimation(L, "IsInMove", CUnitScript::AMove); }
int IsInSpin(lua_State* L) { return IsInAnimation(L, "IsInSpin", CUnitScript::ASpin); }

int IsInScale(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	lua_pushboolean(L, script->IsInAnimation(CUnitScript::AScale, piece, -1));
	return 1;
}

int WaitForAnimation(lua_State* L, const char* caller, CUnitScript::AnimType type) {
	CUnitScript* active = I(L)->activeScript;
	if (active == nullptr) return 0;
	LuaUnitScript* script = AsLua(active);
	if (script == nullptr) luaL_error(L, "%s(): not a Lua unit script", caller);
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	const int axis = ParseAxis(L, caller, 2);
	lua_pushboolean(L, script->NeedsWait(type, piece, axis));
	return 1;
}

int WaitForTurn(lua_State* L) { return WaitForAnimation(L, "WaitForTurn", CUnitScript::ATurn); }
int WaitForMove(lua_State* L) { return WaitForAnimation(L, "WaitForMove", CUnitScript::AMove); }

int WaitForScale(lua_State* L) {
	CUnitScript* active = I(L)->activeScript;
	if (active == nullptr) return 0;
	LuaUnitScript* script = AsLua(active);
	if (script == nullptr) luaL_error(L, "%s(): not a Lua unit script", "WaitForScale");
	const int piece = LuaMinusOne(luaL_checkint(L, 1));
	lua_pushboolean(L, script->NeedsWait(CUnitScript::AScale, piece, -1));
	return 1;
}

int SetDeathScriptFinished(lua_State* L) {
	Impl* impl = I(L);
	if (impl->activeUnit < 0 || impl->activeScript == nullptr) return 0;
	LuaUnitScript* script = AsLua(impl->activeScript);
	if (script == nullptr || !script->InKilled()) luaL_error(L, "%s(): not a Lua unit script or 'Killed' not called", "SetDeathScriptFinished");
	script->KilledScriptFinished(luaL_optint(L, 1, -1));
	return 0;
}

int GetPieceTranslation(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = ParseLocalModelPiece(L, script, "GetPieceTranslation");
	return PushVec3(L, script->localModel.pieces[size_t(piece)].pos - script->localModel.def->pieces[size_t(piece)].offset);
}

int GetPieceRotation(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = ParseLocalModelPiece(L, script, "GetPieceRotation");
	return PushVec3(L, script->localModel.pieces[size_t(piece)].rot);
}

int GetPieceScale(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = ParseLocalModelPiece(L, script, "GetPieceScale");
	lua_pushnumber(L, script->localModel.pieces[size_t(piece)].scale);
	return 1;
}

int GetPiecePosDir(lua_State* L) {
	CUnitScript* script = I(L)->activeScript;
	if (script == nullptr) return 0;
	const int piece = ParseLocalModelPiece(L, script, "GetPiecePosDir");
	Vec3 pos, dir;
	if (!script->localModel.GetEmitDirPos(piece, pos, dir)) return 0;
	PushVec3(L, pos);
	PushVec3(L, dir);
	return 6;
}

int GetActiveUnitID(lua_State* L) {
	Impl* impl = I(L);
	if (impl->activeScript == nullptr || impl->activeUnit < 0) return 0;
	lua_pushnumber(L, impl->activeUnit);
	return 1;
}

}  // namespace

// CLuaUnitScript::PushEntries (the Spring table is on top of the stack)
void LuaHost::Impl::RegisterUnitScriptApi() {
	activeUnit = -1;
	activeScript = nullptr;

	lua_pushstring(L, "UnitScript");
	lua_createtable(L, 0, 40);
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("CreateScript", CreateScript);
	reg("UpdateCallIn", UpdateCallIn);
	reg("CallAsUnit", CallAsUnit);

	reg("GetUnitValue", GetUnitValue);
	reg("SetUnitValue", SetUnitValue);
	reg("SetPieceVisibility", SetPieceVisibility);
	reg("EmitSfx", EmitSfx);
	reg("AttachUnit", AttachUnit);
	reg("DropUnit", DropUnit);
	reg("Explode", Explode);
	reg("ShowFlare", ShowFlare);

	reg("Spin", Spin);
	reg("StopSpin", StopSpin);
	reg("Turn", Turn);
	reg("Move", Move);
	reg("Scale", Scale);
	reg("MultiSetPieceVisibility", MultiSetPieceVisibility);
	reg("MultiSpin", MultiSpin);
	reg("MultiStopSpin", MultiStopSpin);
	reg("MultiTurn", MultiTurn);
	reg("MultiMove", MultiMove);
	reg("MultiExplode", MultiExplode);
	reg("MultiScale", MultiScale);
	reg("IsInTurn", IsInTurn);
	reg("IsInMove", IsInMove);
	reg("IsInSpin", IsInSpin);
	reg("IsInScale", IsInScale);
	reg("WaitForTurn", WaitForTurn);
	reg("WaitForMove", WaitForMove);
	reg("WaitForScale", WaitForScale);

	reg("SetDeathScriptFinished", SetDeathScriptFinished);

	reg("GetPieceTranslation", GetPieceTranslation);
	reg("GetPieceRotation", GetPieceRotation);
	reg("GetPieceScale", GetPieceScale);
	reg("GetPiecePosDir", GetPiecePosDir);

	reg("GetActiveUnitID", GetActiveUnitID);

	lua_rawset(L, -3);
}

}  // namespace barsim::lua
