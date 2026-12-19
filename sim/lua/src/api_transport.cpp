// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Transports in Lua: Spring.UnitAttach, UnitDetach, UnitDetachFromAir,
// SetUnitLoadingTransport, GetUnitTransporter, GetUnitIsTransporting,
// SetUnitMass, and the call-ins AllowUnitTransport, AllowUnitTransportLoad,
// AllowUnitTransportUnload, UnitLoaded, UnitUnloaded and UnitStunned.
#include "host_impl.h"

namespace barsim::lua {

namespace {

using Impl = LuaHost::Impl;

Sim& S(lua_State* L) { return *Impl::Get(L)->sim; }

const Unit* ParseUnit(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return S(L).GetUnit(LuaToInt(L, index));
}

// LuaSyncedCtrl::UnitAttach(transporterID, passengerID, pieceNum[, force])
int UnitAttach(lua_State* L) {
	const Unit* transporter = ParseUnit(L, 1);
	if (transporter == nullptr) return 0;
	const Unit* transportee = ParseUnit(L, 2);
	if (transportee == nullptr || transporter == transportee) return 0;

	// a model piece (from 1), as the script numbers it
	int piece = LuaMinusOne(luaL_checkint(L, 3));
	CUnitScript* script = S(L).Scripts().GetScript(transporter->id);
	const int numPieces = (script != nullptr) ? int(script->localModel.pieces.size()) : 0;
	if (piece >= numPieces) return luaL_error(L, "invalid piece number");
	if (piece >= 0) piece = script->localModel.pieces[size_t(piece)].scriptPieceIndex;

	const bool force = lua_isboolean(L, 4) ? lua_toboolean(L, 4) : !transporter->def->IsTransportUnit();

	S(L).AttachUnit(transporter->id, transportee->id, piece, force);
	return 0;
}

int UnitDetach(lua_State* L) {
	const Unit* transportee = ParseUnit(L, 1);
	if (transportee == nullptr || transportee->tr.transporterId < 0) return 0;
	S(L).DetachUnit(transportee->id);
	return 0;
}

int UnitDetachFromAir(lua_State* L) {
	const Unit* transportee = ParseUnit(L, 1);
	if (transportee == nullptr || transportee->tr.transporterId < 0) return 0;

	Vec3 pos;
	if (lua_gettop(L) >= 4) {
		pos = Vec3(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4)));
	} else {
		pos = transportee->pos;
		pos.y = std::max(0.0f, S(L).GetMap().HeightReal(pos.x, pos.z));
	}

	S(L).DetachUnitFromAir(transportee->id, pos);
	return 0;
}

int SetUnitLoadingTransport(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;

	if (lua_isnil(L, 2)) {
		S(L).SetUnitLoadingTransport(unit->id, -1);
		return 0;
	}

	const Unit* transport = ParseUnit(L, 2);
	if (transport == nullptr) return 0;

	S(L).SetUnitLoadingTransport(unit->id, transport->id);
	return 0;
}

int GetUnitTransporter(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr || unit->tr.transporterId < 0) return 0;
	lua_pushnumber(L, unit->tr.transporterId);
	return 1;
}

int GetUnitIsTransporting(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr || !unit->def->IsTransportUnit()) return 0;
	lua_createtable(L, int(unit->tr.transported.size()), 0);
	int n = 1;
	for (const TransportedUnit& tu : unit->tr.transported) {
		lua_pushnumber(L, tu.unitId);
		lua_rawseti(L, -2, n++);
	}
	return 1;
}

int SetUnitMass(lua_State* L) {
	const Unit* unit = ParseUnit(L, 1);
	if (unit == nullptr) return 0;
	S(L).SetUnitMass(unit->id, float(luaL_checknumber(L, 2)));
	return 0;
}

// the call-ins' first six arguments
bool PushPair(Impl& s, const char* name, int transporterId, int unitId) {
	const Unit* t = s.sim->GetUnit(transporterId);
	const Unit* u = s.sim->GetUnit(unitId);
	if (!s.ready || t == nullptr || u == nullptr || !s.PushCallin(name)) return false;
	lua_pushnumber(s.L, t->id);
	lua_pushnumber(s.L, t->def->id);
	lua_pushnumber(s.L, t->team);
	lua_pushnumber(s.L, u->id);
	lua_pushnumber(s.L, u->def->id);
	lua_pushnumber(s.L, u->team);
	return true;
}

