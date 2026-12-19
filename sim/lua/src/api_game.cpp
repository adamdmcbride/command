// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
// Ported from Recoil 2026.06.08 (rts/Lua), which is GPL v2 or later.
//
// Lane L (SIM-LUA): players, teams, cheats and what the host keeps for objects
// (LuaSyncedCtrl / LuaSyncedRead). What the host keeps here is synced state of
// Recoil's (CPlayer::modParams, gs->cheatEnabled, unitToolTipMap, ...) that
// the Sim does not model; it is hashed once a gadget has set any of it
// (LuaHost::HashState, `laneL`).
#include <algorithm>
#include <cstring>

#include "host_impl.h"

namespace barsim::lua {

namespace {

using Impl = LuaHost::Impl;

inline Impl* I(lua_State* L) { return Impl::Get(L); }
inline Sim& S(lua_State* L) { return *Impl::Get(L)->sim; }

constexpr int GODMODE_ATC_BIT = 1;
constexpr int GODMODE_ETC_BIT = 2;

const Unit* ParseUnit(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return S(L).GetUnit(LuaToInt(L, index));
}

bool ValidAllyTeam(Impl* impl, int allyTeam) {
	impl->SyncTeams();
	for (const auto& kv : impl->teams) if (kv.second.allyTeam == allyTeam) return true;
	return false;
}

// playerHandler.IsValidPlayer: 0 .. ActivePlayers() - 1
Impl::Player* ParsePlayer(lua_State* L, int index) {
	Impl* impl = I(L);
	const int id = luaL_checkint(L, index);
	if (impl->players.empty() || id < 0 || id >= int(impl->players.size())) return nullptr;
	return &impl->players[size_t(id)];
}

// ---- LuaSyncedCtrl ----

// LuaSyncedCtrl::SetAlly(firstAllyTeamID, secondAllyTeamID, ally): CTeamHandler::SetAlly,
// one direction only (allyTeams[first].allies[second])
int SetAlly(lua_State* L) {
	Impl* impl = I(L);
	const int first = luaL_checkint(L, 1);
	const int second = luaL_checkint(L, 2);
	if (!ValidAllyTeam(impl, first)) return 0;
	if (!ValidAllyTeam(impl, second)) return 0;
	luaL_checktype(L, 3, LUA_TBOOLEAN);
	S(L).SetAllyTeamAlly(first, second, lua_toboolean(L, 3) != 0);
	return 0;
}

// LuaSyncedCtrl::AssignPlayerToTeam(playerID, teamID): CTeam::AddPlayer. The
// team becomes the player's (CPlayer::JoinTeam: no longer a spectator); a
// team without a leader takes him. (IsPlayerSynced: no host demo here.)
// Not ported: a dead team brought back (CTeam::AddPlayer clears isDead and
// gives back its unit limit).
int AssignPlayerToTeam(lua_State* L) {
	Impl* impl = I(L);
	Impl::Player* player = ParsePlayer(L, 1);
	const int teamId = luaL_checkint(L, 2);
	if (player == nullptr) return 0;
	if (!impl->TeamExists(teamId)) return 0;
	TeamInfo& team = impl->Team(teamId);
	const int playerId = int(player - impl->players.data());
	if (team.leader < 0) team.leader = playerId;
	player->team = teamId;
	player->spectator = false;
	impl->laneL.touched = true;
	impl->PlayerChanged(playerId);
	return 0;
}

int SetCheatingEnabled(lua_State* L) {
	luaL_checktype(L, 1, LUA_TBOOLEAN);
	I(L)->laneL.cheatEnabled = lua_toboolean(L, 1) != 0;
	I(L)->laneL.touched = true;
	return 0;
}

// LuaSyncedCtrl::SetGodMode(controlAllies?, controlEnemies?)
int SetGodMode(lua_State* L) {
	Impl::LaneLState& l = I(L)->laneL;
	const auto optBool = [L](int idx, bool def) {
		if (lua_isnoneornil(L, idx)) return def;
		luaL_checktype(L, idx, LUA_TBOOLEAN);
		return lua_toboolean(L, idx) != 0;
	};
	const bool controlAllies = optBool(1, (l.godMode & GODMODE_ATC_BIT) != 0);
	const bool controlEnemies = optBool(2, (l.godMode & GODMODE_ETC_BIT) != 0);
	l.godMode = int(controlAllies) * GODMODE_ATC_BIT + int(controlEnemies) * GODMODE_ETC_BIT;
	l.touched = true;
	return 0;
}

// LuaSyncedCtrl::SetPlayerReadyState(playerID, isReady) -> valid
int SetPlayerReadyState(lua_State* L) {
	Impl* impl = I(L);
	const int playerId = luaL_checkint(L, 1);
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	const bool ready = lua_toboolean(L, 2) != 0;
	if (impl->players.empty() || playerId < 0 || playerId >= int(impl->players.size())) {
		lua_pushboolean(L, false);
		return 1;
	}
	impl->laneL.playerReady[playerId] = ready;
	impl->laneL.touched = true;
	lua_pushboolean(L, true);
	return 1;
}

// LuaSyncedCtrl::SetTeamStartPosition(teamID, x, y, z) -> valid:
// CTeam::ClampStartPosInStartBox (integer elmos inside the ally team's box), SetStartPos
int SetTeamStartPosition(lua_State* L) {
	Impl* impl = I(L);
	const int teamId = luaL_checkint(L, 1);
	float pos[3] = {LuaToFloat(L, 2), LuaToFloat(L, 3), LuaToFloat(L, 4)};
	if (!impl->TeamExists(teamId)) {
		lua_pushboolean(L, false);
		return 1;
	}
	TeamInfo& info = impl->Team(teamId);
	std::array<float, 4> box{0.0f, 0.0f, 1.0f, 1.0f};
	const auto it = impl->startBoxes.find(info.allyTeam);
	if (it != impl->startBoxes.end()) box = it->second;
	const Map& map = S(L).GetMap();
	const int x1 = int(box[0] * float(map.mapx) * float(SQUARE_SIZE));
	const int y1 = int(box[1] * float(map.mapy) * float(SQUARE_SIZE));
	const int x2 = int(box[2] * float(map.mapx) * float(SQUARE_SIZE));
	const int y2 = int(box[3] * float(map.mapy) * float(SQUARE_SIZE));
	const int ix = std::clamp(int(pos[0]), x1, x2);
	const int iz = std::clamp(int(pos[2]), y1, y2);
	info.startPos[0] = float(ix);
	info.startPos[1] = pos[1];
	info.startPos[2] = float(iz);
	// CTeamBase::HasValidStartPos: not the zero vector, and in the map
	const bool zero = (info.startPos[0] == 0.0f && info.startPos[1] == 0.0f && info.startPos[2] == 0.0f);
	const bool inBounds = info.startPos[0] >= 0.0f && info.startPos[0] <= float(map.mapx * SQUARE_SIZE - 1) &&
	                      info.startPos[2] >= 0.0f && info.startPos[2] <= float(map.mapy * SQUARE_SIZE - 1);
	info.hasStartPos = !zero && inBounds;
	impl->laneL.touched = true;
	lua_pushboolean(L, true);
	return 1;
}

int SetPlayerRulesParam(lua_State* L) {
	Impl* impl = I(L);
	const int playerId = luaL_checkint(L, 1);
	if (impl->players.empty() || playerId < 0 || playerId >= int(impl->players.size())) return 0;
	impl->laneL.touched = true;
	return RulesSetParam(L, impl->laneL.playerRules[playerId], 1, "SetPlayerRulesParam");
}

// LuaSyncedCtrl::SetNoPause: only the server's (gameServer->SetGamePausable);
// kept, nothing in the simulation reads it
int SetNoPause(lua_State* L) {
	luaL_checktype(L, 1, LUA_TBOOLEAN);
	I(L)->laneL.noPause = lua_toboolean(L, 1) != 0;
	I(L)->laneL.touched = true;
	return 0;
}

// LuaSyncedCtrl::SetUnitTooltip(unitID, tooltip)
int SetUnitTooltip(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	size_t len = 0;
	const char* tmp = luaL_checklstring(L, 2, &len);
	I(L)->laneL.unitTooltips[u->id] = (tmp != nullptr) ? std::string(tmp, len) : std::string();
	I(L)->laneL.touched = true;
	return 0;
}

// The UnitDefs entry as Recoil's Lua sees it (lua_unitdefs.json)
const Json* LuaUnitDef(Impl* impl, int unitDefId) {
	for (const Json& def : impl->defsJson[0].array) if (def.Int("id", -1) == unitDefId) return &def;
	return nullptr;
}

// LuaSyncedRead::GetUnitTooltip: the player's name for a unit whose definition
// says showPlayerName, else unitToolTipMap (set in CUnit::PostInit to
// "humanName - tooltip"). (A synced state sees every unit as allied: no decoys.)
int GetUnitTooltip(lua_State* L) {
	Impl* impl = I(L);
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const Json* def = LuaUnitDef(impl, u->def->id);
	std::string tooltip;
	if (def != nullptr && (*def)["showPlayerName"].type == Json::Type::Bool && (*def)["showPlayerName"].boolean) {
		if (impl->TeamExists(u->team)) {
			const TeamInfo& team = impl->Team(u->team);
			if (team.leader >= 0 && team.leader < int(impl->players.size())) {
				tooltip = impl->players[size_t(team.leader)].name;
				if (team.isAI) tooltip = "AI@" + tooltip;
			}
		}
	} else {
		const auto it = impl->laneL.unitTooltips.find(u->id);
		if (it != impl->laneL.unitTooltips.end()) {
			tooltip = it->second;
		} else if (def != nullptr) {
			tooltip = (*def)["humanName"].string + " - " + (*def)["tooltip"].string;
		}
	}
	lua_pushlstring(L, tooltip.data(), tooltip.size());
	return 1;
}

// LuaSyncedCtrl::SetFeatureUseAirLos / SetProjectileUseAirLos /
// SetProjectileAlwaysVisible (SetWorldObjectUseAirLos / AlwaysVisible): what
// decides an enemy's sight of the object, which a synced state never needs
int SetFeatureUseAirLos(lua_State* L) {
	if (!lua_isnumber(L, 1) || S(L).GetFeature(LuaToInt(L, 1)) == nullptr) return 0;
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	Impl::LaneLState& l = I(L)->laneL;
	if (lua_toboolean(L, 2)) l.featureAirLos.insert(LuaToInt(L, 1)); else l.featureAirLos.erase(LuaToInt(L, 1));
	l.touched = true;
	return 0;
}

const Projectile* ParseProjectile(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	const int id = LuaToInt(L, index);
	for (const Projectile& p : S(L).Projectiles()) if (p.id == id) return &p;
	return nullptr;
}

template <bool airLos>
int SetProjectileVisibility(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	luaL_checktype(L, 2, LUA_TBOOLEAN);
	Impl::LaneLState& l = I(L)->laneL;
	std::set<int>& ids = airLos ? l.projectileAirLos : l.projectileAlwaysVisible;
	if (lua_toboolean(L, 2)) ids.insert(p->id); else ids.erase(p->id);
	l.touched = true;
	return 0;
}

// FIXME: DELETE ME in Recoil: SetUnitTravel, SetUnitFuel (SetProjectileSpin*: lane W),
// and the reads GetUnitTravel (0, 0) and GetUnitFuel (0)
int Deleted(lua_State*) { return 0; }
int GetUnitTravel(lua_State* L) { lua_pushnumber(L, 0.0f); lua_pushnumber(L, 0.0f); return 2; }
int GetUnitFuel(lua_State* L) { lua_pushnumber(L, 0.0f); return 1; }

// LuaSyncedCtrl::SetProjectileCEG(projectileID, ceg name or id) -> cegID: a
// weapon's or a piece's projectile explodes with that generator. The
// generators are the client's (effects); the host numbers them by name as
// GetCEGID does, and keeps which projectile has which.
int SetProjectileCEG(lua_State* L);

// ---- LuaPathFinder: node cost overlays (synced ones) ----

int InitPathNodeCostsArray(lua_State* L) {
	auto& overlays = I(L)->laneL.costOverlays;
	const unsigned index = unsigned(luaL_checkint(L, 1));
	const unsigned sx = unsigned(luaL_checkint(L, 2)), sz = unsigned(luaL_checkint(L, 3));
	if (sx == 0 || sz == 0) { lua_pushboolean(L, false); return 1; }
	// (Recoil resizes to max(size * 2, index), one short of the index it then
	// uses: undefined behaviour there; here the overlay the index names exists)
	if (index >= overlays.size()) overlays.resize(std::max(overlays.size() * 2, size_t(index) + 1));
	Impl::LaneLState::CostOverlay& o = overlays[index];
	if (!o.costs.empty()) { lua_pushboolean(L, false); return 1; }
	o.costs.assign(size_t(sx) * size_t(sz), 0.0f);
	o.sizex = sx;
	o.sizez = sz;
	lua_pushboolean(L, true);
	return 1;
}

Impl::LaneLState::CostOverlay* Overlay(lua_State* L, int arg) {
	auto& overlays = I(L)->laneL.costOverlays;
	const unsigned index = unsigned(luaL_checkint(L, arg));
	if (index >= overlays.size() || overlays[index].costs.empty()) return nullptr;
	return &overlays[index];
}

int FreePathNodeCostsArray(lua_State* L) {
	Impl::LaneLState::CostOverlay* o = Overlay(L, 1);
	if (o == nullptr) { lua_pushboolean(L, false); return 1; }
	*o = Impl::LaneLState::CostOverlay();
	lua_pushboolean(L, true);
	return 1;
}

// SetPathNodeCosts(index): pathManager->SetNodeExtraCosts, which QTPFS refuses
int SetPathNodeCosts(lua_State* L) {
	(void)Overlay(L, 1);
	lua_pushboolean(L, false);
	return 1;
}

int GetPathNodeCosts(lua_State* L) {
	const Impl::LaneLState::CostOverlay* o = Overlay(L, 1);
	if (o == nullptr) { lua_pushboolean(L, false); return 1; }
	lua_createtable(L, int(o->costs.size()), 0);
	for (size_t n = 0; n < o->costs.size(); n++) {
		lua_pushnumber(L, o->costs[n]);
		lua_rawseti(L, -2, int(n + 1));
	}
	return 1;
}

int SetPathNodeCost(lua_State* L) {
	Impl::LaneLState::CostOverlay* o = Overlay(L, 1);
	const unsigned at = unsigned(luaL_checkint(L, 2));
	if (o == nullptr) { lua_pushboolean(L, false); return 1; }
	if (at < o->costs.size()) o->costs[at] = LuaToFloat(L, 3);
	lua_pushboolean(L, at < o->costs.size());
	return 1;
}

// GetPathNodeCost(hmx, hmz): pathManager->GetNodeExtraCost: 0 for QTPFS
int GetPathNodeCost(lua_State* L) {
	(void)luaL_checkint(L, 1);
	(void)luaL_checkint(L, 2);
	lua_pushnumber(L, 0.0f);
	return 1;
}

// ---- LuaSyncedRead ----

int IsCheatingEnabled(lua_State* L) {
	lua_pushboolean(L, I(L)->laneL.cheatEnabled);
	return 1;
}

int IsGodModeEnabled(lua_State* L) {
	const int godMode = I(L)->laneL.godMode;
	lua_pushboolean(L, godMode != 0);
	lua_pushboolean(L, (godMode & GODMODE_ATC_BIT) != 0);
	lua_pushboolean(L, (godMode & GODMODE_ETC_BIT) != 0);
	return 3;
}

int GetPlayerRulesParam(lua_State* L) {
	Impl* impl = I(L);
	const int playerId = luaL_checkint(L, 1);
	if (impl->players.empty() || playerId < 0 || playerId >= int(impl->players.size())) return 0;
	const auto it = impl->laneL.playerRules.find(playerId);
	return RulesGetParam(L, it != impl->laneL.playerRules.end() ? &it->second : nullptr, 2);
}

int GetPlayerRulesParams(lua_State* L) {
	Impl* impl = I(L);
	const int playerId = luaL_checkint(L, 1);
	if (impl->players.empty() || playerId < 0 || playerId >= int(impl->players.size())) return 0;
	const auto it = impl->laneL.playerRules.find(playerId);
	return RulesGetParams(L, it != impl->laneL.playerRules.end() ? &it->second : nullptr);
}

// LuaSyncedRead::GetGlobalLos(allyTeamID = the handle's read ally team): a
// synced state reads all (CEventClient::AllAccessTeam), which is no valid ally
// team, so without an argument nothing is answered
int GetGlobalLos(lua_State* L) {
	if (!lua_isnumber(L, 1)) {
		if (!lua_isnoneornil(L, 1)) luaL_checkint(L, 1);
		return 0;
	}
	const int allyTeam = LuaToInt(L, 1);
	if (!ValidAllyTeam(I(L), allyTeam)) return 0;
	lua_pushboolean(L, S(L).GetGlobalLos(allyTeam));
	return 1;
}

// !gs->noHelperAIs and gameSetup->fixedAllies: the start script's defaults
int AreHelperAIsEnabled(lua_State* L) { lua_pushboolean(L, true); return 1; }
int FixedAllies(lua_State* L) { lua_pushboolean(L, true); return 1; }

// LuaSyncedRead::GetMapStartPositions: {[teamNum] = {x, y, z}} for teams 0, 1,
// ... of the map's mapinfo.lua until the first without a start position
// (CGameSetup::LoadStartPositionsFromMap; MapParser::GetStartPos: y stays 0)
int GetMapStartPositions(lua_State* L) {
	Impl* impl = I(L);
	constexpr int MAX_TEAMS = 255;
	lua_createtable(L, MAX_TEAMS, 0);
	std::string data;
	if (!impl->vfs.Load("mapinfo.lua", Vfs::SyncedModes(nullptr), data)) return 1;
	const int result = lua_gettop(L);
	if (luaL_loadbuffer(L, data.data(), data.size(), "mapinfo.lua") != 0 || lua_pcall(L, 0, 1, 0) != 0 || !lua_istable(L, -1)) {
		lua_settop(L, result);
		return 1;
	}
	lua_getfield(L, -1, "teams");
	if (lua_istable(L, -1)) {
		for (int team = 0; team < MAX_TEAMS; ++team) {
			lua_rawgeti(L, -1, team);
			bool found = false;
			float x = 0.0f, z = 0.0f;
			if (lua_istable(L, -1)) {
				lua_getfield(L, -1, "startPos");
				if (!lua_istable(L, -1)) { lua_pop(L, 1); lua_getfield(L, -1, "startpos"); }
				if (lua_istable(L, -1)) {
					found = true;
					lua_getfield(L, -1, "x");
					lua_getfield(L, -2, "z");
					if (lua_isnumber(L, -2)) x = float(lua_tonumber(L, -2));
					if (lua_isnumber(L, -1)) z = float(lua_tonumber(L, -1));
					lua_pop(L, 2);
				}
				lua_pop(L, 1);
			}
			lua_pop(L, 1);
			if (!found) break;
			lua_createtable(L, 3, 0);
			lua_pushnumber(L, x); lua_rawseti(L, -2, 1);
			lua_pushnumber(L, 0.0f); lua_rawseti(L, -2, 2);
			lua_pushnumber(L, z); lua_rawseti(L, -2, 3);
			lua_rawseti(L, result, team);
		}
	}
	lua_settop(L, result);
	return 1;
}

// LuaSyncedRead::GetPlayerControlledUnit: FPS control (/controlunit) is the
// client's; no unit is ever controlled here
int GetPlayerControlledUnit(lua_State* L) {
	(void)ParsePlayer(L, 1);
	return 0;
}

// LuaSyncedRead::GetAllyTeamInfo(allyTeamID): the start script's custom keys
// of [allyteamN]. The host is given none (HostConfig has no such keys), so a
// valid ally team answers an empty table.
int GetAllyTeamInfo(lua_State* L) {
	const int allyTeam = luaL_checkint(L, -1);
	if (!ValidAllyTeam(I(L), allyTeam)) return 0;
	lua_createtable(L, 0, 0);
	return 1;
}

// LuaSyncedRead::GetCEGID(name) -> id (explGenHandler.LoadCustomGeneratorID).
// The host's own numbering, the one EmitSfx by name uses (cegIds); the
// generators themselves are drawing.
int CegIdOf(Impl* impl, const std::string& name) {
	const auto it = impl->cegIds.find(name);
	if (it != impl->cegIds.end()) return it->second;
	const int id = int(impl->cegIds.size());
	impl->cegIds.emplace(name, id);
	return id;
}

int GetCEGID(lua_State* L) {
	lua_pushnumber(L, CegIdOf(I(L), luaL_checkstring(L, 1)));
	return 1;
}

int SetProjectileCEG(lua_State* L) {
	Impl* impl = I(L);
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	if (!p->weapon && p->type != ProjectileType::Piece) return 0;
	int cegId = -1;
	if (lua_type(L, 2) == LUA_TSTRING) {
		cegId = CegIdOf(impl, lua_tostring(L, 2));
	} else {
		cegId = int(luaL_checknumber(L, 2));
	}
	if (cegId >= 0 && cegId < int(impl->cegIds.size())) {
		impl->laneL.projectileCeg[p->id] = cegId;
		impl->laneL.touched = true;
	}
	lua_pushnumber(L, cegId);
	return 1;
}

}  // namespace

void LuaHost::Impl::RegisterGameApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	// LuaSyncedCtrl
	reg("SetAlly", SetAlly);
	reg("AssignPlayerToTeam", AssignPlayerToTeam);
	reg("SetCheatingEnabled", SetCheatingEnabled);
	reg("SetGodMode", SetGodMode);
	reg("SetPlayerReadyState", SetPlayerReadyState);
	reg("SetTeamStartPosition", SetTeamStartPosition);
	reg("SetPlayerRulesParam", SetPlayerRulesParam);
	reg("SetNoPause", SetNoPause);
	reg("SetUnitTooltip", SetUnitTooltip);
	reg("SetFeatureUseAirLos", SetFeatureUseAirLos);
	reg("SetProjectileUseAirLos", SetProjectileVisibility<true>);
	reg("SetProjectileAlwaysVisible", SetProjectileVisibility<false>);
	reg("SetUnitTravel", Deleted);
	reg("SetUnitFuel", Deleted);
	reg("SetProjectileCEG", SetProjectileCEG);
	// LuaSyncedRead
	reg("IsCheatingEnabled", IsCheatingEnabled);
	reg("IsGodModeEnabled", IsGodModeEnabled);
	reg("GetPlayerRulesParam", GetPlayerRulesParam);
	reg("GetPlayerRulesParams", GetPlayerRulesParams);
	reg("GetGlobalLos", GetGlobalLos);
	reg("AreHelperAIsEnabled", AreHelperAIsEnabled);
	reg("FixedAllies", FixedAllies);
	reg("GetMapStartPositions", GetMapStartPositions);
	reg("GetPlayerControlledUnit", GetPlayerControlledUnit);
	reg("GetAllyTeamInfo", GetAllyTeamInfo);
	reg("GetCEGID", GetCEGID);
	reg("GetUnitTooltip", GetUnitTooltip);
	reg("GetUnitTravel", GetUnitTravel);
	reg("GetUnitFuel", GetUnitFuel);
	// LuaPathFinder (synced)
	reg("InitPathNodeCostsArray", InitPathNodeCostsArray);
	reg("FreePathNodeCostsArray", FreePathNodeCostsArray);
	reg("SetPathNodeCosts", SetPathNodeCosts);
	reg("GetPathNodeCosts", GetPathNodeCosts);
	reg("SetPathNodeCost", SetPathNodeCost);
	reg("GetPathNodeCost", GetPathNodeCost);
	lua_pop(L, 1);
}

