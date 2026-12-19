extends Node3D
## A person made by code, out for a walk. Arrows walk, shift runs, space jumps.

const WIDE := 129
const CELL := 0.5

var world := CommandPhysics.new()
var people := CommandCharacters.new()
var walker: int
var hero: int
var others := {}  # walker: the way it strolls
var steps := 0
var camera := Camera3D.new()
var words := Label.new()

func _ready() -> void:
	add_child(people)
	add_child(camera)
	add_child(words)
	words.position = Vector2(24, 16)
	words.add_theme_font_size_override("font_size", 20)
	make_sky()
	make_land()
	make_stairs()
	people.make_person()
	people.set_mesh(preload("res://models/person.gd").new().mesh())
	people.set_physics(world)
	walker = world.add_walker(0.3, 1.75, Vector3(0, height(0, 0) + 1.0, 0), 70.0)
	hero = people.add(walker)
	for i in 8:
		var way := Vector3.FORWARD.rotated(Vector3.UP, i * TAU / 8)
		var at := way * (6.0 + i)
		var other := world.add_walker(0.3, 1.75, at + Vector3(0, height(at.x, at.z) + 1.0, 0), 70.0)
		others[other] = way.rotated(Vector3.UP, 1.5) * (1.2 + 0.2 * i)
		people.add(other)

func height(x: float, z: float) -> float:
	return sin(x * 0.45) * 0.55 + cos(z * 0.5 + x * 0.15) * 0.5

func make_land() -> void:
	var heights := PackedFloat32Array()
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	for j in WIDE:
		for i in WIDE:
			var x := (i - WIDE / 2) * CELL
			var z := (j - WIDE / 2) * CELL
			heights.push_back(height(x, z))
			var checker := 0.04 * (posmod(floori(x / 2) + floori(z / 2), 2))
			tool.set_color(Color(0.3 + checker, 0.5 + checker, 0.27))
			tool.add_vertex(Vector3(x, heights[-1], z))
	for j in WIDE - 1:
		for i in WIDE - 1:
			var a := j * WIDE + i
			for k in [a, a + WIDE + 1, a + WIDE, a, a + 1, a + WIDE + 1]:
				tool.add_index(k)
	tool.generate_normals()
	world.add_ground(heights, WIDE, CELL, Vector3.ZERO)
	var paint := StandardMaterial3D.new()
	paint.vertex_color_use_as_albedo = true
	paint.roughness = 0.95
	var node := MeshInstance3D.new()
	node.mesh = tool.commit()
	node.material_override = paint
	add_child(node)

## Low stone steps, for feet to find.
func make_stairs() -> void:
	var stone := StandardMaterial3D.new()
	stone.albedo_color = Color(0.62, 0.6, 0.56)
	for i in 5:
		var mesh := BoxMesh.new()
		mesh.size = Vector3(2.4, 0.3, 0.9)
		var at := Vector3(4, height(4, -3) + 0.02 + i * 0.1, -3.0 - i * 0.9)
		world.add_box(mesh.size, Transform3D(Basis(), at), 0.0)
		var node := MeshInstance3D.new()
		node.mesh = mesh
		node.material_override = stone
		node.position = at
		add_child(node)

func make_sky() -> void:
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-48, 35, 0)
	sun.shadow_enabled = true
	add_child(sun)
	var air := Environment.new()
	air.background_mode = Environment.BG_COLOR
	air.background_color = Color(0.64, 0.79, 0.92)
	air.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	air.ambient_light_color = Color(0.75, 0.82, 0.95)
	air.ambient_light_energy = 0.55
	var sky := WorldEnvironment.new()
	sky.environment = air
	add_child(sky)

func _physics_process(delta: float) -> void:
	var way := Input.get_vector("left", "right", "up", "down") * (4.2 if Input.is_action_pressed("run") else 1.4)
	world.walk(walker, Vector3(way.x, 0, way.y), 5.0 if Input.is_action_just_pressed("jump") else 0.0)
	for other: int in others:
		var at := world.get_transform(other).origin
		if Vector2(at.x, at.z).length() > 24.0:
			others[other] = -at.normalized() * Vector3(others[other]).length()
		world.walk(other, others[other])
	world.step(delta)
	people.step(delta, camera.position)
	for event: Array in people.take_events():
		if event[0] == hero and event[1] == "step":
			steps += 1
	# those nearby look at each other
	var here := place()
	for id in range(1, others.size() + 1):
		var there := people.get_place(id).origin
		if here.distance_to(there) < 4.0:
			people.look(id, here + Vector3(0, 1.6, 0))
		else:
			people.stop_looking(id)
	camera.position = here + Vector3(1.2, 2.4, 5.0)
	camera.look_at(here + Vector3(0, 1.0, 0))
	words.text = "%s    steps %d\n%s" % [people.get_state(hero), steps, people.get_trace(hero).get_slice("\n", people.get_trace(hero).count("\n"))]

func place() -> Vector3:
	return people.get_place(hero).origin

## How far the hero's lower foot is from the ground under it, in metres.
func gap() -> float:
	var least := 9.0
	for bone: String in ["foot.L", "foot.R"]:
		var at := people.get_bone(hero, bone).origin
		least = minf(least, absf(at.y - people.get_rest(bone).y - height(at.x, at.z)))
	return least
