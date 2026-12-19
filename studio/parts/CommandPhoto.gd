class_name CommandPhoto
extends Node
## Photo mode for a 3D game: the game held still, the screen's words and buttons away,
## and a camera that flies free. Or, with circle, a slow turn round a place while the
## game goes on, for trailers and replays.

signal saved(path: String)
signal stopped

const MINE := 1 << 19                      # the canvas layer that the words of photo mode are on
const STILL := 0.001                       # as slow as time goes: 0 would leave this no time either
const TURN := 0.07                         # circling: radians a second,
const LOOK_DOWN := 0.45                    # how far down it looks, and how much nearer it goes, in so many seconds
const NEARER := 0.6
const EASE := 1.5

var hidden: Array = []                     # nodes of the 3D world to hide also: rings, bars, marks
var folder := "user://photos"
var ground := Callable()                   # func(at: Vector2) -> float: it does not go below

var _mode := ""                            # "", "photo" or "circle"
var _camera: Camera3D
var _before := {}
var _words := Label.new()
var _yaw := 0.0
var _pitch := 0.0
var _round: Variant = null                 # what it circles
var _start := Vector3.ZERO                 # circling: yaw, pitch and distance at first
var _into := 0.0
var _busy := false


func _ready() -> void:
	process_mode = PROCESS_MODE_ALWAYS
	var layer := CanvasLayer.new()
	layer.layer = 120
	add_child(layer)
	_words.set_anchors_and_offsets_preset(Control.PRESET_TOP_WIDE, Control.PRESET_MODE_MINSIZE, 18)
	_words.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_words.visibility_layer = MINE
	_words.add_theme_color_override("font_outline_color", Color.BLACK)
	_words.add_theme_constant_override("outline_size", 6)
	_words.hide()
	layer.add_child(_words)


func is_on() -> bool:
	return _mode != ""


## Holds the game still; the player has the camera until Esc. False: there is no camera to begin from.
func start() -> bool:
	if not _begin("photo"):
		return false
	get_tree().paused = true
	Engine.time_scale = STILL              # (water and shaders too)
	_say(tr("Photo: WASD, Q, E and Shift fly, right button turns, Enter shoots, Esc leaves"))
	return true


## Round a place or node, the game going on, until Esc or stop. With none: what is ahead.
func circle(at: Variant = null) -> bool:
	if not _begin("circle"):
		return false
	_round = at
	if _round == null:
		# (what a strategy camera looks at, or where this one meets the ground)
		var looked: Variant = _before["camera"].get("place")
		_round = looked if looked is Vector3 else Plane(Vector3.UP, 0.0).intersects_ray(_camera.global_position, -_camera.global_basis.z)
		if _round == null:
			_round = _camera.global_position - _camera.global_basis.z * 10.0
	var off := _camera.global_position - _middle()
	_start = Vector3(atan2(off.x, off.z), asin(off.normalized().y), off.length())
	_yaw = _start.x
	_into = 0.0
	return true


## Everything as it was.
func stop() -> void:
	if _mode == "":
		return
	_mode = ""
	get_tree().paused = _before["paused"]
	Engine.time_scale = _before["time"]
	Input.mouse_mode = _before["mouse"]
	get_viewport().canvas_cull_mask = _before["canvas"]
	for node in _before["hidden"]:
		if is_instance_valid(node):
			node.show()
	if is_instance_valid(_before["camera"]):
		_before["camera"].make_current()
	_camera.queue_free()
	_words.hide()
	stopped.emit()


## The picture, saved; also without photo mode, of all that is seen. Await it: where it is, "" if it could not.
func shoot(path := "") -> String:
	if _busy or DisplayServer.get_name() == "headless":
		return ""
	_busy = true
	_words.hide()
	for i in 8:                            # (what smooths over frames comes to rest)
		await get_tree().process_frame
	var picture := get_viewport().get_texture().get_image()
	_busy = false
	if path == "":
		DirAccess.make_dir_recursive_absolute(folder)
		path = folder.path_join("%s-%03d.png" % [Time.get_datetime_string_from_system().replace(":", "-"), Time.get_ticks_msec() % 1000])
	if OS.has_feature("web"):
		JavaScriptBridge.download_buffer(picture.save_png_to_buffer(), path.get_file(), "image/png")
	var problem := picture.save_png(path)
	if _mode == "photo":
		_say(tr("Saved: %s") % ProjectSettings.globalize_path(path) if problem == OK else tr("Could not save: %s") % error_string(problem))
	if problem != OK:
		return ""
	saved.emit(path)
	return path


func _begin(mode: String) -> bool:
	stop()
	var from := get_viewport().get_camera_3d()
	if from == null:
		return false
	_mode = mode
	_before = {"camera": from, "paused": get_tree().paused, "time": Engine.time_scale, "mouse": Input.mouse_mode, "canvas": get_viewport().canvas_cull_mask, "hidden": []}
	_camera = Camera3D.new()
	for property in ["fov", "near", "far", "environment", "attributes", "compositor", "cull_mask", "keep_aspect"]:
		_camera.set(property, from.get(property))
	_camera.top_level = true
	add_child(_camera)
	_camera.global_transform = from.global_transform
	_yaw = _camera.global_basis.get_euler().y
	_pitch = _camera.global_basis.get_euler().x
	_camera.make_current()
	Input.mouse_mode = Input.MOUSE_MODE_VISIBLE
	get_viewport().canvas_cull_mask = MINE
	for node in hidden:
		if is_instance_valid(node) and node.visible:
			node.hide()
			_before["hidden"].append(node)
	return true


