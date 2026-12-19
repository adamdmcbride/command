// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The line-of-sight part of the Spring table and of the call-ins
// (LuaSyncedRead.cpp, LuaSyncedCtrl.cpp, LuaHandle.cpp, LuaHandleSynced.cpp),
// over Sim's line of sight (core/src/unit_los.cpp, cloak.cpp).
//
// Registered only when the Sim has line of sight on (Sim::EnableLos before
// the host is made). Without it the names stay what they were: functions that
// answer nothing and are counted in the gap report, so recordings made
// without fog of war run as before.
//
// Access: a synced LuaRules gadget has full read access and reads as
// CEventClient::AllAccessTeam. A call that takes an ally team answers for that
// ally team; without the argument (or with AllAccessTeam) it answers "yes"
// (GetEffectiveLosAllyTeam). NoAccessTeam answers "no".
#include "host_impl.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace barsim::lua {

namespace {

using Impl = LuaHost::Impl;

constexpr int AllAccessTeam = -2;   // CEventClient::AllAccessTeam
constexpr int NoAccessTeam = -1;    // CEventClient::NoAccessTeam

inline Sim& S(lua_State* L) { return *Impl::Get(L)->sim; }

const Unit* ParseUnit(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return S(L).GetUnit(LuaToInt(L, index));
}

bool ValidAllyTeam(lua_State* L, int at) { return at >= 0 && at < S(L).Los().config.numAllyTeams; }

// GetEffectiveLosAllyTeam for a handle with full read access
int GetEffectiveLosAllyTeam(lua_State* L, int arg) {
	if (lua_isnoneornil(L, arg)) return AllAccessTeam;

	const int aat = int(luaL_optinteger(L, arg, AllAccessTeam - 1));

	if (aat == NoAccessTeam) return aat;
	if (ValidAllyTeam(L, aat)) return aat;
	if (aat == AllAccessTeam) return aat;

	// never returns
	return luaL_argerror(L, arg, "Invalid allyTeam");
}

Vec3 CheckPos(lua_State* L) { return Vec3(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3))); }

// ---- LuaSyncedRead ------------------------------------------------------------

int GetUnitLosState(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;

	const int allyTeamID = GetEffectiveLosAllyTeam(L, 2);
	unsigned losStatus;
	if (allyTeamID < 0) {
		losStatus = (allyTeamID == AllAccessTeam) ? (LOS_ALL_MASK_BITS | LOS_STATE_BITS) : 0;
	} else {
		losStatus = S(L).UnitLosStatus(*unit, allyTeamID);
	}

	constexpr unsigned prevMask = LOS_PREVLOS | LOS_CONTRADAR;
	const bool isTyped = ((losStatus & prevMask) == prevMask);

	if (lua_isboolean(L, 3) && lua_toboolean(L, 3)) {
		// return a numeric value (a handle with full read access: unmasked)
		lua_pushnumber(L, losStatus);
		return 1;
	}

	lua_createtable(L, 0, 3);
	if (losStatus & LOS_INLOS) { lua_pushboolean(L, 1); lua_setfield(L, -2, "los"); }
	if (losStatus & LOS_INRADAR) { lua_pushboolean(L, 1); lua_setfield(L, -2, "radar"); }
	if ((losStatus & LOS_INLOS) || isTyped) { lua_pushboolean(L, 1); lua_setfield(L, -2, "typed"); }
	return 1;
}

int IsUnitInLos(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	const int allyTeamID = GetEffectiveLosAllyTeam(L, 2);
	if (allyTeamID < 0) {
		lua_pushboolean(L, (allyTeamID == AllAccessTeam));
		return 1;
	}
	lua_pushboolean(L, S(L).IsUnitInLos(*unit, allyTeamID));
	return 1;
}

int IsUnitInAirLos(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	const int allyTeamID = GetEffectiveLosAllyTeam(L, 2);
	if (allyTeamID < 0) {
		lua_pushboolean(L, (allyTeamID == AllAccessTeam));
		return 1;
	}
	lua_pushboolean(L, S(L).IsUnitInAirLos(*unit, allyTeamID));
	return 1;
}

