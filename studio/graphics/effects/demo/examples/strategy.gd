extends "res://examples/example.gd"
## A fight seen as a strategy game sees it, in a world that is not in metres: unit=8 is eight to a metre. Everything must look as with unit=1.
## near=1 goes close; only=beams or any other of PARTS leaves the rest out. The game moves the shells and missiles itself.
const PARTS := ["shells", "beams", "missiles", "blasts", "shield", "marks", "flames", "orb", "lights", "haze"]
var u := 1.0
var shots: CommandShots
var blasts: CommandBlasts
var shells := []
var missiles := []

func has(part: String) -> bool: return not ask.has("only") or ask.only == part

func begin() -> void:
	pass

func start() -> void:
	blasts = use(CommandBlasts.new())
	CommandWorld.set_metre(u)
	if ask.has("hide"):
		blasts.all_enabled = false
	shots = use(CommandShots.new())
	var fire := func(k: int) -> Vector3: return Vector3(-24 + k * 4.0, 1.2, 18 - (k % 3) * 2)
	if has("shells"):
		for k in 12:
			var color := Color(5, 2, 0.5) if k % 3 else Color(0.4, 1.7, 4)
			var id: int = shots.bolt(fire.call(k) * u, Vector3.ZERO, color) if k % 4 else shots.plasma(fire.call(k) * u, Vector3.ZERO)
			shells.append([id, fire.call(k), Vector3(-1 + k % 5, 0, -38)])
	if has("beams"):
		for k in 4:
			shots.beam(Vector3(-26 + k * 9, 1.2, 17) * u, Vector3(-20 + k * 11, 1, -16 - k) * u, Color(4, 0.5, 0.4) if k % 2 else Color(0.5, 2, 5))
	if has("missiles"):
		for k in 6:
			missiles.append([shots.missile(Vector3(20, 1, 20) * u, Vector3.ZERO), Vector3(24 - k * 7, 1, 20), k])
	if has("shield"):
		var s: CommandShields = use(CommandShields.new())
		s.add(Vector3(22, 0, -14) * u, 6 * u)
	if has("marks"):
		var m: CommandScars = use(CommandScars.new())
		for k in 5:
			m.add(Vector3(-20 + k * 8, 0, -6 + k % 2 * 5) * u, 2.0)
	if has("flames"):
		var f: CommandFlames = use(CommandFlames.new())
		for k in 3:
			f.add(Vector3(-28, 4, -10 + k * 5) * u, Vector3(-1, 0, 0))
	if has("orb"):
		var o: CommandOrbs = use(CommandOrbs.new())
		o.add(Vector3(-22, 2.5, -18) * u, 1.6)
	if has("lights"):
		var l: CommandLights = use(CommandLights.new())
		l.add(Vector3(4, 2, 8) * u, Color(1, 0.6, 0.3), 9, 5)
	if has("haze"):
		var h: CommandHaze = use(CommandHaze.new())
		h.add(Vector3(-6, 0.4, -14) * u, 1.5)

func frame(n: int) -> void:
	var t := n / 60.0
	for s in shells:
		var k: float = fmod(t * 1.6 + s[1].x * 0.13 + 10.0, 1.0)
		shots.move(s[0], (s[1] + s[2] * k) * u, Vector3.ZERO)
	for m in missiles:
		var k: float = t * 0.75
		var way := Vector3(-3 + m[2], 0, -34)
		var at := func(x: float) -> Vector3: return m[1] + way * x + Vector3(sin(x * 7 + m[2]) * 1.2, sin(minf(x, 1.0) * PI) * 7, 0)
		if k < 1.0:
			shots.move(m[0], at.call(k) * u, (at.call(k + 0.01) - at.call(k)) / 0.01 * 0.75 * u)
		elif m[0]:
			shots.remove(m[0])
			m[0] = 0
	if has("blasts") and n in [30, 46, 56]:
		blasts.play("explosion", Vector3(-12 + n * 0.5, 0.3, -12) * u)

func _ready() -> void:
	super()
	u = float(ask.get("unit", "1"))
	sun.shadow_enabled = false
	for k in 14:
		box(Vector3(-25 + k * 4, 0, 20 - (k % 3) * 2), Vector3(1.8, 1.1, 2.6), Color(0.16, 0.28, 0.5))
		box(Vector3(-26 + k * 4, 0, -16 - (k % 4) * 2), Vector3(1.8, 1.1, 2.6), Color(0.5, 0.18, 0.13))
	scale = Vector3.ONE * u
	camera.far = 1500 * u
	var v := [Vector3(0, 38, 34), Vector3(0, 0, 2)]
	if ask.has("near"):
		v = [Vector3(-3, 6, 24), Vector3(-1, 1, 0)]
	camera.look_at_from_position(v[0] * u, v[1] * u)
	if not ask.has("off"):
		start()
