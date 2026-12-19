extends SceneTree
# Isolated Studio fixture with the native CommandFinish binding.
var failed := false


func check(ok: bool, why: String) -> void:
	if not ok:
		failed = true
		push_error(why)


func _initialize() -> void:
	var clumps := PackedFloat32Array()
	for shape in [Vector3(0.42, 0.30, 0.25), Vector3(0.6, 0.34, 0.75), Vector3(0.13, 0.12, 0.1)]:
		clumps.append_array([0, 1, 0, 1, 1, 1, 3, shape.x, shape.y, shape.z, 0.2, 0.6, 0.2, 0.2, 1, 0])
	var original := CommandFinish.mesh(BoxMesh.new(), {"leaves": clumps})
	var selected := CommandFinish.mesh(BoxMesh.new(), {"leaves": clumps, "twig_cutouts": true})
	var last := selected.get_surface_count() - 1
	if last < 1 or original.get_surface_count() != last + 1:
		push_error("expected solid and leafy surfaces")
		quit(1)
		return
	check(original.surface_get_material(last) == CommandFinish.material(true), "stock material")
	check(selected.surface_get_material(0) == original.surface_get_material(0), "solid unchanged")
	var mat := selected.surface_get_material(last) as ShaderMaterial
	check(mat != CommandFinish.material(true) and mat.get_shader_parameter("twigs") is ImageTexture, "dedicated twig mask")
	var uv: PackedVector2Array = selected.surface_get_arrays(last)[Mesh.ARRAY_TEX_UV]
	for point in [Vector2(0.5, 0.5), Vector2(2, 0), Vector2(2.5, 1), Vector2(3, 1)]:
		check(uv.has(point), "missing UV %s" % point)
	for point in original.surface_get_arrays(last)[Mesh.ARRAY_TEX_UV]:
		check(point == Vector2(0.5, 0.5), "legacy UV")
	CommandFinish.snow(0.5)
	check(mat.get_shader_parameter("snow") == CommandFinish.material(true).get_shader_parameter("snow"), "snow update")
	quit(1 if failed else 0)
