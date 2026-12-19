// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What Lua reads of and does to a projectile in flight, beyond what the D-gun
// gadget needed (api_spring.cpp): GetProjectileTeamID,
// GetProjectilesInRectangle (LuaSyncedRead), SetProjectileTimeToLive,
// SetProjectileGravity, SetProjectileMoveControl, SetProjectileTarget
// (LuaSyncedCtrl).
#include "host_impl.h"

#include <vector>

namespace barsim::lua {

namespace {

inline Sim& S(lua_State* L) { return *LuaHost::Impl::Get(L)->sim; }

const Projectile* ParseProjectile(lua_State* L, int index) {
	const int id = luaL_checkint(L, index);
	for (const Projectile& p : S(L).Projectiles()) {
		if (p.id == id) return &p;
	}
	return nullptr;
}

int GetProjectileTeamID(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || S(L).GetTeam(p->teamId) == nullptr) return 0;
	lua_pushnumber(L, p->teamId);
	return 1;
}

int GetProjectilesInRectangle(lua_State* L) {
	const float xmin = float(luaL_checknumber(L, 1)), zmin = float(luaL_checknumber(L, 2));
	const float xmax = float(luaL_checknumber(L, 3)), zmax = float(luaL_checknumber(L, 4));
	const bool excludeWeapon = lua_isboolean(L, 5) && lua_toboolean(L, 5);
	const bool excludePiece = lua_isboolean(L, 6) && lua_toboolean(L, 6);
	lua_newtable(L);
	int n = 0;
	// (by age, where the engine goes by its quads)
	for (const Projectile& p : S(L).Projectiles()) {
		if (p.weapon ? excludeWeapon : excludePiece) continue;
		if (p.pos.x < xmin || p.pos.x > xmax || p.pos.z < zmin || p.pos.z > zmax) continue;
		lua_pushnumber(L, p.id);
		lua_rawseti(L, -2, ++n);
	}
	return 1;
}

int SetProjectileTimeToLive(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	const int ttl = luaL_checkint(L, 2);
	if (p != nullptr && p->weapon) S(L).SetProjectileTimeToLive(p->id, ttl);
	return 0;
}

int SetProjectileGravity(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p != nullptr) S(L).SetProjectileGravity(p->id, float(luaL_optnumber(L, 2, 0.0f)));
	return 0;
}

int SetProjectileMoveControl(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p != nullptr) S(L).SetProjectileMoveControl(p->id, lua_isboolean(L, 2) && lua_toboolean(L, 2));
	return 0;
}

int SetProjectileTarget(lua_State* L) {
	const Projectile* p = ParseProjectile(L, 1);
	if (p == nullptr || !p->weapon) return 0;
	const int id = p->id;
	const bool hadTarget = (p->targetUnitId >= 0 || p->interceptTargetId >= 0);
	switch (lua_gettop(L)) {
		case 3: {
			const int target = luaL_checkint(L, 2);
			const int type = luaL_checkint(L, 3);
			bool has = false;
			int unitId = -1, projectileId = -1;
			if (type == 'u' && S(L).GetUnit(target) != nullptr) { unitId = target; has = true; }
			if (type == 'p') {
				for (const Projectile& q : S(L).Projectiles()) has = has || (q.id == target);
				if (has) projectileId = target;
			}
			// (a feature as a target: the Sim's projectiles home on units and projectiles)
			S(L).SetProjectileTargetObject(id, unitId, projectileId);
			lua_pushboolean(L, hadTarget || has);
			return 1;
		}
		case 4: {
			S(L).SetProjectileTargetObject(id, -1, -1);
			S(L).SetProjectileTargetPos(id, Vec3(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4))));
			lua_pushboolean(L, true);
			return 1;
		}
		default: return luaL_error(L, "Incorrect arguments to SetProjectileTarget");
	}
}

}  // namespace

void LuaHost::Impl::RegisterProjectileApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("GetProjectileTeamID", GetProjectileTeamID);
	reg("GetProjectilesInRectangle", GetProjectilesInRectangle);
	reg("SetProjectileTimeToLive", SetProjectileTimeToLive);
	reg("SetProjectileGravity", SetProjectileGravity);
	reg("SetProjectileMoveControl", SetProjectileMoveControl);
	reg("SetProjectileTarget", SetProjectileTarget);
	lua_pop(L, 1);
}

}  // namespace barsim::lua
