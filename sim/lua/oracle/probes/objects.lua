-- Lane L (SIM-LUA) oracle probe: units, features and projectiles over the Sim
-- (api_objects.cpp, api_rotation.cpp). Run by barsim_lua_probe.lua in Recoil
-- and in the native host; each step's table is Echo'd and the two compared.
-- Angel Crossing; the probe's units stand around (3500, 5000), away from the
-- start positions.
local function pack(...) return { n = select("#", ...), ... } end
local U = {}
local F = {}

local function make(name, x, z, team, facing)
	return Spring.CreateUnit(UnitDefNames[name].id, x, Spring.GetGroundHeight(x, z), z, facing or 0, team or 0)
end

local function unitState(u)
	if not Spring.ValidUnitID(u) then return { valid = false } end
	return {
		pos = pack(Spring.GetUnitPosition(u)),
		dir = pack(Spring.GetUnitDirection(u)),
		heading = Spring.GetUnitHeading(u),
		health = pack(Spring.GetUnitHealth(u)),
		vectors = pack(Spring.GetUnitVectors(u)),
		mass = Spring.GetUnitMass(u),
		phys = Spring.GetUnitPhysicalState(u),
	}
end

return {
	name = "objects",
	steps = {
		{ frame = 8, run = function()
			U.pw = make("armpw", 3500, 5000)
			U.pw2 = make("armpw", 3530, 5000)
			U.ck = make("armck", 3560, 5040)
			U.lab = make("armlab", 3700, 5200)
			U.flash = make("armflash", 3460, 4960, 1)
			U.fig = make("armfig", 3400, 5100)
			local r = {}
			r.moveDef = { pack(Spring.GetUnitMoveDefID(U.pw)), pack(Spring.GetUnitMoveDefID(U.lab)), pack(Spring.GetUnitMoveDefID(U.fig)) }
			r.costs = { pack(Spring.GetUnitCosts(U.pw)), pack(Spring.GetUnitCostTable(U.ck)) }
			r.storage = pack(Spring.GetUnitStorage(U.ck))
			r.maxRange = { Spring.GetUnitMaxRange(U.pw), Spring.GetUnitMaxRange(U.ck) }
			r.buildee = { Spring.GetUnitBuildeeRadius(U.pw), Spring.GetUnitBuildeeRadius(U.lab) }
			r.mass = { Spring.GetUnitMass(U.pw), Spring.GetUnitMass(U.lab) }
			r.vectors = pack(Spring.GetUnitVectors(U.flash))
			r.ebr = { pack(Spring.GetUnitEffectiveBuildRange(U.ck)), pack(Spring.GetUnitEffectiveBuildRange(U.ck, UnitDefNames.armsolar.id)), pack(Spring.GetUnitEffectiveBuildRange(U.pw)) }
			r.bparams = { pack(Spring.GetUnitBuildParams(U.ck, "buildRange")), pack(Spring.GetUnitBuildParams(U.ck, "buildRange3D")), pack(Spring.GetUnitBuildParams(U.ck, "other")) }
			r.harvest = pack(Spring.GetUnitHarvestStorage(U.ck))
			r.flanking = { pack(Spring.GetUnitFlanking(U.pw)), pack(Spring.GetUnitFlanking(U.pw, "dir")), pack(Spring.GetUnitFlanking(U.pw, "minDamage")) }
			r.phys = { Spring.GetUnitPhysicalState(U.pw), Spring.GetUnitPhysicalState(U.lab), Spring.GetUnitPhysicalState(U.fig) }
			r.bugger = pack(Spring.GetFactoryBuggerOff(U.lab))
			r.counts = Spring.GetTeamUnitsCounts(0)
			r.sorted = Spring.GetTeamUnitsSorted(1)
			r.planes = Spring.GetUnitsInPlanes({ { 1, 0, 0, -3600 }, { -1, 0, 0, 3300 } })
			r.centroidA = pack(Spring.GetUnitArrayCentroid({ U.pw, U.pw2, U.ck }))
			r.centroidM = pack(Spring.GetUnitMapCentroid({ [U.pw] = true, [U.flash] = true }))
			r.nearAlly = { Spring.GetUnitNearestAlly(U.pw) == U.pw2, Spring.GetUnitNearestAlly(U.pw, 10) }
			r.sepF = pack(Spring.GetUnitFeatureSeparation(U.pw, -1))
			r.tooltip = Spring.GetUnitTooltip(U.ck)
			r.model = { Spring.GetModelRootPiece("objects3d/Units/armpw.s3o"), Spring.GetModelPieceList("objects3d/Units/armpw.s3o") }
			r.root = Spring.GetUnitRootPiece(U.pw)
			r.pieceInfo = Spring.GetUnitPieceInfo(U.pw, 1)
			r.pieceDir = pack(Spring.GetUnitPieceDirection(U.pw, 2))
			r.scriptPiece = { Spring.GetUnitScriptPiece(U.pw), Spring.GetUnitScriptPiece(U.pw, 0) }
			r.scriptNames = Spring.GetUnitScriptNames(U.pw)
			r.pieceVol = pack(Spring.GetUnitPieceCollisionVolumeData(U.pw, 1))
			r.closest = pack(Spring.ClosestBuildPos(0, UnitDefNames.armsolar.id, 3700, 0, 5200, 300, 2, 0))
			r.closestValid = pack(Spring.GetClosestValidPosition(UnitDefNames.armsolar.id, 1, 1, 1))
			return r
		end },
		{ frame = 9, run = function()
			local r = {}
			Spring.SetUnitCosts(U.pw, { buildTime = 123, metalCost = 0.5, energyCost = 77, other = 5 })
			r.costs = { pack(Spring.GetUnitCosts(U.pw)), pack(Spring.GetUnitCostTable(U.pw)) }
			Spring.SetUnitStorage(U.ck, "m", 250)
			Spring.SetUnitStorage(U.ck, { energy = 400 })
			r.storage = pack(Spring.GetUnitStorage(U.ck))
			r.teamStorage = pack(Spring.GetTeamResources(0, "metal"))
			Spring.SetUnitMaxHealth(U.pw2, 100)
			r.maxh = pack(Spring.GetUnitHealth(U.pw2))
			Spring.SetUnitHarvestStorage(U.ck, 1, 5, nil, 7)
			r.harvest = pack(Spring.GetUnitHarvestStorage(U.ck))
			Spring.SetUnitBuildParams(U.ck, "buildRange", 300)
			Spring.SetUnitBuildParams(U.ck, "buildRange3D", true)
			r.bparams = { Spring.GetUnitBuildParams(U.ck, "buildDistance"), Spring.GetUnitBuildParams(U.ck, "buildRange3D"), pack(Spring.GetUnitEffectiveBuildRange(U.ck, UnitDefNames.armsolar.id)) }
			Spring.SetUnitFlanking(U.pw, "mode", 2)
			Spring.SetUnitFlanking(U.pw, "dir", 0, 0, 2)
			Spring.SetUnitFlanking(U.pw, "minDamage", 0.5)
			Spring.SetUnitFlanking(U.pw, "maxDamage", 3)
			Spring.SetUnitFlanking(U.pw, "moveFactor", 0.2)
			r.flanking = pack(Spring.GetUnitFlanking(U.pw))
			Spring.SetUnitBuildeeRadius(U.lab, 77)
			r.buildee = Spring.GetUnitBuildeeRadius(U.lab)
			r.boSet = Spring.SetFactoryBuggerOff(U.lab, false, 12, 34, 1, false, false)
			r.bugger = pack(Spring.GetFactoryBuggerOff(U.lab))
			Spring.SetUnitUseAirLos(U.pw, true)
			Spring.SetUnitPosition(U.pw2, 3540, 5060)
			Spring.SetUnitPosition(U.flash, 3420, 30, 4980)
			Spring.SetUnitRotation(U.flash, 0.1, 1.2, -0.05)
			Spring.SetUnitHeadingAndUpDir(U.ck, 8000, 0, 1, 0.1)
			r.pw2 = unitState(U.pw2)
			r.flash = unitState(U.flash)
			r.ck = unitState(U.ck)
			Spring.SetUnitPhysicalStateBit(U.pw, 512)
			r.physBit = Spring.GetUnitPhysicalState(U.pw)
			Spring.SetUnitMoveGoal(U.pw, 3800, 0, 5000, 16)
			Spring.SetUnitMoveGoal(U.fig, 3000, 200, 5400, 32)
			Spring.ClearUnitGoal(U.fig)
			local ok, err = pcall(Spring.SetUnitLandGoal, U.pw, 1, 2, 3)
			r.landGoalErr = { ok, (err ~= nil) }
			Spring.SetUnitLandGoal(U.fig, 3300, 0, 5300, 20)
			F.wreck = Spring.CreateUnitWreck(U.pw2, 1, false)
			r.wreck = F.wreck ~= nil
			if F.wreck then
				r.wreckDef = FeatureDefs[Spring.GetFeatureDefID(F.wreck)].name
				r.wreckPos = pack(Spring.GetFeaturePosition(F.wreck))
				r.fAlly = Spring.GetFeatureAllyTeam(F.wreck)
				r.fMass = Spring.GetFeatureMass(F.wreck)
				r.fNoSel = Spring.GetFeatureNoSelect(F.wreck)
				r.fVol = pack(Spring.GetFeatureCollisionVolumeData(F.wreck))
				r.fRoot = Spring.GetFeatureRootPiece(F.wreck)
				r.fPieces = Spring.GetFeaturePieceList(F.wreck)
				r.fPiecePos = pack(Spring.GetFeaturePiecePosition(F.wreck, 1))
				r.fFire = { Spring.GetFeatureFireTime(F.wreck), Spring.GetFeatureSmokeTime(F.wreck) }
				Spring.TransferFeature(F.wreck, 1)
				r.fAlly2 = Spring.GetFeatureAllyTeam(F.wreck)
				Spring.SetFeatureMaxHealth(F.wreck, 50)
				r.fHealth = pack(Spring.GetFeatureHealth(F.wreck))
				Spring.SetFeatureMass(F.wreck, 1234)
				r.fMass2 = Spring.GetFeatureMass(F.wreck)
				Spring.SetFeatureSmokeTime(F.wreck, 2)
				r.fSmoke = Spring.GetFeatureSmokeTime(F.wreck)
				Spring.SetFeatureHeadingAndUpDir(F.wreck, 4096, 0, 1, 0)
				r.fHeading = Spring.GetFeatureHeading(F.wreck)
				F.wreck2 = Spring.CreateFeatureWreck(F.wreck, 1, false)
				r.wreck2 = F.wreck2 ~= nil
				local sep = Spring.GetFeatureSeparation(F.wreck, F.wreck)
				r.fSep = sep
			end
			return r
		end },
		{ frame = 20, run = function()
			local r = {}
			r.pw = unitState(U.pw)
			r.fig = unitState(U.fig)
			r.path = Spring.GetUnitEstimatedPath(U.pw) ~= nil
			r.inStance = pack(Spring.GetUnitInBuildStance(U.ck))
			r.power = pack(Spring.GetUnitCurrentBuildPower(U.ck))
			r.nano = pack(Spring.GetUnitNanoPieces(U.ck))
			r.lastAtt = pack(Spring.GetUnitLastAttacker(U.pw))
			r.lastPiece = pack(Spring.GetUnitLastAttackedPiece(U.pw))
			r.allProj = #Spring.GetAllProjectiles()
			if F.wreck and Spring.ValidFeatureID(F.wreck) then
				Spring.SetFeatureFireTime(F.wreck, 0.2)
				r.fFire = Spring.GetFeatureFireTime(F.wreck)
			end
			-- a factory's queue as GetFactoryCounts packs it
			Spring.GiveOrderToUnit(U.lab, -UnitDefNames.armpw.id, {}, {})
			Spring.GiveOrderToUnit(U.lab, -UnitDefNames.armpw.id, {}, {})
			Spring.GiveOrderToUnit(U.lab, -UnitDefNames.armrock.id, {}, {})
			Spring.GiveOrderToUnit(U.lab, -UnitDefNames.armpw.id, {}, { "shift" })
			r.fcounts = { Spring.GetFactoryCounts(U.lab), Spring.GetFactoryCounts(U.lab, 2), Spring.GetFactoryCounts(U.lab, -1, true) }
			r.cq = #(Spring.GetCommandQueue(U.ck, -1) or {})
			Spring.GiveOrderToUnit(U.ck, CMD.MOVE, { 3600, 0, 5100 }, {})
			Spring.GiveOrderToUnit(U.ck, CMD.MOVE, { 3650, 0, 5100 }, { "shift" })
			Spring.UnitFinishCommand(U.ck)
			r.cq2 = #(Spring.GetCommandQueue(U.ck, -1) or {})
			Spring.BuggerOff(3500, nil, 5000, 80, 0, true, true, U.pw, { UnitDefNames.armck.id })
			Spring.ForceUnitCollisionUpdate(U.pw)
			Spring.UnitWeaponFire(U.pw, 1)
			r.proj = #Spring.GetAllProjectiles()
			local projs = Spring.GetAllProjectiles(false, true)
			if projs[1] then
				r.pGrav = Spring.GetProjectileGravity(projs[1])
				r.pAlly = Spring.GetProjectileAllyTeamID(projs[1])
				Spring.SetProjectileIsIntercepted(projs[1], true)
				r.pInt = Spring.GetProjectileIsIntercepted(projs[1])
			end
			return r
		end },
		{ frame = 40, run = function()
			local r = {}
			r.pw = unitState(U.pw)
			r.pw2 = unitState(U.pw2)
			r.ck = unitState(U.ck)
			r.lab = pack(Spring.GetFactoryCounts(U.lab))
			r.fig = unitState(U.fig)
			r.power = pack(Spring.GetUnitCurrentBuildPower(U.lab))
			r.wreck = F.wreck and Spring.ValidFeatureID(F.wreck)
			r.wreck2 = F.wreck2 and Spring.ValidFeatureID(F.wreck2)
			for _, u in pairs(U) do if Spring.ValidUnitID(u) then Spring.DestroyUnit(u, false, true) end end
			return r
		end },
	},
}
