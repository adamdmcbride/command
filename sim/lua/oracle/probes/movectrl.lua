-- Lane L (SIM-LUA) oracle probe: Spring.MoveCtrl (LuaSyncedMoveCtrl). Run by the
-- probe harness in Recoil and in the native host; each step's table is Echo'd
-- and the two sides are compared. Angel Crossing (8192 x 8192 elmos); the units
-- stand away from the start positions, in the probe's own team 0.
local MC = Spring.MoveCtrl
local function pack(...) return { n = select("#", ...), ... } end
local function state(u)
	if not Spring.ValidUnitID(u) then return { valid = false } end
	return {
		pos = pack(Spring.GetUnitPosition(u)),
		vel = pack(Spring.GetUnitVelocity(u)),
		dir = pack(Spring.GetUnitDirection(u)),
		heading = Spring.GetUnitHeading(u),
		rot = Spring.GetUnitRotation and pack(Spring.GetUnitRotation(u)) or nil,
		enabled = MC.IsEnabled(u),
		tag = MC.GetTag(u),
	}
end

local U = {}   -- the probe's units by role
local notified = {}

local function make(name, x, z)
	local def = UnitDefNames[name]
	local y = Spring.GetGroundHeight(x, z)
	return Spring.CreateUnit(def.id, x, y, z, 0, 0)
end

return {
	name = "movectrl",
	-- (a gadget call-in the harness forwards to: MoveCtrlNotify)
	callins = {
		MoveCtrlNotify = function(unitID, unitDefID, unitTeam, data)
			notified[#notified + 1] = { frame = Spring.GetGameFrame(), role = U.byId and U.byId[unitID], data = data }
			return U.byId and U.byId[unitID] == "limits"   -- disables MoveCtrl for the limits unit only
		end,
	},
	steps = {
		{ frame = 10, run = function()
			U.fall = make("armpw", 2400, 2400)        -- gravity, drag, track ground + stop
			U.wind = make("armpw", 2500, 2400)        -- wind factor, extrapolate off later
			U.rel = make("corak", 2600, 2400)         -- relative velocity, rotation velocity, heading
			U.limits = make("armflash", 2700, 2400)   -- limits, limits stop, track limits (notify)
			U.slope = make("armflash", 2800, 2400)    -- track slope, physics, rotation
			U.data = make("armpw", 2900, 2400)        -- SetGroundMoveTypeData, SetMoveDef (no MoveCtrl)
			U.byId = {}
			for k, v in pairs(U) do if type(v) == "number" then U.byId[v] = k end end
			local r = { ids = {} }
			for k, v in pairs(U) do if type(v) == "number" then r.ids[k] = (v ~= nil) end end
			-- not under MoveCtrl: the Set* answer nothing, GetTag nothing
			r.tagOff = pack(MC.GetTag(U.fall))
			r.setTagOff = pack(MC.SetTag(U.fall, 5))
			for _, k in ipairs({ "fall", "wind", "rel", "limits", "slope" }) do MC.Enable(U[k]) end
			r.tagOn = pack(MC.GetTag(U.fall))
			MC.SetTag(U.fall, 42)
			r.tagSet = MC.GetTag(U.fall)
			r.rotOffset = pack(MC.SetRotationOffset(U.fall, 1, 2, 3))
			r.shotStop = pack(MC.SetShotStop(U.fall, true))
			r.slopeStop = pack(MC.SetSlopeStop(U.fall, true))
			r.progressBad = pack(pcall(MC.SetProgressState, U.fall, 7))
			r.progressStr = pack(pcall(MC.SetProgressState, U.fall, "active"))
			r.progressStrBad = pack(pcall(MC.SetProgressState, U.fall, "walking"))

			-- falls under 0.5 gravity with drag, stops on the ground 10 elmos up
			local x, y, z = Spring.GetUnitPosition(U.fall)
			MC.SetPosition(U.fall, x, y + 200, z)
			MC.SetGravity(U.fall, 0.5)
			MC.SetDrag(U.fall, 0.02)
			MC.SetVelocity(U.fall, 0.3, 0, 0)
			MC.SetTrackGround(U.fall, true)
			MC.SetGroundOffset(U.fall, 10)
			MC.SetCollideStop(U.fall, true)

			MC.SetWindFactor(U.wind, 1.0)
			MC.SetVelocity(U.wind, 0, 0, 0.5)

			MC.SetRelativeVelocity(U.rel, 1, 0.2, 2)
			MC.SetRotationVelocity(U.rel, 0, 0.05, 0)
			MC.SetHeading(U.rel, 8000)

			x, y, z = Spring.GetUnitPosition(U.limits)
			MC.SetLimits(U.limits, x - 1000, y - 100, z - 1000, x + 30, y + 500, z + 1000)
			MC.SetLimitsStop(U.limits, true)
			MC.SetTrackLimits(U.limits, true)
			MC.SetVelocity(U.limits, 2, 0, 0)

			x, y, z = Spring.GetUnitPosition(U.slope)
			MC.SetPhysics(U.slope, x, y + 5, z, 0, 0, 1, 0.1, 0.7, -0.2)
			MC.SetTrackSlope(U.slope, true)
			MC.SetTrackGround(U.slope, true)
			MC.SetNoBlocking(U.slope, true)

			r.state = {}
			for _, k in ipairs({ "fall", "wind", "rel", "limits", "slope" }) do r.state[k] = state(U[k]) end
			return r
		end },
		{ frame = 11, run = function()
			local r = {}
			for _, k in ipairs({ "fall", "wind", "rel", "limits", "slope" }) do r[k] = state(U[k]) end
			return r
		end },
		{ frame = 25, run = function()
			local r = {}
			for _, k in ipairs({ "fall", "wind", "rel", "limits", "slope" }) do r[k] = state(U[k]) end
			r.notified = notified
			MC.SetExtrapolate(U.wind, false)
			MC.SetRotation(U.rel, 0, 1.5, 0)
			MC.SetNoBlocking(U.slope, false)
			return r
		end },
		{ frame = 60, run = function()
			local r = {}
			for _, k in ipairs({ "fall", "wind", "rel", "limits", "slope" }) do r[k] = state(U[k]) end
			r.notified = notified
			-- ground move type data on a unit not under MoveCtrl
			r.dataTable = pack(MC.SetGroundMoveTypeData(U.data, { maxSpeed = 30, turnRate = 200, accRate = 0.5, atGoal = true, myGravity = 1, nonsense = 3 }))
			r.dataKey = pack(MC.SetGroundMoveTypeData(U.data, "maxReverseSpeed", 15))
			r.dataBad = pack(pcall(MC.SetGroundMoveTypeData, U.fall, "maxSpeed", 10))
			r.moveDefNum = pack(MC.SetMoveDef(U.data, 3))
			r.moveDefName = pack(MC.SetMoveDef(U.data, "nonexistent_movedef"))
			Spring.GiveOrderToUnit(U.data, CMD.MOVE, { 3400, 0, 2400 }, 0)
			MC.Disable(U.fall)
			r.fallAfterDisable = { enabled = MC.IsEnabled(U.fall), tag = pack(MC.GetTag(U.fall)) }
			MC.Enable(U.fall)
			r.fallReEnabled = { tag = MC.GetTag(U.fall) }
			return r
		end },
		{ frame = 120, run = function()
			local r = {}
			for _, k in ipairs({ "fall", "wind", "rel", "limits", "slope", "data" }) do r[k] = state(U[k]) end
			r.notified = notified
			return r
		end },
	},
}
