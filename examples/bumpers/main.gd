extends Node3D
## Knock the others off the plate, over a network. Arrows roll, space hits all that is near. H hosts, J joins a game found.

const PLATE := 8.0

var online := CommandOnline.new()
# the game: only begin and step change it
var world: CommandPhysics
var balls := {} # player: {"body", "node", "roll", "falls"}
var crates := {} # body: node
var until_crate := 0
var hits := 0
# this player's
var rolls := Vector2()

func _ready() -> void:
	add_child(online)
	online.run(begin, step, func() -> int: return hash([world.get_hash(), until_crate, hits, balls.keys()]), 60)
	var thud := CommandSound.new()
	thud.ready("hit")
	$Thud.stream = thud.stream()
	online.look()
	online.start()

func _process(_delta: float) -> void:
	var now := Input.get_vector("left", "right", "up", "down")
	if now != rolls:
		rolls = now
		online.give({"roll": rolls})
	if Input.is_action_just_pressed("jump"):
		online.give({"hit": true})
	var lines: Array[String] = []
	for player: int in balls:
		lines.append("%s fell %d times" % [online.players[player].name if online.players.has(player) else "Player", balls[player].falls])
	$Words.text = "\n".join(lines) + "\n" + online.status

func _unhandled_key_input(event: InputEvent) -> void:
	if event.is_pressed() and event.keycode == KEY_H:
		online.host("Host")
		online.start()
	elif event.is_pressed() and event.keycode == KEY_J and not online.games.is_empty():
		online.join("Guest", online.games[0].address, online.games[0].port)

func begin(setup: Dictionary) -> void:
	for node in $Things.get_children():
		node.free()
	world = CommandPhysics.new()
	balls = {}
	crates = {}
	until_crate = 60
	hits = 0
	var plate := CylinderMesh.new()
	plate.top_radius = PLATE
	plate.bottom_radius = PLATE
	plate.height = 1.0
	var node := thing(plate, Color(0.75, 0.72, 0.66))
	node.position.y = -0.5
	world.add_mesh(plate, node.transform)
	for player: int in setup.players:
		add_ball(player)

func step(orders: Array) -> void:
	for order in orders:
		var player: int = order[0]
		var what: Variant = order[1]
		if what is String and what == "joined":
			add_ball(player)
		elif what is String and what == "left" and balls.has(player):
			world.remove(balls[player].body)
			online.remove(balls[player].node)
			balls.erase(player)
		elif what is Dictionary and balls.has(player):
			if what.get("roll") is Vector2:
				balls[player].roll = what.roll.limit_length(1.0)
			if what.get("hit") is bool:
				hit(player)
	for player: int in balls:
		var ball: Dictionary = balls[player]
		var at := world.get_transform(ball.body).origin
		world.push(ball.body, Vector3(ball.roll.x, 0, ball.roll.y) * 0.5, at + Vector3.UP * 0.4)
		if at.y < -8.0:
			ball.falls += 1
			world.set_transform(ball.body, place(player))
			world.set_motion(ball.body, Vector3.ZERO, Vector3.ZERO)
	until_crate -= 1
	if until_crate == 0:
		until_crate = 90
		add_crate()
	for body: int in crates.keys():
		if world.get_transform(body).origin.y < -8.0:
			world.remove(body)
			online.remove(crates[body])
			crates.erase(body)
	world.step(1.0 / 60.0)

func hit(player: int) -> void:
	hits += 1
	if online.once("hit"):
		$Thud.play()
	var from := world.get_transform(balls[player].body).origin
	for body: int in crates.keys() + balls.values().map(func(ball: Dictionary) -> int: return ball.body):
		var away := world.get_transform(body).origin - from
		if body != balls[player].body and away.length() < 3.0:
			world.push(body, (away.normalized() + Vector3.UP * 0.4) * 6.0, from + away)

func add_ball(player: int) -> void:
	var mesh := SphereMesh.new()
	mesh.radius = 0.6
	mesh.height = 1.2
	var node := thing(mesh, Color.from_hsv(fmod(player * 0.382, 1.0), 0.7, 0.9))
	node.transform = place(player)
	balls[player] = {"body": world.add_sphere(0.6, node.position, 1.5), "node": node, "roll": Vector2(), "falls": 0}
	world.show(balls[player].body, node)

func add_crate() -> void:
	var mesh := BoxMesh.new()
	var node := thing(mesh, Color(0.62, 0.42, 0.22))
	node.transform = Transform3D(Basis(Vector3.UP, randf() * TAU), Vector3(randf_range(-5, 5), 6, randf_range(-5, 5)))
	var body := world.add_box(Vector3.ONE, node.transform, 1.0)
	crates[body] = node
	world.show(body, node)

func place(player: int) -> Transform3D:
	return Transform3D(Basis(), Vector3(5, 2, 0).rotated(Vector3.UP, player * PI * 0.618))

func thing(mesh: Mesh, color: Color) -> MeshInstance3D:
	var node := MeshInstance3D.new()
	var paint := StandardMaterial3D.new()
	paint.albedo_color = color
	mesh.surface_set_material(0, paint)
	node.mesh = mesh
	$Things.add_child(node)
	return node
