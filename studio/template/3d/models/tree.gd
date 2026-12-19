extends CommandModel


func _make() -> void:
	paint(Color(0.35, 0.24, 0.16))
	cylinder(0.18, 1.2, 7)
	move(Vector3(0, 0.6, 0))
	paint(Color(0.16, 0.36, 0.2))
	for i in 3:
		cone(1.2 - i * 0.3, 0.0, 1.5, 8)
		move(Vector3(0, 1.6 + i * 0.8, 0))
