// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Spring calls BAR's gadgets make in long matches (LuaSyncedRead.cpp,
// LuaSyncedCtrl.cpp): experience, worker tasks, build speeds, weapon tests,
// spatial feature queries, model dimensions, projectile lifetimes.
#include "host_impl.h"

#include "barsim/unit_script.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace barsim::lua {

namespace {

using Impl = LuaHost::Impl;

inline Sim& S(lua_State* L) { return *Impl::Get(L)->sim; }

const Unit* ParseUnit(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return S(L).GetUnit(LuaToInt(L, index));
}

void Field(lua_State* L, const char* name, float value) {
	lua_pushnumber(L, value);
	lua_setfield(L, -2, name);
}

void PushIds(lua_State* L, const std::vector<int>& ids) {
	lua_createtable(L, int(ids.size()), 0);
	for (size_t i = 0; i < ids.size(); ++i) {
		lua_pushnumber(L, ids[i]);
		lua_rawseti(L, -2, int(i) + 1);
	}
}

// ---- LuaSyncedRead -------------------------------------------------------------

int GetUnitExperience(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushnumber(L, u->cs.experience);
	lua_pushnumber(L, u->limExperience);
	return 2;
}

// GetBuilderWorkerTask / GetFactoryWorkerTask
int GetUnitWorkerTask(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const auto pushBuild = [&](int buildeeId) {
		const Unit* buildee = S(L).GetUnit(buildeeId);
		if (buildee == nullptr) return 0;
		lua_pushnumber(L, buildee->beingBuilt ? -buildee->def->id : CMD_REPAIR);
		lua_pushnumber(L, buildee->id);
		return 2;
	};
	if (u->def->isFactory) return pushBuild(u->factory.curBuild);
	if (!u->def->isBuilder) return 0;

	const BuilderState& b = u->builder;
	if (b.curBuild >= 0) return pushBuild(b.curBuild);
	if (b.curCapture >= 0) {
		lua_pushnumber(L, CMD_CAPTURE);
		lua_pushnumber(L, b.curCapture);
		return 2;
	}
	if (b.curResurrect >= 0) {
		lua_pushnumber(L, CMD_RESURRECT);
		lua_pushnumber(L, b.curResurrect + RECOIL_MAX_UNITS);
		return 2;
	}
	if (b.reclaimingUnit ? (b.curReclaimUnit >= 0) : (b.curReclaimFeature >= 0)) {
		lua_pushnumber(L, CMD_RECLAIM);
		lua_pushnumber(L, b.reclaimingUnit ? b.curReclaimUnit : (b.curReclaimFeature + RECOIL_MAX_UNITS));
		return 2;
	}
	if (b.helpTerraform >= 0 || b.terraforming) {
		lua_pushnumber(L, CMD_RESTORE);
		return 1;
	}
	return 0;
}

int GetProjectileTimeToLive(lua_State* L) {
	const Projectile* p = nullptr;
	const int id = luaL_checkint(L, 1);
	for (const Projectile& q : S(L).Projectiles()) if (q.id == id) { p = &q; break; }
	if (p == nullptr || p->type == ProjectileType::Piece) return 0;
	lua_pushnumber(L, p->ttl);
	return 1;
}

// S3DModel's bounds: every piece's box at its place in the unposed model
int GetUnitDefDimensions(lua_State* L) {
	const UnitDef* ud = S(L).Defs().Find(luaL_checkint(L, 1));
	if (ud == nullptr) return 0;
	const ModelDef* model = S(L).FindScriptModel(ud->modelName);
	if (model == nullptr) {
		// (not an .s3o: the bounds as UnitDefs shows them)
		const std::vector<Json>& defs = Impl::Get(L)->defsJson[0].array;
		for (const Json& def : defs) {
			if (def.Int("id", -1) != ud->id || !def["model"].IsObject()) continue;
			lua_createtable(L, 0, 11);
			Field(L, "height", def.Float("height", 0.0f));
			Field(L, "radius", def.Float("radius", 0.0f));
			for (const char* key : {"midx", "minx", "maxx", "midy", "miny", "maxy", "midz", "minz", "maxz"}) Field(L, key, def["model"].Float(key, 0.0f));
			return 1;
		}
		Impl::Get(L)->NoteGap("Spring.GetUnitDefDimensions(no model)", true);
		return 0;
	}
	Vec3 mins(10000.0f, 10000.0f, 10000.0f), maxs(-10000.0f, -10000.0f, -10000.0f);
	std::vector<Vec3> offsets(model->pieces.size());
	for (size_t i = 0; i < model->pieces.size(); ++i) {
		const ModelPieceDef& piece = model->pieces[i];
		offsets[i] = piece.offset + ((piece.parent >= 0) ? offsets[size_t(piece.parent)] : Vec3());
		const Vec3 lo = offsets[i] + piece.mins, hi = offsets[i] + piece.maxs;
		mins = Vec3(std::min(mins.x, lo.x), std::min(mins.y, lo.y), std::min(mins.z, lo.z));
		maxs = Vec3(std::max(maxs.x, hi.x), std::max(maxs.y, hi.y), std::max(maxs.z, hi.z));
	}
	lua_createtable(L, 0, 11);
	Field(L, "height", model->height);
	Field(L, "radius", model->radius);
	Field(L, "midx", model->mid.x);
	Field(L, "minx", mins.x);
	Field(L, "maxx", maxs.x);
	Field(L, "midy", model->mid.y);
	Field(L, "miny", mins.y);
	Field(L, "maxy", maxs.y);
	Field(L, "midz", model->mid.z);
	Field(L, "minz", mins.z);
	Field(L, "maxz", maxs.z);
	return 1;
}

int GetFeaturesInRectangle(lua_State* L) {
	const Vec3 mins(float(luaL_checknumber(L, 1)), 0.0f, float(luaL_checknumber(L, 2)));
	const Vec3 maxs(float(luaL_checknumber(L, 3)), 0.0f, float(luaL_checknumber(L, 4)));
	std::vector<int> ids;
	S(L).GetFeaturesInRectangle(mins, maxs, ids);
	PushIds(L, ids);
	return 1;
}

int GetFeaturesInSphere(lua_State* L) {
	const Vec3 pos(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)));
	std::vector<int> ids;
	S(L).GetFeaturesInRadius(pos, float(luaL_checknumber(L, 4)), true, ids);
	PushIds(L, ids);
	return 1;
}

