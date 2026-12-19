-- SIM-WEAP lane W test game: BAR with a few weapon definitions that switch on
-- Recoil weapon features BAR leaves off. Passed as BAR's tweakdefs mod option
-- (base64), see sim/scenarios/sim_weap/README.md. Keys are lower case (unitdefs_post).
local function weapons(name, fn)
	local u = UnitDefs[name]
	if u and u.weapondefs then for key, w in pairs(u.weapondefs) do fn(w, key) end end
end
-- EmgCannon: the Peewee's gun
weapons("armpw", function(w) w.weapontype = "EmgCannon" end)
-- Rifle: the Pawn's laser
weapons("corak", function(w) w.weapontype = "Rifle" end)
-- sweep fire: the Sentry's beam
weapons("armllt", function(w) w.sweepfire = true end)
-- a hitscan interceptor: the Beamer's beam takes the rockets below
weapons("armbeamer", function(w) w.interceptor = 1; w.coverage = 450; w.collisionsize = 24 end)
-- tracking rockets an interceptor may take: the Storm's
weapons("corstorm", function(w) w.tracks = true; w.turnrate = 12000; w.targetable = 1 end)
-- flares: the Stumpy drops them when a missile comes for it
local s = UnitDefs.armstump
if s then
	s.candropflare = true
	s.flarereload = 1
	s.flaredelay = 0.2
	s.flareefficiency = 0.8
	s.flaretime = 2
	s.flaresalvosize = 3
	s.flaresalvodelay = 0
	s.flaredropvector = {0, 1.5, 0}
end
-- a repulsor that pushes hard enough to turn a shell (with experimentalshields=bounceeverything)
weapons("armgate", function(w) if w.shield then w.shield.force = 2.5; w.shield.maxspeed = 12 end end)
