extends "res://examples/example.gd"
## All of it at once: two sides shooting at each other.
var shots: CommandShots
var blasts: CommandBlasts
var shields: CommandShields
var flames: CommandFlames
var orbs: CommandOrbs
var dome := 0
var jet := 0
var ship: Node3D
var coming: Array = []
var chance := RandomNumberGenerator.new()

func _ready() -> void:
	for i in 10:
		box(Vector3(-17 + (i % 2) * 3.5, 0, -12 + i * 2.6), Vector3(2, 1.1, 1.5), Color(0.25, 0.35, 0.5))
		box(Vector3(14 + (i % 2) * 3.5, 0, -12 + i * 2.6), Vector3(2, 1.1, 1.5), Color(0.5, 0.28, 0.22))
	ship = box(Vector3(0, 6, 0), Vector3(1.4, 0.5, 0.9))
	super()

func begin() -> void:
	chance.seed = 4
	shots = use(CommandShots.new())
	blasts = use(CommandBlasts.new())
	shields = use(CommandShields.new())
	flames = use(CommandFlames.new())
	orbs = use(CommandOrbs.new())
	dome = shields.add(Vector3(15.5, 0, 5), 5.5)
	orbs.add(Vector3(-20, 2.2, -8), 1.6)
	jet = flames.add(Vector3.ZERO, Vector3.LEFT, 0.28, 2.2)
	blasts.burn(Vector3(-13, 1, -4), 1.5)
	blasts.smoke(Vector3(17, 1, -6), 1.8)

func frame(n: int) -> void:
	var t := n / 60.0
	ship.position = Vector3(cos(t * 0.8) * 10, 7, sin(t * 0.8) * 8)
	var way := Vector3(-sin(t * 0.8) * 10, 0, cos(t * 0.8) * 8).normalized()
	ship.look_at(ship.position + way.cross(Vector3.UP))
	flames.move(jet, ship.position - way * 0.8, -way)
	if n % 7 == 0:
		var left := chance.randf() < 0.5
		var s := 1.0 if left else -1.0
		var a := Vector3(-15 * s, 1.1, chance.randf_range(-12, 12))
		var b := Vector3(15 * s, 0.6, chance.randf_range(-12, 12))
		var d := (b - a).normalized()
		blasts.muzzle(a + d * 1.4, d, 1.4)
		match chance.randi() % 5:
			0, 1:
				shots.bolt(a, d * 45, Color(5, 2, 0.5), 0.12, 0.64)
				coming.append([n + 38, b, "impact", 2.5])
			2:
				shots.plasma(a, d * 24, Color(0.4, 1.7, 4), 0.5, 1.2)
				coming.append([n + 72, b, "plasma_burst", 0.8])
			3:
				shots.missile(a, d * 26, Color(5, 2.6, 1.1), 0.28, 1.1)
				coming.append([n + 66, b, "explosion", 0.8])
			4:
				shots.beam(a, b, Color(4, 0.5, 0.4) if left else Color(0.5, 4, 1), 0.16, 0.5)
				coming.append([n + 8, b, "impact", 2.0])
	if n % 110 == 60:
		var z := chance.randf_range(-8, 8)
		shots.big(Vector3(-15, 1.2, z), Vector3(18, 0, 0), Color(4.5, 1.7, 0.4), 1.2, 1.6)
		coming.append([n + 96, Vector3(14, 0.4, z), "big_explosion", 0.8])
	if n % 45 == 20:
		shots.lightning(Vector3(15, 2.5, -10), Vector3(-12, 0.2, chance.randf_range(-10, 4)), Color(1.6, 2.4, 6), 0.2, 0.4)
	for c in coming.duplicate():
		if c[0] <= n:
			coming.erase(c)
			var at: Vector3 = c[1]
			if at.distance_to(Vector3(15.5, 0, 5)) < 6:
				shields.hit(dome, at.lerp(Vector3(0, 1, 5), 0.3), 1.0)
				shields.set_strength(dome, 0.35 + 0.65 * absf(cos(t * 0.5)))
			else:
				blasts.play(c[2], Vector3(at.x, 0, at.z), Vector3.UP, c[3])

func view() -> Array: return [Vector3(-3, 10, 17), Vector3(0, 0, 0)]
