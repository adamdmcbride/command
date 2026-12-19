// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
//
// The unsynced half of LuaRules, as CUnsyncedLuaHandle::Init builds it: the
// base libraries with garbage collection, math.random of its own, LuaSyncedRead
// and no LuaSyncedCtrl, luarules/draw.lua. It is there for gadgets that think
// in unsynced code; nothing is drawn. The only way from here into the simulation
// is Spring.SendLuaRulesMsg.
#include <cmath>
#include <cstdio>

#include "LuaUser.h"
#include "host_impl.h"

namespace barsim::lua {

namespace {

#include "command_engine_unsynced_names.inc"

using Impl = LuaHost::Impl;

// spring_lua_unsynced_rand: one float for every form
int UnsyncedRandom(lua_State* L) {
	const lua_Number r = Impl::Get(L)->unsyncedRng.NextFloat();
	int l = 1, u = 0;
	switch (lua_gettop(L)) {
		case 0: lua_pushnumber(L, r); return 1;
		case 1: u = luaL_checkint(L, 1); break;
		case 2: l = luaL_checkint(L, 1); u = luaL_checkint(L, 2); break;
		default: return luaL_error(L, "[spring_lua_unsynced_rand] wrong number of arguments");
	}
	luaL_argcheck(L, l <= u, (lua_gettop(L) == 1) ? 1 : 2, "[spring_lua_unsynced_rand] empty interval");
	lua_pushnumber(L, std::floor(r * (u - l + 1)) + l);
	return 1;
}

int UnsyncedRandomSeed(lua_State* L) {
	Impl::Get(L)->unsyncedRng.SetSeed(uint64_t(int64_t(luaL_checkint(L, 1))));
	return 0;
}

int Nothing(lua_State*) { return 0; }
int False(lua_State* L) { lua_pushboolean(L, 0); return 1; }
int Zero(lua_State* L) { lua_pushnumber(L, 0); return 1; }

// GetConfigInt / Float / String: there is no configuration, the default answers
int ConfigDefault(lua_State* L) {
	if (lua_isnoneornil(L, 2)) lua_pushnumber(L, 0); else lua_pushvalue(L, 2);
	return 1;
}

int MissingUnsynced(lua_State* L) {
	Impl::Get(L)->NoteGap(lua_tostring(L, lua_upvalueindex(1)), false);
	return 0;
}

// LuaUnsyncedCtrl::SendLuaRulesMsg -> NETMSG_LUAMSG: a packet's length is a
// 16-bit number, longer messages are an error (PackPacketException)
int SendLuaRulesMsg(lua_State* L) {
	Impl& s = *Impl::Get(L);
	size_t len = 0;
	const char* msg = luaL_checklstring(L, 1, &len);
	if (len > 65535 - 8) return luaL_error(L, "SendLuaRulesMsg() packet error: too long");
	s.unsyncedMsgCount++;
	if (s.unsynced.deliver) s.luaRulesMsgs.emplace_back(std::string(msg, len), s.unsynced.playerId);
	s.unsyncedMsgs.emplace_back(msg, len);
	return 0;
}

const Impl::Player* Me(lua_State* L) {
	const Impl& s = *Impl::Get(L);
	const size_t id = size_t(s.unsynced.playerId);
	return (id < s.players.size()) ? &s.players[id] : nullptr;
}
int GetMyPlayerID(lua_State* L) { lua_pushnumber(L, Impl::Get(L)->unsynced.playerId); return 1; }
int GetMyTeamID(lua_State* L) { const auto* p = Me(L); lua_pushnumber(L, p != nullptr ? p->team : 0); return 1; }
int GetMyAllyTeamID(lua_State* L) { const auto* p = Me(L); lua_pushnumber(L, Impl::Get(L)->AllyTeamOf(p != nullptr ? p->team : 0)); return 1; }
int GetSpectatingState(lua_State* L) {
	const auto* p = Me(L);
	for (int i = 0; i < 3; i++) lua_pushboolean(L, p != nullptr && p->spectator);
	return 3;
}
// LuaUnsyncedRead::GetGameSpeed: wanted speed factor, speed factor, paused
int GetGameSpeed(lua_State* L) { lua_pushnumber(L, 1); lua_pushnumber(L, 1); lua_pushboolean(L, 0); return 3; }

// ---- LuaPathFinder::RequestPath ----
// IPathManager::RequestPath without an owner, unsynced, answered at once: a
// search of its own that leaves nothing behind in the pathfinder.

constexpr const char* kPathMeta = "Path";

qtpfs::IPath* PathArg(lua_State* L) { return *static_cast<qtpfs::IPath**>(luaL_checkudata(L, 1, kPathMeta)); }

// QTPFS::PathManager::NextWayPoint
int PathNext(lua_State* L) {
	qtpfs::IPath* path = PathArg(L);
	if (path == nullptr) return 0;
	Vec3 point;
	if (lua_gettop(L) >= 4) point = Vec3(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4)));
	if (path->NumPoints() == 0) return 0;
	unsigned int next = path->GetNextPointIndex() + 1;
	const unsigned int last = path->NumPoints() - 1;
	if (next == 1) {
		constexpr float squareRadius = SQUARE_SIZE * SQUARE_SIZE * 1.42f;
		for (unsigned int i = path->GetNextPointIndex(); i < last; i++) {
			const Vec3 p0 = path->GetPoint(i), v0(p0.x - point.x, 0.0f, p0.z - point.z);
			const Vec3 p1 = path->GetPoint(i + 1), v1(p1.x - point.x, 0.0f, p1.z - point.z);
			if (v0.SqLength() < squareRadius) { next = i + 1; break; }
			if (v1.SqLength() < squareRadius) { next = i + 2; break; }
			if (v0.Dot(v1) <= -0.0f) { next = i + 1; break; }
		}
	}
	if (next > last) next = last; else path->SetNextPointIndex(next);
	const Vec3 p = path->GetPoint(next);
	if (p.x == -1.0f && p.y == -1.0f && p.z == -1.0f) return 0;
	lua_pushnumber(L, p.x);
	lua_pushnumber(L, p.y);
	lua_pushnumber(L, p.z);
	return 3;
}