int GetFeaturesInCylinder(lua_State* L) {
	const Vec3 pos(float(luaL_checknumber(L, 1)), 0.0f, float(luaL_checknumber(L, 2)));
	std::vector<int> ids;
	S(L).GetFeaturesInRadius(pos, float(luaL_checknumber(L, 3)), false, ids);
	PushIds(L, ids);
	return 1;
}

// GetUnitWeaponTryTarget / TestTarget / TestRange (unit, weapon, target unit |
// x, y, z)
template <Sim::WeaponTest test>
int WeaponTestCall(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	int target = -1;
	Vec3 pos;
	if (lua_gettop(L) >= 5) {
		pos = Vec3(float(luaL_optnumber(L, 3, 0.0)), float(luaL_optnumber(L, 4, 0.0)), float(luaL_optnumber(L, 5, 0.0)));
	} else {
		const Unit* enemy = ParseUnit(L, 3);
		if (enemy == nullptr) return 0;
		target = enemy->id;
	}
	bool answer = false;
	if (!S(L).TestUnitWeapon(u->id, LuaMinusOne(luaL_checkint(L, 2)), test, target, pos, nullptr, answer)) return 0;
	lua_pushboolean(L, answer);
	return 1;
}

int GetUnitWeaponHaveFreeLineOfFire(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const int args = lua_gettop(L);
	int targetArg = 0;
	bool haveSrc = (args == 5 || args == 6 || args == 8);
	if (args == 3) targetArg = 3; else if (args == 6) targetArg = 6; else if (args != 5 && args != 8) return 0;
	const auto vec = [&](int at) { return Vec3(float(luaL_optnumber(L, at, 0.0)), float(luaL_optnumber(L, at + 1, 0.0)), float(luaL_optnumber(L, at + 2, 0.0))); };
	const Vec3 src = haveSrc ? vec(3) : Vec3();
	const Vec3 pos = (args == 8) ? vec(6) : Vec3();
	int target = -1;
	if (targetArg != 0) {
		const Unit* enemy = ParseUnit(L, targetArg);
		if (enemy == nullptr) return 0;
		target = enemy->id;
	}
	bool answer = false;
	if (!S(L).TestUnitWeapon(u->id, LuaMinusOne(luaL_checkint(L, 2)), Sim::WeaponTest::HaveFreeLineOfFire, target, pos, haveSrc ? &src : nullptr, answer)) return 0;
	lua_pushboolean(L, answer);
	return 1;
}

