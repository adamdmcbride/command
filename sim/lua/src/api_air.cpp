// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The part of Recoil's Lua API that is about aircraft: Spring.GetUnitMoveTypeData
// (LuaSyncedRead), Spring.MoveCtrl.SetAirMoveTypeData and
// SetGunshipMoveTypeData (LuaSyncedMoveCtrl), Spring.SetUnitCrashing and
// Spring.GetSmoothMeshHeight. What an engine call does with a mover of another
// kind (luaL_error) is kept: BAR's gadgets call some of these through pcall.
#include "host_impl.h"

#include <cstring>
#include <string>

namespace barsim::lua {

namespace {

Sim& S(lua_State* L) { return *LuaHost::Impl::Get(L)->sim; }

const Unit* ParseUnit(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return S(L).GetUnit(LuaToInt(L, index));
}

void Num(lua_State* L, const char* key, float v) { lua_pushstring(L, key); lua_pushnumber(L, v); lua_rawset(L, -3); }
void Bool(lua_State* L, const char* key, bool v) { lua_pushstring(L, key); lua_pushboolean(L, v); lua_rawset(L, -3); }
void Str(lua_State* L, const char* key, const char* v) { lua_pushstring(L, key); lua_pushstring(L, v); lua_rawset(L, -3); }

const char* StateName(AircraftState s) {
	switch (s) {
		case AircraftState::Landed: return "landed";
		case AircraftState::Flying: return "flying";
		case AircraftState::Landing: return "landing";
		case AircraftState::Crashing: return "crashing";
		case AircraftState::Takeoff: return "takeoff";
		case AircraftState::Hovering: return "hovering";
	}
	return "landed";
}

// LuaSyncedRead::GetUnitMoveTypeData
int GetUnitMoveTypeData(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	const GroundMover& m = u->mover;
	constexpr float GS = float(GAME_SPEED);

	lua_newtable(L);
	Num(L, "maxSpeed", m.maxSpeed * GS);
	Num(L, "maxWantedSpeed", m.maxWantedSpeed * GS);
	Num(L, "goalx", m.goalPos.x);
	Num(L, "goaly", m.goalPos.y);
	Num(L, "goalz", m.goalPos.z);
	Str(L, "progressState", (m.progress == MoveProgress::Done) ? "done" : (m.progress == MoveProgress::Active) ? "active" : "failed");

	if (u->scriptMoveCtrl) {
		Str(L, "name", "script");
		return 1;
	}
	if (u->moveDef != nullptr) {
		Str(L, "name", "ground");
		Num(L, "turnRate", m.turnRate);
		Num(L, "accRate", m.accRate);
		Num(L, "decRate", m.decRate);
		Num(L, "maxReverseSpeed", m.maxReverseSpeed * GS);
		Num(L, "wantedSpeed", m.wantedSpeed * GS);
		Num(L, "currentSpeed", m.currentSpeed * GS);
		Num(L, "goalRadius", m.goalRadius);
		Num(L, "currwaypointx", m.currWayPoint.x);
		Num(L, "currwaypointy", m.currWayPoint.y);
		Num(L, "currwaypointz", m.currWayPoint.z);
		Num(L, "nextwaypointx", m.nextWayPoint.x);
		Num(L, "nextwaypointy", m.nextWayPoint.y);
		Num(L, "nextwaypointz", m.nextWayPoint.z);
		Num(L, "requestedSpeed", 0.0f);
		Num(L, "pathFailures", 0.0f);
		return 1;
	}
	if (!u->isAir) {
		Str(L, "name", "static");
		return 1;
	}

	const AirMover& a = u->air;
	Str(L, "aircraftState", StateName(a.aircraftState));
	Num(L, "wantedHeight", a.wantedHeight);
	Bool(L, "collide", a.collide);
	Bool(L, "useSmoothMesh", a.useSmoothMesh);
	if (u->def->IsHoveringAirUnit()) {
		static const char* const flyStates[] = {"cruising", "circling", "attacking", "landing"};
		Str(L, "name", "gunship");
		Str(L, "flyState", flyStates[int(a.flyState)]);
		Num(L, "goalDistance", a.goalDistance);
		Bool(L, "bankingAllowed", a.bankingAllowed);
		Num(L, "currentBank", a.currentBank);
		Num(L, "currentPitch", a.currentPitch);
		Num(L, "turnRate", a.turnRate);
		Num(L, "accRate", a.accRate);
		Num(L, "decRate", a.decRate);
		Num(L, "altitudeRate", a.altitudeRate);
		Num(L, "brakeDistance", -1.0f);
		Bool(L, "dontLand", !a.dontLand);   // (sic: GetAllowLanding)
		Num(L, "maxDrift", a.maxDrift);
	} else {
		Str(L, "name", "airplane");
		Num(L, "myGravity", a.myGravity);
		Num(L, "maxBank", a.maxBank);
		Num(L, "maxPitch", a.maxBank);      // (sic)
		Num(L, "turnRadius", a.turnRadius);
		Num(L, "maxAcc", a.accRate);
		Num(L, "maxAileron", a.maxAileron);
		Num(L, "maxElevator", a.maxElevator);
		Num(L, "maxRudder", a.maxRudder);
	}
	return 1;
}

bool SetValue(lua_State* L, const Unit& u, int keyIdx, int valIdx) {
	if (lua_type(L, keyIdx) != LUA_TSTRING) return false;
	const std::string key = lua_tostring(L, keyIdx);
	if (lua_isnumber(L, valIdx)) return S(L).SetAirMoveTypeNumber(u.id, key, LuaToFloat(L, valIdx));
	if (lua_isboolean(L, valIdx)) return S(L).SetAirMoveTypeBool(u.id, key, lua_toboolean(L, valIdx) != 0);
	return false;
}

// LuaSyncedMoveCtrl: SetMoveTypeData
int SetMoveTypeData(lua_State* L, bool gunship, const char* caller) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	if (!u->isAir || u->scriptMoveCtrl || u->def->IsHoveringAirUnit() != gunship)
		return luaL_error(L, "[SetMoveTypeData] unit %d has incompatible movetype for %s", u->id, caller);

