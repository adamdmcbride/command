-- SIM-MOVE lane M test game: BAR with a few definitions that switch on Recoil
-- movement and transport features BAR leaves off. Passed as BAR's tweakdefs
-- mod option (base64), see sim/scenarios/sim_move/README.md. Keys are lower
-- case (unitdefs_post).
local function set(name, key, value) if UnitDefs[name] then UnitDefs[name][key] = value end end
-- kamikaze units: within kamikazeDistance + 25 of an enemy they blow up
set("armflea", "kamikaze", true)
set("armflea", "kamikazedistance", 60)
set("corfav", "kamikaze", true)
set("corfav", "kamikazedistance", 80)
set("corfav", "kamikazeuselos", true)
set("armck", "kamikaze", true)
set("armck", "kamikazedistance", 40)
-- a fire platform: what armatlas carries is not stunned and may shoot
set("armatlas", "isfireplatform", true)
-- UNLOAD_DROP: corvalk drops two on parachutes; corak falls slower
set("corvalk", "transportunloadmethod", 1)
set("corvalk", "transportcapacity", 2)
set("corvalk", "fallspeed", 0.4)
set("corak", "unitfallspeed", 0.1)
-- UNLOAD_LANDFLOOD: armhvytrans lands and lets both go
set("armhvytrans", "transportunloadmethod", 2)
set("armhvytrans", "transportcapacity", 2)
