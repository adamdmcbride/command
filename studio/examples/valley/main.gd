extends Node3D
## Three hundred people in two bands find their way between three fires, over hills and through a wood, and mist lies on what they have
## not seen. Thunder makes them run, and a watchman at each fire comes to meet them. Space sends them on. Physics, paths, minds,
## characters, ground, plants, fog, effects and weather, all at once.

const EACH := 150
const SIZE := 96                 # metres
const SIGHT := 2.0               # metres a cell of the fog
const CELLS := 48
const FIRES := [Vector2(-34, 30), Vector2(30, 24), Vector2(4, -36)]
const COLOURS := [Color(0.85, 0.36, 0.2), Color(0.2, 0.45, 0.85), Color(0.95, 0.8, 0.2)]
const MIST := Color(0.36, 0.43, 0.48)
const WEATHER := """
weather breeze
 wind speed 4 gust 0.4
weather thunder
 rain amount 0.5 speed 12
 wind speed 9 gust 0.6
 ground wet 0.8 puddles 0.3
 lightning every 3..5 range 20..40 bright 3
"""
const PLANS := """
mind traveller
	all
		if hears == thunder
		if heard_ago < 2.5
		do run from=$heard_at
	do walk
mind watchman
	all
		if sees == traveller
		do meet to=$seen_at
		wait 1
	all
		do stroll
		wait 2
"""
const FIRST := [Vector2(-40, -6), Vector2(-14, 38)]

var world := CommandPhysics.new()
var paths := CommandPaths.new()
var bands: Array[CommandCharacters] = [CommandCharacters.new(), CommandCharacters.new(), CommandCharacters.new()]    # the last: watchmen
var minds := CommandMinds.new()
var people := []                 # who each mind is: [its characters, its number there, its agent]
var fog := CommandFog.new()
var blasts := CommandBlasts.new()
var weather := CommandWeather.new()
var agents := PackedInt32Array()
var sight := PackedByteArray()
var target := 0                  # the fire they go to
var there := 0                   # how many have got to it
var lost := 0
var reached := 0                 # how many fires they have all got to
var frame := 0
var frights := 0                 # how many times someone ran from thunder
var met := 0                     # how many times a watchman went to meet someone
var sun := DirectionalLight3D.new()
var air := Environment.new()
var camera := Camera3D.new()
var words := Label.new()


func _ready() -> void:
	make_sky()
	make_land()
	make_wood()
	for fire: Vector2 in FIRES:
		world.add_box(Vector3(2.4, 4, 2.4), Transform3D(Basis(), on_land(fire)), 0.0)    # no one walks into it
	paths.setup(Vector3(-SIZE / 2.0, -8, -SIZE / 2.0), Vector2(SIZE, SIZE), 0.5)
	var person := paths.add_size(0.35, 1.75)
	paths.add_physics(world)
	assert(minds.read(PLANS) == "")
	for band in 2:
		make_band(band, EACH, person)
	make_band(2, FIRES.size(), person)
	make_fires()
	make_weather()
	go(0)


func height(x: float, z: float) -> float:
	return sin(x * 0.11) * cos(z * 0.09) * 3.2 + sin(x * 0.05 + z * 0.2) * 1.2


func on_land(at: Vector2, up := 0.0) -> Vector3:
	return Vector3(at.x, height(at.x, at.y) + up, at.y)


func make_land() -> void:
	var heights := PackedFloat32Array()
	for j in SIZE + 1:
		for i in SIZE + 1:
			heights.push_back(height(i - SIZE / 2.0, j - SIZE / 2.0))
	world.add_ground(heights, SIZE + 1, 1.0, Vector3.ZERO)
	var ground := CommandGround.new()
	ground.position = Vector3(-SIZE / 2.0, 0, -SIZE / 2.0)
	add_child(ground)
	ground.set_heights(heights, SIZE + 1, SIZE + 1, 1.0)
	ground.set_grass(0.4)
	# cells of the fog that have not been seen are dark
	add_child(fog)
	fog.set_grid(CELLS, CELLS, SIGHT, Vector2(-SIZE / 2.0, -SIZE / 2.0))
	fog.set_viewers([0])
	fog.set_look(MIST, Color(MIST, 0.25))
	sight.resize(CELLS * CELLS)


