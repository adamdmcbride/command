// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
//
// UPSTREAM-SYNC: the access a synced Spring.* function checks before it reads or
// changes an object (Recoil 2026.06.08: LuaSyncedRead's ParseUnit, ParseAllyUnit,
// ParseInLosUnit, ParseTypedUnit, ParseFeature, ParseProjectile; LuaSyncedCtrl's
// CanControlUnit, CanControlFeature, CanControlProjectileAllyTeam). A gadget has
// full read and full control except inside CallAsTeam, so each gate answers at
// its first test and the function runs as before. Inside CallAsTeam with a
// team's access, an object the team may not see or control gives what Recoil
// gives for it: nothing. The list (command_engine_access_gates.inc) is generated
// from Recoil's source by sim/tools/gen_lua_access_gates.py.
//
// Not covered (Recoil answers these per field, after the parse): a position
// with the radar error, values hidden from enemies, the functions the generator
// leaves out (they answer something for an object they may not touch).
#include "host_impl.h"

namespace barsim::lua {
namespace {

enum AccessKind : uint8_t {
	kGateUnitVisible, kGateUnitAlly, kGateUnitInLos, kGateUnitTyped,
	kGateFeatureVisible, kGateProjectileVisible,
	kGateUnitCtrl, kGateFeatureCtrl, kGateProjectileCtrl,
};
struct AccessGate { const char* name; int arg; AccessKind kind; };
#include "command_engine_access_gates.inc"

bool IsCtrl(AccessKind k) { return k == kGateUnitCtrl || k == kGateFeatureCtrl || k == kGateProjectileCtrl; }

// whether the object at `arg` passes the gate; true when there is no such object
// (the function itself answers for that, as before)
bool Passes(lua_State* L, int arg, AccessKind kind) {
	if (!lua_isnumber(L, arg)) return true;
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	const Sim& sim = *impl->sim;
	const int id = int(lua_tointeger(L, arg));
	switch (kind) {
		case kGateUnitVisible: case kGateUnitAlly: case kGateUnitInLos: case kGateUnitTyped: case kGateUnitCtrl: {
			const Unit* u = sim.GetUnit(id);
			if (u == nullptr) return true;
			switch (kind) {
				case kGateUnitVisible: return AccessUnitVisible(L, *u);
				case kGateUnitAlly: return AccessAlliedAllyTeam(L, u->allyTeam);
				case kGateUnitInLos: return AccessUnitInLos(L, *u);
				case kGateUnitTyped: return AccessUnitTyped(L, *u);
				default: return AccessCanControlTeam(L, u->team);
			}
		}
		case kGateFeatureVisible: case kGateFeatureCtrl: {
			const Feature* f = sim.GetFeature(id);
			if (f == nullptr) return true;
			if (kind == kGateFeatureCtrl) return AccessCanControlAllyTeam(L, f->team < 0 ? -1 : sim.AllyTeamOf(f->team));
			// LuaUtils::IsFeatureVisible: CFeature::IsInLosForAllyTeam is true for
			// every feature in BAR (the native features have no line-of-sight state)
			const auto& a = HandleAccess(L);
			return a.fullRead || a.readAllyTeam >= 0;
		}
		case kGateProjectileVisible: case kGateProjectileCtrl: {
			const Projectile* p = sim.FindProjectile(id);
			if (p == nullptr) return true;
			const int allyTeam = p->teamId < 0 ? -1 : sim.AllyTeamOf(p->teamId);
			if (kind == kGateProjectileCtrl) return AccessCanControlAllyTeam(L, allyTeam);
			// LuaUtils::IsProjectileVisible
			const auto& a = HandleAccess(L);
			if (a.readAllyTeam < 0) return a.fullRead;
			return a.readAllyTeam == allyTeam || sim.IsPosInLos(p->pos, a.readAllyTeam);
		}
	}
	return true;
}

int GatedCall(lua_State* L) {
	const lua_CFunction fn = reinterpret_cast<lua_CFunction>(lua_touserdata(L, lua_upvalueindex(1)));
	const LuaHost::Impl::Access& a = HandleAccess(L);
	if (a.fullRead && a.fullCtrl) return fn(L);
	const AccessGate& gate = kAccessGates[size_t(lua_tointeger(L, lua_upvalueindex(2)))];
	if ((IsCtrl(gate.kind) ? !a.fullCtrl : !a.fullRead) && !Passes(L, gate.arg, gate.kind)) return 0;
	return fn(L);
}

}  // namespace

void LuaHost::Impl::InstallAccessGates() {
	// (called with the Spring table on top of the stack) only plain C functions
	// are wrapped: the host's own, not the counting stubs
	for (size_t i = 0; i < sizeof(kAccessGates) / sizeof(kAccessGates[0]); i++) {
		lua_pushstring(L, kAccessGates[i].name);
		lua_rawget(L, -2);
		const lua_CFunction fn = lua_tocfunction(L, -1);
		const bool plain = fn != nullptr && lua_getupvalue(L, -1, 1) == nullptr;
		if (!plain && fn != nullptr) lua_pop(L, 1);   // (the upvalue)
		lua_pop(L, 1);
		if (!plain) continue;
		lua_pushstring(L, kAccessGates[i].name);
		lua_pushlightuserdata(L, reinterpret_cast<void*>(fn));
		lua_pushinteger(L, lua_Integer(i));
		lua_pushcclosure(L, GatedCall, 2);
		lua_rawset(L, -3);
	}
}

}  // namespace barsim::lua
