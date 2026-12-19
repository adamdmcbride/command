// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
// Ported from Recoil 2026.06.08 (rts/Lua), which is GPL v2 or later.
//
// Lane L (SIM-LUA): units, features and projectiles over the Sim
// (LuaSyncedCtrl / LuaSyncedRead). A synced LuaRules state reads everything
// (CEventClient::AllAccessTeam), so the LOS and ally tests of Recoil's
// Parse*Unit helpers always pass here; the Parse* below only look the object up.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "barsim/unit_script.h"
#include "host_impl.h"

namespace barsim::lua {

namespace {

using Impl = LuaHost::Impl;

inline Impl* I(lua_State* L) { return Impl::Get(L); }
inline Sim& S(lua_State* L) { return *Impl::Get(L)->sim; }

#define STUB(name) I(L)->NoteGap("Spring." name, true)

const Unit* ParseUnit(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return S(L).GetUnit(LuaToInt(L, index));
}
const Feature* ParseFeature(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return S(L).GetFeature(LuaToInt(L, index));
}
const Projectile* ParseProjectile(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	const int id = LuaToInt(L, index);
	for (const Projectile& p : S(L).Projectiles()) if (p.id == id) return &p;
	return nullptr;
}

bool OptBool(lua_State* L, int idx, bool def) {
	if (lua_isnoneornil(L, idx)) return def;
	luaL_checktype(L, idx, LUA_TBOOLEAN);
	return lua_toboolean(L, idx) != 0;
}
float OptFloat(lua_State* L, int idx, float def) { return lua_isnoneornil(L, idx) ? def : LuaToFloat(L, idx); }
// luaL_checkboolean
bool CheckBool(lua_State* L, int idx) { luaL_checktype(L, idx, LUA_TBOOLEAN); return lua_toboolean(L, idx) != 0; }

void PushVec(lua_State* L, const Vec3& v) {
	lua_pushnumber(L, v.x);
	lua_pushnumber(L, v.y);
	lua_pushnumber(L, v.z);
}
void PushVecTable(lua_State* L, const Vec3& v) {
	lua_createtable(L, 3, 0);
	lua_pushnumber(L, v.x); lua_rawseti(L, -2, 1);
	lua_pushnumber(L, v.y); lua_rawseti(L, -2, 2);
	lua_pushnumber(L, v.z); lua_rawseti(L, -2, 3);
}
void PushIds(lua_State* L, const std::vector<int>& ids) {
	lua_createtable(L, int(ids.size()), 0);
	for (size_t i = 0; i < ids.size(); i++) {
		lua_pushnumber(L, ids[i]);
		lua_rawseti(L, -2, int(i + 1));
	}
}

// LuaUtils::PushColVolData
int PushColVol(lua_State* L, const CollisionVolume& vol) {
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

// ---------------------------------------------------------------------------
// units: LuaSyncedCtrl

// SetUnitCosts(unitID, {buildTime =, metalCost =, energyCost =})
int SetUnitCosts(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	if (!lua_istable(L, 2)) luaL_error(L, "Incorrect arguments to SetUnitCosts");
	for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
		if (lua_type(L, -2) != LUA_TSTRING || !lua_isnumber(L, -1)) continue;
		const char* key = lua_tostring(L, -2);
		const float v = LuaToFloat(L, -1);
		if (std::strcmp(key, "buildTime") == 0) S(L).SetUnitCosts(u->id, &v, nullptr, nullptr);
		else if (std::strcmp(key, "metalCost") == 0) S(L).SetUnitCosts(u->id, nullptr, &v, nullptr);
		else if (std::strcmp(key, "energyCost") == 0) S(L).SetUnitCosts(u->id, nullptr, nullptr, &v);
	}
	return 0;
}

// SetUnitStorageParam: "m..." or "e..."
bool SetStorageParam(lua_State* L, const Unit* u, const char* name, float value) {
	SResourcePack storage = u->eco.storage;
	switch (name[0]) {
		case 'm': storage.metal = value; break;
		case 'e': storage.energy = value; break;
		default: return false;
	}
	S(L).SetUnitStorage(u->id, storage);
	return true;
}

int SetUnitStorage(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	if (lua_type(L, 2) == LUA_TSTRING) {
		SetStorageParam(L, u, lua_tostring(L, 2), LuaToFloat(L, 3));
	} else if (lua_istable(L, 2)) {
		for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
			if (lua_type(L, -2) != LUA_TSTRING || !lua_isnumber(L, -1)) continue;
			SetStorageParam(L, u, lua_tostring(L, -2), LuaToFloat(L, -1));
		}
	} else {
		luaL_error(L, "Incorrect arguments to SetUnitStorage");
	}
	return 0;
}

int SetUnitMaxHealth(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	S(L).SetUnitMaxHealth(u->id, LuaToFloat(L, 2));
	return 0;
}

int SetUnitMetalExtraction(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->eco.isExtractor) return 0;
	const float depth = LuaToFloat(L, 2);
	const float range = OptFloat(L, 3, u->eco.extractionRange);
	S(L).SetUnitMetalExtraction(u->id, depth, &range);
	return 0;
}

// SetUnitHarvestStorage(unitID, harvestedMetal?, harvestStorageMetal?, harvestedEnergy?, harvestStorageEnergy?)
int SetUnitHarvestStorage(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	SResourcePack harvested = u->eco.harvested, storage = u->eco.harvestStorage;
	harvested.metal = OptFloat(L, 2, harvested.metal);
	storage.metal = OptFloat(L, 3, storage.metal);
	harvested.energy = OptFloat(L, 4, harvested.energy);
	storage.energy = OptFloat(L, 5, storage.energy);
	S(L).SetUnitHarvestStorage(u->id, harvested, storage);
	return 0;
}

// a CBuilder: a builder that is not a factory
bool IsCBuilder(const Unit& u) { return u.def->isBuilder && !u.def->isFactory; }

int SetUnitBuildParams(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !IsCBuilder(*u)) return 0;
	const char* key = luaL_checkstring(L, 2);
	if (std::strcmp(key, "buildRange") == 0 || std::strcmp(key, "buildDistance") == 0) {
		const float v = OptFloat(L, 3, u->builder.buildDistance);
		S(L).SetUnitBuildParams(u->id, &v, nullptr);
	} else if (std::strcmp(key, "buildRange3D") == 0) {
		const bool v = OptBool(L, 3, u->builder.range3D);
		S(L).SetUnitBuildParams(u->id, nullptr, &v);
	}
	return 0;
}

int SetUnitFlanking(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const std::string key = luaL_checkstring(L, 2);
	Sim& sim = S(L);
	if (key == "mode") {
		const int mode = luaL_checkint(L, 3);
		sim.SetUnitFlanking(u->id, &mode, nullptr, nullptr, nullptr, nullptr);
	} else if (key == "dir") {
		const Vec3 dir(LuaToFloat(L, 3), LuaToFloat(L, 4), LuaToFloat(L, 5));
		sim.SetUnitFlanking(u->id, nullptr, &dir, nullptr, nullptr, nullptr);
	} else if (key == "moveFactor") {
		const float v = LuaToFloat(L, 3);
		sim.SetUnitFlanking(u->id, nullptr, nullptr, &v, nullptr, nullptr);
	} else if (key == "minDamage") {
		const float v = LuaToFloat(L, 3);
		sim.SetUnitFlanking(u->id, nullptr, nullptr, nullptr, &v, nullptr);
	} else if (key == "maxDamage") {
		const float v = LuaToFloat(L, 3);
		sim.SetUnitFlanking(u->id, nullptr, nullptr, nullptr, nullptr, &v);
	}
	return 0;
}

