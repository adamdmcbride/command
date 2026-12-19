// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
// Ported from Recoil 2026.06.08 (rts/Lua/LuaSyncedMoveCtrl.cpp), which is GPL
// v2 or later.
//
// Lane L (SIM-LUA): Spring.MoveCtrl (LuaSyncedMoveCtrl) over the Sim's
// CScriptMoveType (core/src/script_move.cpp): everything but Enable, Disable,
// IsEnabled and SetVelocity (api_spring.cpp) and SetAirMoveTypeData /
// SetGunshipMoveTypeData (api_air.cpp). The MoveCtrlNotify call-in is at the end.
#include <algorithm>
#include <string>

#include "host_impl.h"

namespace barsim::lua {

namespace {

using Impl = LuaHost::Impl;

inline Sim& S(lua_State* L) { return *Impl::Get(L)->sim; }

// LuaInclude.h
bool CheckBoolean(lua_State* L, int idx) {
	luaL_checktype(L, idx, LUA_TBOOLEAN);
	return lua_toboolean(L, idx) != 0;
}
float CheckFloat(lua_State* L, int idx) { return float(luaL_checknumber(L, idx)); }
Vec3 CheckVec3(lua_State* L, int idx) { return Vec3(CheckFloat(L, idx), CheckFloat(L, idx + 1), CheckFloat(L, idx + 2)); }

// ParseUnit: luaL_checkint, then the unit (synced LuaRules may control every unit)
const Unit* ParseUnit(lua_State* L, int index) { return S(L).GetUnit(luaL_checkint(L, index)); }

// ParseScriptMoveType: a unit under MoveCtrl, its id
int ParseScriptMoveType(lua_State* L, int index) {
	const Unit* u = ParseUnit(L, index);
	if (u == nullptr || !u->scriptMoveCtrl) return -1;
	return u->id;
}

Sim::ScriptMoveSettings* ParseSettings(lua_State* L) {
	const int id = ParseScriptMoveType(L, 1);
	return (id < 0) ? nullptr : S(L).UnitMoveCtrlSettings(id);
}

int SetTag(lua_State* L) {
	Sim::ScriptMoveSettings* s = ParseSettings(L);
	if (s == nullptr) return 0;
	s->tag = luaL_checkint(L, 2);
	return 0;
}

int GetTag(lua_State* L) {
	const int id = ParseScriptMoveType(L, 1);
	if (id < 0) return 0;
	const Sim::ScriptMoveSettings* s = S(L).FindUnitMoveCtrlSettings(id);
	lua_pushnumber(L, (s != nullptr) ? s->tag : 0);
	return 1;
}

int SetProgressState(lua_State* L) {
	Sim::ScriptMoveSettings* s = ParseSettings(L);
	if (s == nullptr) return 0;
	if (lua_gettop(L) < 2) return luaL_error(L, "Incorrect arguments to SetProgressState()");
	if (lua_isnumber(L, 2)) {
		const int state = LuaToInt(L, 2);
		if (state < 0 || state > 2) return luaL_error(L, "SetProgressState(): bad state value (%d)", state);
		s->progressState = state;
	} else if (lua_isstring(L, 2)) {
		const std::string state = lua_tostring(L, 2);
		if (state == "done") {
			s->progressState = 0;
		} else if (state == "active") {
			s->progressState = 1;
		} else if (state == "failed") {
			s->progressState = 2;
		} else {
			return luaL_error(L, "SetProgressState(): bad state value (%s)", state.c_str());
		}
	} else {
		return luaL_error(L, "Incorrect arguments to SetProgressState()");
	}
	return 0;
}

// a boolean member (luaL_checkboolean)
template <bool Sim::ScriptMoveSettings::*Member>
int SetFlag(lua_State* L) {
	Sim::ScriptMoveSettings* s = ParseSettings(L);
	if (s == nullptr) return 0;
	s->*Member = CheckBoolean(L, 2);
	return 0;
}

// a boolean member set from lua_toboolean (SetCollideStop, SetLimitsStop)
template <bool Sim::ScriptMoveSettings::*Member>
int SetFlagLoose(lua_State* L) {
	Sim::ScriptMoveSettings* s = ParseSettings(L);
	if (s == nullptr) return 0;
	s->*Member = lua_toboolean(L, 2) != 0;
	return 0;
}

template <float Sim::ScriptMoveSettings::*Member>
int SetNumber(lua_State* L) {
	Sim::ScriptMoveSettings* s = ParseSettings(L);
	if (s == nullptr) return 0;
	s->*Member = CheckFloat(L, 2);
	return 0;
}

int SetPhysics(lua_State* L) {
	const int id = ParseScriptMoveType(L, 1);
	if (id < 0) return 0;
	const Vec3 pos = CheckVec3(L, 2), vel = CheckVec3(L, 5), rot = CheckVec3(L, 8);
	Sim& sim = S(L);
	sim.SetUnitMoveCtrlPosition(id, pos);
	sim.SetUnitMoveCtrlVelocity(id, vel);
	sim.SetUnitMoveCtrlRotation(id, rot);
	return 0;
}

int SetPosition(lua_State* L) {
	const int id = ParseScriptMoveType(L, 1);
	if (id < 0) return 0;
	S(L).SetUnitMoveCtrlPosition(id, CheckVec3(L, 2));
	return 0;
}

int SetRelativeVelocity(lua_State* L) {
	const int id = ParseScriptMoveType(L, 1);
	if (id < 0) return 0;
	S(L).SetUnitMoveCtrlRelativeVelocity(id, CheckVec3(L, 2));
	return 0;
}

int SetRotation(lua_State* L) {
	const int id = ParseScriptMoveType(L, 1);
	if (id < 0) return 0;
	S(L).SetUnitMoveCtrlRotation(id, CheckVec3(L, 2));
	return 0;
}

// DEPRECATED in Recoil: does nothing, not even parse its arguments
int SetRotationOffset(lua_State*) { return 0; }

int SetRotationVelocity(lua_State* L) {
	const int id = ParseScriptMoveType(L, 1);
	if (id < 0) return 0;
	S(L).SetUnitMoveCtrlRotationVelocity(id, CheckVec3(L, 2));
	return 0;
}

int SetHeading(lua_State* L) {
	const int id = ParseScriptMoveType(L, 1);
	if (id < 0) return 0;
	// (short)luaL_checknumber
	S(L).SetUnitMoveCtrlHeading(id, int16_t(ToInt(CheckFloat(L, 2))));
	return 0;
}

int SetLimits(lua_State* L) {
	Sim::ScriptMoveSettings* s = ParseSettings(L);
	if (s == nullptr) return 0;
	s->mins = CheckVec3(L, 2);
	s->maxs = CheckVec3(L, 5);
	return 0;
}

int SetNoBlocking(lua_State* L) {
	const int id = ParseScriptMoveType(L, 1);
	if (id < 0) return 0;
	// marks or unmarks the unit on the blocking map, but does not change its
	// blocking (collidable) state
	S(L).SetUnitMoveCtrlNoBlocking(id, CheckBoolean(L, 2));
	return 0;
}

// no longer do anything in Recoil
int SetShotStop(lua_State*) { return 0; }
int SetSlopeStop(lua_State*) { return 0; }

// SetMoveTypeValue (number or boolean)
bool SetGroundValue(lua_State* L, int unitId, int keyIdx, int valIdx) {
	const char* key = lua_tostring(L, keyIdx);
	if (key == nullptr) return false;
	int done = 0;
	if (lua_isnumber(L, valIdx)) {
		const float v = LuaToFloat(L, valIdx);
		done = S(L).SetGroundMoveTypeValue(unitId, key, &v, nullptr);
	} else if (lua_isboolean(L, valIdx)) {
		const bool v = lua_toboolean(L, valIdx) != 0;
		done = S(L).SetGroundMoveTypeValue(unitId, key, nullptr, &v);
	} else {
		return false;
	}
	if (done == 2) Impl::Get(L)->NoteGap((std::string("Spring.MoveCtrl.SetGroundMoveTypeData(") + key + ")").c_str(), true);
	return done != 0;
}

// SetMoveTypeData for CGroundMoveType
int SetGroundMoveTypeData(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !S(L).HasGroundMoveType(u->id))
		return luaL_error(L, "[SetMoveTypeData] unit %d has incompatible movetype for %s", LuaToInt(L, 1), "SetGroundMoveTypeData");
	const int unitId = u->id;
	int assigned = 0;
	switch (lua_gettop(L)) {
		case 2: {
			// (unitID, {key = number | boolean, ...})
			if (lua_istable(L, 2)) {
				for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
					if (lua_type(L, -2) == LUA_TSTRING && SetGroundValue(L, unitId, -2, -1)) ++assigned;
				}
			}
		} break;
		case 3: {
			// (unitID, key, number | boolean)
			if (lua_isstring(L, 2) && SetGroundValue(L, unitId, 2, 3)) ++assigned;
		} break;
	}
	lua_pushnumber(L, assigned);
	return 1;
}

