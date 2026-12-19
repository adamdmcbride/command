extends Node3D
## A village on an island: up and down walk, left and right turn, space jumps.

const SPEED := 5.0

var world := CommandPhysics.new()
var land := CommandLand.new()
var hud := CommandHud.new()
var steps := AudioStreamPlayer.new()
var people: Array[CommandCharacters] = [] # one for each look: the player's is the first
var walker: int
var hero: int
var folk := {} # those who stroll about, and the way each goes
var turned := 0.0 # radians the player looks round

@onready var player: Node3D = $Player
@onready var camera: CommandCamera = $Camera


func _ready() -> void:
	var sky := CommandSky.new() # sun, sky and air
	sky.hour = 16.5
	add_child(sky)
	make_land()
	make_village()
	walker = world.add_walker(0.3, 1.75, spot(Vector2(0, 10)) + Vector3.UP, 70.0)
	hero = add_look(CommandPerson.new()).add(walker)
	for i in 6:
		var other := world.add_walker(0.3, 1.75, spot(Vector2.from_angle(i * TAU / 6) * 7) + Vector3.UP, 70.0)
		add_look(CommandPerson.new().varied(i)).add(other)
		folk[other] = Vector3.FORWARD.rotated(Vector3.UP, i * 2.0) * 1.3
	world.show(walker, player)
	camera.follow(player, "behind", 6.0)
	camera.set_walls(world, walker)
	var step := CommandSound.new()
	step.ready("step")
	steps.stream = step.stream()
	add_child(steps)
	add_child(hud)
	var menu := CommandMenu.new()
	menu.title = "{NAME}"
	menu.words = "Arrows walk and turn, space jumps"
	menu.began.connect(func(): hud.say("Welcome to the village"))
	add_child(menu)


func add_look(person: CommandPerson) -> CommandCharacters:
	var made := CommandCharacters.new()
	add_child(made)
	made.make_person()
	made.set_mesh(person.mesh())
	made.set_physics(world)
	people.append(made)
	return made


## On the land at (x, z).
func spot(at: Vector2) -> Vector3:
	return Vector3(at.x, land.height(at), at.y)


func make_land() -> void:
	land.start(Vector2(120, 120))
	land.hills(3.0, 30.0, 7)
	land.raise(Vector2.ZERO, 70.0, 6.0)
	land.erode()
	land.island(25.0, 4.0) # the sea is at height 0
	land.paint_where(1, Vector2(30, 90))
	land.paint_where(2, Vector2(0, 90), Vector2(-100, 0.7))
	$Land.set_land(land) # with grass, and waves on the sea
	world.add_ground(land.heights(), land.get_wide(), land.get_cell(), Vector3.ZERO)
	var places := Array(land.scatter(80, 4.0, 0, 25.0, Vector2(1, 100))).filter(func(at: Vector3): return Vector2(at.x, at.z).length() > 24)
	for kind in 3:
		var here := places.filter(func(at: Vector3): return places.find(at) % 3 == kind)
		var trees := MultiMesh.new()
		trees.transform_format = MultiMesh.TRANSFORM_3D
		trees.mesh = CommandCraft.thing(["tree", "spruce", "birch"][kind])
		trees.instance_count = here.size()
		for i in here.size():
			trees.set_instance_transform(i, Transform3D(Basis(Vector3.UP, randf() * TAU).scaled(Vector3.ONE * randf_range(0.8, 1.4)), here[i]))
			world.add_capsule(0.3, 4.0, Transform3D(Basis(), here[i] + Vector3.UP * 1.5), 0.0)
		var forest := MultiMeshInstance3D.new()
		forest.multimesh = trees
		add_child(forest)


func make_village() -> void:
	for i in 6: # in a ring, its way in towards +z
		var round_it := Vector2.from_angle(i * TAU / 7 + 2.5) * 16
		var at := Transform3D(Basis.looking_at(Vector3(-round_it.x, 0, -round_it.y)), spot(round_it))
		var house := MeshInstance3D.new()
		house.mesh = CommandCraft.thing(["house", "cottage", "cabin"][i % 3], i + 1)
		house.transform = at
		add_child(house)
		world.add_box(Vector3(5.5, 5, 6.5), at.translated(Vector3.UP * 1.5), 0.0)


func _physics_process(delta: float) -> void:
	turned -= Input.get_axis("left", "right") * 2.5 * delta
	var ahead := Vector3.FORWARD.rotated(Vector3.UP, turned) * Input.get_axis("down", "up")
	world.walk(walker, ahead * SPEED, 5.0 if Input.is_action_just_pressed("jump") else 0.0)
	for other: int in folk:
		var at := world.get_transform(other).origin
		if Vector2(at.x, at.z).length() > 11.0: # back to the middle
			folk[other] = -Vector3(at.x, 0, at.z).normalized().rotated(Vector3.UP, randf_range(-0.6, 0.6)) * 1.3
		world.walk(other, folk[other])
	world.step(delta)
	for one in people:
		one.step(delta, camera.position)
	people[0].face(hero, Vector3.FORWARD.rotated(Vector3.UP, turned))
	for event: Array in people[0].take_events():
		if event[1] == "step":
			steps.play()
	$Land.part_grass([player.position])
	player.rotation.y = turned
	camera.face(rad_to_deg(turned), -12.0)