// LuaSyncedCtrl::GetUnitPhysicalState (in the Ctrl table, as Recoil has it)
int GetUnitPhysicalState(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, S(L).GetUnitPhysicalState(u->id));
	return 1;
}

int SetUnitPhysicalStateBit(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	S(L).SetUnitPhysicalStateBit(u->id, luaL_checkint(L, 2));
	return 0;
}

// SetUnitMoveGoal(unitID, x, y, z, radius = 0, speed = maxSpeed, raw = false)
int SetUnitMoveGoal(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const Vec3 pos(LuaToFloat(L, 2), LuaToFloat(L, 3), LuaToFloat(L, 4));
	const float radius = OptFloat(L, 5, 0.0f);
	(void)OptFloat(L, 6, 0.0f);          // the speed: no move type uses it
	S(L).SetUnitMoveGoal(u->id, pos, radius, OptBool(L, 7, false));
	return 0;
}

int SetUnitLandGoal(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	if (!u->isAir || u->scriptMoveCtrl) {
		luaL_error(L, "Not a flying unit (id = %d, dead = %d, name = %s)", u->id, int(u->isDead), u->def->name.c_str());
	}
	const Vec3 pos(LuaToFloat(L, 2), LuaToFloat(L, 3), LuaToFloat(L, 4));
	const float radiusSq = lua_isnumber(L, 5) ? float(lua_tonumber(L, 5) * lua_tonumber(L, 5)) : -1.0f;
	S(L).SetUnitLandGoal(u->id, pos, radiusSq);
	return 0;
}

int ClearUnitGoal(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	S(L).ClearUnitGoal(u->id, OptBool(L, 2, true));
	return 0;
}

int SetUnitBuildeeRadius(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	S(L).SetUnitBuildeeRadius(u->id, LuaToFloat(L, 2));
	return 0;
}

// SetUnitPosition(unitID, x, y, z) or (unitID, x, z [, floating])
int SetUnitPosition(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	Vec3 pos;
	if (lua_isnumber(L, 4)) {
		pos = Vec3(LuaToFloat(L, 2), LuaToFloat(L, 3), LuaToFloat(L, 4));
	} else {
		pos.x = LuaToFloat(L, 2);
		pos.z = LuaToFloat(L, 3);
		const Map& map = S(L).GetMap();
		// CGround::GetHeightAboveWater / GetHeightReal
		pos.y = OptBool(L, 4, false) ? std::max(map.HeightReal(pos.x, pos.z), 0.0f) : map.HeightReal(pos.x, pos.z);
	}
	S(L).SetUnitPosition(u->id, pos);
	return 0;
}

// SetSolidObjectHeadingAndUpDir(unitID, heading?, upx, upy, upz)
int SetUnitHeadingAndUpDir(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int heading = lua_isnoneornil(L, 2) ? u->heading : luaL_checkint(L, 2);
	Vec3 up(LuaToFloat(L, 3), LuaToFloat(L, 4), LuaToFloat(L, 5));
	if (up.SqLength() > 1e-12f) up = up.Normalized();
	if (std::fabs(up.SqLength() - 1.0f) > 1e-4f) {
		luaL_error(L, "[%s] Invalid upward-direction (%f, %f, %f), id = %d, model = %s, teamID = %d", "SetSolidObjectHeadingAndUpDir",
		           up.x, up.y, up.z, u->id, u->def->modelName.c_str(), u->team);
	}
	S(L).SetUnitHeadingAndUpDir(u->id, int16_t(std::clamp(heading, -32768, 32767)), up);
	return 0;
}

// SetFactoryBuggerOff(unitID, perform?, offset?, radius?, relHeading?, spherical?, forced?) -> perform
int SetFactoryBuggerOff(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->def->isFactory) return 0;
	const FactoryState& f = u->factory;
	const bool perform = OptBool(L, 2, f.boPerform);
	const float offset = OptFloat(L, 3, f.boOffset);
	const float radius = OptFloat(L, 4, f.boRadius);
	const int relHeading = lua_isnoneornil(L, 5) ? f.boRelHeading : luaL_checkint(L, 5);
	const bool spherical = OptBool(L, 6, f.boSherical);
	const bool forced = OptBool(L, 7, f.boForced);
	FactoryState out;
	S(L).SetFactoryBuggerOff(u->id, &perform, &offset, &radius, &relHeading, &spherical, &forced, &out);
	lua_pushboolean(L, out.boPerform);
	return 1;
}

// BuggerOff(x, y?, z, radius, teamID, spherical = true, forced = true, excludeUnitID?, excludeUnitDefIDs?)
int BuggerOff(lua_State* L) {
	Impl* impl = I(L);
	Vec3 pos;
	pos.x = LuaToFloat(L, 1);
	pos.z = LuaToFloat(L, 3);
	pos.y = !lua_isnil(L, 2) ? LuaToFloat(L, 2) : S(L).GetMap().HeightReal(pos.x, pos.z);
	const float radius = LuaToFloat(L, 4);
	const int teamId = int(lua_tointeger(L, 5));
	if (!impl->TeamExists(teamId)) luaL_error(L, "%s(): Bad teamID: %d", "BuggerOff", teamId);
	const bool spherical = OptBool(L, 6, true);
	const bool forced = OptBool(L, 7, true);
	const Unit* exclude = ParseUnit(L, 8);
	std::vector<int> excludeDefs;
	if (lua_istable(L, 9)) {
		// LuaUtils::ParseUnitDefArray: the values, valid definition ids
		for (lua_pushnil(L); lua_next(L, 9) != 0; lua_pop(L, 1)) {
			if (!lua_isnumber(L, -1)) continue;
			const int id = LuaToInt(L, -1);
			if (S(L).Defs().Find(id) != nullptr) excludeDefs.push_back(id);
		}
	}
	S(L).LuaBuggerOff(pos, radius, spherical, forced, teamId, (exclude != nullptr) ? exclude->id : -1, excludeDefs);
	return 0;
}

int UnitFinishCommand(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) luaL_error(L, "[%s] invalid unitID", "UnitFinishCommand");
	S(L).UnitFinishCommand(u->id);
	return 0;
}

int ForceUnitCollisionUpdate(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	S(L).ForceUnitCollisionUpdate(u->id);
	return 0;
}

int SetUnitUseAirLos(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	S(L).SetUnitUseAirLos(u->id, CheckBool(L, 2));
	return 0;
}

// CreateUnitWreck(unitID, wreckLevel = 1, doSmoke = true) -> featureID
int CreateUnitWreck(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int wreckLevel = luaL_optint(L, 2, 1) - 1;
	const bool smoke = OptBool(L, 3, true);
	const int id = S(L).CreateUnitWreck(u->id, wreckLevel, smoke ? 1 : 0);
	if (id < 0) return 0;
	lua_pushinteger(L, id);
	return 1;
}

// SetUnitPieceVisible(unitID, piece, visible): LocalModelPiece::SetScriptVisible
int SetUnitPieceVisible(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	CUnitScript* script = (u != nullptr) ? S(L).UnitScript(u->id) : nullptr;
	if (script == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 2));
	if (!script->localModel.HasPiece(piece)) return luaL_argerror(L, 2, "invalid piece");
	script->localModel.SetVisible(piece, CheckBool(L, 3));
	return 0;
}

// SpawnSFX(unitID, sfxID, posx, posy, posz, dirx, diry, dirz, absolute = true):
// CUnitScript::EmitAbsSFX / EmitRelSFX. The effect is the client's; what the
// Sim has of it is the unit script's EmitSfx event at a piece, which needs a
// piece: this one is given as a position. Answered true as the script would.
int SpawnSFX(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	(void)luaL_checkint(L, 2);
	for (int i = 3; i <= 8; ++i) (void)LuaToFloat(L, i);
	(void)OptBool(L, 9, true);
	STUB("SpawnSFX(effect is the client's)");
	lua_pushboolean(L, S(L).UnitScript(u->id) != nullptr);
	return 1;
}

