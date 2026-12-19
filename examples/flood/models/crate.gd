extends CommandModel

func _make() -> void:
	paint_with(CommandSurface.make("planks", Color(0.6, 0.4, 0.2)))
	box(Vector3.ONE * 1.1)
	bevel(0.04, 2)
