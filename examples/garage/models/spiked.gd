extends CommandModel

func _make() -> void:
	paint(Color(0.75, 0.6, 0.2), 0.35, 0.9)
	cylinder(0.38, 0.22, 10)
	bevel(0.03)
	turn(Vector3.BACK, 90)
	cone(0.1, 0.0, 0.22, 8)
	move(Vector3(0, 0.45, 0))
	repeat(10, Vector3.ZERO, Vector3.RIGHT, 36)