// ---------------------------------------------------------------------------
// units: LuaSyncedRead

// CUnit::cost / buildTime (Spring.SetUnitCosts can change them)
int GetUnitCosts(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, S(L).UnitBuildTime(*u));
	lua_pushnumber(L, S(L).UnitMetalCost(*u));
	lua_pushnumber(L, S(L).UnitEnergyCost(*u));
	return 3;
}

int GetUnitCostTable(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_createtable(L, 0, 2);
	lua_pushstring(L, "metal");
	lua_pushnumber(L, S(L).UnitMetalCost(*u));
	lua_rawset(L, -3);
	lua_pushstring(L, "energy");
	lua_pushnumber(L, S(L).UnitEnergyCost(*u));
	lua_rawset(L, -3);
	lua_pushnumber(L, S(L).UnitBuildTime(*u));
	return 2;
}

// the team's units of every definition, in CUnitHandler::unitsByDefs order:
// a new unit goes to the end of its definition's list, a removed one is
// replaced by that list's last (spring::VectorErase) (LuaHost::Impl::
// teamDefUnits); a unit of the team the host never heard of joins at the end
std::vector<std::vector<int>> UnitsByDef(Impl* impl, int team) {
	const DefTable& defs = impl->sim->Defs();
	int maxDef = 0;
	for (const UnitDef& ud : defs.unitDefs) maxDef = std::max(maxDef, ud.id);
	std::vector<std::vector<int>> byDef(size_t(maxDef) + 1);
	std::set<int> listed;
	for (const auto& kv : impl->teamDefUnits) {
		if (kv.first.first != team || kv.first.second < 0 || kv.first.second > maxDef) continue;
		for (const int id : kv.second) {
			const Unit* u = impl->sim->GetUnit(id);
			if (u == nullptr || u->team != team || u->def->id != kv.first.second) continue;
			byDef[size_t(kv.first.second)].push_back(id);
			listed.insert(id);
		}
	}
	for (const int id : impl->TeamUnits(team)) {
		if (listed.count(id) != 0) continue;
		const Unit* u = impl->sim->GetUnit(id);
		if (u != nullptr && u->def->id >= 0 && u->def->id <= maxDef) byDef[size_t(u->def->id)].push_back(id);
	}
	return byDef;
}

// GetTeamUnitsSorted(teamID) -> {[unitDefID] = {unitID, ...}, n = number of definitions}
// (the unit index runs on across definitions, as Recoil's unitCount does)
int GetTeamUnitsSorted(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	if (!impl->TeamExists(team)) return 0;
	const auto byDef = UnitsByDef(impl, team);
	lua_createtable(L, int(byDef.size()), 0);
	unsigned defCount = 0, unitCount = 1;
	for (size_t d = 1; d < byDef.size(); ++d) {
		if (byDef[d].empty()) continue;
		lua_pushnumber(L, double(d));
		lua_createtable(L, int(byDef[d].size()), 0);
		defCount++;
		for (const int id : byDef[d]) {
			lua_pushnumber(L, id);
			lua_rawseti(L, -2, int(unitCount++));
		}
		lua_rawset(L, -3);
	}
	lua_pushstring(L, "n");
	lua_pushnumber(L, defCount);
	lua_rawset(L, -3);
	return 1;
}

// GetTeamUnitsCounts(teamID) -> {[unitDefID] = count, n = number of definitions}
int GetTeamUnitsCounts(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_isnumber(L, 1)) return 0;
	const int team = LuaToInt(L, 1);
	if (!impl->TeamExists(team)) return 0;
	const auto byDef = UnitsByDef(impl, team);
	lua_createtable(L, int(byDef.size()), 0);
	unsigned defCount = 0;
	for (size_t d = 1; d < byDef.size(); ++d) {
		if (byDef[d].empty()) continue;
		lua_pushnumber(L, double(byDef[d].size()));
		lua_rawseti(L, -2, int(d));
		defCount++;
	}
	lua_pushstring(L, "n");
	lua_pushnumber(L, defCount);
	lua_rawset(L, -3);
	return 1;
}

// GetUnitsInPlanes({{nx, ny, nz, d}, ...}, allegiance?): every team's units in
// team order (CUnitHandler::GetUnitsByTeam), the unit's midpoint and radius
// inside all planes
int GetUnitsInPlanes(lua_State* L) {
	Impl* impl = I(L);
	if (!lua_istable(L, 1)) luaL_error(L, "Incorrect arguments to GetUnitsInPlanes()");
	struct Plane { float x, y, z, d; };
	std::vector<Plane> planes;
	for (lua_pushnil(L); lua_next(L, 1) != 0; lua_pop(L, 1)) {
		if (!lua_istable(L, -1)) continue;
		float values[4];
		int n = 0;
		for (int i = 1; i <= 4; ++i) {
			lua_rawgeti(L, -1, i);
			if (lua_isnumber(L, -1)) { values[i - 1] = float(lua_tonumber(L, -1)); n++; }
			lua_pop(L, 1);
			if (n != i) break;
		}
		if (n == 4) planes.push_back({values[0], values[1], values[2], values[3]});
	}
	// LuaUtils::ParseAllegiance: a team, or MY / ALLY / ENEMY (all units to a state that reads all)
	const int allegiance = lua_isnumber(L, 2) ? LuaToInt(L, 2) : -1;
	impl->SyncTeams();
	std::vector<int> ids;
	for (const auto& kv : impl->teams) {
		if (allegiance >= 0 && kv.first != allegiance) continue;
		for (const int id : impl->TeamUnits(kv.first)) {
			const Unit* u = S(L).GetUnit(id);
			if (u == nullptr) continue;
			const Vec3 pos = S(L).GetUnitMidPos(id);
			bool inside = true;
			for (const Plane& p : planes) {
				const float dist = (pos.x * p.x) + (pos.y * p.y) + (pos.z * p.z) + p.d;
				if ((dist - u->radius) > 0.0f) { inside = false; break; }
			}
			if (inside) ids.push_back(id);
		}
	}
	PushIds(L, ids);
	return 1;
}

// GetUnitTableCentroid: the mean midpoint of the units the table names (its
// values for the array form, its keys for the map form)
int Centroid(lua_State* L, int indexWithinTable, const char* caller) {
	if (!lua_istable(L, 1)) luaL_error(L, "[%s] argument must be a table", caller);
	Vec3 center;
	size_t count = 0;
	for (lua_pushnil(L); lua_next(L, 1) != 0; lua_pop(L, 1)) {
		const Unit* u = ParseUnit(L, lua_gettop(L) + 1 + indexWithinTable);
		if (u == nullptr) continue;
		center += S(L).GetUnitMidPos(u->id);
		++count;
	}
	if (count == 0) return 0;
	// (float3::operator/=: each component divided)
	const float n = float(count);
	center = Vec3(center.x / n, center.y / n, center.z / n);
	PushVec(L, center);
	return 3;
}
int GetUnitArrayCentroid(lua_State* L) { return Centroid(L, -1, "GetUnitArrayCentroid"); }
int GetUnitMapCentroid(lua_State* L) { return Centroid(L, -2, "GetUnitMapCentroid"); }

int GetUnitNearestAlly(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const float range = float(luaL_optnumber(L, 2, 1.0e9f));
	const int target = S(L).GetUnitNearestAlly(u->id, range);
	if (target < 0) return 0;
	lua_pushnumber(L, target);
	return 1;
}

