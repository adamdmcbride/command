-- Lane L (SIM-LUA) oracle probe: the synced terrain API. Run by the probe
-- harness in Recoil and in the native host; each step's table is Echo'd and the
-- two sides are compared. Angel Crossing (1024 x 1024 squares, 8192 elmos).
local function H(x, z) return Spring.GetGroundHeight(x, z) end
local function O(x, z) return Spring.GetGroundOrigHeight(x, z) end
local function M(x, z) return Spring.GetSmoothMeshHeight(x, z) end
local function heights(f, pts)
	local t = {}
	for i = 1, #pts do t[i] = f(pts[i][1], pts[i][2]) end
	return t
end
local function pack(...) return { n = select("#", ...), ... } end

-- areas away from the start positions
local A = { {2048, 2048}, {2056, 2060}, {2100, 2100}, {2175, 2190} }      -- LevelHeightMap
local B = { {6000, 2000}, {6010, 2010}, {6100, 2100} }                    -- AdjustHeightMap, Revert
local C = { {2000, 6000}, {2010, 6010}, {2064, 6064} }                    -- SetHeightMapFunc
local D = { {6000, 6000}, {6008, 6008}, {6100, 6100} }                    -- original heightmap
local E = { {4096, 1200}, {4128, 1232}, {4200, 1300} }                    -- smooth mesh

local unitDefID = UnitDefNames and UnitDefNames["armsolar"] and UnitDefNames["armsolar"].id

