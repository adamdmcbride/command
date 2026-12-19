extends Node3D
## A world from the Asset Studio, seen from above and walked through. Put its folder in this one as `world`, or say where it is: WORLD=/path.
## Space: the next view. Enter: walk (W A S D and the mouse; Shift runs; Enter again to stop). O: go round it. 1 to 4: as it is, things, directions, depth.

var map := CommandMap.new()
var camera := Camera3D.new()
var view := 0
var walking := false
var circling := false
var turned := Vector2.ZERO
var seen := false
var known: Array = []


func _ready() -> void:
	add_child(map)
	camera.fov = 40
	camera.far = 4000
	add_child(camera)
	var from := OS.get_environment("WORLD")
	map.changed.connect(func() -> void:
		if not seen and not walking:
			look(view)
		elif not walking and not circling:
			newest()
		seen = true
		known = map.things())
	map.watch(from if from != "" else "res://world")


## 0: all of it; then each village from near, from the air and from the ground.
func look(to: int) -> void:
	if map.get_about().is_empty():
		return
	var side: float = map.get_about()["metres"]
	var at := village()
	view = to % 4
	match view:
		0: see(Vector3(0, -side * 0.04, 0), side * 1.55, 38, 45)
		1: see(Vector3(at.x, map.height(at), at.y), 78, 30, 25)
		2: see(Vector3(at.x, map.height(at), at.y), 120, 38, 150)
		3: see(Vector3(at.x, map.height(at) + 4, at.y), 48, 8, 60)


## The one that has just been made, from near.
func newest() -> void:
	for thing in map.things():
		if known.size() > 1 and not thing in known:
			var at: Vector3 = map.places(thing)[0].origin
			see(Vector3(at.x, map.height(Vector2(at.x, at.z)) + 5, at.z), 42, 22, 30)
			return
	if known.size() < 2 and map.things().size() > 1:
		look(1)


func see(at: Vector3, away: float, up: float, round: float) -> void:
	# round it, and then higher, until no hill is in the way
	for turn in 24:
		var way := Vector3(0, 0, 1).rotated(Vector3.RIGHT, deg_to_rad(-up - 8 * (turn / 6))).rotated(Vector3.UP, deg_to_rad(round + 60 * (turn % 6)))
		camera.position = at + way * away
		if away > 200 or clear(camera.position, at):
			break
	camera.position.y = maxf(camera.position.y, map.height(Vector2(camera.position.x, camera.position.z)) + 2.0)
	camera.look_at(at)


func away_from_land(at: Vector3, most: float) -> bool:
	return absf(at.x) > most or absf(at.z) > most


func clear(from: Vector3, to: Vector3) -> bool:
	var most: float = map.get_about()["metres"] / 2 - 6.0
	if away_from_land(from, most) and not map.get_about().get("sea", false):
		return false
	for k in 24:
		var at := from.lerp(to, k / 24.0)
		if at.y < map.height(Vector2(at.x, at.z)) + (1.5 if k > 0 else 4.0):
			return false
	return true


## Where most buildings stand together.
func village() -> Vector2:
	var spots: Array[Vector2] = []
	for thing in map.things():
		for one: Transform3D in map.places(thing) if not (thing.contains("_tree_") or thing.contains("_low_") or thing.contains("_rock_") or thing.contains("_fence")) else []:
			spots.append(Vector2(one.origin.x, one.origin.z))
	var best := Vector2.ZERO
	var most := 0
	for a in spots:
		var near := spots.filter(func(b: Vector2) -> bool: return a.distance_to(b) < 45.0)
		if near.size() > most:
			most = near.size()
			best = near.reduce(func(sum: Vector2, b: Vector2) -> Vector2: return sum + b, Vector2.ZERO) / near.size()
	return best


func walk(on: bool) -> void:
	walking = on
	Input.mouse_mode = Input.MOUSE_MODE_CAPTURED if on else Input.MOUSE_MODE_VISIBLE
	camera.fov = 65 if on else 40
	if on:
		var at := village()
		camera.position = Vector3(at.x, 0, at.y)
		turned = Vector2.ZERO
	else:
		look(view)


func _process(delta: float) -> void:
	if circling and seen:
		var side: float = map.get_about()["metres"]
		see(Vector3(0, 0, 0), side * 1.2, 30, fmod(Time.get_ticks_msec() * 0.008, 360.0))
	if not walking:
		return
	camera.rotation = Vector3(turned.y, turned.x, 0)
	var step := Vector3(Input.get_axis("ui_left", "ui_right"), 0, Input.get_axis("ui_up", "ui_down"))
	step += Vector3(float(Input.is_key_pressed(KEY_D)) - float(Input.is_key_pressed(KEY_A)), 0, float(Input.is_key_pressed(KEY_S)) - float(Input.is_key_pressed(KEY_W)))
	step = step.limit_length().rotated(Vector3.UP, turned.x) * (14.0 if Input.is_key_pressed(KEY_SHIFT) else 5.0) * delta
	var half: float = map.get_about()["metres"] / 2.0 - 1.0
	camera.position.x = clampf(camera.position.x + step.x, -half, half)
	camera.position.z = clampf(camera.position.z + step.z, -half, half)
	camera.position.y = lerpf(camera.position.y, maxf(map.height(Vector2(camera.position.x, camera.position.z)), 0.0) + 1.8, minf(1.0, delta * 10.0))


func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventMouseMotion and walking:
		turned = Vector2(turned.x - event.relative.x * 0.003, clampf(turned.y - event.relative.y * 0.003, -1.4, 1.4))
	if not event is InputEventKey or not event.is_pressed() or event.is_echo():
		return
	match event.keycode:
		KEY_SPACE: look(view + 1)
		KEY_ENTER: walk(not walking)
		KEY_O: circling = not circling
		KEY_1: map.show_as("")
		KEY_2: map.show_as("instance")
		KEY_3: map.show_as("normal")
		KEY_4: map.show_as("depth")