// GetUnitMoveDefID -> pathType, name; false for a unit without a MoveDef
int GetUnitMoveDefID(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	if (u->moveDef == nullptr) {
		lua_pushboolean(L, false);
		return 1;
	}
	// (MoveDef::pathType: its index in the MoveDefHandler, the export's order)
	const std::vector<MoveDef>& moveDefs = S(L).Defs().moveDefs;
	lua_pushnumber(L, double(u->moveDef - moveDefs.data()));
	lua_pushlstring(L, u->moveDef->name.data(), u->moveDef->name.size());
	return 2;
}

int GetUnitStorage(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->eco.storage.metal);
	lua_pushnumber(L, u->eco.storage.energy);
	return 2;
}

int GetUnitMaxRange(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->ws.maxRange);
	return 1;
}

int GetUnitBuildeeRadius(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->buildeeRadius);
	return 1;
}

int GetUnitMass(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->mass);
	return 1;
}

// GetUnitVectors -> {front}, {up}, {right}
int GetUnitVectors(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	PushVecTable(L, u->frontdir);
	PushVecTable(L, u->updir);
	PushVecTable(L, u->rightdir);
	return 3;
}

// GetUnitEffectiveBuildRange(unitID, buildeeDefID?): CBuilderCAI::GetBuildRange
// (buildDistance + the buildee model's radius, at least 0)
int GetUnitEffectiveBuildRange(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !IsCBuilder(*u)) return 0;
	if (lua_isnoneornil(L, 2)) {
		lua_pushnumber(L, u->builder.buildDistance + 0.0f);
		return 1;
	}
	const int buildeeDefId = luaL_checkint(L, 2);
	const UnitDef* ud = S(L).Defs().Find(buildeeDefId);
	if (ud == nullptr) luaL_error(L, "Nonexistent buildeeDefID %d passed to Spring.GetUnitEffectiveBuildRange", buildeeDefId);
	lua_pushnumber(L, u->builder.buildDistance + std::max(0.0f, ud->radius));
	return 1;
}

int GetUnitCurrentBuildPower(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->def->isBuilder) return 0;
	lua_pushnumber(L, S(L).UnitCurrentBuildPower(u->id));
	return 1;
}

int GetUnitHarvestStorage(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->eco.harvested.metal);
	lua_pushnumber(L, u->eco.harvestStorage.metal);
	lua_pushnumber(L, u->eco.harvested.energy);
	lua_pushnumber(L, u->eco.harvestStorage.energy);
	return 4;
}

int GetUnitBuildParams(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !IsCBuilder(*u)) return 0;
	const char* key = luaL_checkstring(L, 2);
	if (std::strcmp(key, "buildRange") == 0 || std::strcmp(key, "buildDistance") == 0) {
		lua_pushnumber(L, u->builder.buildDistance);
		return 1;
	}
	if (std::strcmp(key, "buildRange3D") == 0) {
		lua_pushboolean(L, u->builder.range3D);
		return 1;
	}
	return 0;
}

int GetUnitInBuildStance(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !IsCBuilder(*u)) return 0;
	lua_pushboolean(L, S(L).UnitInBuildStance(u->id));
	return 1;
}

int GetUnitNanoPieces(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->def->isBuilder || u->nanoPieces.empty()) return 0;
	lua_createtable(L, int(u->nanoPieces.size()), 0);
	for (size_t p = 0; p < u->nanoPieces.size(); p++) {
		lua_pushnumber(L, u->nanoPieces[p] + 1);
		lua_rawseti(L, -2, int(p + 1));
	}
	return 1;
}

int GetUnitFlanking(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const UnitCombatState& cs = u->cs;
	if (lua_type(L, 2) == LUA_TSTRING) {
		const std::string key = lua_tostring(L, 2);
		if (key == "mode") { lua_pushnumber(L, cs.flankingBonusMode); return 1; }
		if (key == "dir") { PushVec(L, cs.flankingBonusDir); return 3; }
		if (key == "moveFactor") { lua_pushnumber(L, cs.flankingBonusMobilityAdd); return 1; }
		if (key == "minDamage") { lua_pushnumber(L, cs.flankingBonusAvgDamage - cs.flankingBonusDifDamage); return 1; }
		if (key == "maxDamage") { lua_pushnumber(L, cs.flankingBonusAvgDamage + cs.flankingBonusDifDamage); return 1; }
		return 0;
	}
	if (lua_isnoneornil(L, 2)) {
		lua_pushnumber(L, cs.flankingBonusMode);
		lua_pushnumber(L, cs.flankingBonusMobilityAdd);
		lua_pushnumber(L, cs.flankingBonusAvgDamage - cs.flankingBonusDifDamage);
		lua_pushnumber(L, cs.flankingBonusAvgDamage + cs.flankingBonusDifDamage);
		PushVec(L, cs.flankingBonusDir);
		lua_pushnumber(L, cs.flankingBonusMobility);
		return 8;
	}
	return 0;
}

// GetUnitEstimatedPath -> {{x, y, z}, ...}, {starts}: LuaPathFinder::PushPathNodes
// of the ground mover's path (one QTPFS layer: every start is 1)
int GetUnitEstimatedPath(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || u->moveDef == nullptr || u->isAir || u->scriptMoveCtrl) return 0;
	std::vector<Vec3> points;
	S(L).GetUnitPathWayPoints(u->id, points);
	if (points.empty()) return 0;
	lua_createtable(L, int(points.size()), 0);
	for (size_t i = 0; i < points.size(); ++i) {
		PushVecTable(L, points[i]);
		lua_rawseti(L, -2, int(i + 1));
	}
	lua_createtable(L, 3, 0);
	for (int i = 1; i <= 3; i++) { lua_pushnumber(L, 1); lua_rawseti(L, -2, i); }
	return 2;
}

int GetUnitLastAttacker(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const Unit* attacker = S(L).GetUnit(u->cs.lastAttackerId);
	if (attacker == nullptr) return 0;
	lua_pushnumber(L, attacker->id);
	return 1;
}

// GetSolidObjectLastHitPiece: the piece's name (Recoil tests argument 1, the
// object id, for "as an index", which is never a boolean) and the frame
int PushLastHitPiece(lua_State* L, const ModelDef* model, int piece, int frame) {
	if (model == nullptr || piece < 0 || size_t(piece) >= model->pieces.size()) return 0;
	if (lua_isboolean(L, 1) && lua_toboolean(L, 1)) {
		lua_pushnumber(L, piece + 1);
	} else {
		lua_pushlstring(L, model->pieces[size_t(piece)].name.data(), model->pieces[size_t(piece)].name.size());
	}
	lua_pushnumber(L, frame);
	return 2;
}

const ModelDef* UnitModel(lua_State* L, const Unit& u) {
	ScriptLibrary* library = S(L).Scripts().Library();
	return (library != nullptr) ? library->FindModel(u.def->modelName) : nullptr;
}
const ModelDef* FeatureModel(lua_State* L, const Feature& f) {
	ScriptLibrary* library = S(L).Scripts().Library();
	return (library != nullptr && !f.def->model.empty()) ? library->FindModel(f.def->model) : nullptr;
}

int GetUnitLastAttackedPiece(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	return PushLastHitPiece(L, UnitModel(L, *u), u->cs.lastHitPiece, u->cs.lastHitPieceFrame);
}

int GetUnitFeatureSeparation(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const Feature* f = ParseFeature(L, 2);
	if (f == nullptr) return 0;
	const Vec3 pos1 = S(L).GetUnitMidPos(u->id);
	const Vec3 pos2 = S(L).GetFeatureMidPos(f->id);
	lua_pushnumber(L, OptBool(L, 3, false) ? pos1.Distance2D(pos2) : (pos1 - pos2).Length());
	return 1;
}

