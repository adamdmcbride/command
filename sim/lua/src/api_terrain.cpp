// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
// Ported from Recoil 2026.06.08 (rts/Lua), which is GPL v2 or later.
//
// Lane L (SIM-LUA): heightmap, original heightmap, smooth mesh, terrain types
// and building mask (LuaSyncedCtrl / LuaSyncedRead), tidal and wind, the
// ground rays, and the drawing-only grass and decal calls.
//
// The heightmap writers go through the Sim's CReadMap::SetHeight / AddHeight
// and CBasicMapDamage::RecalcArea (terraform.cpp), so everything derived from
// the heightmap (normals, slopes, the pathfinder, the smooth mesh's queued
// update, features settling, line of sight) follows as it does in Recoil.
#include <algorithm>
#include <cmath>
#include <string>

#include "host_impl.h"

namespace barsim::lua {

namespace {

inline Sim& S(lua_State* L) { return *LuaHost::Impl::Get(L)->sim; }

inline float CheckFloat(lua_State* L, int idx) { return float(luaL_checknumber(L, idx)); }
inline float OptFloat(lua_State* L, int idx, float def) { return float(luaL_optnumber(L, idx, def)); }
inline bool OptBool(lua_State* L, int idx, bool def) { return lua_isnoneornil(L, idx) ? def : (lua_toboolean(L, idx) != 0); }

// LuaSyncedCtrl's heightmap-func state (file statics in Recoil; one Lua host
// runs one call at a time, and nothing but these functions reads them)
struct HeightFuncState {
	bool inHeightMap = false, inOriginalHeightMap = false, inSmoothMesh = false;
	int x1 = 0, x2 = 0, z1 = 0, z2 = 0;
	float heightMapAmountChanged = 0.0f;
	float originalHeightMapAmountChanged = 0.0f;
	float smoothMeshAmountChanged = 0.0f;
};
thread_local HeightFuncState hf;

// ParseParams: (x, z, factor) or (x1, z1, x2, z2, factor), quantised and clamped
void ParseParams(lua_State* L, const char* caller, float& factor, int& x1, int& z1, int& x2, int& z2,
                 int resolution, int maxX, int maxZ) {
	float fx1 = 0.0f, fz1 = 0.0f, fx2 = 0.0f, fz2 = 0.0f;
	const int args = lua_gettop(L);
	if (args == 3) {
		fx1 = fx2 = CheckFloat(L, 1);
		fz1 = fz2 = CheckFloat(L, 2);
		factor = CheckFloat(L, 3);
	} else if (args == 5) {
		fx1 = CheckFloat(L, 1);
		fz1 = CheckFloat(L, 2);
		fx2 = CheckFloat(L, 3);
		fz2 = CheckFloat(L, 4);
		factor = CheckFloat(L, 5);
		if (fx1 > fx2) std::swap(fx1, fx2);
		if (fz1 > fz2) std::swap(fz1, fz2);
	} else {
		luaL_error(L, "Incorrect arguments to %s()", caller);
	}
	x1 = std::clamp(int(fx1 / float(resolution)), 0, maxX);
	x2 = std::clamp(int(fx2 / float(resolution)), 0, maxX);
	z1 = std::clamp(int(fz1 / float(resolution)), 0, maxZ);
	z2 = std::clamp(int(fz2 / float(resolution)), 0, maxZ);
}

void ParseMapParams(lua_State* L, const char* caller, float& factor, int& x1, int& z1, int& x2, int& z2) {
	const Map& map = S(L).GetMap();
	ParseParams(L, caller, factor, x1, z1, x2, z2, SQUARE_SIZE, map.mapx, map.mapy);
}

void ParseSmoothMeshParams(lua_State* L, const char* caller, float& factor, int& x1, int& z1, int& x2, int& z2) {
	const SmoothHeightMesh& m = S(L).SmoothMesh();
	ParseParams(L, caller, factor, x1, z1, x2, z2, int(m.GetResolution()), m.GetMaxX() - 1, m.GetMaxY() - 1);
}

inline int Mapxp1(lua_State* L) { return S(L).GetMap().mapx + 1; }

// ---- current heightmap ----------------------------------------------------

int LevelHeightMap(lua_State* L) {
	Sim& sim = S(L);
	if (sim.LuaMapDamageDisabled()) return 0;
	float height;
	int x1, x2, z1, z2;
	ParseMapParams(L, "LevelHeightMap", height, x1, z1, x2, z2);
	const int mapxp1 = Mapxp1(L);
	for (int z = z1; z <= z2; z++)
		for (int x = x1; x <= x2; x++) sim.LuaSetCornerHeight((z * mapxp1) + x, height);
	sim.LuaRecalcArea(x1, x2, z1, z2);
	return 0;
}

int AdjustHeightMap(lua_State* L) {
	Sim& sim = S(L);
	if (sim.LuaMapDamageDisabled()) return 0;
	float height;
	int x1, x2, z1, z2;
	ParseMapParams(L, "AdjustHeightMap", height, x1, z1, x2, z2);
	const int mapxp1 = Mapxp1(L);
	for (int z = z1; z <= z2; z++)
		for (int x = x1; x <= x2; x++) sim.LuaAddCornerHeight((z * mapxp1) + x, height);
	sim.LuaRecalcArea(x1, x2, z1, z2);
	return 0;
}

int RevertHeightMap(lua_State* L) {
	Sim& sim = S(L);
	if (sim.LuaMapDamageDisabled()) return 0;
	float origFactor;
	int x1, x2, z1, z2;
	ParseMapParams(L, "RevertHeightMap", origFactor, x1, z1, x2, z2);
	const Map& map = sim.GetMap();
	const std::vector<float>& origMap = map.originalCorner.empty() ? map.corner : map.originalCorner;
	const int mapxp1 = Mapxp1(L);
	if (origFactor == 1.0f) {
		for (int z = z1; z <= z2; z++) {
			for (int x = x1; x <= x2; x++) {
				const int idx = (z * mapxp1) + x;
				sim.LuaSetCornerHeight(idx, origMap[size_t(idx)]);
			}
		}
	} else {
		const float currFactor = (1.0f - origFactor);
		for (int z = z1; z <= z2; z++) {
			for (int x = x1; x <= x2; x++) {
				const int index = (z * mapxp1) + x;
				const float ofh = origFactor * origMap[size_t(index)];
				const float cfh = currFactor * map.corner[size_t(index)];
				sim.LuaSetCornerHeight(index, ofh + cfh);
			}
		}
	}
	sim.LuaRecalcArea(x1, x2, z1, z2);
	return 0;
}

// (x, z) of Add/SetHeightMap and their original-heightmap twins: quantised,
// false when off the map
bool CornerIndex(lua_State* L, float xl, float zl, int& x, int& z, int& index) {
	const Map& map = S(L).GetMap();
	x = int(xl / float(SQUARE_SIZE));
	z = int(zl / float(SQUARE_SIZE));
	if ((x < 0) || (x > map.mapx) || (z < 0) || (z > map.mapy)) return false;
	index = (z * (map.mapx + 1)) + x;
	return true;
}

void GrowArea(int x, int z) {
	if (x < hf.x1) hf.x1 = x;
	if (x > hf.x2) hf.x2 = x;
	if (z < hf.z1) hf.z1 = z;
	if (z > hf.z2) hf.z2 = z;
}

int AddHeightMap(lua_State* L) {
	if (!hf.inHeightMap) luaL_error(L, "AddHeightMap() can only be called in SetHeightMapFunc()");
	const float xl = CheckFloat(L, 1), zl = CheckFloat(L, 2), h = CheckFloat(L, 3);
	int x, z, index;
	if (!CornerIndex(L, xl, zl, x, z, index)) return 0;
	const float oldHeight = S(L).GetMap().corner[size_t(index)];
	hf.heightMapAmountChanged += std::fabs(h);
	GrowArea(x, z);
	S(L).LuaAddCornerHeight(index, h);
	lua_pushnumber(L, oldHeight + h);
	return 1;
}

int SetHeightMap(lua_State* L) {
	if (!hf.inHeightMap) luaL_error(L, "SetHeightMap() can only be called in SetHeightMapFunc()");
	const float xl = CheckFloat(L, 1), zl = CheckFloat(L, 2), h = CheckFloat(L, 3);
	int x, z, index;
	if (!CornerIndex(L, xl, zl, x, z, index)) return 0;
	const float oldHeight = S(L).GetMap().corner[size_t(index)];
	float height = oldHeight;
	if (lua_type(L, 4) == LUA_TNUMBER) {
		const float t = LuaToFloat(L, 4);
		height += (h - oldHeight) * t;
	} else {
		height = h;
	}
	const float heightDiff = (height - oldHeight);
	hf.heightMapAmountChanged += std::fabs(heightDiff);
	GrowArea(x, z);
	S(L).LuaSetCornerHeight(index, height);
	lua_pushnumber(L, heightDiff);
	return 1;
}

int SetHeightMapFunc(lua_State* L) {
	Sim& sim = S(L);
	if (sim.LuaMapDamageDisabled()) return 0;
	const int args = lua_gettop(L);
	if ((args < 1) || !lua_isfunction(L, 1)) luaL_error(L, "Incorrect arguments to Spring.SetHeightMapFunc(func, ...)");
	if (hf.inHeightMap) luaL_error(L, "SetHeightMapFunc() recursion is not permitted");

	const Map& map = sim.GetMap();
	hf.x1 = map.mapx;
	hf.x2 = -1;
	hf.z1 = map.mapy;
	hf.z2 = 0;
	hf.heightMapAmountChanged = 0.0f;

	hf.inHeightMap = true;
	const int error = lua_pcall(L, (args - 1), 0, 0);
	hf.inHeightMap = false;
	if (error != 0) lua_error(L);

	if (hf.x2 > -1) sim.LuaRecalcArea(hf.x1, hf.x2, hf.z1, hf.z2);
	lua_pushnumber(L, hf.heightMapAmountChanged);
	return 1;
}

// ---- original heightmap ---------------------------------------------------
// (no RecalcArea: the original heights feed terraform costs, restore and
// GetGroundOrigHeight; the hmUpdated flag they set lets a later RecalcArea run)

int LevelOriginalHeightMap(lua_State* L) {
	Sim& sim = S(L);
	if (sim.LuaMapDamageDisabled()) return 0;
	float height;
	int x1, x2, z1, z2;
	ParseMapParams(L, "LevelOriginalHeightMap", height, x1, z1, x2, z2);
	const int mapxp1 = Mapxp1(L);
	for (int z = z1; z <= z2; z++)
		for (int x = x1; x <= x2; x++) sim.LuaSetOriginalHeight((z * mapxp1) + x, height, false);
	return 0;
}

int AdjustOriginalHeightMap(lua_State* L) {
	Sim& sim = S(L);
	if (sim.LuaMapDamageDisabled()) return 0;
	float height;
	int x1, x2, z1, z2;
	ParseMapParams(L, "AdjustOriginalHeightMap", height, x1, z1, x2, z2);
	const int mapxp1 = Mapxp1(L);
	for (int z = z1; z <= z2; z++)
		for (int x = x1; x <= x2; x++) sim.LuaSetOriginalHeight((z * mapxp1) + x, height, true);
	return 0;
}

// RevertOriginalHeightMap: the original heightmap back towards the map file's
int RevertOriginalHeightMap(lua_State* L) {
	Sim& sim = S(L);
	if (sim.LuaMapDamageDisabled()) return 0;
	float origFactor;
	int x1, x2, z1, z2;
	ParseMapParams(L, "RevertOriginalHeightMap", origFactor, x1, z1, x2, z2);
	const Map& map = sim.GetMap();
	const int mapxp1 = Mapxp1(L);
	if (origFactor == 1.0f) {
		for (int z = z1; z <= z2; z++) {
			for (int x = x1; x <= x2; x++) {
				const int idx = (z * mapxp1) + x;
				sim.LuaSetOriginalHeight(idx, sim.MapFileCornerHeight(idx), false);
			}
		}
	} else {
		const float currFactor = (1.0f - origFactor);
		for (int z = z1; z <= z2; z++) {
			for (int x = x1; x <= x2; x++) {
				const int index = (z * mapxp1) + x;
				const float ofh = origFactor * sim.MapFileCornerHeight(index);
				const float cfh = currFactor * (map.originalCorner.empty() ? map.corner : map.originalCorner)[size_t(index)];
				sim.LuaSetOriginalHeight(index, ofh + cfh, false);
			}
		}
	}
	return 0;
}

int AddOriginalHeightMap(lua_State* L) {
	if (!hf.inOriginalHeightMap) luaL_error(L, "AddOriginalHeightMap() can only be called in SetOriginalHeightMapFunc()");
	const float xl = CheckFloat(L, 1), zl = CheckFloat(L, 2), h = CheckFloat(L, 3);
	int x, z, index;
	if (!CornerIndex(L, xl, zl, x, z, index)) return 0;
	const Map& map = S(L).GetMap();
	const float oldHeight = (map.originalCorner.empty() ? map.corner : map.originalCorner)[size_t(index)];
	hf.originalHeightMapAmountChanged += std::fabs(h);
	S(L).LuaSetOriginalHeight(index, h, true);
	lua_pushnumber(L, oldHeight + h);
	return 1;
}

int SetOriginalHeightMap(lua_State* L) {
	if (!hf.inOriginalHeightMap) luaL_error(L, "SetOriginalHeightMap() can only be called in SetOriginalHeightMapFunc()");
	const float xl = CheckFloat(L, 1), zl = CheckFloat(L, 2), h = CheckFloat(L, 3);
	int x, z, index;
	if (!CornerIndex(L, xl, zl, x, z, index)) return 0;
	const Map& map = S(L).GetMap();
	const float oldHeight = (map.originalCorner.empty() ? map.corner : map.originalCorner)[size_t(index)];
	float height = oldHeight;
	if (lua_type(L, 4) == LUA_TNUMBER) {
		const float t = LuaToFloat(L, 4);
		height += (h - oldHeight) * t;
	} else {
		height = h;
	}
	const float heightDiff = (height - oldHeight);
	hf.originalHeightMapAmountChanged += std::fabs(heightDiff);
	S(L).LuaSetOriginalHeight(index, height, false);
	lua_pushnumber(L, heightDiff);
	return 1;
}

int SetOriginalHeightMapFunc(lua_State* L) {
	if (S(L).LuaMapDamageDisabled()) return 0;
	const int args = lua_gettop(L);
	if ((args < 1) || !lua_isfunction(L, 1)) luaL_error(L, "Incorrect arguments to Spring.SetOriginalHeightMapFunc(func, ...)");
	if (hf.inOriginalHeightMap) luaL_error(L, "SetOriginalHeightMapFunc() recursion is not permitted");
	hf.originalHeightMapAmountChanged = 0.0f;
	hf.inOriginalHeightMap = true;
	const int error = lua_pcall(L, (args - 1), 0, 0);
	hf.inOriginalHeightMap = false;
	if (error != 0) lua_error(L);
	lua_pushnumber(L, hf.originalHeightMapAmountChanged);
	return 1;
}

// ---- smooth mesh (no map-damage test: Recoil has none for these) ----------

int RebuildSmoothMesh(lua_State* L) {
	S(L).LuaRebuildSmoothMesh();
	return 0;
}

int LevelSmoothMesh(lua_State* L) {
	Sim& sim = S(L);
	float height;
	int x1, x2, z1, z2;
	ParseSmoothMeshParams(L, "LevelSmoothMesh", height, x1, z1, x2, z2);
	const int maxx = sim.SmoothMesh().GetMaxX();
	for (int z = z1; z <= z2; z++)
		for (int x = x1; x <= x2; x++) sim.LuaSetSmoothMeshHeight((z * maxx) + x, height, false);
	return 0;
}

int AdjustSmoothMesh(lua_State* L) {
	Sim& sim = S(L);
	float height;
	int x1, x2, z1, z2;
	ParseSmoothMeshParams(L, "AdjustSmoothMesh", height, x1, z1, x2, z2);
	const int maxx = sim.SmoothMesh().GetMaxX();
	for (int z = z1; z <= z2; z++)
		for (int x = x1; x <= x2; x++) sim.LuaSetSmoothMeshHeight((z * maxx) + x, height, true);
	return 0;
}

int RevertSmoothMesh(lua_State* L) {
	Sim& sim = S(L);
	float origFactor;
	int x1, x2, z1, z2;
	ParseSmoothMeshParams(L, "RevertSmoothMesh", origFactor, x1, z1, x2, z2);
	const SmoothHeightMesh& m = sim.SmoothMesh();
	if (!m.Valid()) return 0;
	const std::vector<float>& origMap = m.GetOriginalMeshData();
	const std::vector<float>& currMap = m.GetMeshData();
	const int maxx = m.GetMaxX();
	if (origFactor == 1.0f) {
		for (int z = z1; z <= z2; z++) {
			for (int x = x1; x <= x2; x++) {
				const int idx = (z * maxx) + x;
				sim.LuaSetSmoothMeshHeight(idx, origMap[size_t(idx)], false);
			}
		}
	} else {
		const float currFactor = (1.0f - origFactor);
		for (int z = z1; z <= z2; z++) {
			for (int x = x1; x <= x2; x++) {
				const int index = (z * maxx) + x;
				const float ofh = origFactor * origMap[size_t(index)];
				const float cfh = currFactor * currMap[size_t(index)];
				sim.LuaSetSmoothMeshHeight(index, ofh + cfh, false);
			}
		}
	}
	return 0;
}

// (x, z) of Add/SetSmoothMesh: quantised by the mesh's resolution
bool MeshIndex(lua_State* L, float xl, float zl, int& index) {
	const SmoothHeightMesh& m = S(L).SmoothMesh();
	if (!m.Valid()) return false;
	const int x = int(xl / m.GetResolution());
	const int z = int(zl / m.GetResolution());
	if ((x < 0) || (x > m.GetMaxX() - 1) || (z < 0) || (z > m.GetMaxY() - 1)) return false;
	index = (z * m.GetMaxX()) + x;
	return true;
}

int AddSmoothMesh(lua_State* L) {
	if (!hf.inSmoothMesh) luaL_error(L, "AddSmoothMesh() can only be called in SetSmoothMeshFunc()");
	const float xl = CheckFloat(L, 1), zl = CheckFloat(L, 2), h = CheckFloat(L, 3);
	int index;
	if (!MeshIndex(L, xl, zl, index)) return 0;
	const float oldHeight = S(L).SmoothMesh().GetMeshData()[size_t(index)];
	hf.smoothMeshAmountChanged += std::fabs(h);
	S(L).LuaSetSmoothMeshHeight(index, h, true);
	lua_pushnumber(L, oldHeight + h);
	return 1;
}

int SetSmoothMesh(lua_State* L) {
	if (!hf.inSmoothMesh) luaL_error(L, "SetSmoothMesh() can only be called in SetSmoothMeshFunc()");
	const float xl = CheckFloat(L, 1), zl = CheckFloat(L, 2), h = CheckFloat(L, 3);
	int index;
	if (!MeshIndex(L, xl, zl, index)) return 0;
	const float oldHeight = S(L).SmoothMesh().GetMeshData()[size_t(index)];
	float height = oldHeight;
	if (lua_type(L, 4) == LUA_TNUMBER) {
		const float t = LuaToFloat(L, 4);
		height += (h - oldHeight) * t;
	} else {
		height = h;
	}
	const float heightDiff = (height - oldHeight);
	hf.smoothMeshAmountChanged += std::fabs(heightDiff);
	S(L).LuaSetSmoothMeshHeight(index, height, false);
	lua_pushnumber(L, heightDiff);
	return 1;
}

int SetSmoothMeshFunc(lua_State* L) {
	const int args = lua_gettop(L);
	if ((args < 1) || !lua_isfunction(L, 1)) luaL_error(L, "Incorrect arguments to Spring.SetSmoothMeshFunc(func, ...)");
	// (Recoil's text names the heightmap function)
	if (hf.inSmoothMesh) luaL_error(L, "SetHeightMapFunc() recursion is not permitted");
	hf.smoothMeshAmountChanged = 0.0f;
	hf.inSmoothMesh = true;
	const int error = lua_pcall(L, (args - 1), 0, 0);
	hf.inSmoothMesh = false;
	if (error != 0) lua_error(L);
	lua_pushnumber(L, hf.smoothMeshAmountChanged);
	return 1;
}

// ---- terrain types, building mask ------------------------------------------

constexpr int NUM_TERRAIN_TYPES = 256;   // CMapInfo::NUM_TERRAIN_TYPES

int SetMapSquareTerrainType(lua_State* L) {
	const Map& map = S(L).GetMap();
	const int hx = int(CheckFloat(L, 1) / float(SQUARE_SIZE));
	const int hz = int(CheckFloat(L, 2) / float(SQUARE_SIZE));
	if ((hx < 0) || (hx >= map.mapx) || (hz < 0) || (hz >= map.mapy)) {
		luaL_error(L, "Out of range: x = %d z = %d!", hx, hz);
		return 0;
	}
	const int ntt = luaL_checkint(L, 3);
	lua_pushnumber(L, S(L).LuaSetSquareTerrainType(hx, hz, ntt));
	return 1;
}

int SetTerrainTypeData(lua_State* L) {
	const int args = lua_gettop(L);
	const int tti = luaL_checkint(L, 1);
	if (tti < 0 || tti >= NUM_TERRAIN_TYPES) {
		lua_pushboolean(L, false);
		return 1;
	}
	float v[5];
	bool tracks = true;
	std::string name;
	Sim::TerrainTypeData d;
	const float** fields[5] = {&d.tankSpeed, &d.kbotSpeed, &d.hoverSpeed, &d.shipSpeed, &d.hardness};
	for (int i = 0; i < 5; i++) {
		if (args >= i + 2 && lua_isnumber(L, i + 2)) {
			v[i] = LuaToFloat(L, i + 2);
			*fields[i] = &v[i];
		}
	}
	if (args >= 7 && lua_isboolean(L, 7)) {
		tracks = lua_toboolean(L, 7) != 0;
		d.receiveTracks = &tracks;
	}
	if (args >= 8 && lua_isstring(L, 8)) {
		name = lua_tostring(L, 8);
		d.name = &name;
	}
	S(L).LuaSetTerrainTypeData(tti, d);
	LuaHost::Impl::LaneLState& l = LuaHost::Impl::Get(L)->laneL;
	if (d.hardness != nullptr) l.terrainHardnessSet.insert(tti);
	if (d.receiveTracks != nullptr) l.terrainTracksSet.insert(tti);
	if (d.name != nullptr) l.terrainNameSet.insert(tti);
	lua_pushboolean(L, true);
	return 1;
}

// CMapInfo::ReadTerrainTypes: mapinfo.lua's terrainTypes[i] {name, hardness,
// receiveTracks} (the speeds are the Sim's, from the scenario)
const LuaHost::Impl::LaneLState::MapTerrainType& MapTerrainType(lua_State* L, int tti) {
	LuaHost::Impl* impl = LuaHost::Impl::Get(L);
	LuaHost::Impl::LaneLState& l = impl->laneL;
	if (!l.mapTerrainTypesRead) {
		l.mapTerrainTypesRead = true;
		std::string data;
		if (impl->vfs.Load("mapinfo.lua", Vfs::SyncedModes(nullptr), data)) {
			const int top = lua_gettop(L);
			if (luaL_loadbuffer(L, data.data(), data.size(), "mapinfo.lua") == 0 && lua_pcall(L, 0, 1, 0) == 0 && lua_istable(L, -1)) {
				lua_getfield(L, -1, "terrainTypes");
				if (!lua_istable(L, -1)) { lua_pop(L, 1); lua_getfield(L, -1, "terraintypes"); }
				if (lua_istable(L, -1)) {
					for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1)) {
						if (!lua_isnumber(L, -2) || !lua_istable(L, -1)) continue;
						LuaHost::Impl::LaneLState::MapTerrainType t;
						lua_getfield(L, -1, "name");
						if (lua_isstring(L, -1)) t.name = lua_tostring(L, -1);
						lua_pop(L, 1);
						lua_getfield(L, -1, "hardness");
						if (lua_isnumber(L, -1)) t.hardness = float(lua_tonumber(L, -1));
						lua_pop(L, 1);
						lua_getfield(L, -1, "receiveTracks");
						if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_getfield(L, -1, "receivetracks"); }
						if (lua_isboolean(L, -1)) t.receiveTracks = lua_toboolean(L, -1) != 0;
						lua_pop(L, 1);
						l.mapTerrainTypes[int(lua_tonumber(L, -2))] = t;
					}
				}
			}
			lua_settop(L, top);
		}
	}
	static const LuaHost::Impl::LaneLState::MapTerrainType kDefault;
	const auto it = l.mapTerrainTypes.find(tti);
	return (it != l.mapTerrainTypes.end()) ? it->second : kDefault;
}

