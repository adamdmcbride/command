extends "res://examples/example.gd"
## An explosion from its text. Change demo/mine.fx and run again.
var blasts: CommandBlasts

func begin() -> void:
	blasts = use(CommandBlasts.new())

func frame(n: int) -> void:
	if n % 120 == 1:
		for i in copies:
			blasts.play("explosion" if copies == 1 else ["small_explosion", "explosion"][i % 2], spot(i, 5), Vector3.UP, 1.0)
	if n % 120 == 20 and copies == 1:
		blasts.play("plasma_burst", Vector3(6, 0, 1))
		blasts.play("small_explosion", Vector3(-6, 0, 1))

func view() -> Array: return [Vector3(0, 4, 10), Vector3(0, 1.6, 0)]