int GetUnitPieceCollisionVolumeData(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int piece = LuaMinusOne(luaL_checkint(L, 2));
	const CollisionVolume* vol = S(L).GetUnitPieceCollisionVolume(u->id, piece);
	if (vol == nullptr) return 0;
	return PushColVol(L, *vol);
}

// GetFactoryCounts(unitID, count = -1, addCmds = false): PackFactoryCounts over
// the factory's queue, as Recoil packs it (its first run is put at index 2,
// index 1 stays empty, and `n` says how many it counted)
int GetFactoryCounts(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->def->isFactory) return 0;
	const CommandQueue& q = u->queue;
	int count = luaL_optint(L, 2, -1);
	if (count < 0) count = int(q.size());
	const bool noCmds = !OptBool(L, 3, false);
	lua_createtable(L, count + 1, 0);
	int entry = 0, currentCmd = 0, currentCount = 0;
	for (const Command& c : q) {
		if (entry >= count) { currentCount = 0; break; }
		const int cmdId = c.id;
		if (noCmds && cmdId >= 0) continue;
		if (entry == 0) {
			currentCmd = cmdId;
			currentCount = 1;
			entry = 1;
		} else if (cmdId == currentCmd) {
			currentCount++;
		} else {
			entry++;
			lua_createtable(L, 0, 1);
			lua_pushnumber(L, currentCount);
			lua_rawseti(L, -2, -currentCmd);
			lua_rawseti(L, -2, entry);
			currentCmd = cmdId;
			currentCount = 1;
		}
	}
	if (currentCount > 0) {
		entry++;
		lua_createtable(L, 0, 1);
		lua_pushnumber(L, currentCount);
		lua_rawseti(L, -2, -currentCmd);
		lua_rawseti(L, -2, entry);
	}
	lua_pushstring(L, "n");
	lua_pushnumber(L, entry);
	lua_rawset(L, -3);
	return 1;
}

int GetFactoryBuggerOff(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr || !u->def->isFactory) return 0;
	const FactoryState& f = u->factory;
	lua_pushboolean(L, f.boPerform);
	lua_pushnumber(L, f.boOffset);
	lua_pushnumber(L, f.boRadius);
	lua_pushnumber(L, f.boRelHeading);
	lua_pushboolean(L, f.boSherical);
	lua_pushboolean(L, f.boForced);
	return 6;
}

// ---- model pieces ----

const ModelDef* NamedModel(lua_State* L, int index) {
	const std::string name = luaL_optstring(L, index, "");
	if (name.empty()) return nullptr;
	ScriptLibrary* library = S(L).Scripts().Library();
	return (library != nullptr) ? library->FindModel(name) : nullptr;
}

int GetModelRootPiece(lua_State* L) {
	const ModelDef* m = NamedModel(L, 1);
	if (m == nullptr || m->pieces.empty()) return 0;
	lua_pushnumber(L, 1);   // S3DModel::GetRootPieceIndex: piece 0
	return 1;
}
int PushPieceMap(lua_State* L, const ModelDef& m) {
	lua_createtable(L, 0, int(m.pieces.size()));
	for (size_t i = 0; i < m.pieces.size(); i++) {
		lua_pushlstring(L, m.pieces[i].name.data(), m.pieces[i].name.size());
		lua_pushnumber(L, double(i + 1));
		lua_rawset(L, -3);
	}
	return 1;
}
int PushPieceList(lua_State* L, const ModelDef& m) {
	lua_createtable(L, int(m.pieces.size()), 0);
	for (size_t i = 0; i < m.pieces.size(); i++) {
		lua_pushlstring(L, m.pieces[i].name.data(), m.pieces[i].name.size());
		lua_rawseti(L, -2, int(i + 1));
	}
	return 1;
}
int GetModelPieceMap(lua_State* L) { const ModelDef* m = NamedModel(L, 1); return (m == nullptr) ? 0 : PushPieceMap(L, *m); }
int GetModelPieceList(lua_State* L) { const ModelDef* m = NamedModel(L, 1); return (m == nullptr) ? 0 : PushPieceList(L, *m); }

// GetSolidObjectPieceInfoHelper
int PushPieceInfo(lua_State* L, const ModelDef& m, int piece) {
	const ModelPieceDef& op = m.pieces[size_t(piece)];
	lua_createtable(L, 0, 7);
	lua_pushstring(L, "name"); lua_pushlstring(L, op.name.data(), op.name.size()); lua_rawset(L, -3);
	lua_pushstring(L, "parent");
	if (op.parent >= 0) lua_pushlstring(L, m.pieces[size_t(op.parent)].name.data(), m.pieces[size_t(op.parent)].name.size());
	else lua_pushstring(L, "[null]");
	lua_rawset(L, -3);
	lua_pushstring(L, "children");
	lua_createtable(L, int(op.children.size()), 0);
	for (size_t c = 0; c < op.children.size(); c++) {
		const std::string& n = m.pieces[size_t(op.children[c])].name;
		lua_pushlstring(L, n.data(), n.size());
		lua_rawseti(L, -2, int(c + 1));
	}
	lua_rawset(L, -3);
	lua_pushstring(L, "isEmpty"); lua_pushboolean(L, !op.HasGeometryData()); lua_rawset(L, -3);
	lua_pushstring(L, "min"); PushVecTable(L, op.mins); lua_rawset(L, -3);
	lua_pushstring(L, "max"); PushVecTable(L, op.maxs); lua_rawset(L, -3);
	lua_pushstring(L, "offset"); PushVecTable(L, op.offset); lua_rawset(L, -3);
	return 1;
}

// ParseObjectConstLocalModelPiece: argument 2, counted from 1; an invalid one is an argument error
int ParsePieceArg(lua_State* L, size_t count) {
	const int piece = LuaMinusOne(luaL_checkint(L, 2));
	if (piece < 0 || size_t(piece) >= count) return -1;
	return piece;
}

CUnitScript* ScriptOf(lua_State* L, const Unit* u) { return (u != nullptr) ? S(L).UnitScript(u->id) : nullptr; }

int GetUnitRootPiece(lua_State* L) {
	CUnitScript* script = ScriptOf(L, ParseUnit(L, 1));
	if (script == nullptr || script->localModel.pieces.empty()) return 0;
	lua_pushnumber(L, 1);
	return 1;
}

int GetUnitPieceInfo(lua_State* L) {
	CUnitScript* script = ScriptOf(L, ParseUnit(L, 1));
	if (script == nullptr || script->localModel.def == nullptr) return 0;
	const int piece = ParsePieceArg(L, script->localModel.pieces.size());
	if (piece < 0) return 0;
	return PushPieceInfo(L, *script->localModel.def, piece);
}

// LocalModelPiece::GetDirection: the model piece's emit direction
int GetUnitPieceDirection(lua_State* L) {
	CUnitScript* script = ScriptOf(L, ParseUnit(L, 1));
	if (script == nullptr || script->localModel.def == nullptr) return 0;
	const int piece = ParsePieceArg(L, script->localModel.pieces.size());
	if (piece < 0) return 0;
	PushVec(L, script->localModel.def->pieces[size_t(piece)].GetEmitDir());
	return 3;
}

