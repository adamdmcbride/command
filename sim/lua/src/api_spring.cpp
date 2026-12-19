// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
//
// The Spring table of a synced LuaRules state: LuaSyncedRead, LuaSyncedCtrl
// and the part of LuaUnsyncedCtrl that synced code sees, over a barsim::Sim.
// Functions follow Recoil's argument and return conventions (an unknown unit
// or feature id answers nothing). What the Sim cannot answer yet is either a
// counted stub with a neutral value (Stub) or left to the generic "missing"
// stubs of host.cpp; both show in the API gap report.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "barsim/cob.h"
#include "host_impl.h"

namespace barsim::lua {

namespace {

using Impl = LuaHost::Impl;

inline Impl* I(lua_State* L) { return Impl::Get(L); }
inline Sim& S(lua_State* L) { return *Impl::Get(L)->sim; }

const Unit* ParseUnit(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return S(L).GetUnit(LuaToInt(L, index));
}

const Feature* ParseFeature(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return S(L).GetFeature(LuaToInt(L, index));
}

void SetField(lua_State* L, const char* name, lua_Number v) {
	lua_pushstring(L, name);
	lua_pushnumber(L, v);
	lua_rawset(L, -3);
}
void SetFieldBool(lua_State* L, const char* name, bool v) {
	lua_pushstring(L, name);
	lua_pushboolean(L, v);
	lua_rawset(L, -3);
}

void PushIds(lua_State* L, const std::vector<int>& ids) {
	lua_createtable(L, int(ids.size()), 0);
	for (size_t i = 0; i < ids.size(); i++) {
		lua_pushnumber(L, ids[i]);
		lua_rawseti(L, -2, int(i + 1));
	}
}

// counted, neutral answers ("stubbed" in the gap report)
#define STUB(name) I(L)->NoteGap("Spring." name, true)

// ---------------------------------------------------------------------------
// LuaUnsyncedCtrl (the part synced code uses)

int Echo(lua_State* L) {
	Impl* impl = I(L);
	if (!impl->config.echo) return 0;
	std::string line;
	const int args = lua_gettop(L);
	lua_getglobal(L, "tostring");
	for (int i = 1; i <= args; i++) {
		lua_pushvalue(L, -1);
		lua_pushvalue(L, i);
		lua_call(L, 1, 1);
		if (i > 1) line += ", ";
		if (lua_tostring(L, -1) != nullptr) line += lua_tostring(L, -1);
		lua_pop(L, 1);
	}
	std::fprintf(stderr, "[lua] %s\n", line.c_str());
	return 0;
}

int Log(lua_State* L) {
	Impl* impl = I(L);
	const int args = lua_gettop(L);
	if (args < 2) return luaL_error(L, "Incorrect arguments to Spring.Log(logsection, loglevel, ...)");
	if (!impl->config.echo) return 0;
	std::string line = lua_tostring(L, 1) != nullptr ? lua_tostring(L, 1) : "";
	line += ": ";
	lua_getglobal(L, "tostring");
	for (int i = 3; i <= args; i++) {
		lua_pushvalue(L, -1);
		lua_pushvalue(L, i);
		lua_call(L, 1, 1);
		if (i > 3) line += ", ";
		if (lua_tostring(L, -1) != nullptr) line += lua_tostring(L, -1);
		lua_pop(L, 1);
	}
	std::fprintf(stderr, "[lua log] %s\n", line.c_str());
	return 0;
}

// Calls with no effect on the simulation (sound, UI messages, drawing).
int Nothing(lua_State*) { return 0; }

// ---------------------------------------------------------------------------
// game, teams, players

int GetGameFrame(lua_State* L) {
	// (before the first frame Recoil's frameNum is -1; Lua sees 0 there:
	// GetGameFrame answers max(0, frameNum) and the day/frame split)
	// (while the state loads it is frame 0: Recoil loads LuaRules before the
	// match starts. A host that is created in the middle of a recording, on a
	// Sim already at a later frame, must not look like a /luarules reload to
	// the gadgets: BAR's game_team_com_ends kills every ally team without a
	// commander when it initialises after frame 1.)
	const int frame = I(L)->ready ? std::max(0, S(L).Frame()) : 0;
	lua_pushnumber(L, frame);
	lua_pushnumber(L, 0);
	return 2;
}

int GetGameSeconds(lua_State* L) {
	const float frame = float(I(L)->ready ? std::max(0, S(L).Frame()) : 0);
	// Recoil: gs->GetLuaSimFrame() * INV_GAME_SPEED, a product with the float
	// 1/30, which is often one bit off the quotient
	constexpr float INV_GAME_SPEED = 1.0f / float(GAME_SPEED);
	lua_pushnumber(L, frame * INV_GAME_SPEED);
	return 1;
}

int IsCheatingEnabled(lua_State* L) { lua_pushboolean(L, 0); return 1; }
int IsDevLuaEnabled(lua_State* L) { lua_pushboolean(L, 0); return 1; }
int IsGodModeEnabled(lua_State* L) { lua_pushboolean(L, 0); return 1; }
int IsGameOver(lua_State* L) { lua_pushboolean(L, I(L)->gameOver); return 1; }
int IsEditDefsEnabled(lua_State* L) { lua_pushboolean(L, 0); return 1; }
int IsNoCostEnabled(lua_State* L) { lua_pushboolean(L, 0); return 1; }

void PushOptions(lua_State* L, const std::map<std::string, std::string>& options) {
	lua_createtable(L, 0, int(options.size()));
	for (const auto& kv : options) {
		lua_pushlstring(L, kv.first.data(), kv.first.size());
		lua_pushlstring(L, kv.second.data(), kv.second.size());
		lua_rawset(L, -3);
	}
}

int GetModOptions(lua_State* L) { PushOptions(L, I(L)->config.modOptions); return 1; }
int GetMapOptions(lua_State* L) { PushOptions(L, I(L)->config.mapOptions); return 1; }
int GetMapOption(lua_State* L) {
	const auto& o = I(L)->config.mapOptions;
	const auto it = o.find(luaL_checkstring(L, 1));
	if (it == o.end()) return 0;
	lua_pushlstring(L, it->second.data(), it->second.size());
	return 1;
}
int GetModOption(lua_State* L) {
	const auto& o = I(L)->config.modOptions;
	const auto it = o.find(luaL_checkstring(L, 1));
	if (it == o.end()) return 0;
	lua_pushlstring(L, it->second.data(), it->second.size());
	return 1;
}

int GetGaiaTeamID(lua_State* L) {
	Impl* impl = I(L);
	if (impl->gaiaTeam < 0) return 0;
	lua_pushnumber(L, impl->gaiaTeam);
	return 1;
}

int GetTeamList(lua_State* L) {
	Impl* impl = I(L);
	impl->SyncTeams();
	const bool filter = lua_isnumber(L, 1);
	const int allyTeam = filter ? LuaToInt(L, 1) : -1;
	lua_newtable(L);
	int n = 0;
	for (const auto& kv : impl->teams) {
		if (filter && kv.second.allyTeam != allyTeam) continue;
		lua_pushnumber(L, kv.first);
		lua_rawseti(L, -2, ++n);
	}
	return 1;
}

int GetAllyTeamList(lua_State* L) {
	Impl* impl = I(L);
	impl->SyncTeams();
	std::set<int> allies;
	for (const auto& kv : impl->teams) allies.insert(kv.second.allyTeam);
	lua_newtable(L);
	int n = 0;
	for (int a : allies) {
		lua_pushnumber(L, a);
		lua_rawseti(L, -2, ++n);
	}
	return 1;
}

int GetPlayerList(lua_State* L) {
	Impl* impl = I(L);
	// LuaSyncedRead::GetPlayerList: (teamID, active) or (active, teamID); a
	// spectator is in no team's list
	int team = -1;
	if (lua_isnumber(L, 1)) team = LuaToInt(L, 1);
	else if (lua_isboolean(L, 1) && lua_isnumber(L, 2)) team = LuaToInt(L, 2);
	impl->SyncTeams();
	if (team >= int(impl->teams.size())) return 0;
	// (the boolean argument: active players only)
	const bool activeOnly = (lua_isboolean(L, 1) && lua_toboolean(L, 1)) || (lua_isboolean(L, 2) && lua_toboolean(L, 2));
	lua_newtable(L);
	int n = 0;
	for (size_t i = 0; i < impl->players.size(); ++i) {
		const Impl::Player& p = impl->players[i];
		if (activeOnly && !p.active) continue;
		if (team >= 0 && (p.spectator || p.team != team)) continue;
		lua_pushnumber(L, int(i));
		lua_rawseti(L, -2, ++n);
	}
	return 1;
}

int GetPlayerInfo(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_isnumber(L, 1)) return 0;
	const int id = LuaToInt(L, 1);
	if (id < 0 || size_t(id) >= impl->players.size()) return 0;
	const Impl::Player& p = impl->players[size_t(id)];
	const bool withOpts = lua_isnoneornil(L, 2) || lua_toboolean(L, 2);
	lua_pushlstring(L, p.name.data(), p.name.size());
	lua_pushboolean(L, p.active);
	lua_pushboolean(L, p.spectator);
	lua_pushnumber(L, p.team);
	lua_pushnumber(L, impl->AllyTeamOf(p.team));
	lua_pushnumber(L, 0.0f);                             // ping
	lua_pushnumber(L, 0.0f);                             // cpu usage
	lua_pushlstring(L, p.countryCode.data(), p.countryCode.size());
	lua_pushnumber(L, p.rank);
	lua_pushboolean(L, 0);                               // skirmish AIs in team
	if (withOpts) {
		lua_newtable(L);
		for (const auto& kv : p.customKeys) {
			lua_pushlstring(L, kv.first.data(), kv.first.size());
			lua_pushlstring(L, kv.second.data(), kv.second.size());
			lua_rawset(L, -3);
		}
		lua_pushboolean(L, 0);                           // desynced
		return 12;
	}
	lua_pushboolean(L, 0);
	return 11;
}

int GetTeamInfo(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	impl->SyncTeams();
	if (!impl->TeamExists(team)) return 0;
	const TeamInfo& info = impl->Team(team);
	const Team* t = (impl->sim != nullptr) ? impl->sim->GetTeam(team) : nullptr;
	const bool withKeys = lua_isnoneornil(L, 2) || lua_toboolean(L, 2);
	lua_pushnumber(L, team);
	lua_pushnumber(L, info.leader);
	lua_pushboolean(L, t != nullptr ? t->isDead : info.isDead);
	lua_pushboolean(L, info.isAI);
	lua_pushlstring(L, info.side.data(), info.side.size());
	lua_pushnumber(L, info.allyTeam);
	lua_pushnumber(L, t != nullptr ? t->incomeMultiplier : info.incomeMultiplier);
	if (withKeys) {
		lua_newtable(L);                                 // customTeamKeys
		return 8;
	}
	return 7;
}

int GetTeamAllyTeamID(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	impl->SyncTeams();
	if (!impl->TeamExists(team)) return 0;
	lua_pushnumber(L, impl->AllyTeamOf(team));
	return 1;
}

int AreTeamsAllied(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_isnumber(L, 1) || !lua_isnumber(L, 2)) return 0;
	impl->SyncTeams();
	const int a = LuaToInt(L, 1), b = LuaToInt(L, 2);
	if (!impl->TeamExists(a) || !impl->TeamExists(b)) return 0;
	// CTeamHandler::AlliedTeams(teamId1, teamId2) = allies[b] of a's ally team, which
	// Spring.SetAlly changes; Recoil reads teamId1 from index -1, the second
	// argument (the probe saw it: SetAlly(0, 1, true) makes AreTeamsAllied(1, 0) true)
	// (the defs parser has no Sim: allied when in one ally team, as set up)
	if (impl->sim == nullptr) { lua_pushboolean(L, impl->AllyTeamOf(a) == impl->AllyTeamOf(b)); return 1; }
	lua_pushboolean(L, S(L).AllyTeamsAllied(impl->AllyTeamOf(b), impl->AllyTeamOf(a)));
	return 1;
}

int ArePlayersAllied(lua_State* L) { lua_pushboolean(L, 1); return 1; }

// LuaUnsyncedCtrl::SendLuaRulesMsg(msg): over the net in Recoil; the gadgets
// hear RecvLuaMsg(msg, playerID) before the next frame
int SpringSendLuaRulesMsg(lua_State* L) {
	Impl* impl = I(L);
	size_t len = 0;
	const char* msg = luaL_checklstring(L, 1, &len);
	impl->luaRulesMsgs.emplace_back(std::string(msg, len), 0);
	return 0;
}

// LuaSyncedRead::GetUnitSelfDTime: CUnit::selfDCountdown (half seconds, 0 when idle); from
// 2026.11.06 (UPSTREAM-SYNC e66036579) the seconds left, nil when no countdown runs
int GetUnitSelfDTime(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	if (S(L).EngineAtLeast(Sim::kEngine2026_11_06)) {
		const float left = S(L).SelfDSecondsLeft(u->id);
		if (left < 0.0f) lua_pushnil(L); else lua_pushnumber(L, left);
		return 1;
	}
	lua_pushnumber(L, S(L).SelfDCountdown(u->id));
	return 1;
}

// LuaSyncedCtrl::SetUnitSelfDTime(unitID, seconds?) (2026.11.06): starts or restarts the
// countdown, nil cancels it, 0 self-destructs during the call unless the unit is stunned
int SetUnitSelfDTime(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int unitId = u->id;
	if (lua_isnoneornil(L, 2)) {
		S(L).CancelSelfDById(unitId);
		return 0;
	}
	const float seconds = float(luaL_checknumber(L, 2));
	if (!(seconds >= 0.0f)) luaL_error(L, "[%s] seconds must not be negative", "SetUnitSelfDTime");
	S(L).StartSelfDById(unitId, seconds);
	if (seconds > 0.0f) return 0;
	S(L).FinishSelfDById(unitId);
	return 0;
}

// LuaSyncedCtrl::UnitWeaponHoldFire(unitID, weaponNum): the weapon drops its target
int UnitWeaponHoldFire(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	S(L).UnitWeaponHoldFire(u->id, LuaMinusOne(luaL_checkint(L, 2)));
	return 0;
}

// LuaSyncedCtrl::KillTeam: CTeam::Died (never Gaia)
int KillTeam(lua_State* L) {
	Impl* impl = I(L);
	const int team = luaL_checkint(L, 1);
	impl->SyncTeams();
	if (!impl->TeamExists(team)) return 0;
	impl->sim->KillTeam(team, impl->gaiaTeam);
	return 0;
}

// LuaSyncedCtrl::GameOver(winningAllyTeams) -> number of valid ally teams
int SpringGameOver(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_istable(L, 1)) return luaL_error(L, "Incorrect arguments to GameOver()");
	impl->SyncTeams();
	std::set<int> allies;
	for (const auto& kv : impl->teams) allies.insert(kv.second.allyTeam);
	std::vector<int> winners;
	for (lua_pushnil(L); lua_next(L, 1) != 0; lua_pop(L, 1)) {
		if (lua_type(L, -1) != LUA_TNUMBER) continue;
		// (an unsigned char in Recoil)
		const int allyTeam = LuaToInt(L, -1) & 0xff;
		if (allies.count(allyTeam) == 0) continue;
		winners.push_back(allyTeam);
	}
	impl->sim->GameOver(winners);
	lua_pushnumber(L, lua_Number(winners.size()));
	return 1;
}

int GetTeamLuaAI(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	if (!impl->TeamExists(team)) return 0;
	// (LuaSyncedRead::GetTeamLuaAI: nothing for a team without a Lua AI)
	const std::string& ai = impl->Team(team).luaAI;
	if (ai.empty()) return 0;
	lua_pushlstring(L, ai.data(), ai.size());
	return 1;
}

// LuaSyncedRead::GetAIInfo: skirmishAIId, name, hostPlayer, and for a synced
// state the two placeholders and an empty options table.
int GetAIInfo(lua_State* L) {
	Impl* impl = I(L);
	const int team = luaL_checkint(L, 1);
	impl->SyncTeams();
	if (!impl->TeamExists(team) || !impl->Team(team).isAI) return 0;
	const TeamInfo& info = impl->Team(team);
	int aiId = info.aiId;
	if (aiId < 0) {
		// Legacy scenarios identify the AIs only by the teams they own.
		aiId = 0;
		for (const auto& kv : impl->teams) {
			if (kv.first == team) break;
			if (kv.second.isAI) ++aiId;
		}
	}
	lua_pushnumber(L, aiId);
	lua_pushlstring(L, info.aiName.data(), info.aiName.size());
	lua_pushnumber(L, info.aiHost);
	lua_pushliteral(L, "SYNCED_NOSHORTNAME");
	lua_pushliteral(L, "SYNCED_NOVERSION");
	lua_newtable(L);
	return 6;
}

// Spring.GetSideData(sideName) -> startUnit, caseName; (index) -> sideName,
// startUnit, caseName; () -> {{sideName, caseName, startUnit}, ...}
int GetSideData(lua_State* L) {
	const Impl* impl = I(L);
	if (lua_type(L, 1) == LUA_TSTRING) {
		std::string name = lua_tostring(L, 1);
		for (char& c : name) c = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c;
		for (const Impl::Side& side : impl->sides) {
			if (side.sideName != name) continue;
			if (side.startUnit.empty()) return 0;
			lua_pushlstring(L, side.startUnit.data(), side.startUnit.size());
			lua_pushlstring(L, side.caseName.data(), side.caseName.size());
			return 2;
		}
		return 0;
	}
	if (lua_type(L, 1) == LUA_TNUMBER) {
		const int index = LuaMinusOne(LuaToInt(L, 1));
		if (index < 0 || size_t(index) >= impl->sides.size()) return 0;
		const Impl::Side& side = impl->sides[size_t(index)];
		lua_pushlstring(L, side.sideName.data(), side.sideName.size());
		lua_pushlstring(L, side.startUnit.data(), side.startUnit.size());
		lua_pushlstring(L, side.caseName.data(), side.caseName.size());
		return 3;
	}
	lua_createtable(L, int(impl->sides.size()), 0);
	for (size_t i = 0; i < impl->sides.size(); i++) {
		const Impl::Side& side = impl->sides[i];
		lua_createtable(L, 0, 3);
		lua_pushstring(L, "sideName"); lua_pushlstring(L, side.sideName.data(), side.sideName.size()); lua_rawset(L, -3);
		lua_pushstring(L, "caseName"); lua_pushlstring(L, side.caseName.data(), side.caseName.size()); lua_rawset(L, -3);
		lua_pushstring(L, "startUnit"); lua_pushlstring(L, side.startUnit.data(), side.startUnit.size()); lua_rawset(L, -3);
		lua_rawseti(L, -2, int(i + 1));
	}
	return 1;
}

int GetTeamStartPosition(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	if (!impl->TeamExists(team)) return 0;
	const TeamInfo& info = impl->Team(team);
	lua_pushnumber(L, info.startPos[0]);
	lua_pushnumber(L, info.startPos[1]);
	lua_pushnumber(L, info.startPos[2]);
	lua_pushboolean(L, info.hasStartPos);
	return 4;
}

int GetTeamMaxUnits(lua_State* L) {
	const Team* t = lua_isnumber(L, 1) ? S(L).GetTeam(LuaToInt(L, 1)) : nullptr;
	if (t == nullptr) return 0;
	lua_pushnumber(L, t->maxUnits);
	int count = 0;
	for (int id : S(L).UnitIds()) if (S(L).GetUnit(id)->team == t->teamNum) count++;
	lua_pushnumber(L, count);
	return 2;
}

bool ParseResource(lua_State* L, int index, bool& metal) {
	const char* s = lua_tostring(L, index);
	if (s == nullptr) return false;
	if (std::strcmp(s, "metal") == 0 || std::strcmp(s, "m") == 0) { metal = true; return true; }
	if (std::strcmp(s, "energy") == 0 || std::strcmp(s, "e") == 0) { metal = false; return true; }
	return false;
}

int GetTeamResources(lua_State* L) {
	const Team* t = lua_isnumber(L, 1) ? S(L).GetTeam(LuaToInt(L, 1)) : nullptr;
	bool metal = true;
	if (t == nullptr || !ParseResource(L, 2, metal)) return 0;
	const size_t r = metal ? 0 : 1;
	lua_pushnumber(L, t->res[r]);
	lua_pushnumber(L, t->resStorage[r]);
	lua_pushnumber(L, t->resPrevPull[r]);
	lua_pushnumber(L, t->resPrevIncome[r]);
	lua_pushnumber(L, t->resPrevExpense[r]);
	lua_pushnumber(L, t->resShare[r]);
	lua_pushnumber(L, t->resPrevSent[r]);
	lua_pushnumber(L, t->resPrevReceived[r]);
	lua_pushnumber(L, t->resPrevExcess[r]);
	return 9;
}

