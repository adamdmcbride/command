extends CommandModel

func _make() -> void:
	paint_with(CommandSurface.make("planks", Color(0.42, 0.2, 0.1)))
	prism(outline(1.0), 0.9)
	taper(1.15)
	paint_with(CommandSurface.make("planks", Color(0.6, 0.42, 0.24)))
	prism(outline(0.8), 0.6)
	move(Vector3(0, 0.3, 0))
	cut()
	paint(Color(0.85, 0.82, 0.74), 0.5) # a cabin, astern
	box(Vector3(1.0, 1.1, 1.2))
	move(Vector3(0, 0.6, 0.9))
	bevel(0.06, 2)
	paint(Color(0.7, 0.12, 0.08), 0.4)
	box(Vector3(1.3, 0.1, 1.5))
	move(Vector3(0, 1.2, 0.9))
	bevel(0.04, 2)

## Of the hull from above, its bow at -z.
func outline(wide: float) -> PackedVector2Array:
	return PackedVector2Array([Vector2(-0.8, 2), Vector2(0.8, 2), Vector2(1, 0), Vector2(0.75, -1.3), Vector2(0, -2.3), Vector2(-0.75, -1.3), Vector2(-1, 0)].map(func(at: Vector2) -> Vector2: return at * wide))