// PushTerrainTypeData(L, tt, false)
int GetTerrainTypeData(lua_State* L) {
	const int tti = luaL_checkint(L, 1);
	if (tti < 0 || tti >= NUM_TERRAIN_TYPES) return 0;
	const Sim& sim = S(L);
	const TerrainType& tt = sim.GetMap().terrainTypes[size_t(tti)];
	// (the name, hardness and tracks the map gives, unless Lua set them: the
	// Sim's own hardness is the scenario's, which feeds its craters)
	const LuaHost::Impl::LaneLState& l = LuaHost::Impl::Get(L)->laneL;
	const auto& mt = MapTerrainType(L, tti);
	lua_pushinteger(L, tti);
	const std::string name = l.terrainNameSet.count(tti) ? sim.TerrainTypeName(tti) : mt.name;
	lua_pushlstring(L, name.data(), name.size());
	lua_pushnumber(L, l.terrainHardnessSet.count(tti) ? tt.hardness : mt.hardness);
	lua_pushnumber(L, tt.tankSpeed);
	lua_pushnumber(L, tt.kbotSpeed);
	lua_pushnumber(L, tt.hoverSpeed);
	lua_pushnumber(L, tt.shipSpeed);
	lua_pushboolean(L, l.terrainTracksSet.count(tti) ? sim.TerrainTypeReceiveTracks(tti) : mt.receiveTracks);
	return 8;
}

