-- SIM-FULL lane R test game: BAR with a few definitions that switch on Recoil
-- features BAR leaves off. Passed as BAR's tweakdefs mod option (base64), see
-- sim/scenarios/sim_full/README.md. Keys are lower case (unitdefs_post).
local function set(name, key, value) if UnitDefs[name] then UnitDefs[name][key] = value end end
set("armflea", "groundfrictioncoefficient", 0.002)
set("corak", "groundfrictioncoefficient", 0.2)
set("armpw", "groundfrictioncoefficient", 0.05)
set("armck", "slidetolerance", 1)
set("corck", "slidetolerance", 1.5)
set("armsolar", "canselfdestruct", false)