int SetTeamResource(lua_State* L) {
	if (!lua_isnumber(L, 1) || !lua_isstring(L, 2)) return 0;
	S(L).SetTeamResource(LuaToInt(L, 1), lua_tostring(L, 2), float(luaL_checknumber(L, 3)));
	return 0;
}

int AddTeamResource(lua_State* L) {
	if (!lua_isnumber(L, 1) || !lua_isstring(L, 2)) return 0;
	S(L).AddTeamResource(LuaToInt(L, 1), lua_tostring(L, 2), std::max(0.0f, float(luaL_checknumber(L, 3))));
	return 0;
}

int UseTeamResource(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	if (S(L).GetTeam(team) == nullptr) return 0;
	if (lua_isstring(L, 2)) {
		lua_pushboolean(L, S(L).UseTeamResource(team, lua_tostring(L, 2), std::max(0.0f, float(luaL_checknumber(L, 3)))));
		return 1;
	}
	if (lua_istable(L, 2)) {
		float metal = 0.0f, energy = 0.0f;
		for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
			if (!lua_isstring(L, -2) || !lua_isnumber(L, -1)) continue;
			const std::string key = lua_tostring(L, -2);
			const float value = std::max(0.0f, LuaToFloat(L, -1));
			if (key == "metal" || key == "m") metal = value;
			else if (key == "energy" || key == "e") energy = value;
		}
		const Team* t = S(L).GetTeam(team);
		if (t->res.metal >= metal && t->res.energy >= energy) {
			S(L).UseTeamResource(team, "m", metal);
			S(L).UseTeamResource(team, "e", energy);
			lua_pushboolean(L, 1);
		} else {
			lua_pushboolean(L, 0);
		}
		return 1;
	}
	return 0;
}

int SetTeamShareLevel(lua_State* L) {
	if (!lua_isnumber(L, 1) || !lua_isstring(L, 2)) return 0;
	S(L).SetTeamShareLevel(LuaToInt(L, 1), lua_tostring(L, 2), float(luaL_checknumber(L, 3)));
	return 0;
}

// ---------------------------------------------------------------------------
// rules params (LuaRulesParams)

void PushParam(lua_State* L, const RulesParam& p) {
	if (p.isString) lua_pushlstring(L, p.string.data(), p.string.size());
	else lua_pushnumber(L, p.number);
}

int SetParam(lua_State* L, RulesParams& params, int offset, const char* caller) {
	const std::string key = luaL_checkstring(L, offset + 1);
	const int valIndex = offset + 2;
	if (lua_type(L, valIndex) == LUA_TNUMBER) {
		RulesParam& p = params[key];
		p.isString = false;
		p.number = LuaToFloat(L, valIndex);
		p.string.clear();
	} else if (lua_type(L, valIndex) == LUA_TBOOLEAN) {
		// (Recoil keeps a bool; it is read back as a number 1 / 0 by Lua)
		RulesParam& p = params[key];
		p.isString = false;
		p.number = lua_toboolean(L, valIndex) ? 1.0f : 0.0f;
		p.string.clear();
	} else if (lua_isstring(L, valIndex)) {
		RulesParam& p = params[key];
		p.isString = true;
		p.string = lua_tostring(L, valIndex);
	} else if (lua_isnoneornil(L, valIndex)) {
		params.erase(key);
	} else {
		params.erase(key);
		return luaL_error(L, "Incorrect arguments to %s()", caller);
	}
	return 0;
}

int GetParam(lua_State* L, const RulesParams* params, int index) {
	if (params == nullptr) return 0;
	const auto it = params->find(luaL_checkstring(L, index));
	if (it == params->end()) return 0;
	PushParam(L, it->second);
	return 1;
}

int GetParams(lua_State* L, const RulesParams* params) {
	lua_newtable(L);
	if (params == nullptr) return 1;
	for (const auto& kv : *params) {
		lua_pushlstring(L, kv.first.data(), kv.first.size());
		PushParam(L, kv.second);
		lua_rawset(L, -3);
	}
	return 1;
}

int SetGameRulesParam(lua_State* L) { return SetParam(L, I(L)->gameRules, 0, "SetGameRulesParam"); }
int GetGameRulesParam(lua_State* L) { return GetParam(L, &I(L)->gameRules, 1); }
int GetGameRulesParams(lua_State* L) { return GetParams(L, &I(L)->gameRules); }

int SetTeamRulesParam(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	return SetParam(L, I(L)->teamRules[LuaToInt(L, 1)], 1, "SetTeamRulesParam");
}
int GetTeamRulesParam(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	const auto it = I(L)->teamRules.find(LuaToInt(L, 1));
	return GetParam(L, it != I(L)->teamRules.end() ? &it->second : nullptr, 2);
}
int GetTeamRulesParams(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	const auto it = I(L)->teamRules.find(LuaToInt(L, 1));
	return GetParams(L, it != I(L)->teamRules.end() ? &it->second : nullptr);
}

int SetUnitRulesParam(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	return SetParam(L, I(L)->unitRules[u->id], 1, "SetUnitRulesParam");
}
int GetUnitRulesParam(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const auto it = I(L)->unitRules.find(u->id);
	return GetParam(L, it != I(L)->unitRules.end() ? &it->second : nullptr, 2);
}
int GetUnitRulesParams(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const auto it = I(L)->unitRules.find(u->id);
	return GetParams(L, it != I(L)->unitRules.end() ? &it->second : nullptr);
}

int SetFeatureRulesParam(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	return SetParam(L, I(L)->featureRules[f->id], 1, "SetFeatureRulesParam");
}
int GetFeatureRulesParam(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const auto it = I(L)->featureRules.find(f->id);
	return GetParam(L, it != I(L)->featureRules.end() ? &it->second : nullptr, 2);
}
int GetFeatureRulesParams(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const auto it = I(L)->featureRules.find(f->id);
	return GetParams(L, it != I(L)->featureRules.end() ? &it->second : nullptr);
}

// ---------------------------------------------------------------------------
// units: read

int ValidUnitID(lua_State* L) { lua_pushboolean(L, ParseUnit(L, 1) != nullptr); return 1; }

// (CUnitHandler::activeUnits: creation order)
int GetAllUnits(lua_State* L) { PushIds(L, S(L).ActiveUnits()); return 1; }

int GetTeamUnits(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	if (S(L).GetTeam(team) == nullptr && !I(L)->TeamExists(team)) return 0;
	// (CUnitHandler::GetUnitsByTeam: see Impl::teamUnits)
	PushIds(L, I(L)->TeamUnits(team));
	return 1;
}

int GetTeamUnitCount(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	int count = 0;
	for (int id : S(L).UnitIds()) if (S(L).GetUnit(id)->team == team) count++;
	lua_pushnumber(L, count);
	return 1;
}

int GetTeamUnitDefCount(lua_State* L) {
	if (!lua_isnumber(L, 1) || !lua_isnumber(L, 2)) return 0;
	const int team = LuaToInt(L, 1), def = LuaToInt(L, 2);
	int count = 0;
	for (int id : S(L).UnitIds()) {
		const Unit* u = S(L).GetUnit(id);
		if (u->team == team && u->def->id == def) count++;
	}
	lua_pushnumber(L, count);
	return 1;
}

int GetTeamUnitsByDefs(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	std::set<int> defs;
	if (lua_isnumber(L, 2)) {
		defs.insert(LuaToInt(L, 2));
	} else if (lua_istable(L, 2)) {
		for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
			if (lua_isnumber(L, -1)) defs.insert(LuaToInt(L, -1));
		}
	}
	std::vector<int> ids;
	for (int id : S(L).UnitIds()) {
		const Unit* u = S(L).GetUnit(id);
		if (u->team == team && defs.count(u->def->id) != 0) ids.push_back(id);
	}
	PushIds(L, ids);
	return 1;
}

int GetUnitDefID(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->def->id);
	return 1;
}

int GetUnitTeam(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->team);
	return 1;
}

int GetUnitAllyTeam(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->allyTeam);
	return 1;
}

// GetSolidObjectPosition's error: inside CallAsTeam with a team's read access, a unit
// not of the reader's ally team is where the team believes it is
// (CUnit::GetLuaErrorVector(readAllyTeam, false)); none with full read
static bool ReadErrorVector(lua_State* L, const Unit& u, Vec3& error) {
	const LuaHost::Impl::Access& a = HandleAccess(L);
	if (a.fullRead || AccessAlliedAllyTeam(L, u.allyTeam)) return false;
	error = S(L).UnitErrorVector(u, a.readAllyTeam);
	return true;
}

int GetUnitPosition(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const bool extra[2] = {bool(lua_toboolean(L, 2)), bool(lua_toboolean(L, 3))};
	Vec3 error;
	const bool withError = ReadErrorVector(L, *u, error);
	const Vec3 base = withError ? u->pos + error : u->pos;
	lua_pushnumber(L, base.x);
	lua_pushnumber(L, base.y);
	lua_pushnumber(L, base.z);
	int n = 3;
	// (CSolidObject::midPos, aimPos)
	for (int arg = 0; arg < 2; arg++) {
		if (!extra[arg]) continue;
		Vec3 p = (arg == 0) ? S(L).GetUnitMidPos(u->id) : S(L).GetUnitAimPos(u->id);
		if (withError) p = p + error;
		lua_pushnumber(L, p.x);
		lua_pushnumber(L, p.y);
		lua_pushnumber(L, p.z);
		n += 3;
	}
	return n;
}

int GetUnitBasePosition(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	Vec3 error;
	const Vec3 base = ReadErrorVector(L, *u, error) ? u->pos + error : u->pos;
	lua_pushnumber(L, base.x);
	lua_pushnumber(L, base.y);
	lua_pushnumber(L, base.z);
	return 3;
}

int GetUnitHeading(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->heading);
	return 1;
}

int GetUnitDirection(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->frontdir.x);
	lua_pushnumber(L, u->frontdir.y);
	lua_pushnumber(L, u->frontdir.z);
	// (LuaSyncedRead::GetUnitDirection: front, right and up, nine numbers; the
	// lane L probe saw Recoil answer all nine)
	lua_pushnumber(L, u->rightdir.x);
	lua_pushnumber(L, u->rightdir.y);
	lua_pushnumber(L, u->rightdir.z);
	lua_pushnumber(L, u->updir.x);
	lua_pushnumber(L, u->updir.y);
	lua_pushnumber(L, u->updir.z);
	return 9;
}

int GetUnitVelocity(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->speed.x);
	lua_pushnumber(L, u->speed.y);
	lua_pushnumber(L, u->speed.z);
	lua_pushnumber(L, u->speedLen);
	return 4;
}

int GetUnitBuildFacing(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->buildFacing);
	return 1;
}

int GetUnitHealth(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->health);
	lua_pushnumber(L, u->maxHealth);
	lua_pushnumber(L, u->paralyzeDamage);
	lua_pushnumber(L, u->captureProgress);
	lua_pushnumber(L, u->buildProgress);
	return 5;
}

int GetUnitIsDead(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushboolean(L, u->isDead);
	return 1;
}

int GetUnitIsBeingBuilt(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushboolean(L, u->beingBuilt);
	lua_pushnumber(L, u->buildProgress);
	return 2;
}

int GetUnitIsActive(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushboolean(L, u->activated);
	return 1;
}

int GetUnitIsStunned(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	// stunned or being built, stunned, being built
	lua_pushboolean(L, u->stunned || u->beingBuilt);
	lua_pushboolean(L, u->stunned);
	lua_pushboolean(L, u->beingBuilt);
	return 3;
}

int GetUnitIsBuilding(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int target = S(L).GetUnitIsBuilding(u->id);
	if (target < 0) return 0;
	lua_pushnumber(L, target);
	return 1;
}

int GetUnitRadius(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->radius);
	return 1;
}

int GetUnitHeight(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->def->height);
	return 1;
}

int GetUnitCosts(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->def->buildTime);
	lua_pushnumber(L, u->def->metalCost);
	lua_pushnumber(L, u->def->energyCost);
	return 3;
}

int GetUnitResources(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->eco.resourcesMake.metal);
	lua_pushnumber(L, u->eco.resourcesUse.metal);
	lua_pushnumber(L, u->eco.resourcesMake.energy);
	lua_pushnumber(L, u->eco.resourcesUse.energy);
	return 4;
}

int GetUnitMetalExtraction(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->eco.isExtractor) return 0;
	lua_pushnumber(L, u->eco.metalExtract);
	return 1;
}

int GetUnitNeutral(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const auto it = I(L)->unitExtra.find(u->id);
	lua_pushboolean(L, it != I(L)->unitExtra.end() && it->second.neutral);
	return 1;
}

// LuaSyncedRead::GetUnitBlocking: blocking, the three collidable state bits
// (solid objects, projectiles, ray segments), crushable, blockEnemyPushing,
// blockHeightChanges. The Sim keeps the solid-object bit with the blocking
// one; a unit is never crushable and always blocks enemy pushing.
int GetUnitBlocking(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const bool blocking = u->IsMobile() ? u->groundBlocking : u->blocksAsStructure;
	const bool solid = u->solidObjects;
	lua_pushboolean(L, blocking);       // physical-state blocking bit
	lua_pushboolean(L, solid);          // solid-object collidable
	lua_pushboolean(L, u->cs.projCollidable);
	lua_pushboolean(L, u->cs.rayCollidable);
	lua_pushboolean(L, 0);              // crushable
	lua_pushboolean(L, 1);              // blockEnemyPushing
	lua_pushboolean(L, u->cs.blockHeightChanges);
	return 7;
}

int GetUnitStates(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_createtable(L, 0, 9);
	SetField(L, "firestate", u->fireState);
	SetField(L, "movestate", u->moveState);
	SetFieldBool(L, "repeat", S(L).GetUnitRepeat(u->id));
	SetFieldBool(L, "cloak", false);
	SetFieldBool(L, "active", u->activated);
	SetFieldBool(L, "trajectory", false);
	SetFieldBool(L, "autoland", false);
	SetField(L, "autorepairlevel", 0);
	SetFieldBool(L, "loopbackattack", false);
	return 1;
}

void PushCommandTable(lua_State* L, Impl* impl, const Command& cmd) {
	lua_createtable(L, 0, 4);
	SetField(L, "id", cmd.id);
	SetField(L, "tag", cmd.tag);
	lua_pushliteral(L, "params");
	impl->PushCommandParams(cmd);
	lua_rawset(L, -3);
	lua_pushliteral(L, "options");
	impl->PushCommandOptions(cmd);
	lua_rawset(L, -3);
}

const std::deque<Command>* UnitQueue(lua_State* L, const Unit* u) {
	// a factory's "commands" are the orders for its units; its build queue is
	// what GetFactoryCommands answers (CFactoryCAI)
	if (u->def->isFactory) return S(L).GetFactoryRallyOrders(u->id);
	return &u->queue;
}

int PushQueue(lua_State* L, const std::deque<Command>* queue, int countArg) {
	Impl* impl = I(L);
	if (queue == nullptr) return 0;
	// count: -1 = all (a table), 0 = just the number of commands
	const int count = lua_isnumber(L, countArg) ? LuaToInt(L, countArg) : -1;
	if (count == 0) {
		lua_pushnumber(L, double(queue->size()));
		return 1;
	}
	lua_newtable(L);
	int n = 0;
	for (const Command& cmd : *queue) {
		if (count >= 0 && n >= count) break;
		PushCommandTable(L, impl, cmd);
		lua_rawseti(L, -2, ++n);
	}
	return 1;
}

int GetUnitCommands(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	return PushQueue(L, UnitQueue(L, u), 2);
}

int GetFactoryCommands(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->def->isFactory) return 0;
	return PushQueue(L, &u->queue, 2);
}

int GetUnitCommandCount(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const std::deque<Command>* q = UnitQueue(L, u);
	lua_pushnumber(L, q != nullptr ? double(q->size()) : 0.0);
	return 1;
}

int GetFactoryCommandCount(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->def->isFactory) return 0;
	lua_pushnumber(L, double(u->queue.size()));
	return 1;
}

int GetUnitCurrentCommand(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const std::deque<Command>* q = UnitQueue(L, u);
	if (q == nullptr) return 0;
	// cmdIndex: 1-based; negative counts from the end
	int index = lua_isnumber(L, 2) ? LuaToInt(L, 2) : 1;
	if (index > 0) index -= 1; else index = int(q->size()) + index;
	if (index < 0 || size_t(index) >= q->size()) return 0;
	const Command& cmd = (*q)[size_t(index)];
	lua_pushnumber(L, cmd.id);
	lua_pushnumber(L, cmd.options);
	lua_pushnumber(L, cmd.tag);
	for (int p = 0; p < cmd.numParams; p++) lua_pushnumber(L, cmd.params[p]);
	return 3 + cmd.numParams;
}

int PushBuildQueue(lua_State* L, bool canBuildOnly) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	(void)canBuildOnly;
	std::vector<std::pair<int, int>> queue;
	if (u->def->isFactory) {
		S(L).GetRealBuildQueue(u->id, queue);
	} else {
		// a builder's queued build orders, runs of the same definition counted
		for (const Command& c : u->queue) {
			if (c.id >= 0) continue;
			if (!queue.empty() && queue.back().first == -c.id) queue.back().second++;
			else queue.emplace_back(-c.id, 1);
		}
	}
	lua_newtable(L);
	int n = 0;
	for (const auto& entry : queue) {
		lua_createtable(L, 0, 1);
		lua_pushnumber(L, entry.second);
		lua_rawseti(L, -2, entry.first);
		lua_rawseti(L, -2, ++n);
	}
	return 1;
}
int GetFullBuildQueue(lua_State* L) { return PushBuildQueue(L, false); }
int GetRealBuildQueue(lua_State* L) { return PushBuildQueue(L, true); }

int GetUnitSeparation(lua_State* L) {
	const Unit* a = ParseUnit(L, 1);
	const Unit* b = ParseUnit(L, 2);
	if (a == nullptr || b == nullptr) return 0;
	Vec3 d = a->pos - b->pos;
	float dist = lua_toboolean(L, 3) ? d.Length2D() : d.Length();
	if (lua_toboolean(L, 4)) dist = std::max(0.0f, dist - a->radius - b->radius);
	lua_pushnumber(L, dist);
	return 1;
}

// LuaSyncedRead::GetUnitsIn*: quadField.GetUnitsExact over the shape's
// rectangle (quad-field order, by the units' base positions), then the shape
// test on each unit's mid position. The allegiance argument is a team number or
// ALL_UNITS (-1), MY_UNITS (-2), ALLY_UNITS (-3), ENEMY_UNITS (-4)
// (LuaUtils::ParseAllegiance). With full read access (a synced gadget outside
// CallAsTeam) a negative one means every unit. Inside CallAsTeam with a team's
// read access (Recoil's ApplyPlanarTeamError and GetFilteredUnits): only units
// that team sees, at the positions it believes (the radar error), and the
// rectangle grown by its radar error, except for its own or its allies' units.
template <typename Pred>
int UnitsWhere(lua_State* L, const char* caller, int allegianceArg, Vec3 mins, Vec3 maxs, Pred pred) {
	Sim& sim = S(L);
	const LuaHost::Impl::Access& access = HandleAccess(L);
	if (access.fullRead) {
		// LuaUtils::ParseAllegiance: nothing given = AllUnits
		const int allegiance = lua_isnumber(L, allegianceArg) ? LuaToInt(L, allegianceArg) : -1;
		std::vector<int> found, ids;
		sim.GetUnitsInRectangle(mins, maxs, found);
		for (const int id : found) {
			const Unit* u = sim.GetUnit(id);
			if (u == nullptr) continue;
			if (allegiance >= 0 && u->team != allegiance) continue;
			if (pred(*u, sim.GetUnitMidPos(id))) ids.push_back(id);
		}
		PushIds(L, ids);
		return 1;
	}
	constexpr int AllUnits = -1, MyUnits = -2, AllyUnits = -3, EnemyUnits = -4;
	int allegiance = AllUnits;
	if (lua_isnumber(L, allegianceArg)) {
		allegiance = LuaToInt(L, allegianceArg);
		if (allegiance < EnemyUnits || (allegiance >= 0 && sim.GetTeam(allegiance) == nullptr && !I(L)->TeamExists(allegiance)))
			luaL_error(L, "Bad teamID in %s (%d)", caller, allegiance);
	}
	const int readTeam = access.readTeam, readAllyTeam = access.readAllyTeam;
	// ApplyPlanarTeamError (its test as written: every allegiance but MyUnits and AllyUnits)
	if ((allegiance >= 0 && !AccessAlliedTeam(L, allegiance)) || !(allegiance == MyUnits || allegiance == AllyUnits)) {
		const float e = sim.GetAllyTeamRadarErrorSize(readAllyTeam);
		mins.x -= e; mins.z -= e;
		maxs.x += e; maxs.z += e;
	}
	std::vector<int> found, ids;
	sim.GetUnitsInRectangle(mins, maxs, found);
	for (const int id : found) {
		const Unit* u = sim.GetUnit(id);
		if (u == nullptr) continue;
		bool out = !AccessUnitVisible(L, *u);
		switch (allegiance) {
			case AllUnits: break;
			case MyUnits: out = out || u->team != readTeam; break;
			case AllyUnits: out = out || u->allyTeam != readAllyTeam; break;
			case EnemyUnits: out = out || u->allyTeam == readAllyTeam; break;
			default: out = out || u->team != allegiance; break;
		}
		if (out) continue;
		// CUnit::GetLuaErrorVector(readAllyTeam, false) = GetErrorVector(readAllyTeam)
		if (pred(*u, sim.GetUnitMidPos(id) + sim.UnitErrorVector(*u, readAllyTeam))) ids.push_back(id);
	}
	PushIds(L, ids);
	return 1;
}

