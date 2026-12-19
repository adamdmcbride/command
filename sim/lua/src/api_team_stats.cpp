// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// A team's statistics (LuaSyncedRead): GetTeamStatsHistory, GetTeamUnitStats,
// GetTeamResourceStats, GetTeamDamageStats, over Team::statHistory. A synced
// gadget has full read access, so nothing is refused.
#include "host_impl.h"

#include <algorithm>

namespace barsim::lua {

namespace {

using Impl = LuaHost::Impl;

const Team* ParseTeam(lua_State* L) {
	return Impl::Get(L)->sim->GetTeam(luaL_checkint(L, 1));
}

void Field(lua_State* L, const char* name, double value) {
	lua_pushstring(L, name);
	lua_pushnumber(L, float(value));
	lua_rawset(L, -3);
}

int GetTeamStatsHistory(lua_State* L) {
	const Team* team = ParseTeam(L);
	if (team == nullptr) return 0;
	const int args = lua_gettop(L);
	const std::vector<TeamStatistics>& all = team->statHistory;
	const int statCount = int(all.size());
	if (args == 1) {
		lua_pushnumber(L, statCount);
		return 1;
	}
	int start = 0;
	if (args >= 2 && lua_isnumber(L, 2)) start = std::max(0, std::min(statCount - 1, LuaMinusOne(LuaToInt(L, 2))));
	int end = start;
	if (args >= 3 && lua_isnumber(L, 3)) end = std::max(0, std::min(statCount - 1, LuaMinusOne(LuaToInt(L, 3))));

	const int now = std::max(0, Impl::Get(L)->sim->Frame());
	lua_createtable(L, std::max(0, end - start), 0);
	int count = 1;
	for (int i = start; i <= end; ++i) {
		const TeamStatistics& stats = all[size_t(i)];
		// the last entry's frame is when the next one is due: the current one is told
		const int frame = (i + 1 == statCount) ? now : stats.frame;
		lua_createtable(L, 0, 21);
		Field(L, "time", frame / GAME_SPEED);
		Field(L, "frame", frame);
		Field(L, "metalUsed", stats.metalUsed);
		Field(L, "metalProduced", stats.metalProduced);
		Field(L, "metalExcess", stats.metalExcess);
		Field(L, "metalReceived", stats.metalReceived);
		Field(L, "metalSent", stats.metalSent);
		Field(L, "energyUsed", stats.energyUsed);
		Field(L, "energyProduced", stats.energyProduced);
		Field(L, "energyExcess", stats.energyExcess);
		Field(L, "energyReceived", stats.energyReceived);
		Field(L, "energySent", stats.energySent);
		Field(L, "damageDealt", stats.damageDealt);
		Field(L, "damageReceived", stats.damageReceived);
		Field(L, "unitsProduced", stats.unitsProduced);
		Field(L, "unitsDied", stats.unitsDied);
		Field(L, "unitsReceived", stats.unitsReceived);
		Field(L, "unitsSent", stats.unitsSent);
		Field(L, "unitsCaptured", stats.unitsCaptured);
		Field(L, "unitsOutCaptured", stats.unitsOutCaptured);
		Field(L, "unitsKilled", stats.unitsKilled);
		lua_rawseti(L, -2, count++);
	}
	return 1;
}

int GetTeamUnitStats(lua_State* L) {
	const Team* team = ParseTeam(L);
	if (team == nullptr) return 0;
	const TeamStatistics& stats = team->CurrentStats();
	for (const int v : {stats.unitsKilled, stats.unitsDied, stats.unitsCaptured, stats.unitsOutCaptured, stats.unitsReceived, stats.unitsSent}) lua_pushnumber(L, v);
	return 6;
}

int GetTeamResourceStats(lua_State* L) {
	const Team* team = ParseTeam(L);
	if (team == nullptr) return 0;
	const TeamStatistics& s = team->CurrentStats();
	switch (luaL_checkstring(L, 2)[0]) {
		case 'm':
			for (const float v : {s.metalUsed, s.metalProduced, s.metalExcess, s.metalReceived, s.metalSent}) lua_pushnumber(L, v);
			return 5;
		case 'e':
			for (const float v : {s.energyUsed, s.energyProduced, s.energyExcess, s.energyReceived, s.energySent}) lua_pushnumber(L, v);
			return 5;
		default:
			return 0;
	}
}

int GetTeamDamageStats(lua_State* L) {
	const Team* team = ParseTeam(L);
	if (team == nullptr) return 0;
	lua_pushnumber(L, team->CurrentStats().damageDealt);
	lua_pushnumber(L, team->CurrentStats().damageReceived);
	return 2;
}

}  // namespace

void LuaHost::Impl::RegisterTeamStatsApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("GetTeamStatsHistory", GetTeamStatsHistory);
	reg("GetTeamUnitStats", GetTeamUnitStats);
	reg("GetTeamResourceStats", GetTeamResourceStats);
	reg("GetTeamDamageStats", GetTeamDamageStats);
	lua_pop(L, 1);
}

}  // namespace barsim::lua
