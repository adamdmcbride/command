-- BarSim Lua API probe harness (lane L, SIM-LUA). A synced LuaRules gadget that
-- runs the probe files of sim/lua/oracle/probes/ in real Recoil (from a mutator
-- archive, run_lua_api_oracle.py) and in the native host (--lua-add), and
-- Spring.Echo's every step's result in one deterministic line:
--
--   [barsim-lua-probe] <probe> <step> f<rel frame> <value>
--
-- Steps run on frames counted from the harness's first GameFrame. A probe may
-- name call-ins ({callins = {Name = function(...) end}}); the harness defines
-- them as gadget call-ins and hands every call to every probe that has one,
-- and Echo's the calls as "[barsim-lua-probe] <probe> callin <Name> f<rel> <args>".
-- Not part of the game; GPL v2 or later.

local gadget = gadget ---@type Gadget

function gadget:GetInfo()
	return {
		name = "BarSim Lua API probe",
		desc = "Runs the lane L API probes and prints their results",
		author = "barsim",
		license = "GPL v2 or later",
		layer = 999999,
		enabled = true,
	}
end

if not gadgetHandler:IsSyncedCode() then
	return
end

local PREFIX = "[barsim-lua-probe] "
local list = VFS.Include("luarules/barsim_probes/list.lua")
local probes = {}
for _, name in ipairs(list) do
	local ok, probe = pcall(VFS.Include, "luarules/barsim_probes/" .. name .. ".lua")
	if ok and type(probe) == "table" then
		probes[#probes + 1] = probe
	else
		Spring.Echo(PREFIX .. name .. " load ERROR " .. tostring(probe))
	end
end

-- (the same text on both sides: keys sorted as strings, numbers as %.9g)
local function ser(v, depth)
	depth = depth or 0
	local t = type(v)
	if t == "number" then
		if v ~= v then return "nan" end
		if v == math.huge then return "inf" end
		if v == -math.huge then return "-inf" end
		return string.format("%.9g", v)
	elseif t == "string" then
		return string.format("%q", v)
	elseif t == "boolean" or t == "nil" then
		return tostring(v)
	elseif t ~= "table" then
		return "<" .. t .. ">"
	end
	if depth > 12 then return "{...}" end
	local keys = {}
	for k in pairs(v) do keys[#keys + 1] = k end
	table.sort(keys, function(a, b)
		local ta, tb = type(a), type(b)
		if ta ~= tb then return ta < tb end
		if ta == "number" then return a < b end
		return tostring(a) < tostring(b)
	end)
	local out = {}
	for _, k in ipairs(keys) do out[#out + 1] = tostring(k) .. "=" .. ser(v[k], depth + 1) end
	return "{" .. table.concat(out, ",") .. "}"
end

local base
local function rel() return Spring.GetGameFrame() - (base or Spring.GetGameFrame()) end

-- the call-ins any probe asks for
local callins = {}
for _, probe in ipairs(probes) do
	for name in pairs(probe.callins or {}) do callins[name] = true end
end
local function dispatch(name, ...)
	local answer
	for _, probe in ipairs(probes) do
		local f = probe.callins and probe.callins[name]
		if f then
			local ok, r = pcall(f, ...)
			Spring.Echo(PREFIX .. probe.name .. " callin " .. name .. " f" .. rel() .. " " .. ser({...}) .. (ok and "" or (" ERROR " .. tostring(r))))
			if ok and r ~= nil and answer == nil then answer = r end
		end
	end
	return answer
end
for name in pairs(callins) do
	gadget[name] = function(self, ...) return dispatch(name, ...) end
end

-- BAR's handler passes on only the call-ins of its list (UnitArrivedAtGoal,
-- UnitMoveFailed, the collisions and others are not in it, or commented out):
-- for those the harness is the engine's global call-in itself
function gadget:Initialize()
	for name in pairs(callins) do
		if type(_G[name]) ~= "function" then   -- (no rawget in a synced state)
			_G[name] = function(...) return dispatch(name, ...) end
			Script.UpdateCallIn(name)
		end
	end
end

function gadget:GameFrame(n)
	base = base or n
	local f = n - base
	for _, probe in ipairs(probes) do
		for i, step in ipairs(probe.steps or {}) do
			if step.frame == f then
				local ok, r = pcall(step.run)
				Spring.Echo(PREFIX .. probe.name .. " " .. i .. " f" .. f .. " " .. (ok and ser(r) or ("ERROR " .. tostring(r))))
			end
		end
	end
end