int GetUnitsInCylinder(lua_State* L) {
	const float x = luaL_checknumber(L, 1), z = luaL_checknumber(L, 2), radius = luaL_checknumber(L, 3);
	const float radSqr = radius * radius;
	return UnitsWhere(L, "GetUnitsInCylinder", 4, Vec3(x - radius, 0.0f, z - radius), Vec3(x + radius, 0.0f, z + radius), [&](const Unit&, const Vec3& p) {
		return p.SqDistance2D(Vec3(x, 0.0f, z)) <= radSqr;
	});
}

int GetUnitsInSphere(lua_State* L) {
	const float x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), z = luaL_checknumber(L, 3), radius = luaL_checknumber(L, 4);
	const float radSqr = radius * radius;
	return UnitsWhere(L, "GetUnitsInSphere", 5, Vec3(x - radius, 0.0f, z - radius), Vec3(x + radius, 0.0f, z + radius), [&](const Unit&, const Vec3& p) {
		return p.SqDistance(Vec3(x, y, z)) <= radSqr;
	});
}

int GetUnitsInRectangle(lua_State* L) {
	const float xmin = luaL_checknumber(L, 1), zmin = luaL_checknumber(L, 2), xmax = luaL_checknumber(L, 3), zmax = luaL_checknumber(L, 4);
	return UnitsWhere(L, "GetUnitsInRectangle", 5, Vec3(xmin, 0.0f, zmin), Vec3(xmax, 0.0f, zmax), [&](const Unit&, const Vec3& p) {
		if ((p.x < xmin) || (p.x > xmax)) return false;
		if ((p.z < zmin) || (p.z > zmax)) return false;
		return true;
	});
}

int GetUnitsInBox(lua_State* L) {
	const float xmin = luaL_checknumber(L, 1), ymin = luaL_checknumber(L, 2), zmin = luaL_checknumber(L, 3);
	const float xmax = luaL_checknumber(L, 4), ymax = luaL_checknumber(L, 5), zmax = luaL_checknumber(L, 6);
	return UnitsWhere(L, "GetUnitsInBox", 7, Vec3(xmin, 0.0f, zmin), Vec3(xmax, 0.0f, zmax), [&](const Unit&, const Vec3& p) {
		if ((p.x < xmin) || (p.x > xmax)) return false;
		if ((p.y < ymin) || (p.y > ymax)) return false;
		if ((p.z < zmin) || (p.z > zmax)) return false;
		return true;
	});
}

// LuaSyncedCtrl::SetUnitCollisionVolumeData(unitID, scaleX, scaleY, scaleZ,
// offsetX, offsetY, offsetZ, vType, tType, pAxis): LuaUtils::ParseColVolData
int SetUnitCollisionVolumeData(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const Vec3 scales(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4)));
	const Vec3 offsets(float(luaL_checknumber(L, 5)), float(luaL_checknumber(L, 6)), float(luaL_checknumber(L, 7)));
	const int vType = luaL_checkint(L, 8), tType = luaL_checkint(L, 9), pAxis = luaL_checkint(L, 10);
	if (!S(L).SetUnitCollisionVolumeData(u->id, scales, offsets, vType, tType, pAxis)) STUB("SetUnitCollisionVolumeData(no combat state)");
	return 0;
}

// LuaSyncedCtrl::SetUnitPieceCollisionVolumeData(unitID, pieceIndex, enable,
// scales, offsets [, volumeType [, primaryAxis]]); the piece is counted from 1
// (ParseObjectLocalModelPiece), the Sim counts the model's pieces from 0
int SetUnitPieceCollisionVolumeData(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 2));
	if (piece < 0 || piece >= S(L).UnitModelPieceCount(u->id)) return luaL_argerror(L, 2, "invalid piece");
	luaL_checktype(L, 3, LUA_TBOOLEAN);
	const bool enable = lua_toboolean(L, 3);
	const Vec3 scales(float(luaL_checknumber(L, 4)), float(luaL_checknumber(L, 5)), float(luaL_checknumber(L, 6)));
	const Vec3 offsets(float(luaL_checknumber(L, 7)), float(luaL_checknumber(L, 8)), float(luaL_checknumber(L, 9)));
	const int vType = lua_isnumber(L, 10) ? LuaToInt(L, 10) : -1, pAxis = lua_isnumber(L, 11) ? LuaToInt(L, 11) : -1;
	if (!S(L).SetUnitPieceCollisionVolumeData(u->id, piece, enable, scales, offsets, vType, pAxis)) STUB("SetUnitPieceCollisionVolumeData(no combat state)");
	return 0;
}

// LuaSyncedCtrl::SetUnitMidAndAimPos(unitID, mx, my, mz [, ax, ay, az [, relative]])
int SetUnitMidAndAimPos(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) { lua_pushboolean(L, 0); return 1; }
	Sim& sim = S(L);
	const int argc = lua_gettop(L);
	const bool setRelative = lua_isboolean(L, 8) && lua_toboolean(L, 8);
	const auto vec = [&](int i) { return Vec3(float(luaL_checknumber(L, i)), float(luaL_checknumber(L, i + 1)), float(luaL_checknumber(L, i + 2))); };
	// CSolidObject::SetMidAndAimPos: world positions become unit-space offsets
	const auto toRel = [&](const Vec3& world) {
		const Vec3 d = world - u->pos;
		return Vec3(d.Dot(u->rightdir), d.Dot(u->updir), d.Dot(u->frontdir));
	};
	Vec3 mid, aim;
	if (argc >= 4) mid = setRelative ? vec(2) : toRel(vec(2)); else mid = toRel(sim.GetUnitMidPos(u->id));
	if (argc >= 7) aim = setRelative ? vec(5) : toRel(vec(5)); else aim = toRel(sim.GetUnitAimPos(u->id));
	// (the position as passed, relative or not, against the world position)
	const bool updateQuads = (argc >= 4) && !vec(2).Equals(sim.GetUnitMidPos(u->id));
	lua_pushboolean(L, sim.SetUnitMidAndAimPos(u->id, mid, aim, updateQuads));
	return 1;
}

// LuaSyncedCtrl::SpawnCEG(cegName | cegID, pos, dir, radius, damage, dmgMod)
// -> success, cegID. The effect is recorded for a client to play
// (LuaHost::TakeEffectEvents); generators are numbered as they are first
// named, as Recoil's handler numbers them on load (the numbers themselves
// are the host's own).
int SpawnCEG(lua_State* L) {
	Impl* impl = I(L);
	EffectEvent ev;
	ev.frame = impl->sim->Frame();
	ev.pos = Vec3(float(luaL_optnumber(L, 2, 0.0f)), float(luaL_optnumber(L, 3, 0.0f)), float(luaL_optnumber(L, 4, 0.0f)));
	ev.dir = Vec3(float(luaL_optnumber(L, 5, 0.0f)), float(luaL_optnumber(L, 6, 0.0f)), float(luaL_optnumber(L, 7, 0.0f)));
	ev.radius = float(luaL_optnumber(L, 8, 0.0f));
	ev.damage = float(luaL_optnumber(L, 9, 0.0f));
	int cegID = -1;
	if (lua_type(L, 1) == LUA_TSTRING) {
		ev.name = lua_tostring(L, 1);
		auto it = impl->cegIds.find(ev.name);
		if (it == impl->cegIds.end()) it = impl->cegIds.emplace(ev.name, int(impl->cegIds.size())).first;
		cegID = it->second;
	} else {
		cegID = luaL_checkint(L, 1);
		for (const auto& kv : impl->cegIds) if (kv.second == cegID) ev.name = kv.first;
	}
	const bool known = !ev.name.empty();
	if (known) {
		if (impl->effectEvents.size() >= 8192) impl->effectEvents.erase(impl->effectEvents.begin(), impl->effectEvents.begin() + 4096);
		impl->effectEvents.push_back(ev);
	}
	lua_pushboolean(L, known);
	lua_pushnumber(L, cegID);
	return 2;
}

// LuaSyncedCtrl::TransferTeamMaxUnits(fromTeam, toTeam, amount) -> success
// (CTeamHandler::TransferTeamMaxUnits)
int TransferTeamMaxUnits(lua_State* L) {
	Impl* impl = I(L);
	Sim& sim = S(L);
	const int fromTeamID = luaL_checkint(L, 1), newTeamID = luaL_checkint(L, 2);
	impl->SyncTeams();
	if (!impl->TeamExists(fromTeamID) || !impl->TeamExists(newTeamID)) return 0;
	const Team* from = sim.GetTeam(fromTeamID);
	const Team* to = sim.GetTeam(newTeamID);
	if (from == nullptr || to == nullptr) return 0;
	const int transferAmnt = luaL_checkint(L, 3);
	int numUnits = 0;                           // CTeam::numUnits
	for (const int id : sim.ActiveUnits()) numUnits += int(sim.GetUnit(id)->team == fromTeamID);
	bool success = true;
	if (transferAmnt < 0) success = false;
	else if (transferAmnt > from->maxUnits) success = false;
	else if (from->maxUnits - transferAmnt < numUnits) success = false;
	if (success && fromTeamID != newTeamID) {
		const int fromMax = from->maxUnits, toMax = to->maxUnits;
		sim.SetTeamMaxUnits(fromTeamID, fromMax - transferAmnt);
		sim.SetTeamMaxUnits(newTeamID, toMax + transferAmnt);
	}
	lua_pushboolean(L, success);
	return 1;
}

int SetUnitRadiusAndHeight(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) { lua_pushboolean(L, 0); return 1; }
	const float radius = lua_isnumber(L, 2) ? LuaToFloat(L, 2) : u->radius;
	const float height = lua_isnumber(L, 3) ? LuaToFloat(L, 3) : u->cs.height;
	lua_pushboolean(L, S(L).SetUnitRadiusAndHeight(u->id, radius, height));
	return 1;
}

// LuaSyncedRead::GetUnitNearestEnemy(unitID, range = 1e9, useLOS = true,
// sphereDistTest = false, checkSightDist = false). A synced state reads
// everything, so useLOS = false is the search without a visibility test
// (CGameHelper::GetClosestEnemyUnitNoLosTest). With useLOS the engine only
// takes enemies the unit's ally team has in sight or on radar; the Sim has no
// line of sight yet, so every enemy counts as seen (a counted stub whenever
// that answers a unit).
int GetUnitNearestEnemy(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	// (testLOS = !fullRead || wantLOS: inside CallAsTeam the LOS test always applies)
	const bool wantLOS = !lua_isboolean(L, 3) || lua_toboolean(L, 3) || !HandleAccess(L).fullRead;
	const float range = lua_isnumber(L, 2) ? LuaToFloat(L, 2) : 1.0e9f;
	const bool sphereDistTest = !wantLOS && lua_isboolean(L, 4) && lua_toboolean(L, 4);
	const bool checkSightDist = !wantLOS && lua_isboolean(L, 5) && lua_toboolean(L, 5);
	const int target = S(L).GetClosestEnemyUnitNoLosTest(u->id, u->pos, range, u->allyTeam, sphereDistTest, checkSightDist, wantLOS);
	if (target < 0) return 0;
	lua_pushnumber(L, target);
	return 1;
}

// UPSTREAM-SYNC (Recoil 2026.09.03, 2f6e18a3d): LuaSyncedRead::GetClosestEnemyUnit(x,
// y, z [, range = 1e9 [, allyTeam [, useLOS = true [, sphereDistTest [, checkSightDist]]]]])
// -> unitID. With full read the ally team is the fifth argument; inside CallAsTeam it
// is the read ally team, and the LOS test always applies. (Offered from 2026.09.03:
// LuaHost::Impl::ApplyEngineVersionNames.)
int GetClosestEnemyUnit(lua_State* L) {
	const Vec3 pos(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)));
	const float range = float(luaL_optnumber(L, 4, 1.0e9f));
	const LuaHost::Impl::Access& access = HandleAccess(L);
	const int allyTeamID = access.fullRead ? luaL_checkint(L, 5) : access.readAllyTeam;
	// teamHandler.IsValidAllyTeam
	Impl* impl = I(L);
	impl->SyncTeams();
	bool valid = false;
	for (const auto& kv : impl->teams) valid = valid || (kv.second.allyTeam == allyTeamID && allyTeamID >= 0);
	if (!valid) return 0;
	const bool wantLOS = lua_isnoneornil(L, 6) ? true : lua_toboolean(L, 6) != 0;   // (luaL_optboolean)
	const bool testLOS = wantLOS || !access.fullRead;
	const bool sphereDistTest = !lua_isnoneornil(L, 7) && lua_toboolean(L, 7) != 0;
	const bool checkSightDist = !lua_isnoneornil(L, 8) && lua_toboolean(L, 8) != 0;
	const int target = testLOS
		? S(L).GetClosestEnemyUnitNoLosTest(-1, pos, range, allyTeamID, false, false, true)
		: S(L).GetClosestEnemyUnitNoLosTest(-1, pos, range, allyTeamID, sphereDistTest, checkSightDist, false);
	if (target < 0) return 0;
	lua_pushnumber(L, target);
	return 1;
}

// UPSTREAM-SYNC (Recoil 2026.11.06, dd84b56a4): LuaSyncedRead::GetUnitMaxWantedSpeed(unitID)
// -> the move type's maxWantedSpeed in elmos a second
int GetUnitMaxWantedSpeed(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !AccessAlliedAllyTeam(L, u->allyTeam)) return 0;   // (ParseAllyUnit)
	lua_pushnumber(L, u->mover.maxWantedSpeed * float(GAME_SPEED));
	return 1;
}

// UPSTREAM-SYNC (Recoil 2026.09.03, 092cb0a04): LuaSyncedRead's TraceRayImpl:
// {{distance, objectID, "unit"|"feature"}, ...} nearest first; units the reader has
// in sight (LuaUtils::IsUnitInLos) and features it sees
int TraceRayObjectsTable(lua_State* L, const Vec3& pos, const Vec3& dir, float maxLen, const char* type) {
	const std::string t = type;
	if (t != "unit" && t != "feature" && t != "both")
		return luaL_error(L, "invalid type '%s', expected 'unit', 'feature', or 'both'", type);
	std::vector<Sim::RayObjectHit> hits;
	const auto& access = HandleAccess(L);
	S(L).TraceRayObjects(pos, dir, maxLen, t == "unit" || t == "both", t == "feature" || t == "both",
		[L](const Unit& u) { return AccessUnitInLos(L, u); },
		[&access](const Feature&) { return access.fullRead || access.readAllyTeam >= 0; },
		hits);
	lua_createtable(L, int(hits.size()), 0);
	int num = 0;
	for (const Sim::RayObjectHit& h : hits) {
		lua_createtable(L, 3, 0);
		lua_pushnumber(L, h.length);
		lua_rawseti(L, -2, 1);
		lua_pushnumber(L, h.id);
		lua_rawseti(L, -2, 2);
		lua_pushstring(L, h.feature ? "feature" : "unit");
		lua_rawseti(L, -2, 3);
		lua_rawseti(L, -2, ++num);
	}
	return 1;
}

// Spring.TraceRayInDirection(x, y, z, dx, dy, dz [, maxLength = 999999], type)
// (luaL_checkfloat: a plain float cast, NaN allowed)
int TraceRayInDirection(lua_State* L) {
	const Vec3 pos(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)));
	const Vec3 dir(float(luaL_checknumber(L, 4)), float(luaL_checknumber(L, 5)), float(luaL_checknumber(L, 6)));
	const float maxLen = float(luaL_optnumber(L, 7, 999999.0f));
	return TraceRayObjectsTable(L, pos, dir, maxLen, luaL_checkstring(L, 8));
}

// Spring.TraceRayBetweenPositions(x1, y1, z1, x2, y2, z2, type): float3::GetNormalized
// (LengthNormalize: divided by the length when it is above 1e-12, else as it is)
int TraceRayBetweenPositions(lua_State* L) {
	const Vec3 start(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)));
	const Vec3 end(float(luaL_checknumber(L, 4)), float(luaL_checknumber(L, 5)), float(luaL_checknumber(L, 6)));
	Vec3 dir = end - start;
	const float length = dir.Length();
	if (length > 1e-12f) dir = dir * (1.0f / length);
	return TraceRayObjectsTable(L, start, dir, length, luaL_checkstring(L, 7));
}

// LuaSyncedRead::TestBuildOrder(unitDefID, x, y, z, facing) -> 0 blocked,
// 1 occupied (a mobile unit in the way), 2 open or reclaimable [, featureID]
int TestBuildOrder(lua_State* L) {
	const int unitDefID = luaL_checkint(L, 1);
	Sim& sim = S(L);
	if (unitDefID < 0 || size_t(unitDefID) >= sim.Defs().unitDefs.size()) {
		lua_pushnumber(L, 0);
		return 1;
	}
	// LuaUtils::ParseFacing: a number (mod 4) or a name
	int facing = 0;
	if (lua_isnumber(L, 5)) {
		facing = std::max(0, std::min(3, LuaToInt(L, 5)));
	} else if (lua_isstring(L, 5)) {
		const char c = lua_tostring(L, 5)[0];
		facing = (c == 's' || c == 'S') ? 0 : (c == 'e' || c == 'E') ? 1 : (c == 'n' || c == 'N') ? 2 : (c == 'w' || c == 'W') ? 3 : 0;
	}
	const float x = luaL_checknumber(L, 2);
	(void)luaL_checknumber(L, 3);               // (y: Pos2BuildPos works the height out itself)
	const float z = luaL_checknumber(L, 4);
	const Vec3 pos = sim.Pos2BuildPos(unitDefID, x, z, facing);
	int featureId = -1;
	int retval = int(sim.TestUnitBuildSquare(unitDefID, pos, facing, &featureId, !I(L)->inUnsynced));
	// the output of TestUnitBuildSquare was changed after this API function was
	// written: BUILDSQUARE_OPEN (3) is answered as BUILDSQUARE_RECLAIMABLE (2)
	if (retval == 3) retval = 2;
	lua_pushnumber(L, retval);
	if (featureId < 0) return 1;
	lua_pushnumber(L, featureId);
	return 2;
}

// ---------------------------------------------------------------------------
// units: control

int SetUnitNoSelect(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	I(L)->unitExtra[u->id].noSelect = lua_toboolean(L, 2);
	return 0;
}

int SetUnitNeutral(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	I(L)->unitExtra[u->id].neutral = lua_toboolean(L, 2);
	// (the Sim's weapons read it: CUnit::IsNeutral)
	S(L).SetUnitNeutral(u->id, lua_toboolean(L, 2));
	return 0;
}

// Spring.SetUnitBlocking(unitID, isBlocking, isSolidObjectCollidable, ...):
// the Sim has the one bit, whether the unit is on the blocking map (which
// also decides collisions, CMoveMath::IsNonBlocking)
// LuaSyncedCtrl::SetUnitBlocking(unitID, isBlocking, isSolidObjectCollidable,
// isProjectileCollidable, isRaySegmentCollidable, crushable,
// blockEnemyPushing, blockHeightChanges) -> isBlocking (SetSolidObjectBlocking)
int SetUnitBlocking(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	Sim& sim = S(L);
	const int id = u->id;
	// CSTATE_BIT_SOLIDOBJECTS, then the physical state's blocking bit (in this
	// order, so that it can be undone)
	if (lua_isboolean(L, 3)) sim.SetUnitSolid(id, lua_toboolean(L, 3));
	if (lua_isboolean(L, 2)) sim.SetUnitBlocking(id, lua_toboolean(L, 2));
	const bool proj = lua_isboolean(L, 4) ? lua_toboolean(L, 4) : u->cs.projCollidable;
	const bool rays = lua_isboolean(L, 5) ? lua_toboolean(L, 5) : u->cs.rayCollidable;
	sim.SetUnitCollidable(id, proj, rays);
	// (crushable, blockEnemyPushing: nothing in the Sim reads them for units)
	if (lua_isboolean(L, 8)) sim.SetUnitBlockHeightChanges(id, lua_toboolean(L, 8));
	u = sim.GetUnit(id);
	lua_pushboolean(L, u->IsMobile() ? u->groundBlocking : u->blocksAsStructure);
	return 1;
}

