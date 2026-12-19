class_name CommandStrategyCamera
extends Camera3D
## A camera over a place on the ground, for games seen from above. The player moves
## it by mouse, keys, pad, trackpad or fingers; the game by go, fit and follow. All
## lengths go by `nearest`, so that it feels the same in any units.

const START := 53.13                       # degrees down
const EDGE := 6.0                          # pixels
const STEP := 0.15                         # what a notch of the wheel changes the distance by, as a factor
const GLIDE := 0.045                       # seconds that half of a small movement takes
const HISTORY := 32
# unless the game has actions of these names
const ACTIONS := {
	"camera_left": [[KEY_LEFT, KEY_A], JOY_AXIS_RIGHT_X, -1.0], "camera_right": [[KEY_RIGHT, KEY_D], JOY_AXIS_RIGHT_X, 1.0],
	"camera_up": [[KEY_UP, KEY_W], JOY_AXIS_RIGHT_Y, -1.0], "camera_down": [[KEY_DOWN, KEY_S], JOY_AXIS_RIGHT_Y, 1.0],
	"camera_in": [[KEY_PAGEUP], JOY_AXIS_TRIGGER_RIGHT, 1.0], "camera_out": [[KEY_PAGEDOWN], JOY_AXIS_TRIGGER_LEFT, 1.0],
	"camera_turn_left": [[KEY_Q], -1, 0.0], "camera_turn_right": [[KEY_E], -1, 0.0],
}

var place := Vector3.ZERO                  # what it looks at
var distance := 60.0
var yaw := 0.0                             # degrees, as CommandCamera's
var pitch := START                         # degrees down
var nearest := 10.0
var farthest := 1000.0
var area := Rect2()                        # x and z that the place stays in
var ground := Callable()                   # func(at: Vector2) -> float: how high it is there
var sun: DirectionalLight3D                # its shadows reach as far as is seen
var pan_speed := 1.0
var zoom_speed := 1.0
var edge_scroll := true
var player_moves := true
var touch := CommandTouch.new()

var _now := {}                             # the view as drawn; the variables are where it goes
var _flight := {}
var _followed: Array = []
var _back: Array = []
var _ahead: Array = []
var _shaking := 0.0
var _clock := 0.0
var _coast := Vector2.ZERO                 # pixels a frame, after a finger's flick
var _mouse_in := false
# two fingers on a trackpad: up to Godot 4.7 the movement was told times 0.03
var _pan_factor := 0.03 if int(Engine.get_version_info()["hex"]) < 0x040800 else 1.0


func _ready() -> void:
	process_mode = PROCESS_MODE_ALWAYS     # (one looks round a paused game)
	process_priority = 1000                # after what it follows
	for action: String in ACTIONS:
		if not InputMap.has_action(action):
			_make_action(action)
	get_window().mouse_exited.connect(func() -> void: _mouse_in = false)
	touch.dragged.connect(func(_at: Vector2, by: Vector2) -> void: _drag(by))
	touch.drag_ended.connect(func(_at: Vector2, speed: Vector2) -> void: _coast = speed)
	touch.two_fingers.connect(func(middle: Vector2, by: Vector2, scale: float, turned: float) -> void:
		_drag(by)
		zoom(log(clampf(scale, 0.5, 2.0)) / STEP, middle)
		turn(Vector2(-rad_to_deg(turned), 0.0)))
	make_current()


func _make_action(action: String) -> void:
	InputMap.add_action(action, 0.2)
	for key: Key in ACTIONS[action][0]:
		var event := InputEventKey.new()
		event.physical_keycode = key
		InputMap.action_add_event(action, event)
	if ACTIONS[action][1] >= 0:
		var stick := InputEventJoypadMotion.new()
		stick.device = -1
		stick.axis = ACTIONS[action][1]
		stick.axis_value = ACTIONS[action][2]
		InputMap.action_add_event(action, stick)


# ---- the game's ----

## To a place, a node or a get_view(). Distance 0: as before.
func go(to: Variant, far_off := 0.0, seconds := 0.6) -> void:
	var there := get_view()
	if to is Dictionary:
		there.merge(to, true)
	else:
		there["place"] = (to as Node3D).global_position if to is Node3D else to
	if far_off > 0.0:
		there["distance"] = far_off
	if _apart(place, there["place"]) > nearest * 0.8:
		_push(_back, get_view())
		_ahead.clear()
	_fly(there, seconds)


