extends CommandModel

func _make() -> void:
	paint(Color(0.07, 0.07, 0.08), 0.9)
	ring(0.36, 0.13, 32)
	turn(Vector3.BACK, 90)
	paint(Color(0.6, 0.6, 0.62), 0.35, 0.9)
	cylinder(0.3, 0.14, 24)
	turn(Vector3.BACK, 90)