// ---- LuaSyncedCtrl -------------------------------------------------------------

int SetExperienceGrade(lua_State* L) {
	S(L).SetExperienceGrade(float(luaL_checknumber(L, 1)));
	return 0;
}

template <bool add>
int SetUnitExperience(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u != nullptr) S(L).SetUnitExperience(u->id, float(luaL_checknumber(L, 2)), add);
	return 0;
}

int SetUnitMaxRange(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u != nullptr) S(L).SetUnitMaxRange(u->id, float(luaL_checknumber(L, 2)));
	return 0;
}

int SetUnitBuildSpeed(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	float values[6];
	const float* speeds[6] = {};
	values[0] = float(luaL_checknumber(L, 2));
	speeds[0] = &values[0];
	for (int i = 1; i < 6; ++i) {
		if (!lua_isnumber(L, i + 2)) continue;
		values[i] = LuaToFloat(L, i + 2);
		speeds[i] = &values[i];
	}
	S(L).SetUnitBuildSpeed(u->id, speeds);
	return 0;
}

constexpr float MAX_EXPLOSION_IMPULSE = 1000.0f;

Vec3 ImpulseAt(lua_State* L, int at, bool required) {
	const auto num = [&](int i) {
		const float v = required ? float(luaL_checknumber(L, i)) : float(luaL_optnumber(L, i, 0.0));
		return std::clamp(v, -MAX_EXPLOSION_IMPULSE, MAX_EXPLOSION_IMPULSE);
	};
	const float x = num(at), y = num(at + 1), z = num(at + 2);
	return Vec3(x, y, z);
}

int AddUnitImpulse(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u != nullptr) S(L).AddUnitImpulse(u->id, ImpulseAt(L, 2, true));
	return 0;
}

int SetFeatureResurrect(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	Sim& sim = S(L);
	const int id = LuaToInt(L, 1);
	bool setDef = false;
	int defId = -1;
	if (!lua_isnoneornil(L, 2)) {
		setDef = true;
		if (lua_type(L, 2) == LUA_TNUMBER) {
			defId = LuaToInt(L, 2);
		} else if (lua_isstring(L, 2)) {
			const UnitDef* ud = sim.Defs().FindByName(lua_tostring(L, 2));
			defId = (ud != nullptr) ? ud->id : -1;
		}
	}
	int facing = -1;
	if (lua_isnumber(L, 3)) {
		facing = std::max(0, LuaToInt(L, 3)) % 4;
	} else if (lua_isstring(L, 3)) {
		const char c = lua_tostring(L, 3)[0];
		facing = (c == 's' || c == 'S') ? 0 : (c == 'e' || c == 'E') ? 1 : (c == 'n' || c == 'N') ? 2 : 3;
	}
	const float progress = lua_isnumber(L, 4) ? std::clamp(LuaToFloat(L, 4), 0.0f, 1.0f) : -1.0f;
	sim.SetFeatureResurrect(id, setDef, defId, facing, progress);
	return 0;
}

int GetFeatureResurrect(lua_State* L) {
	const Feature* f = lua_isnumber(L, 1) ? S(L).GetFeature(LuaToInt(L, 1)) : nullptr;
	if (f == nullptr) return 0;
	lua_pushstring(L, (f->cs.udef != nullptr) ? f->cs.udef->name.c_str() : "");
	lua_pushnumber(L, f->cs.buildFacing);
	lua_pushnumber(L, f->cs.resurrectProgress);
	return 3;
}

int TestMoveOrder(lua_State* L) {
	const int defId = luaL_checkint(L, 1);
	const UnitDef* ud = S(L).Defs().Find(defId);
	bool answer = false;
	if (ud != nullptr) {
		const Vec3 pos(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4)));
		const Vec3 dir(float(luaL_optnumber(L, 5, 0.0)), float(luaL_optnumber(L, 6, 0.0)), float(luaL_optnumber(L, 7, 0.0)));
		const auto flag = [&](int at, bool def) { return lua_isboolean(L, at) ? bool(lua_toboolean(L, at)) : def; };
		answer = S(L).TestMoveOrder(defId, pos, dir, flag(8, true), flag(9, true), flag(10, false));
	}
	lua_pushboolean(L, answer);
	return 1;
}