int SetUnitCOBValue(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int val = luaL_checkint(L, 2);
	const int param = lua_isboolean(L, 3) ? int(lua_toboolean(L, 3)) : ToInt(luaL_optnumber(L, 3, 0));
	CUnitScript* script = S(L).UnitScript(u->id);
	if (script != nullptr) {
		script->SetUnitVal(val, param);
	} else if (val == 18 /* COB.YARD_OPEN */) {
		// (a Sim without unit scripts: the one value gadgets set on structures)
		if (param != 0) S(L).OpenBlockingYard(u->id); else S(L).CloseBlockingYard(u->id);
	} else {
		STUB("SetUnitCOBValue(no script)");
	}
	return 0;
}

int GetUnitCOBValue(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	CUnitScript* script = S(L).UnitScript(u->id);
	if (script == nullptr) return 0;
	int arg = 2;
	// an optional leading boolean asks for the two packed halves
	bool splitData = false;
	if (lua_isboolean(L, arg)) { splitData = lua_toboolean(L, arg); arg++; }
	const int val = luaL_checkint(L, arg);
	int p[4] = {0, 0, 0, 0};
	for (int i = 0; i < 4; i++) p[i] = ToInt(luaL_optnumber(L, arg + 1 + i, 0));
	const int result = script->GetUnitVal(val, p[0], p[1], p[2], p[3]);
	if (!splitData) {
		lua_pushnumber(L, result);
		return 1;
	}
	lua_pushnumber(L, result >> 16);
	lua_pushnumber(L, result & 0xFFFF);
	return 2;
}

int AddUnitResource(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !lua_isstring(L, 2)) return 0;
	S(L).AddUnitResource(u->id, lua_tostring(L, 2), std::max(0.0f, float(luaL_checknumber(L, 3))));
	return 0;
}

int UseUnitResource(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	if (lua_isstring(L, 2)) {
		lua_pushboolean(L, S(L).UseUnitResource(u->id, lua_tostring(L, 2), std::max(0.0f, float(luaL_checknumber(L, 3)))));
		return 1;
	}
	if (lua_istable(L, 2)) {
		float metal = 0.0f, energy = 0.0f;
		for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
			if (!lua_isstring(L, -2) || !lua_isnumber(L, -1)) continue;
			const std::string key = lua_tostring(L, -2);
			const float value = std::max(0.0f, LuaToFloat(L, -1));
			if (key == "metal" || key == "m") metal = value;
			else if (key == "energy" || key == "e") energy = value;
		}
		const Team* t = S(L).GetTeam(u->team);
		if (t != nullptr && t->res.metal >= metal && t->res.energy >= energy) {
			S(L).UseUnitResource(u->id, "m", metal);
			S(L).UseUnitResource(u->id, "e", energy);
			lua_pushboolean(L, 1);
		} else {
			lua_pushboolean(L, 0);
		}
		return 1;
	}
	return 0;
}

int SetUnitResourcing(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	if (lua_isstring(L, 2)) {
		S(L).SetUnitResourcing(u->id, lua_tostring(L, 2), float(luaL_checknumber(L, 3)));
	} else if (lua_istable(L, 2)) {
		for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
			if (!lua_isstring(L, -2) || !lua_isnumber(L, -1)) continue;
			S(L).SetUnitResourcing(u->id, lua_tostring(L, -2), LuaToFloat(L, -1));
		}
	}
	return 0;
}

// Spring.DestroyUnit(unitID, selfd, reclaimed, attackerID, cleanupImmediately)
int DestroyUnit(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const bool selfd = lua_toboolean(L, 2);
	const bool reclaimed = lua_toboolean(L, 3);
	if (lua_toboolean(L, 5)) {
		S(L).DestroyUnit(u->id);
	} else {
		// CUnit::ForcedKillUnit(attacker, selfDestr, reclaimed, -DAMAGE_KILLED_LUA)
		const Unit* attacker = lua_isnoneornil(L, 4) ? nullptr : ParseUnit(L, 4);
		S(L).KillUnitBy(u->id, attacker != nullptr ? attacker->id : -1, selfd, reclaimed, -DAMAGE_KILLED_LUA, true);
	}
	return 0;
}

// Spring.CreateUnit(defName | defID, x, y, z, facing, teamID, build, flattenGround, unitID, builderID)
int CreateUnit(lua_State* L) {
	Impl* impl = I(L);
	Sim& sim = *impl->sim;
	const UnitDef* def = nullptr;
	if (lua_type(L, 1) == LUA_TNUMBER) {
		def = sim.Defs().Find(LuaToInt(L, 1));
	} else if (lua_isstring(L, 1)) {
		def = sim.Defs().FindByName(lua_tostring(L, 1));
	}
	if (def == nullptr) return 0;
	const float x = luaL_checknumber(L, 2);
	const float z = luaL_checknumber(L, 4);
	const float y = luaL_checknumber(L, 3);
	// LuaUtils::ParseFacing
	int facing = 0;
	if (lua_type(L, 5) == LUA_TNUMBER) {
		facing = std::max(0, std::min(3, LuaToInt(L, 5)));
	} else if (lua_isstring(L, 5)) {
		const char c = lua_tostring(L, 5)[0];
		facing = (c == 's' || c == 'S') ? 0 : (c == 'e' || c == 'E') ? 1 : (c == 'n' || c == 'N') ? 2 : (c == 'w' || c == 'W') ? 3 : 0;
	}
	const int team = luaL_optint(L, 6, 0);
	const bool beingBuilt = lua_toboolean(L, 7);
	const bool flatten = lua_isnoneornil(L, 8) ? true : lua_toboolean(L, 8);
	const int unitId = lua_isnumber(L, 9) ? LuaToInt(L, 9) : -1;
	const int builderId = lua_isnumber(L, 10) ? LuaToInt(L, 10) : -1;

	if (!sim.CanBuildUnit(def->id, team)) return 0;   // unit limit reached
	if (impl->inCreateUnit >= 16) return luaL_error(L, "[CreateUnit()]: recursion is not permitted, max depth: 16");
	impl->inCreateUnit++;
	int id = -1;
	if (beingBuilt) {
		id = sim.CreateNanoframe(def->id, team, sim.Pos2BuildPos(def->id, x, z, facing), facing, builderId);
	} else {
		// GetHeadingFromFacing
		static const int16_t kHeadings[4] = {0, 16384, 32767, -16384};
		id = sim.CreateUnitAt(def->id, team, Vec3(x, y, z), kHeadings[facing], nullptr, unitId);
		if (id >= 0 && flatten && def->speed == 0.0f) sim.FlattenGround(id);
	}
	impl->inCreateUnit--;
	if (id < 0) return 0;
	lua_pushnumber(L, id);
	return 1;
}

// Spring.CallCOBScript(unitID, funcName | funcID, retArgs, ...)
int CallCOBScript(lua_State* L) {
	const int numArgs = lua_gettop(L);
	if (numArgs < 3) return luaL_error(L, "[CallCOBScript] too few arguments");
	if (numArgs > MAX_COB_ARGS) return luaL_error(L, "[CallCOBScript] too many arguments");
	if (!lua_isnumber(L, 1)) return luaL_error(L, "[CallCOBScript] unitID not a number");
	if (!lua_isnumber(L, 3)) return luaL_error(L, "[CallCOBScript] retval-count not a number");
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	CUnitScript* script = S(L).UnitScript(u->id);
	if (script == nullptr && !S(L).Scripts().HasLibrary()) {
		// (a Sim that was given no unit scripts at all: nothing to call)
		STUB("CallCOBScript(no script library)");
		return 0;
	}
	if (script == nullptr || !script->IsCob()) return luaL_error(L, "[CallCOBScript] unit is not running a COB script");
	CobInstance* cob = static_cast<CobInstance*>(script);
	// ParseCobArgs: numbers, or {x, z} pairs packed into one
	CobArgs cobArgs;
	cobArgs.fill(0);
	for (int a = 4; a <= numArgs; a++) {
		if (lua_isnumber(L, a)) {
			cobArgs[size_t(1 + (cobArgs[0]++))] = LuaToInt(L, a);
			continue;
		}
		if (lua_istable(L, a)) {
			lua_rawgeti(L, a, 1);
			lua_rawgeti(L, a, 2);
			if (lua_isnumber(L, -2) && lua_isnumber(L, -1)) {
				const int x = LuaToInt(L, -2), z = LuaToInt(L, -1);
				cobArgs[size_t(1 + (cobArgs[0]++))] = ((x << 16) | (z & 0xffff));   // PACKXZ
			} else {
				cobArgs[size_t(1 + (cobArgs[0]++))] = 0;
			}
			lua_pop(L, 2);
			continue;
		}
		if (lua_isboolean(L, a)) {
			cobArgs[size_t(1 + (cobArgs[0]++))] = int(lua_toboolean(L, a));
			continue;
		}
		cobArgs[size_t(1 + (cobArgs[0]++))] = 0;
	}
	const int numRetVals = std::min(LuaToInt(L, 3), std::min(MAX_LUA_COB_ARGS, cobArgs[0]));
	int retCode = 0;
	if (lua_type(L, 2) == LUA_TNUMBER) {
		retCode = cob->RawCall(LuaToInt(L, 2), cobArgs);
	} else if (lua_type(L, 2) == LUA_TSTRING) {
		retCode = cob->Call(lua_tostring(L, 2), cobArgs);
	} else {
		return luaL_error(L, "[CallCOBScript] bad function id or name");
	}
	lua_settop(L, 0);
	lua_pushnumber(L, retCode);
	for (int i = 0; i < numRetVals; i++) lua_pushnumber(L, cobArgs[size_t(i)]);
	return 1 + numRetVals;
}

int GetCOBScriptID(lua_State* L) {
	if (lua_gettop(L) < 2 || !lua_isnumber(L, 1) || !lua_isstring(L, 2)) return luaL_error(L, "[GetCOBScriptID] incorrect arguments");
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	CUnitScript* script = S(L).UnitScript(u->id);
	if (script == nullptr || !script->IsCob()) return 0;
	const int funcID = static_cast<CobInstance*>(script)->GetFunctionId(lua_tostring(L, 2));
	if (funcID < 0) return 0;
	lua_pushnumber(L, funcID);
	return 1;
}

// The unit's model pieces, in LocalModel order (the script library's piece
// trees). Nothing without a script library: the Sim then has no models.
const ModelDef* ModelOf(lua_State* L, int index) {
	const Unit* u = ParseUnit(L, index);
	if (u == nullptr) return nullptr;
	ScriptLibrary* library = S(L).Scripts().Library();
	if (library == nullptr) {
		STUB("GetUnitPieceMap/List(no script library)");
		return nullptr;
	}
	return library->FindModel(u->def->modelName);
}

// Spring.GetUnitPieceMap(unitID): {pieceName = index}
int GetUnitPieceMap(lua_State* L) {
	const ModelDef* model = ModelOf(L, 1);
	if (model == nullptr) return 0;
	lua_createtable(L, 0, int(model->pieces.size()));
	for (size_t i = 0; i < model->pieces.size(); i++) {
		lua_pushlstring(L, model->pieces[i].name.data(), model->pieces[i].name.size());
		lua_pushnumber(L, double(i + 1));
		lua_rawset(L, -3);
	}
	return 1;
}

// Spring.GetUnitPieceList(unitID): {pieceName, ...}
int GetUnitPieceList(lua_State* L) {
	const ModelDef* model = ModelOf(L, 1);
	if (model == nullptr) return 0;
	lua_createtable(L, int(model->pieces.size()), 0);
	for (size_t i = 0; i < model->pieces.size(); i++) {
		lua_pushlstring(L, model->pieces[i].name.data(), model->pieces[i].name.size());
		lua_rawseti(L, -2, int(i + 1));
	}
	return 1;
}

// ---- Spring.MoveCtrl (LuaSyncedMoveCtrl): what CScriptMoveType the Sim has ----

int MoveCtrlEnable(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u != nullptr) S(L).SetUnitMoveCtrl(u->id, true);
	return 0;
}
int MoveCtrlDisable(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u != nullptr) S(L).SetUnitMoveCtrl(u->id, false);
	return 0;
}
int MoveCtrlIsEnabled(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushboolean(L, u->scriptMoveCtrl);
	return 1;
}
int MoveCtrlSetVelocity(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->scriptMoveCtrl) return 0;
	S(L).SetUnitMoveCtrlVelocity(u->id, Vec3(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4))));
	return 0;
}

int SetFeaturePosition(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	S(L).SetFeaturePosition(f->id, Vec3(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4))));
	return 0;
}

// ---------------------------------------------------------------------------
// orders

// LuaUtils' ParseCommandOptions: a number, {"shift", ...} or {shift = true}
void ParseCommandOptions(lua_State* L, Command& cmd, const char* caller, int index) {
	if (lua_isnumber(L, index)) {
		cmd.options = uint8_t(LuaToInt(L, index));
		return;
	}
	if (lua_isnoneornil(L, index)) return;
	if (!lua_istable(L, index)) {
		luaL_error(L, "%s(): bad options-argument type", caller);
		return;
	}
	for (lua_pushnil(L); lua_next(L, index) != 0; lua_pop(L, 1)) {
		const char* name = nullptr;
		if (lua_type(L, -2) == LUA_TSTRING) {
			if (!lua_isboolean(L, -1) || !lua_toboolean(L, -1)) continue;
			name = lua_tostring(L, -2);
		} else if (lua_type(L, -2) == LUA_TNUMBER && lua_type(L, -1) == LUA_TSTRING) {
			name = lua_tostring(L, -1);
		}
		if (name == nullptr) continue;
		if (std::strcmp(name, "right") == 0) cmd.options |= OPT_RIGHT;
		else if (std::strcmp(name, "alt") == 0) cmd.options |= OPT_ALT;
		else if (std::strcmp(name, "ctrl") == 0) cmd.options |= OPT_CONTROL;
		else if (std::strcmp(name, "shift") == 0) cmd.options |= OPT_SHIFT;
		else if (std::strcmp(name, "meta") == 0) cmd.options |= OPT_META;
	}
}

// The parameters of an order: a number, a table or nothing. A table is walked
// with lua_next: one that Lua filled in places other keys left behind is not in
// index order.
void ParseCommandParams(lua_State* L, Command& cmd, const char* caller, int index) {
	if (lua_isnumber(L, index)) {
		cmd.PushParam(LuaToFloat(L, index));
	} else if (lua_istable(L, index)) {
		for (lua_pushnil(L); lua_next(L, index) != 0; lua_pop(L, 1)) {
			if (lua_type(L, -2) != LUA_TNUMBER) continue;   // avoid 'n'
			if (!lua_isnumber(L, -1)) luaL_error(L, "%s(): bad param table entry", caller);
			cmd.PushParam(LuaToFloat(L, -1));
		}
	} else if (!lua_isnoneornil(L, index)) {
		luaL_error(L, "%s(): bad param (expected table, number or nil)", caller);
	}
}

void ParseCommandTimeOut(lua_State* L, Command& cmd, int index) {
	if (lua_isnumber(L, index)) cmd.timeOut = LuaToInt(L, index);
}

// LuaUtils::ParseCommand: id, params, options, timeout as arguments
Command ParseCommand(lua_State* L, const char* caller, int idIndex) {
	if (!lua_isnumber(L, idIndex)) luaL_error(L, "%s(): bad command ID", caller);
	Command cmd;
	cmd.id = LuaToInt(L, idIndex);
	ParseCommandParams(L, cmd, caller, idIndex + 1);
	ParseCommandOptions(L, cmd, caller, idIndex + 2);
	ParseCommandTimeOut(L, cmd, idIndex + 3);
	return cmd;
}

// LuaUtils::ParseCommandArray: a table of {id, params, options, timeout}
std::vector<Command> ParseCommandArray(lua_State* L, const char* caller, int index) {
	std::vector<Command> commands;
	if (!lua_istable(L, index)) luaL_error(L, "%s(): error parsing command array", caller);
	for (lua_pushnil(L); lua_next(L, index) != 0; lua_pop(L, 1)) {
		if (!lua_istable(L, -1)) continue;
		const int entry = lua_gettop(L);
		lua_rawgeti(L, entry, 1);
		if (!lua_isnumber(L, -1)) luaL_error(L, "%s(): bad command ID", caller);
		Command cmd;
		cmd.id = LuaToInt(L, -1);
		lua_rawgeti(L, entry, 2);
		ParseCommandParams(L, cmd, caller, lua_gettop(L));
		lua_rawgeti(L, entry, 3);
		ParseCommandOptions(L, cmd, caller, lua_gettop(L));
		lua_rawgeti(L, entry, 4);
		ParseCommandTimeOut(L, cmd, lua_gettop(L));
		lua_settop(L, entry);
		commands.push_back(cmd);
	}
	return commands;
}

// ParseUnitArray (the values) / ParseUnitMap (the keys), in table order; ids
// of no unit are passed over
std::vector<int> ParseUnitIds(lua_State* L, const char* caller, int index, bool keys) {
	std::vector<int> ids;
	if (!lua_istable(L, index)) luaL_error(L, "%s(): error parsing unit %s", caller, keys ? "map" : "array");
	for (lua_pushnil(L); lua_next(L, index) != 0; lua_pop(L, 1)) {
		if (lua_type(L, -2) != LUA_TNUMBER || (!keys && !lua_isnumber(L, -1))) continue;
		const int id = LuaToInt(L, keys ? -2 : -1);
		if (S(L).GetUnit(id) != nullptr) ids.push_back(id);
	}
	return ids;
}

// MAX_CMD_RECURSION_DEPTH
struct OrderDepth {
	OrderDepth(lua_State* L, const char* caller) : impl(I(L)) {
		if (impl->inGiveOrder >= 16) luaL_error(L, "[%s] recursion not permitted, max depth: %d", caller, 16);
		impl->inGiveOrder++;
	}
	~OrderDepth() { impl->inGiveOrder--; }
	OrderDepth(const OrderDepth&) = delete;
	OrderDepth& operator=(const OrderDepth&) = delete;
	Impl* impl;
};

// What the orders functions answer is whether (how many) units were ordered,
// not whether they took the order.
const Unit* OrderedUnit(lua_State* L, const char* caller) {
	if (!lua_isnumber(L, 1)) luaL_error(L, "[%s] unitID not a number", caller);
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) luaL_error(L, "[%s] invalid unitID", caller);
	return u;
}

int GiveOrderToUnit(lua_State* L) {
	const Unit* u = OrderedUnit(L, "GiveOrderToUnit");
	const Command cmd = ParseCommand(L, "GiveOrderToUnit", 2);
	const OrderDepth depth(L, "GiveOrderToUnit");
	S(L).GiveOrder(u->id, cmd);
	lua_pushboolean(L, 1);
	return 1;
}

int GiveOrders(lua_State* L, const char* caller, bool keys, bool array) {
	const std::vector<int> ids = ParseUnitIds(L, caller, 1, keys);
	if (ids.empty() && !array) { lua_pushnumber(L, 0); return 1; }
	const std::vector<Command> commands = array ? ParseCommandArray(L, caller, 2) : std::vector<Command>{ParseCommand(L, caller, 2)};
	if (ids.empty() || commands.empty()) { lua_pushnumber(L, 0); return 1; }
	const bool pairwise = array && !keys && lua_isboolean(L, 3) && lua_toboolean(L, 3);
	const OrderDepth depth(L, caller);
	const size_t n = pairwise ? std::min(ids.size(), commands.size()) : ids.size();
	for (size_t i = 0; i < n; i++) {
		if (pairwise) { S(L).GiveOrder(ids[i], commands[i]); continue; }
		for (const Command& c : commands) S(L).GiveOrder(ids[i], c);
	}
	lua_pushnumber(L, lua_Number(n));
	return 1;
}