// GetUnitPiecePoseState(unitID, generation?) -> generation, {{visible, m1..m16}, ...}.
// The entity generation of the unit's id: here the id's use count is not
// kept, every unit answers 0.
int GetUnitPiecePoseState(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	CUnitScript* script = ScriptOf(L, u);
	if (script == nullptr) return 0;
	constexpr lua_Integer generation = 0;
	if (!lua_isnoneornil(L, 2)) {
		const lua_Integer expected = luaL_checkinteger(L, 2);
		if (expected < 0 || expected != generation) return 0;
	}
	LocalModel& lm = script->localModel;
	if (lm.def == nullptr || lm.pieces.size() > 1024) return 0;
	lua_pushnumber(L, double(generation));
	lua_createtable(L, int(lm.pieces.size()), 0);
	for (size_t i = 0; i < lm.pieces.size(); ++i) {
		const float* m = lm.GetModelSpaceMatrix(int(i));
		lua_createtable(L, 17, 0);
		lua_pushboolean(L, lm.pieces[i].scriptSetVisible);
		lua_rawseti(L, -2, 1);
		for (int c = 0; c < 16; ++c) {
			lua_pushnumber(L, m[c]);
			lua_rawseti(L, -2, c + 2);
		}
		lua_rawseti(L, -2, int(i + 1));
	}
	return 2;
}

// GetUnitScriptPiece(unitID, scriptPiece?) -> model piece (from 1), or the whole {[scriptPiece] = piece}
int GetUnitScriptPiece(lua_State* L) {
	CUnitScript* script = ScriptOf(L, ParseUnit(L, 1));
	if (script == nullptr) return 0;
	if (!lua_isnumber(L, 2)) {
		lua_newtable(L);
		for (size_t sp = 0; sp < script->pieces.size(); sp++) {
			const int piece = script->ScriptToModel(int(sp));
			if (piece != -1) {
				lua_pushnumber(L, piece + 1);
				lua_rawseti(L, -2, int(sp));
			}
		}
		return 1;
	}
	const int piece = script->ScriptToModel(LuaToInt(L, 2));
	if (piece < 0) return 0;
	lua_pushnumber(L, piece + 1);
	return 1;
}

// GetUnitScriptNames -> {[pieceName] = scriptPiece}
int GetUnitScriptNames(lua_State* L) {
	CUnitScript* script = ScriptOf(L, ParseUnit(L, 1));
	if (script == nullptr || script->localModel.def == nullptr) return 0;
	const ModelDef& m = *script->localModel.def;
	lua_createtable(L, int(script->pieces.size()), 0);
	for (size_t sp = 0; sp < script->pieces.size(); sp++) {
		const int piece = script->pieces[sp];
		if (piece < 0 || size_t(piece) >= m.pieces.size()) continue;
		lua_pushlstring(L, m.pieces[size_t(piece)].name.data(), m.pieces[size_t(piece)].name.size());
		lua_pushnumber(L, double(sp));
		lua_rawset(L, -3);
	}
	return 1;
}

// GetCommandQueue: deprecated GetUnitCommands (registered as its alias)

// ---------------------------------------------------------------------------
// features

int TransferFeature(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const int team = luaL_checkint(L, 2);
	if (!I(L)->TeamExists(team)) return 0;
	S(L).TransferFeature(f->id, team);
	return 0;
}

// CreateFeatureWreck(featureID, wreckLevel = 1, doSmoke = false) -> featureID
int CreateFeatureWreck(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const int wreckLevel = luaL_optint(L, 2, 1) - 1;
	const bool smoke = OptBool(L, 3, false);
	const int id = S(L).CreateFeatureWreck(f->id, wreckLevel, smoke ? 1 : 0);
	if (id < 0) return 0;
	lua_pushinteger(L, id);
	return 1;
}

int SetFeatureMaxHealth(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	S(L).SetFeatureMaxHealth(f->id, LuaToFloat(L, 2));
	return 0;
}

int SetFeatureMass(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	S(L).SetFeatureMass(f->id, float(luaL_checknumber(L, 2)));
	return 0;
}

template <bool fire>
int SetFeatureTime(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const float seconds = float(luaL_checknumber(L, 2));
	if (seconds < 0) return luaL_error(L, fire ? "[%s] 'fireTime' must be >= 0" : "[%s] 'smokeTime' must be >= 0",
	                                   fire ? "SetFeatureFireTime" : "SetFeatureSmokeTime");
	const int frames = int(seconds * float(GAME_SPEED));
	if (fire) S(L).SetFeatureFireTime(f->id, frames); else S(L).SetFeatureSmokeTime(f->id, frames);
	return 0;
}

template <bool fire>
int GetFeatureTime(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	constexpr float INV_GAME_SPEED = 1.0f / float(GAME_SPEED);
	lua_pushnumber(L, float(fire ? f->cs.fireTime : f->cs.smokeTime) * INV_GAME_SPEED);
	return 1;
}

int GetFeatureAllyTeam(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushnumber(L, (f->team >= 0) ? I(L)->AllyTeamOf(f->team) : -1);
	return 1;
}

int GetFeatureMass(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushnumber(L, f->mass);
	return 1;
}

// CFeature::noSelect: the definition's, or what Spring.SetFeatureNoSelect set
bool FeatureNoSelect(lua_State* L, const Feature& f) {
	const Impl::LaneLState& l = I(L)->laneL;
	const auto it = l.featureNoSelect.find(f.id);
	if (it != l.featureNoSelect.end()) return it->second;
	for (const Json& def : I(L)->defsJson[1].array) {
		if (def.Int("id", -1) != f.def->id) continue;
		// (LuaFeatureDefs names fd.selectable "noSelect": the Lua field is
		// selectable, and CFeature::noSelect = !selectable; the probe saw false
		// for a wreck whose FeatureDefs.noSelect is true)
		const Json& v = def["noSelect"];
		return !(v.type == Json::Type::Bool && v.boolean);
	}
	return false;
}

int GetFeatureNoSelect(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	lua_pushboolean(L, FeatureNoSelect(L, *f));
	return 1;
}

int SetFeatureNoSelect(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	I(L)->laneL.featureNoSelect[f->id] = CheckBool(L, 2);
	return 0;
}

// (the Sim tests features' hit volumes whole, never per piece: hitModelPieces
// stays empty, and Recoil answers nothing then)
int GetFeatureLastAttackedPiece(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	return 0;
}

int GetFeatureCollisionVolumeData(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	return PushColVol(L, f->cs.colVol);
}

int GetFeatureSeparation(lua_State* L) {
	const Feature* a = ParseFeature(L, 1);
	if (a == nullptr) return 0;
	const Feature* b = ParseFeature(L, 2);
	if (b == nullptr) return 0;
	const bool flat = lua_isboolean(L, 3) && lua_toboolean(L, 3);
	lua_pushnumber(L, flat ? a->pos.Distance2D(b->pos) : (a->pos - b->pos).Length());
	return 1;
}

// A feature's model unposed (features have no script): its pieces stand at
// their offsets, unturned. LocalModelPiece positions are in the object's
// space with x mirrored, as GetAbsolutePos gives them for units.
Vec3 FeaturePieceOffset(const ModelDef& m, int piece) {
	Vec3 p;
	for (int i = piece; i >= 0; i = m.pieces[size_t(i)].parent) p += m.pieces[size_t(i)].offset;
	return p;
}

