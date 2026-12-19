extends "res://examples/example.gd"
## Muzzle flash, impact, fire, smoke from something damaged, debris.
var blasts: CommandBlasts

func begin() -> void:
	blasts = use(CommandBlasts.new())
	for i in copies:
		var o := spot(i, 5)
		blasts.burn(o + Vector3(2.5, 0.1, 0), 1.6)
		blasts.smoke(o + Vector3(6, 1.2, -1), 1.5)

func frame(n: int) -> void:
	for i in copies:
		var o := spot(i, 5)
		if n % 30 == 25:
			blasts.muzzle(o + Vector3(-5.2, 1.0, 1), Vector3.RIGHT, 1.8)
			blasts.impact(o + Vector3(-1.2, 0, 2), Vector3.UP, 2.0)
		if n % 60 == 5:
			blasts.debris(o + Vector3(0, 0, -2), Vector3.UP, 1.6)

func _ready() -> void:
	super()
	box(Vector3(-6.2, 0, 1), Vector3(1.6, 1.2, 1.2))
	box(Vector3(6, 0, -1), Vector3(1.8, 1.2, 1.8))

func view() -> Array: return [Vector3(0, 4, 10), Vector3(0, 1, 0)]