int SetMoveDef(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	// (an aircraft or a structure has no MoveDef)
	if (u == nullptr || u->moveDef == nullptr) {
		lua_pushboolean(L, false);
		return 1;
	}
	Sim& sim = S(L);
	int index = -1;
	// by path type number *or* by name
	if (lua_type(L, 2) == LUA_TNUMBER) {
		const int n = int(sim.Defs().moveDefs.size());
		index = std::clamp(luaL_checkint(L, 2), 0, n - 1);
	}
	if (lua_type(L, 2) == LUA_TSTRING) index = sim.MoveDefIndexByName(lua_tostring(L, 2));
	lua_pushboolean(L, index >= 0 && sim.SetUnitMoveDef(u->id, index));
	return 1;
}

}  // namespace

void LuaHost::Impl::RegisterMoveCtrlApi() {
	lua_getglobal(L, "Spring");
	lua_getfield(L, -1, "MoveCtrl");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	using M = Sim::ScriptMoveSettings;
	reg("SetTag", SetTag);
	reg("GetTag", GetTag);
	reg("SetProgressState", SetProgressState);
	reg("SetExtrapolate", SetFlag<&M::extrapolate>);
	reg("SetPhysics", SetPhysics);
	reg("SetPosition", SetPosition);
	reg("SetRelativeVelocity", SetRelativeVelocity);
	reg("SetRotation", SetRotation);
	reg("SetRotationVelocity", SetRotationVelocity);
	reg("SetRotationOffset", SetRotationOffset);
	reg("SetHeading", SetHeading);
	reg("SetTrackSlope", SetFlag<&M::trackSlope>);
	reg("SetTrackGround", SetFlag<&M::trackGround>);
	reg("SetTrackLimits", SetFlag<&M::trackLimits>);
	reg("SetGroundOffset", SetNumber<&M::groundOffset>);
	reg("SetGravity", SetNumber<&M::gravityFactor>);
	reg("SetDrag", SetNumber<&M::drag>);
	reg("SetWindFactor", SetNumber<&M::windFactor>);
	reg("SetLimits", SetLimits);
	reg("SetNoBlocking", SetNoBlocking);
	reg("SetShotStop", SetShotStop);
	reg("SetSlopeStop", SetSlopeStop);
	reg("SetCollideStop", SetFlagLoose<&M::groundStop>);   // (Recoil's FIXME: it sets groundStop)
	reg("SetLimitsStop", SetFlagLoose<&M::limitsStop>);
	reg("SetGroundMoveTypeData", SetGroundMoveTypeData);
	reg("SetMoveDef", SetMoveDef);
	lua_pop(L, 2);
}

// CSyncedLuaHandle::MoveCtrlNotify(unit, data): unitID, unitDefID, unitTeam,
// data; a true answer disables MoveCtrl
bool LuaHost::MoveCtrlNotify(int unitId, int data) {
	Impl& s = *impl_;
	const Unit* u = s.sim->GetUnit(unitId);
	if (!s.ready || u == nullptr || !s.PushCallin("MoveCtrlNotify")) return false;
	lua_pushnumber(s.L, u->id);
	lua_pushnumber(s.L, u->def->id);
	lua_pushnumber(s.L, u->team);
	lua_pushnumber(s.L, data);
	if (!s.Call("MoveCtrlNotify", 4, 1)) return false;
	// luaL_optboolean(L, -1, false)
	const bool disable = lua_isboolean(s.L, -1) && lua_toboolean(s.L, -1) != 0;
	lua_pop(s.L, 1);
	return disable;
}

}  // namespace barsim::lua
