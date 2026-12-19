extends Node3D

const BOUNDS := AABB(Vector3(-1.5, 0, -1.5), Vector3(3, 6, 3))
var tree: Dictionary

func mesh_for(entry: Dictionary) -> MeshInstance3D:
	var vertices := PackedVector3Array()
	var colors := PackedColorArray()
	var faces: Array = JSON.parse_string(FileAccess.get_file_as_string(entry.path))
	for face in faces:
		var rgb: Array = face[3]
		for i in 3:
			var p: Array = face[i]
			vertices.append(Vector3(p[0], p[1], p[2]))
			colors.append(Color8(rgb[0], rgb[1], rgb[2]))
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_COLOR] = colors
	var geometry := ArrayMesh.new()
	geometry.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.vertex_color_use_as_albedo = true
	material.vertex_color_is_srgb = true
	material.cull_mode = BaseMaterial3D.CULL_DISABLED
	var instance := MeshInstance3D.new()
	instance.mesh = geometry
	instance.material_override = material
	return instance

func representation(key: String) -> Node3D:
	var entry: Dictionary = tree.variants[key]
	if key == "far":
		var sprite := Sprite3D.new()
		sprite.texture = load(entry.path)
		if sprite.texture == null or sprite.texture.get_size() != Vector2(96, 192):
			return null
		sprite.pixel_size = 1.0 / 32.0
		sprite.position.y = 3
		sprite.billboard = BaseMaterial3D.BILLBOARD_FIXED_Y
		var root := Node3D.new()
		root.add_child(sprite)
		return root
	var instance := mesh_for(entry)
	if instance.mesh.get_aabb() != BOUNDS or instance.mesh.surface_get_array_len(0) != entry.triangles * 3:
		return null
	return instance

func _ready() -> void:
	tree = JSON.parse_string(FileAccess.get_file_as_string("res://tree.json"))
	var camera := Camera3D.new()
	camera.position = Vector3(0, 3, 10)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 7
	add_child(camera)
	var args := OS.get_cmdline_user_args()
	var selected := args[0] if not args.is_empty() else "base"
	var key: String = selected if tree.variants.has(selected) else tree.fallback
	var node := representation(key)
	if node == null:
		push_error("Invalid tree variant: " + key)
		return
	add_child(node)
	print("PINE ", selected, " -> ", key)