## Where all of these (nodes or places) are seen; with none, all of the area.
func fit(things: Array = [], seconds := 0.6) -> void:
	if things.is_empty():
		var middle := area.get_center()
		go(Vector3(middle.x, _height(middle, 0.0), middle.y), maxf(area.size.x, area.size.y) * 1.05, seconds)
		return
	var box := AABB(_place_of(things[0]), Vector3.ZERO)
	for thing in things:
		box = box.expand(_place_of(thing))
	go(box.get_center(), maxf(nearest * 5.6, box.size.length() * 1.2), seconds)


## Stays with these until the player pans; with none it stops.
func follow(nodes: Array = []) -> void:
	_followed = nodes.duplicate()
	_flight = {}


func is_following() -> bool:
	return not _followed.is_empty()


## The view before the last go or fit, or forward again. False: there is none.
func back(forward := false) -> bool:
	var from := _ahead if forward else _back
	if from.is_empty():
		return false
	_push(_back if forward else _ahead, get_view())
	_fly(from.pop_back(), 0.35)
	return true


func get_view() -> Dictionary:
	return {"place": place, "distance": distance, "yaw": yaw, "pitch": pitch}


## What of the ground is at a pixel; Vector3.INF for the sky.
func place_under(screen: Vector2) -> Vector3:
	var from := project_ray_origin(screen)
	var way := project_ray_normal(screen)
	if not ground.is_valid():
		var meets: Variant = Plane(Vector3.UP, place.y).intersects_ray(from, way)
		return meets if meets != null else Vector3.INF
	var before := 0.0
	var t := 0.0
	while t < far:
		var at := from + way * t
		var over := at.y - _height(Vector2(at.x, at.z), 0.0)
		if over <= 0.0:
			for i in 16:
				var half := (before + t) * 0.5
				at = from + way * half
				if at.y > _height(Vector2(at.x, at.z), 0.0):
					before = half
				else:
					t = half
			return from + way * t
		before = t
		t += maxf(over * 0.5, nearest * 0.05 + t * 0.005)
	return Vector3.INF


## Over the ground, in metres: right and down the screen.
func pan(by: Vector2) -> void:
	_flight = {}
	_followed = []
	by = by.rotated(-deg_to_rad(yaw))
	place = _inside(place + Vector3(by.x, 0.0, by.y))


## Notches of a wheel; nearer is positive. What is at that pixel stays there.
func zoom(steps: float, screen := Vector2.INF) -> void:
	_flight = {}
	var was := distance
	distance = clampf(distance * exp(-clampf(steps, -20.0, 20.0) * STEP), nearest, farthest)
	if steps > 0.0 and screen.is_finite() and _followed.is_empty():
		var under := place_under(screen)
		if under.is_finite():              # (all shrinks toward it, so on the way there it stays too)
			place = under + (place - under) * (distance / was)
			var way := project_ray_normal(screen)
			if ground.is_valid() and absf(way.y) > 0.1:  # (and the place stays on the ground)
				var to := under - global_basis.z * distance
				for i in 8:
					place = to - way * ((to.y - _height(Vector2(place.x, place.z), 0.0)) / way.y)
			place = _inside(place)


## By a mouse or stick.
func turn(degrees: Vector2) -> void:
	_flight = {}
	yaw -= degrees.x
	pitch = clampf(pitch + degrees.y, _lowest(distance), 88.0)


func shake(much := 0.4) -> void:
	_shaking = clampf(_shaking + much, 0.0, 1.0)


# ---- each frame ----

func _process(delta: float) -> void:
	# (real seconds, in slow motion too)
	var step := delta / maxf(Engine.time_scale, 0.001)
	if player_moves and is_current():
		_read(step)
	if not _followed.is_empty():
		_stay_with()
	if not _flight.is_empty():
		_flight["t"] = minf(_flight["t"] + step / _flight["seconds"], 1.0)
		_set_view(_between(_flight["from"], _flight["to"], smoothstep(0.0, 1.0, _flight["t"])))
		_now = get_view()
		if _flight["t"] >= 1.0:
			_flight = {}
	else:
		place.y = lerpf(place.y, _height(Vector2(place.x, place.z), place.y), 1.0 - pow(0.5, step / 0.1))
		_now = _between(_now, get_view(), 1.0 - pow(0.5, step / GLIDE)) if not _now.is_empty() else get_view()
	_place_it(step)