// ---------------------------------------------------------------------------
// lane L: synced call-ins (CLuaHandle). The unsynced handle hears the ones its
// gadgets have after the synced one (UnsyncedAfter); the watched-definition
// tests are the synced handle's (an unsynced one's watch lists are empty).

namespace {

// CLuaHandle::UnitCallIn: unitID, unitDefID, unitTeam
void UnitOnly(LuaHost::Impl& s, const char* name, int unitId) {
	const UnsyncedAfter again(s, [&] { UnitOnly(s, name, unitId); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin(name)) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, unit->team);
	s.Call(name, 3, 0);
}

}  // namespace

void LuaHost::UnitArrivedAtGoal(int unitId) { UnitOnly(*impl_, "UnitArrivedAtGoal", unitId); }
void LuaHost::UnitReverseBuilt(int unitId) { UnitOnly(*impl_, "UnitReverseBuilt", unitId); }
void LuaHost::UnitHarvestStorageFull(int unitId) { UnitOnly(*impl_, "UnitHarvestStorageFull", unitId); }

// only for a unit whose definition is watched (Script.SetWatchUnit)
void LuaHost::UnitMoveFailed(int unitId) {
	Impl& s = *impl_;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (s.inUnsynced || unit == nullptr || s.watchUnitDefs.count(unit->def->id) == 0) return;
	if (!s.ready || !s.PushCallin("UnitMoveFailed")) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, unit->team);
	s.Call("UnitMoveFailed", 3, 0);
}