int GetGroundOrigHeight(lua_State* L) {
	const float x = CheckFloat(L, 1), z = CheckFloat(L, 2);
	lua_pushnumber(L, S(L).GroundOrigHeight(x, z));
	return 1;
}

int SetSquareBuildingMask(lua_State* L) {
	const int x = luaL_checkint(L, 1);
	const int z = luaL_checkint(L, 2);
	const int mask = luaL_checkint(L, 3);
	if (mask < 0 || mask > 0xffff) {
		luaL_error(L, "Incorrect value of mask: %s(%d, %d, %d)", "SetSquareBuildingMask", x, z, mask);
		return 0;
	}
	if (!S(L).SetSquareBuildingMask(x, z, uint16_t(mask))) {
		luaL_error(L, "Invalid values supplied: %s(%d, %d, %d)", "SetSquareBuildingMask", x, z, mask);
		return 0;
	}
	return 0;
}

// ---- tidal, wind -------------------------------------------------------------

int SetTidal(lua_State* L) {
	Sim& sim = S(L);
	sim.SetTidal(float(luaL_optnumber(L, 1, sim.Env().curTidalStrength)));
	return 0;
}

int SetWind(lua_State* L) {
	Sim& sim = S(L);
	const float minStrength = float(luaL_optnumber(L, 1, sim.Env().minWindStrength));
	const float maxStrength = float(luaL_optnumber(L, 2, sim.Env().maxWindStrength));
	sim.LuaLoadWind(minStrength, maxStrength);
	return 0;
}

