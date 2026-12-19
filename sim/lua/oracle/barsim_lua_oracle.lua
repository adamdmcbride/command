-- BAR native simulation tooling (GPL v2 or later).
--
-- Oracle widget for the Lua host (sim/lua). Runs inside real Recoil + BAR,
-- started by run_lua_oracle.py, and writes what the native Lua host needs to
-- be checked against or built from:
--   mode "luadefs": UnitDefs, FeatureDefs and WeaponDefs with every field Lua
--                   sees, and the constant tables (Game, Engine, CMD, CMDTYPE,
--                   mod options, teams)
--   mode "luaeval": a list of Lua expressions evaluated by the engine's own
--                   VM, each result as the bits of its 32-bit float (or its
--                   string). LuaUI uses the same VM and the same streflop
--                   math as synced LuaRules; math.random is not part of it.
function widget:GetInfo()
	return {
		name = "BarSim Lua Oracle",
		desc = "exports Lua-visible definitions and VM numerics for the native sim",
		author = "bar-godot",
		license = "GPL v2 or later",
		layer = 0,
		enabled = true,
	}
end

local MODE = Spring.GetConfigString("BarSimLuaOracleMode", "")
local OUT = "barsim_out/"
local done = false
-- The local team's resources on the first frames of the match: what BAR's
-- game_team_resources gadget set at GameStart, before any income.
local earlyResources = {}

local function jsonString(s)
	s = s:gsub('[%c"\\]', function(c)
		if c == '"' then return '\\"' end
		if c == "\\" then return "\\\\" end
		if c == "\n" then return "\\n" end
		if c == "\t" then return "\\t" end
		return string.format("\\u%04x", c:byte())
	end)
	-- bytes above 127 as they are (the files are read as latin-1)
	return '"' .. s .. '"'
end

local function jsonNumber(n)
	if n ~= n then return '"nan"' end
	if n == math.huge then return '"inf"' end
	if n == -math.huge then return '"-inf"' end
	if n == math.floor(n) and math.abs(n) < 16777216 then return string.format("%d", n) end
	return string.format("%.9g", n)
end

local function isArray(t)
	local n = 0
	for k in pairs(t) do
		if type(k) ~= "number" or k < 1 or k ~= math.floor(k) then return false end
		n = n + 1
	end
	return n == #t
end

