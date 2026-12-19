extends Node3D
## Gather the six gems in the yard. Arrows walk, space jumps, X smashes crates, V changes the view. Everything seen and heard is made by code.

const VIEWS := ["behind", "top", "side", "eyes"]
const GEMS := [Vector3(0, 0.6, 4), Vector3(-5, 0.6, 1), Vector3(5, 0.6, -2), Vector3(0, 0.6, -6.5), Vector3(-6, 0.6, -5), Vector3(6, 2.3, 5)]

var world := CommandPhysics.new()
var camera := CommandCamera.new()
var made := {}
var sounds := {}
var hero: int
var body: Node3D
var gems: Array[Node3D] = []
var view := 0
var step := 0.0
var crates := {} # body: node
var rubble := CommandRubble.new()

func _ready() -> void:
	make_sky()
	for sound in ["coin", "jump", "step", "win", "whoosh", "hit"]:
		sounds[sound] = AudioStreamPlayer.new()
		var wav := CommandSound.new()
		wav.ready(sound)
		sounds[sound].stream = wav.stream()
		add_child(sounds[sound])
	block(Vector3(0, -0.5, 0), Vector3(24, 1, 24), "grass")
	block(Vector3(0, -0.46, 2), Vector3(3, 1, 16), "cobbles")
	for side in [-1, 1]:
		block(Vector3(side * 12, 1, 0), Vector3(0.6, 2.4, 24.6), "stone")
		block(Vector3(0, 1, side * 12), Vector3(24.6, 2.4, 0.6), "stone")
		block(Vector3(side * 2.7, 1.5, -5), Vector3(3.4, 3, 0.4), "brick")       # the house, with a doorway
		block(Vector3(side * 4.2, 1.5, -7.2), Vector3(0.4, 3, 4), "brick")
	block(Vector3(0, 1.5, -9.4), Vector3(8.8, 3, 0.4), "brick")
	block(Vector3(0, 2.75, -5), Vector3(2, 0.5, 0.4), "wood")
	block(Vector3(0, -0.44, -7.2), Vector3(8, 1, 4), "planks")
	block(Vector3(0, 3.2, -7.2), Vector3(9.6, 0.4, 5.2), "tiles", Color(0.6, 0.25, 0.18))
	block(Vector3(6, 0.5, 5), Vector3(2.4, 1.2, 2.4), "plates")
	block(Vector3(6, 1.3, 5), Vector3(1.2, 0.6, 1.2), "rust")
	block(Vector3(-7, 0.4, 6), Vector3(3, 1, 3), "stone")
	block(Vector3(-7, 0.6, 6), Vector3(2.4, 0.7, 2.4), "lava")
	for i in 5:
		var at := Transform3D(Basis(), Vector3(-8.5 + i % 3 * 1.05 + i / 3 * 0.5, 0.6 + i / 3, -0.5))
		crates[world.add_box(Vector3.ONE, at, 20.0)] = show_model(shape(Vector3.ONE, "wood"), at.origin)
		world.show(crates.keys()[-1], crates.values()[-1])
	add_child(rubble)
	rubble.make(shape(Vector3.ONE, "wood"), world, 16)
	for at: Vector3 in GEMS:
		var gem := CommandModel.new()
		gem.paint(Color(0.2, 0.9, 1.0), 0.1, 0.2, 1.5)
		gem.ball(0.28, 4)
		gems.push_back(show_model(gem, at))
	hero = world.add_walker(0.35, 1.7, Vector3(0, 0.9, 9), 70.0)
	var pill := CommandModel.new()
	pill.paint_with(surface("leather", Color(0.85, 0.45, 0.15)))
	pill.box(Vector3(0.6, 1.7, 0.5))
	pill.bevel(0.2, 4)
	body = show_model(pill, Vector3(0, 0.9, 9))
	world.show(hero, body)
	add_child(camera)
	camera.height = 0.9
	camera.set_walls(world, hero)
	camera.follow(body, "behind", 5.0)
	camera.shots([
		{"from": Vector3(-9, 5, 11), "to": Vector3(3, 4, 10), "look": Vector3(0, 0.5, -4), "seconds": 3.0},
		{"from": Vector3(1.5, 0.8, 1), "to": Vector3(0.5, 1.2, -3), "look": Vector3(0, 1, -7), "seconds": 2.0, "wide": 50}])

func surface(kind: String, color := Color(0, 0, 0, 0)) -> Material:
	var key := kind + color.to_html()
	if not made.has(key):
		made[key] = CommandSurface.make(kind, color)
	return made[key]

func show_model(model: CommandModel, at: Vector3) -> Node3D:
	var node := MeshInstance3D.new()
	node.mesh = model.mesh()
	node.position = at
	add_child(node)
	return node

func block(at: Vector3, size: Vector3, kind: String, color := Color(0, 0, 0, 0)) -> void:
	world.add_box(size, Transform3D(Basis(), at), 0.0)
	show_model(shape(size, kind, color), at)

func shape(size: Vector3, kind: String, color := Color(0, 0, 0, 0)) -> CommandModel:
	var model := CommandModel.new()
	model.paint_with(surface(kind, color))
	model.box(size)
	model.bevel(0.04, 2)
	return model

func smash() -> void:
	for crate: int in crates.keys():
		var at := world.get_transform(crate)
		if at.origin.distance_to(body.position) < 2.2:
			world.remove(crate)
			crates[crate].queue_free()
			crates.erase(crate)
			rubble.smash(at, body.position)
			camera.shake(0.5)
			sounds.hit.play()

func make_sky() -> void:
	var sky := WorldEnvironment.new()
	sky.environment = Environment.new()
	sky.environment.background_mode = Environment.BG_SKY
	sky.environment.sky = Sky.new()
	sky.environment.sky.sky_material = ProceduralSkyMaterial.new()
	sky.environment.tonemap_mode = Environment.TONE_MAPPER_AGX
	sky.environment.ssao_enabled = true
	add_child(sky)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-42, 35, 0)
	sun.light_energy = 1.5
	sun.shadow_enabled = true
	add_child(sun)

func _process(delta: float) -> void:
	for gem in gems:
		gem.rotate_y(delta * 2.0)

func _physics_process(delta: float) -> void:
	if camera.in_shots():
		if Input.is_anything_pressed():
			camera.skip()
		world.step(delta)
		return
	if Input.is_action_just_pressed("view"):
		view = (view + 1) % VIEWS.size()
		camera.follow(body, VIEWS[view], [5.0, 14.0, 11.0, 0.0][view])
		sounds.whoosh.play()
	var way := Input.get_vector("left", "right", "up", "down").rotated(-deg_to_rad(camera.get_yaw()))
	var jump := 5.0 if Input.is_action_just_pressed("jump") and world.on_floor(hero) else 0.0
	if jump > 0.0:
		sounds.jump.play()
	world.walk(hero, Vector3(way.x, 0, way.y) * 4.5, jump)
	world.step(delta)
	if Input.is_action_just_pressed("smash"):
		smash()
	if way.length() > 0.1:
		body.rotation.y = lerp_angle(body.rotation.y, atan2(-way.x, -way.y), 0.2)
		step += delta
		if step > 0.32 and world.on_floor(hero):
			step = 0.0
			sounds.step.play()
	for gem: Node3D in gems.duplicate():
		if gem.position.distance_to(body.position) < 1.1:
			gems.erase(gem)
			gem.queue_free()
			camera.shake(0.25)
			sounds["coin" if gems else "win"].play()