int GiveOrderToUnitArray(lua_State* L) { return GiveOrders(L, "GiveOrderToUnitArray", false, false); }
int GiveOrderToUnitMap(lua_State* L) { return GiveOrders(L, "GiveOrderToUnitMap", true, false); }
int GiveOrderArrayToUnitArray(lua_State* L) { return GiveOrders(L, "GiveOrderArrayToUnitArray", false, true); }
int GiveOrderArrayToUnitMap(lua_State* L) { return GiveOrders(L, "GiveOrderArrayToUnitMap", true, true); }

int GiveOrderArrayToUnit(lua_State* L) {
	const Unit* u = OrderedUnit(L, "GiveOrderArrayToUnit");
	const int id = u->id;
	const std::vector<Command> commands = ParseCommandArray(L, "GiveOrderArrayToUnit", 2);
	if (commands.empty()) { lua_pushboolean(L, 0); return 1; }
	const OrderDepth depth(L, "GiveOrderArrayToUnit");
	for (const Command& c : commands) S(L).GiveOrder(id, c);
	lua_pushboolean(L, 1);
	return 1;
}

// ---------------------------------------------------------------------------
// command descriptions (CCommandAI::possibleCommands, as data)

// The ids of the commands Recoil's CAI constructors give a unit, in their
// order (CCommandAI, CMobileCAI, CBuilderCAI, CFactoryCAI). Names, types and
// tooltips are the UI's business; gadgets look entries up by id, edit them and
// add their own.
void BuildCmdDescs(Impl& host, const Unit& u, UnitExtra& extra) {
	if (extra.hasCmdDescs) return;
	extra.hasCmdDescs = true;
	++host.cmdDescsRevision;
	std::vector<CmdDesc>& list = extra.cmdDescs;
	list.reserve(40);
	const UnitDef& d = *u.def;
	const auto add = [&list](int id, int type, const char* name, bool queueing = true) {
		CmdDesc c;
		c.id = id;
		c.type = type;
		c.name = name;
		c.action = name;
		c.queueing = queueing;
		list.push_back(std::move(c));
	};
	const bool mobile = (u.moveDef != nullptr);
	const bool builder = d.isBuilder && !d.isFactory;
	add(0, 0, "Stop");
	if (d.numWeapons > 0 && d.canAttack) add(20, 13, "Attack");
	add(5, 0, "Wait");
	add(6, 23, "TimeWait");
	add(7, 22, "DeathWait");
	add(8, 23, "SquadWait");
	add(9, 0, "GatherWait");
	if (u.cs.def == nullptr || u.cs.def->canSelfD) add(65, 0, "SelfD");   // UnitDef::canSelfD
	if (d.numWeapons > 0 && d.canFireControl) add(45, 5, "Fire state", false);
	if (mobile || d.isBuilder) add(50, 5, "Move state", false);
	if (d.canRepeat) add(115, 5, "Repeat", false);
	if (d.onoffable) add(85, 5, "Active state", false);
	// (from UnitDefs: a match without sensor definitions has cloaking units too)
	if (!host.cloakDefsRead) {
		host.cloakDefsRead = true;
		for (const Json& def : host.defsJson[0].array) {
			if (def.Bool("canCloak", false)) host.cloakDefs.insert(def.Int("id", -1));
		}
	}
	if (host.cloakDefs.count(d.id) != 0) add(95, 5, "Cloak state", false);
	if (mobile || d.isFactory) {
		add(10, 14, "Move");
		if (d.canPatrol) add(15, 10, "Patrol");
		if (d.canFight) add(16, 14, "Fight");
		if (d.canGuard) add(25, 12, "Guard");
	}
	if (builder) {
		if (d.canRepair) add(40, 16, "Repair");
		if (d.canReclaim) add(90, 19, "Reclaim");
		if (d.canRestore) add(110, 11, "Restore");
		if (d.canResurrect) add(125, 19, "Resurrect");
		if (d.canCapture) add(130, 16, "Capture");
	}
	if (d.isBuilder) {
		for (int option : d.buildOptions) add(-option, d.isFactory ? 0 : 20, "build");
	}
}

std::vector<CmdDesc>* CmdDescsOf(lua_State* L, int index) {
	const Unit* u = ParseUnit(L, index);
	if (u == nullptr) return nullptr;
	UnitExtra& extra = I(L)->unitExtra[u->id];
	BuildCmdDescs(*I(L), *u, extra);
	return &extra.cmdDescs;
}

void PushCmdDesc(lua_State* L, const CmdDesc& d) {
	lua_createtable(L, 0, 13);
	SetField(L, "id", d.id);
	SetField(L, "type", d.type);
	const auto str = [L](const char* name, const std::string& v) {
		lua_pushstring(L, name);
		lua_pushlstring(L, v.data(), v.size());
		lua_rawset(L, -3);
	};
	str("name", d.name);
	str("action", d.action);
	str("tooltip", d.tooltip);
	str("texture", d.texture);
	str("cursor", d.cursor);
	SetFieldBool(L, "queueing", d.queueing);
	SetFieldBool(L, "hidden", d.hidden);
	SetFieldBool(L, "disabled", d.disabled);
	SetFieldBool(L, "showUnique", d.showUnique);
	SetFieldBool(L, "onlyTexture", d.onlyTexture);
	lua_pushliteral(L, "params");
	lua_createtable(L, int(d.params.size()), 0);
	for (size_t i = 0; i < d.params.size(); i++) {
		lua_pushlstring(L, d.params[i].data(), d.params[i].size());
		lua_rawseti(L, -2, int(i + 1));
	}
	lua_rawset(L, -3);
}

// LuaUtils::ParseCommandDescription: fills what the table names
void ParseCmdDesc(lua_State* L, int table, CmdDesc& d) {
	if (!lua_istable(L, table)) return;
	for (lua_pushnil(L); lua_next(L, table) != 0; lua_pop(L, 1)) {
		if (lua_type(L, -2) != LUA_TSTRING) continue;
		const std::string key = lua_tostring(L, -2);
		if (key == "id") d.id = LuaToInt(L, -1);
		else if (key == "type") d.type = LuaToInt(L, -1);
		else if (key == "name" && lua_isstring(L, -1)) d.name = lua_tostring(L, -1);
		else if (key == "action" && lua_isstring(L, -1)) d.action = lua_tostring(L, -1);
		else if (key == "tooltip" && lua_isstring(L, -1)) d.tooltip = lua_tostring(L, -1);
		else if (key == "texture" && lua_isstring(L, -1)) d.texture = lua_tostring(L, -1);
		else if (key == "cursor" && lua_isstring(L, -1)) d.cursor = lua_tostring(L, -1);
		else if (key == "queueing") d.queueing = lua_toboolean(L, -1);
		else if (key == "hidden") d.hidden = lua_toboolean(L, -1);
		else if (key == "disabled") d.disabled = lua_toboolean(L, -1);
		else if (key == "showUnique") d.showUnique = lua_toboolean(L, -1);
		else if (key == "onlyTexture") d.onlyTexture = lua_toboolean(L, -1);
		else if (key == "params" && lua_istable(L, -1)) {
			d.params.clear();
			const int params = lua_gettop(L);
			for (int i = 1;; i++) {
				lua_rawgeti(L, params, i);
				if (lua_isnil(L, -1)) { lua_pop(L, 1); break; }
				// (numbers are kept as their printed form, as Recoil does)
				lua_pushvalue(L, -1);
				const char* s = lua_tostring(L, -1);
				d.params.emplace_back(s != nullptr ? s : "");
				lua_pop(L, 2);
			}
		}
	}
}

int FindUnitCmdDesc(lua_State* L) {
	const std::vector<CmdDesc>* list = CmdDescsOf(L, 1);
	if (list == nullptr) return 0;
	const int cmdID = luaL_checkint(L, 2);
	for (size_t i = 0; i < list->size(); i++) {
		if ((*list)[i].id == cmdID) {
			lua_pushnumber(L, double(i + 1));
			return 1;
		}
	}
	return 0;
}

int GetUnitCmdDescs(lua_State* L) {
	const std::vector<CmdDesc>* list = CmdDescsOf(L, 1);
	if (list == nullptr) return 0;
	const int last = int(list->size()) - 1;
	int start = 0, end = last;
	const int args = lua_gettop(L);
	if (args >= 2 && lua_isnumber(L, 2)) {
		start = LuaMinusOne(LuaToInt(L, 2));
		end = (args >= 3 && lua_isnumber(L, 3)) ? LuaMinusOne(LuaToInt(L, 3)) : start;
	}
	start = std::max(0, start);
	end = std::min(last, end);
	lua_newtable(L);
	int n = 0;
	for (int i = start; i <= end; i++) {
		PushCmdDesc(L, (*list)[size_t(i)]);
		lua_rawseti(L, -2, ++n);
	}
	return 1;
}

// Spring.InsertUnitCmdDesc(unitID, [index,] cmdDesc)
int InsertUnitCmdDesc(lua_State* L) {
	std::vector<CmdDesc>* list = CmdDescsOf(L, 1);
	if (list == nullptr) return 0;
	const int args = lua_gettop(L);
	int table = 2, index = int(list->size());
	if (args >= 3) {
		index = LuaMinusOne(LuaToInt(L, 2));
		table = 3;
	}
	CmdDesc d;
	ParseCmdDesc(L, table, d);
	if (index < 0 || index >= int(list->size())) list->push_back(d);
	else list->insert(list->begin() + index, d);
	++I(L)->cmdDescsRevision;
	return 0;
}

int EditUnitCmdDesc(lua_State* L) {
	std::vector<CmdDesc>* list = CmdDescsOf(L, 1);
	if (list == nullptr) return 0;
	const int index = LuaMinusOne(luaL_checkint(L, 2));
	if (index < 0 || index >= int(list->size())) return 0;
	ParseCmdDesc(L, 3, (*list)[size_t(index)]);
	++I(L)->cmdDescsRevision;
	return 0;
}

int RemoveUnitCmdDesc(lua_State* L) {
	std::vector<CmdDesc>* list = CmdDescsOf(L, 1);
	if (list == nullptr) return 0;
	const int index = lua_isnumber(L, 2) ? LuaMinusOne(LuaToInt(L, 2)) : int(list->size()) - 1;
	if (index < 0 || index >= int(list->size())) return 0;
	list->erase(list->begin() + index);
	++I(L)->cmdDescsRevision;
	return 0;
}

// ---------------------------------------------------------------------------
// answers the Sim has no model behind yet: counted in the gap report

int GetGroundExtremes(lua_State* L) {
	// (the Sim keeps no running bounds: the current ones, also for "init")
	const Map& map = S(L).GetMap();
	float lo = 1e30f, hi = -1e30f;
	for (float h : map.corner) { lo = std::min(lo, h); hi = std::max(hi, h); }
	lua_pushnumber(L, lo);
	lua_pushnumber(L, hi);
	lua_pushnumber(L, lo);
	lua_pushnumber(L, hi);
	return 4;
}
int GetWaterPlaneLevel(lua_State* L) { lua_pushnumber(L, 0.0f); return 1; }
int GetAllyTeamStartBox(lua_State* L) {
	// (no start boxes in a scenario: the whole map, as with startRect 0..1)
	const Map& map = S(L).GetMap();
	std::array<float, 4> box{0.0f, 0.0f, 1.0f, 1.0f};
	const auto it = I(L)->startBoxes.find(LuaToInt(L, 1));
	if (it != I(L)->startBoxes.end()) box = it->second;
	lua_pushnumber(L, float(map.mapx * SQUARE_SIZE) * box[0]);
	lua_pushnumber(L, float(map.mapy * SQUARE_SIZE) * box[1]);
	lua_pushnumber(L, float(map.mapx * SQUARE_SIZE) * box[2]);
	lua_pushnumber(L, float(map.mapy * SQUARE_SIZE) * box[3]);
	return 4;
}
// LuaSyncedCtrl::SetAllyTeamStartBox: kept as shares of the map
int SetAllyTeamStartBox(lua_State* L) {
	Impl* impl = I(L);
	const int allyTeam = luaL_checkint(L, 1);
	const float v[4] = {float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4)), float(luaL_checknumber(L, 5))};
	impl->SyncTeams();
	bool valid = false;
	for (const auto& kv : impl->teams) valid = valid || kv.second.allyTeam == allyTeam;
	if (!valid) return 0;
	const Map& map = S(L).GetMap();
	const float w = float(map.mapx * SQUARE_SIZE), h = float(map.mapy * SQUARE_SIZE);
	impl->startBoxes[allyTeam] = {v[0] / w, v[1] / h, v[2] / w, v[3] / h};
	return 0;
}
int GetUnitDefDimensions(lua_State* L) {
	const UnitDef* ud = S(L).Defs().Find(luaL_checkint(L, 1));
	if (ud == nullptr) return 0;
	STUB("GetUnitDefDimensions(model bounds)");
	lua_createtable(L, 0, 11);
	SetField(L, "height", ud->height);
	SetField(L, "radius", ud->radius);
	SetField(L, "midx", 0.0f);
	SetField(L, "minx", -ud->radius);
	SetField(L, "maxx", ud->radius);
	SetField(L, "midy", ud->height * 0.5f);
	SetField(L, "miny", 0.0f);
	SetField(L, "maxy", ud->height);
	SetField(L, "midz", 0.0f);
	SetField(L, "minz", -ud->radius);
	SetField(L, "maxz", ud->radius);
	return 1;
}
// Spring.GetUnitArmored(unitID): armoredState, armoredMultiple
int GetUnitArmored(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushboolean(L, u->cs.armoredState);
	lua_pushnumber(L, u->cs.armoredMultiple);
	return 2;
}
// Spring.SetUnitArmored(unitID, armored[, armorMultiple])
int SetUnitArmored(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const bool armored = lua_toboolean(L, 2) != 0;
	const float multiple = float(luaL_optnumber(L, 3, u->cs.armoredMultiple));
	S(L).SetUnitArmored(u->id, lua_isboolean(L, 2) ? &armored : nullptr, &multiple);
	return 0;
}
int GetFeatureResurrect(lua_State* L) {
	if (ParseFeature(L, 1) == nullptr) return 0;
	// (the Sim leaves no wrecks yet: no feature has a unit to resurrect)
	lua_pushliteral(L, "");
	lua_pushnumber(L, 0);
	return 2;
}
int GetUnitExperience(lua_State* L) {
	if (ParseUnit(L, 1) == nullptr) return 0;
	STUB("GetUnitExperience");
	lua_pushnumber(L, 0.0f);
	lua_pushnumber(L, 0.0f);
	return 2;
}
int GetUnitIsCloaked(lua_State* L) {
	if (ParseUnit(L, 1) == nullptr) return 0;
	lua_pushboolean(L, 0);
	return 1;
}
int SetUnitHealth(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	Sim& sim = S(L);
	if (lua_isnumber(L, 2)) {
		sim.SetUnitHealth(u->id, LuaToFloat(L, 2));
	} else if (lua_istable(L, 2)) {
		for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
			if (lua_type(L, -2) != LUA_TSTRING || !lua_isnumber(L, -1)) continue;
			const std::string key = lua_tostring(L, -2);
			const float value = LuaToFloat(L, -1);
			if (key == "health") {
				sim.SetUnitHealth(u->id, value);
			} else if (key == "paralyze") {
				sim.SetUnitParalyzeDamage(u->id, value);
			} else if (key == "build") {
				// LuaSyncedCtrl::SetUnitHealth (2026.06.08 on): the progress as given; 1 or more
				// finishes a unit being built (a finished one keeps a progress above 1), less
				// turns a finished unit into a nanoframe again (CUnit::TurnIntoNanoframe: BAR's
				// Quick Start spawns its buildings finished, then sets them back to rise)
				const bool beingBuilt = u->beingBuilt;
				sim.SetUnitBuildProgress(u->id, value);
				if (value >= 1.0f) { if (beingBuilt) sim.FinishUnit(u->id); } else sim.TurnIntoNanoframe(u->id);
			} else if (key == "capture") {
				sim.SetUnitCaptureProgress(u->id, value);
			}
		}
	} else {
		return luaL_error(L, "Incorrect arguments to SetUnitHealth()");
	}
	return 0;
}
// effects and combat settings the Sim has nothing behind yet
int StubNothing(lua_State* L) {
	I(L)->NoteGap(lua_tostring(L, lua_upvalueindex(1)), true);
	return 0;
}

// ---------------------------------------------------------------------------
// features

int ValidFeatureID(lua_State* L) { lua_pushboolean(L, ParseFeature(L, 1) != nullptr); return 1; }
int GetAllFeatures(lua_State* L) { PushIds(L, S(L).FeatureIds()); return 1; }

int GetFeatureDefID(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushnumber(L, f->def->id);
	return 1;
}

int GetFeatureTeam(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushnumber(L, f->team);
	return 1;
}

int GetFeaturePosition(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const bool extra[2] = {bool(lua_toboolean(L, 2)), bool(lua_toboolean(L, 3))};
	lua_pushnumber(L, f->pos.x);
	lua_pushnumber(L, f->pos.y);
	lua_pushnumber(L, f->pos.z);
	int n = 3;
	for (int arg = 0; arg < 2; arg++) {
		if (!extra[arg]) continue;
		const Vec3 mid = S(L).GetFeatureMidPos(f->id);
		lua_pushnumber(L, mid.x);
		lua_pushnumber(L, mid.y);
		lua_pushnumber(L, mid.z);
		n += 3;
	}
	return n;
}

int GetFeatureHealth(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushnumber(L, f->health);
	lua_pushnumber(L, f->def->health);
	lua_pushnumber(L, f->cs.resurrectProgress);
	return 3;
}

int GetFeatureResources(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushnumber(L, f->resources.metal);
	lua_pushnumber(L, f->DefResources().metal);
	lua_pushnumber(L, f->resources.energy);
	lua_pushnumber(L, f->DefResources().energy);
	lua_pushnumber(L, f->reclaimLeft);
	lua_pushnumber(L, f->ReclaimTime());
	return 6;
}

int GetFeatureRadius(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushnumber(L, f->radius);
	return 1;
}

int GetFeatureHeight(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushnumber(L, f->height);
	return 1;
}

int GetFeatureHeading(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushnumber(L, f->heading);
	return 1;
}

int GetFeatureBlocking(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushboolean(L, f->blocking);
	lua_pushboolean(L, f->collidable);
	lua_pushboolean(L, f->cs.projCollidable);
	lua_pushboolean(L, f->cs.rayCollidable);
	lua_pushboolean(L, f->crushable);
	lua_pushboolean(L, 1);
	lua_pushboolean(L, f->cs.blockHeightChanges);
	return 7;
}

int SetFeatureReclaim(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	S(L).SetFeatureReclaim(f->id, float(luaL_checknumber(L, 2)));
	return 0;
}

int SetFeatureBlocking(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const int id = f->id;
	const bool blocking = lua_isboolean(L, 2) ? lua_toboolean(L, 2) : f->blocking;
	const bool collidable = lua_isboolean(L, 3) ? lua_toboolean(L, 3) : f->collidable;
	// (SetSolidObjectBlocking: the projectile and ray bits, crushable,
	// blockHeightChanges; nothing reads blockEnemyPushing for a feature)
	const bool proj = lua_isboolean(L, 4) ? lua_toboolean(L, 4) : f->cs.projCollidable;
	const bool rays = lua_isboolean(L, 5) ? lua_toboolean(L, 5) : f->cs.rayCollidable;
	const bool crushable = lua_isboolean(L, 6) ? lua_toboolean(L, 6) : f->crushable;
	const bool blockHeights = lua_isboolean(L, 8) ? lua_toboolean(L, 8) : f->cs.blockHeightChanges;
	Sim& sim = S(L);
	sim.SetFeatureBlocking(id, blocking, collidable);
	sim.SetFeatureCollidable(id, proj, rays);
	sim.SetFeatureSolidState(id, crushable, blockHeights);
	f = sim.GetFeature(id);
	lua_pushboolean(L, f != nullptr && f->blocking);
	return 1;
}

// LuaSyncedCtrl::SetFeatureHealth(featureID, health, checkDestruction)
int SetFeatureHealth(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const int id = f->id;
	const float health = LuaToFloat(L, (luaL_checknumber(L, 2), 2));
	S(L).SetFeatureHealth(id, health);
	if (health <= 0.0f && lua_isboolean(L, 3) && lua_toboolean(L, 3)) S(L).DeleteFeatureLater(id);
	return 0;
}

