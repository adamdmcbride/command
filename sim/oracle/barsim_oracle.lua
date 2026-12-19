-- BarSim oracle widget. Runs inside real Recoil + BAR (headless) and writes
-- reference data for the native simulation in sim/:
--
--   mode "export": unit and move definitions (barsim.defs.v1), the map's
--                  corner heights, terrain types and feature positions.
--   mode "trace":  spawns a scenario's units, issues its orders and records a
--                  per-frame trace (barsim.trace.v1).
--
-- Installed and configured by sim/oracle/run_oracle.py; not part of the game.
-- Everything is read-only except cheat-spawning the scenario's own units.

function widget:GetInfo()
	return {
		name = "BarSim Oracle",
		desc = "Exports definitions, terrain and movement traces for the native simulation",
		author = "barsim",
		license = "GPL v2 or later",
		layer = 0,
		enabled = true,
	}
end

local MODE = Spring.GetConfigString("BarSimOracleMode", "")
local OUT = "barsim_out/"
local SQ = 8

local function log(text)
	Spring.Echo("[barsim-oracle] " .. text)
end

-- ---- minimal JSON encoder -------------------------------------------------

local function jsonString(s)
	s = s:gsub('[%c"\\]', function(c)
		if c == '"' then return '\\"' end
		if c == "\\" then return "\\\\" end
		if c == "\n" then return "\\n" end
		if c == "\t" then return "\\t" end
		return string.format("\\u%04x", c:byte())
	end)
	return '"' .. s .. '"'
end

local function jsonNumber(n)
	if n ~= n or n == math.huge or n == -math.huge then return "null" end
	if n == math.floor(n) and math.abs(n) < 1e15 then return string.format("%d", n) end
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

