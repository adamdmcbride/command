extends CommandModel

func _make() -> void:
	paint(Color(0.3, 0.32, 0.35), 0.4, 0.7)
	cylinder(0.42, 0.3, 20)
	bevel(0.06, 2)
	cylinder(0.09, 1.3, 16)
	turn(Vector3.RIGHT, 90)
	move(Vector3(0, 0.06, -0.8))