int IsUnitInRadar(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	const int allyTeamID = GetEffectiveLosAllyTeam(L, 2);
	if (allyTeamID < 0) {
		lua_pushboolean(L, (allyTeamID == AllAccessTeam));
		return 1;
	}
	lua_pushboolean(L, S(L).IsUnitInRadar(*unit, allyTeamID));
	return 1;
}

int IsUnitInJammer(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	const int allyTeamID = GetEffectiveLosAllyTeam(L, 2);
	if (allyTeamID < 0) return luaL_argerror(L, 2, "Invalid allyTeam");
	lua_pushboolean(L, S(L).IsUnitInJammer(*unit, allyTeamID));
	return 1;
}

int GetPositionLosState(lua_State* L) {
	const Vec3 pos = CheckPos(L);
	const int allyTeamID = GetEffectiveLosAllyTeam(L, 4);
	if (allyTeamID < 0) {
		const bool fullView = (allyTeamID == AllAccessTeam);
		for (int i = 0; i < 4; i++) lua_pushboolean(L, fullView);
		return 4;
	}

	const bool inLos = S(L).IsPosInLos(pos, allyTeamID);
	const bool inRadar = S(L).IsPosInRadar(pos, allyTeamID);
	const bool inJammer = S(L).IsPosInJammer(pos, allyTeamID);

	lua_pushboolean(L, inLos || inRadar);
	lua_pushboolean(L, inLos);
	lua_pushboolean(L, inRadar);
	lua_pushboolean(L, inJammer);
	return 4;
}

template <bool (Sim::*Query)(const Vec3&, int) const>
int IsPosIn(lua_State* L) {
	const Vec3 pos = CheckPos(L);
	const int allyTeamID = GetEffectiveLosAllyTeam(L, 4);
	if (allyTeamID < 0) {
		lua_pushboolean(L, (allyTeamID == AllAccessTeam));
		return 1;
	}
	lua_pushboolean(L, (S(L).*Query)(pos, allyTeamID));
	return 1;
}

int SensorType(lua_State* L, int index) {
	const char* name = luaL_checkstring(L, index);
	if (std::strcmp(name, "los") == 0) return ILosType::LOS_TYPE_LOS;
	if (std::strcmp(name, "airLos") == 0) return ILosType::LOS_TYPE_AIRLOS;
	if (std::strcmp(name, "radar") == 0) return ILosType::LOS_TYPE_RADAR;
	if (std::strcmp(name, "sonar") == 0) return ILosType::LOS_TYPE_SONAR;
	if (std::strcmp(name, "seismic") == 0) return ILosType::LOS_TYPE_SEISMIC;
	if (std::strcmp(name, "radarJammer") == 0) return ILosType::LOS_TYPE_JAMMER;
	if (std::strcmp(name, "sonarJammer") == 0) return ILosType::LOS_TYPE_SONAR_JAMMER;
	return luaL_error(L, "unknown sensor type \"%s\"", name);
}

int GetUnitSensorRadius(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	lua_pushnumber(L, S(L).GetUnitSensorRadius(unit->id, SensorType(L, 2)));
	return 1;
}

int GetUnitIsCloaked(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	lua_pushboolean(L, unit->los.isCloaked);
	return 1;
}

int GetUnitSeismicSignature(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	lua_pushnumber(L, unit->los.seismicSignature);
	return 1;
}

int GetUnitLeavesGhost(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	lua_pushboolean(L, unit->los.leavesGhost);
	return 1;
}

int GetUnitPosErrorParams(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;

	const int optAllyTeam = int(luaL_optinteger(L, 2, 0));
	const int argAllyTeam = std::clamp(optAllyTeam, 0, S(L).Los().config.numAllyTeams);

	lua_pushnumber(L, unit->posErrorVector.x);
	lua_pushnumber(L, unit->posErrorVector.y);
	lua_pushnumber(L, unit->posErrorVector.z);
	lua_pushnumber(L, unit->posErrorDelta.x);
	lua_pushnumber(L, unit->posErrorDelta.y);
	lua_pushnumber(L, unit->posErrorDelta.z);
	lua_pushnumber(L, unit->nextPosErrorUpdate);
	lua_pushboolean(L, S(L).GetUnitPosErrorBit(unit->id, argAllyTeam));
	return (3 + 3 + 1 + 1);
}