return {
	name = "terrain",
	steps = {
		{ frame = 5, run = function()
			local r = {}
			r.before = { A = heights(H, A), B = heights(H, B), C = heights(H, C), D = heights(O, D), E = heights(M, E) }
			r.tt0 = pack(Spring.GetTerrainTypeData(0))
			r.tt1 = pack(Spring.GetTerrainTypeData(1))
			r.ttBad = pack(Spring.GetTerrainTypeData(300))
			r.tidal = Spring.GetTidal()
			r.wind = pack(Spring.GetWind())
			r.grass = Spring.GetGrass(2048, 2048)
			r.rayDown = pack(Spring.TraceRayGroundInDirection(2048, 1000, 2048, 0, -1, 0))
			r.raySlant = pack(Spring.TraceRayGroundInDirection(100, 800, 100, 1, -0.3, 0.7, 5000, false))
			r.rayBetween = pack(Spring.TraceRayGroundBetweenPositions(1000, 600, 1000, 3000, -100, 3000))
			r.rayBetweenNoWater = pack(Spring.TraceRayGroundBetweenPositions(1000, 600, 1000, 3000, -100, 3000, false))
			r.rayMiss = pack(Spring.TraceRayGroundInDirection(4000, 1000, 4000, 0, 1, 0))
			return r
		end },
		{ frame = 10, run = function()
			local r = {}
			Spring.LevelHeightMap(2040, 2040, 2200, 2200, 150)
			Spring.LevelHeightMap(2300, 2300, 175)                  -- one corner: no RecalcArea in Recoil
			Spring.AdjustHeightMap(5990, 1990, 6110, 2110, 37.5)
			r.amount = Spring.SetHeightMapFunc(function()
				local s = 0
				for x = 1990, 2080, 8 do
					for z = 5990, 2080 + 3990, 8 do
						s = s + (Spring.AddHeightMap(x, z, 3) or 0)
					end
				end
				Spring.SetHeightMap(2000, 6000, 222)
				Spring.SetHeightMap(2008, 6008, 300, 0.25)
				Spring.SetHeightMap(-50, 6000, 1)                       -- off the map: nothing
				return s
			end)
			r.errNotInFunc = select(2, pcall(Spring.AddHeightMap, 100, 100, 1))
			r.errArgs = select(2, pcall(Spring.LevelHeightMap, 1, 2))
			r.after = { A = heights(H, A), B = heights(H, B), C = heights(H, C), single = H(2300, 2300) }
			r.orig = { A = heights(O, A), B = heights(O, B) }
			r.normal = pack(Spring.GetGroundNormal(2100, 2100))
			r.info = pack(Spring.GetGroundInfo(2100, 2100))
			return r
		end },
		{ frame = 11, run = function()
			local r = {}
			Spring.LevelOriginalHeightMap(5990, 5990, 6110, 6110, 80)
			Spring.AdjustOriginalHeightMap(5990, 5990, 6050, 6050, -5)
			r.origAmount = Spring.SetOriginalHeightMapFunc(function()
				Spring.AddOriginalHeightMap(6000, 6000, 2.5)
				Spring.SetOriginalHeightMap(6008, 6008, 10, 0.5)
			end)
			r.orig = heights(O, D)
			r.cur = heights(H, D)
			Spring.RevertHeightMap(5990, 5990, 6110, 6110, 1)        -- to the edited original
			r.revertedToOrig = heights(H, D)
			Spring.RevertOriginalHeightMap(5990, 5990, 6050, 6050, 0.5)
			r.origHalfBack = heights(O, D)
			Spring.RevertHeightMap(5990, 1990, 6110, 2110, 0.5)       -- B halfway back
			r.Bhalf = heights(H, B)
			return r
		end },
		{ frame = 12, run = function()
			local r = {}
			r.meshBefore = heights(M, E)
			Spring.LevelSmoothMesh(4080, 1180, 4220, 1320, 333)
			r.meshLevel = heights(M, E)
			Spring.AdjustSmoothMesh(4080, 1180, 4150, 1250, -10)
			r.meshAdjust = heights(M, E)
			r.meshAmount = Spring.SetSmoothMeshFunc(function()
				Spring.AddSmoothMesh(4096, 1200, 4)
				Spring.SetSmoothMesh(4128, 1232, 100, 0.5)
				Spring.SetSmoothMesh(4200, 1300, 50)
			end)
			r.meshFunc = heights(M, E)
			Spring.RevertSmoothMesh(4080, 1180, 4220, 1320, 0.25)
			r.meshRevert = heights(M, E)
			return r
		end },
		{ frame = 13, run = function()
			local r = {}
			r.oldType = Spring.SetMapSquareTerrainType(2100, 2100, 3)
			r.oldType2 = Spring.SetMapSquareTerrainType(2100, 2100, 999)   -- clamped to 255
			r.infoAfter = pack(Spring.GetGroundInfo(2100, 2100))
			r.errRange = select(2, pcall(Spring.SetMapSquareTerrainType, -8, 0, 1))
			r.set = Spring.SetTerrainTypeData(3, 0.5, 0.6, 0.7, 0.8, 2.0, false, "probe")
			r.setBad = Spring.SetTerrainTypeData(256, 1)
			r.tt3 = pack(Spring.GetTerrainTypeData(3))
			Spring.SetTidal(17.5)
			r.tidal = Spring.GetTidal()
			Spring.SetTidal()
			r.tidalKept = Spring.GetTidal()
			Spring.SetWind(3, 9)
			r.wind = pack(Spring.GetWind())
			Spring.SetWind()
			r.windKept = pack(Spring.GetWind())
			Spring.AddGrass(2048, 2048, 3)
			r.grass = Spring.GetGrass(2048, 2048)
			Spring.RemoveGrass(2048, 2048)
			r.grass2 = Spring.GetGrass(2048, 2048)
			-- building mask: tile (x, z) in 16-elmo squares
			if unitDefID then r.buildBefore = Spring.TestBuildOrder(unitDefID, 3208, 0, 3208, 0) end
			Spring.SetSquareBuildingMask(200, 200, 0)
			r.errMask = select(2, pcall(Spring.SetSquareBuildingMask, 10000, 0, 1))
			r.errMaskVal = select(2, pcall(Spring.SetSquareBuildingMask, 1, 1, 70000))
			if unitDefID then
				r.buildMasked = Spring.TestBuildOrder(unitDefID, 3208, 0, 3208, 0)
				r.buildOpen = Spring.TestBuildOrder(unitDefID, 3400, 0, 3400, 0)
				Spring.SetSquareBuildingMask(200, 200, 3)
				r.buildMask3 = Spring.TestBuildOrder(unitDefID, 3208, 0, 3208, 0)
			end
			return r
		end },
		{ frame = 50, run = function()
			-- after the smooth mesh's queued update (a second later) and features settling
			local r = {}
			r.A = heights(H, A)
			r.C = heights(H, C)
			r.meshA = heights(M, A)
			r.meshE = heights(M, E)
			r.wind = pack(Spring.GetWind())
			local fs = Spring.GetFeaturesInRectangle(1990, 1990, 2210, 2210)
			local fy = {}
			for i = 1, #fs do
				local x, y, z = Spring.GetFeaturePosition(fs[i])
				fy[i] = y
			end
			table.sort(fy)
			r.features = fy
			Spring.RebuildSmoothMesh()
			r.meshRebuilt = heights(M, E)
			return r
		end },
	},
}
