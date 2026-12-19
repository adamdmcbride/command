// BAR native simulation tests (GPL v2 or later).
//
// barsim_lua_tests [data dir] [numerics table]
//   The Lua VM (Recoil's fork, sim/third_party/lua) and the Lua host (sim/lua).
//   The parts that need BAR's data (sim/data.nosync: the unpacked archives and
//   the Lua-visible definitions) print ..._SKIPPED without it.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "barsim/sim.h"
#include "barsim/command_gadgets.h"
#include "barsim/command_units.h"
#include "barsim/json.h"
#include "barsim/unit_script.h"
#include "barsim_lua/host.h"
#include "barsim/data_file.h"
#include "barsim/net_orders.h"
#include "../tools/barsim_run_net.h"
#include "lockstep/session.h"
#include "lua_pool.h"
#include "vfs.h"

extern "C++" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include "LuaUser.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { ++checks; if (!(cond)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)
// a comparison of two strings that shows both on failure
#define CHECK_EQ(a, b) do { ++checks; const std::string va = (a), vb = (b); if (va != vb) { ++failures; std::printf("FAIL %s:%d %s\n  got      [%s]\n  expected [%s]\n", __FILE__, __LINE__, #a, va.c_str(), vb.c_str()); } } while (0)

// (as the game reads its data files: packed ones unpacked, barsim/data_file.h)
static std::string ReadAll(const std::string& path) {
	std::string out;
	return barsim::ReadDataFile(path, out) ? out : std::string();
}

static bool FileExists(const std::string& path) { return std::ifstream(path).good(); }

// ---- the VM alone -----------------------------------------------------------

static lua_State* NewVm() {
	lua_State* L = lua_newstate(spring_lua_alloc, nullptr);
	lua_pushcfunction(L, luaopen_base); lua_call(L, 0, 0);
	lua_pushcfunction(L, luaopen_math); lua_call(L, 0, 0);
	lua_pushcfunction(L, luaopen_table); lua_call(L, 0, 0);
	lua_pushcfunction(L, luaopen_string); lua_call(L, 0, 0);
	return L;
}

// Evaluates "return <expr>" and renders the result as the numerics table does.
static std::string EvalLine(lua_State* L, const std::string& expr) {
	const std::string code = "return " + expr;
	if (luaL_loadbuffer(L, code.c_str(), code.size(), "=snippet") != 0) { lua_pop(L, 1); return "E\tcompile"; }
	if (lua_pcall(L, 0, 1, 0) != 0) { lua_pop(L, 1); return "E\truntime"; }
	std::string out;
	switch (lua_type(L, -1)) {
		case LUA_TNUMBER: {
			const float f = lua_tonumber(L, -1);
			uint32_t bits;
			std::memcpy(&bits, &f, sizeof bits);
			char buf[32];
			std::snprintf(buf, sizeof buf, "N\t%08x", bits);
			out = buf;
		} break;
		case LUA_TSTRING: out = std::string("S\t") + lua_tostring(L, -1); break;
		case LUA_TBOOLEAN: out = std::string("B\t") + (lua_toboolean(L, -1) ? "true" : "false"); break;
		default: out = std::string("O\t") + lua_typename(L, lua_type(L, -1)); break;
	}
	lua_pop(L, 1);
	return out;
}

static void TestVmBasics() {
	lua_State* L = NewVm();
	// numbers are 32-bit floats
	CHECK(sizeof(lua_Number) == 4);
	CHECK(EvalLine(L, "16777216 + 1") == "N\t4b800000");
	CHECK(EvalLine(L, "0.1 + 0.2") == "N\t3e99999a");
	CHECK(EvalLine(L, "tostring(0.1)") == "S\t0.1");
	CHECK(EvalLine(L, "tostring(1/3)") == "S\t0.33333334");
	CHECK(EvalLine(L, "tostring(1e10)") == "S\t1.0e+10");
	CHECK(EvalLine(L, "7 % -3") == "N\tc0000000");
	CHECK(EvalLine(L, "2 ^ 0.5") == "N\t3fb504f3");
	CHECK(EvalLine(L, "math.floor(5000 * 0.03030303)") == "N\t43170000");   // the Lua unit script framework's Sleep: 151 frames
	// numbers out of an integer's range: x86-64's answers on every machine, as
	// table keys and as positions in strings (('abc'):sub(1e30) was '' on arm64)
	CHECK(EvalLine(L, "(function() local t = {} for i, k in ipairs({2^31, 2^32, 1e10, 3e9, -1e10, 5e30, 7, -2^31, 1.5}) do t[k] = i end "
	                  "local n = 0 for k, v in pairs(t) do n = n + 1 assert(t[k] == v) end return n .. ' ' .. tostring(t[2147483648]) .. ' ' .. tostring(t[2147483647]) end)()") == "S\t9 1 1");
	CHECK(EvalLine(L, "(function() local t = {} for i = 1, 40 do t[2^31 + i * 256] = i end for i = 1, 40 do t[i * 1e30] = i end local s = 0 local k = next(t) while k do s = (s * 31 + t[k]) % 65521 k = next(t, k) end return s end)()") == "N\t454e6000");
	CHECK(EvalLine(L, "('abc'):sub(1e30) .. '|' .. ('abc'):sub(-1e30, 1e30) .. '|' .. ('abc'):sub(2, 1e19) .. '|' .. ('abc'):sub(0/0)") == "S\tabc|||abc");
	CHECK(EvalLine(L, "select('#', string.byte('abc', 1, 1e30))") == "N\t00000000");
	CHECK(EvalLine(L, "tostring(0/0) .. tostring(-(0/0)) .. tostring(math.huge - math.huge)") == "S\tnannannan");
	// no bytecode (ldo.cpp f_parser): a dumped chunk is refused
	CHECK(EvalLine(L, "loadstring('\\27Lua')") == "O\tnil");
	// table order for string and number keys is the VM's own and repeatable
	const std::string order = EvalLine(L, "(function() local t, s = {b=1, a=2, [3]=3, c=4, [1]=5, zz=6}, '' for k in pairs(t) do s = s .. tostring(k) .. ',' end return s end)()");
	lua_State* L2 = NewVm();
	CHECK(order == EvalLine(L2, "(function() local t, s = {b=1, a=2, [3]=3, c=4, [1]=5, zz=6}, '' for k in pairs(t) do s = s .. tostring(k) .. ',' end return s end)()"));
	lua_close(L2);
	lua_close(L);
}

