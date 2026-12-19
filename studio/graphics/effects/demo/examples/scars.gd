extends "res://examples/example.gd"
## Marks on any ground: here on a slope and over steps.
var scars: CommandScars

func begin() -> void:
	scars = use(CommandScars.new())
	for i in copies:
		if copies == 1:
			scars.add(Vector3(-5, 0, 1), 2.6, Vector3.UP, 40, Color(0.01, 0.009, 0.008, 0.95), Color(4, 1.2, 0.25), 3.0)
			scars.add(Vector3(0, 0, 2.5), 1.6)
			scars.add(Vector3(5, 0.7, 0), 2.2, Vector3(0, 0.94, 0.34))
			scars.add(Vector3(0.5, 0.2, -3), 2.4, Vector3.UP, 40, Color(0.01, 0.009, 0.008, 0.95), Color(4, 1.2, 0.25), 3.0)
		else:
			scars.add(spot(i, 2.2), 1.8)

func _ready() -> void:
	super()
	var ramp := box(Vector3(5, -0.3, 0), Vector3(6, 1, 6), Color(0.35, 0.33, 0.28))
	ramp.rotation_degrees.x = 20
	box(Vector3(0.5, 0, -3.5), Vector3(5, 0.25, 3), Color(0.35, 0.33, 0.28))

func view() -> Array: return [Vector3(0, 8, 9), Vector3(0, 0, 0)]
