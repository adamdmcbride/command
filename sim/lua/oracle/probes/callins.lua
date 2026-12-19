-- Lane L (SIM-LUA) oracle probe: the synced call-ins the Sim makes for Lua
-- (UnitArrivedAtGoal, UnitMoveFailed, UnitUnitCollision, UnitFeatureCollision,
-- UnitConstructionDecayed). The harness Echo's every call; the steps say what
-- was seen when. Angel Crossing, around (5000, 3000).
local U = {}
local seen = {}
local function note(name, a, b)
	local role
	for k, v in pairs(U) do if v == a then role = k end end
	seen[#seen + 1] = name .. ":" .. tostring(role) .. ":" .. tostring(b ~= nil)
end
local function make(name, x, z, team, build)
	return Spring.CreateUnit(UnitDefNames[name].id, x, Spring.GetGroundHeight(x, z), z, 0, team or 0, build or false)
end

return {
	name = "callins",
	callins = {
		UnitArrivedAtGoal = function(unitID) note("arrived", unitID) end,
		UnitMoveFailed = function(unitID) note("failed", unitID) end,
		UnitUnitCollision = function(a, b) note("uucoll", a, b) end,
		UnitFeatureCollision = function(a, f) note("ufcoll", a, f) end,
		UnitConstructionDecayed = function(unitID, unitDefID, team, since, period, part) note("decayed", unitID, part) end,
		UnitReverseBuilt = function(unitID) note("reverse", unitID) end,
		UnitHarvestStorageFull = function(unitID) note("harvestfull", unitID) end,
	},
	steps = {
		{ frame = 12, run = function()
			Script.SetWatchUnit(UnitDefNames.armpw.id, true)
			Script.SetWatchFeature(1, true)
			U.a = make("armpw", 5000, 3000)
			U.b = make("armpw", 5200, 3000)
			U.c = make("armpw", 5100, 3300)
			U.frame = make("armsolar", 5100, 2700, 0, true)
			Spring.GiveOrderToUnit(U.a, CMD.MOVE, { 5200, 0, 3000 }, {})
			Spring.GiveOrderToUnit(U.b, CMD.MOVE, { 5000, 0, 3000 }, {})
			-- a goal in the sea or off a cliff fails for a bot (moves somewhere it cannot)
			Spring.GiveOrderToUnit(U.c, CMD.MOVE, { 5100, 0, 3400 }, {})
			return { watch = Script.GetWatchUnit(UnitDefNames.armpw.id), made = (U.a ~= nil and U.b ~= nil and U.frame ~= nil) }
		end },
		{ frame = 120, run = function()
			local r = { seen = seen }
			seen = {}
			return r
		end },
		{ frame = 400, run = function()
			local r = { seen = seen, frameAlive = Spring.ValidUnitID(U.frame) }
			if r.frameAlive then r.frameHealth = { Spring.GetUnitHealth(U.frame) } end
			seen = {}
			Script.SetWatchUnit(UnitDefNames.armpw.id, false)
			Script.SetWatchFeature(1, false)
			for _, u in pairs(U) do if Spring.ValidUnitID(u) then Spring.DestroyUnit(u, false, true) end end
			return r
		end },
	},
}