// LuaSyncedCtrl::SetFeatureResources(featureID, metal, energy, reclaimTime,
// reclaimLeft, featureDefMetal, featureDefEnergy): what is left is never
// more than the feature's whole amount.
int SetFeatureResources(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const int id = f->id;
	const auto number = [L](int index, float otherwise) { return lua_isnumber(L, index) ? LuaToFloat(L, index) : otherwise; };
	const SResourcePack whole(std::max(0.0f, number(6, f->DefResources().metal)), std::max(0.0f, number(7, f->DefResources().energy)));
	luaL_checknumber(L, 2);
	luaL_checknumber(L, 3);
	const float metal = std::clamp(LuaToFloat(L, 2), 0.0f, whole.metal);
	const float energy = std::clamp(LuaToFloat(L, 3), 0.0f, whole.energy);
	const float time = std::clamp(number(4, f->ReclaimTime()), 1.0f, 1000000.0f);
	const float left = std::clamp(number(5, f->reclaimLeft), 0.0f, 1.0f);
	Sim& sim = S(L);
	sim.SetFeatureDefResources(id, whole.metal, whole.energy, time);
	sim.SetFeatureResources(id, metal, energy);
	sim.SetFeatureReclaim(id, left);
	return 0;
}

// LuaSyncedCtrl::SetFeatureMoveCtrl(featureID, enabled, ...): with `enabled`
// false the nine numbers are the velocity, impulse and movement masks (x, y,
// z each). The Sim keeps the x/z pair of the velocity and movement masks
// (CFeature moves along y always); a script-driven feature (enabled) is not
// modelled.
int SetFeatureMoveCtrl(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	if (lua_isboolean(L, 2) && lua_toboolean(L, 2)) { STUB("SetFeatureMoveCtrl(enabled)"); return 0; }
	const auto mask = [L](int index, bool current) { return lua_isnumber(L, index) ? (lua_tonumber(L, index) != 0.0f) : current; };
	const bool velX = mask(3, f->cs.velXZ), velY = mask(4, true), velZ = mask(5, f->cs.velXZ);
	const bool movX = mask(9, f->cs.moveXZ), movY = mask(10, true), movZ = mask(11, f->cs.moveXZ);
	if (velX != velZ || movX != movZ || !velY || !movY) { STUB("SetFeatureMoveCtrl(masks)"); return 0; }
	// (the impulse mask: a feature takes impulse on every axis in the Sim)
	for (int i = 6; i <= 8; i++) if (lua_isnumber(L, i) && lua_tonumber(L, i) == 0.0f) { STUB("SetFeatureMoveCtrl(impulse mask)"); break; }
	S(L).SetFeatureMoveMasks(f->id, velX, movX);
	return 0;
}

// LuaSyncedCtrl::SpawnExplosion(px, py, pz, dx, dy, dz, params): the table
// form ({weaponDef, owner, hitUnit, hitFeature, craterAreaOfEffect,
// damageAreaOfEffect, edgeEffectiveness, explosionSpeed, gfxMod, impactOnly,
// ignoreOwner, damageGround, damages, projectileID}) or the positional one.
int SpawnExplosion(lua_State* L) {
	Sim& sim = S(L);
	const int numArmor = int(sim.Defs().combat.armorTypes.size());
	const auto weaponIndex = [&sim](int engineId) {
		const auto& defs = sim.Defs().combat.weaponDefs;
		for (size_t i = 0; i < defs.size(); i++) if (defs[i].id == engineId) return int(i);
		return -1;
	};
	ExplosionParams params;
	params.pos = Vec3(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)));
	params.dir = Vec3(float(luaL_optnumber(L, 4, 0.0f)), float(luaL_optnumber(L, 5, 0.0f)), float(luaL_optnumber(L, 6, 0.0f)));
	params.gfxMod = 0.0f;
	params.damageGround = false;
	params.projectileId = -1;
	if (lua_istable(L, 7)) {
		DamageArray damages(1.0f);
		damages.numTypes = numArmor;
		for (lua_pushnil(L); lua_next(L, 7) != 0; lua_pop(L, 1)) {
			if (lua_type(L, -2) != LUA_TSTRING) continue;
			const std::string key = lua_tostring(L, -2);
			if (key == "damages") {
				if (lua_istable(L, -1)) {
					for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1)) {
						// (SetSingleDamagesKey: an armor class by number, or one of the named fields)
						if (lua_type(L, -2) == LUA_TNUMBER && lua_isnumber(L, -1)) {
							const int armor = LuaToInt(L, -2);
							if (armor >= 0 && armor < DamageArray::MAX_ARMOR_TYPES) damages.damages[size_t(armor)] = LuaToFloat(L, -1);
						} else if (lua_type(L, -2) == LUA_TSTRING && lua_isnumber(L, -1)) {
							const std::string dk = lua_tostring(L, -2);
							const float v = LuaToFloat(L, -1);
							if (dk == "paralyzeDamageTime") damages.paralyzeDamageTime = std::max(0, ToInt(v));
							else if (dk == "impulseFactor") damages.impulseFactor = v;
							else if (dk == "impulseBoost") damages.impulseBoost = v;
							else if (dk == "craterMult") damages.craterMult = v;
							else if (dk == "craterBoost") damages.craterBoost = v;
						}
					}
				} else {
					// DamageArray::SetDefaultDamage: every class
					damages.damages.fill(LuaToFloat(L, -1));
				}
			} else if (key == "weaponDef") {
				params.weaponDef = weaponIndex(ToInt(LuaToFloat(L, -1)));
			} else if (key == "owner") {
				const Unit* owner = ParseUnit(L, -1);
				params.ownerId = (owner != nullptr) ? owner->id : -1;
			} else if (key == "hitUnit") {
				// (one hit object: the last one named counts)
				const Unit* hit = ParseUnit(L, -1);
				params.hitUnitId = (hit != nullptr) ? hit->id : -1;
				params.hitFeatureId = -1;
			} else if (key == "hitFeature") {
				const Feature* hit = ParseFeature(L, -1);
				params.hitFeatureId = (hit != nullptr) ? hit->id : -1;
				params.hitUnitId = -1;
			} else if (key == "hitWeapon") {
			} else if (key == "craterAreaOfEffect") {
				params.craterAreaOfEffect = LuaToFloat(L, -1);
			} else if (key == "damageAreaOfEffect") {
				params.damageAreaOfEffect = LuaToFloat(L, -1);
			} else if (key == "edgeEffectiveness") {
				params.edgeEffectiveness = std::min(LuaToFloat(L, -1), 1.0f);
			} else if (key == "explosionSpeed") {
				params.explosionSpeed = LuaToFloat(L, -1);
			} else if (key == "gfxMod") {
				params.gfxMod = LuaToFloat(L, -1);
			} else if (key == "projectileID") {
				params.projectileId = LuaToInt(L, -1);
			} else if (key == "impactOnly") {
				params.impactOnly = lua_toboolean(L, -1);
			} else if (key == "ignoreOwner") {
				params.ignoreOwner = lua_toboolean(L, -1);
			} else if (key == "damageGround") {
				params.damageGround = lua_toboolean(L, -1);
			} else {
				return luaL_error(L, "[SetExplosionParam] illegal explosion param \"%s\"", key.c_str());
			}
		}
		params.damages = damages;
	} else {
		DamageArray damages(float(luaL_optnumber(L, 7, 1.0f)));
		damages.numTypes = numArmor;
		params.damages = damages;
		params.weaponDef = weaponIndex(luaL_optint(L, 16, -1));
		const Unit* owner = lua_isnumber(L, 18) ? ParseUnit(L, 18) : nullptr;
		params.ownerId = (owner != nullptr) ? owner->id : -1;
		// (the hit unit is overwritten by the hit feature, as in Recoil)
		const Feature* hit = lua_isnumber(L, 20) ? ParseFeature(L, 20) : nullptr;
		params.hitFeatureId = (hit != nullptr) ? hit->id : -1;
		params.craterAreaOfEffect = float(luaL_optnumber(L, 8, 0.0f));
		params.damageAreaOfEffect = float(luaL_optnumber(L, 9, 0.0f));
		params.edgeEffectiveness = std::min(float(luaL_optnumber(L, 10, 0.0f)), 1.0f);
		params.explosionSpeed = float(luaL_optnumber(L, 11, 0.0f));
		params.gfxMod = float(luaL_optnumber(L, 12, 0.0f));
		params.impactOnly = lua_isboolean(L, 13) && lua_toboolean(L, 13);
		params.ignoreOwner = lua_isboolean(L, 14) && lua_toboolean(L, 14);
		params.damageGround = lua_isboolean(L, 15) && lua_toboolean(L, 15);
		params.projectileId = luaL_optint(L, 17, -1);
	}
	params.maxGroundDeformation = 0.0f;
	sim.Explosion(params);
	return 0;
}

// ---------------------------------------------------------------------------
// weapons: the Sim's weapon objects (barsim/weapon.h, Sim::Get/SetUnitWeaponState)
//
// What the Sim's weapons have is read and set through the Sim. What they do
// not have yet goes through one adapter per field group below (WeaponAdapter*):
// each counts a stub with the group's name and answers nothing, so that a
// group can be filled in where it stands once the weapon port has the field.

const Weapon* ParseWeapon(lua_State* L, const Unit* u, int index) {
	if (u == nullptr || !lua_isnumber(L, index)) return nullptr;
	const int num = LuaMinusOne(LuaToInt(L, index));   // LUA_WEAPON_BASE_INDEX
	if (num < 0 || size_t(num) >= u->weapons.size()) return nullptr;
	return &u->weapons[size_t(num)];
}

// group "forceAim": CWeapon::lastAimedFrame moved back by a number of frames
// (luaL_optint(L, index + 1, weapon->reaimTime): the caller passes a number)
bool WeaponAdapterForceAim(lua_State* L, const Unit& u, int weaponNum, float frames) {
	return S(L).SetUnitWeaponState(u.id, weaponNum, "forceAim", frames);
}
// group "state keys the Sim does not know": any other key of
// LuaSyncedCtrl::SetSingleUnitWeaponState / GetUnitWeaponState
bool WeaponAdapterUnknownStateKey(lua_State* L, const char* call, const std::string& key) {
	I(L)->NoteGap((std::string("Spring.") + call + "(" + key + ")").c_str(), true);
	return false;
}
// group "vectors": weaponMuzzlePos and the firing direction (GetUnitWeaponVectors)
int WeaponAdapterVectors(lua_State* L, const Unit&, const Weapon& w) {
	// (CWeapon::weaponMuzzlePos, and wantedDir: the Sim keeps both; missiles
	// and torpedoes answer weaponDir instead)
	const Vec3& pos = w.weaponMuzzlePos;
	const bool launcher = (w.type == WeaponType::MissileLauncher || w.type == WeaponType::TorpedoLauncher || w.type == WeaponType::StarburstLauncher);
	const Vec3& dir = launcher ? w.weaponDir : w.wantedDir;
	lua_pushnumber(L, pos.x); lua_pushnumber(L, pos.y); lua_pushnumber(L, pos.z);
	lua_pushnumber(L, dir.x); lua_pushnumber(L, dir.y); lua_pushnumber(L, dir.z);
	return 6;
}
// group "damages": the weapon's own DynDamageArray (Get/SetUnitWeaponDamages).
// The Sim's weapons read their damages from the definition each shot.
int WeaponAdapterGetDamages(lua_State* L, const Unit&, const Weapon&) {
	STUB("GetUnitWeaponDamages(per-weapon damages)");
	return 0;
}
int WeaponAdapterSetDamages(lua_State* L, const Unit&, const Weapon&) {
	STUB("SetUnitWeaponDamages(per-weapon damages)");
	return 0;
}
// group "fire tests": CWeapon::CanFire, TryTarget, TestTarget, TestRange,
// HaveFreeLineOfFire for a target Lua names
int WeaponAdapterFireTest(lua_State* L, const char* call) {
	I(L)->NoteGap((std::string("Spring.") + call + "(fire test)").c_str(), true);
	return 0;
}

bool SetOneWeaponState(lua_State* L, const Unit& u, int weaponNum, const std::string& key, float value) {
	if (key == "forceAim") return WeaponAdapterForceAim(L, u, weaponNum, value);
	if (S(L).SetUnitWeaponState(u.id, weaponNum, key, value)) return true;
	return WeaponAdapterUnknownStateKey(L, "SetUnitWeaponState", key);
}

// LuaSyncedCtrl::SetUnitWeaponState(unitID, weaponNum, {key = value, ...} | key, value)
int SetUnitWeaponState(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || ParseWeapon(L, u, 2) == nullptr) return 0;
	const int weaponNum = LuaMinusOne(LuaToInt(L, 2));
	if (lua_istable(L, 3)) {
		// {key1 = value1, ...}
		for (lua_pushnil(L); lua_next(L, 3) != 0; lua_pop(L, 1)) {
			if (lua_type(L, -2) == LUA_TSTRING && lua_isnumber(L, -1)) SetOneWeaponState(L, *u, weaponNum, lua_tostring(L, -2), LuaToFloat(L, -1));
		}
	} else if (lua_type(L, 3) == LUA_TSTRING) {
		// key, value
		SetOneWeaponState(L, *u, weaponNum, lua_tostring(L, 3), LuaToFloat(L, 4));
	}
	return 0;
}

// LuaSyncedRead::GetUnitWeaponState(unitID, weaponNum[, key]): without a key
// angleGood, loaded, reloadFrame, salvoLeft, numStockpiled
int GetUnitWeaponState(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	const Weapon* w = ParseWeapon(L, u, 2);
	if (w == nullptr) return 0;
	const char* key = luaL_optstring(L, 3, "");
	if (key[0] == 0) {
		lua_pushboolean(L, w->angleGood);
		lua_pushboolean(L, w->reloadStatus <= S(L).Frame());
		lua_pushnumber(L, w->reloadStatus);
		lua_pushnumber(L, w->salvoLeft);
		lua_pushnumber(L, w->numStockpiled);
		return 5;
	}
	float value = 0.0f;
	if (!S(L).GetUnitWeaponState(u->id, LuaMinusOne(LuaToInt(L, 2)), key, value)) {
		WeaponAdapterUnknownStateKey(L, "GetUnitWeaponState", key);
		return 0;
	}
	lua_pushnumber(L, value);
	return 1;
}

// LuaSyncedRead::GetUnitWeaponTarget(unitID, weaponNum) -> type (0 none, 1
// unit, 2 position, 3 projectile), isUserTarget, unitID | {x, y, z} | projectileID
int GetUnitWeaponTarget(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	const Weapon* w = ParseWeapon(L, u, 2);
	if (w == nullptr) return 0;
	const WeaponTarget& t = w->currentTarget;
	lua_pushnumber(L, int(t.type));
	switch (t.type) {
		case WeaponTarget::None: return 1;
		case WeaponTarget::Unit: {
			lua_pushboolean(L, t.isUserTarget);
			lua_pushnumber(L, t.unitId);
		} break;
		case WeaponTarget::Pos: {
			lua_pushboolean(L, t.isUserTarget);
			lua_createtable(L, 3, 0);
			lua_pushnumber(L, t.groundPos.x); lua_rawseti(L, -2, 1);
			lua_pushnumber(L, t.groundPos.y); lua_rawseti(L, -2, 2);
			lua_pushnumber(L, t.groundPos.z); lua_rawseti(L, -2, 3);
		} break;
		case WeaponTarget::Intercept: {
			lua_pushboolean(L, t.isUserTarget);
			lua_pushnumber(L, t.interceptId);
		} break;
	}
	return 3;
}

int GetUnitWeaponVectors(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	const Weapon* w = ParseWeapon(L, u, 2);
	if (w == nullptr) return 0;
	return WeaponAdapterVectors(L, *u, *w);
}
int GetUnitWeaponDamages(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	const Weapon* w = ParseWeapon(L, u, 2);
	if (w == nullptr) return 0;
	return WeaponAdapterGetDamages(L, *u, *w);
}
int SetUnitWeaponDamages(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u != nullptr && lua_type(L, 2) == LUA_TSTRING) {
		// the unit's own explosions
		const std::string which = lua_tostring(L, 2);
		if (which != "explode" && which != "selfDestruct") return 0;
		const bool selfD = (which == "selfDestruct");
		const auto setKey = [&](int keyIndex, float value) {
			if (lua_isnumber(L, keyIndex)) S(L).SetUnitExplosionDamage(u->id, selfD, std::max(0, LuaToInt(L, keyIndex)), "", value);
			else S(L).SetUnitExplosionDamage(u->id, selfD, -1, lua_tostring(L, keyIndex), value);
		};
		if (lua_istable(L, 3)) {
			for (lua_pushnil(L); lua_next(L, 3) != 0; lua_pop(L, 1)) {
				if ((lua_isnumber(L, -2) || lua_type(L, -2) == LUA_TSTRING) && lua_isnumber(L, -1)) setKey(lua_gettop(L) - 1, LuaToFloat(L, -1));
			}
		} else if ((lua_isnumber(L, 3) || lua_type(L, 3) == LUA_TSTRING) && lua_isnumber(L, 4)) {
			setKey(3, LuaToFloat(L, 4));
		}
		return 0;
	}
	const Weapon* w = ParseWeapon(L, u, 2);
	if (w == nullptr) return 0;
	return WeaponAdapterSetDamages(L, *u, *w);
}
int WeaponFireTest(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (ParseWeapon(L, u, 2) == nullptr) return 0;
	return WeaponAdapterFireTest(L, lua_tostring(L, lua_upvalueindex(1)));
}

// LuaSyncedRead::GetProjectilePosition / GetProjectileVelocity (x, y, z, and
// for the velocity its length)
const Projectile* ParseProjectile(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	const int id = LuaToInt(L, index);
	for (const Projectile& p : S(L).Projectiles()) if (p.id == id) return &p;
	return nullptr;
}
int GetProjectilePosition(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	lua_pushnumber(L, p->pos.x);
	lua_pushnumber(L, p->pos.y);
	lua_pushnumber(L, p->pos.z);
	return 3;
}
int GetProjectileVelocity(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	lua_pushnumber(L, p->speed.x);
	lua_pushnumber(L, p->speed.y);
	lua_pushnumber(L, p->speed.z);
	lua_pushnumber(L, p->speedLen);
	return 4;
}
// LuaSyncedRead::GetProjectileDirection
int GetProjectileDirection(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	lua_pushnumber(L, p->dir.x);
	lua_pushnumber(L, p->dir.y);
	lua_pushnumber(L, p->dir.z);
	return 3;
}
// LuaSyncedCtrl::SetProjectilePosition / SetProjectileVelocity /
// SetProjectileCollision / DeleteProjectile (weapon_dgun.cpp)
int SetProjectilePosition(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	S(L).SetProjectilePosition(p->id, Vec3(float(luaL_optnumber(L, 2, 0.0f)), float(luaL_optnumber(L, 3, 0.0f)), float(luaL_optnumber(L, 4, 0.0f))));
	return 0;
}
int SetProjectileVelocity(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	S(L).SetProjectileVelocity(p->id, Vec3(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4))));
	return 0;
}
int SetProjectileCollision(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	S(L).SetProjectileCollision(p->id);
	return 0;
}
int DeleteProjectile(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	S(L).DeleteProjectile(p->id);
	return 0;
}
int GetProjectileDefID(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || !p->weapon) return 0;
	lua_pushnumber(L, p->weaponDef);
	return 1;
}
int GetProjectileOwnerID(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	lua_pushnumber(L, p->ownerId);
	return 1;
}