local function encode(v, depth)
	depth = depth or 0
	local tv = type(v)
	if tv == "nil" then return "null" end
	if tv == "boolean" then return v and "true" or "false" end
	if tv == "number" then return jsonNumber(v) end
	if tv == "string" then return jsonString(v) end
	if tv ~= "table" or depth > 12 then return "null" end
	local parts = {}
	if isArray(v) then
		for i = 1, #v do parts[i] = encode(v[i], depth + 1) end
		return "[" .. table.concat(parts, ",") .. "]"
	end
	local keys = {}
	for k in pairs(v) do keys[#keys + 1] = tostring(k) end
	table.sort(keys)
	for _, k in ipairs(keys) do
		local value = v[k]
		if value == nil then value = v[tonumber(k)] end
		parts[#parts + 1] = jsonString(k) .. ":" .. encode(value, depth + 1)
	end
	return "{" .. table.concat(parts, ",") .. "}"
end

local function writeFile(name, contents, mode)
	local f, err = io.open(OUT .. name, mode or "wb")
	if not f then
		log("cannot write " .. name .. ": " .. tostring(err))
		return false
	end
	f:write(contents)
	f:close()
	return true
end

-- ---- definitions ----------------------------------------------------------

-- Feature crush resistance is not exposed on the engine's FeatureDefs table
-- (it defaults to the feature's mass). Raw values, by lower-case feature name.
local rawFeatureCrush = {}

local function scanFeatureFiles(dir)
	for _, file in ipairs(VFS.DirList(dir, "*.lua") or {}) do
		local okFile, defsInFile = pcall(VFS.Include, file)
		if okFile and type(defsInFile) == "table" then
			for name, def in pairs(defsInFile) do
				if type(name) == "string" and type(def) == "table" then
					for k, v in pairs(def) do
						if type(k) == "string" and string.lower(k) == "crushresistance" then
							rawFeatureCrush[string.lower(name)] = tonumber(v)
						end
					end
				end
			end
		end
	end
	for _, sub in ipairs(VFS.SubDirs(dir) or {}) do scanFeatureFiles(sub) end
end

-- Weapon tags read from BAR's unit files (see exportCombatDefs), by the
-- engine's weapon definition name: unit name .. "_" .. key in "weapondefs".
local rawWeaponFields = {}
local rawWeaponWanted = {firetolerance = true, tolerance = true, avoidground = true, allownonblockingaim = true,
	fixedlauncher = true, submissile = true, firesubmersed = true, ownerexpaccweight = true, metalpershot = true,
	energypershot = true, avoidcloaked = true, collidecloaked = true, minbarrelangle = true, falloffrate = true}

local function scalarFields(def)
	local out = {}
	for k, v in def:pairs() do
		local tv = type(v)
		if tv == "number" then
			-- (the JSON writer has no word for infinity)
			if v == math.huge then v = 1e30 elseif v == -math.huge then v = -1e30 elseif v ~= v then v = 0 end
			out[tostring(k)] = v
		elseif tv == "boolean" or tv == "string" then
			out[tostring(k)] = v
		end
	end
	return out
end

local function categoryNames(set)
	local names = {}
	if type(set) == "table" then
		for name, on in pairs(set) do
			if on and type(name) == "string" then names[#names + 1] = name end
		end
	end
	table.sort(names)
	return names
end

-- Everything combat needs, as the engine resolved it: armor classes, every
-- weapon definition (all scalar fields WeaponDefs exposes, the damage per
-- armor class, and the few tags only BAR's files show), and per unit
-- definition its weapon mounts, armor class, categories, hit volume, model
-- midpoint, death explosions and corpse. Written to combat_defs.json.
local function exportCombatDefs()
	local armorTypes = {}
	for index = 0, #Game.armorTypes do
		armorTypes[index + 1] = Game.armorTypes[index]
	end

	local weaponDefs = {}
	for id = 0, #WeaponDefs do
		local wd = WeaponDefs[id]
		if wd then
			local entry = scalarFields(wd)
			local damages = {}
			for index = 0, #Game.armorTypes do damages[index + 1] = wd.damages[index] or 0 end
			entry.damages = damages
			entry.impulseFactor = wd.damages.impulseFactor
			entry.impulseBoost = wd.damages.impulseBoost
			entry.craterMult = wd.damages.craterMult
			entry.craterBoost = wd.damages.craterBoost
			entry.paralyzeDamageTime = wd.damages.paralyzeDamageTime
			entry.onlyTargetCategories = categoryNames(wd.onlyTargetCategories)
			entry.customParamKeys = nil
			-- BAR's customParams its weapon gadgets read (unit_preaim)
			if type(wd.customParams) == "table" then
				entry.cp_preaim_range = tonumber(wd.customParams.preaim_range)
				if wd.customParams.exclude_preaim then entry.cp_exclude_preaim = true end
			end
			local raw = rawWeaponFields[string.lower(wd.name)]
			if raw then
				entry.rawFileFound = true
				for k, v in pairs(raw) do
					local tv = type(v)
					if tv == "number" or tv == "boolean" or tv == "string" then entry["raw_" .. k] = v end
				end
			end
			weaponDefs[#weaponDefs + 1] = entry
		end
	end

	local function volume(cv)
		if type(cv) ~= "table" then return nil end
		local out = {}
		for k, v in pairs(cv) do
			local tv = type(v)
			if tv == "number" or tv == "boolean" or tv == "string" then out[tostring(k)] = v end
		end
		return out
	end
	local function model(m)
		if type(m) ~= "table" then return nil end
		local out = {}
		for _, k in ipairs({"minx", "miny", "minz", "maxx", "maxy", "maxz", "midx", "midy", "midz"}) do out[k] = m[k] end
		return out
	end

	local units = {}
	for id, ud in pairs(UnitDefs) do
		local weapons = {}
		for i, w in ipairs(ud.weapons or {}) do
			local wd = WeaponDefs[w.weaponDef]
			weapons[i] = {
				def = wd and wd.name or "", slavedTo = w.slavedTo, maxAngleDif = w.maxAngleDif,
				mainDirX = w.mainDirX, mainDirY = w.mainDirY, mainDirZ = w.mainDirZ,
				badTargets = categoryNames(w.badTargets), onlyTargets = categoryNames(w.onlyTargets),
			}
		end
		units[#units + 1] = {
			id = id, name = ud.name, weapons = weapons,
			armorType = ud.armorType, armoredMultiple = ud.armoredMultiple,
			modCategories = categoryNames(ud.modCategories), noChaseCategories = categoryNames(ud.noChaseCategories),
			canAttack = ud.canAttack, canFight = ud.canFight, canManualFire = ud.canManualFire, canDGun = ud.canDGun,
			canKamikaze = ud.canKamikaze, kamikazeDist = ud.kamikazeDist, kamikazeUseLOS = ud.kamikazeUseLOS, canAttackWater = ud.canAttackWater,
			strafeToAttack = ud.strafeToAttack, stopToAttack = ud.stopToAttack, hideDamage = ud.hideDamage,
			highTrajectoryType = ud.highTrajectoryType, maxWeaponRange = ud.maxWeaponRange, maxRange = ud.maxRange,
			selfDCountdown = ud.selfDCountdown, canSelfDestruct = ud.canSelfDestruct, selfDExplosion = ud.selfDExplosion, deathExplosion = ud.deathExplosion,
			corpse = ud.corpse or ud.wreckName, autoHeal = ud.autoHeal, idleAutoHeal = ud.idleAutoHeal, idleTime = ud.idleTime,
			capturable = ud.capturable, repairable = ud.repairable, mass = ud.mass, health = ud.health,
			seismicSignature = ud.seismicSignature, collide = ud.collide, losHeight = ud.losHeight,
			radius = ud.radius, height = ud.height, upright = ud.upright,
			flankingBonusMode = ud.flankingBonusMode, flankingBonusMax = ud.flankingBonusMax, flankingBonusMin = ud.flankingBonusMin,
			flankingBonusDirX = ud.flankingBonusDirX, flankingBonusDirY = ud.flankingBonusDirY, flankingBonusDirZ = ud.flankingBonusDirZ,
			flankingBonusMobilityAdd = ud.flankingBonusMobilityAdd,
			minCollisionSpeed = ud.minCollisionSpeed, power = ud.power, isCommander = ud.isCommander,
			canCloak = ud.canCloak, stealth = ud.stealth, decloakDistance = ud.decloakDistance,
			collisionVolume = volume(ud.collisionVolume), model = model(ud.model),
			-- BAR's own marks that gadgets go by
			objectify = (ud.customParams and ud.customParams.objectify) and true or false,
			metalCost = ud.metalCost,
			-- flares (SIM-WEAP): UnitDef::canDropFlare and the rest
			canDropFlare = ud.canDropFlare, flareReloadTime = ud.flareReloadTime, flareDelay = ud.flareDelay,
			flareEfficiency = ud.flareEfficiency, flareDropVectorX = ud.flareDropVectorX, flareDropVectorY = ud.flareDropVectorY,
			flareDropVectorZ = ud.flareDropVectorZ, flareTime = ud.flareTime, flareSalvoSize = ud.flareSalvoSize,
			flareSalvoDelay = ud.flareSalvoDelay,
		}
	end
	table.sort(units, function(a, b) return a.id < b.id end)

	-- unit tags the engine does not expose: read from BAR's unit files
	local rawUnit = {}
	local wantedUnit = {usepiececollisionvolumes = true, holdsteady = true, decloakonfire = true, firestate = true,
		movestate = true, nochasecategory = true, category = true, paralyzemultiplier = true, damagemodifier = true,
		collisionvolumetype = true, collisionvolumescales = true, collisionvolumeoffsets = true, explodeas = true,
		selfdestructas = true, corpse = true, canmanualfire = true, usefootprintcollisionvolume = true}
	local function scanDir(dir)
		for _, file in ipairs(VFS.DirList(dir, "*.lua") or {}) do
			local okFile, defsInFile = pcall(VFS.Include, file)
			if okFile and type(defsInFile) == "table" then
				for unitName, def in pairs(defsInFile) do
					if type(unitName) == "string" and type(def) == "table" then
						local found = {}
						for k, v in pairs(def) do
							local tv = type(v)
							if type(k) == "string" and wantedUnit[string.lower(k)] and (tv == "number" or tv == "boolean" or tv == "string") then
								found[string.lower(k)] = v
							end
						end
						-- the weapon mounts' own tags, which UnitDefs[...].weapons does
						-- not show (fastAutoRetargeting, fastQueryPointUpdate,
						-- burstControlWhenOutOfArc, accurateLeading,
						-- weaponAimAdjustPriority): by mount number
						if type(def.weapons) == "table" then
							local mounts = {}
							for idx, w in pairs(def.weapons) do
								if type(idx) == "number" and type(w) == "table" then
									local m = {index = idx}
									for k, v in pairs(w) do
										local tv = type(v)
										if type(k) == "string" and (tv == "number" or tv == "boolean" or tv == "string") then m[string.lower(k)] = v end
									end
									mounts[#mounts + 1] = m
								end
							end
							table.sort(mounts, function(a, b) return a.index < b.index end)
							found.weaponmounts = mounts
						end
						rawUnit[string.lower(unitName)] = found
					end
				end
			end
		end
		for _, sub in ipairs(VFS.SubDirs(dir) or {}) do scanDir(sub) end
	end
	pcall(scanDir, "units/")
	for _, entry in ipairs(units) do entry.raw = rawUnit[string.lower(entry.name)] end

	-- features: hit volumes, health, what they die into
	local features = {}
	for id, fd in pairs(FeatureDefs) do
		features[#features + 1] = {
			id = id, name = fd.name, maxHealth = fd.maxHealth, mass = fd.mass, radius = fd.radius, height = fd.height,
			destructable = fd.destructable, deathFeature = fd.deathFeature, deathFeatureID = fd.deathFeatureID,
			burnable = fd.burnable, floating = fd.floating, upright = fd.upright, blocking = fd.blocking,
			reclaimable = fd.reclaimable, resurrectable = fd.resurrectable, metal = fd.metal, energy = fd.energy,
			collisionVolume = volume(fd.collisionVolume),
			model = {minx = fd.minx, miny = fd.miny, minz = fd.minz, maxx = fd.maxx, maxy = fd.maxy, maxz = fd.maxz,
				midx = fd.midx, midy = fd.midy, midz = fd.midz},
		}
	end
	table.sort(features, function(a, b) return a.id < b.id end)

	-- the mod rules combat reads, as far as the Game table shows them
	local modRules = {}
	for k, v in pairs(Game) do
		local tv = type(v)
		if type(k) == "string" and (tv == "number" or tv == "boolean" or tv == "string") then modRules[k] = v end
	end

	writeFile("combat_defs.json", encode({
		schema = "barsim.combatdefs.v1",
		source = "recoil_oracle",
		game = Game.gameName .. " " .. tostring(Game.gameVersion),
		armorTypes = armorTypes,
		weaponDefs = weaponDefs,
		units = units,
		features = features,
		gameConstants = modRules,
		modrulesSource = VFS.LoadFile("gamedata/modrules.lua") or "",
		armordefsSource = VFS.LoadFile("gamedata/armordefs.lua") or "",
	}))
	log(string.format("combat defs exported: %d armor classes, %d weapon defs, %d units, %d features",
		#armorTypes, #weaponDefs, #units, #features))
end

local function exportDefs()
	local moveDefs = {}
	local ok, raw = pcall(VFS.Include, "gamedata/movedefs.lua")
	if ok and type(raw) == "table" then
		for key, md in pairs(raw) do
			if type(md) == "table" then
				local copy = {}
				for k, v in pairs(md) do copy[k] = v end
				if copy.name == nil and type(key) == "string" then copy.name = key end
				-- the engine numbers its path types in the file's own order
				-- (a hash order: gamedata/movedefs.lua walks a table with pairs)
				if type(key) == "number" then copy.pathType = key - 1 end
				moveDefs[#moveDefs + 1] = copy
			end
		end
		table.sort(moveDefs, function(a, b) return tostring(a.name) < tostring(b.name) end)
	else
		log("movedefs.lua could not be read: " .. tostring(raw))
	end

	-- A few movement fields are not exposed on the engine's UnitDefs table.
	-- Read those from BAR's own unit files (keys matched case-insensitively).
	local rawUnitFields = {}
	local wanted = {turninplaceanglelimit = true, updirsmoothing = true, pushresistant = true, separationdistance = true,
		yardmap = true, maxslope = true, builder = true}
	local rawFilesRead, rawFilesFailed = 0, 0
	local function scanDir(dir)
		for _, file in ipairs(VFS.DirList(dir, "*.lua") or {}) do
			local okFile, defsInFile = pcall(VFS.Include, file)
			if okFile and type(defsInFile) == "table" then
				rawFilesRead = rawFilesRead + 1
				for unitName, def in pairs(defsInFile) do
					if type(unitName) == "string" and type(def) == "table" then
						local found = {}
						for k, v in pairs(def) do
							if type(k) == "string" and wanted[string.lower(k)] then found[string.lower(k)] = v end
						end
						rawUnitFields[string.lower(unitName)] = found
						-- weapon tags the engine does not expose on WeaponDefs
						for k, v in pairs(def) do
							if type(k) == "string" and string.lower(k) == "weapondefs" and type(v) == "table" then
								for weaponKey, wdef in pairs(v) do
									if type(wdef) == "table" then
										local found = {}
										for wk, wv in pairs(wdef) do
											if type(wk) == "string" and rawWeaponWanted[string.lower(wk)] then found[string.lower(wk)] = wv end
										end
										rawWeaponFields[string.lower(unitName .. "_" .. weaponKey)] = found
									end
								end
							end
						end
						-- corpses and other features a unit file defines
						for k, v in pairs(def) do
							if type(k) == "string" and string.lower(k) == "featuredefs" and type(v) == "table" then
								for featureKey, fdef in pairs(v) do
									if type(fdef) == "table" then
										for fk, fv in pairs(fdef) do
											if type(fk) == "string" and string.lower(fk) == "crushresistance" then
												rawFeatureCrush[string.lower(unitName .. "_" .. featureKey)] = tonumber(fv)
											end
										end
									end
								end
							end
						end
					end
				end
			else
				rawFilesFailed = rawFilesFailed + 1
			end
		end
		for _, sub in ipairs(VFS.SubDirs(dir) or {}) do scanDir(sub) end
	end
	local okScan, scanErr = pcall(scanDir, "units/")
	if not okScan then log("unit file scan failed: " .. tostring(scanErr)) end
	log(string.format("unit files read: %d (%d failed)", rawFilesRead, rawFilesFailed))

	local unitDefs = {}
	for id, ud in pairs(UnitDefs) do
		local md = ud.moveDef
		local moveDefName = (type(md) == "table" and md.name) or nil
		local entry = {
			id = id,
			name = ud.name,
			health = ud.health,
			speed = ud.speed,
			rSpeed = ud.rSpeed,
			turnRate = ud.turnRate,
			maxAcc = ud.maxAcc,
			maxDec = ud.maxDec,
			turnInPlace = ud.turnInPlace,
			turnInPlaceSpeedLimit = ud.turnInPlaceSpeedLimit,
			upright = ud.upright,
			xsize = ud.xsize,
			zsize = ud.zsize,
			canMove = ud.canMove,
			metalCost = ud.metalCost,
			energyCost = ud.energyCost,
			buildTime = ud.buildTime,
			-- not read by the slice-1 loader, kept for later slices
			modelName = ud.modelname,
			humanName = ud.humanName,
			isBuilding = ud.isBuilding,
			isImmobile = ud.isImmobile,
			canFly = ud.canFly,
			buildSpeed = ud.buildSpeed,
			buildDistance = ud.buildDistance,
			mass = ud.mass,
			rollingResistanceCoefficient = ud.rollingResistanceCoefficient,
			atmosphericDragCoefficient = ud.atmosphericDragCoefficient,
			groundFrictionCoefficient = ud.groundFrictionCoefficient, slideTolerance = ud.slideTolerance,
			sightDistance = ud.sightDistance,
			radarDistance = ud.radarDistance,
			maxWeaponRange = ud.maxWeaponRange,
			radius = ud.radius,
			height = ud.height,
			isFactory = ud.isFactory,
			-- unit scripts (sim/core/include/barsim/unit_script.h)
			cobID = ud.cobID,
			maxWeaponReload = (function()
				local longest = 0
				for _, w in ipairs(ud.weapons or {}) do
					local wd = WeaponDefs[w.weaponDef]
					if wd and (wd.reload or 0) > longest then longest = wd.reload end
				end
				return longest
			end)(),
			-- economy (slice 2): what a unit makes, uses and stores
			metalUpkeep = ud.metalUpkeep, energyUpkeep = ud.energyUpkeep,
			metalMake = ud.metalMake, energyMake = ud.energyMake, makesMetal = ud.makesMetal,
			extractsMetal = ud.extractsMetal, extractRange = ud.extractRange,
			windGenerator = ud.windGenerator, tidalGenerator = ud.tidalGenerator,
			metalStorage = ud.metalStorage, energyStorage = ud.energyStorage,
			harvestMetalStorage = ud.harvestMetalStorage, harvestEnergyStorage = ud.harvestEnergyStorage,
			activateWhenBuilt = ud.activateWhenBuilt, onOffable = ud.onOffable,
			cloakCost = ud.cloakCost, cloakCostMoving = ud.cloakCostMoving,
			-- construction (slice 2): loaded now so the export changes once
			repairSpeed = ud.repairSpeed, reclaimSpeed = ud.reclaimSpeed, resurrectSpeed = ud.resurrectSpeed,
			captureSpeed = ud.captureSpeed, terraformSpeed = ud.terraformSpeed,
			canAssist = ud.canAssist, canBeAssisted = ud.canBeAssisted, canRepair = ud.canRepair,
			canSelfRepair = ud.canSelfRepair, canReclaim = ud.canReclaim, canResurrect = ud.canResurrect,
			canCapture = ud.canCapture, canRestore = ud.canRestore,
			levelGround = ud.levelGround, maxHeightDif = ud.maxHeightDif,
			minWaterDepth = ud.minWaterDepth, maxWaterDepth = ud.maxWaterDepth,
			floatOnWater = ud.floatOnWater, waterline = ud.waterline, needGeo = ud.needGeo,
			isBuilder = ud.isBuilder, isExtractor = ud.isExtractor,
			isMobileBuilder = ud.isMobileBuilder, isStaticBuilder = ud.isStaticBuilder,
			scriptName = ud.scriptName, buildeeBuildRadius = ud.buildeeBuildRadius,
			reclaimable = ud.reclaimable, capturable = ud.capturable, repairable = ud.repairable,
			idleTime = ud.idleTime, idleAutoHeal = ud.idleAutoHeal, autoHeal = ud.autoHeal,
			power = ud.power, fullHealthFactory = ud.fullHealthFactory,
			-- orders (CCommandAI::AllowedCommand), states and limits
			canFight = ud.canFight, canPatrol = ud.canPatrol, canGuard = ud.canGuard, canRepeat = ud.canRepeat,
			canAttack = ud.canAttack, canFireControl = ud.canFireControl, canKamikaze = ud.canKamikaze,
			numWeapons = #(ud.weapons or {}), moveState = ud.moveState, fireState = ud.fireState,
			maxThisUnit = ud.maxThisUnit, buildRange3D = ud.buildRange3D, maxRepairSpeed = ud.maxRepairSpeed,
			engineMoveDef = (type(md) == "table" and md.name) and {
				name = md.name, xsize = md.xsize, zsize = md.zsize, depth = md.depth,
				maxSlope = md.maxSlope, slopeMod = md.slopeMod, depthMod = md.depthMod,
				crushStrength = md.crushStrength, smClass = md.smClass, pathType = md.pathType,
			} or nil,
		}
		local raw = rawUnitFields[string.lower(ud.name)]
		if raw then
			entry.turnInPlaceAngleLimit = tonumber(raw.turninplaceanglelimit)
			entry.upDirSmoothing = tonumber(raw.updirsmoothing)
			entry.separationDistance = tonumber(raw.separationdistance)
			entry.buildingMask = tonumber(raw.buildingmask)   -- (not in UnitDefs; the file's value, before tweakdefs)
			if raw.pushresistant ~= nil then entry.pushResistant = (raw.pushresistant == true or raw.pushresistant == "true" or raw.pushresistant == 1) end
			entry.rawFileFound = true
			-- construction fields the engine does not expose
			if type(raw.yardmap) == "string" then entry.yardmap = raw.yardmap end
			entry.maxSlope = tonumber(raw.maxslope)
		end
		-- what the unit can build, as definition names in the engine's order
		if type(ud.buildOptions) == "table" and #ud.buildOptions > 0 then
			local options = {}
			for i = 1, #ud.buildOptions do
				local built = UnitDefs[ud.buildOptions[i]]
				if built then options[#options + 1] = built.name end
			end
			entry.buildOptions = options
		end
		-- aircraft and structures have no ground move class
		if moveDefName and not ud.canFly then entry.moveDef = string.lower(moveDefName) end
		unitDefs[#unitDefs + 1] = entry
	end
	table.sort(unitDefs, function(a, b) return a.id < b.id end)

	-- modrules.lua cannot be executed from a widget (its prelude writes to a
	-- read-only table), so keep its source text for reference instead.
	local rules = {source = VFS.LoadFile("gamedata/modrules.lua") or ""}

	-- The mod rules the engine resolved from that file, as far as it exposes
	-- them (the Game table). Read by the native loader into GameRules.
	local modRules = {}
	for _, key in ipairs({"constructionDecay", "constructionDecayTime", "constructionDecaySpeed",
		"multiReclaim", "reclaimMethod", "reclaimUnitMethod", "reclaimUnitEnergyCostFactor",
		"reclaimUnitEfficiency", "reclaimFeatureEnergyCostFactor", "reclaimUnitDrainHealth",
		"reclaimAllowEnemies", "reclaimAllowAllies", "repairEnergyCostFactor",
		"resurrectEnergyCostFactor", "captureEnergyCostFactor", "paralyzeOnMaxHealth",
		"paralyzeDeclineRate", "nativeExcessSharing", "transportAir", "transportShip",
		"transportHover", "transportGround", "fireAtKilled", "fireAtCrashing", "requireSonarUnderWater"}) do
		local v = Game[key]
		if type(v) == "number" or type(v) == "boolean" then modRules[key] = v end
	end

	-- every scalar field the engine exposes for one unit, to find field names
	local sample = {}
	local sampleDef = UnitDefNames and UnitDefNames["armflash"]
	if sampleDef then
		for k, v in sampleDef:pairs() do
			local tv = type(v)
			if tv == "number" or tv == "boolean" or tv == "string" then sample[tostring(k)] = v end
		end
	end

	local doc = {
		schema = "barsim.defs.v1",
		source = "recoil_oracle",
		game = Game.gameName .. " " .. tostring(Game.gameVersion),
		engine = Engine and Engine.version or tostring(Game.version),
		modrules = rules,
		modRules = modRules,
		sampleUnitDefFields = sample,
		moveDefs = moveDefs,
		unitDefs = unitDefs,
	}
	writeFile("defs.json", encode(doc))
	log(string.format("defs exported: %d move defs, %d unit defs", #moveDefs, #unitDefs))
end

-- ---- terrain --------------------------------------------------------------

local function exportMap()
	local mapx = Game.mapSizeX / SQ
	local mapy = Game.mapSizeZ / SQ
	local GetGroundHeight = Spring.GetGroundHeight
	local maxX = Game.mapSizeX - 1
	local maxZ = Game.mapSizeZ - 1

	-- Corner heights. GetGroundHeight clamps to the map, so the last row and
	-- column are recovered from the sample one elmo inside (7/8 of a square
	-- along the same triangle edge).
	local rows = {}
	local prevRow
	for z = 0, mapy do
		local row = {}
		local wz = z * SQ
		local lastZ = (z == mapy)
		for x = 0, mapx - 1 do
			if not lastZ then
				row[x + 1] = GetGroundHeight(x * SQ, wz)
			else
				local h00 = prevRow[x + 1]
				row[x + 1] = h00 + (GetGroundHeight(x * SQ, maxZ) - h00) * (8 / 7)
			end
		end
		if not lastZ then
			local h00 = row[mapx]
			row[mapx + 1] = h00 + (GetGroundHeight(maxX, wz) - h00) * (8 / 7)
		else
			-- far corner: bottom-right triangle of the last square
			local h01 = row[mapx]
			local h10 = prevRow[mapx + 1]
			local h = GetGroundHeight(maxX, maxZ)
			row[mapx + 1] = (h - h01 / 8 - h10 / 8) / (6 / 8)
		end
		rows[z + 1] = VFS.PackF32(row)
		prevRow = row
	end
	writeFile("heights.f32", table.concat(rows))

	-- Terrain types at half resolution, plus the speed multipliers per type.
	local GetGroundInfo = Spring.GetGroundInfo
	local typeRows = {}
	local terrainTypes = {}
	for z = 0, mapy / 2 - 1 do
		local row = {}
		for x = 0, mapx / 2 - 1 do
			local ix, name, _, _, tank, kbot, hover, ship = GetGroundInfo(x * 2 * SQ + SQ, z * 2 * SQ + SQ)
			if type(ix) ~= "number" then ix = 0 end
			row[x + 1] = string.char(ix % 256)
			if not terrainTypes[ix + 1] then
				terrainTypes[ix + 1] = {index = ix, name = name, tank = tank, kbot = kbot, hover = hover, ship = ship}
			end
		end
		typeRows[z + 1] = table.concat(row)
	end
	writeFile("types.u8", table.concat(typeRows))

	-- The metal map as the engine holds it after the game's own gadgets have
	-- run (BAR places its metal spots from Lua): the amount per metal square
	-- (two heightmap squares wide), what CMetalMap::GetMetalAmount returns.
	local metalSquares = 0
	if Spring.GetMetalAmount then
		local metalRows = {}
		for z = 0, mapy / 2 - 1 do
			local row = {}
			for x = 0, mapx / 2 - 1 do
				local amount = Spring.GetMetalAmount(x, z) or 0
				row[x + 1] = amount
				if amount > 0 then metalSquares = metalSquares + 1 end
			end
			metalRows[z + 1] = VFS.PackF32(row)
		end
		writeFile("metal.f32", table.concat(metalRows))
	end
	local typeList = {}
	local maxIndex = 0
	for k in pairs(terrainTypes) do if k > maxIndex then maxIndex = k end end
	for i = 1, maxIndex do
		typeList[i] = terrainTypes[i] or {index = i - 1, tank = 1, kbot = 1, hover = 1, ship = 1}
	end

	-- Features (trees, rocks, wrecks, geo vents) as the engine holds them, and
	-- the definitions they use. Ids are kept: Recoil iterates features in
	-- quad-field order, which follows creation order.
	local features = {}
	local usedDefs = {}
	for _, fid in ipairs(Spring.GetAllFeatures()) do
		local fx, fy, fz = Spring.GetFeaturePosition(fid)
		local blocking, solidCollidable, _, _, crushable = Spring.GetFeatureBlocking(fid)
		local defID = Spring.GetFeatureDefID(fid)
		local fdef = FeatureDefs[defID]
		local health, maxHealth = Spring.GetFeatureHealth(fid)
		local metal, defMetal, energy, defEnergy, reclaimLeft = Spring.GetFeatureResources(fid)
		usedDefs[defID] = true
		features[#features + 1] = {
			id = fid, def = fdef and fdef.name or "", x = fx, y = fy, z = fz,
			heading = Spring.GetFeatureHeading(fid) or 0,
			team = Spring.GetFeatureTeam(fid) or -1,
			blocking = blocking and true or false,
			collidable = solidCollidable and true or false,
			crushable = crushable and true or false,
			mass = Spring.GetFeatureMass(fid),
			radius = Spring.GetFeatureRadius(fid),
			height = Spring.GetFeatureHeight(fid),
			health = health, maxHealth = maxHealth,
			metal = metal, energy = energy, reclaimLeft = reclaimLeft,
		}
	end

	-- Every definition is exported, not only the ones on this map: wrecks and
	-- death features appear later in a match.
	pcall(scanFeatureFiles, "features/")
	local featureDefs = {}
	for defID, fd in pairs(FeatureDefs) do
		local rawCrush = rawFeatureCrush[string.lower(fd.name)]
		local death = fd.deathFeatureID and FeatureDefs[fd.deathFeatureID]
		local cv = fd.collisionVolume
		featureDefs[#featureDefs + 1] = {
			id = defID, name = fd.name,
			mass = fd.mass, health = fd.maxHealth,
			crushResistance = rawCrush or fd.mass, crushResistanceFromFile = rawCrush ~= nil,
			xsize = fd.xsize, zsize = fd.zsize,
			blocking = fd.blocking and true or false,
			destructable = fd.destructable and true or false,
			reclaimable = fd.reclaimable and true or false,
			autoreclaim = fd.autoreclaim and true or false,
			burnable = fd.burnable and true or false,
			floating = fd.floating and true or false,
			upright = fd.upright and true or false,
			geoThermal = fd.geoThermal and true or false,
			metal = fd.metal, energy = fd.energy, reclaimTime = fd.reclaimTime,
			deathFeature = death and death.name or "",
			drawType = fd.drawType, model = fd.modelname or "",
			radius = fd.radius, height = fd.height,
			volumeScaleY = cv and cv.scaleY or 0,
			onMap = usedDefs[defID] and true or false,
		}
	end
	table.sort(featureDefs, function(a, b) return a.id < b.id end)
	writeFile("feature_defs.json", encode({schema = "barsim.feature_defs.v1", featureDefs = featureDefs}))

	local units = {}
	for _, uid in ipairs(Spring.GetAllUnits()) do
		local ux, uy, uz = Spring.GetUnitPosition(uid)
		units[#units + 1] = {id = uid, def = UnitDefs[Spring.GetUnitDefID(uid)].name, team = Spring.GetUnitTeam(uid), x = ux, y = uy, z = uz}
	end

	writeFile("map.json", encode({
		schema = "barsim.map_export.v1",
		mapName = Game.mapName,
		mapx = mapx,
		mapy = mapy,
		heights = "heights.f32",
		types = "types.u8",
		terrainTypes = typeList,
		waterDamage = Game.waterDamage or 0,
		metal = Spring.GetMetalAmount and "metal.f32" or nil,
		metalSquares = metalSquares,
		metalMapSquareSize = Game.metalMapSquareSize,
		extractorRadius = Game.extractorRadius,
		tidalStrength = Game.tidal,
		windMin = Game.windMin,
		windMax = Game.windMax,
		gravity = Game.gravity,
		frame = Spring.GetGameFrame(),
		features = features,
		units = units,
	}))
	log(string.format("map exported: %s %dx%d squares, %d features", Game.mapName, mapx, mapy, #features))
end

-- ---- path requests --------------------------------------------------------

-- Asks the engine's pathfinder for routes directly (no units involved) and
-- writes one JSON line per request: the waypoints it returned, or found=false.
local function exportPaths()
	local ok, spec = pcall(VFS.Include, "barsim_scenario.lua", nil, VFS.RAW)
	if not ok or type(spec) ~= "table" then error("path requests could not be read: " .. tostring(spec)) end
	local lines = {}
	for index, r in ipairs(spec.requests or {}) do
		local sy = Spring.GetGroundHeight(r.sx, r.sz)
		local gy = Spring.GetGroundHeight(r.gx, r.gz)
		local path = Spring.RequestPath(string.lower(r.moveDef), r.sx, sy, r.sz, r.gx, gy, r.gz, r.radius or 8)
		local points = {}
		local found = false
		if path then
			local wps = path:GetPathWayPoints()
			if type(wps) == "table" then
				found = true
				for i = 1, #wps do
					points[#points + 1] = string.format("[%.9g,%.9g,%.9g]", wps[i][1], wps[i][2], wps[i][3])
				end
			end
		end
		lines[#lines + 1] = string.format('{"i":%d,"found":%s,"points":[%s]}', index - 1, found and "true" or "false", table.concat(points, ","))
	end
	writeFile("paths.jsonl", string.format('{"schema":"barsim.paths.v1","frame":%d,"map":"%s","count":%d}\n', Spring.GetGameFrame(), Game.mapName, #lines)
		.. table.concat(lines, "\n") .. "\n")
	log(string.format("paths written: %d requests", #lines))
end

-- ---- scenario trace -------------------------------------------------------

local scenario
local unitIds = {}          -- scenario index (1-based) -> engine unit id
local pendingGive = {}      -- scenario indexes waiting for their unit
local startFrame            -- engine frame that is scenario frame 0
local holdOrdersFrame  -- the engine frame the hold-fire / hold-position orders were given on (units ready)
local traceLines = {}
local traceFlushed = 0      -- rows already in trace_rows.part (a long match does not fit in LuaUI's memory)
local orderLog = {}
local awaitingArrival = {}  -- orders given with GiveOrderToUnit whose UnitCommand has not come yet
local SETUP_FRAME = 45
local SETTLE_FRAMES = 60
local windStart             -- {x, z, engine frame it was read on}: Spring.GetWind when the widget loaded
local done = false

local function loadScenario()
	local ok, result = pcall(VFS.Include, "barsim_scenario.lua", nil, VFS.RAW)
	if not ok or type(result) ~= "table" then
		log("scenario could not be read: " .. tostring(result))
		return nil
	end
	return result
end

local gaveUnits = false
local giveFrame
local rngDumpAsked = false

local function giveUnits()
	local taken = {}
	for index, u in ipairs(scenario.units) do
		if u.startUnit then
			-- "startUnit": the team's own start unit, which BAR's game_initial_spawn
			-- gadget spawned at the team's start position; nothing is given, the
			-- scenario's orders go to that unit
			for _, uid in ipairs(Spring.GetTeamUnits(u.team or 0) or {}) do
				local defID = Spring.GetUnitDefID(uid)
				if defID and UnitDefs[defID].name == u.def and not taken[uid] then
					unitIds[index] = uid
					taken[uid] = true
					break
				end
			end
			if not unitIds[index] then error("startUnit: team " .. tostring(u.team or 0) .. " has no " .. tostring(u.def)) end
		else
			local y = Spring.GetGroundHeight(u.x, u.z)
			Spring.SendCommands(string.format("give 1 %s %d @%f,%f,%f", u.def, u.team or 0, u.x, y, u.z))
			pendingGive[#pendingGive + 1] = index
		end
	end
end

-- ---- unit script pieces (scenario.pieces = true) ---------------------------
-- For checking the native COB engine: every piece's model-space matrix per
-- frame (rotation rows and position, 12 numbers per piece, in the model's
-- piece order), the piece names, and the frame each unit was created on so
-- the native run can start its script as old as the engine's was.
local unitCreatedFrame = {}  -- scenario index (1-based) -> engine frame of creation

local function pieceInfoAtStart(ids)
	local info = {}
	for index, id in ipairs(ids) do
		info[index] = {names = Spring.GetUnitPieceList(id) or {}, createdFrame = unitCreatedFrame[index] or -1,
			script = UnitDefs[Spring.GetUnitDefID(id)].scriptName}
	end
	return info
end

local function pieceRecord()
	local out = {}
	local GetUnitPieceMatrix = Spring.GetUnitPieceMatrix
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) then
			local names = Spring.GetUnitPieceList(id) or {}
			local parts = {}
			for p = 1, #names do
				local m0, m1, m2, _, m4, m5, m6, _, m8, m9, m10, _, m12, m13, m14 = GetUnitPieceMatrix(id, p)
				parts[p] = string.format("%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g",
					m0 or 0, m1 or 0, m2 or 0, m4 or 0, m5 or 0, m6 or 0, m8 or 0, m9 or 0, m10 or 0, m12 or 0, m13 or 0, m14 or 0)
			end
			out[#out + 1] = string.format("[%d,[%s]]", index - 1, table.concat(parts, ","))
		end
	end
	return string.format(',"pc":[%s]', table.concat(out, ","))
end

-- ---- construction (scenario.construction = true) ---------------------------
-- Units created and destroyed while the scenario runs, in order: the trace
-- carries them as "uc" / "ud" on the frame they are first seen, and every
-- frame has a row for each created unit that still exists ("nb").
local createdIds = {}        -- creation order (1-based) -> unit id
local createdEvents = {}     -- since the last recorded frame
local destroyedEvents = {}
local lastHeights = {}

local function noteCreated(unitID, unitDefID, unitTeam)
	local x, y, z = Spring.GetUnitPosition(unitID)
	createdIds[#createdIds + 1] = unitID
	createdEvents[#createdEvents + 1] = string.format("[%d,%d,%d,%.9g,%.9g,%.9g,%d]", unitID, unitDefID, unitTeam,
		x or 0, y or 0, z or 0, Spring.GetUnitBuildFacing(unitID) or 0)
end

-- An order of the widget reaches the simulation a frame or more after it was
-- given, as the network delivers it. A recording is only good when every order
-- took the same delay (the native run applies them on their scenario frames):
-- run_oracle.py checks "arrivedEngineFrame" against "issuedEngineFrame". An
-- order the game refuses (AllowCommand) never arrives.
function widget:UnitCommand(unitID, unitDefID, unitTeam, cmdID)
	if MODE ~= "trace" or #awaitingArrival == 0 then return end
	for i, wait in ipairs(awaitingArrival) do
		if wait.id == unitID and wait.cmdID == cmdID then
			orderLog[wait.entry].arrivedEngineFrame = Spring.GetGameFrame()
			table.remove(awaitingArrival, i)
			return
		end
	end
end

function widget:UnitDestroyed(unitID)
	if MODE ~= "trace" or not scenario or not scenario.construction or not startFrame then return end
	destroyedEvents[#destroyedEvents + 1] = tostring(unitID)
end

-- The end of a match: "td" lists the teams that died since the last row
-- (CTeam::Died), "go" the winning ally teams on the row after Spring.GameOver
-- (an empty list is an undecided match).
local teamDiedEvents = {}
local gameOverEvent
local gameOverSeen

function widget:TeamDied(teamID)
	if MODE ~= "trace" or not scenario or not startFrame then return end
	teamDiedEvents[#teamDiedEvents + 1] = tostring(teamID)
end

function widget:GameOver(winners)
	if MODE ~= "trace" or not scenario or not startFrame then return end
	local list = {}
	for i = 1, #(winners or {}) do list[i] = tostring(winners[i]) end
	gameOverEvent = table.concat(list, ",")
	gameOverSeen = gameOverSeen or Spring.GetGameFrame()
end

local function matchEndRows()
	local extra = ""
	if #teamDiedEvents > 0 then
		extra = extra .. string.format(',"td":[%s]', table.concat(teamDiedEvents, ","))
		teamDiedEvents = {}
	end
	if gameOverEvent then
		extra = extra .. string.format(',"go":[%s]', gameOverEvent)
		gameOverEvent = nil
	end
	return extra
end

-- ---- factories (scenario.factories = true) ---------------------------------
-- Created units with a move class are traced like scenario units under the
-- index 1000 + k (k = creation order, 0-based): "u" and "up" rows. Every
-- frame also has "fs" (a row per factory: [index or 1000 + k, id of the unit
-- it builds or -1, repeat, number of rally orders, [queued order ids]]) and
-- "po" (per created mobile unit: [1000 + k, queued orders, current order id]);
-- "fo" lists the orders a unit holds when it leaves its factory.
local fromFactoryEvents = {}

local function createdIndexOf(unitID)
	for k = #createdIds, 1, -1 do
		if createdIds[k] == unitID then return k end
	end
	return nil
end

local function isMobileDef(defID)
	local ud = defID and UnitDefs[defID]
	return ud and (not ud.isImmobile) and (not ud.isBuilding) and ud.canMove and true or false
end

function widget:UnitFromFactory(unitID, unitDefID, unitTeam, factID, factDefID, userOrders)
	if MODE ~= "trace" or not scenario or not scenario.factories or not startFrame then return end
	local k = createdIndexOf(unitID)
	if not k then return end
	local parts = {}
	for _, cmd in ipairs(Spring.GetUnitCommands(unitID, -1) or {}) do
		local fields = {tostring(cmd.id), tostring(cmd.options and cmd.options.coded or 0)}
		for _, p in ipairs(cmd.params or {}) do fields[#fields + 1] = string.format("%.9g", p) end
		parts[#parts + 1] = "[" .. table.concat(fields, ",") .. "]"
	end
	fromFactoryEvents[#fromFactoryEvents + 1] = string.format("[%d,[%s]]", 1000 + k - 1, table.concat(parts, ","))
end

local function factoryRows()
	local extra = ""
	if #fromFactoryEvents > 0 then
		extra = extra .. string.format(',"fo":[%s]', table.concat(fromFactoryEvents, ","))
		fromFactoryEvents = {}
	end
	local rows = {}
	local function factoryRow(key, id)
		if not (id and Spring.ValidUnitID(id) and UnitDefs[Spring.GetUnitDefID(id)].isFactory) then return end
		local ids = {}
		for _, cmd in ipairs(Spring.GetFactoryCommands(id, -1) or {}) do ids[#ids + 1] = tostring(cmd.id) end
		local states = Spring.GetUnitStates(id) or {}
		local rally = Spring.GetUnitCommands(id, -1) or {}
		rows[#rows + 1] = string.format("[%d,%d,%d,%d,[%s]]", key, Spring.GetUnitIsBuilding(id) or -1, states["repeat"] and 1 or 0,
			#rally, table.concat(ids, ","))
	end
	for index = 1, #scenario.units do factoryRow(index - 1, unitIds[index]) end
	for k = 1, #createdIds do factoryRow(1000 + k - 1, createdIds[k]) end
	extra = extra .. string.format(',"fs":[%s]', table.concat(rows, ","))
	rows = {}
	for k = 1, #createdIds do
		local id = createdIds[k]
		if Spring.ValidUnitID(id) and isMobileDef(Spring.GetUnitDefID(id)) then
			local cmdID = Spring.GetUnitCurrentCommand(id)
			local count = Spring.GetUnitCommandCount and Spring.GetUnitCommandCount(id) or Spring.GetCommandQueue(id, 0)
			rows[#rows + 1] = string.format("[%d,%d,%d]", 1000 + k - 1, count or 0, cmdID or 0)
		end
	end
	extra = extra .. string.format(',"po":[%s]', table.concat(rows, ","))
	-- scenario.debugMove: what the engine exposes of each created mobile
	-- unit's mover, for chasing a difference: [1000 + k, wantedSpeed,
	-- currentSpeed (elmos per second), progress state, current and next
	-- waypoint, goal x and z]
	if scenario.debugMove and Spring.GetUnitMoveTypeData then
		rows = {}
		for k = 1, #createdIds do
			local id = createdIds[k]
			if Spring.ValidUnitID(id) and isMobileDef(Spring.GetUnitDefID(id)) then
				local mt = Spring.GetUnitMoveTypeData(id) or {}
				rows[#rows + 1] = string.format('[%d,%.9g,%.9g,"%s",%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]', 1000 + k - 1,
					mt.wantedSpeed or -1, mt.currentSpeed or -1, tostring(mt.progressState),
					mt.currwaypointx or 0, mt.currwaypointy or 0, mt.currwaypointz or 0,
					mt.nextwaypointx or 0, mt.nextwaypointy or 0, mt.nextwaypointz or 0, mt.goalx or 0, mt.goalz or 0)
			end
		end
		extra = extra .. string.format(',"md":[%s]', table.concat(rows, ","))
	end
	return extra
end

-- "fromStart" as a player: the other teams' units are only seen (globallos),
-- not announced. Whatever is on the map and not known yet is noted as created
-- here, in the engine's own unit order.
local knownCreated = {}
local function scanCreated()
	for index = 1, #scenario.units do if unitIds[index] then knownCreated[unitIds[index]] = true end end
	for k = 1, #createdIds do knownCreated[createdIds[k]] = true end
	for _, uid in ipairs(Spring.GetAllUnits()) do
		if not knownCreated[uid] then
			local defID = Spring.GetUnitDefID(uid)
			if defID then
				knownCreated[uid] = true
				-- (a unit first seen finished was there before the widget could
				-- see: another team's start unit. New units begin as build frames.)
				if Spring.GetUnitIsBeingBuilt(uid) then
					noteCreated(uid, defID, Spring.GetUnitTeam(uid))
				end
			end
		end
	end
end

local function constructionRows()
	local extra = ""
	if scenario.fromStart and not Spring.GetSpectatingState() then scanCreated() end
	if #createdEvents > 0 then
		extra = extra .. string.format(',"uc":[%s]', table.concat(createdEvents, ","))
		createdEvents = {}
	end
	if #destroyedEvents > 0 then
		extra = extra .. string.format(',"ud":[%s]', table.concat(destroyedEvents, ","))
		destroyedEvents = {}
	end
	local rows = {}
	for k = 1, #createdIds do
		local id = createdIds[k]
		if Spring.ValidUnitID(id) then
			local health, _, _, _, buildProgress = Spring.GetUnitHealth(id)
			local x, y, z = Spring.GetUnitPosition(id)
			-- (build progress times 2^20: this Lua prints nine decimals at most,
			-- too few for a small fraction; the scaling is exact)
			rows[#rows + 1] = string.format("[%d,%d,%.9g,%.9g,%d,%.9g,%.9g,%.9g]", k - 1, id, health or 0, (buildProgress or 1) * 1048576,
				Spring.GetUnitIsBeingBuilt(id) and 1 or 0, x or 0, y or 0, z or 0)
		end
	end
	extra = extra .. string.format(',"nb":[%s]', table.concat(rows, ","))
	-- builders: [index, id of the unit being built or -1, current order id (0 = none), queued orders]
	rows = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) and UnitDefs[Spring.GetUnitDefID(id)].isBuilder then
			local cmdID = Spring.GetUnitCurrentCommand(id)
			local count = Spring.GetUnitCommandCount and Spring.GetUnitCommandCount(id) or Spring.GetCommandQueue(id, 0)
			rows[#rows + 1] = string.format("[%d,%d,%d,%d]", index - 1, Spring.GetUnitIsBuilding(id) or -1, cmdID or 0, count or 0)
		end
	end
	extra = extra .. string.format(',"bs":[%s]', table.concat(rows, ","))
	-- features being reclaimed: [id, reclaimLeft * 2^20, metal, energy]
	rows = {}
	local all = Spring.GetAllFeatures()
	table.sort(all)
	for _, fid in ipairs(all) do
		local metal, _, energy, _, reclaimLeft = Spring.GetFeatureResources(fid)
		if reclaimLeft and reclaimLeft < 1 then
			rows[#rows + 1] = string.format("[%d,%.9g,%.9g,%.9g]", fid, reclaimLeft * 1048576, metal or 0, energy or 0)
		end
	end
	if #rows > 0 then extra = extra .. string.format(',"fr":[%s]', table.concat(rows, ",")) end
	-- corner heights of the watched rectangles (squares, inclusive), on change
	rows = {}
	for w, rect in ipairs(scenario.heightWatch or {}) do
		local parts = {}
		for z = rect.z1, rect.z2 do
			for x = rect.x1, rect.x2 do
				parts[#parts + 1] = string.format("%.9g", Spring.GetGroundHeight(x * SQ, z * SQ))
			end
		end
		local key = table.concat(parts, ",")
		if key ~= lastHeights[w] then
			lastHeights[w] = key
			rows[#rows + 1] = string.format("[%d,[%s]]", w - 1, key)
		end
	end
	if #rows > 0 then extra = extra .. string.format(',"hm":[%s]', table.concat(rows, ",")) end
	return extra
end

function widget:UnitCreated(unitID, unitDefID, unitTeam)
	if MODE ~= "trace" or not scenario then return end
	if startFrame and scenario.construction and Spring.GetGameFrame() >= startFrame - 1 then
		noteCreated(unitID, unitDefID, unitTeam)
		return
	end
	if #pendingGive == 0 then return end
	local name = UnitDefs[unitDefID].name
	local ux, _, uz = Spring.GetUnitPosition(unitID)
	for i, index in ipairs(pendingGive) do
		local u = scenario.units[index]
		if u.def == name and math.abs(ux - u.x) < 24 and math.abs(uz - u.z) < 24 then
			unitIds[index] = unitID
			unitCreatedFrame[index] = Spring.GetGameFrame()
			table.remove(pendingGive, i)
			return
		end
	end
end

-- A widget is not told when another team's unit is created, so units still
-- pending are also looked for among everything visible.
local function matchPendingByScan()
	if #pendingGive == 0 then return end
	local known = {}
	for _, id in pairs(unitIds) do known[id] = true end
	for _, uid in ipairs(Spring.GetAllUnits()) do
		if not known[uid] then
			local defID = Spring.GetUnitDefID(uid)
			local ux, _, uz = Spring.GetUnitPosition(uid)
			if defID and ux then
				local name = UnitDefs[defID].name
				for i, index in ipairs(pendingGive) do
					local u = scenario.units[index]
					if u.def == name and math.abs(ux - u.x) < 24 and math.abs(uz - u.z) < 24 then
						unitIds[index] = uid
						-- All scenario units are given by one batch of /give
						-- commands, which the engine runs on the frame they are
						-- sent (a unit of the widget's own team reports that
						-- frame in UnitCreated). Another team's unit only shows
						-- up here a frame or two later, once it is in sight:
						-- the frame it was created on is the give frame, not
						-- the one before this scan (which made such units one
						-- frame too young in the native replay: found by a
						-- wind generator's blades and a flanking bonus).
						unitCreatedFrame[index] = giveFrame or (Spring.GetGameFrame() - 1)
						known[uid] = true
						table.remove(pendingGive, i)
						break
					end
				end
			end
		end
	end
end

local function allUnitsReady()
	matchPendingByScan()
	if #pendingGive > 0 then return false end
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if not id or not Spring.ValidUnitID(id) then return false end
		local _, _, _, _, buildProgress = Spring.GetUnitHealth(id)
		if buildProgress and buildProgress < 1 then return false end
	end
	return true
end

-- Option words of a scenario order, as Spring.GiveOrderToUnit takes them.
-- ---- combat (scenario.combat = true) ---------------------------------------
-- "uh": a row per scenario unit [index, paralysis damage, health, max health,
-- stunned]; "fh": a row per feature that appeared during the run or stands in
-- one of the scenario's "featureWatch" circles: [id, health * 2^10, x, y, z,
-- vx, vy, vz, heading, reclaimLeft * 2^20, metal]; "pj": every projectile on
-- the map: [id, weapon definition id (-1: a piece of a dead unit), x, y, z,
-- vx, vy, vz, owner id].
local featureState = {}   -- feature id -> what the last frame saw of it (featureChanges)
local combatFeatures = {}
local combatFeatureList = {}

local function combatWatchFeature(fid)
	if not combatFeatures[fid] then
		combatFeatures[fid] = true
		combatFeatureList[#combatFeatureList + 1] = fid
	end
end

local function combatRows(scenarioFrame)
	local extra = ""
	local rows = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) then
			local health, maxHealth, paralyze = Spring.GetUnitHealth(id)
			rows[#rows + 1] = string.format("[%d,%.9g,%.9g,%.9g,%d]", index - 1, paralyze or 0, health or 0, maxHealth or 0,
				Spring.GetUnitIsStunned(id) and 1 or 0)
		end
	end
	extra = extra .. string.format(',"uh":[%s]', table.concat(rows, ","))
	-- "uw": a row per weapon of every scenario unit the widget may read (its
	-- own side's, or everyone's as a spectator): [unit index * 16 + weapon
	-- number, angleGood, reloadStatus, salvoLeft, nextSalvo, target type (0
	-- none, 1 unit, 2 position, 3 projectile), target unit id or -1, muzzle
	-- x, y, z, wanted (or weapon) direction x, y, z]
	rows = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) then
			for weaponNum = 1, 15 do
				local angleGood, _, reloadStatus, salvoLeft = Spring.GetUnitWeaponState(id, weaponNum)
				if angleGood == nil then break end
				local nextSalvo = Spring.GetUnitWeaponState(id, weaponNum, "nextSalvo") or 0
				local targetType, _, target = Spring.GetUnitWeaponTarget(id, weaponNum)
				local mx, my, mz, dx, dy, dz = Spring.GetUnitWeaponVectors(id, weaponNum)
				rows[#rows + 1] = string.format("[%d,%d,%d,%d,%d,%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]", (index - 1) * 16 + weaponNum - 1,
					angleGood and 1 or 0, reloadStatus or 0, salvoLeft or 0, nextSalvo, targetType or 0,
					(targetType == 1 and type(target) == "number") and target or -1,
					mx or 0, my or 0, mz or 0, dx or 0, dy or 0, dz or 0)
			end
		end
	end
	if #rows > 0 then extra = extra .. string.format(',"uw":[%s]', table.concat(rows, ",")) end
	-- "us": a row per scenario unit with a stockpile: [index, missiles ready,
	-- queued, the next one's progress * 1048576]
	rows = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) then
			local ready, queued, progress = Spring.GetUnitStockpile(id)
			if ready then rows[#rows + 1] = string.format("[%d,%d,%d,%.9g]", index - 1, ready, queued, progress * 1048576) end
		end
	end
	if #rows > 0 then extra = extra .. string.format(',"us":[%s]', table.concat(rows, ",")) end
	-- "sh": a row per scenario unit with a shield: [index, enabled, power]
	rows = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) then
			local enabled, power = Spring.GetUnitShieldState(id)
			if enabled then rows[#rows + 1] = string.format("[%d,%d,%.9g]", index - 1, enabled, power) end
		end
	end
	if #rows > 0 then extra = extra .. string.format(',"sh":[%s]', table.concat(rows, ",")) end
	-- "uv": a row per scenario unit with what aiming at it goes by: [index,
	-- front x y z, up x y z, right x y z, mid x y z, aim x y z]
	rows = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) then
			-- (three tables: front, up, right)
			local fv, uv, rv = Spring.GetUnitVectors(id)
			local _, _, _, mx, my, mz, ax, ay, az = Spring.GetUnitPosition(id, true, true)
			if type(fv) == "table" and type(uv) == "table" and type(rv) == "table" and mx and ax then
				rows[#rows + 1] = string.format("[%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]", index - 1,
					fv[1], fv[2], fv[3], uv[1], uv[2], uv[3], rv[1], rv[2], rv[3], mx, my, mz, ax, ay, az)
			end
		end
	end
	if #rows > 0 then extra = extra .. string.format(',"uv":[%s]', table.concat(rows, ",")) end
	if scenarioFrame == 0 then
		for _, w in ipairs(scenario.featureWatch or {}) do
			for _, fid in ipairs(Spring.GetFeaturesInCylinder(w.x, w.z, w.r)) do combatWatchFeature(fid) end
		end
	else
		for _, fid in ipairs(Spring.GetAllFeatures()) do
			if not featureState[fid] then combatWatchFeature(fid) end
		end
	end
	rows = {}
	table.sort(combatFeatureList)
	for _, fid in ipairs(combatFeatureList) do
		if Spring.ValidFeatureID(fid) then
			local health = Spring.GetFeatureHealth(fid)
			local x, y, z = Spring.GetFeaturePosition(fid)
			local vx, vy, vz = Spring.GetFeatureVelocity(fid)
			local metal, _, _, _, reclaimLeft = Spring.GetFeatureResources(fid)
			rows[#rows + 1] = string.format("[%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%.9g,%.9g]", fid, (health or 0) * 1024,
				x or 0, y or 0, z or 0, vx or 0, vy or 0, vz or 0, Spring.GetFeatureHeading(fid) or 0,
				(reclaimLeft or 1) * 1048576, metal or 0)
		end
	end
	if #rows > 0 then extra = extra .. string.format(',"fh":[%s]', table.concat(rows, ",")) end
	rows = {}
	local projectiles = Spring.GetProjectilesInRectangle(0, 0, Game.mapSizeX, Game.mapSizeZ, false, false) or {}
	table.sort(projectiles)
	for _, pid in ipairs(projectiles) do
		local x, y, z = Spring.GetProjectilePosition(pid)
		local vx, vy, vz = Spring.GetProjectileVelocity(pid)
		if x then
			rows[#rows + 1] = string.format("[%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d]", pid, Spring.GetProjectileDefID(pid) or -1,
				x, y, z, vx or 0, vy or 0, vz or 0, Spring.GetProjectileOwnerID(pid) or -1)
		end
	end
	if #rows > 0 then extra = extra .. string.format(',"pj":[%s]', table.concat(rows, ",")) end
	return extra
end

local function orderOpts(order)
	local opts = {}
	if order.shift then opts[#opts + 1] = "shift" end
	if order.meta then opts[#opts + 1] = "meta" end
	if order.ctrl then opts[#opts + 1] = "ctrl" end
	if order.alt then opts[#opts + 1] = "alt" end
	if order.right then opts[#opts + 1] = "right" end
	return opts
end

local OPT_BITS = {meta = 4, right = 16, shift = 32, ctrl = 64, alt = 128}

-- A scenario order as (command id, parameters, option words); nil when it
-- names something that does not exist. `id` is the unit it is for.
local function orderCommand(order, id)
	local opts = orderOpts(order)
	if order.cmd == "produce" then
		return -UnitDefNames[order.def].id, {}, opts
	elseif order.cmd == "repeat" then
		return CMD.REPEAT, {order.on and 1 or 0}, {}
	elseif order.cmd == "wait" then
		return CMD.WAIT, {}, order.shift and {"shift"} or {}
	elseif order.cmd == "move" or order.cmd == "fight" or order.cmd == "patrol" then
		local y = order.y or Spring.GetGroundHeight(order.x, order.z)
		local cmd = (order.cmd == "move" and CMD.MOVE) or (order.cmd == "fight" and CMD.FIGHT) or CMD.PATROL
		return cmd, {order.x, y, order.z}, opts
	elseif order.cmd == "stop" then
		return CMD.STOP, {}, opts
	elseif order.cmd == "areaattack" then
		return CMD.AREA_ATTACK, {order.x, Spring.GetGroundHeight(order.x, order.z), order.z, order.r or 200}, opts
	elseif order.cmd == "loadunits" and order.area then
		return CMD.LOAD_UNITS, {order.area.x, Spring.GetGroundHeight(order.area.x, order.area.z), order.area.z, order.area.r}, opts
	elseif order.cmd == "loadunits" or order.cmd == "loadonto" then
		local target = order.created and createdIds[order.created + 1] or unitIds[(order.target or -1) + 1]
		if not target then return nil end
		return (order.cmd == "loadonto") and CMD.LOAD_ONTO or CMD.LOAD_UNITS, {target}, opts
	elseif order.cmd == "unloadunits" or order.cmd == "unloadunit" then
		-- x, z, r[, facing]; without r a single UNLOAD_UNIT (x, y, z[, unit])
		local params = {order.x, Spring.GetGroundHeight(order.x, order.z), order.z}
		if order.r then params[4] = order.r; params[5] = order.facing
		elseif order.target then params[4] = unitIds[order.target + 1] end
		return (order.cmd == "unloadunit") and CMD.UNLOAD_UNIT or CMD.UNLOAD_UNITS, params, opts
	elseif order.cmd == "idlemode" then
		return CMD.IDLEMODE, {order.state or 0}, {}
	elseif order.cmd == "movestate" then
		return CMD.MOVE_STATE, {order.state or 0}, {}
	elseif order.cmd == "firestate" then
		return CMD.FIRE_STATE, {order.state or 0}, {}
	elseif order.cmd == "build" then
		local y = Spring.GetGroundHeight(order.x, order.z)
		return -UnitDefNames[order.def].id, {order.x, y, order.z, order.facing or 0}, opts
	elseif (order.cmd == "repair" or order.cmd == "reclaim") and order.area then
		-- the area form: position and radius
		local y = Spring.GetGroundHeight(order.area.x, order.area.z)
		return (order.cmd == "repair") and CMD.REPAIR or CMD.RECLAIM, {order.area.x, y, order.area.z, order.area.r}, opts
	elseif order.cmd == "repair" or order.cmd == "guard" or (order.cmd == "reclaim" and not order.feature) then
		local target = order.created and createdIds[order.created + 1] or unitIds[(order.target or -1) + 1]
		local cmd = (order.cmd == "repair" and CMD.REPAIR) or (order.cmd == "guard" and CMD.GUARD) or CMD.RECLAIM
		if not target then return nil end
		return cmd, {target}, opts
	elseif order.cmd == "reclaim" then
		-- the feature nearest the given spot; a command names it as id + Game.maxUnits
		local best, bestDist
		for _, fid in ipairs(Spring.GetAllFeatures()) do
			local fx, _, fz = Spring.GetFeaturePosition(fid)
			local d = (fx - order.feature.x) ^ 2 + (fz - order.feature.z) ^ 2
			if not best or d < bestDist then best, bestDist = fid, d end
		end
		if not best then return nil end
		return CMD.RECLAIM, {best + Game.maxUnits}, opts
	elseif order.cmd == "onoff" then
		return CMD.ONOFF, {order.on and 1 or 0}, {}
	elseif order.cmd == "selfd" then
		return CMD.SELFD, {}, opts
	elseif order.cmd == "raw" then
		-- any order by its id; "target" / "created" put a unit's id in front
		local params = {}
		local target = order.created and createdIds[order.created + 1] or (order.target and unitIds[order.target + 1])
		if target then params[1] = target end
		for _, v in ipairs(order.params or {}) do params[#params + 1] = v end
		return order.id, params, opts
	elseif order.cmd == "stockpile" then
		return CMD.STOCKPILE, {}, opts
	elseif order.cmd == "attack" or order.cmd == "manualfire" then
		-- "manualfire": CMD_MANUALFIRE (105, the D-gun), same parameters as ATTACK
		local cmdId = (order.cmd == "manualfire") and CMD.MANUALFIRE or CMD.ATTACK
		if order.target ~= nil or order.created ~= nil then
			local target = order.created and createdIds[order.created + 1] or unitIds[order.target + 1]
			if not target then return nil end
			return cmdId, {target}, opts
		end
		return cmdId, {order.x, Spring.GetGroundHeight(order.x, order.z), order.z}, opts
	elseif order.cmd == "insert" then
		-- CMD_INSERT at a queue index: {index, id, option bits, params...}, with alt
		local cmd, params, words = orderCommand(order.order, id)
		if not cmd then return nil end
		local bits = 0
		for _, w in ipairs(words) do bits = bits + (OPT_BITS[w] or 0) end
		local out = {order.pos or 0, cmd, bits}
		for _, v in ipairs(params) do out[#out + 1] = v end
		return CMD.INSERT, out, {"alt"}
	elseif order.cmd == "remove" then
		-- CMD_REMOVE: every order with that id (alt), or the k-th queued order by its tag
		if order.id then return CMD.REMOVE, {order.id}, {"alt"} end
		local queue = Spring.GetUnitCommands(id, -1) or {}
		local entry = queue[(order.queueIndex or -1) + 1]
		return CMD.REMOVE, {entry and entry.tag or 0}, {}
	end
	return nil
end

local function issueOrders(scenarioFrame, engineFrame)
	for _, order in ipairs(scenario.orders or {}) do
		if order.frame == scenarioFrame then
			local id = order.unitCreated and createdIds[order.unitCreated + 1] or unitIds[(order.unit or -1) + 1]
			if id then
				if order.cmd == "resign" then
					-- the player becomes a spectator (TEAMMSG_RESIGN)
					Spring.SendCommands("spectator")
				elseif order.cmd == "halfhealth" or order.cmd == "reducewrecks" or order.cmd == "loadmissiles" then
					-- BAR's cmd_dev_helpers (cheats on): every unit's health
					-- halved; every wreck and heap damaged by its own health;
					-- every stockpile set to max(5, the number queued)
					Spring.SendCommands("luarules " .. order.cmd)
				elseif order.cmd == "shareunit" then
					-- what the game's share window does with selected units
					-- (NETMSG_SHARE); on the next frame's net messages
					Spring.SelectUnitArray({id})
					Spring.ShareResources(order.team, "units")
					Spring.SelectUnitArray({})
				elseif order.cmd == "shareres" then
					Spring.ShareResources(order.team, order.res, order.amount)
				elseif order.cmd == "destroy" then
					-- the engine's cheat command /remove: KillUnit without a
					-- death sequence, so the unit is deleted on the next
					-- frame. It acts on the selected units.
					Spring.SelectUnitArray({id})
					Spring.SendCommands("remove")
					Spring.SelectUnitArray({})
				else
					local cmd, params, opts = orderCommand(order, id)
					if cmd then
						Spring.GiveOrderToUnit(id, cmd, params, opts)
						-- the engine frame the order reaches the unit on (widget:UnitCommand)
						awaitingArrival[#awaitingArrival + 1] = {entry = #orderLog + 1, id = id, cmdID = cmd}
					end
				end
				orderLog[#orderLog + 1] = {unit = order.unit, cmd = order.cmd, scenarioFrame = scenarioFrame, issuedEngineFrame = engineFrame}
			end
		end
	end
end

-- "qp" (scenario.unitProbes = [[x, z, radius], ...]): the ids of
-- Spring.GetUnitsInCylinder around each probe, in its order, on the frames
-- where any of them changed (the order of the quad field's cells).
local lastProbes
local function probeRows()
	local rows = {}
	for i, p in ipairs(scenario.unitProbes) do
		rows[i] = "[" .. table.concat(Spring.GetUnitsInCylinder(p[1], p[2], p[3]), ",") .. "]"
	end
	local text = table.concat(rows, ",")
	if text == lastProbes then return "" end
	lastProbes = text
	return ',"qp":[' .. text .. "]"
end

-- "cq" (scenario.queues = true): a row per scenario unit that is not a
-- factory: [index, move state, repeat, [queued order ids], [the front order's
-- parameters]].
local function queueRows()
	local rows = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) and not UnitDefs[Spring.GetUnitDefID(id)].isFactory then
			local states = Spring.GetUnitStates(id) or {}
			local ids, params = {}, {}
			local queue = Spring.GetUnitCommands(id, -1) or {}
			for n, cmd in ipairs(queue) do
				ids[#ids + 1] = tostring(cmd.id)
				if n == 1 then
					for _, p in ipairs(cmd.params or {}) do params[#params + 1] = string.format("%.9g", p) end
				end
			end
			rows[#rows + 1] = string.format("[%d,%d,%d,[%s],[%s]]", index - 1, states.movestate or -1, states["repeat"] and 1 or 0,
				table.concat(ids, ","), table.concat(params, ","))
		end
	end
	return string.format(',"cq":[%s]', table.concat(rows, ","))
end

-- Feature state as the movement code sees it: where it is and whether it is on
-- the blocking map and collidable.
featureState = {}

local function readFeature(fid)
	local x, y, z = Spring.GetFeaturePosition(fid)
	local blocking, collidable = Spring.GetFeatureBlocking(fid)
	local fdef = FeatureDefs[Spring.GetFeatureDefID(fid)]
	return {id = fid, def = fdef and fdef.name or "", x = x, y = y, z = z,
		heading = Spring.GetFeatureHeading(fid) or 0,
		blocking = blocking and true or false, collidable = collidable and true or false}
end

local function snapshotFeatures()
	local list = {}
	featureState = {}
	for _, fid in ipairs(Spring.GetAllFeatures()) do
		local f = readFeature(fid)
		featureState[fid] = f
		list[#list + 1] = {id = fid, def = f.def, x = string.format("%.9g", f.x), y = string.format("%.9g", f.y),
			z = string.format("%.9g", f.z), heading = f.heading, blocking = f.blocking, collidable = f.collidable}
	end
	table.sort(list, function(a, b) return a.id < b.id end)
	return list
end

-- Changes since the last frame: [id, "gone"], [id, "new", def, x, y, z,
-- blocking, collidable] or [id, "state", blocking, collidable].
local function featureChanges()
	local events = {}
	local seen = {}
	local all = Spring.GetAllFeatures()
	table.sort(all)
	for _, fid in ipairs(all) do
		seen[fid] = true
		local old = featureState[fid]
		if not old then
			local f = readFeature(fid)
			featureState[fid] = f
			events[#events + 1] = string.format('[%d,"new","%s",%.9g,%.9g,%.9g,%d,%d]', fid, f.def, f.x, f.y, f.z,
				f.blocking and 1 or 0, f.collidable and 1 or 0)
		else
			local blocking, collidable = Spring.GetFeatureBlocking(fid)
			blocking = blocking and true or false
			collidable = collidable and true or false
			if blocking ~= old.blocking or collidable ~= old.collidable then
				old.blocking, old.collidable = blocking, collidable
				events[#events + 1] = string.format('[%d,"state",%d,%d]', fid, blocking and 1 or 0, collidable and 1 or 0)
			end
		end
	end
	local gone = {}
	for fid in pairs(featureState) do
		if not seen[fid] then gone[#gone + 1] = fid end
	end
	table.sort(gone)
	for _, fid in ipairs(gone) do
		featureState[fid] = nil
		events[#events + 1] = string.format('[%d,"gone"]', fid)
	end
	return events
end

-- The route each unit is following, written whenever it changes:
-- [unit index, [[x, y, z], ...]] (empty when it has none).
local lastUnitPath = {}

local function unitPathChanges()
	local out = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		local key = ""
		local parts = {}
		if id and Spring.ValidUnitID(id) then
			local wps = Spring.GetUnitEstimatedPath(id)
			if type(wps) == "table" then
				for i = 1, #wps do
					parts[#parts + 1] = string.format("[%.9g,%.9g,%.9g]", wps[i][1], wps[i][2], wps[i][3])
				end
			end
		end
		key = table.concat(parts, ",")
		if key ~= (lastUnitPath[index] or "") then
			lastUnitPath[index] = key
			out[#out + 1] = string.format("[%d,[%s]]", index - 1, key)
		end
	end
	do
		-- created units with a move class, as 1000 + creation order
		for k = 1, (scenario.factories and #createdIds or 0) do
			local id = createdIds[k]
			if Spring.ValidUnitID(id) and isMobileDef(Spring.GetUnitDefID(id)) then
				local parts = {}
				local wps = Spring.GetUnitEstimatedPath(id)
				if type(wps) == "table" then
					for i = 1, #wps do
						parts[#parts + 1] = string.format("[%.9g,%.9g,%.9g]", wps[i][1], wps[i][2], wps[i][3])
					end
				end
				local key = table.concat(parts, ",")
				if key ~= (lastUnitPath[1000 + k] or "") then
					lastUnitPath[1000 + k] = key
					out[#out + 1] = string.format("[%d,[%s]]", 1000 + k - 1, key)
				end
			end
		end
	end
	return out
end

-- Economy rows, written when the scenario asks for them ("economy"):
-- "t": per readable team [team, then for metal and for energy: current,
--      storage, pull, income, expense, share level, sent, received, excess]
--      (Spring.GetTeamResources; pull/income/expense are the previous
--      team interval's totals),
-- "ue": per unit [index, activated, metalMake, metalUse, energyMake,
--      energyUse, metalExtract, metalStorage, energyStorage],
-- "w": the wind strength.
local function economyRows()
	local teams = {}
	local list = Spring.GetTeamList()
	table.sort(list)
	for _, team in ipairs(list) do
		local m = {Spring.GetTeamResources(team, "metal")}
		local e = {Spring.GetTeamResources(team, "energy")}
		if #m >= 9 and #e >= 9 then
			local parts = {tostring(team)}
			for i = 1, 9 do parts[#parts + 1] = string.format("%.9g", m[i]) end
			for i = 1, 9 do parts[#parts + 1] = string.format("%.9g", e[i]) end
			teams[#teams + 1] = "[" .. table.concat(parts, ",") .. "]"
		end
	end
	local units = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) then
			local mm, mu, em, eu = Spring.GetUnitResources(id)
			local ms, es = 0, 0
			if Spring.GetUnitStorage then ms, es = Spring.GetUnitStorage(id) end
			units[#units + 1] = string.format("[%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]", index - 1,
				Spring.GetUnitIsActive(id) and 1 or 0, mm or 0, mu or 0, em or 0, eu or 0,
				Spring.GetUnitMetalExtraction(id) or 0, ms or 0, es or 0)
		end
	end
	local _, _, _, windStrength = Spring.GetWind()
	return string.format(',"t":[%s],"ue":[%s],"w":%.9g', table.concat(teams, ","), table.concat(units, ","), windStrength or 0)
end

-- ---- aircraft (scenario.air = true) ----------------------------------------
-- "av": a row per aircraft, the scenario's and created ones (1000 + creation
-- order): [key, aircraft state (0 landed .. 5 hovering, AAirMoveType's order),
-- wanted height, bank * 2^20, pitch * 2^20, position x y z, velocity x y z
-- * 2^10, then front, up and right vectors * 2^20, mid position x y z, goal x
-- y z, queued orders]. The scaling is exact; this Lua prints nine decimals.
local AIR_STATES = {landed = 0, flying = 1, landing = 2, crashing = 3, takeoff = 4, hovering = 5}

local function airRows()
	local rows = {}
	local function airRow(key, id)
		if not (id and Spring.ValidUnitID(id)) then return end
		local ud = UnitDefs[Spring.GetUnitDefID(id) or -1]
		if not (ud and ud.canFly) then return end
		local mt = Spring.GetUnitMoveTypeData(id) or {}
		local fv, uv, rv = Spring.GetUnitVectors(id)
		local x, y, z, mx, my, mz = Spring.GetUnitPosition(id, true)
		local vx, vy, vz = Spring.GetUnitVelocity(id)
		local S, V = 1048576, 1024
		rows[#rows + 1] = string.format("[%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d]",
			key, AIR_STATES[mt.aircraftState or ""] or -1, mt.wantedHeight or 0, (mt.currentBank or 0) * S, (mt.currentPitch or 0) * S,
			x, y, z, vx * V, vy * V, vz * V, fv[1] * S, fv[2] * S, fv[3] * S, uv[1] * S, uv[2] * S, uv[3] * S, rv[1] * S, rv[2] * S, rv[3] * S,
			mx, my, mz, mt.goalx or 0, mt.goaly or 0, mt.goalz or 0, Spring.GetUnitCommandCount(id) or 0)
	end
	for index = 1, #scenario.units do airRow(index - 1, unitIds[index]) end
	for k = 1, #createdIds do airRow(1000 + k - 1, createdIds[k]) end
	local probe = ""
	-- scenario.airProbe = {x, z}: what stands on the squares there (for a landing spot)
	if type(scenario.airProbe) == "table" then
		local x, z = scenario.airProbe[1], scenario.airProbe[2]
		local kind, id = Spring.GetGroundBlocked(x - 24, z - 24, x + 24, z + 24)
		local _, _, _, slope = Spring.GetGroundNormal(x, z)
		probe = string.format(',"ap":["%s","%s",%.9g,%.9g]', tostring(kind), tostring(id), (slope or -1) * 1024, Spring.GetGroundHeight(x, z))
	end
	return (#rows > 0 and string.format(',"av":[%s]', table.concat(rows, ",")) or "") .. probe
end

-- "tr" (scenario.transports = true): a row per scenario unit the widget can
-- ask about: [key, the unit it is carried by (-1 none), what it carries...]
-- (engine ids)
local function transportRows()
	local rows = {}
	local function row(key, id)
		if not (id and Spring.ValidUnitID(id)) then return end
		local cargo = Spring.GetUnitIsTransporting(id) or {}
		rows[#rows + 1] = string.format("[%d,%d%s%s]", key, Spring.GetUnitTransporter(id) or -1, #cargo > 0 and "," or "", table.concat(cargo, ","))
	end
	for index = 1, #scenario.units do row(index - 1, unitIds[index]) end
	for k = 1, #createdIds do row(1000 + k - 1, createdIds[k]) end
	return #rows > 0 and string.format(',"tr":[%s]', table.concat(rows, ",")) or ""
end

-- scenario.probe = "return ...": a debugging chunk run every frame, its result
-- in the row as "pr" (a string), before scenario frame 0 in the log; the native
-- runner's BARSIM_LUA_FRAME_EVAL runs the same chunk. An error is the result
-- (pcall's message). Recoil's Spring.GetUnitWeaponState takes no "angleGood" key
-- and answers nothing for a key it does not know, which tostring() turns into an
-- error: call it without a key for angleGood, loaded, reloadFrame, salvoLeft and
-- numStockpiled (XP-8)
local probeChunk
local function probeRow()
	if type(scenario.probe) ~= "string" then return "" end
	if not probeChunk then
		local err
		probeChunk, err = loadstring(scenario.probe)
		if not probeChunk then log("probe: " .. tostring(err)); scenario.probe = nil; return "" end
		setfenv(probeChunk, getfenv(1))
	end
	local ok, result = pcall(probeChunk)
	if result == nil then return "" end
	return string.format(',"pr":%q', (tostring(result):gsub("[^%w%p ]", " ")))
end

-- scenario.smoothMesh = {frames = {...}, offset = {x, z}}: Spring.GetSmoothMeshHeight
-- every 16 elmos from that offset over the whole map, as smoothmesh_<frame>.f32
local function dumpSmoothMesh(scenarioFrame)
	local spec = scenario.smoothMesh
	if not spec then return end
	for _, f in ipairs(spec.frames or {}) do
		if f == scenarioFrame then
			local ox, oz = (spec.offset or {})[1] or 0, (spec.offset or {})[2] or 0
			local rows = {}
			for z = oz, Game.mapSizeZ - 1, 16 do
				local row = {}
				for x = ox, Game.mapSizeX - 1, 16 do row[#row + 1] = Spring.GetSmoothMeshHeight(x, z) end
				rows[#rows + 1] = VFS.PackF32(row)
			end
			writeFile(string.format("smoothmesh_%d.f32", f), table.concat(rows))
		end
	end
end

local function recordFrame(scenarioFrame)
	dumpSmoothMesh(scenarioFrame)
	local rows = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) then
			local x, y, z = Spring.GetUnitPosition(id)
			local vx, vy, vz = Spring.GetUnitVelocity(id)
			local heading = Spring.GetUnitHeading(id)
			local health, _, _, _, buildProgress = Spring.GetUnitHealth(id)
			rows[#rows + 1] = string.format("[%d,%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%.9g,%.9g]",
				index - 1, Spring.GetUnitDefID(id), Spring.GetUnitTeam(id), x, y, z, vx or 0, vy or 0, vz or 0,
				heading or 0, health or 0, buildProgress or 1)
		end
	end
	for k = 1, (scenario.factories and #createdIds or 0) do
		local id = createdIds[k]
		if Spring.ValidUnitID(id) and isMobileDef(Spring.GetUnitDefID(id)) then
			local x, y, z = Spring.GetUnitPosition(id)
			local vx, vy, vz = Spring.GetUnitVelocity(id)
			local heading = Spring.GetUnitHeading(id)
			local health, _, _, _, buildProgress = Spring.GetUnitHealth(id)
			rows[#rows + 1] = string.format("[%d,%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%.9g,%.9g]",
				1000 + k - 1, Spring.GetUnitDefID(id), Spring.GetUnitTeam(id), x, y, z, vx or 0, vy or 0, vz or 0,
				heading or 0, health or 0, buildProgress or 1)
		end
	end
	-- (before featureChanges: it tells new features by their absence there)
	local combat = scenario.combat and combatRows(scenarioFrame) or ""
	local fe = (scenarioFrame > 0) and featureChanges() or {}
	local extra = ""
	if #fe > 0 then extra = extra .. string.format(',"fe":[%s]', table.concat(fe, ",")) end
	local up = unitPathChanges()
	if #up > 0 then extra = extra .. string.format(',"up":[%s]', table.concat(up, ",")) end
	if scenario.economy then extra = extra .. economyRows() end
	if scenario.construction then extra = extra .. constructionRows() end
	if scenario.queues then extra = extra .. queueRows() end
	if scenario.unitProbes then extra = extra .. probeRows() end
	if scenario.factories then extra = extra .. factoryRows() end
	if scenario.pieces then extra = extra .. pieceRecord() end
	extra = extra .. matchEndRows()
	extra = extra .. combat
	if scenario.los then extra = extra .. losRows(scenarioFrame) end
	if scenario.air then extra = extra .. airRows() end
	if scenario.transports then extra = extra .. transportRows() end
	if scenario.probe then extra = extra .. probeRow() end
	traceLines[#traceLines + 1] = string.format('{"f":%d,"u":[%s]%s}', scenarioFrame, table.concat(rows, ","), extra)
	if #traceLines >= 500 then
		writeFile("trace_rows.part", table.concat(traceLines, "\n") .. "\n", "ab")
		traceFlushed = traceFlushed + #traceLines
		traceLines = {}
	end
end

-- What the native run needs to reproduce the engine's update phases: several
-- rules are staggered by (frame + unit id), and slow updates go by a unit's
-- place in creation order. Taken at scenario frame 0.
local startState

-- ---- line of sight (scenario.los = true, or a table with "grid") -----------
-- The match keeps its fog of war (no /globallos). Best recorded as a
-- spectator ("spectate": true), who may ask for any ally team's view:
-- "lu": a row per scenario unit [index, cloaked, position error vector x y z,
--   then the raw losStatus of every ally team in "la" order];
-- "la": the ally teams (first line only); "lr": their radar error sizes;
-- "lg": [ally team, string] whenever that ally team's sample grid changed:
--   one hex digit per grid point, bits 1 = LOS, 2 = air LOS, 4 = radar,
--   8 = jammed (Spring.GetPositionLosState, Spring.IsPosInAirLos at ground
--   height); the grid is scenario.los.grid = {x0, z0, x1, z1, step};
-- "le": [type, unit id, ally team] for every LOS call-in since the last
--   line: 0 UnitEnteredLos, 1 UnitLeftLos, 2 UnitEnteredRadar, 3
--   UnitLeftRadar, 4 UnitCloaked, 5 UnitDecloaked, 6 UnitSeismicPing. (BAR's
--   widget handler passes a widget no ally team for the first four: -2.)
local losEvents = {}
local losGridLast = {}
local losAllyTeams

local function losEvent(kind, unitID, allyTeam)
	if scenario and scenario.los then losEvents[#losEvents + 1] = string.format("[%d,%d,%d]", kind, unitID or -1, allyTeam or -1) end
end
function widget:UnitEnteredLos(unitID, unitTeam, allyTeam) losEvent(0, unitID, allyTeam or -2) end
function widget:UnitLeftLos(unitID, unitTeam, allyTeam) losEvent(1, unitID, allyTeam or -2) end
function widget:UnitEnteredRadar(unitID, unitTeam, allyTeam) losEvent(2, unitID, allyTeam or -2) end
function widget:UnitLeftRadar(unitID, unitTeam, allyTeam) losEvent(3, unitID, allyTeam or -2) end
function widget:UnitCloaked(unitID) losEvent(4, unitID, -1) end
function widget:UnitDecloaked(unitID) losEvent(5, unitID, -1) end
function widget:UnitSeismicPing(x, y, z, strength, allyTeam, unitID) losEvent(6, unitID, allyTeam) end

function losRows(scenarioFrame)
	local extra = ""
	local _, fullView = Spring.GetSpectatingState()
	if not losAllyTeams then
		losAllyTeams = {}
		if fullView then
			for _, at in ipairs(Spring.GetAllyTeamList()) do losAllyTeams[#losAllyTeams + 1] = at end
			table.sort(losAllyTeams)
		else
			losAllyTeams[1] = Spring.GetMyAllyTeamID()
		end
		extra = extra .. string.format(',"la":[%s]', table.concat(losAllyTeams, ","))
	end
	local rows = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		if id and Spring.ValidUnitID(id) then
			local ex, ey, ez = Spring.GetUnitPosErrorParams(id)
			local row = string.format("[%d,%d,%.9g,%.9g,%.9g", index - 1, Spring.GetUnitIsCloaked(id) and 1 or 0, ex or 0, ey or 0, ez or 0)
			for _, at in ipairs(losAllyTeams) do
				row = row .. "," .. tostring(Spring.GetUnitLosState(id, at, true) or -1)
			end
			rows[#rows + 1] = row .. "]"
		end
	end
	extra = extra .. string.format(',"lu":[%s]', table.concat(rows, ","))
	rows = {}
	for _, at in ipairs(losAllyTeams) do rows[#rows + 1] = string.format("%.9g", Spring.GetRadarErrorParams(at) or -1) end
	extra = extra .. string.format(',"lr":[%s]', table.concat(rows, ","))
	local grid = type(scenario.los) == "table" and scenario.los.grid
	if grid then
		rows = {}
		for _, at in ipairs(losAllyTeams) do
			local digits = {}
			for z = grid[2], grid[4], grid[5] do
				for x = grid[1], grid[3], grid[5] do
					local y = Spring.GetGroundHeight(x, z)
					local _, inLos, inRadar, inJammer = Spring.GetPositionLosState(x, y, z, at)
					local inAirLos = Spring.IsPosInAirLos(x, y, z, at)
					digits[#digits + 1] = string.format("%x", (inLos and 1 or 0) + (inAirLos and 2 or 0) + (inRadar and 4 or 0) + (inJammer and 8 or 0))
				end
			end
			local s = table.concat(digits)
			if losGridLast[at] ~= s then
				losGridLast[at] = s
				rows[#rows + 1] = string.format('[%d,"%s"]', at, s)
			end
		end
		if #rows > 0 then extra = extra .. string.format(',"lg":[%s]', table.concat(rows, ",")) end
	end
	if #losEvents > 0 then
		extra = extra .. string.format(',"le":[%s]', table.concat(losEvents, ","))
		losEvents = {}
	end
	return extra
end

local function captureStartState()
	local inScenario = {}
	local ids = {}
	local moveTypes = {}
	for index = 1, #scenario.units do
		local id = unitIds[index]
		inScenario[id] = true
		ids[index] = id
		local mt = Spring.GetUnitMoveTypeData and Spring.GetUnitMoveTypeData(id) or {}
		local picked = {}
		for k, v in pairs(mt) do
			local tv = type(v)
			if tv == "number" or tv == "boolean" or tv == "string" then picked[tostring(k)] = v end
		end
		moveTypes[index] = picked
	end
	local others = {}
	local allyTeams = {}
	for _, uid in ipairs(Spring.GetAllUnits()) do
		local team = Spring.GetUnitTeam(uid)
		allyTeams[tostring(team)] = Spring.GetUnitAllyTeam(uid)
		if not inScenario[uid] then
			local x, y, z = Spring.GetUnitPosition(uid)
			others[#others + 1] = {id = uid, def = UnitDefs[Spring.GetUnitDefID(uid)].name, team = team,
				x = string.format("%.9g", x), y = string.format("%.9g", y), z = string.format("%.9g", z),
				heading = Spring.GetUnitHeading(uid)}
		end
	end
	table.sort(others, function(a, b) return a.id < b.id end)
	-- every unit id in the engine's own order (creation order): slow updates
	-- go round in it, so resource totals depend on it
	local unitOrder = {}
	for _, uid in ipairs(Spring.GetAllUnits()) do unitOrder[#unitOrder + 1] = uid end
	local createdFrames = {}
	for index = 1, #scenario.units do createdFrames[index] = unitCreatedFrame[index] or -1 end
	startState = {unitIds = ids, others = others, allyTeams = allyTeams, moveTypes = moveTypes, features = snapshotFeatures(),
		unitOrder = unitOrder, createdFrames = createdFrames}
	if scenario.pieces then startState.pieces = pieceInfoAtStart(ids) end
	-- CTeam::maxUnits per team as the scenario starts (a team that dies
	-- during the run ends with a limit of 0)
	startState.teamMaxUnits = {}
	for _, team in ipairs(Spring.GetTeamList()) do
		local limit = Spring.GetTeamMaxUnits and Spring.GetTeamMaxUnits(team)
		if limit then startState.teamMaxUnits[tostring(team)] = limit end
	end
end

-- ---- how the map's features settle -----------------------------------------
-- BAR maps create their features above the ground; they fall during the
-- first frames of the match. Sampled at the start of every engine frame up to
-- SETTLE_PROBE_FRAMES: [feature id, number of frames on which its height
-- changed, height when first seen, height at the end].
local SETTLE_PROBE_FRAMES = 40
local settleProbe = {}
local settleFirstFrame

local function probeFeatureSettle(n)
	if n > SETTLE_PROBE_FRAMES then return end
	settleFirstFrame = settleFirstFrame or n
	for _, fid in ipairs(Spring.GetAllFeatures()) do
		local _, y = Spring.GetFeaturePosition(fid)
		local st = settleProbe[fid]
		if not st then
			settleProbe[fid] = {0, y, y}
		elseif y ~= st[3] then
			st[1] = st[1] + 1
			st[3] = y
		end
	end
end

local function featureSettleRows()
	local ids = {}
	for fid in pairs(settleProbe) do ids[#ids + 1] = fid end
	table.sort(ids)
	local parts = {}
	for i, fid in ipairs(ids) do
		local st = settleProbe[fid]
		parts[i] = string.format("[%d,%d,%.9g,%.9g]", fid, st[1], st[2], st[3])
	end
	return "[" .. table.concat(parts, ",") .. "]"
end

local function finishTrace()
	local header = encode({
		schema = "barsim.trace.v1",
		source = "recoil_oracle",
		frames = scenario.frames,
		startEngineFrame = startFrame,
		orders = orderLog,
		map = Game.mapName,
		unitIds = startState and startState.unitIds or {},
		others = startState and startState.others or {},
		allyTeams = startState and startState.allyTeams or {},
		moveTypes = startState and startState.moveTypes or {},
		unitOrder = startState and startState.unitOrder or {},
		features = startState and startState.features or {},
		pieces = startState and startState.pieces or nil,
		createdFrames = startState and startState.createdFrames or {},
		holdOrdersEngineFrame = holdOrdersFrame or -1,
		settleFirstFrame = settleFirstFrame or -1,
		gravity = Game.gravity,
		waterDamage = Game.waterDamage,   -- the match's (map options can change it)
		windStart = windStart,
		spawnWarpInFrame = Game.spawnWarpInFrame,
		maxUnits = Game.maxUnits,
		teamMaxUnits = (function()
			-- CTeam::maxUnits per team, where the widget may read it
			if startState and startState.teamMaxUnits and next(startState.teamMaxUnits) then return startState.teamMaxUnits end
			local out = {}
			for _, team in ipairs(Spring.GetTeamList()) do
				local limit = Spring.GetTeamMaxUnits and Spring.GetTeamMaxUnits(team)
				if limit then out[tostring(team)] = limit end
			end
			return out
		end)(),
	})
	-- (written as text: the rows are too many for the encoder's liking)
	header = header:sub(1, -2) .. ',"featureSettle":' .. featureSettleRows() .. "}"
	writeFile("trace.jsonl", header .. "\n")
	header = nil
	if traceFlushed > 0 then
		local part = io.open(OUT .. "trace_rows.part", "rb")
		while part do
			local block = part:read(4 * 1024 * 1024)
			if not block then break end
			writeFile("trace.jsonl", block, "ab")
			block = nil
			collectgarbage("collect")
		end
		if part then part:close() end
	end
	if #traceLines > 0 then writeFile("trace.jsonl", table.concat(traceLines, "\n") .. "\n", "ab") end
	log(string.format("trace written: %d frames, %d units", traceFlushed + #traceLines, #scenario.units))
end

-- ---- driver ---------------------------------------------------------------

local function quit()
	done = true
	writeFile("done.txt", "ok\n")
	Spring.SendCommands("quitforce")
end

function widget:Initialize()
	Spring.CreateDir(OUT)
	log("mode=" .. MODE)
	-- the wind the match starts with: its direction is drawn while the map
	-- loads, before the match seeds the synced random stream
	if Spring.GetWind then
		local wx, wy, wz = Spring.GetWind()
		windStart = {wx or 0, wz or 0, Spring.GetGameFrame()}
	end
	if MODE == "trace" then
		scenario = loadScenario()
		if not scenario then
			writeFile("error.txt", "scenario unreadable\n")
			quit()
		end
	elseif MODE ~= "export" and MODE ~= "paths" then
		widgetHandler:RemoveWidget()
	end
end

function widget:GameFrame(n)
	if done then return end

	if MODE == "export" then
		if n == SETUP_FRAME then
			local ok, err = pcall(function()
				exportDefs()
				-- (after exportDefs: it reads the unit files' weapon tags)
				local okCombat, errCombat = pcall(exportCombatDefs)
				if not okCombat then log("combat defs export failed: " .. tostring(errCombat)) end
				exportMap()
			end)
			if not ok then
				log("export failed: " .. tostring(err))
				writeFile("error.txt", tostring(err) .. "\n")
			end
			quit()
		end
		return
	end

	if MODE == "paths" then
		if n == (tonumber(Spring.GetConfigString("BarSimOraclePathFrame", "")) or SETUP_FRAME) then
			local ok, err = pcall(exportPaths)
			if not ok then
				log("paths failed: " .. tostring(err))
				writeFile("error.txt", tostring(err) .. "\n")
			end
			quit()
		end
		return
	end

	if MODE ~= "trace" then return end
	local ok, err = pcall(function()
		probeFeatureSettle(n)
		-- the debugging probe before scenario frame 0, where there are no rows
		-- yet: its result goes to the log ("probe at engine frame <n>: ...")
		if scenario.probe and not (startFrame and n >= startFrame) then
			local row = probeRow()
			if row ~= "" then log("probe at engine frame " .. n .. ": " .. row:sub(7)) end
		end
		if scenario.fromStart then
			-- "fromStart": scenario frame 0 is the match's first frame; nothing is
			-- given (every unit is a "startUnit" BAR spawned in GameStart) and no
			-- unit state is touched. Cheats are only asked for to dump the synced
			-- random stream (and, for a player who is not a spectator, to see the
			-- other teams' units: "globallos").
			if not startFrame then
				giveUnits()
				gaveUnits = true
				giveFrame = n
				startFrame = n
				log("fromStart: scenario frame 0 = engine frame " .. n)
			end
			if n == SETUP_FRAME then
				Spring.SendCommands("cheat 1")
			elseif n > SETUP_FRAME and not rngDumpAsked and Spring.IsCheatingEnabled() then
				rngDumpAsked = true
				if not Spring.GetSpectatingState() and not scenario.los then Spring.SendCommands("globallos") end
				-- a spectator's orders, or orders for another team's unit, need god mode
				for _, order in ipairs(scenario.orders or {}) do
					local u = scenario.units[(order.unit or -1) + 1]
					if Spring.GetSpectatingState() or (u and (u.team or 0) ~= Spring.GetMyTeamID()) then
						Spring.SendCommands("godmode 3")
						break
					end
				end
				Spring.SendCommands(string.format("DumpRNG %d 100000000", n))
				log("fromStart: random stream dumped from engine frame " .. n)
			end
		end
		if n == SETUP_FRAME and not scenario.fromStart then
			-- cheats take effect a few frames after the request; give only then
			Spring.SendCommands("cheat 1")
		elseif n > SETUP_FRAME and not gaveUnits then
			if Spring.IsCheatingEnabled() then
				-- ordering units of another team needs god mode; so does
				-- ordering anything as a spectator ("spectate" scenarios)
				for _, u in ipairs(scenario.units) do
					if (u.team or 0) ~= Spring.GetMyTeamID() or Spring.GetSpectatingState() then
						Spring.SendCommands("godmode 3")
						-- ("los": the match keeps its fog of war; see losRows)
						if not scenario.los then Spring.SendCommands("globallos") end
						break
					end
				end
				-- every draw from the engine's synced random numbers from here on,
				-- frame by frame, into <Server|Client>SyncedRNG-*.txt in the write
				-- directory (System/Sync/DumpState.cpp; needs cheats, changes nothing)
				Spring.SendCommands(string.format("DumpRNG %d 100000000", n))
				giveUnits()
				gaveUnits = true
				giveFrame = n
			elseif n > SETUP_FRAME + 300 then
				error("cheats could not be enabled")
			end
		elseif gaveUnits and not startFrame then
			if allUnitsReady() then
				-- No fighting: the native sim has no weapons yet, and units left
				-- to themselves chase and shoot enemies in range.
				for index = 1, #scenario.units do
					Spring.GiveOrderToUnit(unitIds[index], CMD.FIRE_STATE, {0}, {})
					Spring.GiveOrderToUnit(unitIds[index], CMD.MOVE_STATE, {0}, {})
				end
				holdOrdersFrame = n
				startFrame = n + SETTLE_FRAMES
				-- Economy scenarios start right after a team update (engine
				-- frames divisible by 30), when the per-interval totals the
				-- engine does not expose are zero: the row for scenario frame 0
				-- is read at the start of engine frame startFrame.
				if scenario.economy then
					while startFrame % 30 ~= 1 do startFrame = startFrame + 1 end
				end
				log("units ready at engine frame " .. n .. "; scenario frame 0 = " .. startFrame)
			elseif n > giveFrame + 300 then
				error("units were not created: " .. #pendingGive .. " missing")
			end
		elseif startFrame and n >= startFrame then
			local f = n - startFrame
			-- "untilGameOver": n ends the recording n frames after the match does
			local ended = scenario.untilGameOver and gameOverSeen and n > gameOverSeen + scenario.untilGameOver
			if f < scenario.frames and not ended then
				-- Orders for scenario frame f are issued one engine frame early:
				-- a widget order reaches the simulation on the following frame.
				if f == 0 then captureStartState() end
				recordFrame(f)
				issueOrders(f + 1, n)
			else
				finishTrace()
				quit()
			end
		elseif startFrame and n == startFrame - 1 then
			issueOrders(0, n)
		end
	end)
	if not ok then
		log("trace failed: " .. tostring(err))
		writeFile("error.txt", tostring(err) .. "\n")
		quit()
	end
end