// `failed`: the answer when the call raises an error; `none`: when it
// answers nothing
bool Ask(Impl& s, const char* name, int nargs, bool none) {
	if (!s.Call(name, nargs, 1)) return true;
	const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : none;
	lua_pop(s.L, 1);
	return allow;
}

bool AskAt(Impl& s, const char* name, int transporterId, int unitId, const Vec3& pos, bool allowed) {
	if (!PushPair(s, name, transporterId, unitId)) return allowed;
	lua_pushnumber(s.L, pos.x);
	lua_pushnumber(s.L, pos.y);
	lua_pushnumber(s.L, pos.z);
	return Ask(s, name, 9, allowed);
}

void TransportEvent(Impl& s, const char* name, int unitId, int transporterId) {
	const Unit* u = s.sim->GetUnit(unitId);
	const Unit* t = s.sim->GetUnit(transporterId);
	if (!s.ready || u == nullptr || t == nullptr || !s.PushCallin(name)) return;
	lua_pushnumber(s.L, u->id);
	lua_pushnumber(s.L, u->def->id);
	lua_pushnumber(s.L, u->team);
	lua_pushnumber(s.L, t->id);
	lua_pushnumber(s.L, t->team);
	s.Call(name, 5, 0);
}

}  // namespace

bool LuaHost::AllowUnitTransport(int transporterId, int unitId) {
	if (!PushPair(*impl_, "AllowUnitTransport", transporterId, unitId)) return true;
	return Ask(*impl_, "AllowUnitTransport", 6, true);
}

bool LuaHost::AllowUnitTransportLoad(int transporterId, int unitId, const Vec3& pos, bool allowed) {
	return AskAt(*impl_, "AllowUnitTransportLoad", transporterId, unitId, pos, allowed);
}

bool LuaHost::AllowUnitTransportUnload(int transporterId, int unitId, const Vec3& pos, bool allowed) {
	return AskAt(*impl_, "AllowUnitTransportUnload", transporterId, unitId, pos, allowed);
}

void LuaHost::UnitLoaded(int unitId, int transporterId) { TransportEvent(*impl_, "UnitLoaded", unitId, transporterId); }
void LuaHost::UnitUnloaded(int unitId, int transporterId) { TransportEvent(*impl_, "UnitUnloaded", unitId, transporterId); }

bool LuaHost::AllowBuilderHoldFire(int unitId, int cmdId) {
	Impl& s = *impl_;
	const Unit* u = s.sim->GetUnit(unitId);
	// (without BAR's gadget among the loaded ones: BAR's answer all the same)
	if (!s.ready || u == nullptr || !s.PushCallin("AllowBuilderHoldFire")) return false;
	lua_pushnumber(s.L, u->id);
	lua_pushnumber(s.L, u->def->id);
	lua_pushnumber(s.L, cmdId);
	if (!s.Call("AllowBuilderHoldFire", 3, 1)) return true;
	const bool allow = lua_isboolean(s.L, -1) ? lua_toboolean(s.L, -1) : true;
	lua_pop(s.L, 1);
	return allow;
}

void LuaHost::UnitStunned(int unitId, bool stunned) {
	Impl& s = *impl_;
	const Unit* u = s.sim->GetUnit(unitId);
	if (!s.ready || u == nullptr || !s.PushCallin("UnitStunned")) return;
	lua_pushnumber(s.L, u->id);
	lua_pushnumber(s.L, u->def->id);
	lua_pushnumber(s.L, u->team);
	lua_pushboolean(s.L, stunned);
	s.Call("UnitStunned", 4, 0);
}

void LuaHost::Impl::RegisterTransportApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("UnitAttach", UnitAttach);
	reg("UnitDetach", UnitDetach);
	reg("UnitDetachFromAir", UnitDetachFromAir);
	reg("SetUnitLoadingTransport", SetUnitLoadingTransport);
	reg("GetUnitTransporter", GetUnitTransporter);
	reg("GetUnitIsTransporting", GetUnitIsTransporting);
	reg("SetUnitMass", SetUnitMass);
	lua_pop(L, 1);
}

}  // namespace barsim::lua