	int assigned = 0;
	const int top = lua_gettop(L);
	if (top == 2 && lua_istable(L, 2)) {
		for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
			if (SetValue(L, *u, -2, -1)) ++assigned;
		}
	} else if (top == 3) {
		if (SetValue(L, *u, 2, 3)) ++assigned;
	}
	lua_pushnumber(L, assigned);
	return 1;
}

int SetAirMoveTypeData(lua_State* L) { return SetMoveTypeData(L, false, "SetAirMoveTypeData"); }
int SetGunshipMoveTypeData(lua_State* L) { return SetMoveTypeData(L, true, "SetGunshipMoveTypeData"); }

int SetUnitCrashing(lua_State* L) {
	const Unit* u = ParseUnit(L, 1);
	if (u == nullptr) return 0;
	lua_pushboolean(L, S(L).SetUnitCrashing(u->id, lua_isboolean(L, 2) && lua_toboolean(L, 2)));
	return 1;
}

int GetSmoothMeshHeight(lua_State* L) {
	lua_pushnumber(L, S(L).SmoothMesh().GetHeight(float(luaL_checknumber(L, 1)), float(luaL_checknumber(L, 2))));
	return 1;
}

}  // namespace

void LuaHost::Impl::RegisterAirApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("GetUnitMoveTypeData", GetUnitMoveTypeData);
	reg("SetUnitCrashing", SetUnitCrashing);
	reg("GetSmoothMeshHeight", GetSmoothMeshHeight);
	lua_getfield(L, -1, "MoveCtrl");
	reg("SetAirMoveTypeData", SetAirMoveTypeData);
	reg("SetGunshipMoveTypeData", SetGunshipMoveTypeData);
	lua_pop(L, 2);
}

}  // namespace barsim::lua