func make_wood() -> void:
	var chance := RandomNumberGenerator.new()
	chance.seed = 3
	var trees: Array[Transform3D] = []
	while trees.size() < 130:
		var at := Vector2(chance.randf_range(-46, 46), chance.randf_range(-46, 46))
		if not (FIRES + FIRST).any(func(fire: Vector2) -> bool: return fire.distance_to(at) < 13.0):
			trees.append(Transform3D(Basis(Vector3.UP, chance.randf() * TAU).scaled(Vector3.ONE * chance.randf_range(0.9, 1.5)), on_land(at, -0.1)))
			world.add_capsule(0.3, 3.0, Transform3D(Basis(), on_land(at, 1.2)), 0.0)
	plant(preload("res://models/pine.gd").new().mesh(), trees, 4.5, 2.0)


## Many of a plant in one draw, in the wind.
func plant(mesh: Mesh, places: Array[Transform3D], tall: float, stiff: float) -> void:
	var many := MultiMesh.new()
	many.transform_format = MultiMesh.TRANSFORM_3D
	for s in mesh.get_surface_count():
		var leaf := CommandPlantMaterial.from(mesh.surface_get_material(s))
		leaf.set_plant(tall, stiff, 0.2)
		leaf.set_two_sided(true)
		mesh.surface_set_material(s, leaf)
	many.mesh = mesh
	many.instance_count = places.size()
	for i in places.size():
		many.set_instance_transform(i, places[i])
	var node := MultiMeshInstance3D.new()
	node.multimesh = many
	add_child(node)


func make_band(band: int, count: int, person: int) -> void:
	var model := preload("res://models/person.gd").new()
	model.shirt = COLOURS[band]
	var those := bands[band]
	add_child(those)
	those.make_person()
	those.set_mesh(model.mesh())
	those.set_physics(world)
	for i in count:
		var watchman := band == 2
		var spot: Vector2 = FIRES[i] + Vector2(3, -3) if watchman else FIRST[band] + Vector2(i % 15 - 7, i / 15 - 5) * 0.9
		var at := on_land(spot, 0.95)
		var walker := world.add_walker(0.3, 1.75, at, 70.0)
		var agent := paths.add_agent(person, at - Vector3(0, 0.95, 0), 2.6 + (i * 7 % 10) * 0.08)
		paths.set_walker(agent, walker)
		var mind := minds.add("watchman" if watchman else "traveller", "watchman" if watchman else "traveller", at)
		minds.set_senses(mind, 18.0 if watchman else 0.0, 360.0, 45.0, ["traveller"] if watchman else [])
		people.append([those, those.add(walker), agent])
		if not watchman:
			agents.append(agent)


func make_fires() -> void:
	add_child(blasts)
	for fire: Vector2 in FIRES:
		blasts.burn(on_land(fire, 0.1), 2.0)
		blasts.smoke(on_land(fire, 1.0), 1.5)


func make_weather() -> void:
	add_child(weather)
	assert(weather.load_text(WEATHER) == "")
	weather.turn("breeze", 0.1)
	weather.struck.connect(func(at: Vector3) -> void: minds.noise(at, 45.0, "thunder"))


## Each does what its mind says.
func think(delta: float) -> void:
	for id in people.size():
		minds.place(id, paths.get_position(people[id][2]) + Vector3.UP)
	minds.think(delta)
	for id in minds.get_started():
		var those: CommandCharacters = people[id][0]
		var who: int = people[id][1]
		var agent: int = people[id][2]
		match minds.get_action(id):
			"walk":
				paths.set_speed(agent, 2.6 + (id * 7 % 10) * 0.08)
				those.stop_looking(who)
			"run":
				frights += 1
				paths.set_speed(agent, 4.2)
				those.look(who, minds.get_args(id).from)
			"meet":
				met += 1
				paths.go([agent], minds.get_args(id).to)
				those.look(who, minds.get_args(id).to + Vector3.UP * 1.6)
				minds.finish(id)
			"stroll":
				those.stop_looking(who)
				var fire: Vector2 = FIRES[id - agents.size()]
				paths.go([agent], on_land(fire + Vector2.from_angle(frame * 0.02) * 4.5))
				minds.finish(id)