// ---- ground rays (TraceRayGroundImpl) ----------------------------------------

int TraceRayGroundImpl(lua_State* L, const Vec3& pos, const Vec3& dir, float maxLen, bool testWater) {
	const float rayLength = S(L).LineGroundWaterCol(pos, dir, maxLen, testWater);
	if (rayLength == -1.0f) return 0;
	const Vec3 collisionSpot = pos + dir * rayLength;
	lua_pushnumber(L, rayLength);
	lua_pushnumber(L, collisionSpot.x);
	lua_pushnumber(L, collisionSpot.y);
	lua_pushnumber(L, collisionSpot.z);
	return 4;
}

int TraceRayGroundInDirection(lua_State* L) {
	const Vec3 pos(CheckFloat(L, 1), CheckFloat(L, 2), CheckFloat(L, 3));
	// float3::Normalize (SafeNormalize)
	const Vec3 dir = Vec3(CheckFloat(L, 4), CheckFloat(L, 5), CheckFloat(L, 6)).Normalized();
	const float maxLen = OptFloat(L, 7, 999999.f);
	const bool testWater = OptBool(L, 8, true);
	return TraceRayGroundImpl(L, pos, dir, maxLen, testWater);
}

int TraceRayGroundBetweenPositions(lua_State* L) {
	const Vec3 start(CheckFloat(L, 1), CheckFloat(L, 2), CheckFloat(L, 3));
	const Vec3 end(CheckFloat(L, 4), CheckFloat(L, 5), CheckFloat(L, 6));
	const bool testWater = OptBool(L, 7, true);
	// float3::GetNormalized: LengthNormalize
	Vec3 dir = end - start;
	const float length = dir.Length();
	if (length > 1e-12f) dir = dir * (1.0f / length);
	return TraceRayGroundImpl(L, start, dir, length, testWater);
}