func _place_it(step: float) -> void:
	var far_off: float = _now["distance"]
	var turned := Basis.from_euler(Vector3(-deg_to_rad(maxf(_now["pitch"], _lowest(far_off))), deg_to_rad(_now["yaw"]), 0.0))
	var at: Vector3 = _now["place"] + turned.z * far_off
	var floor_y := _height(Vector2(at.x, at.z), -INF) + nearest * 0.15
	if at.y < floor_y:                     # low over a hill
		at.y = floor_y
		turned = Basis.looking_at(_now["place"] - at)
	global_transform = Transform3D(turned, at)
	far = maxf(far, far_off * 4.0)
	if is_instance_valid(sun):             # (from near, all of the shadow map is for what is near)
		sun.directional_shadow_max_distance = clampf(far_off * 2.6, nearest * 7.5, nearest * 250.0)
	if _shaking > 0.0 or h_offset != 0.0:
		_clock += step
		var much := _shaking * _shaking * far_off * 0.01
		h_offset = much * sin(_clock * 37.1)
		v_offset = much * sin(_clock * 41.7 + 1.0)
		_shaking = move_toward(_shaking, 0.0, step * 1.6)


## How low it may look: 5 degrees close in, 22 from far out, where a low view is all sky.
func _lowest(far_off: float) -> float:
	return lerpf(5.0, 22.0, clampf((far_off / nearest - 4.4) / 11.2, 0.0, 1.0))


func _set_view(view: Dictionary) -> void:
	place = view["place"]
	distance = view["distance"]
	yaw = view["yaw"]
	pitch = view["pitch"]


static func _between(a: Dictionary, b: Dictionary, much: float) -> Dictionary:
	return {"place": a["place"].lerp(b["place"], much), "distance": lerpf(a["distance"], b["distance"], much),
		"yaw": lerpf(a["yaw"], b["yaw"], much), "pitch": lerpf(a["pitch"], b["pitch"], much)}


func _fly(there: Dictionary, seconds: float) -> void:
	_followed = []
	_flight = {}
	_coast = Vector2.ZERO
	there["place"] = _inside(there["place"])
	there["place"].y = _height(Vector2(there["place"].x, there["place"].z), there["place"].y)
	there["distance"] = clampf(there["distance"], nearest, farthest)
	there["yaw"] = yaw + wrapf(there["yaw"] - yaw, -180.0, 180.0)
	if seconds <= 0.0 or _now.is_empty():
		_set_view(there)
		_now = {}
	else:
		_flight = {"from": get_view(), "to": there, "t": 0.0, "seconds": seconds}


func _stay_with() -> void:
	_followed = _followed.filter(func(node: Variant) -> bool: return is_instance_valid(node) and node is Node3D and node.is_inside_tree())
	if _followed.is_empty():
		return
	var middle := Vector3.ZERO
	for node: Node3D in _followed:
		middle += node.global_position / _followed.size()
	place = _inside(Vector3(middle.x, place.y if ground.is_valid() else middle.y, middle.z))


func _inside(at: Vector3) -> Vector3:
	if area.has_area():
		at.x = clampf(at.x, area.position.x, area.end.x)
		at.z = clampf(at.z, area.position.y, area.end.y)
	return at


func _height(at: Vector2, otherwise: float) -> float:
	return ground.call(at) if ground.is_valid() else otherwise


static func _place_of(thing: Variant) -> Vector3:
	return thing.global_position if thing is Node3D else thing


static func _apart(a: Vector3, b: Vector3) -> float:
	return Vector2(a.x - b.x, a.z - b.z).length()


func _push(stack: Array, view: Dictionary) -> void:
	if not stack.is_empty() and _apart(stack.back()["place"], view["place"]) <= nearest * 0.8:
		stack.pop_back()
	stack.append(view)
	if stack.size() > HISTORY:
		stack.pop_front()


# ---- the player's ----