int GetRadarErrorParams(lua_State* L) {
	const int allyTeamID = LuaToInt(L, 1);
	if (!ValidAllyTeam(L, allyTeamID)) return 0;

	// (LuaUtils::IsAlliedAllyTeam: always for a handle with full read access)
	lua_pushnumber(L, S(L).GetAllyTeamRadarErrorSize(allyTeamID));
	lua_pushnumber(L, S(L).GetBaseRadarErrorSize());
	lua_pushnumber(L, S(L).GetBaseRadarErrorMult());
	return 3;
}

// ---- LuaSyncedCtrl ------------------------------------------------------------

unsigned ParseLosBits(lua_State* L, int index, unsigned bits) {
	if (lua_isnumber(L, index)) return unsigned(uint8_t(ToInt(lua_tonumber(L, index))));

	if (lua_istable(L, index)) {
		for (lua_pushnil(L); lua_next(L, index) != 0; lua_pop(L, 1)) {
			if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "bad key type");
			if (!lua_isboolean(L, -1)) luaL_error(L, "bad value type");

			const bool set = lua_toboolean(L, -1);
			const char* key = lua_tostring(L, -2);
			unsigned bit = 0;
			if (std::strcmp(key, "los") == 0) bit = LOS_INLOS;
			else if (std::strcmp(key, "radar") == 0) bit = LOS_INRADAR;
			else if (std::strcmp(key, "prevLos") == 0) bit = LOS_PREVLOS;
			else if (std::strcmp(key, "contRadar") == 0) bit = LOS_CONTRADAR;
			if (set) bits |= bit; else bits &= ~bit;
		}
		return bits;
	}

	luaL_error(L, "ERROR: expected number or table");
	return 0;
}

int SetUnitLosMask(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	const int allyTeam = int(luaL_checkinteger(L, 2));
	if (!ValidAllyTeam(L, allyTeam)) return luaL_error(L, "bad allyTeam");

	const unsigned losStatus = S(L).UnitLosStatus(*unit, allyTeam);
	const unsigned oldMask = losStatus >> LOS_MASK_SHIFT;
	const unsigned newMask = ParseLosBits(L, 3, oldMask);
	S(L).SetUnitLosMask(unit->id, allyTeam, newMask);
	return 0;
}

int SetUnitLosState(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	const int allyTeam = int(luaL_checkinteger(L, 2));
	if (!ValidAllyTeam(L, allyTeam)) return luaL_error(L, "bad allyTeam");

	const unsigned losStatus = S(L).UnitLosStatus(*unit, allyTeam);
	const unsigned oldState = losStatus & 0x0F;
	const unsigned newState = ParseLosBits(L, 3, oldState);
	S(L).SetUnitLosState(unit->id, allyTeam, newState);
	return 0;
}

int SetUnitSensorRadius(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	int radius = int(luaL_checkinteger(L, 3));
	const int type = SensorType(L, 2);
	S(L).SetUnitSensorRadius(unit->id, type, radius);
	lua_pushnumber(L, radius);
	return 1;
}

int SetUnitCloak(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	Sim& sim = S(L);

	// make unit {de}cloak at next SlowUpdate
	bool wantCloak = unit->los.wantCloak;
	if (lua_isboolean(L, 2)) wantCloak = lua_toboolean(L, 2);
	if (lua_isnumber(L, 2)) wantCloak = (lua_tonumber(L, 2) != 0);

	const float defDistance = sim.SensorDefOf(*unit->def).decloakDistance;
	if (lua_type(L, 3) == LUA_TNUMBER) {
		const float distance = LuaToFloat(L, 3);
		sim.SetUnitCloak(unit->id, wantCloak, &distance);
		return 0;
	}
	if (lua_isboolean(L, 3)) {
		const float distance = lua_toboolean(L, 3) ? std::fabs(defDistance) : defDistance;
		sim.SetUnitCloak(unit->id, wantCloak, &distance);
		return 0;
	}
	sim.SetUnitCloak(unit->id, wantCloak);
	return 0;
}

int SetUnitStealth(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	S(L).SetUnitStealth(unit->id, lua_toboolean(L, 2));
	return 0;
}