// LuaSyncedRead::GetProjectileTarget, GetProjectileIsIntercepted
int GetProjectileTarget(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	char type = 'g';
	int targetId = -1;
	Vec3 pos;
	if (!S(L).GetProjectileTarget(p->id, type, targetId, pos)) return 0;
	lua_pushnumber(L, int(type));
	if (type != 'g') {
		lua_pushnumber(L, targetId);
		return 2;
	}
	lua_createtable(L, 3, 0);
	lua_pushnumber(L, pos.x); lua_rawseti(L, -2, 1);
	lua_pushnumber(L, pos.y); lua_rawseti(L, -2, 2);
	lua_pushnumber(L, pos.z); lua_rawseti(L, -2, 3);
	return 2;
}
int GetProjectileIsIntercepted(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || !p->weapon) return 0;
	lua_pushboolean(L, p->targeted);
	return 1;
}
// LuaSyncedRead::GetUnitShieldState, LuaSyncedCtrl::SetUnitShieldState,
// SetUnitShieldRechargeDelay
int GetUnitShieldState(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	bool enabled = false;
	float power = 0.0f;
	if (u == nullptr || !S(L).GetUnitShieldState(u->id, LuaMinusOne(luaL_optint(L, 2, -1)), enabled, power)) return 0;
	lua_pushnumber(L, enabled);
	lua_pushnumber(L, power);
	return 2;
}
int SetUnitShieldState(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	int arg = 2;
	int weaponNum = -1;
	if (lua_isnumber(L, 2) && lua_gettop(L) > 2) {
		weaponNum = LuaMinusOne(LuaToInt(L, 2));
		arg++;
	}
	bool enabled = false;
	float power = 0.0f;
	const bool* enabledPtr = nullptr;
	const float* powerPtr = nullptr;
	if (lua_isboolean(L, arg)) { enabled = lua_toboolean(L, arg); enabledPtr = &enabled; arg++; }
	if (lua_isnumber(L, arg)) { power = LuaToFloat(L, arg); powerPtr = &power; }
	S(L).SetUnitShieldState(u->id, weaponNum, enabledPtr, powerPtr);
	return 0;
}
int SetUnitShieldRechargeDelay(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int weaponNum = lua_isnumber(L, 2) ? LuaMinusOne(LuaToInt(L, 2)) : -1;
	const int frames = lua_isnumber(L, 3) ? std::max(0, ToInt(LuaToFloat(L, 3) * float(GAME_SPEED))) : -1;
	S(L).SetUnitShieldRechargeDelay(u->id, weaponNum, frames);
	return 0;
}
// LuaSyncedRead::GetProjectilesInSphere(x, y, z, radius, excludeWeapon, excludePiece)
int GetProjectilesInSphere(lua_State* L) {
	const Vec3 pos(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)));
	const float radius = float(luaL_checknumber(L, 4));
	const bool excludeWeapon = lua_isboolean(L, 5) && lua_toboolean(L, 5);
	const bool excludePiece = lua_isboolean(L, 6) && lua_toboolean(L, 6);
	std::vector<int> ids;
	for (const Projectile& p : S(L).Projectiles()) {
		if (p.weapon ? excludeWeapon : excludePiece) continue;
		if ((p.pos - pos).SqLength() <= radius * radius) ids.push_back(p.id);
	}
	PushIds(L, ids);
	return 1;
}
// LuaSyncedRead::GetProjectileType -> weapon?, piece?
int GetProjectileType(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	lua_pushboolean(L, p->weapon);
	lua_pushboolean(L, p->type == ProjectileType::Piece);   // (a flare is neither)
	return 2;
}
int GetProjectileTimeToLive(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || !p->weapon) return 0;
	lua_pushnumber(L, p->ttl);
	return 1;
}
// LuaSyncedCtrl::SetUnitVelocity (SetWorldObjectVelocity)
int SetUnitVelocity(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	constexpr float MAX_UNIT_SPEED = 1e3f;
	const float x = std::clamp(float(luaL_checknumber(L, 2)), -MAX_UNIT_SPEED, MAX_UNIT_SPEED);
	const float y = std::clamp(float(luaL_checknumber(L, 3)), -MAX_UNIT_SPEED, MAX_UNIT_SPEED);
	const float z = std::clamp(float(luaL_checknumber(L, 4)), -MAX_UNIT_SPEED, MAX_UNIT_SPEED);
	S(L).SetUnitVelocity(u->id, Vec3(x, y, z));
	return 0;
}
// LuaSyncedCtrl::SetUnitTarget
int SetUnitTarget(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int unitId = u->id;
	const int args = lua_gettop(L);
	const auto optBool = [L](int i) { return lua_isboolean(L, i) ? bool(lua_toboolean(L, i)) : false; };
	if (lua_isnil(L, 2)) {
		S(L).UnitDropCurrentAttackTarget(unitId);
		lua_pushboolean(L, true);
		return 1;
	}
	if (args >= 4 && !lua_isboolean(L, 3)) {
		const Vec3 pos(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4)));
		const bool manualFire = optBool(5), userTarget = optBool(6);
		const int weaponNum = LuaMinusOne(luaL_optint(L, 7, 0));
		bool ret = false;
		if (weaponNum < 0) {
			ret = S(L).UnitAttackGround(unitId, pos, userTarget, manualFire);
		} else {
			WeaponTarget trg = WeaponTarget::OfPos(pos, userTarget);
			trg.isManualFire = manualFire;
			ret = S(L).UnitWeaponAttack(unitId, weaponNum, trg);
		}
		lua_pushboolean(L, ret);
		return 1;
	}
	if (args >= 2) {
		const Unit* target = S(L).GetUnit(luaL_checkint(L, 2));
		if (target == u) return luaL_error(L, "[SetUnitTarget()]: unit tried to attack itself");
		const bool manualFire = optBool(3), userTarget = optBool(4);
		const int weaponNum = LuaMinusOne(luaL_optint(L, 5, -1));
		bool ret = false;
		if (weaponNum < 0) {
			ret = S(L).UnitAttackUnit(unitId, (target != nullptr) ? target->id : -1, userTarget, manualFire);
		} else {
			WeaponTarget trg = WeaponTarget::OfUnit((target != nullptr) ? target->id : -1, userTarget);
			trg.isManualFire = manualFire;
			ret = S(L).UnitWeaponAttack(unitId, weaponNum, trg);
		}
		lua_pushboolean(L, ret);
		return 1;
	}
	return 0;
}
// LuaSyncedRead::GetUnitCollisionVolumeData (LuaUtils::PushColVolData)
int GetUnitCollisionVolumeData(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const CollisionVolume& vol = u->cs.colVol;
	lua_pushnumber(L, vol.fullAxisScales.x);
	lua_pushnumber(L, vol.fullAxisScales.y);
	lua_pushnumber(L, vol.fullAxisScales.z);
	lua_pushnumber(L, vol.axisOffsets.x);
	lua_pushnumber(L, vol.axisOffsets.y);
	lua_pushnumber(L, vol.axisOffsets.z);
	lua_pushnumber(L, vol.volumeType);
	lua_pushnumber(L, int(vol.useContHitTest));
	lua_pushnumber(L, vol.volumeAxes[0]);
	lua_pushboolean(L, vol.ignoreHits);
	return 10;
}
// LuaSyncedCtrl::AddUnitDamage (ParseDamageParams)
int AddUnitDamage(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	static constexpr float MAX_EXPLOSION_IMPULSE = 1e4f;
	const float damage = float(luaL_checknumber(L, 2));
	const int paralyze = luaL_optint(L, 3, 0);
	const int attackerId = luaL_optint(L, 4, -1);
	const int weaponDefId = luaL_optint(L, 5, -1);
	const auto impulse = [L](int i) { return std::clamp(float(luaL_optnumber(L, i, 0.0)), -MAX_EXPLOSION_IMPULSE, MAX_EXPLOSION_IMPULSE); };
	const Vec3 imp(impulse(6), impulse(7), impulse(8));
	S(L).AddUnitDamage(u->id, damage, paralyze, attackerId, weaponDefId, imp);
	return 0;
}
// LuaSyncedCtrl::SpawnProjectile (ParseProjectileParams)
int SpawnProjectile(lua_State* L) {
	const int weaponDefId = luaL_checkint(L, 1);
	if (!lua_istable(L, 2)) return luaL_error(L, "[SpawnProjectile] argument 2 must be a table!");
	Sim::SpawnProjectileParams params;
	params.team = I(L)->gaiaTeam;
	for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
		if (lua_type(L, -2) != LUA_TSTRING) continue;
		const std::string_view key = lua_tostring(L, -2);
		if (lua_istable(L, -1)) {
			float a[3] = {0.0f, 0.0f, 0.0f};
			int n = 0;
			for (; n < 3; ++n) {
				lua_rawgeti(L, -1, n + 1);
				const bool number = lua_isnumber(L, -1);
				if (number) a[n] = LuaToFloat(L, -1);
				lua_pop(L, 1);
				if (!number) break;
			}
			if (n != 3) continue;
			const Vec3 v(a[0], a[1], a[2]);
			if (key == "pos") params.pos = v;
			else if (key == "end") params.end = v;
			else if (key == "speed") params.speed = v;
			else if (key == "spread") params.spread = v;
			else if (key == "error") params.error = v;
			continue;
		}
		if (!lua_isnumber(L, -1)) continue;   // (model, cegtag: not the sim's)
		const float v = LuaToFloat(L, -1);
		if (key == "owner") params.ownerId = LuaToInt(L, -1);
		else if (key == "weapon") params.weaponNum = LuaMinusOne(LuaToInt(L, -1));
		else if (key == "team") params.team = LuaToInt(L, -1);
		else if (key == "ttl") params.ttl = ToInt(v);
		else if (key == "gravity") params.gravity = v;
		else if (key == "tracking") params.tracking = v;
		else if (key == "maxRange") params.maxRange = v;
		else if (key == "upTime") params.upTime = ToInt(v);
	}
	const int id = S(L).SpawnProjectile(weaponDefId, params);
	if (id < 0) {
		STUB("SpawnProjectile{weapon class}");
		return 0;
	}
	lua_pushnumber(L, id);
	return 1;
}
// LuaSyncedRead::GetUnitStockpile, LuaSyncedCtrl::SetUnitStockpile
int GetUnitStockpile(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	int numStockpiled = 0, numStockpileQued = 0;
	float buildPercent = 0.0f;
	if (u == nullptr || !S(L).GetUnitStockpile(u->id, numStockpiled, numStockpileQued, buildPercent)) return 0;
	lua_pushnumber(L, numStockpiled);
	lua_pushnumber(L, numStockpileQued);
	lua_pushnumber(L, buildPercent);
	return 3;
}
int SetUnitStockpile(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int count = lua_isnumber(L, 2) ? std::max(0, LuaToInt(L, 2)) : -1;
	const float percent = lua_isnumber(L, 3) ? std::clamp(LuaToFloat(L, 3), 0.0f, 1.0f) : -1.0f;
	S(L).SetUnitStockpile(u->id, count, percent);
	return 0;
}

int DestroyFeature(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	// (featureHandler.DeleteFeature: it goes, and FeatureDestroyed is heard,
	// in this frame's feature update)
	S(L).DeleteFeatureLater(f->id);
	return 0;
}

template <typename Pred>
int FeaturesWhere(lua_State* L, Pred pred) {
	std::vector<int> ids;
	for (int id : S(L).FeatureIds()) {
		if (pred(*S(L).GetFeature(id))) ids.push_back(id);
	}
	PushIds(L, ids);
	return 1;
}

int GetFeaturesInCylinder(lua_State* L) {
	const float x = luaL_checknumber(L, 1), z = luaL_checknumber(L, 2), radius = luaL_checknumber(L, 3);
	const float radSqr = radius * radius;
	return FeaturesWhere(L, [&](const Feature& f) {
		const float dx = f.pos.x - x, dz = f.pos.z - z;
		return (dx * dx + dz * dz) <= radSqr;
	});
}

int GetFeaturesInSphere(lua_State* L) {
	const float x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), z = luaL_checknumber(L, 3), radius = luaL_checknumber(L, 4);
	const float radSqr = radius * radius;
	return FeaturesWhere(L, [&](const Feature& f) {
		const float dx = f.pos.x - x, dy = f.pos.y - y, dz = f.pos.z - z;
		return (dx * dx + dy * dy + dz * dz) <= radSqr;
	});
}

int GetFeaturesInRectangle(lua_State* L) {
	const float xmin = luaL_checknumber(L, 1), zmin = luaL_checknumber(L, 2), xmax = luaL_checknumber(L, 3), zmax = luaL_checknumber(L, 4);
	return FeaturesWhere(L, [&](const Feature& f) {
		return f.pos.x >= xmin && f.pos.x <= xmax && f.pos.z >= zmin && f.pos.z <= zmax;
	});
}

// ---------------------------------------------------------------------------
// map

int GetGroundHeight(lua_State* L) {
	lua_pushnumber(L, S(L).GetMap().HeightReal(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2))));
	return 1;
}

// Spring.GetGroundInfo(x, z): terrain type index, name, metal amount, hardness,
// tank / kbot / hover / ship speed, receiveTracks. The Sim's terrain types
// carry the speeds only: name and hardness are the engine's defaults.
int GetGroundInfo(lua_State* L) {
	const float x = luaL_checknumber(L, 1), z = luaL_checknumber(L, 2);
	const Map& map = S(L).GetMap();
	const int ix = ToInt(Clamp(x, 0.0f, map.MaxX()) / float(SQUARE_SIZE * 2));
	const int iz = ToInt(Clamp(z, 0.0f, float(map.mapy * SQUARE_SIZE - 1)) / float(SQUARE_SIZE * 2));
	const int maxIndex = (map.hmapx * map.hmapy) - 1;
	const int sqrIndex = std::min(maxIndex, (map.hmapx * iz) + ix);
	const int ttIndex = map.typeMap.empty() ? 0 : map.typeMap[size_t(sqrIndex)];
	const MetalMap& mm = S(L).GetMetalMap();
	lua_pushinteger(L, ttIndex);
	// (name, hardness and tracks: the map's mapinfo.lua terrain types, lane L)
	const LuaTerrainTypeInfo info = TerrainTypeInfo(L, ttIndex);
	lua_pushlstring(L, info.name.data(), info.name.size());
	// LuaMetalMap::GetMetalAmount(ix, iz), clamped into the metal map
	lua_pushnumber(L, (mm.GetSizeX() > 0 && mm.GetSizeZ() > 0)
		? mm.GetMetalAmount(std::clamp(ix, 0, mm.GetSizeX() - 1), std::clamp(iz, 0, mm.GetSizeZ() - 1)) : 0.0f);
	const TerrainType* tt = (size_t(ttIndex) < map.terrainTypes.size()) ? &map.terrainTypes[size_t(ttIndex)] : nullptr;
	lua_pushnumber(L, info.hardness);
	lua_pushnumber(L, tt != nullptr ? tt->tankSpeed : 1.0f);
	lua_pushnumber(L, tt != nullptr ? tt->kbotSpeed : 1.0f);
	lua_pushnumber(L, tt != nullptr ? tt->hoverSpeed : 1.0f);
	lua_pushnumber(L, tt != nullptr ? tt->shipSpeed : 1.0f);
	lua_pushboolean(L, info.receiveTracks);
	return 9;
}

int GetGroundNormal(lua_State* L) {
	const float x = luaL_checknumber(L, 1), z = luaL_checknumber(L, 2);
	const Map& map = S(L).GetMap();
	const bool raw = lua_toboolean(L, 3);
	const int sx = std::clamp(ToInt(x) / SQUARE_SIZE, 0, map.mapx - 1);
	const int sz = std::clamp(ToInt(z) / SQUARE_SIZE, 0, map.mapy - 1);
	const Vec3 normal = raw ? map.normal[size_t(sz * map.mapx + sx)] : map.SmoothNormal(x, z);
	lua_pushnumber(L, normal.x);
	lua_pushnumber(L, normal.y);
	lua_pushnumber(L, normal.z);
	lua_pushnumber(L, map.slope[size_t(std::min(sz / 2, map.hmapy - 1) * map.hmapx + std::min(sx / 2, map.hmapx - 1))]);
	return 4;
}

// Spring.CreateFeature(defName | defID, x, y, z, heading, allyTeam, featureID)
int CreateFeature(lua_State* L) {
	Sim& sim = S(L);
	int defIndex = -1;
	if (lua_type(L, 1) == LUA_TNUMBER) {
		const int defId = LuaToInt(L, 1);
		const auto& defs = sim.Defs().featureDefs;
		for (size_t i = 0; i < defs.size(); i++) {
			if (defs[i].id == defId) { defIndex = int(i); break; }
		}
	} else if (lua_isstring(L, 1)) {
		defIndex = sim.Defs().FindFeatureDef(Vfs::Normalize(lua_tostring(L, 1)));
	}
	if (defIndex < 0) return 0;
	const Vec3 pos(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4)));
	const int16_t heading = int16_t(std::clamp(luaL_optint(L, 5, 0), -32768, 32767));
	// allyTeam: -1 (none) by default; the Sim keeps a team, which a feature of
	// the map does not have
	Impl* impl = I(L);
	int wantId = lua_isnumber(L, 7) ? LuaToInt(L, 7) : -1;
	if (wantId < 0 && impl->nextFeatureId < impl->config.featureIds.size()) wantId = impl->config.featureIds[impl->nextFeatureId++];
	const int id = sim.CreateFeatureAt(defIndex, pos, heading, nullptr, wantId, -1);
	if (id < 0) return 0;
	lua_pushnumber(L, id);
	return 1;
}

int GetMetalMapSize(lua_State* L) {
	lua_pushnumber(L, S(L).GetMetalMap().GetSizeX());
	lua_pushnumber(L, S(L).GetMetalMap().GetSizeZ());
	return 2;
}

int GetMetalAmount(lua_State* L) {
	const int x = luaL_checkint(L, 1), z = luaL_checkint(L, 2);
	const MetalMap& mm = S(L).GetMetalMap();
	if (x < 0 || z < 0 || x >= mm.GetSizeX() || z >= mm.GetSizeZ()) return 0;
	lua_pushnumber(L, mm.GetMetalAmount(x, z));
	return 1;
}

int SetMetalAmount(lua_State* L) {
	const int x = luaL_checkint(L, 1), z = luaL_checkint(L, 2);
	const MetalMap& mm = S(L).GetMetalMap();
	if (x < 0 || z < 0 || x >= mm.GetSizeX() || z >= mm.GetSizeZ()) return 0;
	S(L).SetMetalAmount(x, z, float(luaL_checknumber(L, 3)));
	return 0;
}

int GetMetalExtraction(lua_State* L) {
	const int x = luaL_checkint(L, 1), z = luaL_checkint(L, 2);
	const MetalMap& mm = S(L).GetMetalMap();
	if (x < 0 || z < 0 || x >= mm.GetSizeX() || z >= mm.GetSizeZ()) return 0;
	lua_pushnumber(L, mm.GetMetalExtraction(x, z));
	return 1;
}

int GetWind(lua_State* L) {
	const EnvResourceState& env = S(L).Env();
	lua_pushnumber(L, env.curWindVec.x);
	lua_pushnumber(L, env.curWindVec.y);
	lua_pushnumber(L, env.curWindVec.z);
	lua_pushnumber(L, env.curWindStrength);
	lua_pushnumber(L, env.curWindDir.x);
	lua_pushnumber(L, env.curWindDir.y);
	lua_pushnumber(L, env.curWindDir.z);
	return 7;
}

int GetTidal(lua_State* L) { lua_pushnumber(L, S(L).Env().curTidalStrength); return 1; }

int GetGroundBlocked(lua_State* L) {
	const float x = luaL_checknumber(L, 1), z = luaL_checknumber(L, 2);
	const int ref = S(L).GroundBlocked(ToInt(x) / SQUARE_SIZE, ToInt(z) / SQUARE_SIZE);
	if (ref < 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	if (ref >= RECOIL_MAX_UNITS) {
		lua_pushliteral(L, "feature");
		lua_pushnumber(L, ref - RECOIL_MAX_UNITS);
	} else {
		lua_pushliteral(L, "unit");
		lua_pushnumber(L, ref);
	}
	return 2;
}

int Pos2BuildPos(lua_State* L) {
	const int def = luaL_checkint(L, 1);
	if (S(L).Defs().Find(def) == nullptr) return 0;
	const Vec3 pos = S(L).Pos2BuildPos(def, float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 4)), luaL_optint(L, 5, 0) & 3);
	lua_pushnumber(L, pos.x);
	lua_pushnumber(L, pos.y);
	lua_pushnumber(L, pos.z);
	return 3;
}

// LuaSyncedRead::ParseBuildOrderSpec: {unitDefID, x, y, z, facing}
bool ParseBuildOrderSpec(lua_State* L, int index, BuildInfo& bi) {
	luaL_checktype(L, index, LUA_TTABLE);
	lua_rawgeti(L, index, 1);
	bi.def = S(L).Defs().Find(luaL_checkint(L, -1));
	lua_pop(L, 1);
	float pos[3];
	for (int i = 0; i < 3; ++i) {
		lua_rawgeti(L, index, i + 2);
		pos[i] = float(luaL_checknumber(L, -1));
		lua_pop(L, 1);
	}
	bi.pos = Vec3(pos[0], pos[1], pos[2]);
	// LuaUtils::ParseFacing: a number or a name
	lua_rawgeti(L, index, 5);
	bi.buildFacing = 0;
	if (lua_isnumber(L, -1)) {
		bi.buildFacing = std::max(0, std::min(3, LuaToInt(L, -1)));
	} else if (lua_isstring(L, -1)) {
		const char c = lua_tostring(L, -1)[0];
		bi.buildFacing = (c == 's' || c == 'S') ? 0 : (c == 'e' || c == 'E') ? 1 : (c == 'n' || c == 'N') ? 2 : (c == 'w' || c == 'W') ? 3 : 0;
	}
	lua_pop(L, 1);
	return bi.def != nullptr;
}