func make_sky() -> void:
	sun.rotation_degrees = Vector3(-42, 35, 0)
	sun.light_color = Color(1.0, 0.94, 0.85)
	sun.light_energy = 1.4
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 90.0
	add_child(sun)
	air.background_mode = Environment.BG_COLOR
	air.background_color = Color(0.5, 0.62, 0.72)
	air.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	air.ambient_light_color = Color(0.7, 0.8, 0.95)
	air.ambient_light_energy = 0.5
	air.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	air.glow_enabled = true
	var sky := WorldEnvironment.new()
	sky.environment = air
	add_child(sky)
	add_child(camera)
	camera.fov = 50
	camera.position = on_land(Vector2(-28, 26), 14)
	add_child(words)
	words.position = Vector2(20, 12)
	words.add_theme_font_size_override("font_size", 20)
	words.add_theme_constant_override("outline_size", 5)
	words.add_theme_color_override("font_outline_color", Color.BLACK)


## All of them to a fire.
func go(fire: int) -> void:
	target = fire
	there = 0
	lost = 0
	paths.go(agents, on_land(FIRES[fire] + Vector2(0, -4)))


func _physics_process(delta: float) -> void:
	if Input.is_action_just_pressed("next"):
		go((target + 1) % FIRES.size())
	paths.step(delta, world)
	world.step(delta)
	think(delta)
	for those in bands:
		those.step(delta, camera.position)
	var before := there
	for agent in paths.get_arrived():
		if agent >= agents.size():
			continue
		if paths.get_state(agent) == CommandPaths.ARRIVED:
			there += 1
		else:
			lost += 1
	if there == agents.size() and before < there:
		reached += 1
		blasts.play("plasma_burst", on_land(FIRES[target], 2.0), Vector3.UP, 2.0)
	if frame % 15 == 0:
		see()
	frame += 1
	if frame == 300:
		weather.turn("thunder", 5.0)
	var rain: float = weather.state().rain * 2.0
	sun.light_energy = lerpf(1.4, 0.7, rain)
	air.background_color = Color(0.5, 0.62, 0.72).lerp(MIST, rain)
	var eye := middle() + Vector3(9, 9, 17)
	camera.position = camera.position.lerp(eye, minf(delta * 1.5, 1.0))
	camera.look_at(camera.position - Vector3(9, 8, 17))
	words.text = "%d of %d at the fire.   Space: on to the next" % [there, agents.size()]


## Where most of them are.
func middle() -> Vector3:
	var sum := Vector3.ZERO
	for agent in agents:
		sum += paths.get_position(agent)
	return sum / agents.size()


## What they see now, and what they saw before.
func see() -> void:
	for i in sight.size():
		sight[i] = mini(sight[i], CommandFog.SEEN)
	var done := {}
	for agent in agents:
		var at := paths.get_position(agent)
		var cell := Vector2i(int((at.x + SIZE / 2.0) / SIGHT), int((at.z + SIZE / 2.0) / SIGHT)) / 3 * 3
		if done.has(cell):
			continue
		done[cell] = true
		for z in range(maxi(cell.y - 7, 0), mini(cell.y + 8, CELLS)):
			for x in range(maxi(cell.x - 7, 0), mini(cell.x + 8, CELLS)):
				if (x - cell.x) * (x - cell.x) + (z - cell.y) * (z - cell.y) <= 52:
					sight[z * CELLS + x] = CommandFog.VISIBLE
	fog.set_sight(0, sight)


## 0 not seen yet, 1 seen before, 2 seen now.
func seen(fire: int) -> int:
	return fog.get_sight(on_land(FIRES[fire]))


## How far the one worst placed is from the ground, in metres.
func off_ground() -> float:
	var worst := 0.0
	for those in bands.slice(0, 2):
		for id in EACH:
			var at: Vector3 = those.get_place(id).origin
			worst = maxf(worst, absf(at.y - height(at.x, at.z)))
	return worst


func walking() -> int:
	var count := 0
	for those in bands.slice(0, 2):
		for id in EACH:
			count += int(those.get_state(id) == "move")
	return count
