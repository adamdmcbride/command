extends Node3D
## Cloth, rope and jelly. Arrows walk the one in the cape, space throws a ball, tab looks at another thing.

const VIEWS := [[Vector3(0.6, 1.7, 3.6), Vector3(0, 1.0, 0)], [Vector3(-5.6, 2.6, -0.4), Vector3(-6.0, 2.9, -4)],
	[Vector3(-1.2, 1.7, 0.2), Vector3(-2, 1.4, -4)], [Vector3(4.2, 2.2, 2.0), Vector3(3.4, 2.2, -4)], [Vector3(5.2, 2.2, 4.2), Vector3(7.8, 0.9, 0.2)]]

var world := CommandPhysics.new()
var people := CommandCharacters.new()
var camera := Camera3D.new()
var drawn := {}  # body: the node that shows it
var view := 0
var hero: int
var walker: int
var wrecker: int
var flag: CommandSoft
var cape: CommandSoft
var curtain: CommandSoft
var chain: CommandSoft
var jellies: Array[CommandSoft] = []

func _ready() -> void:
	var sky := CommandSky.new()
	sky.hour = 15.5
	sky.clouds = 0.3
	add_child(sky)
	add_child(camera)
	world.set_wind(Vector3(3.5, 0, -0.6))
	box(Vector3(60, 1, 60), Vector3(0, -0.5, 0), 0.0, Color(0.42, 0.43, 0.4))
	make_person()
	# a flag on its pole
	box(Vector3(0.08, 4, 0.08), Vector3(-7.5, 2, -4), 0.0, Color(0.75, 0.75, 0.75))
	flag = soft(Vector3(-6.24, 3.2, -4))
	flag.make_cloth(world, Vector2(2.4, 1.5), "left", Color(0.75, 0.08, 0.06))
	# a curtain on a rail
	for x: float in [-3.7, -0.3]:
		box(Vector3(0.1, 2.8, 0.1), Vector3(x, 1.4, -4), 0.0, Color(0.3, 0.2, 0.12))
	box(Vector3(3.5, 0.08, 0.08), Vector3(-2, 2.76, -4), 0.0, Color(0.3, 0.2, 0.12))
	curtain = soft(Vector3(-2, 1.42, -4))
	curtain.make_cloth(world, Vector2(3.1, 2.55), "top", Color(0.12, 0.2, 0.42))
	# a wrecking ball, a wall to wreck, and a rope between two posts
	wrecker = ball(0.45, Vector3(0.8, 3.0, -4), 150.0, Color(0.15, 0.15, 0.17))
	chain = soft(Vector3.ZERO)
	chain.make_rope(world, Vector3(3.4, 5.2, -4), Vector3(0.8, 3.4, -4), -1, wrecker, 1.0, 0.04, "chain")
	for i in 20:
		box(Vector3(0.4, 0.4, 0.4), Vector3(4.2, 0.2 + 0.4 * (i % 5), -4.8 + 0.41 * (i / 5)), 4.0, Color(0.6, 0.4, 0.2))
	for x: float in [6.0, 9.0]:
		box(Vector3(0.15, 2.4, 0.15), Vector3(x, 1.2, -4), 0.0, Color(0.3, 0.2, 0.12))
	soft(Vector3.ZERO).make_rope(world, Vector3(6, 2.3, -3.9), Vector3(9, 2.3, -3.9), -1, -1, 1.15, 0.04)
	# jelly, down the stairs
	for i in 4:
		box(Vector3(0.8, 0.3 + 0.3 * i, 3), Vector3(6.4 + 0.8 * i, 0.15 + 0.15 * i, 0.5), 0.0, Color(0.6, 0.58, 0.55))
	for i in 3:
		var jelly := soft(Vector3(8.8 - 0.2 * i, 2.6 + 1.1 * i, -0.3 + 0.8 * i), Vector3(0.3, 0.5 * i, 0.2))
		jelly.material_override = paint([Color(0.9, 0.15, 0.2), Color(0.2, 0.75, 0.25), Color(0.95, 0.6, 0.1)][i], 0.08)
		var cube := CommandModel.new()
		cube.box(Vector3(0.6, 0.6, 0.6))
		cube.bevel(0.06, 3)
		jelly.make_jelly(world, cube.mesh(), 15.0, 0.2)
		jellies.push_back(jelly)

func make_person() -> void:
	add_child(people)
	people.make_person()
	people.set_mesh(preload("res://models/person.gd").new().mesh())
	people.set_physics(world)
	walker = world.add_walker(0.3, 1.75, Vector3(0, 0.9, 0), 70.0)
	hero = people.add(walker)
	people.step(0.0, Vector3.ZERO)
	cape = soft(Vector3.ZERO)
	cape.make_cape(world, people, hero)

func soft(at: Vector3, turn := Vector3.ZERO) -> CommandSoft:
	var made := CommandSoft.new()
	made.position = at
	made.rotation = turn
	add_child(made)
	return made

func paint(color: Color, rough := 0.9) -> StandardMaterial3D:
	var made := StandardMaterial3D.new()
	made.albedo_color = color
	made.roughness = rough
	return made

func show_body(body: int, mesh: Mesh, color: Color) -> int:
	var node := MeshInstance3D.new()
	node.mesh = mesh
	node.material_override = paint(color)
	node.transform = world.get_transform(body)
	add_child(node)
	drawn[body] = node
	return body

func box(size: Vector3, at: Vector3, mass: float, color: Color) -> int:
	var mesh := BoxMesh.new()
	mesh.size = size
	return show_body(world.add_box(size, Transform3D(Basis(), at), mass), mesh, color)

func ball(radius: float, at: Vector3, mass: float, color: Color) -> int:
	var mesh := SphereMesh.new()
	mesh.radius = radius
	mesh.height = radius * 2.0
	return show_body(world.add_sphere(radius, at, mass), mesh, color)

func throw() -> void:
	var thrown := ball(0.22, Vector3(-2, 1.2, -1), 4.0, Color(0.95, 0.8, 0.2))
	world.set_motion(thrown, Vector3(0, 2, -9), Vector3.ZERO)

func _physics_process(delta: float) -> void:
	if Input.is_action_just_pressed("throw"):
		throw()
	if Input.is_action_just_pressed("look"):
		view = (view + 1) % VIEWS.size()
	var way := Input.get_vector("left", "right", "up", "down") * 3.0
	world.walk(walker, Vector3(way.x, 0, way.y))
	world.step(delta)
	for body: int in drawn:
		drawn[body].transform = world.get_transform(body)
	people.step(delta, camera.position)
	var here := people.get_place(hero).origin if view == 0 else Vector3.ZERO
	camera.position = VIEWS[view][0] + here
	camera.look_at(VIEWS[view][1] + here)

## The middle of a soft thing.
func middle(of: CommandSoft) -> Vector3:
	var sum := Vector3.ZERO
	for point in of.get_points():
		sum += point
	return sum / of.get_points().size()

## How high the lowest jelly is.
func lowest() -> float:
	return jellies.map(func(jelly: CommandSoft) -> float: return middle(jelly).y).min()