// LuaSyncedRead::TestBuildOrderOverlap(queuedBuild, proposedBuild) (2026.11.06):
// overlaps, cancels (QueuedBuildOverlap::Test on the snapped positions)
int TestBuildOrderOverlap(lua_State* L) {
	BuildInfo queued, proposed;
	const bool q = ParseBuildOrderSpec(L, 1, queued);
	const bool p = ParseBuildOrderSpec(L, 2, proposed);
	if (!q || !p) {
		lua_pushboolean(L, false);
		return 1;
	}
	Sim& sim = S(L);
	queued.pos = sim.Pos2BuildPos(queued.def->id, queued.pos.x, queued.pos.z, queued.buildFacing);
	proposed.pos = sim.Pos2BuildPos(proposed.def->id, proposed.pos.x, proposed.pos.z, proposed.buildFacing);
	const Sim::QueuedOverlap r = sim.QueuedBuildOverlapTest(queued, proposed);
	lua_pushboolean(L, r != Sim::QueuedOverlap::None);
	lua_pushboolean(L, r == Sim::QueuedOverlap::Cancel);
	return 2;
}

int GetHeadingFromVector(lua_State* L) {
	lua_pushnumber(L, S(L).HeadingFromVector(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2))));
	return 1;
}

int GetVectorFromHeading(lua_State* L) {
	const Vec3 v = VectorFromHeading(int16_t(luaL_checkint(L, 1)));
	lua_pushnumber(L, v.x);
	lua_pushnumber(L, v.z);
	return 2;
}

int GetHeadingFromFacing(lua_State* L) {
	static const int kHeadings[4] = {0, 16384, 32767, -16384};
	lua_pushnumber(L, kHeadings[luaL_checkint(L, 1) & 3]);
	return 1;
}

int GetFacingFromHeading(lua_State* L) {
	// GetFacingFromHeading (SpringMath)
	const int heading = int16_t(luaL_checkint(L, 1));
	int facing;
	if (heading >= 0) {
		if (heading < 8192) facing = 0;
		else if (heading < 24576) facing = 1;
		else facing = 2;
	} else {
		if (heading >= -8192) facing = 0;
		else if (heading >= -24576) facing = 3;
		else facing = 2;
	}
	lua_pushnumber(L, facing);
	return 1;
}

int IsPosInMap(lua_State* L) {
	const float x = luaL_checknumber(L, 1), z = luaL_checknumber(L, 2);
	const Map& map = S(L).GetMap();
	const bool inMap = x >= 0.0f && z >= 0.0f && x <= float(map.mapx * SQUARE_SIZE) && z <= float(map.mapy * SQUARE_SIZE);
	lua_pushboolean(L, inMap);
	lua_pushboolean(L, inMap);
	return 2;
}

}  // namespace

// (lane L: the rules-param helpers for the other API files; host_impl.h)
int RulesSetParam(lua_State* L, RulesParams& params, int offset, const char* caller) { return SetParam(L, params, offset, caller); }
int RulesGetParam(lua_State* L, const RulesParams* params, int index) { return GetParam(L, params, index); }
int RulesGetParams(lua_State* L, const RulesParams* params) { return GetParams(L, params); }

// ---------------------------------------------------------------------------

void LuaHost::Impl::RegisterSpringApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	// LuaSyncedRead::PushEntries: the allegiance constants (LuaUtils::AllUnits ...)
	for (const auto& c : {std::pair<const char*, int>{"ALL_UNITS", -1}, {"MY_UNITS", -2}, {"ALLY_UNITS", -3}, {"ENEMY_UNITS", -4}}) {
		lua_pushstring(L, c.first);
		lua_pushnumber(L, c.second);
		lua_rawset(L, -3);
	}
	// LuaUnsyncedCtrl
	reg("Echo", Echo);
	// UPSTREAM-SYNC: later engines' (ApplyEngineVersionNames takes them out of older ones)
	reg("GetClosestEnemyUnit", GetClosestEnemyUnit);
	reg("GetUnitMaxWantedSpeed", GetUnitMaxWantedSpeed);
	reg("SetUnitSelfDTime", SetUnitSelfDTime);
	reg("TestBuildOrderOverlap", TestBuildOrderOverlap);
	reg("TraceRayInDirection", TraceRayInDirection);
	reg("TraceRayBetweenPositions", TraceRayBetweenPositions);
	reg("Log", Log);
	for (const char* name : {"SendMessage", "SendMessageToPlayer", "SendMessageToTeam", "SendMessageToAllyTeam", "SendMessageToSpectators",
	                         "PlaySoundFile", "PlaySoundStream", "StopSoundStream", "SetSoundStreamVolume", "SetSoundEffectParams",
	                         "SendLuaUIMsg", "SendLuaGaiaMsg", "SendLuaMenuMsg", "MarkerAddPoint", "MarkerAddLine", "MarkerErasePosition",
	                         "SetUnitNoDraw", "SetUnitNoMinimap", "SetUnitIconDraw", "SetUnitNoIcon", "SetUnitEngineDrawMask", "SetUnitAlwaysUpdateMatrix", "SetUnitLeavesGhost",
	                         "SetFeatureNoDraw", "SetFeatureEngineDrawMask", "SetFeatureFade", "SetFeatureSelectionVolumeData",
	                         "SetUnitSelectionVolumeData", "SetFeatureNoSelect", "AssignMouseCursor", "SetCustomCommandDrawData", "SetLogSectionFilterLevel", "SetUnitNoGroup", "SetUnitGroup",
	                         "AddWorldIcon", "AddWorldText", "AddWorldUnit", "SetSunLighting", "SetSunDirection", "SetAtmosphere",
	                         "SetMapRenderingParams", "SetWaterParams", "SetDrawSky", "SetDrawWater", "SetDrawGround",
	                         "SetMapShadingTexture", "SetSkyBoxTexture", "SetUnitDefIcon", "SetUnitDefImage", "LoadCmdColorsConfig",
	                         "LoadCtrlPanelConfig", "ForceLayoutUpdate", "SelectUnitArray", "SelectUnitMap", "SetTeamColor"}) {
		reg(name, Nothing);
	}

	// game, teams, players
	reg("GetGameFrame", GetGameFrame);
	reg("GetGameSeconds", GetGameSeconds);
	reg("IsCheatingEnabled", IsCheatingEnabled);
	reg("IsDevLuaEnabled", IsDevLuaEnabled);
	reg("IsGodModeEnabled", IsGodModeEnabled);
	reg("IsEditDefsEnabled", IsEditDefsEnabled);
	reg("IsNoCostEnabled", IsNoCostEnabled);
	reg("IsGameOver", IsGameOver);
	reg("GetModOptions", GetModOptions);
	reg("GetMapOptions", GetMapOptions);
	reg("GetModOption", GetModOption);
	reg("GetMapOption", GetMapOption);
	reg("GetGaiaTeamID", GetGaiaTeamID);
	reg("GetTeamList", GetTeamList);
	reg("GetAllyTeamList", GetAllyTeamList);
	reg("GetPlayerList", GetPlayerList);
	reg("GetPlayerInfo", GetPlayerInfo);
	reg("GetTeamInfo", GetTeamInfo);
	reg("GetTeamAllyTeamID", GetTeamAllyTeamID);
	reg("AreTeamsAllied", AreTeamsAllied);
	reg("ArePlayersAllied", ArePlayersAllied);
	reg("KillTeam", KillTeam);
	reg("SendLuaRulesMsg", SpringSendLuaRulesMsg);
	reg("GetUnitSelfDTime", GetUnitSelfDTime);
	reg("UnitWeaponHoldFire", UnitWeaponHoldFire);
	reg("GameOver", SpringGameOver);
	reg("GetTeamLuaAI", GetTeamLuaAI);
	reg("GetAIInfo", GetAIInfo);
	reg("GetTeamStartPosition", GetTeamStartPosition);
	reg("GetTeamMaxUnits", GetTeamMaxUnits);
	reg("GetTeamResources", GetTeamResources);
	reg("SetTeamResource", SetTeamResource);
	reg("AddTeamResource", AddTeamResource);
	reg("UseTeamResource", UseTeamResource);
	reg("SetTeamShareLevel", SetTeamShareLevel);

	// rules params
	reg("SetGameRulesParam", SetGameRulesParam);
	reg("GetGameRulesParam", GetGameRulesParam);
	reg("GetGameRulesParams", GetGameRulesParams);
	reg("SetTeamRulesParam", SetTeamRulesParam);
	reg("GetTeamRulesParam", GetTeamRulesParam);
	reg("GetTeamRulesParams", GetTeamRulesParams);
	reg("SetUnitRulesParam", SetUnitRulesParam);
	reg("GetUnitRulesParam", GetUnitRulesParam);
	reg("GetUnitRulesParams", GetUnitRulesParams);
	reg("SetFeatureRulesParam", SetFeatureRulesParam);
	reg("GetFeatureRulesParam", GetFeatureRulesParam);
	reg("GetFeatureRulesParams", GetFeatureRulesParams);

	// units
	reg("ValidUnitID", ValidUnitID);
	reg("GetAllUnits", GetAllUnits);
	reg("GetTeamUnits", GetTeamUnits);
	reg("GetTeamUnitCount", GetTeamUnitCount);
	reg("GetTeamUnitDefCount", GetTeamUnitDefCount);
	reg("GetTeamUnitsByDefs", GetTeamUnitsByDefs);
	reg("GetUnitDefID", GetUnitDefID);
	reg("GetUnitTeam", GetUnitTeam);
	reg("GetUnitAllyTeam", GetUnitAllyTeam);
	reg("GetUnitPosition", GetUnitPosition);
	reg("GetUnitBasePosition", GetUnitBasePosition);
	reg("GetUnitHeading", GetUnitHeading);
	reg("GetUnitDirection", GetUnitDirection);
	reg("GetUnitVelocity", GetUnitVelocity);
	reg("GetUnitBuildFacing", GetUnitBuildFacing);
	reg("GetUnitHealth", GetUnitHealth);
	reg("GetUnitIsDead", GetUnitIsDead);
	reg("GetUnitIsBeingBuilt", GetUnitIsBeingBuilt);
	reg("GetUnitIsActive", GetUnitIsActive);
	reg("GetUnitIsStunned", GetUnitIsStunned);
	reg("GetUnitIsBuilding", GetUnitIsBuilding);
	reg("GetUnitRadius", GetUnitRadius);
	reg("GetUnitHeight", GetUnitHeight);
	reg("GetUnitCosts", GetUnitCosts);
	reg("GetUnitResources", GetUnitResources);
	reg("GetUnitMetalExtraction", GetUnitMetalExtraction);
	reg("GetUnitNeutral", GetUnitNeutral);
	reg("GetUnitBlocking", GetUnitBlocking);
	reg("GetUnitStates", GetUnitStates);
	reg("GetUnitCommands", GetUnitCommands);
	reg("GetFactoryCommands", GetFactoryCommands);
	reg("GetUnitCommandCount", GetUnitCommandCount);
	reg("GetFactoryCommandCount", GetFactoryCommandCount);
	reg("GetUnitCurrentCommand", GetUnitCurrentCommand);
	reg("GetFullBuildQueue", GetFullBuildQueue);
	reg("GetRealBuildQueue", GetRealBuildQueue);
	reg("GetUnitSeparation", GetUnitSeparation);
	reg("GetUnitsInCylinder", GetUnitsInCylinder);
	reg("GetUnitsInSphere", GetUnitsInSphere);
	reg("GetUnitsInRectangle", GetUnitsInRectangle);
	reg("GetUnitsInBox", GetUnitsInBox);
	reg("GetUnitNearestEnemy", GetUnitNearestEnemy);
	reg("TestBuildOrder", TestBuildOrder);
	reg("SetUnitCollisionVolumeData", SetUnitCollisionVolumeData);
	reg("SetUnitPieceCollisionVolumeData", SetUnitPieceCollisionVolumeData);
	reg("SetUnitMidAndAimPos", SetUnitMidAndAimPos);
	reg("SetUnitRadiusAndHeight", SetUnitRadiusAndHeight);
	reg("TransferTeamMaxUnits", TransferTeamMaxUnits);
	reg("SpawnCEG", SpawnCEG);
	reg("SetUnitNoSelect", SetUnitNoSelect);
	reg("SetUnitNeutral", SetUnitNeutral);
	reg("SetUnitBlocking", SetUnitBlocking);
	reg("SetUnitCOBValue", SetUnitCOBValue);
	reg("GetUnitCOBValue", GetUnitCOBValue);
	reg("AddUnitResource", AddUnitResource);
	reg("UseUnitResource", UseUnitResource);
	reg("SetUnitResourcing", SetUnitResourcing);
	reg("DestroyUnit", DestroyUnit);
	reg("CallCOBScript", CallCOBScript);
	reg("FindUnitCmdDesc", FindUnitCmdDesc);
	reg("GetUnitCmdDescs", GetUnitCmdDescs);
	reg("InsertUnitCmdDesc", InsertUnitCmdDesc);
	reg("EditUnitCmdDesc", EditUnitCmdDesc);
	reg("RemoveUnitCmdDesc", RemoveUnitCmdDesc);
	reg("GetGroundExtremes", GetGroundExtremes);
	reg("GetWaterPlaneLevel", GetWaterPlaneLevel);
	reg("GetWaterLevel", GetWaterPlaneLevel);
	reg("GetAllyTeamStartBox", GetAllyTeamStartBox);
	reg("SetAllyTeamStartBox", SetAllyTeamStartBox);
	reg("GetUnitDefDimensions", GetUnitDefDimensions);
	reg("GetSideData", GetSideData);
	reg("GetUnitArmored", GetUnitArmored);
	reg("SetUnitArmored", SetUnitArmored);
	reg("GetFeatureResurrect", GetFeatureResurrect);
	reg("GetUnitExperience", GetUnitExperience);
	reg("GetUnitIsCloaked", GetUnitIsCloaked);
	reg("SetUnitHealth", SetUnitHealth);
	// known, without effect on what the Sim simulates so far (effects, sensors,
	// weapons, collision volumes): answered with nothing and counted
	for (const char* name : {"SetUnitSensorRadius",
	                         "SetUnitStealth", "SetUnitSonarStealth", "SetUnitAlwaysVisible", "SetUnitLosState", "SetUnitLosMask",
	                         "SetUnitExperience", "SetUnitCloak", "SetUnitMaxRange",
	                         "SetUnitUseWeapons", "SetUnitNanoPieces",
	                         "SetFeatureCollisionVolumeData", "SetFeatureAlwaysVisible",
	                         "SetFeatureMidAndAimPos", "SetFeatureRadiusAndHeight",
	                         "SetExperienceGrade", "SetGlobalLos", "AddUnitIcon", "SetUnitPosErrorParams",
	                         "SetFeatureResurrect", "SetUnitCrashing"}) {
		lua_pushstring(L, name);
		lua_pushstring(L, (std::string("Spring.") + name).c_str());
		lua_pushcclosure(L, StubNothing, 1);
		lua_rawset(L, -3);
	}
	reg("GetCOBScriptID", GetCOBScriptID);
	reg("GetUnitPieceMap", GetUnitPieceMap);
	reg("GetUnitPieceList", GetUnitPieceList);
	reg("SetFeaturePosition", SetFeaturePosition);
	lua_newtable(L);
	reg("Enable", MoveCtrlEnable);
	reg("Disable", MoveCtrlDisable);
	reg("IsEnabled", MoveCtrlIsEnabled);
	reg("SetVelocity", MoveCtrlSetVelocity);
	lua_setfield(L, -2, "MoveCtrl");
	reg("CreateUnit", CreateUnit);
	reg("GiveOrderToUnit", GiveOrderToUnit);
	reg("GiveOrderToUnitArray", GiveOrderToUnitArray);
	reg("GiveOrderToUnitMap", GiveOrderToUnitMap);
	reg("GiveOrderArrayToUnit", GiveOrderArrayToUnit);
	reg("GiveOrderArrayToUnitMap", GiveOrderArrayToUnitMap);
	reg("GiveOrderArrayToUnitArray", GiveOrderArrayToUnitArray);

	// features
	reg("ValidFeatureID", ValidFeatureID);
	reg("GetAllFeatures", GetAllFeatures);
	reg("GetFeatureDefID", GetFeatureDefID);
	reg("GetFeatureTeam", GetFeatureTeam);
	reg("GetFeaturePosition", GetFeaturePosition);
	reg("GetFeatureHealth", GetFeatureHealth);
	reg("GetFeatureResources", GetFeatureResources);
	reg("GetFeatureRadius", GetFeatureRadius);
	reg("GetFeatureHeight", GetFeatureHeight);
	reg("GetFeatureHeading", GetFeatureHeading);
	reg("GetFeatureBlocking", GetFeatureBlocking);
	reg("SetFeatureReclaim", SetFeatureReclaim);
	reg("SetFeatureBlocking", SetFeatureBlocking);
	reg("SetFeatureResources", SetFeatureResources);
	reg("SetFeatureHealth", SetFeatureHealth);
	reg("SetFeatureMoveCtrl", SetFeatureMoveCtrl);
	reg("SpawnExplosion", SpawnExplosion);
	reg("SetUnitWeaponState", SetUnitWeaponState);
	reg("GetUnitWeaponState", GetUnitWeaponState);
	reg("GetUnitWeaponTarget", GetUnitWeaponTarget);
	reg("GetUnitWeaponVectors", GetUnitWeaponVectors);
	reg("GetUnitWeaponDamages", GetUnitWeaponDamages);
	reg("SetUnitWeaponDamages", SetUnitWeaponDamages);
	for (const char* name : {"GetUnitWeaponCanFire", "GetUnitWeaponTryTarget", "GetUnitWeaponTestTarget", "GetUnitWeaponTestRange",
	                         "GetUnitWeaponHaveFreeLineOfFire"}) {
		lua_pushstring(L, name);
		lua_pushstring(L, name);
		lua_pushcclosure(L, WeaponFireTest, 1);
		lua_rawset(L, -3);
	}
	reg("GetProjectilePosition", GetProjectilePosition);
	reg("GetProjectileVelocity", GetProjectileVelocity);
	reg("GetProjectileDefID", GetProjectileDefID);
	reg("GetProjectileDirection", GetProjectileDirection);
	reg("SetProjectilePosition", SetProjectilePosition);
	reg("SetProjectileVelocity", SetProjectileVelocity);
	reg("SetProjectileCollision", SetProjectileCollision);
	reg("DeleteProjectile", DeleteProjectile);
	reg("GetProjectileOwnerID", GetProjectileOwnerID);
	reg("GetProjectileTarget", GetProjectileTarget);
	reg("GetProjectileIsIntercepted", GetProjectileIsIntercepted);
	reg("GetUnitStockpile", GetUnitStockpile);
	reg("SetUnitStockpile", SetUnitStockpile);
	reg("GetUnitShieldState", GetUnitShieldState);
	reg("SetUnitShieldState", SetUnitShieldState);
	reg("SetUnitShieldRechargeDelay", SetUnitShieldRechargeDelay);
	reg("GetProjectilesInSphere", GetProjectilesInSphere);
	reg("GetProjectileType", GetProjectileType);
	reg("GetProjectileTimeToLive", GetProjectileTimeToLive);
	reg("SetUnitVelocity", SetUnitVelocity);
	reg("SetUnitTarget", SetUnitTarget);
	reg("GetUnitCollisionVolumeData", GetUnitCollisionVolumeData);
	reg("AddUnitDamage", AddUnitDamage);
	reg("SpawnProjectile", SpawnProjectile);
	reg("DestroyFeature", DestroyFeature);
	reg("GetFeaturesInCylinder", GetFeaturesInCylinder);
	reg("GetFeaturesInSphere", GetFeaturesInSphere);
	reg("GetFeaturesInRectangle", GetFeaturesInRectangle);

	// map
	reg("GetGroundHeight", GetGroundHeight);
	reg("GetGroundInfo", GetGroundInfo);
	reg("GetGroundNormal", GetGroundNormal);
	reg("CreateFeature", CreateFeature);
	reg("GetMetalMapSize", GetMetalMapSize);
	reg("GetMetalAmount", GetMetalAmount);
	reg("SetMetalAmount", SetMetalAmount);
	reg("GetMetalExtraction", GetMetalExtraction);
	reg("GetWind", GetWind);
	reg("GetTidal", GetTidal);
	reg("GetGroundBlocked", GetGroundBlocked);
	reg("Pos2BuildPos", Pos2BuildPos);
	reg("GetHeadingFromVector", GetHeadingFromVector);
	reg("GetVectorFromHeading", GetVectorFromHeading);
	reg("GetHeadingFromFacing", GetHeadingFromFacing);
	reg("GetFacingFromHeading", GetFacingFromHeading);
	reg("IsPosInMap", IsPosInMap);
	lua_pop(L, 1);
}

}  // namespace barsim::lua
