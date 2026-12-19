extends CommandModel

func _make() -> void:
	paint(Color(0.2, 0.13, 0.08), 0.95)
	cylinder(0.16, 1.6, 6)
	move(Vector3(0, 0.6, 0))
	for i in 3:
		paint(Color(0.1, 0.24, 0.12).lightened(i * 0.05), 0.9)
		cone(1.3 - i * 0.3, 0.0, 1.7, 9)
		move(Vector3(0, 1.8 + i * 0.95, 0))
