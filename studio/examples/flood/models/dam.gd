extends CommandModel

func _make() -> void:
	paint_with(CommandSurface.make("stone", Color(0.5, 0.47, 0.42)))
	box(Vector3(44, 8, 2.4))
	taper(0.96)