int TransferUnit(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	Sim& sim = S(L);
	const int newTeam = luaL_checkint(L, 2);
	if (sim.GetTeam(newTeam) == nullptr) return 0;
	const int id = u->id, oldTeam = u->team;
	if (sim.GetTeam(oldTeam) == nullptr) return 0;
	const bool given = lua_isboolean(L, 3) ? lua_toboolean(L, 3) : true;
	const bool adjustUnitLimit = lua_isboolean(L, 4) && lua_toboolean(L, 4);
	static int depth = 0;
	if (depth >= 16) return luaL_error(L, "TransferUnit() recursion is not permitted, max depth: %d", 16);
	++depth;
	const auto adjust = [&](int delta) {
		sim.SetTeamMaxUnits(newTeam, sim.GetTeam(newTeam)->maxUnits + delta);
		sim.SetTeamMaxUnits(oldTeam, sim.GetTeam(oldTeam)->maxUnits - delta);
	};
	if (adjustUnitLimit) adjust(1);
	const bool done = sim.ChangeUnitTeam(id, newTeam, !given);
	if (adjustUnitLimit && !done) adjust(-1);
	--depth;
	lua_pushboolean(L, done);
	return 1;
}

int ShareTeamResource(lua_State* L) {
	const int from = luaL_checkint(L, 1), to = luaL_checkint(L, 2);
	const char* type = luaL_checkstring(L, 3);
	if (S(L).GetTeam(from) == nullptr || S(L).GetTeam(to) == nullptr)
		return luaL_error(L, "Incorrect arguments to ShareTeamResource(teamID1, teamID2, type, amount)");
	S(L).ShareTeamResource(from, to, type[0], float(luaL_checknumber(L, 4)));
	return 0;
}

int AddFeatureDamage(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	const int id = LuaToInt(L, 1);
	S(L).AddFeatureDamage(id, float(luaL_checknumber(L, 2)), luaL_optint(L, 3, 0), luaL_optint(L, 4, -1), luaL_optint(L, 5, -1), ImpulseAt(L, 6, false));
	return 0;
}

}  // namespace

void LuaHost::Impl::RegisterMatchApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("GetUnitExperience", GetUnitExperience);
	reg("GetUnitWorkerTask", GetUnitWorkerTask);
	reg("GetProjectileTimeToLive", GetProjectileTimeToLive);
	reg("GetUnitDefDimensions", GetUnitDefDimensions);
	reg("GetFeaturesInRectangle", GetFeaturesInRectangle);
	reg("GetFeaturesInSphere", GetFeaturesInSphere);
	reg("GetFeaturesInCylinder", GetFeaturesInCylinder);
	reg("GetUnitWeaponTryTarget", WeaponTestCall<Sim::WeaponTest::TryTarget>);
	reg("GetUnitWeaponTestTarget", WeaponTestCall<Sim::WeaponTest::TestTarget>);
	reg("GetUnitWeaponTestRange", WeaponTestCall<Sim::WeaponTest::TestRange>);
	reg("GetUnitWeaponHaveFreeLineOfFire", GetUnitWeaponHaveFreeLineOfFire);
	reg("SetExperienceGrade", SetExperienceGrade);
	reg("SetUnitExperience", SetUnitExperience<false>);
	reg("AddUnitExperience", SetUnitExperience<true>);
	reg("SetUnitMaxRange", SetUnitMaxRange);
	reg("SetUnitBuildSpeed", SetUnitBuildSpeed);
	reg("AddUnitImpulse", AddUnitImpulse);
	reg("AddFeatureDamage", AddFeatureDamage);
	reg("TransferUnit", TransferUnit);
	reg("TestMoveOrder", TestMoveOrder);
	reg("GetFeatureResurrect", GetFeatureResurrect);
	reg("SetFeatureResurrect", SetFeatureResurrect);
	reg("ShareTeamResource", ShareTeamResource);
	lua_pop(L, 1);
}

}  // namespace barsim::lua

// CLuaHandle::UnitExperience: unitID, unitDefID, unitTeam, experience, oldExperience
void barsim::lua::LuaHost::UnitExperience(int unitId, float oldExperience) {
	Impl& s = *impl_;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("UnitExperience")) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, unit->team);
	lua_pushnumber(s.L, unit->cs.experience);
	lua_pushnumber(s.L, oldExperience);
	s.Call("UnitExperience", 5, 0);
}