int SetUnitSonarStealth(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	S(L).SetUnitSonarStealth(unit->id, lua_toboolean(L, 2));
	return 0;
}

int SetUnitSeismicSignature(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	S(L).SetUnitSeismicSignature(unit->id, float(luaL_checknumber(L, 2)));
	return 0;
}

int SetUnitAlwaysVisible(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	S(L).SetUnitAlwaysVisible(unit->id, lua_toboolean(L, 2));
	return 0;
}

int SetUnitLeavesGhost(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	S(L).SetUnitLeavesGhost(unit->id, lua_toboolean(L, 2));
	return 0;
}

int SetGlobalLos(lua_State* L) {
	const int allyTeam = int(luaL_checkinteger(L, 1));
	if (!ValidAllyTeam(L, allyTeam)) return luaL_error(L, "bad allyTeam");
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	S(L).SetGlobalLos(allyTeam, lua_toboolean(L, 2));
	return 0;
}

int SetUnitPosErrorParams(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	Sim& sim = S(L);
	const auto opt = [&](int idx, float def) { return lua_isnoneornil(L, idx) ? def : float(luaL_checknumber(L, idx)); };
	const Vec3 vector(opt(2, unit->posErrorVector.x), opt(3, unit->posErrorVector.y), opt(4, unit->posErrorVector.z));
	const Vec3 delta(opt(5, unit->posErrorDelta.x), opt(6, unit->posErrorDelta.y), opt(7, unit->posErrorDelta.z));
	// luaL_optint reads the number without Recoil's +-Inf check and converts it
	// with a plain (int) cast. BAR master's unit_nanoradarpos passes math.huge
	// (never update again); the arm64 master oracle saturates that to INT_MAX,
	// while the host's own conversion gives the x86-64 answer kept by the
	// default engine
	int next = unit->nextPosErrorUpdate;
	if (!lua_isnoneornil(L, 8)) {
		if (!lua_isnumber(L, 8)) luaL_typerror(L, 8, lua_typename(L, LUA_TNUMBER));
		if (S(L).EngineAtLeast(Sim::kEngineMaster)) {
			const double d = double(float(lua_tonumber(L, 8)));
			next = std::isnan(d) ? 0
				: d >= 2147483647.0 ? std::numeric_limits<int>::max()
				: d <= -2147483648.0 ? std::numeric_limits<int>::min()
				: int(d);
		} else {
			next = int(luaL_checkinteger(L, 8));
		}
	}
	if (sim.LosEnabled() && lua_isnumber(L, 9) && lua_isboolean(L, 10)) {
		const bool bit = lua_toboolean(L, 10);
		sim.SetUnitPosErrorParams(unit->id, &vector, &delta, &next, std::clamp(LuaToInt(L, 9), 0, sim.Los().config.numAllyTeams), &bit);
	} else {
		sim.SetUnitPosErrorParams(unit->id, &vector, &delta, &next);
	}
	return 0;
}

int SetRadarErrorParams(lua_State* L) {
	const int allyTeamID = ToInt(lua_tonumber(L, 1));
	if (!ValidAllyTeam(L, allyTeamID)) return 0;
	Sim& sim = S(L);
	sim.SetAllyTeamRadarErrorSize(allyTeamID, float(luaL_checknumber(L, 2)));
	sim.SetBaseRadarError(lua_isnoneornil(L, 3) ? sim.GetBaseRadarErrorSize() : float(luaL_checknumber(L, 3)),
	                      lua_isnoneornil(L, 4) ? sim.GetBaseRadarErrorMult() : float(luaL_checknumber(L, 4)));
	return 0;
}

int AddUnitSeismicPing(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	S(L).AddUnitSeismicPing(unit->id, float(luaL_checknumber(L, 2)));
	return 0;
}

}  // namespace

