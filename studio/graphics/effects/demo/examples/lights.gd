extends "res://examples/example.gd"
## Lights on moving things: steady, flickering, and one fading out.
var lights: CommandLights
var ids: PackedInt64Array = []

func begin() -> void:
	lights = use(CommandLights.new())
	var tones := [Color(1, 0.6, 0.25), Color(0.3, 0.7, 1), Color(0.5, 1, 0.4)]
	for i in copies:
		for k in 3:
			ids.append(lights.add(Vector3.ZERO, tones[k], 6.0, 4.0, 0.6 if k == 0 else 0.0))

func frame(n: int) -> void:
	var at: PackedVector3Array = []
	var t := n / 60.0
	for i in copies:
		for k in 3:
			at.append(spot(i, 5) + Vector3(cos(t + k * 2.1) * 4, 1.0, sin(t + k * 2.1) * 4))
	lights.move_many(ids, at)

func _ready() -> void:
	super()
	sun.light_energy = 0.25
	for i in 6:
		box(Vector3(-6 + i * 2.4, 0, (i % 3 - 1) * 2.5), Vector3(0.8, 1.2, 0.8), Color(0.7, 0.7, 0.7))

func view() -> Array: return [Vector3(0, 7, 11), Vector3(0, 0, 0)]