// CSyncedLuaHandle::AllowUnitTransfer
bool barsim::lua::LuaHost::AllowUnitTransfer(int unitId, int newTeam, bool capture) {
	Impl& s = *impl_;
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("AllowUnitTransfer")) return true;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, unit->team);
	lua_pushnumber(s.L, newTeam);
	lua_pushboolean(s.L, capture);
	if (!s.Call("AllowUnitTransfer", 5, 1)) return true;
	const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : true;
	lua_pop(s.L, 1);
	return allow;
}

// CSyncedLuaHandle::AllowUnitCaptureStep: builderID, builderTeam, unitID, unitDefID, part
bool barsim::lua::LuaHost::AllowUnitCaptureStep(int builderId, int unitId, float part) {
	Impl& s = *impl_;
	const Unit* builder = s.sim->GetUnit(builderId);
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || builder == nullptr || unit == nullptr || !s.PushCallin("AllowUnitCaptureStep")) return true;
	lua_pushnumber(s.L, builder->id);
	lua_pushnumber(s.L, builder->team);
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, part);
	if (!s.Call("AllowUnitCaptureStep", 5, 1)) return true;
	const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : true;
	lua_pop(s.L, 1);
	return allow;
}

// CLuaHandle::UnitTaken: unitID, unitDefID, oldTeam, newTeam
void barsim::lua::LuaHost::UnitTaken(int unitId, int oldTeam, int newTeam) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { UnitTaken(unitId, oldTeam, newTeam); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr || !s.PushCallin("UnitTaken")) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, oldTeam);
	lua_pushnumber(s.L, newTeam);
	s.Call("UnitTaken", 4, 0);
}

// CUnitHandler::ChangeUnitTeam, then CLuaHandle::UnitGiven: unitID, unitDefID,
// newTeam, oldTeam
void barsim::lua::LuaHost::UnitGiven(int unitId, int oldTeam, int newTeam) {
	Impl& s = *impl_;
	const UnsyncedAfter again(s, [&, this] { UnitGiven(unitId, oldTeam, newTeam); });
	const Unit* unit = s.sim->GetUnit(unitId);
	if (!s.ready || unit == nullptr) return;
	if (!s.inUnsynced) s.TeamUnitAdded(unitId, newTeam);
	const auto extra = s.unitExtra.find(unitId);
	if (extra != s.unitExtra.end()) extra->second.neutral = false;
	if (!s.PushCallin("UnitGiven")) return;
	lua_pushnumber(s.L, unit->id);
	lua_pushnumber(s.L, unit->def->id);
	lua_pushnumber(s.L, newTeam);
	lua_pushnumber(s.L, oldTeam);
	s.Call("UnitGiven", 4, 0);
}

// CSyncedLuaHandle::ResourceExcess (UPSTREAM-SYNC 3f7e6497b, 2026.09.03): { [teamID] = {metal,
// energy} }, the frame's excess of every team; true takes it over from the engine
bool barsim::lua::LuaHost::ResourceExcess(const TeamExcesses& excesses) {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("ResourceExcess")) return false;
	lua_createtable(s.L, int(excesses.size()), 1);
	for (const auto& [teamID, excess] : excesses) {
		lua_createtable(s.L, SResourcePack::MAX_RESOURCES, 0);
		for (int i = 0; i < SResourcePack::MAX_RESOURCES; ++i) {
			lua_pushnumber(s.L, excess[i]);
			lua_rawseti(s.L, -2, i + 1);
		}
		lua_rawseti(s.L, -2, teamID);
	}
	if (!s.Call("ResourceExcess", 1, 1)) return false;
	const bool handled = lua_isboolean(s.L, -1) && lua_toboolean(s.L, -1) != 0;
	lua_pop(s.L, 1);
	return handled;
}

// CSyncedLuaHandle::AllowResourceTransfer
bool barsim::lua::LuaHost::AllowResourceTransfer(int fromTeam, int toTeam, char type, float amount) {
	Impl& s = *impl_;
	if (!s.ready || !s.PushCallin("AllowResourceTransfer")) return true;
	lua_pushnumber(s.L, fromTeam);
	lua_pushnumber(s.L, toTeam);
	const char name[2] = {type, 0};
	lua_pushstring(s.L, name);
	lua_pushnumber(s.L, amount);
	if (!s.Call("AllowResourceTransfer", 4, 1)) return true;
	const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : true;
	lua_pop(s.L, 1);
	return allow;
}

bool barsim::lua::LuaHost::TeamUnitOrder(int team, std::vector<int>& out) {
	Impl& s = *impl_;
	if (!s.ready) return false;
	out = s.TeamUnits(team);
	return true;
}