void LuaHost::Impl::RegisterLosApi() {
	if (!sim->LosEnabled()) {
		if (!sim->EngineAtLeast(Sim::kEngineMaster)) return;
		// The radar error of a unit is the unit's own state, kept with the fog of
		// war off as well (CUnit::posErrorVector, nextPosErrorUpdate): BAR's
		// unit_nanoradarpos sets it on every nano turret (BAR master; the
		// test-30013 gadget passed the definition id and so changed nothing)
		lua_getglobal(L, "Spring");
		lua_pushstring(L, "SetUnitPosErrorParams");
		lua_pushcfunction(L, SetUnitPosErrorParams);
		lua_rawset(L, -3);
		lua_pop(L, 1);
		return;
	}
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	// LuaSyncedRead
	reg("GetUnitLosState", GetUnitLosState);
	reg("IsUnitInLos", IsUnitInLos);
	reg("IsUnitInAirLos", IsUnitInAirLos);
	reg("IsUnitInRadar", IsUnitInRadar);
	reg("IsUnitInJammer", IsUnitInJammer);
	reg("GetPositionLosState", GetPositionLosState);
	reg("IsPosInLos", IsPosIn<&Sim::IsPosInLos>);
	reg("IsPosInAirLos", IsPosIn<&Sim::IsPosInAirLos>);
	reg("IsPosInRadar", IsPosIn<&Sim::IsPosInRadar>);
	reg("GetUnitSensorRadius", GetUnitSensorRadius);
	reg("GetUnitIsCloaked", GetUnitIsCloaked);
	reg("GetUnitSeismicSignature", GetUnitSeismicSignature);
	reg("GetUnitLeavesGhost", GetUnitLeavesGhost);
	reg("GetUnitPosErrorParams", GetUnitPosErrorParams);
	reg("GetRadarErrorParams", GetRadarErrorParams);
	// LuaSyncedCtrl
	reg("SetUnitLosMask", SetUnitLosMask);
	reg("SetUnitLosState", SetUnitLosState);
	reg("SetUnitSensorRadius", SetUnitSensorRadius);
	reg("SetUnitCloak", SetUnitCloak);
	reg("SetUnitStealth", SetUnitStealth);
	reg("SetUnitSonarStealth", SetUnitSonarStealth);
	reg("SetUnitSeismicSignature", SetUnitSeismicSignature);
	reg("SetUnitAlwaysVisible", SetUnitAlwaysVisible);
	reg("SetUnitLeavesGhost", SetUnitLeavesGhost);
	reg("SetGlobalLos", SetGlobalLos);
	reg("SetUnitPosErrorParams", SetUnitPosErrorParams);
	reg("SetRadarErrorParams", SetRadarErrorParams);
	reg("AddUnitSeismicPing", AddUnitSeismicPing);
	lua_pop(L, 1);
}

// ---- call-ins (CLuaHandle::LosCallIn, UnitCloaked / UnitDecloaked,
// UnitSeismicPing; CSyncedLuaHandle::AllowUnitCloak / AllowUnitDecloak) ---------

namespace {

void LosCallIn(Impl& s, const char* name, int unitId, int allyTeam) {
	const UnsyncedAfter again(s, [&] { LosCallIn(s, name, unitId, allyTeam); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin(name)) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->team);
	// (a handle with full read access also gets the ally team and the definition)
	lua_pushnumber(s.L, allyTeam);
	lua_pushnumber(s.L, unit->def->id);
	s.Call(name, 4, 0);
}

void UnitCallIn(Impl& s, const char* name, int unitId) {
	const UnsyncedAfter again(s, [&] { UnitCallIn(s, name, unitId); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin(name)) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, unit->team);
	s.Call(name, 3, 0);
}

// CLuaHandle::UnitSelfDestructCallin (UPSTREAM-SYNC e66036579, 2026.11.06)
void UnitSelfDestructCallIn(Impl& s, const char* name, int unitId, float seconds) {
	const UnsyncedAfter again(s, [&] { UnitSelfDestructCallIn(s, name, unitId, seconds); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin(name)) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, unit->team);
	lua_pushnumber(s.L, seconds);
	s.Call(name, 4, 0);
}

}  // namespace

void LuaHost::UnitSelfDestructStarted(int unitId, float seconds) { UnitSelfDestructCallIn(*impl_, "UnitSelfDestructStarted", unitId, seconds); }
void LuaHost::UnitSelfDestructCancelled(int unitId, float seconds) { UnitSelfDestructCallIn(*impl_, "UnitSelfDestructCancelled", unitId, seconds); }