// colliderID, collideeID; both definitions watched (the answer is ignored:
// "return value is deprecated and ignored")
void LuaHost::UnitUnitCollision(int colliderId, int collideeId) {
	Impl& s = *impl_;
	const Unit* a = s.sim->GetUnit(colliderId);
	const Unit* b = s.sim->GetUnit(collideeId);
	if (s.inUnsynced || a == nullptr || b == nullptr || s.watchUnitDefs.empty()) return;
	if (s.watchUnitDefs.count(a->def->id) == 0 || s.watchUnitDefs.count(b->def->id) == 0) return;
	if (!s.ready || !s.PushCallin("UnitUnitCollision")) return;
	lua_pushnumber(s.L, colliderId);
	lua_pushnumber(s.L, collideeId);
	s.Call("UnitUnitCollision", 2, 0);
}

void LuaHost::UnitFeatureCollision(int colliderId, int featureId) {
	Impl& s = *impl_;
	const Unit* a = s.sim->GetUnit(colliderId);
	const Feature* f = s.sim->GetFeature(featureId);
	if (s.inUnsynced || a == nullptr || f == nullptr || s.watchUnitDefs.empty() || s.watchFeatureDefs.empty()) return;
	if (s.watchUnitDefs.count(a->def->id) == 0 || s.watchFeatureDefs.count(f->def->id) == 0) return;
	if (!s.ready || !s.PushCallin("UnitFeatureCollision")) return;
	lua_pushnumber(s.L, colliderId);
	lua_pushnumber(s.L, featureId);
	s.Call("UnitFeatureCollision", 2, 0);
}

