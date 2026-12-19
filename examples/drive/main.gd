extends Node3D
## Drive through all the crates. Arrows drive and steer, space brakes, R puts the car back on its wheels.

const ROAD: Array[Vector2] = [Vector2(0, 60), Vector2(-28, 48), Vector2(-50, 10), Vector2(-30, -32), Vector2(5, -55), Vector2(45, -40), Vector2(55, 5), Vector2(30, 45), Vector2(0, 60)]

var world := CommandPhysics.new()
var land := CommandLand.new()
var crates := {} # body: node
var hit := AudioStreamPlayer.new()
var motor := AudioStreamPlayer.new()

@onready var car: CommandCar = $Car
@onready var rubble: CommandRubble = $Rubble
@onready var camera: CommandCamera = $Camera

func _ready() -> void:
	make_land()
	car.position = spot(Vector2(0, 60)) + Vector3.UP
	car.look_at(Vector3(-28, car.position.y, 48))
	car.make(world, preload("res://models/car.gd").new().mesh())
	var crate := preload("res://models/crate.gd").new()
	rubble.make(crate, world, 12)
	var wood := crate.mesh()
	for i in ROAD.size() - 1: # a wall of six across each stretch of the road
		var from: Vector2 = ROAD[i]
		var along := (ROAD[i + 1] - from).normalized()
		for k in 6:
			var at := from.lerp(ROAD[i + 1], 0.6) + along.orthogonal() * (k % 3 - 1) * 1.15
			var node := MeshInstance3D.new()
			node.mesh = wood
			node.transform = Transform3D(Basis(Vector3.UP, -along.angle()), spot(at) + Vector3.UP * (0.56 + k / 3 * 1.11))
			add_child(node)
			crates[world.add_box(Vector3.ONE * 1.1, node.transform, 25.0)] = node
			world.show(crates.keys()[-1], node)
	camera.height = 1.0
	camera.set_walls(world, car.get_body())
	camera.follow(car, "behind", 7.0)
	var thud := CommandSound.new()
	thud.ready("hit")
	hit.stream = thud.stream()
	var engine := CommandSound.new()
	engine.ready("engine")
	motor.stream = engine.stream()
	motor.volume_db = -14
	add_child(hit)
	add_child(motor)
	motor.play()

## On the land at (x, z).
func spot(at: Vector2) -> Vector3:
	return Vector3(at.x, land.height(at), at.y)

func make_land() -> void:
	land.start(Vector2(180, 180))
	land.hills(5.0, 45.0, 3)
	land.erode()
	land.road(PackedVector2Array(ROAD), 9.0)
	land.paint_where(1, Vector2(30, 90))
	$Land.mesh = land.mesh()
	world.add_ground(land.heights(), land.get_wide(), land.get_cell(), Vector3.ZERO)

func _physics_process(delta: float) -> void:
	car.drive(Input.get_axis("down", "up"), Input.get_axis("left", "right"), Input.get_action_strength("jump"))
	if Input.is_action_just_pressed("again"):
		car.upright()
	world.step(delta)
	var began := world.get_began()
	for i in range(0, began.size(), 2):
		for pair: Vector2i in [Vector2i(began[i], began[i + 1]), Vector2i(began[i + 1], began[i])]:
			if pair.x == car.get_body() and crates.has(pair.y) and absf(car.get_speed()) > 3.0:
				smash(pair.y)
	motor.pitch_scale = 0.7 + absf(car.get_speed()) * 0.05
	$Words.text = "%d km/h   %d crates" % [absf(car.get_speed()) * 3.6, crates.size()] if crates else "All smashed!"

func smash(crate: int) -> void:
	rubble.smash(world.get_transform(crate), car.position, absf(car.get_speed()) * 0.8, 25.0)
	world.remove(crate)
	crates[crate].queue_free()
	crates.erase(crate)
	camera.shake(0.2)
	hit.play()