// ---- drawing only: grass, decals ---------------------------------------------
// CGrassDrawer and CGroundDecalHandler are the renderer's. The native sim has
// no grass map (the map's grass layer is not exported), which is what a
// Recoil without one does: GetGrass answers (unsigned char) -1, Add/Remove
// change nothing. A client that draws grass keeps its own.

int GetGrass(lua_State* L) {
	CheckFloat(L, 1);
	CheckFloat(L, 2);
	lua_pushnumber(L, 255);
	return 1;
}

int AddGrass(lua_State* L) {
	CheckFloat(L, 1);
	CheckFloat(L, 2);
	luaL_optint(L, 3, 1);
	return 0;
}

int RemoveGrass(lua_State* L) {
	CheckFloat(L, 1);
	CheckFloat(L, 2);
	return 0;
}

// groundDecals->AddSolidObject / ForceRemoveSolidObject on a unit: nothing
// for the simulation
int ObjectDecal(lua_State*) { return 0; }

}  // namespace

LuaTerrainTypeInfo TerrainTypeInfo(lua_State* L, int tti) {
	const Sim& sim = S(L);
	const LuaHost::Impl::LaneLState& l = LuaHost::Impl::Get(L)->laneL;
	const auto& mt = MapTerrainType(L, tti);
	LuaTerrainTypeInfo out;
	out.name = l.terrainNameSet.count(tti) ? sim.TerrainTypeName(tti) : mt.name;
	out.hardness = (l.terrainHardnessSet.count(tti) && size_t(tti) < sim.GetMap().terrainTypes.size())
		? sim.GetMap().terrainTypes[size_t(tti)].hardness : mt.hardness;
	out.receiveTracks = l.terrainTracksSet.count(tti) ? sim.TerrainTypeReceiveTracks(tti) : mt.receiveTracks;
	return out;
}