// unitID, unitDefID, unitTeam, timeSinceLastBuild, iterationPeriod, part
void LuaHost::UnitConstructionDecayed(int unitId, float timeSinceLastBuild, float iterationPeriod, float part) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { UnitConstructionDecayed(unitId, timeSinceLastBuild, iterationPeriod, part); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("UnitConstructionDecayed")) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, unit->team);
	lua_pushnumber(s.L, timeSinceLastBuild);
	lua_pushnumber(s.L, iterationPeriod);
	lua_pushnumber(s.L, part);
	s.Call("UnitConstructionDecayed", 6, 0);
}

void LuaHost::GamePaused(int playerId, bool paused) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { GamePaused(playerId, paused); });
	if (!s.ready || !s.PushCallin("GamePaused")) return;
	lua_pushnumber(s.L, playerId);
	lua_pushboolean(s.L, paused);
	s.Call("GamePaused", 2, 0);
}

void LuaHost::TeamChanged(int teamId) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { TeamChanged(teamId); });
	if (!s.ready || !s.PushCallin("TeamChanged")) return;
	lua_pushnumber(s.L, teamId);
	s.Call("TeamChanged", 1, 0);
}

// Load(zipReader): Recoil hands a LuaZipFileReader of the save's archive. Here
// a table stands in for it, {open = f(self, name) -> data or nil, files = {name = data}}.
namespace {
int LoadReaderOpen(lua_State* L) {
	luaL_checktype(L, 1, LUA_TTABLE);
	const char* name = luaL_checkstring(L, 2);
	lua_getfield(L, 1, "files");
	if (!lua_istable(L, -1)) return 0;
	lua_getfield(L, -1, name);
	return 1;
}
}  // namespace

void LuaHost::Load(const std::map<std::string, std::string>& files) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { Load(files); });
	if (!s.ready || !s.PushCallin("Load")) return;
	lua_State* L = s.L;
	lua_createtable(L, 0, 2);
	lua_pushcfunction(L, LoadReaderOpen);
	lua_setfield(L, -2, "open");
	lua_createtable(L, 0, int(files.size()));
	for (const auto& kv : files) {
		lua_pushlstring(L, kv.second.data(), kv.second.size());
		lua_setfield(L, -2, kv.first.c_str());
	}
	lua_setfield(L, -2, "files");
	s.Call("Load", 1, 0);
}

}  // namespace barsim::lua