// LuaPathFinder::PushPathNodes: the points, and the three layers' starts of
// the old pathfinder (all 1)
int PathNodes(lua_State* L) {
	const qtpfs::IPath* path = PathArg(L);
	if (path == nullptr) return 0;
	lua_createtable(L, int(path->NumPoints()), 0);
	for (unsigned int i = 0; i < path->NumPoints(); i++) {
		const Vec3 p = path->GetPoint(i);
		lua_createtable(L, 3, 0);
		lua_pushnumber(L, p.x); lua_rawseti(L, -2, 1);
		lua_pushnumber(L, p.y); lua_rawseti(L, -2, 2);
		lua_pushnumber(L, p.z); lua_rawseti(L, -2, 3);
		lua_rawseti(L, -2, int(i + 1));
	}
	lua_createtable(L, 3, 0);
	for (int i = 1; i <= 3; i++) { lua_pushnumber(L, 1); lua_rawseti(L, -2, i); }
	return 2;
}

int PathIndex(lua_State* L) {
	PathArg(L);
	const std::string key = luaL_checkstring(L, 2);
	if (key == "Next") { lua_pushcfunction(L, PathNext); return 1; }
	if (key == "GetPathWayPoints") { lua_pushcfunction(L, PathNodes); return 1; }
	return 0;
}

int PathGc(lua_State* L) {
	qtpfs::IPath** path = static_cast<qtpfs::IPath**>(luaL_checkudata(L, 1, kPathMeta));
	delete *path;
	*path = nullptr;
	return 0;
}

int RequestPath(lua_State* L) {
	Impl& s = *Impl::Get(L);
	Sim& sim = *s.sim;
	const auto& moveDefs = sim.Defs().moveDefs;
	int layer = -1;
	if (lua_type(L, 1) == LUA_TSTRING) {
		// (the engine's names are lower case: MoveDefHandler::GetMoveDefByName)
		const std::string name = lua_tostring(L, 1);
		for (size_t i = 0; i < moveDefs.size() && layer < 0; i++) if (Vfs::Normalize(moveDefs[i].name) == name) layer = int(i);
		if (layer < 0) return 0;
	} else {
		layer = luaL_checkint(L, 1);
		if (layer < 0 || size_t(layer) >= moveDefs.size()) return luaL_error(L, "Invalid moveID passed to RequestPath");
	}
	float v[7];
	for (int i = 0; i < 6; i++) v[i] = float(luaL_checknumber(L, 2 + i));
	v[6] = float(luaL_optnumber(L, 8, 8.0f));
	if (!sim.PathingFinalized() || !sim.PathLayers().Valid()) return 0;
	for (const float f : v) if (!std::isfinite(f)) return 0;

	qtpfs::SearchContext ctx;
	ctx.map = &sim.GetMap();
	ctx.defs = &sim.Defs();
	ctx.rules = &sim.Rules();
	ctx.blocking = &sim.Blocking();
	if (s.unsyncedSearch == nullptr) s.unsyncedSearch = std::make_unique<qtpfs::SearchThreadData>();
	auto path = std::make_unique<qtpfs::IPath>();
	if (!qtpfs::ExecuteImmediate(ctx, sim.PathLayers().GetLayer(layer), *s.unsyncedSearch, Vec3(v[0], v[1], v[2]), Vec3(v[3], v[4], v[5]), v[6], *path, false)) return 0;
	qtpfs::IPath** ud = static_cast<qtpfs::IPath**>(lua_newuserdata(L, sizeof(qtpfs::IPath*)));
	*ud = nullptr;
	luaL_getmetatable(L, kPathMeta);
	lua_setmetatable(L, -2);
	*ud = path.release();
	return 1;
}

