-- Lane L (SIM-LUA) oracle probe: players, teams, cheats and the host-kept
-- object data (api_game.cpp). Run by barsim_lua_probe.lua in Recoil and in the
-- native host; each step's table is Echo'd and the two sides compared.
local function pack(...) return { n = select("#", ...), ... } end
local U = {}

return {
	name = "game",
	steps = {
		{ frame = 3, run = function()
			local r = {}
			-- (the recorder's own /cheat and /godmode set these in Recoil: not compared)
			r.helpers = Spring.AreHelperAIsEnabled()
			r.fixedAllies = Spring.FixedAllies()
			r.globalLosNone = pack(Spring.GetGlobalLos())
			r.globalLos0 = pack(Spring.GetGlobalLos(0))
			r.globalLos9 = pack(Spring.GetGlobalLos(9))
			r.mapStarts = Spring.GetMapStartPositions()
			r.allyInfo0 = Spring.GetAllyTeamInfo(0)
			r.allyInfo9 = pack(Spring.GetAllyTeamInfo(9))
			r.controlled = pack(Spring.GetPlayerControlledUnit(0))
			r.ceg = { Spring.GetCEGID("barsim_probe_a"), Spring.GetCEGID("barsim_probe_b"), Spring.GetCEGID("barsim_probe_a") }
			r.travel = pack(Spring.GetUnitTravel(1))
			r.fuel = pack(Spring.GetUnitFuel(1))
			r.allied01 = Spring.AreTeamsAllied(0, 1)
			return r
		end },
		{ frame = 4, run = function()
			local r = {}
			local prevCheat = Spring.IsCheatingEnabled()
			local _, prevAllies, prevEnemies = Spring.IsGodModeEnabled()
			Spring.SetCheatingEnabled(true)
			r.cheat1 = Spring.IsCheatingEnabled()
			Spring.SetGodMode(true)
			r.god1 = pack(Spring.IsGodModeEnabled())
			Spring.SetGodMode(nil, true)
			r.god2 = pack(Spring.IsGodModeEnabled())
			Spring.SetGodMode(false, false)
			r.god3 = pack(Spring.IsGodModeEnabled())
			Spring.SetCheatingEnabled(false)
			r.cheat2 = Spring.IsCheatingEnabled()
			Spring.SetCheatingEnabled(prevCheat)
			Spring.SetGodMode(prevAllies, prevEnemies)
			Spring.SetPlayerRulesParam(0, "probe_num", 3.25)
			Spring.SetPlayerRulesParam(0, "probe_str", "abc")
			r.prp = { Spring.GetPlayerRulesParam(0, "probe_num"), Spring.GetPlayerRulesParam(0, "probe_str"), Spring.GetPlayerRulesParam(0, "none") }
			r.prps = Spring.GetPlayerRulesParams(0)
			r.prpBad = pack(Spring.GetPlayerRulesParam(7, "probe_num"))
			r.ready = { Spring.SetPlayerReadyState(0, true), Spring.SetPlayerReadyState(9, true) }
			r.startpos = { Spring.SetTeamStartPosition(1, 7000.7, 55, 7100.2), Spring.SetTeamStartPosition(99, 1, 2, 3) }
			r.startpos1 = pack(Spring.GetTeamStartPosition(1))
			Spring.SetAlly(0, 1, true)
			r.allied01b = { Spring.AreTeamsAllied(0, 1), Spring.AreTeamsAllied(1, 0) }
			Spring.SetAlly(0, 1, false)
			r.allied01c = Spring.AreTeamsAllied(0, 1)
			Spring.SetNoPause(false)
			return r
		end },
		{ frame = 6, run = function()
			local r = {}
			U.a = Spring.CreateUnit(UnitDefNames.armpw.id, 3000, Spring.GetGroundHeight(3000, 3000), 3000, 0, 0)
			U.c = Spring.CreateUnit(UnitDefNames.corcom.id, 3100, Spring.GetGroundHeight(3100, 3000), 3000, 0, 1)
			r.tip0 = Spring.GetUnitTooltip(U.a)
			r.tipCom = Spring.GetUnitTooltip(U.c)
			Spring.SetUnitTooltip(U.a, "probe tooltip")
			r.tip1 = Spring.GetUnitTooltip(U.a)
			return r
		end },
		{ frame = 7, run = function()
			Spring.DestroyUnit(U.a, false, true)
			Spring.DestroyUnit(U.c, false, true)
			return { done = true }
		end },
	},
}
