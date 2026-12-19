# Two crowds of a hundred cross a house with doorways. Click a door, or press 1 to 6, to shut or open it; space does them all.
extends Node3D

const EACH := 100
const DOORS := [Vector3(-7, 0, -8), Vector3(-7, 0, 0), Vector3(-7, 0, 8), Vector3(7, 0, -8), Vector3(7, 0, 0), Vector3(7, 0, 8)]
const WIDE := [1.5, 3.0, 1.5, 1.5, 3.0, 1.5]
const COLOURS := [Color(0.95, 0.5, 0.15), Color(0.2, 0.55, 0.95)]

var paths := CommandPaths.new()
var minds := CommandMinds.new()
var crowds: Array[PackedInt32Array] = []
var marshals := PackedInt32Array()
var there := [0, 0]        # how many of each crowd have arrived
var crossings := 0         # how many times a crowd got across
var shut := {}             # a door's number -> its box in `paths`
var leaves: Array[MeshInstance3D] = []
var meshes: Array[MultiMesh] = []
var label: Label


func _ready() -> void:
	paths.setup(Vector3(-22, 0, -12), Vector2(44, 24))
	var person := paths.add_size(0.35, 1.8)
	_look()
	_block(Vector3(0, -0.5, 0), Vector3(44, 1, 24), Color(0.36, 0.38, 0.4))
	for x in [-7.0, 7.0]:
		for piece in [[-12.0, -8.75], [-7.25, -1.5], [1.5, 7.25], [8.75, 12.0]]:
			_block(Vector3(x, 0.75, (piece[0] + piece[1]) / 2), Vector3(0.5, 1.5, piece[1] - piece[0]), Color(0.8, 0.78, 0.72))
	for at in [Vector3(-2, 0.75, -4), Vector3(2, 0.75, 4), Vector3(0, 0.75, 9), Vector3(0, 0.75, -9)]:
		_block(at, Vector3(2.5, 1.5, 1.5), Color(0.55, 0.42, 0.3))
	for i in DOORS.size():
		var leaf := _mesh(DOORS[i] + Vector3(0, 0.7, 0), Vector3(0.3, 1.4, WIDE[i]), Color(0.75, 0.15, 0.12))
		leaf.visible = false
		leaves.append(leaf)

	var wrong := minds.read(FileAccess.get_file_as_string("res://marshal.mind"))
	assert(wrong == "", wrong)
	for team in 2:
		var side := -1.0 if team == 0 else 1.0
		var ids := PackedInt32Array()
		for i in EACH:
			ids.append(paths.add_agent(person, Vector3(side * (20.5 - (i / 10) * 1.1), 0, (i % 10) * 1.6 - 7.2), 3.5))
		crowds.append(ids)
		_draw(team)
		var marshal := minds.add("marshal", "marshal", Vector3.ZERO)
		minds.set_fact(marshal, "home", Vector3(side * 16, 0, side * 5))
		minds.set_fact(marshal, "far", Vector3(side * -16, 0, side * 5))
		marshals.append(marshal)


func _physics_process(delta: float) -> void:
	minds.think(delta)
	for marshal in minds.get_started():
		if minds.get_action(marshal) == "cross":
			var team := marshals.find(marshal)
			there[team] = 0
			paths.go(crowds[team], minds.get_args(marshal).to)
	paths.step(delta)
	for agent in paths.get_arrived():
		if paths.get_state(agent) == CommandPaths.ARRIVED:
			there[0 if agent < EACH else 1] += 1
	for team in 2:
		if there[team] >= EACH:
			there[team] = 0
			crossings += 1
			minds.finish(marshals[team])
		meshes[team].buffer = paths.get_buffer(team * EACH, EACH, 0.9)
	label.text = "Arrived: %d orange, %d blue.   Crossings: %d\nClick a door or press 1 to 6 to shut it; space does them all" % [there[0], there[1], crossings]


func door(i: int) -> void:
	if shut.has(i):
		paths.remove_box(shut[i])
		shut.erase(i)
	else:
		shut[i] = paths.add_box(Vector3(0.3, 2, WIDE[i]), Transform3D(Basis(), DOORS[i] + Vector3(0, 1, 0)))
	leaves[i].visible = shut.has(i)


func _unhandled_input(event: InputEvent) -> void:
	if event.is_action_pressed("all_doors"):
		for i in DOORS.size():
			door(i)
	elif event is InputEventKey and event.pressed and not event.echo and event.keycode >= KEY_1 and event.keycode <= KEY_6:
		door(event.keycode - KEY_1)
	elif event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		var eye := get_viewport().get_camera_3d()
		var from := eye.project_ray_origin(event.position)
		var way := eye.project_ray_normal(event.position)
		var at := from - way * ((from.y - 0.7) / way.y)
		for i in DOORS.size():
			if absf(at.x - DOORS[i].x) < 1.0 and absf(at.z - DOORS[i].z) < WIDE[i] / 2 + 0.3:
				door(i)


func _block(at: Vector3, size: Vector3, colour: Color) -> void:
	_mesh(at, size, colour)
	paths.add_box(size, Transform3D(Basis(), at))


func _mesh(at: Vector3, size: Vector3, colour: Color) -> MeshInstance3D:
	var node := MeshInstance3D.new()
	var box := BoxMesh.new()
	box.size = size
	node.mesh = box
	node.material_override = _paint(colour)
	node.position = at
	add_child(node)
	return node


func _paint(colour: Color) -> StandardMaterial3D:
	var paint := StandardMaterial3D.new()
	paint.albedo_color = colour
	paint.roughness = 0.8
	return paint


func _draw(team: int) -> void:
	var body := CapsuleMesh.new()
	body.radius = 0.35
	body.height = 1.8
	body.material = _paint(COLOURS[team])
	var many := MultiMesh.new()
	many.transform_format = MultiMesh.TRANSFORM_3D
	many.mesh = body
	many.instance_count = EACH
	meshes.append(many)
	var node := MultiMeshInstance3D.new()
	node.multimesh = many
	node.custom_aabb = AABB(Vector3(-25, -1, -15), Vector3(50, 4, 30))
	add_child(node)


func _look() -> void:
	var air := Environment.new()
	air.background_mode = Environment.BG_COLOR
	air.background_color = Color(0.12, 0.14, 0.18)
	air.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	air.ambient_light_color = Color(0.75, 0.82, 1.0)
	air.ambient_light_energy = 0.5
	air.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	var world := WorldEnvironment.new()
	world.environment = air
	add_child(world)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-55, 30, 0)
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 80.0
	add_child(sun)
	var eye := Camera3D.new()
	eye.position = Vector3(0, 27, 19)
	eye.fov = 52
	add_child(eye)
	eye.look_at(Vector3(0, 0, 1.5))
	var layer := CanvasLayer.new()
	add_child(layer)
	label = Label.new()
	label.position = Vector2(16, 10)
	label.add_theme_font_size_override("font_size", 18)
	label.add_theme_color_override("font_outline_color", Color.BLACK)
	label.add_theme_constant_override("outline_size", 5)
	layer.add_child(label)