int AnyIndex(lua_State* L) { lua_pushcfunction(L, Nothing); return 1; }

void SetFn(lua_State* L, const char* name, lua_CFunction fn) {
	lua_pushstring(L, name);
	lua_pushcfunction(L, fn);
	lua_rawset(L, -3);
}

// A table that answers a function doing nothing for every name (gl, ...)
void PushNothingTable(lua_State* L) {
	lua_newtable(L);
	lua_newtable(L);
	SetFn(L, "__index", AnyIndex);
	lua_setmetatable(L, -2);
}

bool Build(Impl& s, const UnsyncedConfig& config, std::string& error) {
	// (s.L is the unsynced state from here on: UnsyncedScope)
	if (!s.vfs.Open(s.config.vfsDir, error)) return false;
	for (const auto& kv : s.config.addedFiles) s.vfs.AddFile(kv.first, kv.second);
	std::set<std::string> names;
	for (const std::string& g : config.gadgets) names.insert(Vfs::Normalize(g));
	if (!names.empty()) s.vfs.SetDirFilter("luarules/gadgets/", names);
	if (!s.CreateState(error)) return false;
	lua_State* L = s.L;

	// CUnsyncedLuaHandle::Init: what a synced state is denied is back
	lua_pushcfunction(L, luaopen_base);
	lua_call(L, 0, 0);
	for (const char* name : {"dofile", "loadfile", "loadlib", "require"}) { lua_pushnil(L); lua_setglobal(L, name); }
	lua_pushnil(L);
	lua_setglobal(L, "SendToUnsynced");
	lua_getglobal(L, "math");
	SetFn(L, "random", UnsyncedRandom);
	SetFn(L, "randomseed", UnsyncedRandomSeed);
	lua_pop(L, 1);
	lua_getglobal(L, "Script");
	SetFn(L, "GetSynced", False);
	lua_pushliteral(L, "Kill");
	lua_pushnil(L);
	lua_rawset(L, -3);
	// Script.LuaUI(name): there is none to have it
	SetFn(L, "LuaUI", False);
	lua_pop(L, 1);
	for (const char* name : {"gl", "GL"}) { PushNothingTable(L); lua_setglobal(L, name); }
	for (const char* name : {"SYNCED", "Platform"}) { lua_newtable(L); lua_setglobal(L, name); }

	if (!s.PushDefTables(error)) return false;
	lua_newtable(L);
	lua_setglobal(L, "Spring");
	s.RegisterSpringApi();
	lua_getglobal(L, "Spring");
	s.RegisterRotationApi();
	lua_pop(L, 1);
	s.RegisterAirApi();
	s.RegisterTransportApi();
	s.RegisterMatchApi();
	s.RegisterPieceApi();
	s.RegisterProjectileApi();
	s.RegisterTeamStatsApi();
	s.RegisterLosApi();

	lua_getglobal(L, "Spring");
	// no LuaSyncedCtrl, no MoveCtrl, no UnitScript
	for (const char* name : kRecoilSyncedOnlyNames) { lua_pushnil(L); lua_setfield(L, -2, name); }
	for (const char* name : {"MoveCtrl", "UnitScript"}) { lua_pushnil(L); lua_setfield(L, -2, name); }
	// CLuaRules::AddUnsyncedCode
	for (const char* name : {"UnitRendering", "FeatureRendering"}) { PushNothingTable(L); lua_setfield(L, -2, name); }
	// LuaUnsyncedCtrl / LuaUnsyncedRead as far as they mean something here
	SetFn(L, "SendLuaRulesMsg", SendLuaRulesMsg);
	SetFn(L, "GetMyPlayerID", GetMyPlayerID);
	SetFn(L, "GetLocalPlayerID", GetMyPlayerID);
	SetFn(L, "GetMyTeamID", GetMyTeamID);
	SetFn(L, "GetLocalTeamID", GetMyTeamID);
	SetFn(L, "GetMyAllyTeamID", GetMyAllyTeamID);
	SetFn(L, "GetLocalAllyTeamID", GetMyAllyTeamID);
	SetFn(L, "GetSpectatingState", GetSpectatingState);
	SetFn(L, "GetGameSpeed", GetGameSpeed);
	SetFn(L, "IsReplay", False);
	SetFn(L, "IsGUIHidden", False);
	SetFn(L, "GetLastUpdateSeconds", Zero);
	SetFn(L, "SendCommands", Nothing);
	SetFn(L, "Yield", False);
	for (const char* name : {"GetConfigInt", "GetConfigFloat", "GetConfigString"}) SetFn(L, name, ConfigDefault);
	// orders to units go through CanGiveOrders: LuaRules has no control team,
	// and no player controls "all teams" (CPlayer::CanControlTeam)
	for (const char* name : {"GiveOrder", "GiveOrderToUnit", "GiveOrderToUnitMap", "GiveOrderToUnitArray", "GiveOrderArrayToUnit", "GiveOrderArrayToUnitMap",
	                         "GiveOrderArrayToUnitArray"}) SetFn(L, name, False);
	// IPathManager's extra node costs: QTPFS has none (SetNodeExtraCosts answers false)
	for (const char* name : {"SetPathNodeCosts", "SetPathNodeCost", "InitPathNodeCostsArray", "FreePathNodeCostsArray"}) SetFn(L, name, False);
	SetFn(L, "RequestPath", RequestPath);
	if (luaL_newmetatable(L, kPathMeta)) {
		SetFn(L, "__gc", PathGc);
		SetFn(L, "__index", PathIndex);
		SetFn(L, "__newindex", Nothing);
	}
	lua_pop(L, 1);
	for (const char* name : kRecoilUnsyncedNames) {
		lua_pushstring(L, name);
		lua_rawget(L, -2);
		const bool have = !lua_isnil(L, -1);
		lua_pop(L, 1);
		if (have) continue;
		lua_pushstring(L, name);
		lua_pushstring(L, (std::string("Spring.") + name).c_str());
		lua_pushcclosure(L, MissingUnsynced, 1);
		lua_rawset(L, -3);
	}
	lua_settop(L, 0);

	std::string code;
	const std::string file = s.config.handle + "/draw.lua";
	if (!s.vfs.Load(file, "Mb", code)) { error = file + " not found in the unpacked archives"; return false; }
	const BudgetScope budgetScope(s, L, "draw.lua", true);
	if (luaL_loadbuffer(L, code.c_str(), code.size(), file.c_str()) != 0 || lua_pcall(L, 0, 0, 0) != 0) {
		error = file + ": " + (lua_tostring(L, -1) != nullptr ? lua_tostring(L, -1) : "?");
		lua_settop(L, 0);
		return false;
	}
	lua_settop(L, 0);
	return true;
}

}  // namespace

bool LuaHost::StartUnsynced(const UnsyncedConfig& config, std::string& error) {
	Impl& s = *impl_;
	if (!s.ready) { error = "the synced half is not ready"; return false; }
	if (s.unsyncedL != nullptr) { error = "already started"; return false; }
	s.unsynced = config;
	s.unsyncedRng.SetSeed(config.seed);
	bool ok = false;
	{
		const UnsyncedScope scope(s);
		ok = Build(s, config, error);
	}
	if (!ok && s.unsyncedL != nullptr) {
		lua_close(s.unsyncedL);
		s.unsyncedL = nullptr;
	}
	return ok;
}

bool LuaHost::RunStringUnsynced(const std::string& code, std::string& result) {
	if (impl_->unsyncedL == nullptr || impl_->inUnsynced) { result = "no state"; return false; }
	const UnsyncedScope scope(*impl_);
	return RunString(code, result);
}

bool LuaHost::RunsUnsynced() const { return impl_->unsyncedL != nullptr; }

std::vector<std::string> LuaHost::TakeUnsyncedMessages() {
	std::vector<std::string> out;
	out.swap(impl_->unsyncedMsgs);
	return out;
}

}  // namespace barsim::lua