int GetFeatureRootPiece(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	const ModelDef* m = (f != nullptr) ? FeatureModel(L, *f) : nullptr;
	if (m == nullptr || m->pieces.empty()) return 0;
	lua_pushnumber(L, 1);
	return 1;
}
int GetFeaturePieceMap(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	const ModelDef* m = (f != nullptr) ? FeatureModel(L, *f) : nullptr;
	return (m == nullptr) ? 0 : PushPieceMap(L, *m);
}
int GetFeaturePieceList(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	const ModelDef* m = (f != nullptr) ? FeatureModel(L, *f) : nullptr;
	return (m == nullptr) ? 0 : PushPieceList(L, *m);
}
int GetFeaturePieceInfo(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	const ModelDef* m = (f != nullptr) ? FeatureModel(L, *f) : nullptr;
	if (m == nullptr) return 0;
	const int piece = ParsePieceArg(L, m->pieces.size());
	return (piece < 0) ? 0 : PushPieceInfo(L, *m, piece);
}
int GetFeaturePiecePosition(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	const ModelDef* m = (f != nullptr) ? FeatureModel(L, *f) : nullptr;
	if (m == nullptr) return 0;
	const int piece = ParsePieceArg(L, m->pieces.size());
	if (piece < 0) return 0;
	const Vec3 p = FeaturePieceOffset(*m, piece);
	PushVec(L, Vec3(-p.x, p.y, p.z));
	return 3;
}
int GetFeaturePieceDirection(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	const ModelDef* m = (f != nullptr) ? FeatureModel(L, *f) : nullptr;
	if (m == nullptr) return 0;
	const int piece = ParsePieceArg(L, m->pieces.size());
	if (piece < 0) return 0;
	PushVec(L, m->pieces[size_t(piece)].GetEmitDir());
	return 3;
}
int GetFeaturePiecePosDir(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	const ModelDef* m = (f != nullptr) ? FeatureModel(L, *f) : nullptr;
	if (m == nullptr) return 0;
	const int piece = ParsePieceArg(L, m->pieces.size());
	if (piece < 0) return 0;
	// LocalModelPiece::GetEmitDirPos of an unturned piece, then the object's space
	const Vec3 off = FeaturePieceOffset(*m, piece);
	const ModelPieceDef& mp = m->pieces[size_t(piece)];
	Vec3 pos = off + mp.GetEmitPos();
	pos = Vec3(-pos.x, pos.y, pos.z);
	Vec3 dir = mp.GetEmitDir();
	dir = Vec3(-dir.x, dir.y, dir.z);
	const Vec3 front = VectorFromHeading(f->heading), up(0.0f, 1.0f, 0.0f), right(-front.z, 0.0f, front.x);
	PushVec(L, f->pos + front * pos.z + right * pos.x + up * pos.y);
	PushVec(L, front * dir.z + right * dir.x + up * dir.y);
	return 6;
}
int GetFeaturePieceMatrix(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	const ModelDef* m = (f != nullptr) ? FeatureModel(L, *f) : nullptr;
	if (m == nullptr) return 0;
	const int piece = ParsePieceArg(L, m->pieces.size());
	if (piece < 0) return 0;
	const Vec3 p = FeaturePieceOffset(*m, piece);
	const float mat[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, p.x, p.y, p.z, 1};
	for (const float v : mat) lua_pushnumber(L, v);
	return 16;
}

// SetFeaturePieceVisible, SetFeaturePieceMatrix, SetFeaturePieceCollisionVolumeData:
// a feature's pieces are drawn, not simulated, here (no per-piece hit volumes
// for features); the arguments are checked and the call counted
int SetFeaturePieceVisible(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	const ModelDef* m = (f != nullptr) ? FeatureModel(L, *f) : nullptr;
	if (m == nullptr) return 0;
	if (ParsePieceArg(L, m->pieces.size()) < 0) return luaL_argerror(L, 2, "invalid piece");
	(void)CheckBool(L, 3);
	return 0;
}
int SetFeaturePieceMatrix(lua_State* L) {
	if (ParseFeature(L, 1) == nullptr) return 0;
	STUB("SetFeaturePieceMatrix");
	return 0;
}
int SetFeaturePieceCollisionVolumeData(lua_State* L) {
	if (ParseFeature(L, 1) == nullptr) return 0;
	STUB("SetFeaturePieceCollisionVolumeData");
	return 0;
}
int GetFeaturePieceCollisionVolumeData(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	STUB("GetFeaturePieceCollisionVolumeData");
	return 0;
}

// ---------------------------------------------------------------------------
// projectiles

// SetPieceProjectileParams(projectileID, explFlags?, spinAngle?, spinSpeed?, spinx?, spiny?, spinz?)
int SetPieceProjectileParams(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || p->type != ProjectileType::Piece) return 0;
	const int explFlags = luaL_optint(L, 2, p->explFlags);
	const float spinAngle = OptFloat(L, 3, p->spinAngle);
	const float spinSpeed = OptFloat(L, 4, p->spinSpeed);
	const float spin[3] = {OptFloat(L, 5, p->spinVec.x), OptFloat(L, 6, p->spinVec.y), OptFloat(L, 7, p->spinVec.z)};
	S(L).SetPieceProjectileParams(p->id, &explFlags, &spinAngle, &spinSpeed, spin);
	return 0;
}

int GetPieceProjectileParams(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || p->type != ProjectileType::Piece) return 0;
	lua_pushnumber(L, p->explFlags);
	lua_pushnumber(L, p->spinAngle);
	lua_pushnumber(L, p->spinSpeed);
	PushVec(L, p->spinVec);
	return 6;
}

// GetPieceProjectileName: the model piece the dying unit threw
int GetPieceProjectileName(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || p->type != ProjectileType::Piece) return 0;
	const UnitDef* ud = S(L).Defs().Find(p->ownerDefId);
	ScriptLibrary* library = S(L).Scripts().Library();
	const ModelDef* m = (ud != nullptr && library != nullptr) ? library->FindModel(ud->modelName) : nullptr;
	const Unit* owner = S(L).GetUnit(p->ownerId);
	CUnitScript* script = (owner != nullptr) ? S(L).UnitScript(owner->id) : nullptr;
	const int piece = (script != nullptr) ? script->ScriptToModel(p->piece) : -1;
	if (m == nullptr || piece < 0 || size_t(piece) >= m->pieces.size()) return 0;
	lua_pushlstring(L, m->pieces[size_t(piece)].name.data(), m->pieces[size_t(piece)].name.size());
	return 1;
}

int GetProjectileGravity(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	lua_pushnumber(L, p->myGravity);
	return 1;
}

int GetProjectileAllyTeamID(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || p->allyTeam < 0) return 0;
	lua_pushnumber(L, p->allyTeam);
	return 1;
}

// GetAllProjectiles(excludeWeapon = false, excludePiece = false): every synced
// projectile in the handler's order
int GetAllProjectiles(lua_State* L) {
	const bool excludeWeapon = OptBool(L, 1, false);
	const bool excludePiece = OptBool(L, 2, false);
	std::vector<int> ids;
	for (const Projectile& p : S(L).Projectiles()) {
		if (p.weapon && excludeWeapon) continue;
		if (p.type == ProjectileType::Piece && excludePiece) continue;
		ids.push_back(p.id);
	}
	lua_createtable(L, int(ids.size()), 0);
	for (size_t i = 0; i < ids.size(); ++i) {
		lua_pushinteger(L, ids[i]);
		lua_rawseti(L, -2, int(i + 1));
	}
	return 1;
}

// ---------------------------------------------------------------------------
// misc

// ClosestBuildPos(teamID, unitDefID, x, y, z, searchRadius, minDistance, facing)
int ClosestBuildPos(lua_State* L) {
	const int teamId = luaL_checkint(L, 1);
	const int udefId = luaL_checkint(L, 2);
	const float searchRadius = LuaToFloat(L, 6);
	const int minDistance = int(LuaToFloat(L, 7));
	const int buildFacing = luaL_checkint(L, 8);
	const Vec3 worldPos(LuaToFloat(L, 3), LuaToFloat(L, 4), LuaToFloat(L, 5));
	PushVec(L, S(L).ClosestBuildPos(teamId, udefId, worldPos, searchRadius, minDistance, buildFacing));
	return 3;
}

// GetClosestValidPosition: "FIXME -- finish this" in Recoil: answers nothing
int GetClosestValidPosition(lua_State*) { return 0; }

}  // namespace

