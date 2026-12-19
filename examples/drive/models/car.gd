extends CommandModel

func _make() -> void:
	paint(Color(0.75, 0.08, 0.05), 0.25, 0.3)
	prism(PackedVector2Array([Vector2(-0.9, 2), Vector2(0.9, 2), Vector2(0.9, -1.5), Vector2(0.65, -2.05), Vector2(-0.65, -2.05), Vector2(-0.9, -1.5)]), 0.55)
	bevel(0.12, 3)
	paint(Color(0.05, 0.07, 0.1), 0.05, 0.6) # glass
	box(Vector3(1.5, 0.5, 1.9))
	taper(0.72)
	move(Vector3(0, 0.5, 0.35))
	paint(Color(0.75, 0.08, 0.05), 0.25, 0.3)
	box(Vector3(1.12, 0.06, 1.4))
	move(Vector3(0, 0.76, 0.35))
	paint(Color(1, 0.95, 0.8), 0.3, 0.0, 1.5) # lamps, in front at -z
	for side in [-0.55, 0.55]:
		box(Vector3(0.3, 0.14, 0.06))
		move(Vector3(side, 0.08, -2.04))
	paint(Color(1, 0.05, 0.02), 0.3, 0.0, 1.0)
	for side in [-0.6, 0.6]:
		box(Vector3(0.35, 0.12, 0.04))
		move(Vector3(side, 0.1, 2.0))
