-- Lane L oracle probe: Spring.TestMoveOrder as BAR's STAI asks it (maphst.lua
-- moveLayerTest: testTerrain, not testObjects, centerOnly) for its six example
-- units at the centre of each of its 32 x 32 grid cells (256 elmos) on Angel
-- Crossing, and at the site where STAI chose a vehicle plant in a network match
-- (labshst.lua:327). A row of 0/1 per unit and grid row, compared step by step.
local EXAMPLES = { "armcv", "armck", "armbeaver", "armch", "armcs", "armacsub" }

local function row(defID, z)
	local t = {}
	for x = 1, 32 do
		local px, pz = (x - 0.5) * 256, (z - 0.5) * 256
		t[x] = Spring.TestMoveOrder(defID, px, Spring.GetGroundHeight(px, pz), pz, nil, nil, nil, true, false, true) and 1 or 0
	end
	return table.concat(t)
end

local steps = {}
for i, name in ipairs(EXAMPLES) do
	steps[#steps + 1] = { frame = 5 + i, run = function()
		local def = UnitDefNames and UnitDefNames[name] and UnitDefNames[name].id
		if not def then return { unit = name, missing = true } end
		local rows = {}
		for z = 1, 32 do rows[z] = row(def, z) end
		return { unit = name, rows = rows }
	end }
end
steps[#steps + 1] = { frame = 20, run = function()
	local cv = UnitDefNames["armcv"].id
	local r = {}
	for _, p in ipairs({ {4480, 1664}, {4464, 1600}, {4472, 1632}, {4488, 1696} }) do
		local y = Spring.GetGroundHeight(p[1], p[2])
		local nx, ny, nz, slope = Spring.GetGroundNormal(p[1], p[2])
		r[#r + 1] = string.format("%d,%d h=%.3f slope=%.4f move=%s", p[1], p[2], y, slope or -1,
			tostring(Spring.TestMoveOrder(cv, p[1], y, p[2], nil, nil, nil, true, false, true)))
	end
	return r
end }

return { name = "stai_move", steps = steps }