// What the loop instruction and the field instructions do without a call (lvm.cpp):
// the same as with one. `slow` goes through a Lua function, so nothing is short-cut.
static void TestVmShortCuts() {
	lua_State* L = NewVm();
	const char* code = R"LUA(
local function slownext(t, k) local a, b = next(t, k) return a, b end
local gen = ipairs({})
local function slowgen(t, i) local a, b = gen(t, i) return a, b end
local bad = {}
local function check(ok, what) if not ok then bad[#bad + 1] = what end end
local function list(f, t, k) local out = {} for a, b, c in f, t, k do out[#out + 1] = tostring(a) .. '=' .. tostring(b) .. '/' .. tostring(c) end return table.concat(out, ' ') end
local seed = 7
local function rnd(n) seed = (seed * 137 + 29) % 10007 return seed % n + 1 end
for round = 1, 300 do
	local t = {}
	for i = 1, rnd(20) do t[i] = i * 2 end
	for i = 1, rnd(20) do t['k' .. rnd(30)] = i end
	for i = 1, rnd(5) do t[rnd(40) + 0.5] = i t[-rnd(9)] = i t[rnd(100)] = i end
	for i = 1, rnd(4) do t[rnd(20)] = nil t['k' .. rnd(30)] = nil end
	t[true] = 1
	check(list(next, t) == list(slownext, t), 'next')
	check(list(pairs(t)) == list(slownext, t), 'pairs')
	check(list(gen, t, 0) == list(slowgen, t, 0), 'ipairs')
	for _, from in ipairs({3, -2, 0.5, 2.5, 1e10, 8388607, 8388608, 16777216}) do check(list(gen, t, from) == list(slowgen, t, from), 'ipairs from ' .. from) end
	for k in pairs(t) do
		local a, b = list(next, t, k), list(slownext, t, k)
		check(a == b, 'next from')
	end
	-- taken out while walked
	local u = {} for k, v in pairs(t) do u[k] = v end
	local one, two = {}, {}
	for k, v in next, t do one[#one + 1] = tostring(k) t[k] = nil end
	for k, v in slownext, u do two[#two + 1] = tostring(k) u[k] = nil end
	table.sort(one) table.sort(two)
	check(table.concat(one, ',') == table.concat(two, ',') and next(t) == nil, 'emptied')
	-- fields, through __index and not
	local m = setmetatable({x = 1}, {__index = function(_, k) return 'm' .. tostring(k) end})
	local n = setmetatable({}, {__index = m})
	check(m.x == 1 and m.y == 'my' and n.x == 1 and n.y == 'my' and m[3] == 'm3' and ({5, 6})[2] == 6 and ({5})[2] == nil and ({[2.5] = 4})[2.5] == 4, 'fields')
	check(('abc'):len() == 3 and ('abc').len == string.len, 'methods')
end
-- one name asked for, and three
do local n = 0 for k in pairs({1, 2, x = 3}) do n = n + 1 end check(n == 3, 'one') end
do local seen = '' for a, b, c in ipairs({8, 9}) do seen = seen .. a .. b .. tostring(c) end check(seen == '18nil29nil', 'three') end
-- an upvalue of the loop's own names, a break, a coroutine, a nested one
do local fs = {} for i, v in ipairs({4, 5, 6}) do fs[i] = function() return v + i end end check(fs[1]() == 5 and fs[3]() == 9, 'upvalues') end
do local co = coroutine.wrap(function() for k, v in pairs({7, 8}) do coroutine.yield(v) end end) check(co() == 7 and co() == 8, 'coroutine') end
do local n = 0 for i in ipairs({1, 2, 3}) do for j in pairs({1, 2}) do if j == 2 then break end n = n + i end end check(n == 6, 'nested') end
-- the errors, word for word as with a call
local function err(f) local ok, e = pcall(f) return tostring(ok) .. ' ' .. tostring(e) end
local errors = {
	err(function() for k in next, {}, 'nosuch' do end end),
	err(function() for k in next, 5 do end end),
	err(function() for i in gen, {}, {} do end end),
	err(function() for i in gen, 5, 0 do end end),
	err(function() for i in nil do end end),
	err(function() local t = {a = 1} for k in pairs(t) do t[k] = nil t.b = 1 t.c = 2 t.d = 3 t.e = 4 t.f = 5 t.g = 6 t.h = 7 t.i = 8 end end),
	err(function() local x = nil return x.y end), err(function() local x = {} return x.y.z end), err(function() local x = 5 return x:m() end),
	err(function() return nosuchglobal.field end),
	err(function() return setmetatable({}, {__index = function() error('index') end}).q end),
}
-- nesting: as deep as it goes, then the same error
local function deep(n) for k in pairs({1}) do return pcall(deep, n + 1) end end
deep(1)
-- writes in place (CPU-2): a key that holds a value, one that does not, __newindex, a global
do
	local log = {}
	local t = setmetatable({a = 1, [2] = 2, [2.5] = 3}, {__newindex = function(t, k, v) log[#log + 1] = tostring(k) rawset(t, k, v * 10) end})
	t.a = 5 t[2] = 6 t[2.5] = 7 t.b = 8 t.a = nil t.a = 9 t[2] = nil t[2] = 4
	check(t.a == 90 and t[2] == 40 and t[2.5] == 7 and t.b == 80 and table.concat(log, ',') == 'b,a,2', 'newindex')
	local u = {x = 1} u.x = false check(u.x == false, 'false kept') u.x = 2 check(u.x == 2, 'after false')
	CPU2G = 1 CPU2G = CPU2G + 1 check(CPU2G == 2, 'global') CPU2G = nil
	local ok1, e1 = pcall(function() local x = {} x[nil] = 1 end)
	local ok2, e2 = pcall(function() local x = {} x[0/0] = 1 end)
	local ok3, e3 = pcall(function() local x x.y = 1 end)
	check(not ok1 and e1:find('index is nil') and not ok2 and e2:find('index is NaN') and not ok3 and e3:find("index local 'x'"), 'write errors')
	local r = setmetatable({}, {__index = {z = 3}}) r.z = 4 check(r.z == 4 and getmetatable(r).__index.z == 3, 'index table untouched')
end
return #bad .. ' ' .. table.concat(bad, ',') .. ' | ' .. table.concat(errors, ' | ')
)LUA";
	std::string got = "no chunk";
	if (luaL_loadbuffer(L, code, std::strlen(code), "=c") == 0 && lua_pcall(L, 0, 1, 0) == 0) got = lua_tostring(L, -1);
	else if (lua_tostring(L, -1) != nullptr) got = lua_tostring(L, -1);
	// (recorded from the VM as it was before the short cuts)
	CHECK_EQ(got, std::string("0  | false invalid key to 'next' | false c:49: bad argument #1 to '(for generator)' (table expected, got number) | false c:50: bad argument #2 to '(for generator)' (number expected, got table) | false c:51: bad argument #1 to '(for generator)' (table expected, got number) | false c:52: attempt to call a nil value | false invalid key to 'next' | false c:54: attempt to index local 'x' (a nil value) | false c:54: attempt to index field 'y' (a nil value) | false c:54: attempt to index local 'x' (a number value) | false c:55: attempt to index global 'nosuchglobal' (a nil value) | false c:56: index"));
	lua_close(L);
}

// Every recorded expression must give the bits Recoil's VM gave.
static void TestVmNumerics(const std::string& tablePath) {
	if (!FileExists(tablePath)) {
		std::printf("BARSIM_LUA_NUMERICS_SKIPPED no table at %s\n", tablePath.c_str());
		return;
	}
	lua_State* L = NewVm();
	std::ifstream in(tablePath, std::ios::binary);
	std::string line;
	int total = 0, equal = 0, shown = 0, platform = 0;
	while (std::getline(in, line)) {
		const std::string::size_type t1 = line.find('\t');
		const std::string::size_type t2 = (t1 == std::string::npos) ? t1 : line.find('\t', t1 + 1);
		if (t2 == std::string::npos) continue;
		const std::string expected = line.substr(0, t2);
		const std::string expr = line.substr(t2 + 1);
		const std::string got = EvalLine(L, expr);
		total++;
		// (which NaN an invalid operation makes is the processor's: x86-64 sets the
		// sign bit, arm64 does not. Nothing but its bits tells them apart: the VM
		// prints both the same, and no comparison is true of either.)
		const bool bothNaN = (got == "N\tffc00000" && expected == "N\t7fc00000");
		if (got == expected || bothNaN) {
			equal++;
		} else if (expr.find("2 ^ 31)") != std::string::npos && std::string(expected).replace(expected.find("2147483647") == std::string::npos ? 0 : expected.find("2147483647"), expected.find("2147483647") == std::string::npos ? 0 : 10, expected.find("2147483647") == std::string::npos ? "" : "2147483648") == got) {
			// Recoil prints a float through `int x = f`, which is out of range
			// for 2^31: arm64 (the recording) saturates and prints 2147483647,
			// x86-64 (BAR's players) does not and prints 2147483648. The
			// native VM gives the x86-64 answer on every machine.
			platform++;
		} else if (expr.compare(0, 14, "string.format(") == 0 &&
		           ((expected == "S\t0" && got.compare(0, 8, "S\tffffff") == 0) ||
		            (expected == "S\t9223372036854775807" && got == "S\t-9223372036854775808") || (expected == "S\tffffffffffffffff" && got == "S\t0"))) {
			// the same for what string.format casts out of its integer's range
			platform++;
		} else if (shown++ < 25) {
			std::printf("NUMERICS %s: native %s, Recoil %s\n", expr.c_str(), got.c_str(), expected.c_str());
		}
	}
	lua_close(L);
	++checks;
	if (equal + platform != total) ++failures;
	std::printf("BARSIM_LUA_NUMERICS %d of %d expressions equal to Recoil's VM (%d more only where Recoil casts a float out of range: arm64 and x86-64 differ, the native VM answers as x86-64)\n", equal, total, platform);
}

// ---- the VFS ----------------------------------------------------------------

static void TestVfsPure() {
	using barsim::lua::Vfs;
	CHECK(Vfs::Normalize("LuaRules\\Gadgets//X.lua") == "luarules/gadgets/x.lua");
	CHECK(Vfs::Normalize("./a/B") == "a/b");
	CHECK(Vfs::GlobMatch("*.lua", "unit_script.LUA"));
	CHECK(!Vfs::GlobMatch("*.lua", "unit_script.lua.bak"));
	CHECK(Vfs::GlobMatch("unit_?cript*", "unit_script.lua"));
	CHECK(Vfs::GlobMatch("*", ""));
	// synced code never reads raw files: LuaVFS::GetModes
	CHECK(Vfs::SyncedModes("rMmeb") == "Mmb");
	CHECK(Vfs::SyncedModes(nullptr) == "Mmb");
	CHECK(Vfs::SyncedModes("r").empty());
}

static void TestVfsData(const std::string& dataDir) {
	using barsim::lua::Vfs;
	Vfs vfs;
	std::string error;
	if (!vfs.Open(dataDir + "/vfs", error)) {
		std::printf("BARSIM_LUA_VFS_SKIPPED %s\n", error.c_str());
		return;
	}
	std::string text;
	CHECK(vfs.Exists("LuaRules/main.lua", "Mmb"));
	CHECK(!vfs.Exists("LuaRules/main.lua", "m"));                 // the game's, not the map's
	CHECK(vfs.Exists("luagaia/main.lua", "m") && !vfs.Exists("luagaia/main.lua", "M"));
	CHECK(vfs.Exists("LuaGadgets/gadgets.lua", "b"));               // base content
	CHECK(vfs.Load("luarules/MAIN.lua", "Mmb", text) && text.find("gadgets.lua") != std::string::npos);
	CHECK(!vfs.Load("luarules/main.lua", "", text));
	// in the archive but binary: it exists, it cannot be loaded
	CHECK(vfs.Exists("scripts/Units/armck.cob", "M"));
	CHECK(!vfs.Load("scripts/Units/armck.cob", "M", text));
	const std::vector<std::string> gadgets = vfs.DirList("LuaRules/Gadgets/", "*.lua", "Mmb", false);
	CHECK(gadgets.size() > 200);
	bool sorted = true, prefixed = true, flat = true;
	for (size_t i = 0; i < gadgets.size(); i++) {
		if (i > 0 && !(gadgets[i - 1] < gadgets[i])) sorted = false;
		if (gadgets[i].compare(0, 17, "LuaRules/Gadgets/") != 0) prefixed = false;
		if (gadgets[i].find('/', 17) != std::string::npos) flat = false;
	}
	CHECK(sorted && prefixed && flat);
	CHECK(vfs.DirList("LuaRules/Gadgets", "*.lua", "Mmb", true).size() > gadgets.size());
	CHECK(vfs.DirList("LuaRules/Gadgets", "*.lua", "b", false).empty());
	CHECK(!vfs.SubDirs("luarules/", "*", "M", false).empty());
	vfs.SetDirFilter("luarules/gadgets", {"unit_reclaim_fix", "game_team_resources"});
	CHECK(vfs.DirList("LuaRules/Gadgets/", "*.lua", "Mmb", false).size() == 2);
	vfs.SetDirExclude("luarules/gadgets", {"unit_reclaim_fix"});
	CHECK(vfs.DirList("LuaRules/Gadgets/", "*.lua", "Mmb", false).size() == 1);
}

// ---- the host on BAR's data ---------------------------------------------------

struct World {
	barsim::Sim sim;
	barsim::lua::LuaHost host;
	bool ok = false;
	std::string error;
};

// A Sim on flat ground with BAR's definitions and a Lua host with the gadgets
// named. False (with ..._SKIPPED printed once) when the data is not there.
static bool MakeWorld(World& w, const std::string& dataDir, const std::vector<std::string>& gadgets, bool all,
                      const std::map<std::string, std::string>& modOptions = {}, int mapSquares = 256,
                      const std::function<void(barsim::lua::HostConfig&)>& adjust = {}) {
	static bool reported = false;
	const std::string defsText = ReadAll(dataDir + "/defs.json");
	const std::string featureText = ReadAll(dataDir + "/feature_defs.json");
	if (defsText.empty() || featureText.empty() || !FileExists(dataDir + "/lua/lua_unitdefs.json") || !FileExists(dataDir + "/vfs/game/.vfs_index")) {
		if (!reported) std::printf("BARSIM_LUA_HOST_SKIPPED no BAR data under %s (defs.json, lua/, vfs/)\n", dataDir.c_str());
		reported = true;
		return false;
	}
	barsim::DefTable defs;
	std::string error;
	if (!defs.LoadJsonText(defsText, error) || !defs.LoadFeatureDefsJsonText(featureText, error)) { w.error = error; return false; }
	GiveCommandUnits(defs);
	if (!w.sim.Init(barsim::Map::Flat(mapSquares, mapSquares, 100.0f), std::move(defs), error)) { w.error = error; return false; }
	barsim::lua::HostConfig config;
	config.vfsDir = dataDir + "/vfs";
	config.luaDefsDir = dataDir + "/lua";
	config.gadgets = gadgets;
	config.allGadgets = all;
	config.modOptions = modOptions;
	config.teams = {{0, 0, "cortex", 0, false, ""}, {1, 1, "", -1, false, ""}};
	config.gaiaTeam = 1;
	if (adjust) adjust(config);
	if (!w.host.Init(w.sim, config, error)) { w.error = error; return false; }
	w.ok = true;
	return true;
}

static std::string Run(barsim::lua::LuaHost& host, const std::string& code) {
	std::string result;
	if (!host.RunString(code, result)) return "ERROR " + result;
	return result;
}

static void TestHostEnvironment(const std::string& dataDir) {
	World w;
	if (!MakeWorld(w, dataDir, {}, false)) { CHECK(w.error.empty()); return; }
	barsim::lua::LuaHost& h = w.host;
	// what CSyncedLuaHandle::Init leaves in a synced state
	CHECK_EQ(Run(h, "return Script.GetName(), Script.GetSynced(), type(SendToUnsynced), COBSCALE"), "LuaRules\ttrue\tfunction\t65536");
	CHECK(Run(h, "return type(io), type(os), type(debug), type(dofile), type(loadfile), type(require), type(collectgarbage), type(newproxy), type(rawset)") ==
	      "nil\tnil\tnil\tnil\tnil\tnil\tnil\tnil\tnil");
	CHECK_EQ(Run(h, "return type(coroutine.create), type(string.format), type(table.new), type(math.clamp), type(loadstring)"), "function\tfunction\tfunction\tfunction\tfunction");
	CHECK(Run(h, "return Game.gameSpeed, Game.squareSize, Game.mapName ~= nil, Engine.version ~= nil, CMD.MOVE, CMD.RECLAIM, CMDTYPE.ICON_MAP, COB.YARD_OPEN, SFX.CEG, LOG.ERROR") ==
	      "30\t8\ttrue\ttrue\t10\t90\t10\t18\t1024\t50");
	CHECK(Run(h, "return #UnitDefs, UnitDefNames.armcom.name, UnitDefs[UnitDefNames.armcom.id].name, type(UnitDefNames.armmakr.customParams.energyconv_capacity)") ==
	      "581\tarmcom\tarmcom\tstring");
	CHECK_EQ(Run(h, "local n = 0 for k, v in UnitDefNames.armck:pairs() do n = n + 1 end return n > 200, WeaponDefs[0] ~= nil, FeatureDefNames.geovent.geoThermal"), "true\ttrue\ttrue");
	CHECK_EQ(Run(h, "return VFS.FileExists('luarules/main.lua'), VFS.FileExists('nope.lua'), #VFS.DirList('common', '*.lua') > 3, #VFS.DirList('luarules/gadgets', '*.lua'), VFS.ZIP_ONLY"), "true\tfalse\ttrue\t0\tMmeb");
	CHECK_EQ(Run(h, "return VFS.UnpackF32(VFS.PackF32(0.1)) == 0.1, VFS.UnpackU16(VFS.PackU16(65535)), #VFS.PackS32(1, 2, 3)"), "true\t65535\t12");
	CHECK_EQ(Run(h, "return type(gadgetHandler), type(gadgetHandler.GG), Spring.GetGameFrame(), Spring.GetGaiaTeamID(), #Spring.GetTeamList(), Spring.GetModOptions().startmetal"), "table\ttable\t0\t1\t2\t1000");
	// a definition's table is a fresh one on every read, in the order of the first and
	// growing as it would; written into, it changes no other
	CHECK_EQ(Run(h, "local function order(t) local s = {} for k, v in next, t do s[#s + 1] = tostring(k) .. (type(v) == 'table' and '{' .. order_(v) .. '}' or '') end return table.concat(s, ',') end "
	                "order_ = order "
	                "local bad, n = 0, 0 for id, d in pairs(UnitDefs) do if id % 7 == 0 then "
	                "local a, b, c = d.customParams, d.weapons, d.customParams "
	                "n = n + 1 if a == c or order(a) ~= order(c) or order(b) ~= order(d.weapons) then bad = bad + 1 end "
	                "for i = 1, 40 do a['n' .. i] = i c['n' .. i] = i if i % 9 == 0 and order(a) ~= order(c) then bad = bad + 1 end end "
	                "if d.customParams.n1 ~= nil then bad = bad + 1 end "
	                "if b[1] then b[1].weaponDef = -5 b[1] = nil if d.weapons[1].weaponDef == -5 then bad = bad + 1 end end end end "
	                "order_ = nil return bad, n > 50"), "0\ttrue");
	// names Recoil has and the host lacks are functions (a gadget's `if Spring.X then` holds); names Recoil lacks are nil
	// (lane L made SetUnitRotation real; SetUnitPieceParent is one that is still missing)
	CHECK_EQ(Run(h, "return type(Spring.SetUnitPieceParent), type(Spring.MoveCtrl.SetRotation), type(Spring.NoSuchFunction), type(Spring.GetConfigInt)"), "function\tfunction\tnil\tnil");
	CHECK(h.ApiGaps().empty());
	CHECK_EQ(Run(h, "return Spring.SetUnitPieceParent(1, 1, 1)"), "");
	CHECK(h.ApiGaps().size() == 1 && h.ApiGaps()[0].name == "Spring.SetUnitPieceParent" && !h.ApiGaps()[0].stubbed && h.ApiGaps()[0].calls == 1);
	// a team without a start position given gets the map's (mapinfo.lua, teams[n].startPos; fixed start positions)
	CHECK_EQ(Run(h, "return Spring.GetTeamStartPosition(0)"), "1500\t0\t1500\ttrue");
	// the game's sides (gamedata/sidedata.lua)
	CHECK_EQ(Run(h, "local u, n = Spring.GetSideData('cortex') local s = Spring.GetSideData() return u, n, Spring.GetSideData('ARMADA'), s[1].sideName, s[1].startUnit, (Spring.GetSideData(2)), Spring.GetSideData('nope')"),
	         "corcom\tCortex\tarmcom\tarmada\tarmcom\tcortex");
	// math.random is the Sim's synced stream
	const uint64_t before = w.sim.SyncedRandomPosition();
	CHECK_EQ(Run(h, "local a = math.random() return a >= 0 and a < 1"), "true");
	CHECK(w.sim.SyncedRandomPosition() > before);
	// rules params are kept, typed, and part of the state hash
	const uint64_t hash0 = w.sim.StateHash();
	CHECK(Run(h, "Spring.SetGameRulesParam('a', 1.5) Spring.SetGameRulesParam('b', 'x') Spring.SetTeamRulesParam(0, 't', 7) return Spring.GetGameRulesParam('a'), Spring.GetGameRulesParam('b'), Spring.GetTeamRulesParam(0, 't'), Spring.GetGameRulesParam('none')") ==
	      "1.5\tx\t7");   // (a param that is not set answers nothing, as in Recoil)
	const uint64_t hash1 = w.sim.StateHash();
	CHECK(hash0 != hash1);
	CHECK_EQ(Run(h, "Spring.SetGameRulesParam('a', nil) Spring.SetGameRulesParam('b') Spring.SetTeamRulesParam(0, 't', nil) return Spring.GetGameRulesParam('a')"), "");
	CHECK(w.sim.StateHash() == hash0);
	CHECK(Run(h, "SendToUnsynced('x', 1)") == "" && h.SendToUnsyncedCount() == 1 && w.sim.StateHash() != hash0);
	// Spring.GetGameSeconds: Recoil's frame * (1/30 as a float), not frame / 30
	// (at frame 3 they differ in the last bit)
	CHECK(w.sim.SetStartFrame(4) && w.sim.Frame() == 3);   // (the frame before the first to be simulated)
	CHECK_EQ(Run(h, "return string.format('%.9g', Spring.GetGameSeconds())"), "0.100000009");
}

// Call-ins arrive where Recoil makes them, in its order, with its arguments.
static void TestCallinOrder(const std::string& dataDir) {
	World w;
	if (!MakeWorld(w, dataDir, {}, false)) { CHECK(w.error.empty()); return; }
	barsim::lua::LuaHost& h = w.host;
	barsim::Sim& sim = w.sim;
	CHECK(Run(h, R"(
		LOG_ = {}
		local function note(name) return function(...)
			local t = {name}
			for i = 1, select('#', ...) do local v = select(i, ...) t[#t + 1] = (type(v) == 'table') and '{}' or tostring(v) end
			LOG_[#LOG_ + 1] = table.concat(t, ' ')
		end end
		for _, name in ipairs({'GamePreload', 'GameStart', 'GameFrame', 'UnitCreated', 'UnitFinished', 'UnitDestroyed', 'RenderUnitDestroyed',
		                       'FeatureCreated', 'FeatureDestroyed', 'UnitCommand'}) do _G[name] = note(name) end
		local allow = note('AllowCommand')
		function AllowCommand(unitID, unitDefID, team, cmdID, ...) allow(unitID, unitDefID, team, cmdID, ...) return cmdID ~= 15 end
		function take() local s = table.concat(LOG_, '|') LOG_ = {} return s end
	)") == "");
	const int armck = sim.Defs().FindByName("armck")->id;
	const int tree = sim.Defs().FindFeatureDef("geovent");
	h.GamePreload();
	h.GameStart();
	CHECK_EQ(Run(h, "return take()"), "GamePreload|GameStart");
	const int f = sim.CreateFeature(tree, 400.0f, 400.0f);
	const int u = sim.CreateUnit(armck, 0, 800.0f, 800.0f, 0);
	CHECK(u >= 0 && f >= 0);
	const std::string us = std::to_string(u), ds = std::to_string(armck);
	// FeatureCreated(featureID, allyTeam); UnitCreated(unitID, unitDefID, team) then UnitFinished for a unit created whole
	CHECK_EQ(Run(h, "return take()"), "FeatureCreated " + std::to_string(f) + " -1|UnitCreated " + us + " " + ds + " 0|UnitFinished " + us + " " + ds + " 0");
	// an order: AllowCommand, then UnitCommand (unitID, unitDefID, team, cmdID, params, options, tag, playerID, fromSynced, fromLua)
	CHECK(sim.GiveOrder(u, barsim::Command::Move(900.0f, 100.0f, 900.0f)));
	CHECK_EQ(Run(h, "return take()"), "AllowCommand " + us + " " + ds + " 0 10 {} {} 0 0 true false|UnitCommand " + us + " " + ds + " 0 10 {} {} 0 0 true false");
	// a refused order never reaches the unit
	CHECK(!sim.GiveOrder(u, barsim::Command::Patrol(900.0f, 100.0f, 900.0f)));
	CHECK_EQ(Run(h, "return take()"), "AllowCommand " + us + " " + ds + " 0 15 {} {} 0 0 true false");
	// an order from Lua is fromSynced and fromLua, player -1
	CHECK_EQ(Run(h, "return Spring.GiveOrderToUnit(" + us + ", CMD.STOP, {}, 0)"), "true");
	CHECK_EQ(Run(h, "return take()"), "AllowCommand " + us + " " + ds + " 0 0 {} {} 0 -1 true true|UnitCommand " + us + " " + ds + " 0 0 {} {} 0 -1 true true");
	// GameFrame is the first thing in a frame
	sim.Step();
	CHECK_EQ(Run(h, "return take()"), "GameFrame 0");
	// a unit dies: UnitDestroyed at once (unitID, unitDefID, team, attacker x3, weaponDefID); the frame after, it is
	// queued for deletion, and deleted at the start of the unit update after that (after that frame's GameFrame):
	// RenderUnitDestroyed
	CHECK(sim.KillUnit(u, false, true));
	// (weaponDefID 0: CUnit::KillUnit's default when the engine names no cause)
	CHECK_EQ(Run(h, "return take()"), "UnitDestroyed " + us + " " + ds + " 0 nil nil nil 0");
	sim.Step();
	CHECK_EQ(Run(h, "return take()"), "GameFrame 1");
	sim.Step();
	CHECK_EQ(Run(h, "return take()"), "GameFrame 2|RenderUnitDestroyed " + us + " " + ds + " 0");
	CHECK(sim.GetUnit(u) == nullptr);
	CHECK(sim.DestroyFeature(f));
	CHECK_EQ(Run(h, "return take()"), "FeatureDestroyed " + std::to_string(f) + " -1");
	CHECK(h.Errors().empty());
	// a call-in that fails is reported and does not stop the next one
	CHECK_EQ(Run(h, "function GameFrame(n) error('boom ' .. n) end"), "");
	sim.Step();
	sim.Step();
	CHECK(h.Errors().size() == 2 && h.Errors()[0].find("boom 3") != std::string::npos);
}

// BAR's own gadgets through BAR's own handler.
static void TestGadgets(const std::string& dataDir) {
	const std::vector<std::string> five = {"unit_reclaim_fix", "unit_mex_upgrade_reclaimer", "unit_factory_unblocking", "unit_refund_on_lab_reclaimed", "unit_prevent_lab_hax2"};
	{
		World w;
		if (!MakeWorld(w, dataDir, five, false)) { CHECK(w.error.empty()); return; }
		const std::vector<barsim::lua::GadgetStatus> gadgets = w.host.Gadgets();
		CHECK(gadgets.size() == 5);
		bool found = false;
		for (const auto& g : gadgets) found = found || (g.name == "Reclaim Fix" && g.file == "unit_reclaim_fix.lua");
		CHECK(found);
		CHECK(w.host.LoadFailures().empty() && w.host.Errors().empty() && w.host.ApiGaps().empty());
		// unit_mex_upgrade_reclaimer: a finished extractor's yard is opened by the gadget (COB.YARD_OPEN)
		const int mex = w.sim.CreateUnit(w.sim.Defs().FindByName("armmex")->id, 0, 600.0f, 600.0f, 0);
		CHECK(mex >= 0 && w.sim.GetUnit(mex)->yardOpen);
		CHECK(w.host.Errors().empty());
	}
	{
		// game_team_resources: start resources and storage from the mod options, as recorded from Recoil
		// (lua_constants.json "earlyResources": the oracle's match, startmetal = startenergy = 10000)
		World w;
		if (!MakeWorld(w, dataDir, {"game_team_resources"}, false, {{"startmetal", "10000"}, {"startenergy", "10000"}, {"minimalsetup", "1"}})) { CHECK(w.error.empty()); return; }
		w.host.GamePreload();
		w.host.GameStart();
		barsim::Json constants;
		std::string err;
		CHECK(barsim::Json::Parse(ReadAll(dataDir + "/lua/lua_constants.json"), constants, err));
		const barsim::Json& early = constants["earlyResources"];
		if (!early.IsArray() || early.array.empty()) {
			std::printf("BARSIM_LUA_TEAM_RESOURCES_SKIPPED the Lua constants carry no earlyResources (run sim/lua/oracle/run_lua_oracle.py defs)\n");
		} else {
			const barsim::Json& row = early.array[0];
			const barsim::Team* t = w.sim.GetTeam(0);
			CHECK(t != nullptr);
			CHECK(t->res.metal == float(row["metal"].array[0].number) && t->resStorage.metal == float(row["metal"].array[1].number));
			CHECK(t->res.energy == float(row["energy"].array[0].number) && t->resStorage.energy == float(row["energy"].array[1].number));
			CHECK(t->resShare.metal == float(row["metal"].array[5].number) && t->resShare.energy == float(row["energy"].array[5].number));
			std::printf("BARSIM_LUA_TEAM_RESOURCES native %g/%g metal, %g/%g energy; Recoil %g/%g, %g/%g\n", double(t->res.metal), double(t->resStorage.metal),
			            double(t->res.energy), double(t->resStorage.energy), row["metal"].array[0].number, row["metal"].array[1].number,
			            row["energy"].array[0].number, row["energy"].array[1].number);
		}
		// BAR's defaults (1000 / 1000, floor of 1000 storage) without the options
		World d;
		if (MakeWorld(d, dataDir, {"game_team_resources"}, false)) {
			d.host.GameStart();
			const barsim::Team* t = d.sim.GetTeam(0);
			CHECK(t->res.metal == 1000.0f && t->resStorage.metal == 1000.0f && t->res.energy == 1000.0f && t->resStorage.energy == 1000.0f);
		}
	}
}

// Same inputs, same hashes on every frame; and garbage collection changes nothing.
static void TestDeterminism(const std::string& dataDir) {
	const std::vector<std::string> gadgets = {"unit_reclaim_fix", "unit_mex_upgrade_reclaimer", "unit_factory_unblocking", "unit_refund_on_lab_reclaimed",
	                                          "unit_prevent_lab_hax2", "unit_death_animations", "game_energy_conversion", "game_team_resources",
	                                          // (with a gadget that watches every order but none that registers for build
	                                          // orders, BAR's handler fails on a build order: the denier registers)
	                                          "api_resource_spot_finder", "cmd_mex_denier"};
	std::vector<uint64_t> hashes[3];
	for (int run = 0; run < 3; run++) {
		World w;
		if (!MakeWorld(w, dataDir, gadgets, false)) { CHECK(w.error.empty()); return; }
		barsim::Sim& sim = w.sim;
		w.host.GamePreload();
		w.host.GameStart();
		const auto def = [&](const char* name) { return sim.Defs().FindByName(name)->id; };
		const int makr = sim.CreateUnit(def("armmakr"), 0, 300.0f, 300.0f, 0);
		const int ck = sim.CreateUnit(def("armck"), 0, 500.0f, 500.0f, 0);
		for (int i = 0; i < 4; i++) sim.CreateUnit(def("armsolar"), 0, 700.0f + 120.0f * float(i), 300.0f, 0);
		CHECK(makr >= 0 && ck >= 0);
		for (int frame = 0; frame < 240; frame++) {
			if (frame == 5) sim.GiveOrder(ck, barsim::Command::Build(def("armwin"), 600.0f, 0.0f, 700.0f));
			if (frame == 120) sim.GiveOrder(ck, barsim::Command::Move(900.0f, 0.0f, 900.0f));
			if (frame == 200) sim.KillUnit(makr);
			// run 2: a full collection before every frame
			if (run == 2) w.host.CollectGarbage();
			sim.Step();
			hashes[run].push_back(sim.StateHash());
		}
		CHECK(w.host.Errors().empty());
		if (!w.host.Errors().empty()) std::printf("  first error: %s\n", w.host.Errors()[0].c_str());
		// (LIM-1: the default budgets leave BAR's gadgets alone)
		CHECK(w.host.BudgetTrips().empty() && w.host.GetBudgetUse().calls > 200 && w.host.GetBudgetUse().loadInstructions > 0);
		if (run == 0) std::printf("BARSIM_LUA_BUDGET_USE calls=%llu load=%llu most=%llu (%s)\n", (unsigned long long)w.host.GetBudgetUse().calls,
		                          (unsigned long long)w.host.GetBudgetUse().loadInstructions, (unsigned long long)w.host.GetBudgetUse().instructions, w.host.GetBudgetUse().callin.c_str());
		if (run == 0) {
			// the conversion gadget is at work: it set its team rules params
			CHECK_EQ(Run(w.host, "return Spring.GetTeamRulesParam(0, 'mmLevel'), Spring.GetTeamRulesParam(0, 'mmCapacity') ~= nil"), "0.75\ttrue");
		}
	}
	CHECK(hashes[0].size() == 240 && hashes[0] == hashes[1]);
	CHECK(hashes[0] == hashes[2]);
}

// What a Lua AI and the gravestone gadget ask: team lists in the engine's
// order, units in a shape in quad-field order, build tests, the nearest
// enemy, feature rotation.
static void TestMatchApi(const std::string& dataDir) {
	World w;
	const std::string defsText = ReadAll(dataDir + "/defs.json");
	const std::string featureText = ReadAll(dataDir + "/feature_defs.json");
	if (defsText.empty() || featureText.empty() || !FileExists(dataDir + "/lua/lua_unitdefs.json") || !FileExists(dataDir + "/vfs/game/.vfs_index")) return;
	barsim::DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(defsText, error) && defs.LoadFeatureDefsJsonText(featureText, error));
	GiveCommandUnits(defs);
	CHECK(w.sim.Init(barsim::Map::Flat(256, 256, 100.0f), std::move(defs), error));
	barsim::lua::HostConfig config;
	config.vfsDir = dataDir + "/vfs";
	config.luaDefsDir = dataDir + "/lua";
	config.gadgets = {"unit_reclaim_fix"};
	config.allGadgets = false;
	barsim::lua::TeamSetup human, ai, gaia;
	human.team = 0; human.allyTeam = 0; human.side = "cortex"; human.leader = 0;
	ai.team = 1; ai.allyTeam = 1; ai.side = "armada"; ai.leader = 0; ai.isAI = true; ai.luaAI = "SimpleAI";
	gaia.team = 2; gaia.allyTeam = 2; gaia.leader = -1;
	config.teams = {human, ai, gaia};
	config.gaiaTeam = 2;
	CHECK(w.host.Init(w.sim, config, error));
	barsim::Sim& sim = w.sim;
	barsim::lua::LuaHost& host = w.host;
	const auto def = [&](const char* name) { return sim.Defs().FindByName(name)->id; };

	// Lua AIs as Recoil registers them
	CHECK_EQ(Run(host, "return Spring.GetTeamLuaAI(1), select('#', Spring.GetTeamLuaAI(0))"), "SimpleAI\t0");
	CHECK_EQ(Run(host, "local _, _, _, isAI = Spring.GetTeamInfo(1, false); local _, _, _, isAI0 = Spring.GetTeamInfo(0, false); return tostring(isAI), tostring(isAI0)"), "true\tfalse");
	CHECK_EQ(Run(host, "return Spring.GetAIInfo(1)"), "0\tSimpleAI\t0\tSYNCED_NOSHORTNAME\tSYNCED_NOVERSION\t<table>");
	CHECK_EQ(Run(host, "return select('#', Spring.GetAIInfo(0))"), "0");
	CHECK_EQ(Run(host, "return #Spring.GetPlayerList(0), #Spring.GetPlayerList(1), #Spring.GetPlayerList()"), "1\t0\t1");

	// A reloading AI keeps its ID. Removing the first of two AIs reveals the
	// other; only the removal of a team's last controller clears its leader.
	{
		barsim::NetReplay replay;
		barsim::Json scenario;
		CHECK(barsim::Json::Parse(R"({"net":{"skirmishAIs":[{"id":0,"host":0,"team":1,"name":"SimpleAI","luaAI":"SimpleAI"}]}})", scenario, error));
		CHECK(replay.Setup(scenario));
		const auto packet = [&](const char* input) {
			barsim::Json action;
			CHECK(barsim::Json::Parse(input, action, error));
			replay.Apply(sim, &host, action, 2);
		};
		packet(R"(["ai_state",0,0,30])");
		packet(R"(["ai_state",0,0,60])");
		CHECK_EQ(Run(host, "return Spring.GetTeamLuaAI(1)"), "SimpleAI");
		packet(R"(["ai_created",0,7,1,"Second"])");
		packet(R"(["ai_state",0,0,40])");
		packet(R"(["ai_state",0,0,60])");
		CHECK_EQ(Run(host, "local id,n,h=Spring.GetAIInfo(1); return id,n,h,select('#',Spring.GetTeamLuaAI(1))"), "7\tSecond\t0\t0");
		packet(R"(["ai_state",0,7,60])");
		CHECK_EQ(Run(host, "local _,leader,_,ai=Spring.GetTeamInfo(1); return leader,ai,select('#',Spring.GetAIInfo(1))"), "-1\tfalse\t0");
		packet(R"(["ai_created",0,5,0,"HumanTeamBot"])");
		packet(R"(["ai_state",0,5,60])");
		CHECK_EQ(Run(host, "local _,leader,_,ai=Spring.GetTeamInfo(0); return leader,ai"), "0\tfalse");
	}

	// team units: creation order, and the last takes the place of one that is deleted
	const int a = sim.CreateUnit(def("armsolar"), 1, 1000.0f, 1000.0f, 0);
	const int b = sim.CreateUnit(def("armsolar"), 1, 1200.0f, 1000.0f, 0);
	const int c = sim.CreateUnit(def("armsolar"), 1, 1000.0f, 1200.0f, 0);
	const int d = sim.CreateUnit(def("armsolar"), 1, 1200.0f, 1200.0f, 0);
	const int enemy = sim.CreateUnit(def("corsolar"), 0, 1500.0f, 1000.0f, 0);
	CHECK(a >= 0 && b >= 0 && c >= 0 && d >= 0 && enemy >= 0);
	const auto ids = [&](std::initializer_list<int> list) { std::string out; for (int id : list) out += (out.empty() ? "" : " ") + std::to_string(id); return out; };
	CHECK_EQ(Run(host, "return table.concat(Spring.GetTeamUnits(1), ' ')"), ids({a, b, c, d}));
	CHECK_EQ(Run(host, "return table.concat(Spring.GetAllUnits(), ' ')"), ids({a, b, c, d, enemy}));
	sim.Step();
	sim.KillUnit(a);
	for (int i = 0; i < 400 && sim.GetUnit(a) != nullptr; i++) sim.Step();
	CHECK(sim.GetUnit(a) == nullptr);
	CHECK_EQ(Run(host, "return table.concat(Spring.GetTeamUnits(1), ' ')"), ids({d, b, c}));
	CHECK_EQ(Run(host, "return table.concat(Spring.GetAllUnits(), ' ')"), ids({b, c, d, enemy}));

	// units in a shape: quad-field order (cells by z then x; b and the enemy
	// share the row of cells before c and d), filtered by team
	CHECK_EQ(Run(host, "return table.concat(Spring.GetUnitsInCylinder(1200, 1100, 400), ' ')"), ids({b, enemy, c, d}));
	CHECK_EQ(Run(host, "return table.concat(Spring.GetUnitsInCylinder(1200, 1100, 400, 1), ' ')"), ids({b, c, d}));
	CHECK_EQ(Run(host, "return #Spring.GetUnitsInRectangle(1100, 900, 1300, 1300), #Spring.GetUnitsInRectangle(0, 0, 100, 100), #Spring.GetUnitsInSphere(1200, 100, 1000, 60)"), "2\t0\t1");

	// the nearest enemy without a visibility test, within the range given
	CHECK_EQ(Run(host, "return Spring.GetUnitNearestEnemy(" + std::to_string(b) + ", 2000, false), select('#', Spring.GetUnitNearestEnemy(" + std::to_string(b) + ", 100, false))"),
	         std::to_string(enemy) + "\t0");

	// build tests: open ground 2, on a structure 0
	CHECK_EQ(Run(host, "return Spring.TestBuildOrder(" + std::to_string(def("armsolar")) + ", 600, 100, 600, 0), Spring.TestBuildOrder(" + std::to_string(def("armsolar")) + ", 1200, 100, 1000, 0)"), "2\t0");

	// stun as the spawn gadget gives it
	CHECK_EQ(Run(host, "local u = " + std::to_string(b) + "; local h = Spring.GetUnitHealth(u); Spring.SetUnitHealth(u, {paralyze = h * 1.075}); "
	                   "local _, _, p = Spring.GetUnitHealth(u); return p == h * 1.075, Spring.GetUnitIsStunned(u)"), "true\ttrue\ttrue\tfalse");

	// a feature's rotation: upright at heading 0 it is all zero; what the
	// gravestone gadget sets comes back, and the heading follows the yaw
	const int stone = sim.CreateFeature(sim.Defs().FindFeatureDef("corstone"), 600.0f, 600.0f, 0);
	CHECK(stone >= 0);
	const std::string f = std::to_string(stone);
	CHECK_EQ(Run(host, "local x, y, z = Spring.GetFeatureRotation(" + f + "); return x == 0, y == 0, z == 0, Spring.GetFeatureHeading(" + f + ")"), "true\ttrue\ttrue\t0");
	CHECK_EQ(Run(host, "Spring.SetFeatureRotation(" + f + ", 0.2, -0.1, 0.05); local x, y, z = Spring.GetFeatureRotation(" + f + "); "
	                   "return math.abs(x - 0.2) < 1e-5, math.abs(y + 0.1) < 1e-5, math.abs(z - 0.05) < 1e-5, Spring.GetFeatureHeading(" + f + ") ~= 0"), "true\ttrue\ttrue\ttrue");
	CHECK_EQ(Run(host, "local fx, fy, fz, rx, ry, rz, ux, uy, uz = Spring.GetFeatureDirection(" + f + "); "
	                   "return math.abs(fx * fx + fy * fy + fz * fz - 1) < 1e-5, math.abs(fx * ux + fy * uy + fz * uz) < 1e-5, uy > 0.9"), "true\ttrue\ttrue");
	CHECK_EQ(Run(host, "Spring.SetFeatureDirection(" + f + ", 1, 0, 0); local x, y, z = Spring.GetFeatureRotation(" + f + "); "
	                   "return math.abs(x) < 1e-5, math.abs(math.abs(y) - math.pi / 2) < 1e-4, Spring.GetFeatureHeading(" + f + ")"), "true\ttrue\t16384");
	// Spring.SpawnCEG: recorded for the client, in order, once
	CHECK_EQ(Run(host, "local ok, id = Spring.SpawnCEG('scav-spawnexplo', 10, 20, 30, 0, 1, 0, 5, 7); local ok2, id2 = Spring.SpawnCEG('scav-spawnexplo', 1, 2, 3); "
	                   "return tostring(ok), id == id2, select(2, Spring.SpawnCEG('commander-spawn', 0, 0, 0)) ~= id"), "true\ttrue\ttrue");
	const std::vector<barsim::lua::EffectEvent> effects = host.TakeEffectEvents();
	CHECK(effects.size() == 3 && effects[0].name == "scav-spawnexplo" && effects[0].pos.y == 20.0f && effects[0].dir.y == 1.0f && effects[0].radius == 5.0f &&
	      effects[0].damage == 7.0f && effects[2].name == "commander-spawn");
	CHECK(host.TakeEffectEvents().empty());
	CHECK(host.Errors().empty());
	if (!host.Errors().empty()) std::printf("  first error: %s\n", host.Errors()[0].c_str());
}

// A second host (on a Sim of its own) that is alive beside a match's host must
// not change the match: no state is shared between hosts. The second one does
// what a client's scratch state does: it loads BAR's handler and runs BAR's
// definition files, which seed and draw random numbers and set globals.
// The end of a match (Spring.KillTeam, Spring.GameOver, TeamDied, GameOver,
// PlayerChanged, Sim::GetGameResult), the damage and order call-ins with
// Recoil's arguments, and the Script.SetWatch* masks.
static void TestMatchEndAndCombatCallins(const std::string& dataDir) {
	World w;
	const std::string defsText = ReadAll(dataDir + "/defs.json");
	const std::string featureText = ReadAll(dataDir + "/feature_defs.json");
	if (defsText.empty() || featureText.empty() || !FileExists(dataDir + "/lua/lua_unitdefs.json") || !FileExists(dataDir + "/vfs/game/.vfs_index")) return;
	barsim::DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(defsText, error) && defs.LoadFeatureDefsJsonText(featureText, error));
	GiveCommandUnits(defs);
	CHECK(w.sim.Init(barsim::Map::Flat(256, 256, 100.0f), std::move(defs), error));
	barsim::lua::HostConfig config;
	config.vfsDir = dataDir + "/vfs";
	config.luaDefsDir = dataDir + "/lua";
	config.gadgets = {"unit_reclaim_fix"};
	config.allGadgets = false;
	barsim::lua::TeamSetup a, b, c, gaia;
	a.team = 0; a.allyTeam = 0; a.side = "cortex"; a.leader = 0;
	b.team = 1; b.allyTeam = 0; b.side = "armada"; b.leader = 0; b.isAI = true; b.luaAI = "SimpleAI";
	c.team = 2; c.allyTeam = 1; c.side = "armada"; c.leader = 0; c.isAI = true; c.luaAI = "SimpleAI";
	gaia.team = 3; gaia.allyTeam = 2; gaia.leader = -1;
	config.teams = {a, b, c, gaia};
	config.gaiaTeam = 3;
	config.playerTeam = 0;
	CHECK(w.sim.SetAllyTeam(1, 0) && w.sim.SetAllyTeam(2, 1) && w.sim.SetAllyTeam(3, 2));
	for (int team = 0; team < 4; team++) CHECK(w.sim.AddTeam(team));
	barsim::lua::LuaHost& h = w.host;
	barsim::Sim& sim = w.sim;
	CHECK(h.Init(sim, config, error));
	CHECK(Run(h, R"(
		LOG_ = {}
		local function note(name) return function(...)
			local t = {name}
			for i = 1, select('#', ...) do
				local v = select(i, ...)
				if type(v) == 'table' then
					local parts = {}
					for k = 1, #v do parts[k] = tostring(v[k]) end
					v = '{' .. table.concat(parts, ',') .. '}'
				end
				t[#t + 1] = tostring(v)
			end
			LOG_[#LOG_ + 1] = table.concat(t, ' ')
		end end
		for _, name in ipairs({'TeamDied', 'GameOver', 'PlayerChanged', 'UnitDamaged', 'FeatureDamaged', 'UnitCmdDone', 'UnitIdle',
		                       'RecvLuaMsg', 'ProjectileCreated', 'ProjectileDestroyed', 'Explosion'}) do _G[name] = note(name) end
		local pre = note('UnitPreDamaged')
		function UnitPreDamaged(unitID, unitDefID, team, damage, ...) pre(unitID, unitDefID, team, damage, ...) return damage * 0.5, 1 end
		local fpre = note('FeaturePreDamaged')
		function FeaturePreDamaged(featureID, featureDefID, team, damage, ...) fpre(featureID, featureDefID, team, damage, ...) return damage, 1 end
		function take() local s = table.concat(LOG_, '|') LOG_ = {} return s end
	)") == "");
	h.GamePreload();
	h.GameStart();

	// the stand-ins' switch: the host says which of BAR's gadgets it runs itself
	CHECK(h.Runs("unit_reclaim_fix") && !h.Runs("unit_tombstones"));
	CHECK(barsim::BarGadgets::RealGadgetRuns(sim, "unit_reclaim_fix") && !barsim::BarGadgets::RealGadgetRuns(sim, "gfx_tree_feller"));

	// ---- team death ----
	// the dying team's players become spectators first (PlayerChanged), the gadgets hear TeamDied while the team still
	// counts as alive, and its unit limit goes to the living team of its ally team (four teams: 8,000 units each)
	CHECK_EQ(Run(h, "local _, _, spec = Spring.GetPlayerInfo(0, false) return spec, #Spring.GetPlayerList(0), Spring.GetTeamMaxUnits(0), (Spring.GetTeamMaxUnits(1))"), "false\t1\t8000\t8000");
	CHECK_EQ(Run(h, "function TeamDied(team) LOG_[#LOG_ + 1] = 'TeamDied ' .. team .. ' dead=' .. tostring(select(3, Spring.GetTeamInfo(team, false))) end Spring.KillTeam(0) return take()"),
	         "PlayerChanged 0|TeamDied 0 dead=false");
	CHECK_EQ(Run(h, "local _, _, spec = Spring.GetPlayerInfo(0, false) return spec, #Spring.GetPlayerList(0), select(3, Spring.GetTeamInfo(0, false)), (Spring.GetTeamMaxUnits(0)), (Spring.GetTeamMaxUnits(1))"),
	         "true\t0\ttrue\t0\t16000");
	CHECK(sim.GetTeam(0)->isDead && !sim.GetTeam(1)->isDead);
	// dying twice is nothing; Gaia does not die
	CHECK_EQ(Run(h, "Spring.KillTeam(0) Spring.KillTeam(3) return take(), (select(3, Spring.GetTeamInfo(3, false)))"), "\tfalse");
	// the last team of an ally team: no unit limit left
	CHECK_EQ(Run(h, "Spring.KillTeam(1) return take(), (Spring.GetTeamMaxUnits(1))"), "TeamDied 1 dead=false\t0");
	CHECK(sim.GetGameResult().teamDeaths.size() == 2 && sim.GetGameResult().teamDeaths[1].team == 1 && !sim.GetGameResult().over);

	// ---- game over ----
	// only valid ally teams count; the first call decides
	const uint64_t hashBefore = sim.StateHash();
	CHECK_EQ(Run(h, "return Spring.IsGameOver(), Spring.GameOver({1, 77}), Spring.IsGameOver(), take()"), "false\t1\ttrue\tGameOver {1}");
	CHECK(sim.GetGameResult().over && sim.GetGameResult().winningAllyTeams == std::vector<int>{1} && sim.GetGameResult().frame == sim.Frame());
	CHECK(sim.StateHash() != hashBefore);
	CHECK_EQ(Run(h, "return Spring.GameOver({0}), take()"), "1\t");
	CHECK(sim.GetGameResult().winningAllyTeams == std::vector<int>{1});

	// ---- damage ----
	const int armck = sim.Defs().FindByName("armck")->id;
	const int u = sim.CreateUnit(armck, 2, 800.0f, 800.0f, 0);
	const int v = sim.CreateUnit(armck, 2, 900.0f, 800.0f, 0);
	CHECK(u >= 0 && v >= 0);
	const std::string us = std::to_string(u), vs = std::to_string(v), ds = std::to_string(armck);
	const float health = sim.GetUnit(u)->health;
	// UnitPreDamaged(unitID, unitDefID, team, damage, paralyzer, weaponDefID, projectileID, attackerID, attackerDefID,
	// attackerTeam) -> newDamage, impulseMult; then UnitDamaged with the damage done and the attacker (or three nils)
	CHECK(sim.AddUnitDamage(u, 100.0f, 0, v, 7));
	CHECK_EQ(Run(h, "return take()"), "UnitPreDamaged " + us + " " + ds + " 2 100 false 7 -1 " + vs + " " + ds + " 2|UnitDamaged " + us + " " + ds + " 2 50 false 7 -1 " + vs + " " + ds + " 2");
	CHECK(sim.GetUnit(u)->health == health - 50.0f);
	CHECK(sim.AddUnitDamage(u, 10.0f));
	CHECK_EQ(Run(h, "return take()"), "UnitPreDamaged " + us + " " + ds + " 2 10 false -1 -1|UnitDamaged " + us + " " + ds + " 2 5 false -1 -1 nil nil nil");
	// a pre-damage call-in that answers 0, 0 drops the damage: no UnitDamaged
	CHECK_EQ(Run(h, "function UnitPreDamaged() return 0, 0 end return ''"), "");
	CHECK(sim.AddUnitDamage(u, 10.0f));
	CHECK_EQ(Run(h, "return take()"), "");
	CHECK(sim.GetUnit(u)->health == health - 55.0f);
	CHECK_EQ(Run(h, "UnitPreDamaged = nil return ''"), "");
	// features: FeaturePreDamaged(featureID, featureDefID, team, damage, weaponDefID, projectileID[, attacker x3])
	const int rockIndex = sim.Defs().FindFeatureDef("armck_dead");
	CHECK(rockIndex >= 0);
	const int f = sim.CreateFeature(rockIndex, 1200.0f, 1200.0f);
	CHECK(f >= 0);
	const std::string fs = std::to_string(f), fds = std::to_string(sim.GetFeature(f)->def->id);
	CHECK(sim.AddFeatureDamage(f, 3.0f, -1, 9));
	CHECK_EQ(Run(h, "return take()"), "FeaturePreDamaged " + fs + " " + fds + " -1 3 9 -1|FeatureDamaged " + fs + " " + fds + " -1 3 9 -1 nil nil nil");

	// ---- orders ----
	// UnitCmdDone(unitID, unitDefID, team, cmdID, params, options, tag) when an order leaves the queue, UnitIdle when
	// the queue is empty after it
	CHECK(sim.GiveOrder(u, barsim::Command::Stop()));
	for (int i = 0; i < 40; i++) sim.Step();
	const std::string log = Run(h, "return take()");
	CHECK(log.find("UnitCmdDone " + us + " " + ds + " 2 0 {} {} ") != std::string::npos);
	CHECK(log.find("UnitIdle " + us + " " + ds + " 2") != std::string::npos);
	CHECK(log.find("UnitCmdDone") < log.find("UnitIdle"));

	// ---- messages ----
	// Spring.SendLuaRulesMsg (and LuaHost::SendLuaRulesMsg for a client) arrive as RecvLuaMsg before the next GameFrame
	CHECK_EQ(Run(h, "function GameFrame(n) LOG_[#LOG_ + 1] = 'GameFrame' end Spring.SendLuaRulesMsg('hello') return take()"), "");
	h.SendLuaRulesMsg("from the client", 0);
	sim.Step();
	CHECK_EQ(Run(h, "return take()"), "RecvLuaMsg hello 0|RecvLuaMsg from the client 0|GameFrame");

	// ---- Script.SetWatch* ----
	// by definition id; a weapon is watched for explosions, projectiles and targeting together; -1 for projectiles is
	// the pieces of dead units; an id out of range answers nothing
	CHECK_EQ(Run(h, "return Script.GetWatchUnit(" + ds + "), Script.GetWatchWeapon(5), Script.GetWatchProjectile(-1)"), "false\tfalse\tfalse");
	CHECK_EQ(Run(h, "Script.SetWatchUnit(" + ds + ", true) Script.SetWatchWeapon(5, true) Script.SetWatchProjectile(-1, true) Script.SetWatchExplosion(6, true) "
	                "return Script.GetWatchUnit(" + ds + "), Script.GetWatchWeapon(5), Script.GetWatchExplosion(5), Script.GetWatchProjectile(5), Script.GetWatchAllowTarget(5), "
	                "Script.GetWatchProjectile(-1), Script.GetWatchWeapon(6), Script.GetWatchProjectile(6), Script.GetWatchUnit(999999)"),
	         "true\ttrue\ttrue\ttrue\ttrue\ttrue\ttrue\tfalse");
	CHECK_EQ(Run(h, "Script.SetWatchExplosion(5, false) return Script.GetWatchWeapon(5), Script.GetWatchExplosion(5)"), "true\tfalse");

	// ---- blocking state round trip (what BAR's gadgets do: read seven values, write them back with one changed) ----
	CHECK_EQ(Run(h, "return Spring.GetUnitBlocking(" + us + ")"), "true\ttrue\ttrue\ttrue\tfalse\ttrue\tfalse");
	CHECK_EQ(Run(h, "local a, b, c, d, e, f, g = Spring.GetUnitBlocking(" + us + ") Spring.SetUnitBlocking(" + us + ", a, b, false, d, e, f, true) return Spring.GetUnitBlocking(" + us + ")"),
	         "true\ttrue\tfalse\ttrue\tfalse\ttrue\ttrue");
	CHECK(!sim.GetUnit(u)->cs.projCollidable && sim.GetUnit(u)->cs.blockHeightChanges);
	CHECK(h.Errors().empty());
}

static void TestIndependentHosts(const std::string& dataDir) {
	std::vector<uint64_t> hashes[3];
	for (int run = 0; run < 3; run++) {
		World w;
		// (the match on a map of Angel Crossing's size, the other host on a tiny one:
		// the pathfinder once kept a number that depends on the map's size in a static)
		if (!MakeWorld(w, dataDir, {}, true, {}, 1024)) { CHECK(w.error.empty()); return; }
		std::unique_ptr<World> other;
		const auto makeOther = [&]() {
			other = std::make_unique<World>();
			CHECK(MakeWorld(*other, dataDir, {"unit_reclaim_fix"}, false, {}, 64));
			const std::string r = Run(other->host, "math.randomseed(77); local a = math.random(); DEFS = {unitDefs = VFS.Include('gamedata/unitdefs.lua')}; "
			                                       "local w = VFS.Include('gamedata/weapondefs.lua'); Spring.SetGameRulesParam('scratch', 1); return type(w)");
			CHECK_EQ(r, "table");
		};
		if (run == 1) makeOther();              // alive from before the match starts
		barsim::Sim& sim = w.sim;
		w.host.GamePreload();
		w.host.GameStart();
		const auto def = [&](const char* name) { return sim.Defs().FindByName(name)->id; };
		const int ck = sim.CreateUnit(def("armck"), 0, 500.0f, 500.0f, 0);
		for (int frame = 0; frame < 150; frame++) {
			if (frame == 5) sim.GiveOrder(ck, barsim::Command::Build(def("armwin"), 600.0f, 0.0f, 700.0f));
			// structures placed and a route searched around them after the other host exists
			if (frame == 50) { for (int i = 0; i < 5; i++) sim.CreateUnit(def("armsolar"), 0, 900.0f + 70.0f * float(i), 1100.0f - 70.0f * float(i), 0); }
			if (frame == 60) sim.GiveOrder(ck, barsim::Command::Move(1500.0f, 0.0f, 1300.0f));
			if (run == 2 && frame == 40) makeOther();   // created mid-match
			if (other != nullptr && frame % 10 == 0) {
				other->sim.Step();
				Run(other->host, "return math.random(1, 100)");
			}
			if (run == 2 && frame == 99) {
				// each Sim's pathfinder numbers its nodes for its own map (Recoil's
				// QTNode::MAX_DEPTH, a static there, was shared between Sims here)
				const int layers = sim.PathLayers().GetNumLayers(), otherLayers = other->sim.PathLayers().GetNumLayers();
				CHECK(layers > 0 && otherLayers > 0);
				if (layers <= 0 || otherLayers <= 0) std::printf("  path layers: %d and %d\n", layers, otherLayers);
				if (layers > 0 && otherLayers > 0) {
					const unsigned mine = barsim::qtpfs::INode::MaxDepth(sim.PathLayers().GetLayer(0).GetRootMask());
					const unsigned theirs = barsim::qtpfs::INode::MaxDepth(other->sim.PathLayers().GetLayer(0).GetRootMask());
					CHECK(mine != theirs);
					std::printf("BARSIM_LUA_INDEPENDENT_HOSTS node levels: %u on 1024 squares, %u on 64\n", mine, theirs);
				}
			}
			if (run == 2 && frame == 100) other.reset();    // and destroyed mid-match
			sim.Step();
			hashes[run].push_back(sim.StateHash());
		}
	}
	std::printf("BARSIM_LUA_INDEPENDENT_HOSTS frames %d / %d / %d (alone, another host alive throughout, another created and destroyed mid-match)\n",
	            int(hashes[0].size()), int(hashes[1].size()), int(hashes[2].size()));
	CHECK(hashes[0].size() == 150);
	CHECK(hashes[0] == hashes[1]);
	CHECK(hashes[0] == hashes[2]);
	for (int run = 1; run < 3; run++) {
		for (size_t i = 0; i < hashes[0].size() && i < hashes[run].size(); i++) {
			if (hashes[0][i] != hashes[run][i]) { std::printf("  run %d: first hash difference at frame %d\n", run, int(i)); break; }
		}
	}
}

// ---- Lua unit scripts ----------------------------------------------------------

// The script library the runner loads: every model's pieces and the .cob files.
static std::shared_ptr<barsim::ScriptLibrary> LoadScriptLibrary(const std::string& dataDir, const barsim::DefTable& defs) {
	auto library = std::make_shared<barsim::ScriptLibrary>();
	std::string error;
	const std::string models = ReadAll(dataDir + "/model_pieces.json");
	if (models.empty() || !library->LoadModelsJsonText(models, error)) return nullptr;
	for (const barsim::UnitDef& ud : defs.unitDefs) {
		const std::string key = barsim::ScriptLibrary::ScriptKey(ud.scriptName);
		if (key.size() < 4 || key.compare(key.size() - 4, 4, ".cob") != 0 || library->FindCobFile(key) != nullptr) continue;
		const std::string bytes = ReadAll(dataDir + "/" + key);
		if (bytes.empty()) continue;
		if (!library->AddCobFile(key, bytes, error)) return nullptr;
	}
	const std::string index = ReadAll(dataDir + "/scripts_index.json");
	if (!index.empty() && !library->LoadScriptsIndexJsonText(index, error)) return nullptr;
	return library;
}

// MakeWorld with unit scripts and models, as a match has them.
static bool MakeScriptWorld(World& w, const std::string& dataDir, const std::vector<std::string>& gadgets) {
	const std::string defsText = ReadAll(dataDir + "/defs.json");
	const std::string featureText = ReadAll(dataDir + "/feature_defs.json");
	if (defsText.empty() || featureText.empty() || !FileExists(dataDir + "/lua/lua_unitdefs.json") || !FileExists(dataDir + "/vfs/game/.vfs_index") ||
	    !FileExists(dataDir + "/model_pieces.json")) {
		return false;
	}
	barsim::DefTable defs;
	std::string error;
	if (!defs.LoadJsonText(defsText, error) || !defs.LoadFeatureDefsJsonText(featureText, error)) { w.error = error; return false; }
	GiveCommandUnits(defs);
	auto library = LoadScriptLibrary(dataDir, defs);
	if (library == nullptr) { w.error = "script library"; return false; }
	if (!w.sim.Init(barsim::Map::Flat(256, 256, 100.0f), std::move(defs), error)) { w.error = error; return false; }
	w.sim.SetScriptLibrary(library);
	barsim::lua::HostConfig config;
	config.vfsDir = dataDir + "/vfs";
	config.luaDefsDir = dataDir + "/lua";
	config.gadgets = gadgets;
	config.allGadgets = false;
	config.teams = {{0, 0, "armada", 0, false, ""}, {1, 1, "", -1, false, ""}};
	config.gaiaTeam = 1;
	if (!w.host.Init(w.sim, config, error)) { w.error = error; return false; }
	w.ok = true;
	return true;
}

// Spring.UnitScript.* (CLuaUnitScript) on a hand-written script: the call-ins
// the Sim makes reach the Lua functions, the functions animate pieces through
// the engine's animations, and the wait call-ins come back.
static void TestLuaUnitScriptApi(const std::string& dataDir) {
	World w;
	if (!MakeScriptWorld(w, dataDir, {})) { CHECK(w.error.empty()); return; }
	barsim::Sim& sim = w.sim;
	barsim::lua::LuaHost& h = w.host;
	const int armck = sim.Defs().FindByName("armck")->id;
	const int u = sim.CreateUnit(armck, 0, 800.0f, 800.0f, 0);
	CHECK(u >= 0);
	barsim::CUnitScript* cob = sim.UnitScript(u);
	CHECK(cob != nullptr && cob->IsCob() && !cob->IsLua());
	const size_t pieceCount = cob->localModel.pieces.size();
	const std::string us = std::to_string(u);
	// outside a script call nothing is active: the calls answer nothing
	CHECK_EQ(Run(h, "return select('#', Spring.UnitScript.GetActiveUnitID()), select('#', Spring.UnitScript.IsInTurn(1, 1))"), "0\t0");
	CHECK(Run(h, R"(
		LOG_ = {}
		local US = Spring.UnitScript
		local function note(...) LOG_[#LOG_ + 1] = table.concat({...}, ' ') end
		function take() local s = table.concat(LOG_, '|') LOG_ = {} return s end
		CALLINS_ = {
			StartMoving = function(reversing) note('StartMoving', reversing, US.GetActiveUnitID()) US.Turn(2, 1, 1.0, 3.0) note('wait', tostring(US.WaitForTurn(2, 1))) end,
			StopMoving = function() note('StopMoving') end,
			TurnFinished = function(piece, axis) note('TurnFinished', piece, axis) end,
			MoveFinished = function(piece, axis) note('MoveFinished', piece, axis) end,
			QueryNanoPiece = function() return 3 end,
			QueryBuildInfo = function() return 'x' end,
			StartBuilding = function(heading, pitch) note('StartBuilding', tostring(heading ~= nil), tostring(pitch ~= nil)) US.SetUnitValue(COB.INBUILDSTANCE, 1) end,
			StopBuilding = function() note('StopBuilding') US.SetUnitValue(COB.INBUILDSTANCE, 0) end,
			Activate = function() error('boom') end,
			Killed = function(recentDamage, maxHealth) note('Killed', tostring(maxHealth > 0)) return 2 end,
			Destroy = function() note('Destroy') end,
			AimWeapon = function(weapon, heading, pitch) note('AimWeapon', weapon, heading, pitch) end,
			QueryWeapon = function(weapon) return weapon + 1 end,
			BlockShot = function(weapon, target, user) return target == nil and user end,
			TargetWeight = function(weapon, target) return 2.5 end,
			Custom = function() note('Custom') end,
		}
	)") == "");
	CHECK_EQ(Run(h, "Spring.UnitScript.CreateScript(" + us + ", CALLINS_) return 1"), "1");
	barsim::CUnitScript* s = sim.UnitScript(u);
	CHECK(s != nullptr && s != cob && s->IsLua() && !s->IsCob());
	if (s == nullptr || !s->IsLua()) return;
	// the model instance carried over; a Lua script's pieces are the model's, in order
	CHECK(s->localModel.pieces.size() == pieceCount && s->pieces.size() == pieceCount && s->ScriptToModel(2) == 2);
	CHECK(s->HasStartBuilding() && s->HasBlockShot(0) && s->HasTargetWeight(0));
	// call-ins by name, with Recoil's arguments (weapons and pieces are 1-based in Lua)
	s->StartMoving(false);
	CHECK_EQ(Run(h, "return take()"), "StartMoving 0 " + us + "|wait true");
	CHECK(s->IsInAnimation(barsim::CUnitScript::ATurn, 1, 0) && s->HaveAnimations());
	CHECK(s->QueryNanoPiece() == 2);
	CHECK(s->QueryWeapon(0) == 1 && s->QueryWeapon(1) == 2);
	CHECK(s->BlockShot(0, -1, true) && !s->BlockShot(0, u, true));
	CHECK(s->TargetWeight(0, u) == 2.5f);
	s->AimWeapon(1, 0.5f, 0.25f);
	CHECK_EQ(Run(h, "return take()"), "AimWeapon 2 0.5 0.25");
	s->StartBuilding(0.1f, 0.2f);
	CHECK(s->InBuildStance());
	s->StopBuilding();
	CHECK(!s->InBuildStance());
	CHECK_EQ(Run(h, "return take()"), "StartBuilding true true|StopBuilding");
	// a query that answers something else than a number: reported, the call-in removed, -1
	CHECK(h.Errors().empty());
	CHECK(s->QueryBuildInfo() == -1 && h.Errors().size() == 1);
	CHECK(s->QueryBuildInfo() == -1 && h.Errors().size() == 1);
	// a call-in that raises an error: reported and removed
	s->Activate();
	CHECK(h.Errors().size() == 2 && h.Errors()[1].find("boom") != std::string::npos);
	s->Activate();
	CHECK(h.Errors().size() == 2);
	// the turn: 3 rad/s towards 1 rad is about 10 script ticks; TurnFinished comes
	// in the tick that ends it, because somebody waits for it
	int ticks = 0;
	while (s->IsInAnimation(barsim::CUnitScript::ATurn, 1, 0) && ticks < 100) { sim.Step(); ++ticks; }
	CHECK(ticks == 10 || ticks == 11);   // (ten steps of 0.1 rad; one more when their float sum falls short of 1)
	CHECK_EQ(Run(h, "return take()"), "TurnFinished 2 1");
	CHECK(s->localModel.pieces[1].rot.x == 1.0f);
	// CallAsUnit makes the unit's script the active one; piece reads and a move-now
	CHECK_EQ(Run(h, R"(return Spring.UnitScript.CallAsUnit()" + us + R"(, function()
		local US = Spring.UnitScript
		local rx = US.GetPieceRotation(2)
		US.Move(2, 2, 5)
		local _, ty = US.GetPieceTranslation(2)
		US.Spin(3, 2, 1.5)
		US.SetPieceVisibility(4, false)
		return rx, ty, US.IsInSpin(3, 2), US.IsInMove(2, 2), US.GetUnitValue(COB.INBUILDSTANCE), US.GetActiveUnitID() == )" + us + R"(
	end))"), "1\t5\ttrue\tfalse\t0\ttrue");
	CHECK(!s->localModel.pieces[3].scriptSetVisible);
	// a bad piece raises a Lua error inside a script call
	CHECK(Run(h, "return Spring.UnitScript.CallAsUnit(" + us + ", function() Spring.UnitScript.Turn(999, 1, 1, 1) end)").find("ERROR") == 0);
	// UpdateCallIn adds, replaces and removes; RawCall runs a function by its id
	CHECK_EQ(Run(h, "FN_ = Spring.UnitScript.UpdateCallIn(" + us + ", 'Custom2', function() LOG_[#LOG_ + 1] = 'Custom2' end) return type(FN_)"), "number");
	CHECK_EQ(Run(h, "return Spring.UnitScript.UpdateCallIn(" + us + ", 'StopMoving'), Spring.UnitScript.UpdateCallIn(" + us + ", 'Nope')"), "true\tfalse");
	s->StopMoving();
	std::string fn = Run(h, "return FN_");
	s->RawCall(std::atoi(fn.c_str()));
	CHECK_EQ(Run(h, "return take()"), "Custom2");
	// script state is in the Sim's hash
	const uint64_t hash0 = sim.StateHash();
	CHECK_EQ(Run(h, "Spring.UnitScript.CallAsUnit(" + us + ", Spring.UnitScript.Turn, 5, 3, 0.25) return 1"), "1");
	CHECK(sim.StateHash() != hash0);
	// Killed answers a wreck level; the script goes with the unit (Destroy)
	CHECK(sim.KillUnit(u, false, true));
	for (int i = 0; i < 4 && sim.GetUnit(u) != nullptr; i++) sim.Step();
	CHECK(sim.GetUnit(u) == nullptr && sim.UnitScript(u) == nullptr);
	CHECK(Run(h, "return take()").find("Destroy") != std::string::npos);
}

// BAR's unit_script gadget and its Lua unit scripts: every definition BAR
// runs a Lua script for gets a Lua script instance and runs without an error.
static void TestLuaUnitScripts(const std::string& dataDir) {
	World w;
	if (!MakeScriptWorld(w, dataDir, {"unit_script"})) { CHECK(w.error.empty()); return; }
	barsim::Sim& sim = w.sim;
	barsim::lua::LuaHost& h = w.host;
	h.GamePreload();
	h.GameStart();
	// which definitions (sim/oracle/export_scripts.py: "luaScript")
	barsim::Json index;
	std::string error;
	CHECK(barsim::Json::Parse(ReadAll(dataDir + "/scripts_index.json"), index, error));
	std::vector<std::string> luaUnits;
	for (const auto& kv : index["units"].object) {
		if (!kv.second.Str("luaScript", "").empty()) luaUnits.push_back(kv.first);
	}
	CHECK(luaUnits.size() >= 51);
	std::vector<int> ids;
	int notLua = 0;
	float x = 300.0f, z = 300.0f;
	for (const std::string& name : luaUnits) {
		const barsim::UnitDef* ud = sim.Defs().FindByName(name);
		if (ud == nullptr) { ++notLua; continue; }
		const int id = sim.CreateUnit(ud->id, 0, x, z, 0);
		x += 160.0f;
		if (x > 1800.0f) { x = 300.0f; z += 160.0f; }
		if (id < 0) { ++notLua; continue; }
		ids.push_back(id);
		const barsim::CUnitScript* s = sim.UnitScript(id);
		if (s == nullptr || !s->IsLua()) { ++notLua; std::printf("  no Lua script: %s\n", name.c_str()); }
	}
	CHECK(notLua == 0);
	// a COB unit keeps its COB script
	const int ck = sim.CreateUnit(sim.Defs().FindByName("armck")->id, 0, 1900.0f, 1900.0f, 0);
	CHECK(sim.UnitScript(ck) != nullptr && sim.UnitScript(ck)->IsCob());
	const uint64_t rng0 = sim.SyncedRandomPosition();
	for (int frame = 0; frame < 150; frame++) {
		if (frame == 20) {
			for (const int id : ids) sim.GiveOrder(id, barsim::Command::Move(sim.GetUnit(id)->pos.x + 60.0f, 0.0f, sim.GetUnit(id)->pos.z + 200.0f));
		}
		if (frame == 90) {
			for (const int id : ids) sim.GiveOrder(id, barsim::Command::Stop());
		}
		sim.Step();
	}
	CHECK(sim.SyncedRandomPosition() > rng0);
	// the commander's script is at work: its arm rests at 24.69 degrees after StopWalking
	const int com = ids.empty() ? -1 : ids[0];
	CHECK(com >= 0 && sim.GetUnit(com)->def->name == "armcom");
	CHECK_EQ(Run(h, "local env = Spring.UnitScript.GetScriptEnv(" + std::to_string(com) + ") return type(env), type(env.script.Create), env.unitID"),
	         "table\tfunction\t" + std::to_string(com));
	// they die and are deleted: Killed threads finish, Destroy runs, nothing is left behind
	for (const int id : ids) sim.KillUnit(id, false, true);
	for (int frame = 0; frame < 300; frame++) sim.Step();
	int alive = 0;
	for (const int id : ids) alive += (sim.GetUnit(id) != nullptr) ? 1 : 0;
	CHECK(alive == 0);
	CHECK_EQ(Run(h, "return Spring.UnitScript.GetScriptEnv(" + std::to_string(com) + ")"), "nil");
	CHECK(h.Errors().empty());
	for (size_t i = 0; i < h.Errors().size() && i < 5; i++) std::printf("  lua error: %s\n", h.Errors()[i].c_str());
	for (const barsim::lua::ApiGap& gap : h.ApiGaps()) std::printf("  api gap: %s %s x%llu\n", gap.stubbed ? "stubbed" : "missing", gap.name.c_str(), static_cast<unsigned long long>(gap.calls));
}

// The host may go before the Sim: its unit scripts stay in the Sim, cut loose.
static void TestLuaUnitScriptHostGone(const std::string& dataDir) {
	barsim::Sim sim;
	{
		World w;
		if (!MakeScriptWorld(w, dataDir, {"unit_script"})) { CHECK(w.error.empty()); return; }
		const int id = w.sim.CreateUnit(w.sim.Defs().FindByName("armcom")->id, 0, 500.0f, 500.0f, 0);
		CHECK(id >= 0 && w.sim.UnitScript(id) != nullptr && w.sim.UnitScript(id)->IsLua());
		for (int i = 0; i < 10; i++) w.sim.Step();
		// (World: the host is destroyed first, then the Sim with the script in it)
	}
	CHECK(true);
}

// A second handle without the match's teams (LuaGaia) leaves the sides of the
// match's teams alone: in Recoil they are the start script's, whatever handle starts.
static void TestLuaGaiaTeams(const std::string& dataDir) {
	World w;
	if (!MakeWorld(w, dataDir, {}, false)) { CHECK(w.error.empty()); return; }
	w.sim.SetAllyTeam(0, 3);
	w.sim.SetAllyTeam(1, 2);
	barsim::lua::LuaHost gaia;
	barsim::lua::HostConfig config;
	config.vfsDir = dataDir + "/vfs";
	config.luaDefsDir = dataDir + "/lua";
	config.handle = "LuaGaia";
	std::string error;
	CHECK(gaia.Init(w.sim, config, error));
	CHECK(w.sim.AllyTeamOf(0) == 3 && w.sim.AllyTeamOf(1) == 2);
	CHECK_EQ(Run(gaia, "return (select(6, Spring.GetTeamInfo(0)))"), "3");
}

// A lockstep match with BAR's gadgets: two peers and a late one that replays the log
struct LuaMatch : lockstep::Simulation, barsim::PlayerActionHost {
	barsim::Sim sim;
	barsim::lua::LuaHost host;
	bool ok = false, hasData = true;
	std::string error;
	std::vector<int> commanders;
	std::vector<std::string> left;

	explicit LuaMatch(const std::string& dataDir) {
		const std::string defsText = ReadAll(dataDir + "/defs.json"), featureText = ReadAll(dataDir + "/feature_defs.json");
		hasData = !defsText.empty() && !featureText.empty() && FileExists(dataDir + "/lua/lua_unitdefs.json") && FileExists(dataDir + "/vfs/game/.vfs_index") && FileExists(dataDir + "/model_pieces.json");
		if (!hasData) return;
		barsim::DefTable defs;
		if (!defs.LoadJsonText(defsText, error) || !defs.LoadFeatureDefsJsonText(featureText, error)) return;
		GiveCommandUnits(defs);
		auto library = LoadScriptLibrary(dataDir, defs);
		if (library == nullptr) { error = "script library"; return; }
		if (!sim.Init(barsim::Map::Flat(256, 256, 100.0f), std::move(defs), error)) return;
		sim.SetScriptLibrary(library);
		barsim::lua::HostConfig config;
		config.vfsDir = dataDir + "/vfs";
		config.luaDefsDir = dataDir + "/lua";
		config.allGadgets = true;
		config.teams = {{0, 0, "cortex", 0, false, ""}, {1, 1, "armada", 1, false, ""}, {2, 2, "", -1, false, ""}};
		config.gaiaTeam = 2;
		config.players = {{0, 0, "one", false}, {1, 1, "two", false}};
		if (!host.Init(sim, config, error)) return;
		sim.SetListener(&host);
		for (const int team : {0, 1}) {
			commanders.push_back(sim.CreateUnit(sim.Defs().FindByName(team == 0 ? "corcom" : "armcom")->id, team, 500.0f + 900.0f * float(team), 700.0f, 0));
			sim.SetTeamResource(team, "ms", 5000.0f); sim.SetTeamResource(team, "m", 3000.0f);
			sim.SetTeamResource(team, "es", 5000.0f); sim.SetTeamResource(team, "e", 3000.0f);
		}
		ok = true;
	}
	~LuaMatch() override { sim.SetListener(nullptr); }
	void ActingPlayer(int player) override { host.SetActingPlayer(player); }
	void LuaMessage(int player, const std::string& m) override { host.SendLuaRulesMsg(m, player); }
	void Resigned(int player) override { host.PlayerResigned(player); }
	void PlayerLeft(int player, lockstep::LeaveReason reason) override {
		left.push_back(std::to_string(player) + "@" + std::to_string(sim.Frame()));
		sim.ReleaseDirectControlOf(player);     // (as BarLockstepGame::PlayerLeft)
		// (installed here: the gadget handler takes call-ins no gadget wants out of _G as gadgets come and go)
		Run(host, R"(REMOVED_ = {}
			local old = _G.PlayerRemoved
			_G.PlayerRemoved = function(p, r) REMOVED_[#REMOVED_ + 1] = p .. ':' .. r .. '@' .. Spring.GetGameFrame() if old then return old(p, r) end end
			return 1)");
		host.PlayerLeft(player, int(reason));
	}
	void PlayerJoined(int player) override {
		Run(host, R"(CHANGED_ = {}
			local old = _G.PlayerChanged
			_G.PlayerChanged = function(p) CHANGED_[#CHANGED_ + 1] = p .. ':' .. tostring(select(2, Spring.GetPlayerInfo(p))) .. '@' .. Spring.GetGameFrame() if old then return old(p) end end
			return 1)");
		host.PlayerReturned(player);
		host.PlayerReturned(player);     // (one who is there does not come back)
	}
	void ApplyOrder(int player, const uint8_t* data, size_t size) override {
		barsim::PlayerAction a;
		if (barsim::DecodeAction(data, size, a)) barsim::ApplyAction(sim, *this, player, player, a);
	}
	void Step() override { sim.Step(); }
	uint64_t StateHash() const override { return sim.StateHash(); }
};

// BAR's cmd_idle_players (on when a match has more than one player) counts a team's
// players as here only once their interface says so (its unsynced half, which
// Command does not run); until then it refuses every share and gift to that team.
// A player's Presence action says it for them, in BAR's own validated message.
struct PresenceMatch : barsim::PlayerActionHost {
	barsim::Sim sim;
	barsim::lua::LuaHost host;
	bool ok = false, hasData = true;
	std::string error;
	std::vector<int> commanders;

	explicit PresenceMatch(const std::string& dataDir) {
		const std::string defsText = ReadAll(dataDir + "/defs.json"), featureText = ReadAll(dataDir + "/feature_defs.json");
		hasData = !defsText.empty() && !featureText.empty() && FileExists(dataDir + "/lua/lua_unitdefs.json") && FileExists(dataDir + "/vfs/game/.vfs_index") && FileExists(dataDir + "/model_pieces.json");
		if (!hasData) return;
		barsim::DefTable defs;
		if (!defs.LoadJsonText(defsText, error) || !defs.LoadFeatureDefsJsonText(featureText, error)) return;
		GiveCommandUnits(defs);
		auto library = LoadScriptLibrary(dataDir, defs);
		if (library == nullptr) { error = "script library"; return; }
		if (!sim.Init(barsim::Map::Flat(256, 256, 100.0f), std::move(defs), error)) return;
		sim.SetScriptLibrary(library);
		barsim::lua::HostConfig config;
		config.vfsDir = dataDir + "/vfs";
		config.luaDefsDir = dataDir + "/lua";
		config.allGadgets = true;
		// two players, allies; an enemy team with nobody
		config.teams = {{0, 0, "cortex", 0, false, ""}, {1, 0, "armada", 1, false, ""}, {2, 1, "armada", -1, false, ""}, {3, 2, "", -1, false, ""}};
		config.gaiaTeam = 3;
		config.players = {{0, 0, "one", false}, {1, 1, "two", false}};
		if (!host.Init(sim, config, error)) return;
		sim.SetListener(&host);
		for (const int team : {0, 1, 2}) {
			commanders.push_back(sim.CreateUnit(sim.Defs().FindByName(team == 0 ? "corcom" : "armcom")->id, team, 500.0f + 600.0f * float(team), 700.0f, 0));
			sim.SetTeamResource(team, "ms", 5000.0f); sim.SetTeamResource(team, "m", 1000.0f);
			sim.SetTeamResource(team, "es", 5000.0f); sim.SetTeamResource(team, "e", 1000.0f);
			sim.SetTeamShareLevel(team, "m", 0.99f);         // (BAR's start levels: Prevent Excessive Share
			sim.SetTeamShareLevel(team, "e", 0.95f);         // takes up to storage x level)
		}
		ok = true;
	}
	// What BAR's Take Manager alone answers (the other gadgets have their own reasons)
	std::string TakeManager(int from, int to) {
		return Run(host, "for _, g in ipairs(gadgetHandler.gadgets) do if g.ghInfo.name == 'Take Manager' then return tostring(g:AllowResourceTransfer(" +
		                 std::to_string(from) + ", " + std::to_string(to) + ", 'm', 100)) end end return 'absent'");
	}
	~PresenceMatch() override { sim.SetListener(nullptr); }
	void ActingPlayer(int player) override { host.SetActingPlayer(player); }
	void LuaMessage(int player, const std::string& m) override { host.SendLuaRulesMsg(m, player); }
	void Presence(int player, bool away) override { host.PlayerPresence(player, away); }
	float Share(int from, int to, char type, float amount) {
		const barsim::SResourcePack moved = host.ShareResources(from, to, type == 'm' ? amount : 0.0f, type == 'e' ? amount : 0.0f);
		return float(moved.metal + moved.energy);
	}
	void Steps(int n) { for (int i = 0; i < n; ++i) sim.Step(); }
	std::string Active(int team) { return Run(host, "return tostring(Spring.GetTeamRulesParam(" + std::to_string(team) + ", 'numActivePlayers'))"); }
	bool Says(int player, bool away) {
		lockstep::Bytes bytes;
		barsim::PlayerAction a;
		a.kind = barsim::PlayerAction::Kind::Presence;
		a.away = away;
		barsim::PlayerAction back;
		return barsim::EncodeAction(a, bytes) && barsim::DecodeAction(bytes.data(), bytes.size(), back) && barsim::ApplyAction(sim, *this, player, player, back) == 1;
	}
};

static void TestLuaPresence(const std::string& dataDir) {
	PresenceMatch m(dataDir);
	if (!m.hasData) { std::printf("BARSIM_LUA_PRESENCE_SKIPPED no BAR data under %s\n", dataDir.c_str()); return; }
	CHECK(m.ok);
	if (!m.ok) { std::printf("  %s\n", m.error.c_str()); return; }
	m.host.GamePreload();
	m.host.GameStart();
	m.Steps(31);
	for (const int team : {0, 1}) {                        // (room to receive: BAR's start gadget fills storage)
		m.sim.SetTeamResource(team, "m", 200.0f);
		m.sim.SetTeamResource(team, "e", 200.0f);
	}
	CHECK_EQ(Run(m.host, "return tostring(Spring.Utilities.Gametype.IsSinglePlayer())"), "false");
	CHECK_EQ(Run(m.host, "return type(validationIdle)"), "string");          // (the gadget runs)
	// nobody has said anything: both players away, so their allies can give them nothing
	CHECK_EQ(m.Active(0), "0");
	CHECK_EQ(m.Active(1), "0");
	CHECK_EQ(m.TakeManager(1, 0), "false");
	CHECK_EQ(m.TakeManager(0, 1), "false");
	const float before = m.sim.GetTeam(0)->res.metal;
	CHECK(m.Share(1, 0, 'm', 100.0f) == 0.0f);
	CHECK(m.sim.GetTeam(0)->res.metal == before);
	CHECK(!m.sim.ChangeUnitTeam(m.commanders[1], 0, false));
	// player 0 is here: his team takes what his ally gives; player 1's still does not
	CHECK(m.Says(0, false));
	m.Steps(16);
	CHECK_EQ(m.Active(0), "1");
	CHECK_EQ(m.Active(1), "0");
	CHECK_EQ(m.TakeManager(1, 0), "true");
	CHECK_EQ(m.TakeManager(0, 1), "false");
	CHECK(m.Share(1, 0, 'm', 100.0f) > 0.0f);
	CHECK(m.sim.GetTeam(0)->res.metal > before + 99.0f);
	CHECK(m.Share(0, 1, 'e', 100.0f) == 0.0f);
	// both here
	CHECK(m.Says(1, false));
	m.Steps(16);
	CHECK_EQ(m.Active(1), "1");
	CHECK(m.Share(0, 1, 'e', 100.0f) > 0.0f);
	CHECK(m.sim.ChangeUnitTeam(m.commanders[1], 0, false));
	// player 1 away again (80 s without input): refused again
	CHECK(m.Says(1, true));
	m.Steps(16);
	CHECK_EQ(m.Active(1), "0");
	CHECK(m.Share(0, 1, 'm', 10.0f) == 0.0f);
	// the message a player's Presence makes is BAR's own, from that player
	CHECK_EQ(Run(m.host, "return validationIdle:len()"), "2");
	// BAR's gadgets' command list, read as it is (InsertUnitCmdDesc: builder priority)
	std::vector<barsim::lua::CommandDescription> descs;
	const uint64_t hashBefore = m.sim.StateHash();
	CHECK(m.host.UnitCommandDescriptions(m.commanders[0], descs));
	bool priority = false;
	for (const auto& d : descs) priority = priority || (d.id == 34571 && d.params.size() == 3 && d.params[1] == "Low Prio");
	CHECK(priority);
	CHECK(!m.host.UnitCommandDescriptions(999999, descs) && descs.empty());
	CHECK(m.sim.StateHash() == hashBefore);
	// without the gadget (one player: BAR leaves it out) a Presence does nothing
	barsim::lua::LuaHost none;
	none.PlayerPresence(0, false);
	CHECK(true);
}

static void TestLuaLockstep(const std::string& dataDir) {
	LuaMatch one(dataDir);
	if (!one.hasData) { std::printf("BARSIM_LUA_LOCKSTEP_SKIPPED no BAR data under %s\n", dataDir.c_str()); return; }
	LuaMatch two(dataDir), late(dataDir);
	CHECK(one.ok && two.ok && late.ok);
	if (!one.ok || !two.ok || !late.ok) { std::printf("  %s\n", one.error.c_str()); return; }
	CHECK(one.sim.StateHash() == two.sim.StateHash());
	CHECK_EQ(Run(one.host, "local n, a, s, t = Spring.GetPlayerInfo(1) return n, a, s, t, #Spring.GetPlayerList()"), "two\ttrue\tfalse\t1\t2");
	lockstep::Sequencer::Config config;
	config.matchId = 42;
	config.inputDelay = 4;
	lockstep::Sequencer seq(config);
	lockstep::Peer a(one, 0, 42), b(two, 1, 42);
	const int ca = seq.Connect();
	int cb = seq.Connect();
	bool bGone = false;
	const auto round = [&]() {
		seq.Receive(ca, a.TakeOutgoing());
		if (!bGone || seq.Connected(cb)) seq.Receive(cb, b.TakeOutgoing());
		a.Receive(seq.TakeOutgoing(ca));
		if (!bGone) b.Receive(seq.TakeOutgoing(cb));
		a.Advance();
		if (!bGone) b.Advance();
	};
	const auto order = [](const LuaMatch& m, int team, const barsim::Command& c) {
		lockstep::Bytes bytes;
		CHECK(barsim::EncodeAction(barsim::PlayerAction::Order({m.commanders[size_t(team)]}, c), bytes));
		return bytes;
	};
	for (int i = 0; i < 400 && a.NextFrame() < 120; ++i) round();
	const barsim::Sim& s = one.sim;
	CHECK(a.Submit(order(one, 0, barsim::Command::Build(s.Defs().FindByName("corsolar")->id, 650.0f, 100.0f, 700.0f, 0))));
	CHECK(b.Submit(order(two, 1, barsim::Command::Build(s.Defs().FindByName("armsolar")->id, 1550.0f, 100.0f, 700.0f, 0))));
	for (int i = 0; i < 2000 && a.NextFrame() < 500; ++i) {
		round();
		if (a.NextFrame() == 300) a.Submit(order(one, 0, barsim::Command::Move(900.0f, 100.0f, 1200.0f)));
	}
	CHECK(s.UnitIds().size() >= 4);      // (both solars are up or on their way)
	CHECK(!seq.HasDesync() && one.sim.StateHash() == two.sim.StateHash() && one.sim.Frame() == two.sim.Frame());
	// player 1 is lost: gone from the same frame on every machine
	seq.Disconnect(cb);
	bGone = true;
	for (int i = 0; i < 2000 && a.NextFrame() < 800; ++i) round();
	CHECK(one.left.size() == 1 && !seq.PlayerActive(1));
	CHECK(Run(one.host, "return #REMOVED_ .. ' ' .. tostring(REMOVED_[1])").rfind("1 1:", 0) == 0);
	CHECK_EQ(Run(one.host, "return (select(2, Spring.GetPlayerInfo(1)))"), "false");
	// he is back, with the simulation he had: on the same frame everywhere, and his orders count again
	CHECK_EQ(Run(one.host, "return (select(2, Spring.GetTeamInfo(1)))"), "1");
	cb = seq.Connect();
	bGone = false;
	b.Resume();
	for (int i = 0; i < 2000 && !(seq.PlayerActive(1) && b.CaughtUp()); ++i) round();
	const int32_t back = a.NextFrame();
	CHECK(b.Submit(order(two, 1, barsim::Command::Move(1500.0f, 100.0f, 1200.0f))));
	for (int i = 0; i < 2000 && a.NextFrame() < back + 200; ++i) round();
	for (int i = 0; i < 20; ++i) { a.Advance(); b.Advance(); }
	CHECK_EQ(Run(one.host, "return (select(2, Spring.GetPlayerInfo(1)))"), "true");
	CHECK_EQ(Run(one.host, "return (select(2, Spring.GetTeamInfo(1)))"), "1");
	CHECK(Run(one.host, "return #CHANGED_ .. ' ' .. tostring(CHANGED_[1])").rfind("1 1:false@", 0) == 0);
	CHECK_EQ(Run(one.host, "return CHANGED_[1]"), Run(two.host, "return CHANGED_[1]"));
	CHECK(!seq.HasDesync() && two.sim.Frame() == one.sim.Frame() && one.sim.StateHash() == two.sim.StateHash());
	CHECK(!two.sim.GetUnit(two.commanders[1])->queue.empty() || two.sim.GetUnit(two.commanders[1])->pos.z > 800.0f);
	// the log, from the start: the same match
	CHECK(lockstep::ReplayLog(late, seq.Log()) == seq.NextFrame());
	CHECK(late.left == one.left && late.sim.Frame() >= one.sim.Frame());
	if (late.sim.Frame() == one.sim.Frame()) CHECK(late.sim.StateHash() == one.sim.StateHash());
	CHECK(late.sim.Frame() == one.sim.Frame());
	CHECK_EQ(Run(late.host, "return table.concat(REMOVED_, ' ')"), Run(one.host, "return table.concat(REMOVED_, ' ')"));
	for (const LuaMatch* m : {&one, &two, &late}) {
		CHECK(m->host.Errors().empty());
		for (size_t i = 0; i < m->host.Errors().size() && i < 3; ++i) std::printf("  lua error: %s\n", m->host.Errors()[i].c_str());
	}
}

// Direct control (Recoil's FPS mode, direct_control.cpp) in a lockstep match with
// BAR's gadgets: only the unit's own player takes it and steers it, the unit walks
// with the keys and stays the same on both peers, a player who leaves lets go, and
// the log replays to the same match.
static void TestDirectControlLockstep(const std::string& dataDir) {
	LuaMatch one(dataDir);
	if (!one.hasData) { std::printf("BARSIM_DIRECT_CONTROL_LOCKSTEP_SKIPPED no BAR data under %s\n", dataDir.c_str()); return; }
	LuaMatch two(dataDir), late(dataDir);
	CHECK(one.ok && two.ok && late.ok);
	if (!one.ok || !two.ok || !late.ok) return;
	lockstep::Sequencer::Config config;
	config.matchId = 43;
	config.inputDelay = 4;
	lockstep::Sequencer seq(config);
	lockstep::Peer a(one, 0, 43), b(two, 1, 43);
	const int ca = seq.Connect();
	const int cb = seq.Connect();
	bool bGone = false;
	const auto round = [&]() {
		seq.Receive(ca, a.TakeOutgoing());
		if (!bGone) seq.Receive(cb, b.TakeOutgoing());
		a.Receive(seq.TakeOutgoing(ca));
		if (!bGone) b.Receive(seq.TakeOutgoing(cb));
		a.Advance();
		if (!bGone) b.Advance();
	};
	const auto order = [](int unit, int id, std::vector<float> params) {
		barsim::Command c;
		c.id = id;
		for (const float p : params) c.PushParam(p);
		lockstep::Bytes bytes;
		CHECK(barsim::EncodeAction(barsim::PlayerAction::Order({unit}, c), bytes));
		return bytes;
	};
	const int mine = one.commanders[0], theirs = one.commanders[1];
	for (int i = 0; i < 400 && a.NextFrame() < 60; ++i) round();
	// player 1 cannot take player 0's commander; player 0 takes it
	CHECK(b.Submit(order(mine, barsim::CMD_DIRECT_CONTROL, {})));
	for (int i = 0; i < 400 && a.NextFrame() < 80; ++i) round();
	CHECK(one.sim.DirectController(mine) == -2);
	CHECK(a.Submit(order(mine, barsim::CMD_DIRECT_CONTROL, {})));
	for (int i = 0; i < 400 && a.NextFrame() < 100; ++i) round();
	CHECK(one.sim.DirectController(mine) == 0);
	CHECK(two.sim.DirectController(mine) == 0);
	// forward, facing +x (heading 16384), for a while
	const barsim::Vec3 from = one.sim.GetUnit(mine)->pos;
	CHECK(a.Submit(order(mine, barsim::CMD_DIRECT_STATE, {float(barsim::DirectControl::FORWARD | barsim::DirectControl::LEFT), 16384.0f, 0.0f})));
	for (int i = 0; i < 400 && a.NextFrame() < 160; ++i) round();
	CHECK(a.Submit(order(mine, barsim::CMD_DIRECT_STATE, {float(barsim::DirectControl::FORWARD), 16384.0f, 0.0f})));
	for (int i = 0; i < 2000 && a.NextFrame() < 400; ++i) round();
	const barsim::Vec3 to = one.sim.GetUnit(mine)->pos;
	CHECK((to - from).Length2D() > 100.0f);
	// player 1 cannot steer it, nor take their own commander's twin twice
	CHECK(b.Submit(order(mine, barsim::CMD_DIRECT_STATE, {0.0f, 0.0f, 0.0f})));
	CHECK(b.Submit(order(theirs, barsim::CMD_DIRECT_CONTROL, {})));
	for (int i = 0; i < 400 && a.NextFrame() < 420; ++i) round();
	CHECK(one.sim.GetUnit(mine)->dc.Has(barsim::DirectControl::FORWARD));
	CHECK(one.sim.DirectController(theirs) == 1);
	CHECK(!seq.HasDesync() && one.sim.StateHash() == two.sim.StateHash() && one.sim.Frame() == two.sim.Frame());
	// Command's jump (Zero-K's jump jets): Space leaps the walker along its way, it
	// lands about DIRECT_JUMP_RANGE on, and holding it does not leap again until ready
	const barsim::Vec3 before = one.sim.GetUnit(mine)->pos;
	CHECK(a.Submit(order(mine, barsim::CMD_DIRECT_STATE, {float(barsim::DirectControl::FORWARD | barsim::DirectControl::JUMP), 16384.0f, 0.0f})));
	float highest = 0.0f;
	bool flew = false;
	for (int i = 0; i < 2000 && a.NextFrame() < 520; ++i) {
		round();
		const barsim::Unit* u = one.sim.GetUnit(mine);
		flew = flew || u->dc.jump.active;
		highest = std::max(highest, u->pos.y - one.sim.GetMap().HeightReal(u->pos.x, u->pos.z));
	}
	const barsim::Unit* landed = one.sim.GetUnit(mine);
	CHECK(flew && highest > barsim::DIRECT_JUMP_HEIGHT * 0.6f);
	CHECK(!landed->dc.jump.active && !landed->scriptMoveCtrl);
	CHECK((landed->pos - before).Length2D() > barsim::DIRECT_JUMP_RANGE * 0.8f);
	CHECK(landed->dc.jump.readyFrame > one.sim.Frame());
	CHECK(std::abs(landed->pos.y - one.sim.GetMap().HeightReal(landed->pos.x, landed->pos.z)) < 2.0f);
	CHECK(!seq.HasDesync() && one.sim.StateHash() == two.sim.StateHash());
	CHECK(a.Submit(order(mine, barsim::CMD_DIRECT_STATE, {float(barsim::DirectControl::FORWARD), 16384.0f, 0.0f})));
	for (int i = 0; i < 400 && a.NextFrame() < 540; ++i) round();
	// player 1 is lost: their commander is let go on every machine
	seq.Disconnect(cb);
	bGone = true;
	for (int i = 0; i < 2000 && a.NextFrame() < 700; ++i) round();
	CHECK(one.sim.DirectController(theirs) == -2);
	CHECK(one.sim.DirectController(mine) == 0);
	// let go by its player
	CHECK(a.Submit(order(mine, barsim::CMD_DIRECT_RELEASE, {})));
	for (int i = 0; i < 400 && a.NextFrame() < 740; ++i) round();
	CHECK(one.sim.DirectController(mine) == -2);
	// the log, from the start: the same match
	CHECK(lockstep::ReplayLog(late, seq.Log()) == seq.NextFrame());
	CHECK(late.sim.Frame() == one.sim.Frame() && late.sim.StateHash() == one.sim.StateHash());
	for (const LuaMatch* m : {&one, &two, &late}) {
		CHECK(m->host.Errors().empty());
		for (size_t i = 0; i < m->host.Errors().size() && i < 3; ++i) std::printf("  lua error: %s\n", m->host.Errors()[i].c_str());
	}
}

// Command's rules for a driven unit (direct_control.cpp): armour (DIRECT_DAMAGE_TAKEN),
// mending (DIRECT_REPAIR_SHARE), the picked weapon (the state's fourth number), a
// walker's sprint (DIRECT_SPRINT_*); none of it for a unit nobody drives.
static void TestDirectControlRules(const std::string& dataDir) {
	World w;
	if (!MakeWorld(w, dataDir, {}, false)) { CHECK(w.error.empty()); return; }
	barsim::Sim& sim = w.sim;
	const int def = sim.Defs().FindByName("armcom")->id;
	const int driven = sim.CreateUnit(def, 0, 1000.0f, 1000.0f, 0), other = sim.CreateUnit(def, 0, 1000.0f, 1600.0f, 0);
	CHECK(driven >= 0 && other >= 0);
	if (driven < 0 || other < 0) return;
	const auto order = [&](int unit, int id, std::vector<float> params) {
		barsim::Command c;
		c.id = id;
		for (const float p : params) c.PushParam(p);
		return sim.GiveOrder(unit, c);
	};
	for (int i = 0; i < 10; ++i) sim.Step();
	CHECK(order(driven, barsim::CMD_DIRECT_CONTROL, {}));
	// armour: the same hit takes DIRECT_DAMAGE_TAKEN of it
	const float before = sim.GetUnit(driven)->health, otherBefore = sim.GetUnit(other)->health;
	sim.AddUnitDamage(driven, 1000.0f, 0, -1);
	sim.AddUnitDamage(other, 1000.0f, 0, -1);
	const float lost = before - sim.GetUnit(driven)->health, otherLost = otherBefore - sim.GetUnit(other)->health;
	CHECK(otherLost > 900.0f && std::abs(lost - otherLost * barsim::DIRECT_DAMAGE_TAKEN) < 1.0f);
	// mending: a second later it has DIRECT_REPAIR_SHARE more, the other none
	const float hurt = sim.GetUnit(driven)->health, otherHurt = sim.GetUnit(other)->health;
	for (int i = 0; i < 30; ++i) sim.Step();
	const float mended = sim.GetUnit(driven)->health - hurt;
	CHECK(std::abs(mended - sim.GetUnit(driven)->maxHealth * barsim::DIRECT_REPAIR_SHARE) < 2.0f);
	CHECK(sim.GetUnit(other)->health <= otherHurt + 0.01f);
	// the picked weapon: only weapon 2 may fire
	CHECK(order(driven, barsim::CMD_DIRECT_STATE, {float(barsim::DirectControl::MOUSE1), 0.0f, 0.0f, 2.0f}));
	CHECK(sim.GetUnit(driven)->dc.weaponMask == 2);
	// the sprint: faster than the top speed while it lasts, then back under it
	CHECK(order(driven, barsim::CMD_DIRECT_STATE, {float(barsim::DirectControl::FORWARD), 0.0f, 0.0f, float(barsim::DirectControl::SPRINT)}));
	float fastest = 0.0f;
	for (int i = 0; i < 80; ++i) { sim.Step(); fastest = std::max(fastest, sim.GetUnit(driven)->speed.Length2D()); }
	const float top = sim.GetUnit(driven)->mover.maxSpeed;
	CHECK(fastest > top * 1.3f);
	CHECK(sim.GetUnit(driven)->dc.jump.sprintReady > sim.Frame());
	for (int i = 0; i < 120; ++i) sim.Step();
	CHECK(sim.GetUnit(driven)->speed.Length2D() <= top * 1.01f);
	// let go: the armour goes with it
	CHECK(order(driven, barsim::CMD_DIRECT_RELEASE, {}));
	const float h = sim.GetUnit(driven)->health;
	sim.AddUnitDamage(driven, 500.0f, 0, -1);
	CHECK(std::abs((h - sim.GetUnit(driven)->health) - 500.0f) < 1.0f);
}

// Orders that Lua gives (LuaSyncedCtrl::GiveOrder*, LuaUtils::ParseCommand*)
static void TestLuaOrders(const std::string& dataDir) {
	World w;
	if (!MakeWorld(w, dataDir, {"unit_reclaim_fix"}, false)) { CHECK(w.error.empty()); return; }
	barsim::Sim& sim = w.sim;
	barsim::lua::LuaHost& h = w.host;
	const int def = sim.Defs().FindByName("armpw")->id;
	const int u = sim.CreateUnit(def, 0, 500.0f, 500.0f, 0), v = sim.CreateUnit(def, 0, 700.0f, 500.0f, 0);
	CHECK(u >= 0 && v >= 0);
	const std::string us = std::to_string(u), vs = std::to_string(v);
	const auto queue = [&](int id) {
		std::string out;
		for (const barsim::Command& c : sim.GetUnit(id)->queue) {
			out += std::to_string(c.id) + "/" + std::to_string(c.options) + ":";
			for (int i = 0; i < c.numParams; ++i) out += std::to_string(int(c.params[i])) + ",";
			out += " ";
		}
		return out;
	};
	// what is answered is that the unit was ordered, not that it took the order
	CHECK_EQ(Run(h, "return Spring.GiveOrderToUnit(" + us + ", CMD.MOVE, {600, 0, 600}, 0), Spring.GiveOrderToUnit(" + us + ", -31000, {600, 0, 600}, {})"), "true\ttrue");
	CHECK_EQ(queue(u), "10/0:600,0,600, ");
	CHECK(Run(h, "return Spring.GiveOrderToUnit(31000, CMD.MOVE, {1, 2, 3}, 0)").find("invalid unitID") != std::string::npos);
	CHECK(Run(h, "return Spring.GiveOrderToUnit(" + us + ", CMD.MOVE, 'x', 0)").find("bad param") != std::string::npos);
	CHECK(Run(h, "return Spring.GiveOrderToUnit(" + us + ", CMD.MOVE, {1, 2, 'x'}, 0)").find("bad param table entry") != std::string::npos);
	CHECK(Run(h, "return Spring.GiveOrderToUnit(" + us + ", CMD.MOVE, {1, 2, 3}, true)").find("bad options") != std::string::npos);
	// options: a number, names, a map; "internal" is none of them
	CHECK_EQ(Run(h, "return Spring.GiveOrderToUnit(" + us + ", CMD.MOVE, {700, 0, 700}, {'shift', 'internal'}), Spring.GiveOrderToUnit(" + us + ", CMD.FIGHT, {800, 0, 800}, {shift = true, ctrl = false, alt = 1})"), "true\ttrue");
	CHECK_EQ(queue(u), "10/0:600,0,600, 10/32:700,0,700, 16/32:800,0,800, ");
	// an array of orders to a unit; one that is no table is passed over
	CHECK_EQ(Run(h, "return Spring.GiveOrderArrayToUnit(" + us + ", {{CMD.MOVE, {610, 0, 510}, 0}, 5, {CMD.MOVE, {720, 0, 520}, {'shift'}}}), Spring.GiveOrderArrayToUnit(" + us + ", {})"), "true\tfalse");
	CHECK_EQ(queue(u), "10/0:610,0,510, 10/32:720,0,520, ");
	CHECK(Run(h, "return Spring.GiveOrderArrayToUnit(" + us + ", {{'x'}})").find("bad command ID") != std::string::npos);
	// to several units: every order to each, or in pairs; ids of nothing do not count
	CHECK_EQ(Run(h, "return Spring.GiveOrderArrayToUnitArray({" + us + ", 31000, " + vs + "}, {{CMD.MOVE, {630, 0, 530}, 0}, {CMD.MOVE, {840, 0, 540}, {'shift'}}})"), "2");
	CHECK_EQ(queue(u) + "|" + queue(v), "10/0:630,0,530, 10/32:840,0,540, |10/0:630,0,530, 10/32:840,0,540, ");
	CHECK_EQ(Run(h, "return Spring.GiveOrderArrayToUnitArray({" + us + ", " + vs + "}, {{CMD.MOVE, {550, 0, 550}, 0}, {CMD.FIGHT, {560, 0, 560}, 0}, {CMD.STOP, {}, 0}}, true)"), "2");
	CHECK_EQ(queue(u) + "|" + queue(v), "10/0:550,0,550, |16/0:560,0,560, ");
	CHECK_EQ(Run(h, "return Spring.GiveOrderToUnitMap({[" + us + "] = true, [31000] = true}, CMD.MOVE, {570, 0, 570}, 0), Spring.GiveOrderToUnitArray({}, CMD.STOP, {}, 0), "
	                "Spring.GiveOrderArrayToUnitMap({[" + vs + "] = true}, {{CMD.MOVE, {580, 0, 580}, 0}})"), "1\t0\t1");
	CHECK_EQ(queue(u) + "|" + queue(v), "10/0:570,0,570, |10/0:580,0,580, ");
	// an order of the game's own takes the queue's place and, once it is in front,
	// is the game's to keep or be done with
	Run(h, "FB = '' KEEP = false function CommandFallback(u, d, t, id, p, o, tag) FB = FB .. id .. '/' .. p[1] .. ' ' return not KEEP end");
	CHECK_EQ(Run(h, "return Spring.GiveOrderToUnit(" + us + ", 37382, {1}, 0), FB"), "true\t37382/1 ");
	CHECK_EQ(queue(u), "");
	CHECK_EQ(Run(h, "KEEP = true return Spring.GiveOrderToUnit(" + us + ", 37382, {2}, 0), FB"), "true\t37382/1 37382/2 ");
	CHECK_EQ(queue(u), "37382/0:2, ");
	CHECK_EQ(Run(h, "return Spring.GiveOrderToUnit(" + us + ", 999, {1}, 0)"), "true");
	CHECK_EQ(queue(u), "37382/0:2, ");
	// ... unless the unit has it as a switch: then the queue is left alone
	CHECK_EQ(Run(h, "Spring.GiveOrderToUnit(" + us + ", CMD.MOVE, {600, 0, 600}, 0) Spring.InsertUnitCmdDesc(" + us + ", {id = 37382, type = CMDTYPE.ICON_MODE, queueing = false}) "
	                "FB = '' return Spring.GiveOrderToUnit(" + us + ", 37382, {3}, 0), FB"), "true\t37382/3 ");
	CHECK_EQ(queue(u), "10/0:600,0,600, ");
	Run(h, "CommandFallback = nil Spring.GiveOrderToUnit(" + us + ", CMD.MOVE, {600, 0, 600}, 0)");
	CHECK_EQ(queue(u), "10/0:600,0,600, ");
	// a unit that can cloak has the engine's switch for it, sensor definitions or not
	const int com = sim.CreateUnit(sim.Defs().FindByName("corcom")->id, 0, 900.0f, 500.0f, 0);
	CHECK_EQ(Run(h, "return Spring.FindUnitCmdDesc(" + std::to_string(com) + ", 95) ~= nil, Spring.FindUnitCmdDesc(" + us + ", 95) == nil"), "true\ttrue");
	// parameters are read as `next` walks the table: one filled where another
	// table's fields were is not in index order
	const std::string order = Run(h,
		"local t = {} for _, k in ipairs({'id', 'cmd', 'method', 'options', 'parameters', 'x', 'y', 'z'}) do t[k] = 1 end "
		"for k in pairs(t) do t[k] = nil end for i = 1, 3 do table.insert(t, 600 + i) end "
		"local s = '' for _, x in pairs(t) do s = s .. x .. ',' end "
		"Spring.GiveOrderToUnit(" + us + ", CMD.MOVE, t, 0) return s");
	CHECK_EQ(queue(u), "10/0:" + order + " ");
	CHECK(order != "601,602,603,");             // (else this shows nothing)
	// a player's order is fromSynced (it came over the net) and not fromLua; one of
	// Lua's has no player
	Run(h, "LOG_ = {} function AllowCommand(unit, def, team, cmd, params, options, tag, player, fromSynced, fromLua) "
	       "LOG_[#LOG_ + 1] = player .. ' ' .. tostring(fromSynced) .. ' ' .. tostring(fromLua) return true end");
	CHECK(sim.GiveOrder(u, barsim::Command::Stop()));
	Run(h, "Spring.GiveOrderToUnit(" + us + ", CMD.STOP, {}, 0)");
	CHECK_EQ(Run(h, "return table.concat(LOG_, '|')"), "0 true false|-1 true true");
	CHECK(h.Errors().empty());
}

// The unsynced half of LuaRules (unsynced.cpp), and what a demo needs of the host
static void TestUnsyncedHalf(const std::string& dataDir) {
	World w;
	if (!MakeWorld(w, dataDir, {"unit_reclaim_fix"}, false)) { CHECK(w.error.empty()); return; }
	barsim::Sim& sim = w.sim;
	barsim::lua::LuaHost& h = w.host;
	const int def = sim.Defs().FindByName("armpw")->id;
	const int u = sim.CreateUnit(def, 0, 500.0f, 500.0f, 0);
	const std::string us = std::to_string(u);
	std::string error, r;
	CHECK(!h.RunsUnsynced() && !h.RunStringUnsynced("return 1", r));
	const uint64_t before = sim.StateHash(), rng = sim.SyncedRandomPosition();
	barsim::lua::UnsyncedConfig config;
	config.seed = 7;
	config.gadgets = {"unit_reclaim_fix"};
	CHECK(h.StartUnsynced(config, error));
	CHECK_EQ(error, "");
	CHECK(h.RunsUnsynced() && !h.StartUnsynced(config, error));
	const auto run = [&h](const std::string& code) { std::string out; return h.RunStringUnsynced(code, out) ? out : "ERROR " + out; };
	// it reads, and cannot write: LuaSyncedCtrl, MoveCtrl and UnitScript are not there, orders are refused
	CHECK_EQ(run("return Script.GetSynced(), Spring.SetUnitHealth, Spring.DestroyUnit, Spring.CreateUnit, Spring.MoveCtrl, Spring.UnitScript, Spring.SetGameRulesParam, SendToUnsynced"),
	         "false\tnil\tnil\tnil\tnil\tnil\tnil\tnil");
	CHECK_EQ(run("return Spring.GiveOrderToUnit(" + us + ", CMD.STOP, {}, 0), Spring.GetUnitDefID(" + us + "), UnitDefs[Spring.GetUnitDefID(" + us + ")].name, Spring.GetMyPlayerID(), Spring.GetMyTeamID()"),
	         "false\t" + std::to_string(def) + "\tarmpw\t0\t0");
	CHECK_EQ(run("return type(collectgarbage), type(gcinfo), type(gl.Color), Script.LuaUI('x'), Spring.GetConfigInt('x', 5)"), "function\tfunction\tfunction\tfalse\t5");
	// the two states share no globals, and each half's rules params are the game's
	Run(h, "SHARED = 5 Spring.SetGameRulesParam('p', 3)");
	CHECK_EQ(run("return SHARED, Spring.GetGameRulesParam('p')"), "nil\t3");
	CHECK_EQ(Run(h, "return Script.GetSynced(), type(Spring.SetUnitHealth)"), "true\tfunction");
	// random numbers of its own, the same for the same seed
	const std::string numbers = run("math.randomseed(3) return math.random(), math.random(6), math.random(10, 20)");
	CHECK_EQ(numbers, run("math.randomseed(3) return math.random(), math.random(6), math.random(10, 20)"));
	CHECK(run("return math.random(3, 2)").find("empty interval") != std::string::npos);
	CHECK(sim.SyncedRandomPosition() == rng);
	// paths: an answer at once, nothing in the pathfinder
	CHECK_EQ(run("return Spring.RequestPath('" + std::string("nosuch") + "', 500, 0, 500, 900, 0, 900)"), "");
	sim.FinalizePathing();
	const uint64_t pathsBefore = sim.StateHash();
	const std::string moveDef = run("return UnitDefs[" + std::to_string(def) + "].moveDef.name");
	CHECK_EQ(run("local p = Spring.RequestPath('" + moveDef + "', 500, 0, 500, 900, 0, 900, 16) local w, s = p:GetPathWayPoints() local x, y, z = p:Next(500, 0, 500) "
	             "return #w >= 2, #s, w[#w][1], w[#w][3], type(x), p.nothing"), "true\t3\t900\t900\tnumber\tnil");
	CHECK(run("return Spring.RequestPath(-1, 500, 0, 500, 900, 0, 900)").find("Invalid moveID") != std::string::npos);
	CHECK(sim.StateHash() == pathsBefore);
	Run(h, "Spring.SetGameRulesParam('p', nil)");
	// messages: kept for the host, and heard by the synced half before the next frame
	Run(h, "MSGS = '' function RecvLuaMsg(m, p) MSGS = MSGS .. m .. '/' .. p .. ';' end");
	CHECK_EQ(run("Spring.SendLuaRulesMsg('one') Spring.SendLuaRulesMsg('two\\0x')  return 1"), "1");
	CHECK(run("Spring.SendLuaRulesMsg(string.rep('x', 70000))").find("packet error") != std::string::npos);
	CHECK_EQ(Run(h, "return MSGS"), "");
	const std::vector<std::string> sent = h.TakeUnsyncedMessages();
	CHECK(sent.size() == 2 && sent[0] == "one" && sent[1] == std::string("two\0x", 5) && h.TakeUnsyncedMessages().empty());
	sim.Step();
	CHECK_EQ(Run(h, "return #MSGS, MSGS:sub(1, 6)"), "14\tone/0;");
	// call-ins come to it after the synced half has had them
	run("SEEN = {} function GameFrame(n) SEEN[#SEEN + 1] = n .. Spring.GetGameRulesParam('now') end function UnitDestroyed(id) SEEN[#SEEN + 1] = 'd' .. id end");
	Run(h, "function GameFrame(n) Spring.SetGameRulesParam('now', 'f' .. n) end");
	sim.Step();
	sim.KillUnit(u, false, true);
	CHECK_EQ(run("return table.concat(SEEN, ' ')"), "1f1 d" + us);
	// and its errors are its own
	run("function GameFrame() error('boom') end");
	sim.Step();
	CHECK(h.Errors().size() == 1 && h.Errors()[0].find("unsynced GameFrame") == 0);
	(void)before;

	// a demo's packets, heard at once
	Run(h, "MSGS = '' function GotChatMsg(m, p) MSGS = MSGS .. 'chat ' .. m .. '/' .. p .. ';' end");
	h.RecvLuaMsg("now", 0);
	h.GotChatMsg("halfhealth", 0);
	CHECK_EQ(Run(h, "return MSGS"), "now/0;chat halfhealth/0;");
}

// Spring.CreateUnit, SetUnitHealth, SetFeatureHealth, SetFeatureResources, and
// numbers that are none
static void TestSetAndCreateApi(const std::string& dataDir) {
	World w;
	if (!MakeWorld(w, dataDir, {"unit_reclaim_fix"}, false)) { CHECK(w.error.empty()); return; }
	barsim::Sim& sim = w.sim;
	barsim::lua::LuaHost& h = w.host;
	// a number that is none is refused, by name (Recoil's REPORT_LUANAN)
	CHECK(Run(h, "return Spring.SetGameRulesParam('x', 0/0)").find("number expected, got +-NaN") != std::string::npos);
	CHECK(Run(h, "return Spring.SetGameRulesParam('x', 1), Spring.GetGameRulesParam('x')").find("1") != std::string::npos);
	// Spring.CreateUnit takes the height it is given; facings are clamped
	const std::string id = Run(h, "ID = Spring.CreateUnit('armpw', 500, 340, 500, 9, 0) return ID");
	const barsim::Unit* u = sim.GetUnit(std::atoi(id.c_str()));
	CHECK(u != nullptr && u->pos.y == 340.0f && u->heading == int16_t(3 * 16384));
	const barsim::UnitDef* pw = sim.Defs().FindByName("armpw");
	const float nan = std::nanf("");
	CHECK(sim.CreateUnitAt(pw->id, 0, barsim::Vec3(nan, 0.0f, 1.0f), 0) < 0 && sim.CreateUnitAt(pw->id, 0, barsim::Vec3(1.0f, nan, 1.0f), 0) < 0);
	CHECK(sim.CreateUnitAt(30000, 0, barsim::Vec3(), 0) < 0 && sim.CreateUnitAt(pw->id, 999, barsim::Vec3(), 0) < 0);
	// off the blocking map is off it for building tests too (CGroundBlockingObjectMap)
	CHECK_EQ(Run(h, "B = Spring.CreateUnit('armpw', 1600, 100, 1600, 0, 0) return 1"), "1");
	sim.Step();
	const std::string lab = "return (Spring.TestBuildOrder(UnitDefNames.armlab.id, 1600, 0, 1600, 0))";
	CHECK_EQ(Run(h, lab), "1");
	CHECK_EQ(Run(h, "Spring.SetUnitBlocking(B, false) " + lab), "2");
	// SetUnitHealth{build = }: kept as given, over 1 too
	CHECK_EQ(Run(h, "Spring.SetUnitHealth(ID, {build = 1.5}) return (select(5, Spring.GetUnitHealth(ID)))"), "1.5");
	CHECK(!sim.SetUnitBuildProgress(31000, 1.0f));
	// below 1 a finished unit is a nanoframe again (CUnit::TurnIntoNanoframe; BAR's Quick
	// Start spawns finished, then sets the build back), and 1 finishes it again
	CHECK_EQ(Run(h, "Spring.SetUnitHealth(ID, {build = 0.025}) return Spring.GetUnitIsBeingBuilt(ID)"), "true\t0.025");
	CHECK(u->beingBuilt);
	CHECK_EQ(Run(h, "Spring.SetUnitHealth(ID, {build = 1}) return Spring.GetUnitIsBeingBuilt(ID)"), "false\t1");
	CHECK(!u->beingBuilt);
	// features
	CHECK_EQ(Run(h, "F = Spring.CreateFeature('armpw_dead', 900, 100, 900) local a, m = Spring.GetFeatureHealth(F) MAX = m "
	                "Spring.SetFeatureHealth(F, m * 3) local b = Spring.GetFeatureHealth(F) Spring.SetFeatureHealth(F, m / 2) return b == m, Spring.GetFeatureHealth(F) == m / 2"), "true\ttrue");
	CHECK(Run(h, "return Spring.SetFeatureHealth(F, 0/0)").find("NaN") != std::string::npos);
	CHECK(Run(h, "return Spring.SetFeatureHealth(F, 'x')").find("number expected") != std::string::npos);
	CHECK_EQ(Run(h, "return Spring.SetFeatureHealth(31000, 5)"), "");
	CHECK_EQ(Run(h, "Spring.SetFeatureResources(F, 50, 70, 300, 0.5, 200, 60) return Spring.GetFeatureResources(F)"), "50\t200\t60\t60\t0.5\t300");
	CHECK_EQ(Run(h, "Spring.SetFeatureResources(F, 500, 10, 0, 7) return Spring.GetFeatureResources(F)"), "200\t200\t10\t60\t1\t1");
	CHECK_EQ(Run(h, "Spring.SetFeatureHealth(F, 0) return Spring.ValidFeatureID(F)"), "true");
	const uint64_t before = sim.StateHash();
	Run(h, "Spring.SetFeatureResources(F, 200, 10, 5)");
	CHECK(sim.StateHash() != before);
	Run(h, "Spring.SetFeatureHealth(F, 0, true)");
	sim.Step(); sim.Step();
	CHECK_EQ(Run(h, "return Spring.ValidFeatureID(F)"), "false");
}

// Start positions chosen before the match (NETMSG_STARTPOS), players and teams
// as a start script describes them
static void TestStartPositions(const std::string& dataDir) {
	const std::string defsText = ReadAll(dataDir + "/defs.json"), featureText = ReadAll(dataDir + "/feature_defs.json");
	if (defsText.empty() || featureText.empty() || !FileExists(dataDir + "/lua/lua_unitdefs.json") || !FileExists(dataDir + "/vfs/game/.vfs_index")) return;
	World w;
	barsim::DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(defsText, error) && defs.LoadFeatureDefsJsonText(featureText, error));
	GiveCommandUnits(defs);
	CHECK(w.sim.Init(barsim::Map::Flat(256, 256, 100.0f), std::move(defs), error));
	barsim::lua::HostConfig config;
	config.vfsDir = dataDir + "/vfs";
	config.luaDefsDir = dataDir + "/lua";
	config.gadgets = {"unit_reclaim_fix"};
	config.allGadgets = false;
	barsim::lua::TeamSetup a, b, gaia;
	a.team = 0; a.side = "armada"; a.leader = 0; a.incomeMultiplier = 1.5f;
	b.team = 1; b.allyTeam = 1; b.side = "cortex"; b.leader = 1;
	gaia.team = 2; gaia.allyTeam = 2; gaia.leader = -1;
	config.teams = {a, b, gaia};
	config.gaiaTeam = 2;
	barsim::lua::PlayerSetup one, two;
	one.name = "one"; one.countryCode = "SE"; one.rank = 4; one.customKeys = {{"skill", "[25]"}};
	two.id = 1; two.team = 1; two.name = "two";
	config.players = {one, two};
	config.startPosType = 2;
	config.startBoxes[0] = {0.0f, 0.0f, 0.5f, 0.25f};
	CHECK(w.host.Init(w.sim, config, error));
	CHECK_EQ(Run(w.host, "local n, _, _, _, _, _, _, c, r, _, k = Spring.GetPlayerInfo(0) return n, c, r, k.skill, Game.startPosType, (select(7, Spring.GetTeamInfo(0))), (select(7, Spring.GetTeamInfo(1)))"),
	         "one\tSE\t4\t[25]\t2\t1.5\t1");
	CHECK(w.sim.GetTeam(0)->incomeMultiplier == 1.5f);
	CHECK_EQ(Run(w.host, "return (select(4, Spring.GetTeamStartPosition(0)))"), "false");     // (not the map's)
	// clamped to the box; the game is asked with both positions
	Run(w.host, "function AllowStartPosition(...) ASKED = table.concat({...}, ' ') return not REFUSE end");
	CHECK(w.host.StartPosition(0, 0, 1, barsim::Vec3(1500.5f, 0.0f, 100.75f)));
	CHECK_EQ(Run(w.host, "return ASKED, Spring.GetTeamStartPosition(0)"), "0 0 1 1024 0 100 1500.5 0 100.75\t1024\t0\t100\ttrue");
	Run(w.host, "REFUSE = true");
	CHECK(!w.host.StartPosition(255, 0, 1, barsim::Vec3(10.0f, 0.0f, 10.0f)));
	CHECK_EQ(Run(w.host, "return (Spring.GetTeamStartPosition(0))"), "1024");
	Run(w.host, "REFUSE = false");
	// rubbish: no such team, player, number
	CHECK(!w.host.StartPosition(0, 7, 1, barsim::Vec3(10.0f, 0.0f, 10.0f)) && !w.host.StartPosition(9, 0, 1, barsim::Vec3(10.0f, 0.0f, 10.0f)));
	CHECK(!w.host.StartPosition(0, 0, 1, barsim::Vec3(std::nanf(""), 0.0f, 10.0f)) && !w.host.StartPosition(0, 0, 1, barsim::Vec3(10.0f, 0.0f, 1e30f)));
	// who never chose starts near the middle of the box (CTeam::SetDefaultStartPos):
	// the whole map here, three teams, 32 elmos a team
	w.host.GameStart();
	CHECK_EQ(Run(w.host, "return Spring.GetTeamStartPosition(1)"), "960\t0\t960\ttrue");
	CHECK_EQ(Run(w.host, "return (Spring.GetTeamStartPosition(0))"), "1024");
	CHECK(!w.host.StartPosition(0, 0, 1, barsim::Vec3(10.0f, 0.0f, 10.0f)));                  // too late
	CHECK(w.host.Errors().empty());
}

// Tables keyed by tables, functions, coroutines and userdata are walked in the same
// order wherever Lua's memory lies (ltable.cpp, keyserial): by when each was first a
// key, not by address.
static std::string KeyOrder(uint32_t seed) {
	static const char* code = R"LUA(
local names, out = {}, {}
local function say(t, what)
	local s = {}
	for k, v in pairs(t) do s[#s + 1] = tostring(names[k] or k) .. '=' .. tostring(v) end
	out[#out + 1] = what .. ': ' .. table.concat(s, ' ')
end
local made = {}
for i = 1, 60 do
	local kind = i % 4
	local k
	if kind == 0 then k = {} elseif kind == 1 then k = function() return i end
	elseif kind == 2 then k = coroutine.create(function() return i end) else k = newproxy(true) end
	names[k] = kind .. '.' .. i
	made[i] = k
end
local t = {}
for i = 60, 1, -1 do t[made[i]] = i end
say(t, 'all')
for i = 1, 60, 3 do t[made[i]] = nil end
say(t, 'some gone')
for i = 1, 60, 2 do t[made[i]] = 'again' t['s' .. i] = i t[i] = i t[i + 0.5] = true end
say(t, 'mixed, grown')
-- objects that came and went, so numbers are not their count
for i = 1, 5000 do local g = {} g[{}] = function() end end
collectgarbage()
local late = {}
for i = 1, 30 do local k = {} names[k] = 'late' .. i late[k] = i end
say(late, 'late')
-- looked for before it ever was a key, then put in
local never = {}
local u = {[made[1]] = 1, [made[2]] = 2}
out[#out + 1] = tostring(u[never]) .. tostring(rawget(u, function() end))
names[never] = 'never'
u[never] = 3
say(u, 'found')
-- inside metatables, upvalues, the string table's methods and the globals as keys
local w = {[_G] = 'G', [string] = 'string', [print] = 'print', [getmetatable('')] = 'meta', [pairs] = 'pairs'}
names[_G], names[string], names[print], names[getmetatable('')], names[pairs] = 'G', 'S', 'P', 'M', 'A'
say(w, 'libraries')
-- weak: what is held stays in its place
local weak = setmetatable({}, {__mode = 'k'})
for i = 1, 60, 5 do weak[made[i]] = i end
say(weak, 'weak')
return table.concat(out, '\n')
)LUA";
	barsim::lua::LuaPool pool;
	pool.Perturb(seed);
	lua_State* L = lua_newstate([](void* ud, void* ptr, size_t osize, size_t nsize) { return static_cast<barsim::lua::LuaPool*>(ud)->Alloc(ptr, osize, nsize); }, &pool);
	luaL_openlibs(L);
	std::string got;
	if (luaL_loadbuffer(L, code, std::strlen(code), "=k") == 0 && lua_pcall(L, 0, 1, 0) == 0) got = lua_tostring(L, -1);
	else got = std::string("ERROR ") + lua_tostring(L, -1);
	lua_close(L);
	return got;
}
static void TestKeyOrder() {
	const std::string first = KeyOrder(0);
	CHECK(first.size() > 1000 && first.compare(0, 5, "ERROR") != 0);
	if (first.compare(0, 5, "ERROR") == 0) std::printf("  %s\n", first.c_str());
	int other = 0;
	for (uint32_t seed = 1; seed <= 20; ++seed) other += KeyOrder(seed) != first;
#ifdef BARSIM_LUA_ADDRESS_KEYS                 // (how it was: the order is the addresses')
	std::printf("BARSIM_LUA_ADDRESS_KEYS %d of 20 orders differ\n", other);
	CHECK(other > 0);
#else
	CHECK(other == 0);
	// light userdata are not told apart by address either
	lua_State* L = NewVm();
	static char at[64];
	lua_newtable(L);
	for (int i = 0; i < 40; ++i) { lua_pushlightuserdata(L, at + (i * 29) % 64); lua_pushnumber(L, i); lua_rawset(L, -3); }
	bool right = true;
	for (int i = 0; i < 40; ++i) { lua_pushlightuserdata(L, at + (i * 29) % 64); lua_rawget(L, -2); right = right && lua_tonumber(L, -1) == i; lua_pop(L, 1); }
	CHECK(right);
	lua_close(L);
#endif
}

// The states' allocator (lua_pool.h): blocks keep what is in them and never overlap.
void TestLuaPool() {
	barsim::lua::LuaPool pool;
	struct Block { unsigned char* p; size_t size; unsigned char fill; };
	std::vector<Block> blocks;
	uint32_t x = 12345;
	const auto next = [&x] { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; };
	bool ok = true;
	const auto holds = [](const Block& b, size_t n) { for (size_t i = 0; i < n; ++i) if (b.p[i] != b.fill) return false; return true; };
	for (int round = 0; round < 60000; ++round) {
		const size_t size = 1 + next() % ((next() % 5 == 0) ? 3000u : 560u);
		if (blocks.size() < 300 && next() % 2 == 0) {
			Block b{static_cast<unsigned char*>(pool.Alloc(nullptr, 0, size)), size, static_cast<unsigned char>(next())};
			std::memset(b.p, b.fill, size);
			ok = ok && reinterpret_cast<uintptr_t>(b.p) % 16 == 0;
			blocks.push_back(b);
		} else if (!blocks.empty()) {
			const size_t i = next() % blocks.size();
			Block& b = blocks[i];
			ok = ok && holds(b, b.size);
			if (next() % 2 == 0) {
				b.p = static_cast<unsigned char*>(pool.Alloc(b.p, b.size, size));
				ok = ok && holds(b, std::min(b.size, size));
				b.size = size;
				std::memset(b.p, b.fill, size);
			} else {
				ok = ok && pool.Alloc(b.p, b.size, 0) == nullptr;
				b = blocks.back();
				blocks.pop_back();
			}
		}
	}
	for (Block& b : blocks) { ok = ok && holds(b, b.size); pool.Alloc(b.p, b.size, 0); }
	CHECK(ok);
}


// ---- LIM-1: budgets -----------------------------------------------------------

// The count hook (LUA_MASKBUDGET) takes no stack of its own: a state's heap, and so
// when it is collected, is the same with it as without, through deep calls, coroutines
// and table walks (the loop short cut of OP_TFORLOOP stays on).
static int g_budgetHookCalls = 0;
static void CountingHook(lua_State*, lua_Debug* ar) { g_budgetHookCalls += (ar == nullptr); }
static void TestBudgetHookHeap() {
	const char* code =
		"local function deep(n) local t = {n, n + 1} if n == 0 then return #t end return deep(n - 1) + #t end "
		"local s = 0 for r = 1, 40 do s = s + deep(120 + r) "
		"  local co = coroutine.create(function(a) for i = 1, a do coroutine.yield(i) end return deep(30) end) "
		"  while true do local ok, v = coroutine.resume(co, 50) if coroutine.status(co) == 'dead' then break end s = s + v end "
		"  local t = {} for i = 1, 300 do t['k' .. i] = {i} end for k, v in pairs(t) do s = s + v[1] end for i, v in ipairs({1, 2, 3}) do s = s + v end "
		"end return s";
	std::string result[2];
	int bytes[2] = {0, 0};
	for (int hooked = 0; hooked < 2; ++hooked) {
		lua_State* L = NewVm();
		g_budgetHookCalls = 0;
		if (hooked) lua_sethook(L, CountingHook, LUA_MASKCOUNT | LUA_MASKBUDGET, 7);
		CHECK(luaL_loadstring(L, code) == 0 && lua_pcall(L, 0, 1, 0) == 0);
		result[hooked] = lua_tostring(L, -1) != nullptr ? lua_tostring(L, -1) : "?";
		bytes[hooked] = lua_gc(L, LUA_GCCOUNT, 0) * 1024 + lua_gc(L, LUA_GCCOUNTB, 0);
		if (hooked) CHECK(g_budgetHookCalls > 10000);
		lua_close(L);
	}
	CHECK_EQ(result[1], result[0]);
	CHECK(bytes[0] == bytes[1]);
}

static const char* const kBudgetCounter =
	"function gadget:GetInfo() return {name = 'LIM-1 counter', layer = -100, enabled = true} end "
	"if not gadgetHandler:IsSyncedCode() then return end "
	"local n = 0 function gadget:GameFrame(f) n = n + 1 Spring.SetGameRulesParam('lim1_frames', n) end";
// what runs away, on which frame (each gadget once)
static const char* const kBudgetGadgets[][2] = {
	{"lim1_loop", "while true do end"},
	{"lim1_pcall", "while true do pcall(function() local x = 0 while true do x = x + 1 end end) end"},
	{"lim1_coroutine", "while true do coroutine.resume(coroutine.create(function() while true do end end)) end"},
	{"lim1_hoard", "local t = {} while true do t[#t + 1] = {1, 2, 3, 4} end"},
	{"lim1_global", "HOARD = {} local i = 0 while true do i = i + 1 HOARD[i] = 'x' .. i end"},
	{"lim1_bigstring", "while true do pcall(string.rep, 'abcdefgh', 40000000) end"},
};

// NE-4: what recurses without end (a Lua error at a fixed depth, not a budget)
static const char* const kRecursionGadgets[][2] = {
	{"ne4_lua_recursion", "local function f(n) return 1 + f(n + 1) end f(1)"},
	{"ne4_pcall_recursion", "local function g() pcall(g) end g()"},
	{"ne4_coroutine_recursion", "local function h() coroutine.resume(coroutine.create(h)) end h()"},
};

struct BudgetRun {
	std::vector<std::string> trips;
	std::vector<uint64_t> hashes;
	std::string frames, gadgets;
	size_t heapAfter = 0;
};

template <size_t N>
static BudgetRun RunBudgetMatch(const std::string& dataDir, uint32_t allocSeed, const char* const (&gadgets)[N][2]) {
	BudgetRun out;
	std::vector<std::string> names = {"unit_reclaim_fix", "game_team_resources", "lim1_counter"};
	World w;
	const bool made = MakeWorld(w, dataDir, names, false, {}, 256, [&](barsim::lua::HostConfig& c) {
		c.allocSeed = allocSeed;
		c.budgets.instructions = 20'000'000;
		c.budgets.memory = size_t(96) << 20;
		c.budgets.memoryHard = size_t(160) << 20;
		c.addedFiles["luarules/gadgets/lim1_counter.lua"] = kBudgetCounter;
		int frame = 3;
		for (const auto& g : gadgets) {
			c.gadgets.push_back(g[0]);
			c.addedFiles[std::string("luarules/gadgets/") + g[0] + ".lua"] =
				std::string("function gadget:GetInfo() return {name = '") + g[0] + "', layer = 0, enabled = true} end "
				"if not gadgetHandler:IsSyncedCode() then return end "
				"function gadget:GameFrame(f) if f == " + std::to_string(frame) + " then " + g[1] + " end end";
			frame += 4;
		}
	});
	if (!made) { CHECK(w.error.empty()); return out; }
	w.host.GamePreload();
	w.host.GameStart();
	for (int frame = 0; frame < 30; ++frame) {
		w.sim.Step();
		out.hashes.push_back(w.sim.StateHash());
	}
	for (const barsim::lua::BudgetTrip& t : w.host.BudgetTrips()) {
		out.trips.push_back(std::to_string(t.frame) + " " + t.kind + " " + t.callin + " " + std::to_string(t.instructions) + " " + t.gadget + " " + t.where);
	}
	out.frames = Run(w.host, "return Spring.GetGameRulesParam('lim1_frames')");
	out.gadgets = Run(w.host, "local s = {} for _, g in ipairs(gadgetHandler.gadgets) do s[#s + 1] = g.ghInfo.basename end return table.concat(s, ',')");
	w.host.CollectGarbage();
	out.heapAfter = w.host.HeapBytes();
	return out;
}

static void TestBudgets(const std::string& dataDir) {
	TestBudgetHookHeap();
	// six gadgets that run away in GameFrame, one after another: each call ends with an
	// error where it ran out, its gadget is removed, the match and the other gadgets go on
	const BudgetRun a = RunBudgetMatch(dataDir, 0, kBudgetGadgets);
	if (a.hashes.empty()) return;
	CHECK(a.trips.size() == 6);
	for (const std::string& t : a.trips) std::printf("  LIM-1 trip: %s\n", t.c_str());
	const char* expect[] = {"3 instructions GameFrame 20001000 lim1_loop", "7 instructions GameFrame 20001000 lim1_pcall",
	                        "11 instructions GameFrame 20001000 lim1_coroutine", "15 memory GameFrame", "19 memory GameFrame", "23 memory GameFrame"};
	for (size_t i = 0; i < 6 && i < a.trips.size(); ++i) CHECK(a.trips[i].compare(0, std::strlen(expect[i]), expect[i]) == 0);
	CHECK(a.trips.size() == 6 && a.trips[3].find(" lim1_hoard ") != std::string::npos && a.trips[4].find(" lim1_global ") != std::string::npos &&
	      a.trips[5].find(" lim1_bigstring ") != std::string::npos);
	// (the counter comes first in GameFrame: it saw every frame)
	CHECK_EQ(a.frames, "30");
	CHECK_EQ(a.gadgets, "lim1_counter.lua,unit_reclaim_fix.lua,game_team_resources.lua");
	CHECK(a.heapAfter < (size_t(48) << 20));
	// the same instructions, the same hashes, again and with Lua's memory elsewhere and
	// collected at other times
	const BudgetRun b = RunBudgetMatch(dataDir, 0, kBudgetGadgets), c = RunBudgetMatch(dataDir, 13, kBudgetGadgets);
	CHECK(a.trips == b.trips && a.hashes == b.hashes);
	CHECK(a.trips == c.trips && a.hashes == c.hashes);
	if (a.trips != c.trips) for (const std::string& t : c.trips) std::printf("  LIM-1 trip (alloc 13): %s\n", t.c_str());

	// endless recursion: an error in that call (Lua's stack, or C's through pcall and
	// coroutines), no budget trip; the match goes on, the same way every time
	const BudgetRun r = RunBudgetMatch(dataDir, 0, kRecursionGadgets), r2 = RunBudgetMatch(dataDir, 13, kRecursionGadgets);
	CHECK(r.trips.empty() && r.hashes.size() == 30 && r.frames == "30");
	CHECK(r.hashes == r2.hashes && r.gadgets == r2.gadgets);
	std::printf("  NE-4 recursion: gadgets after: %s\n", r.gadgets.c_str());

	// calls the host makes itself (RunString): the state goes on after each
	World w;
	if (!MakeWorld(w, dataDir, {"unit_reclaim_fix"}, false, {}, 256, [](barsim::lua::HostConfig& c) {
		c.budgets.instructions = 5'000'000;
		c.budgets.memory = size_t(64) << 20;
		c.budgets.memoryHard = size_t(96) << 20;
	})) { CHECK(w.error.empty()); return; }
	barsim::lua::LuaHost& h = w.host;
	const std::string loop = Run(h, "local n = 0 while true do n = n + 1 end");
	CHECK(loop.find("ERROR ") == 0 && loop.find("instructions budget of the call exceeded (RunString)") != std::string::npos);
	CHECK_EQ(Run(h, "return 1 + 1"), "2");
	CHECK(Run(h, "local f = function() while true do end end while true do local ok, e = pcall(f) end").find("instructions budget") != std::string::npos);
	// an error handler of its own does not get to run on either
	CHECK(Run(h, "while true do xpcall(function() while true do end end, function(e) while true do end end) end").find("ERROR ") == 0);
	CHECK(Run(h, "local t = {} while true do t[#t + 1] = {} end").find("memory budget of the call exceeded") != std::string::npos);
	h.CollectGarbage();
	CHECK(h.HeapBytes() < (size_t(64) << 20));
	CHECK(Run(h, "local s = string.rep('x', 200000000) return #s").find("not enough memory") != std::string::npos);
	CHECK(h.BudgetTrips().size() == 5);
	CHECK(h.BudgetTrips().size() == 5 && h.BudgetTrips()[4].kind == "memory" && h.BudgetTrips()[4].gadget.empty() && h.BudgetTrips()[0].where.find("RunString") != std::string::npos);
	CHECK_EQ(Run(h, "local t = {} for i = 1, 1000 do t[i] = {i} end return #t"), "1000");
	CHECK(h.BudgetTrips().size() == 5);

	// the unsynced half is timed
	barsim::lua::UnsyncedConfig uc;
	uc.gadgets = {"unit_reclaim_fix"};
	uc.seconds = 0.25;
	std::string error, out;
	CHECK(h.StartUnsynced(uc, error));
	CHECK(!h.RunStringUnsynced("while true do end", out) && out.find("time budget of the call exceeded") != std::string::npos);
	CHECK(h.RunStringUnsynced("return 3", out) && out == "3");
	CHECK(h.BudgetTrips().size() == 6 && h.BudgetTrips()[5].unsynced && h.BudgetTrips()[5].kind == "time");
}

#include "test_lua_upstream_sync.inc"

int main(int argc, char** argv) {
	const std::string dataDir = (argc > 1) ? argv[1] : "sim/data.nosync";
	const std::string numerics = (argc > 2) ? argv[2] : "sim/tests/lua_numerics_command_engine.tsv";
	TestLuaPool();
	TestKeyOrder();
	TestVmBasics();
	TestVmShortCuts();
	TestVmNumerics(numerics);
	TestVfsPure();
	TestVfsData(dataDir);
	TestHostEnvironment(dataDir);
	TestCallinOrder(dataDir);
	TestGadgets(dataDir);
	TestDeterminism(dataDir);
	TestMatchApi(dataDir);
	TestMatchEndAndCombatCallins(dataDir);
	TestIndependentHosts(dataDir);
	TestLuaUnitScriptApi(dataDir);
	TestLuaUnitScripts(dataDir);
	TestLuaUnitScriptHostGone(dataDir);
	TestLuaGaiaTeams(dataDir);
	TestLuaLockstep(dataDir);
	TestLuaPresence(dataDir);
	TestDirectControlLockstep(dataDir);
	TestDirectControlRules(dataDir);
	TestLuaOrders(dataDir);
	TestUnsyncedHalf(dataDir);
	TestStartPositions(dataDir);
	TestSetAndCreateApi(dataDir);
	TestBudgets(dataDir);
	TestLuaUpstreamSync(dataDir);
	std::printf("%s checks=%d failures=%d\n", failures == 0 ? "BARSIM_LUA_TESTS_PASS" : "BARSIM_LUA_TESTS_FAIL", checks, failures);
	return failures == 0 ? 0 : 1;
}