void LuaHost::Impl::RegisterObjectsApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	// units: LuaSyncedCtrl
	reg("SetUnitCosts", SetUnitCosts);
	reg("SetUnitStorage", SetUnitStorage);
	reg("SetUnitMaxHealth", SetUnitMaxHealth);
	reg("SetUnitMetalExtraction", SetUnitMetalExtraction);
	reg("SetUnitHarvestStorage", SetUnitHarvestStorage);
	reg("SetUnitBuildParams", SetUnitBuildParams);
	reg("SetUnitFlanking", SetUnitFlanking);
	reg("GetUnitPhysicalState", GetUnitPhysicalState);
	reg("SetUnitPhysicalStateBit", SetUnitPhysicalStateBit);
	reg("SetUnitMoveGoal", SetUnitMoveGoal);
	reg("SetUnitLandGoal", SetUnitLandGoal);
	reg("ClearUnitGoal", ClearUnitGoal);
	reg("SetUnitBuildeeRadius", SetUnitBuildeeRadius);
	reg("SetUnitPosition", SetUnitPosition);
	reg("SetUnitHeadingAndUpDir", SetUnitHeadingAndUpDir);
	reg("SetFactoryBuggerOff", SetFactoryBuggerOff);
	reg("BuggerOff", BuggerOff);
	reg("UnitFinishCommand", UnitFinishCommand);
	reg("ForceUnitCollisionUpdate", ForceUnitCollisionUpdate);
	reg("SetUnitUseAirLos", SetUnitUseAirLos);
	reg("CreateUnitWreck", CreateUnitWreck);
	reg("SetUnitPieceVisible", SetUnitPieceVisible);
	reg("SpawnSFX", SpawnSFX);
	// units: LuaSyncedRead
	reg("GetUnitCosts", GetUnitCosts);
	reg("GetUnitCostTable", GetUnitCostTable);
	reg("GetTeamUnitsSorted", GetTeamUnitsSorted);
	reg("GetTeamUnitsCounts", GetTeamUnitsCounts);
	reg("GetUnitsInPlanes", GetUnitsInPlanes);
	reg("GetUnitArrayCentroid", GetUnitArrayCentroid);
	reg("GetUnitMapCentroid", GetUnitMapCentroid);
	reg("GetUnitNearestAlly", GetUnitNearestAlly);
	reg("GetUnitMoveDefID", GetUnitMoveDefID);
	reg("GetUnitStorage", GetUnitStorage);
	reg("GetUnitMaxRange", GetUnitMaxRange);
	reg("GetUnitBuildeeRadius", GetUnitBuildeeRadius);
	reg("GetUnitMass", GetUnitMass);
	reg("GetUnitVectors", GetUnitVectors);
	reg("GetUnitEffectiveBuildRange", GetUnitEffectiveBuildRange);
	reg("GetUnitCurrentBuildPower", GetUnitCurrentBuildPower);
	reg("GetUnitHarvestStorage", GetUnitHarvestStorage);
	reg("GetUnitBuildParams", GetUnitBuildParams);
	reg("GetUnitInBuildStance", GetUnitInBuildStance);
	reg("GetUnitNanoPieces", GetUnitNanoPieces);
	reg("GetUnitFlanking", GetUnitFlanking);
	reg("GetUnitEstimatedPath", GetUnitEstimatedPath);
	reg("GetUnitLastAttacker", GetUnitLastAttacker);
	reg("GetUnitLastAttackedPiece", GetUnitLastAttackedPiece);
	reg("GetUnitFeatureSeparation", GetUnitFeatureSeparation);
	reg("GetUnitPieceCollisionVolumeData", GetUnitPieceCollisionVolumeData);
	reg("GetFactoryCounts", GetFactoryCounts);
	reg("GetFactoryBuggerOff", GetFactoryBuggerOff);
	reg("GetModelRootPiece", GetModelRootPiece);
	reg("GetModelPieceMap", GetModelPieceMap);
	reg("GetModelPieceList", GetModelPieceList);
	reg("GetUnitRootPiece", GetUnitRootPiece);
	reg("GetUnitPieceInfo", GetUnitPieceInfo);
	reg("GetUnitPieceDirection", GetUnitPieceDirection);
	reg("GetUnitPiecePoseState", GetUnitPiecePoseState);
	reg("GetUnitScriptPiece", GetUnitScriptPiece);
	reg("GetUnitScriptNames", GetUnitScriptNames);
	// GetCommandQueue: the same function as GetUnitCommands
	lua_pushstring(L, "GetUnitCommands");
	lua_rawget(L, -2);
	if (lua_isfunction(L, -1)) {
		lua_pushstring(L, "GetCommandQueue");
		lua_insert(L, -2);
		lua_rawset(L, -3);
	} else {
		lua_pop(L, 1);
	}
	// features
	reg("TransferFeature", TransferFeature);
	reg("CreateFeatureWreck", CreateFeatureWreck);
	reg("SetFeatureMaxHealth", SetFeatureMaxHealth);
	reg("SetFeatureMass", SetFeatureMass);
	reg("SetFeatureFireTime", SetFeatureTime<true>);
	reg("SetFeatureSmokeTime", SetFeatureTime<false>);
	reg("GetFeatureFireTime", GetFeatureTime<true>);
	reg("GetFeatureSmokeTime", GetFeatureTime<false>);
	reg("GetFeatureAllyTeam", GetFeatureAllyTeam);
	reg("GetFeatureMass", GetFeatureMass);
	reg("GetFeatureNoSelect", GetFeatureNoSelect);
	reg("SetFeatureNoSelect", SetFeatureNoSelect);
	reg("GetFeatureLastAttackedPiece", GetFeatureLastAttackedPiece);
	reg("GetFeatureCollisionVolumeData", GetFeatureCollisionVolumeData);
	reg("GetFeaturePieceCollisionVolumeData", GetFeaturePieceCollisionVolumeData);
	reg("GetFeatureSeparation", GetFeatureSeparation);
	reg("GetFeatureRootPiece", GetFeatureRootPiece);
	reg("GetFeaturePieceMap", GetFeaturePieceMap);
	reg("GetFeaturePieceList", GetFeaturePieceList);
	reg("GetFeaturePieceInfo", GetFeaturePieceInfo);
	reg("GetFeaturePiecePosition", GetFeaturePiecePosition);
	reg("GetFeaturePieceDirection", GetFeaturePieceDirection);
	reg("GetFeaturePiecePosDir", GetFeaturePiecePosDir);
	reg("GetFeaturePieceMatrix", GetFeaturePieceMatrix);
	reg("SetFeaturePieceVisible", SetFeaturePieceVisible);
	reg("SetFeaturePieceMatrix", SetFeaturePieceMatrix);
	reg("SetFeaturePieceCollisionVolumeData", SetFeaturePieceCollisionVolumeData);
	// projectiles
	// (SetProjectileIsIntercepted, UnitWeaponFire, SetProjectileIgnoreTrackingError: lane W, api_weapon_lane.cpp)
	reg("SetPieceProjectileParams", SetPieceProjectileParams);
	reg("GetPieceProjectileParams", GetPieceProjectileParams);
	reg("GetPieceProjectileName", GetPieceProjectileName);
	reg("GetProjectileGravity", GetProjectileGravity);
	reg("GetProjectileAllyTeamID", GetProjectileAllyTeamID);
	reg("GetAllProjectiles", GetAllProjectiles);
	// misc
	reg("ClosestBuildPos", ClosestBuildPos);
	reg("GetClosestValidPosition", GetClosestValidPosition);
	lua_pop(L, 1);
}

}  // namespace barsim::lua