void LuaHost::UnitEnteredLos(int unitId, int allyTeam) { LosCallIn(*impl_, "UnitEnteredLos", unitId, allyTeam); }
void LuaHost::UnitLeftLos(int unitId, int allyTeam) { LosCallIn(*impl_, "UnitLeftLos", unitId, allyTeam); }
void LuaHost::UnitEnteredRadar(int unitId, int allyTeam) { LosCallIn(*impl_, "UnitEnteredRadar", unitId, allyTeam); }
void LuaHost::UnitLeftRadar(int unitId, int allyTeam) { LosCallIn(*impl_, "UnitLeftRadar", unitId, allyTeam); }
void LuaHost::UnitCloaked(int unitId) { UnitCallIn(*impl_, "UnitCloaked", unitId); }
void LuaHost::UnitDecloaked(int unitId) { UnitCallIn(*impl_, "UnitDecloaked", unitId); }

// CUnit::UpdatePhysicalState
void LuaHost::UnitEnteredAir(int unitId) { UnitCallIn(*impl_, "UnitEnteredAir", unitId); }
void LuaHost::UnitLeftAir(int unitId) { UnitCallIn(*impl_, "UnitLeftAir", unitId); }
void LuaHost::UnitEnteredWater(int unitId) { UnitCallIn(*impl_, "UnitEnteredWater", unitId); }
void LuaHost::UnitLeftWater(int unitId) { UnitCallIn(*impl_, "UnitLeftWater", unitId); }
void LuaHost::UnitEnteredUnderwater(int unitId) { UnitCallIn(*impl_, "UnitEnteredUnderwater", unitId); }
void LuaHost::UnitLeftUnderwater(int unitId) { UnitCallIn(*impl_, "UnitLeftUnderwater", unitId); }

void LuaHost::UnitSeismicPing(int unitId, int allyTeam, const Vec3& pos, float strength) {
	Impl& s = *impl_;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("UnitSeismicPing")) return;
	lua_pushnumber(s.L, pos.x);
	lua_pushnumber(s.L, pos.y);
	lua_pushnumber(s.L, pos.z);
	lua_pushnumber(s.L, strength);
	lua_pushnumber(s.L, allyTeam);
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	s.Call("UnitSeismicPing", 7, 0);
}

bool LuaHost::AllowUnitCloak(int unitId, int enemyId) {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("AllowUnitCloak")) return true;
	lua_pushnumber(s.L, unitId);
	if (enemyId >= 0) lua_pushnumber(s.L, enemyId); else lua_pushnil(s.L);
	if (!s.Call("AllowUnitCloak", 2, 1)) return true;
	const bool allow = lua_isnoneornil(s.L, -1) ? true : lua_toboolean(s.L, -1);
	lua_pop(s.L, 1);
	return allow;
}

bool LuaHost::AllowUnitDecloak(int unitId, int objectUnitId, int weaponNum) {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("AllowUnitDecloak")) return true;
	lua_pushnumber(s.L, unitId);
	if (objectUnitId >= 0) lua_pushnumber(s.L, objectUnitId); else lua_pushnil(s.L);
	if (weaponNum >= 0) lua_pushnumber(s.L, weaponNum); else lua_pushnil(s.L);
	if (!s.Call("AllowUnitDecloak", 3, 1)) return true;
	const bool allow = lua_toboolean(s.L, -1);
	lua_pop(s.L, 1);
	return allow;
}

// CSyncedLuaHandle::AllowUnitKamikaze (lane M, R-0277): true without the
// call-in (no event client, ControlIterateDefTrue), true when it raises an
// error, luaL_optboolean(-1, allowed)
bool LuaHost::AllowUnitKamikaze(int unitId, int targetId, bool allowed) {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("AllowUnitKamikaze")) return true;
	lua_pushnumber(s.L, unitId);
	lua_pushnumber(s.L, targetId);
	if (!s.Call("AllowUnitKamikaze", 2, 1)) return true;
	const bool allow = lua_isnoneornil(s.L, -1) ? allowed : lua_toboolean(s.L, -1);
	lua_pop(s.L, 1);
	return allow;
}

}  // namespace barsim::lua
