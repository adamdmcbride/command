// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// SIM-WEAP (lane W of SIM-FULL): the weapon-side synced Lua calls that were
// counting stubs (LuaSyncedCtrl): SetProjectileIgnoreTrackingError,
// SetProjectileIsIntercepted, UnitWeaponFire, and SetProjectileSpinAngle /
// SpinSpeed / SpinVec, which do nothing in Recoil either ("FIXME: DELETE ME").
// Registered after api_projectile.cpp, so these take the stubs' place.
#include "host_impl.h"

namespace barsim::lua {

namespace {

inline Sim& S(lua_State* L) { return *LuaHost::Impl::Get(L)->sim; }

// LuaSyncedCtrl's ParseProjectile: the id must be a number; null when it is no
// projectile in flight
const Projectile* ParseProjectile(lua_State* L, int index) {
	const int id = luaL_checkint(L, index);
	for (const Projectile& p : S(L).Projectiles()) {
		if (p.id == id) return &p;
	}
	return nullptr;
}

// LuaUtils' luaL_checkboolean
bool CheckBoolean(lua_State* L, int index) {
	luaL_checktype(L, index, LUA_TBOOLEAN);
	return lua_toboolean(L, index) != 0;
}

int SetProjectileIgnoreTrackingError(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr) return 0;
	const ProjectileType type = p->type;
	if (type != ProjectileType::Missile && type != ProjectileType::Starburst && type != ProjectileType::Torpedo) return 0;
	S(L).SetProjectileIgnoreTrackingError(p->id, CheckBoolean(L, 2));
	return 0;
}

int SetProjectileIsIntercepted(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || !p->weapon) return 0;
	S(L).SetProjectileIsIntercepted(p->id, CheckBoolean(L, 2));
	return 0;
}

// LuaSyncedCtrl::UnitWeaponFire(unitID, weaponNum): CWeapon::Fire(false)
int UnitWeaponFire(lua_State* L) {
	if (!lua_isnumber(L, 1)) return luaL_error(L, "[UnitWeaponFire] unitID (arg #1) not a number\n");
	const Unit* u = S(L).GetUnit(LuaToInt(L, 1));
	if (u == nullptr) return 0;
	const int weaponNum = LuaMinusOne(luaL_checkint(L, 2));
	if (weaponNum < 0 || size_t(weaponNum) >= u->weapons.size()) return 0;
	S(L).UnitWeaponFire(u->id, weaponNum);
	return 0;
}

int Nothing(lua_State*) { return 0; }

}  // namespace

void LuaHost::Impl::RegisterWeaponLaneApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("SetProjectileIgnoreTrackingError", SetProjectileIgnoreTrackingError);
	reg("SetProjectileIsIntercepted", SetProjectileIsIntercepted);
	reg("UnitWeaponFire", UnitWeaponFire);
	reg("SetProjectileSpinAngle", Nothing);
	reg("SetProjectileSpinSpeed", Nothing);
	reg("SetProjectileSpinVec", Nothing);
	lua_pop(L, 1);
}

}  // namespace barsim::lua
