extends "res://examples/example.gd"
## Bent air: shimmer over something hot, and a ring of pushed air.
var haze: CommandHaze

func begin() -> void:
	haze = use(CommandHaze.new())
	for i in copies:
		haze.add(spot(i, 4) + Vector3(-3, 0.4, 0), 1.5, Vector3(0, 3.5, 0), 1.2)

func frame(n: int) -> void:
	if n % 30 == 15:
		for i in copies:
			haze.pop(spot(i, 4) + Vector3(3, 2, 0), 2.6, 0.5, 2.0)

func _ready() -> void:
	super()
	for i in 14:
		box(Vector3(-7 + i, 0, -3), Vector3(0.45, 5, 0.3), Color(0.75, 0.7, 0.6) if i % 2 else Color(0.2, 0.25, 0.35))

func view() -> Array: return [Vector3(0, 3.2, 8), Vector3(0, 2.2, 0)]