-- Objects keep their key types: a number key is written as "#<n>" so the
-- native side can tell t[1] from t["1"].
local function encode(v, depth)
	depth = depth or 0
	local tv = type(v)
	if tv == "nil" then return "null" end
	if tv == "boolean" then return v and "true" or "false" end
	if tv == "number" then return jsonNumber(v) end
	if tv == "string" then return jsonString(v) end
	if tv ~= "table" or depth > 12 then return "null" end
	local parts = {}
	if next(v) ~= nil and isArray(v) then
		for i = 1, #v do parts[i] = encode(v[i], depth + 1) end
		return "[" .. table.concat(parts, ",") .. "]"
	end
	local keys = {}
	for k in pairs(v) do
		local tk = type(k)
		if tk == "number" or tk == "string" then keys[#keys + 1] = k end
	end
	table.sort(keys, function(a, b)
		local ta, tb = type(a), type(b)
		if ta ~= tb then return ta == "number" end
		return a < b
	end)
	for _, k in ipairs(keys) do
		local name = (type(k) == "number") and ("#" .. jsonNumber(k)) or k
		parts[#parts + 1] = jsonString(name) .. ":" .. encode(v[k], depth + 1)
	end
	return "{" .. table.concat(parts, ",") .. "}"
end

local function writeFile(name, contents)
	local f, err = io.open(OUT .. name, "wb")
	if not f then
		Spring.Echo("[barsim-lua-oracle] cannot write " .. name .. ": " .. tostring(err))
		return false
	end
	f:write(contents)
	f:close()
	return true
end

-- One definition as a plain table: every (name, value) its own pairs() gives.
local function defTable(def)
	local out = {}
	for name, value in def:pairs() do
		local tv = type(value)
		if tv == "number" or tv == "string" or tv == "boolean" or tv == "table" then out[name] = value end
	end
	return out
end

local function exportDefTable(defs, file)
	local parts = {}
	local ids = {}
	for id in pairs(defs) do ids[#ids + 1] = id end
	table.sort(ids)
	for _, id in ipairs(ids) do
		parts[#parts + 1] = encode(defTable(defs[id]))
	end
	writeFile(file, "[\n" .. table.concat(parts, ",\n") .. "\n]\n")
	return #ids
end

local function exportLuaDefs()
	local nu = exportDefTable(UnitDefs, "lua_unitdefs.json")
	local nf = exportDefTable(FeatureDefs, "lua_featuredefs.json")
	-- WeaponDefs starts at 0
	local nw = exportDefTable(WeaponDefs, "lua_weapondefs.json")
	local teams = {}
	for _, teamID in ipairs(Spring.GetTeamList()) do
		local _, leader, isDead, isAI, side, allyTeam, incomeMultiplier, customTeamKeys = Spring.GetTeamInfo(teamID)
		teams[#teams + 1] = {
			team = teamID, leader = leader, isDead = isDead, isAI = isAI, side = side, allyTeam = allyTeam,
			incomeMultiplier = incomeMultiplier, customTeamKeys = customTeamKeys,
			startPos = { Spring.GetTeamStartPosition(teamID) },
			luaAI = Spring.GetTeamLuaAI(teamID),
		}
	end
	local players = {}
	for _, playerID in ipairs(Spring.GetPlayerList()) do
		local name, active, spectator, teamID, allyTeamID, pingTime, cpuUsage, country, rank, hasSkirmishAIsInTeam, playerOpts = Spring.GetPlayerInfo(playerID)
		players[#players + 1] = { player = playerID, name = name, active = active, spectator = spectator, team = teamID, allyTeam = allyTeamID, opts = playerOpts }
	end
	local game = {}
	for k, v in pairs(Game) do
		local tv = type(v)
		if tv == "number" or tv == "string" or tv == "boolean" or tv == "table" then game[k] = v end
	end
	-- (BAR adds its own tables to Game; they come from its Lua, not the engine)
	game.Commands = nil
	game.CustomCommands = nil
	local constants = {
		Game = game,
		Engine = Engine,
		CMD = CMD,
		CMDTYPE = CMDTYPE,
		modOptions = Spring.GetModOptions(),
		mapOptions = Spring.GetMapOptions(),
		teams = teams,
		players = players,
		gaiaTeam = Spring.GetGaiaTeamID(),
		gameFrame = Spring.GetGameFrame(),
		gameRulesParams = Spring.GetGameRulesParams(),
		earlyResources = earlyResources,
		startUnit = Spring.GetTeamRulesParam(Spring.GetMyTeamID(), "startUnit"),
	}
	writeFile("lua_constants.json", encode(constants) .. "\n")
	Spring.Echo(string.format("[barsim-lua-oracle] exported %d unit, %d feature, %d weapon defs", nu, nf, nw))
end

local function bitsOf(x)
	local s = VFS.PackF32(x)
	local b1, b2, b3, b4 = s:byte(1, 4)
	return string.format("%02x%02x%02x%02x", b4, b3, b2, b1)
end

local function exportLuaEval()
	local snippets = VFS.Include("barsim_lua_snippets.lua", nil, VFS.RAW)
	local lines = {}
	for i, src in ipairs(snippets) do
		local chunk, err = loadstring("return " .. src)
		local line
		if not chunk then
			line = "E\tcompile"
		else
			local ok, value = pcall(chunk)
			if not ok then
				line = "E\truntime"
			elseif type(value) == "number" then
				line = "N\t" .. bitsOf(value)
			elseif type(value) == "string" then
				line = "S\t" .. value
			elseif type(value) == "boolean" then
				line = "B\t" .. tostring(value)
			else
				line = "O\t" .. type(value)
			end
		end
		lines[#lines + 1] = line .. "\t" .. src
	end
	writeFile("lua_numerics.tsv", table.concat(lines, "\n") .. "\n")
	Spring.Echo(string.format("[barsim-lua-oracle] evaluated %d snippets", #lines))
end

function widget:Initialize()
	Spring.CreateDir(OUT)
	if MODE ~= "luadefs" and MODE ~= "luaeval" then
		widgetHandler:RemoveWidget()
	end
end

function widget:GameFrame(n)
	if MODE == "luadefs" and n <= 3 then
		local row = { frame = n }
		for _, res in ipairs({ "metal", "energy" }) do
			local cur, stor, pull, income, expense, share = Spring.GetTeamResources(Spring.GetMyTeamID(), res)
			row[res] = { cur, stor, pull, income, expense, share }
		end
		row.team = Spring.GetMyTeamID()
		row.units = #Spring.GetTeamUnits(Spring.GetMyTeamID())
		earlyResources[#earlyResources + 1] = row
	end
	if done or n < 5 then return end
	done = true
	local ok, err = pcall(function()
		if MODE == "luadefs" then exportLuaDefs() end
		if MODE == "luaeval" then exportLuaEval() end
	end)
	if not ok then
		Spring.Echo("[barsim-lua-oracle] failed: " .. tostring(err))
		writeFile("error.txt", tostring(err) .. "\n")
	end
	writeFile("done.txt", "ok\n")
	Spring.SendCommands("quitforce")
end