func _exit_tree() -> void:
	stop()


func _say(text: String) -> void:
	_words.text = text
	_words.show()


func _middle() -> Vector3:
	return _round.global_position if is_instance_valid(_round) and _round is Node3D else _round if _round is Vector3 else _camera.global_position


func _process(delta: float) -> void:
	if _mode == "":
		return
	# (real seconds: the game's are held)
	var step := minf(delta / maxf(Engine.time_scale, 0.0001), 0.1)
	if _mode == "circle":
		if not _round is Vector3 and not is_instance_valid(_round):
			stop()
			return
		_into = minf(_into + step / EASE, 1.0)
		var eased := smoothstep(0.0, 1.0, _into)
		_yaw += TURN * step * eased
		var down := lerpf(_start.y, LOOK_DOWN, eased)
		_camera.global_position = _middle() + Vector3(sin(_yaw) * cos(down), sin(down), cos(_yaw) * cos(down)) * _start.z * lerpf(1.0, NEARER, eased)
		_stay_up()
		_camera.look_at(_middle())
		return
	if _busy:
		return
	var key := func(a: Key, b: Key) -> float: return float(Input.is_physical_key_pressed(a) or Input.is_physical_key_pressed(b))
	var way := Vector3(key.call(KEY_D, KEY_RIGHT) - key.call(KEY_A, KEY_LEFT), key.call(KEY_E, KEY_E) - key.call(KEY_Q, KEY_Q), key.call(KEY_S, KEY_DOWN) - key.call(KEY_W, KEY_UP)).limit_length()
	for pad in Input.get_connected_joypads().slice(0, 1):
		var moved := _stick(pad, JOY_AXIS_LEFT_X, JOY_AXIS_LEFT_Y)
		way += Vector3(moved.x, Input.get_joy_axis(pad, JOY_AXIS_TRIGGER_RIGHT) - Input.get_joy_axis(pad, JOY_AXIS_TRIGGER_LEFT), moved.y)
		_turn(_stick(pad, JOY_AXIS_RIGHT_X, JOY_AXIS_RIGHT_Y) * step * 600.0)
	if way != Vector3.ZERO:
		_move((Basis(Vector3.UP, _yaw) * way) * _speed() * step)


static func _stick(pad: int, x: JoyAxis, y: JoyAxis) -> Vector2:
	var tilt := Vector2(Input.get_joy_axis(pad, x), Input.get_joy_axis(pad, y))
	return tilt * tilt.length() if tilt.length() > 0.2 else Vector2.ZERO


## Metres a second: quicker high up.
func _speed() -> float:
	var at := _camera.global_position
	var high: float = at.y - (float(ground.call(Vector2(at.x, at.z))) if ground.is_valid() else 0.0)
	return clampf(absf(high) * 0.8, 3.0, 300.0) * (3.0 if Input.is_key_pressed(KEY_SHIFT) else 1.0)


func _move(by: Vector3) -> void:
	_camera.global_position += by
	_stay_up()


func _stay_up() -> void:
	var at := _camera.global_position
	if ground.is_valid():
		_camera.global_position.y = maxf(at.y, float(ground.call(Vector2(at.x, at.z))) + 0.3)


## By so many pixels.
func _turn(by: Vector2) -> void:
	by *= 0.004 * _camera.fov / 75.0
	_yaw -= by.x
	_pitch = clampf(_pitch - by.y, -1.45, 1.2)
	_camera.global_basis = Basis.from_euler(Vector3(_pitch, _yaw, 0.0))


func _input(event: InputEvent) -> void:
	if _mode == "" or event is InputEventAction:
		return
	var presses := (event is InputEventKey or event is InputEventJoypadButton) and event.is_pressed() and not event.is_echo()
	if presses and (event.get("keycode") == KEY_ESCAPE or event.get("button_index") == JOY_BUTTON_B):
		get_viewport().set_input_as_handled()
		stop()
		return
	if _mode == "circle":
		if event is InputEventMouseButton:  # (what it would press is not seen)
			get_viewport().set_input_as_handled()
		return
	get_viewport().set_input_as_handled()
	if _busy:
		return
	if presses and (event.get("keycode") in [KEY_ENTER, KEY_KP_ENTER, KEY_SPACE, KEY_F12] or event.get("button_index") == JOY_BUTTON_A):
		shoot()
	elif event is InputEventMouseButton and event.pressed and event.button_index in [MOUSE_BUTTON_WHEEL_UP, MOUSE_BUTTON_WHEEL_DOWN]:
		var on := 1.0 if event.button_index == MOUSE_BUTTON_WHEEL_UP else -1.0
		if event.ctrl_pressed or event.meta_pressed:
			_camera.fov = clampf(_camera.fov * (1.0 - on * 0.05), 5.0, 110.0)  # the lens
		else:
			_move(-_camera.global_basis.z * on * _speed() * 0.12)
	elif event is InputEventMouseMotion:
		# (screen pixels: `relative` is scaled with the window)
		if event.button_mask & (MOUSE_BUTTON_MASK_RIGHT | MOUSE_BUTTON_MASK_LEFT):
			_turn(event.screen_relative)
		elif event.button_mask & MOUSE_BUTTON_MASK_MIDDLE:
			_move((-_camera.global_basis.x * event.relative.x + _camera.global_basis.y * event.relative.y) * _speed() * 0.002)
	elif event is InputEventMagnifyGesture:
		_move(-_camera.global_basis.z * log(clampf(event.factor, 0.05, 20.0)) * _speed())
