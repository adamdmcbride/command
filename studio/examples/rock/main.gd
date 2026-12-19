extends Node3D
## A rock of half a million triangles, and fifty copies, drawn as fine as can be seen. Up and down: nearer and further.

var rock := CommandDetail.new()
var camera := Camera3D.new()
var away := 12.0


func _ready() -> void:
	rock.material = CommandSurface.make("stone")
	rock.mesh = make(500)
	add_child(rock)
	for i in 50:
		var copy := CommandDetail.new() # shares what was made of the mesh
		copy.material = rock.material
		copy.mesh = rock.mesh
		copy.position = Vector3(i % 10 * 14 - 63, 0, -20 - i / 10 * 14)
		copy.rotation.y = i
		add_child(copy)
	var floor_ := MeshInstance3D.new()
	var sheet := PlaneMesh.new()
	sheet.size = Vector2(400, 400)
	sheet.material = CommandSurface.make("sand")
	floor_.mesh = sheet
	floor_.position.y = -4.5
	add_child(floor_)
	add_child(camera)
	camera.make_current()


func _process(delta: float) -> void:
	away = clampf(away * exp(Input.get_axis("up", "down") * delta), 5.0, 200.0)
	camera.position = Vector3(0.2, 0.2, 1).normalized() * away
	camera.look_at(Vector3.ZERO)


## The same from a file, read bit by bit.
func from_file() -> void:
	const FILE := "user://rock.detail"
	if not FileAccess.file_exists(FILE):
		CommandDetail.save(rock.mesh, FILE)
	for one in get_children():
		if one is CommandDetail:
			one.mesh = null
			one.file = FILE


## A ball pushed in and out by noise.
func make(side: int) -> ArrayMesh:
	var noise := FastNoiseLite.new()
	noise.frequency = 0.25
	noise.fractal_octaves = 7
	var at := PackedVector3Array()
	var index := PackedInt32Array()
	for y in side + 1:
		for x in side + 1:
			var round_ := TAU * (x % side) / side
			var down := PI * y / side
			var way := Vector3(0, cos(down), 0)
			if y > 0 and y < side:
				way += Vector3(cos(round_), 0, sin(round_)) * sin(down)
			at.append(way * (4.0 + 1.6 * noise.get_noise_3dv(way * 8.0)))
			if x < side and y < side:
				var i := y * (side + 1) + x
				index.append_array([i, i + side + 2, i + 1, i, i + side + 1, i + side + 2])
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = at
	arrays[Mesh.ARRAY_INDEX] = index
	var tool := SurfaceTool.new()
	tool.create_from_arrays(arrays)
	tool.generate_normals()
	return tool.commit()
