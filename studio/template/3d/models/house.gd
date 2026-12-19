extends CommandModel
# 6 m wide, its floor at 0. Set these before mesh(): no two houses need be the same
var walls := Color(0.93, 0.89, 0.8)
var tiles := Color(0.62, 0.27, 0.2)


func _make() -> void:
	paint(walls, 0.95)
	box(Vector3(6, 4, 4.5))
	move(Vector3(0, 1, 0)) # a metre in the ground, which slopes
	paint(tiles, 0.8)
	prism(PackedVector2Array([Vector2(-3.5, 0), Vector2(3.5, 0), Vector2(0, -2.4)]), 5.2)
	turn(Vector3.RIGHT, 90)
	move(Vector3(0, 2.95, 0))
	paint(Color(0.5, 0.46, 0.43), 0.95)
	box(Vector3(0.7, 2.4, 0.7))
	move(Vector3(1.7, 4.6, 1.2))
	paint(Color(0.33, 0.21, 0.13), 0.7)
	box(Vector3(1.1, 2.1, 0.2))
	move(Vector3(0, 1, -2.25))
	for side in [-1.0, 1.0]:
		paint(Color(0.33, 0.21, 0.13), 0.7)
		box(Vector3(1.3, 1.2, 0.16))
		move(Vector3(side * 1.9, 1.6, -2.25))
		paint(Color(1.0, 0.82, 0.5), 0.3, 0.0, 0.35) # a light is on
		box(Vector3(1.05, 0.95, 0.2))
		move(Vector3(side * 1.9, 1.6, -2.25))