void LuaHost::Impl::RegisterTerrainApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("LevelHeightMap", LevelHeightMap);
	reg("AdjustHeightMap", AdjustHeightMap);
	reg("RevertHeightMap", RevertHeightMap);
	reg("AddHeightMap", AddHeightMap);
	reg("SetHeightMap", SetHeightMap);
	reg("SetHeightMapFunc", SetHeightMapFunc);
	reg("LevelOriginalHeightMap", LevelOriginalHeightMap);
	reg("AdjustOriginalHeightMap", AdjustOriginalHeightMap);
	reg("RevertOriginalHeightMap", RevertOriginalHeightMap);
	reg("AddOriginalHeightMap", AddOriginalHeightMap);
	reg("SetOriginalHeightMap", SetOriginalHeightMap);
	reg("SetOriginalHeightMapFunc", SetOriginalHeightMapFunc);
	reg("RebuildSmoothMesh", RebuildSmoothMesh);
	reg("LevelSmoothMesh", LevelSmoothMesh);
	reg("AdjustSmoothMesh", AdjustSmoothMesh);
	reg("RevertSmoothMesh", RevertSmoothMesh);
	reg("AddSmoothMesh", AddSmoothMesh);
	reg("SetSmoothMesh", SetSmoothMesh);
	reg("SetSmoothMeshFunc", SetSmoothMeshFunc);
	reg("SetMapSquareTerrainType", SetMapSquareTerrainType);
	reg("SetTerrainTypeData", SetTerrainTypeData);
	reg("GetTerrainTypeData", GetTerrainTypeData);
	reg("GetGroundOrigHeight", GetGroundOrigHeight);
	reg("SetSquareBuildingMask", SetSquareBuildingMask);
	reg("SetTidal", SetTidal);
	reg("SetWind", SetWind);
	reg("TraceRayGroundInDirection", TraceRayGroundInDirection);
	reg("TraceRayGroundBetweenPositions", TraceRayGroundBetweenPositions);
	reg("GetGrass", GetGrass);
	reg("AddGrass", AddGrass);
	reg("RemoveGrass", RemoveGrass);
	reg("AddObjectDecal", ObjectDecal);
	reg("RemoveObjectDecal", ObjectDecal);
	lua_pop(L, 1);
}

}  // namespace barsim::lua
