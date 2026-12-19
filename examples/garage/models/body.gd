extends CommandModel

func _make() -> void:
	paint(Color(0.45, 0.47, 0.42), 0.5, 0.2)
	prism(PackedVector2Array([Vector2(-0.8, 1.7), Vector2(0.8, 1.7), Vector2(0.8, -1.3), Vector2(0.5, -1.9), Vector2(-0.5, -1.9), Vector2(-0.8, -1.3)]), 0.5)
	bevel(0.1, 2)
	paint(Color(0.1, 0.1, 0.11), 0.8)
	box(Vector3(1.1, 0.3, 1.4))
	move(Vector3(0, 0.3, 0.5))
	bevel(0.06, 2)