## What is held down.
func _read(step: float) -> void:
	var writes := get_viewport().gui_get_focus_owner()
	if writes is LineEdit or writes is TextEdit:
		return
	touch.tick(Time.get_ticks_msec())
	# (Ctrl+A is not the way left)
	if not (Input.is_key_pressed(KEY_CTRL) or Input.is_key_pressed(KEY_META) or Input.is_key_pressed(KEY_ALT)):
		var way := Input.get_vector("camera_left", "camera_right", "camera_up", "camera_down")
		way *= way.length()                # (a stick is fine near its middle)
		if way == Vector2.ZERO:
			way = _edge()
		if way != Vector2.ZERO:
			_coast = Vector2.ZERO
			pan(way * step * maxf(nearest * 5.0, distance * 1.1) * pan_speed)
		var nearer := Input.get_axis("camera_out", "camera_in")
		if nearer != 0.0:
			zoom(nearer * step * 8.0 * zoom_speed)
		var round := Input.get_axis("camera_turn_left", "camera_turn_right")
		if round != 0.0:
			turn(Vector2(round * step * 90.0, 0.0))
	if not touch.active() and _coast.length() > 0.5:
		_drag(_coast * step * 60.0)
		_coast *= exp(-step * 6.0)


func _edge() -> Vector2:
	if not edge_scroll or not _mouse_in or Input.mouse_mode == Input.MOUSE_MODE_CAPTURED or not get_window().has_focus():
		return Vector2.ZERO
	var mouse := get_viewport().get_mouse_position()
	var size := get_viewport().get_visible_rect().size
	if not Rect2(Vector2.ZERO, size).grow(1.0).has_point(mouse):
		return Vector2.ZERO
	return Vector2(float(mouse.x > size.x - EDGE) - float(mouse.x < EDGE), float(mouse.y > size.y - EDGE) - float(mouse.y < EDGE))


## The ground goes with the pointer or finger.
func _drag(pixels: Vector2) -> void:
	var metres: float = 2.0 * (_now.get("distance", distance) as float) * tan(deg_to_rad(fov) * 0.5) / get_viewport().get_visible_rect().size.y
	var was := place
	pan(-Vector2(pixels.x, pixels.y / maxf(sin(deg_to_rad(pitch)), 0.3)) * metres)
	if not _now.is_empty():
		_now["place"] += place - was


func _input(event: InputEvent) -> void:
	if event is InputEventMouseMotion:
		_mouse_in = event.device != InputEvent.DEVICE_ID_EMULATION
	elif touch.active() and (event is InputEventScreenDrag or (event is InputEventScreenTouch and not event.pressed)):
		touch.touch(event, Time.get_ticks_msec())  # (a finger that began on the ground may end on a button)


func _unhandled_input(event: InputEvent) -> void:
	if not player_moves or not is_current():
		return
	if event is InputEventScreenTouch and event.pressed:
		_mouse_in = false
		_coast = Vector2.ZERO
		touch.touch(event, Time.get_ticks_msec())
	elif event is InputEventMouseButton and event.pressed and event.button_index in [MOUSE_BUTTON_WHEEL_UP, MOUSE_BUTTON_WHEEL_DOWN]:
		# (part of a notch, where the wheel tells; macOS's acceleration is not that)
		var part: float = event.factor if event.factor > 0.0 and event.factor < 1.0 and OS.get_name() != "macOS" else 1.0
		_wheel(part if event.button_index == MOUSE_BUTTON_WHEEL_UP else -part, event)
	elif event is InputEventPanGesture:
		_wheel(-event.delta.y / _pan_factor / 28.0, event)
	elif event is InputEventMagnifyGesture:
		zoom(log(clampf(event.factor, 0.05, 20.0)) / STEP * zoom_speed, event.position)
	elif event is InputEventMouseMotion and event.button_mask & MOUSE_BUTTON_MASK_MIDDLE:
		if event.alt_pressed:
			turn(event.relative * 0.25)
		else:
			_drag(event.relative)


func _wheel(notches: float, event: InputEventWithModifiers) -> void:
	if event.ctrl_pressed or event.meta_pressed:
		turn(Vector2(0.0, notches * 3.0))
	elif event.alt_pressed:
		turn(Vector2(notches * -6.0, 0.0))
	else:
		zoom(notches * zoom_speed, event.get("position"))
