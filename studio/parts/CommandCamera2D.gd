class_name CommandCamera2D
extends Camera2D
## The camera of a 2D game: follows smoothly and looks ahead, stays inside the level,
## keeps several in the picture, shakes.

var also: Array = []                       # more nodes to keep in the picture: it draws back for them
var near := 1.0                            # how near: 2 is twice as big
var ahead := 0.25                          # how far it looks the way the one it follows goes: in seconds of going
var still := Vector2.ZERO                  # it may move so far from the middle, each way, before the camera does: (40, 80) for a jumper

var _who: Node2D
var _middle := Vector2.ZERO
var _last := Vector2.ZERO
var _going := Vector2.ZERO
var _fresh := true
var _shaking := 0.0
var _time := 0.0
var _level := Rect2()


func _init() -> void:
	process_priority = 1000                # after everything has moved
	process_physics_priority = 1000
	ignore_rotation = true


## To the one it is to follow; it glides there.
func follow(node: Node2D) -> void:
	_fresh = _who == null
	_who = node
	if _who != null:
		_last = _who.global_position
	make_current()


## Where it stays: a Rect2, or a TileMapLayer, all of whose tiles are the level.
func stay_in(level: Variant) -> void:
	if level is TileMapLayer:
		var cells: Rect2i = level.get_used_rect()
		var size := Vector2(level.tile_set.tile_size)
		_level = level.global_transform * Rect2(Vector2(cells.position) * size, Vector2(cells.size) * size)
	elif level is Rect2 or level is Rect2i:
		_level = Rect2(level)
	else:
		push_error("a Rect2 or a TileMapLayer")


## 0.2, a knock, to 1, a blast.
func shake(much := 0.4) -> void:
	_shaking = minf(_shaking + much, 1.0)


func _process(delta: float) -> void:
	if not is_instance_valid(_who) or not _who.is_inside_tree():
		_who = null
		if not _fresh:
			_place(delta)
		return
	var now := _who.global_position
	var screen := get_viewport_rect().size
	if _fresh or now.distance_to(_last) > screen.length() / near:
		_middle = now                          # it was put somewhere else
		_going = Vector2.ZERO
	elif delta > 0.0:
		_going = _going.lerp((now - _last) / delta, _toward(0.3, delta))
	_last = now
	var zoomed := near
	var want := now + _going * ahead
	also = also.filter(func(one: Variant) -> bool: return is_instance_valid(one))
	if not also.is_empty():
		var box := Rect2(now, Vector2.ZERO)
		for one: Node2D in also:
			box = box.expand(one.global_position)
		want = box.get_center()
		var room := screen * 0.75 / (box.size + Vector2.ONE)
		zoomed = minf(near, minf(room.x, room.y))
	elif still != Vector2.ZERO:
		want = _middle + (want - _middle).sign() * ((want - _middle).abs() - still).max(Vector2.ZERO)
	_middle = want if _fresh else _middle.lerp(want, _toward(0.12, delta))
	var size := lerpf(zoom.x, zoomed, 1.0 if _fresh else _toward(0.3, delta))
	zoom = Vector2(size, size)
	_fresh = false
	_place(delta)


func _place(delta: float) -> void:
	var at := _middle
	if _level.has_area():
		var half := get_viewport_rect().size * 0.5 / zoom
		for axis in 2:                         # (a level smaller than the picture is in its middle)
			var low := _level.position[axis] + half[axis]
			var high := _level.end[axis] - half[axis]
			at[axis] = clampf(at[axis], low, high) if low <= high else _level.get_center()[axis]
	global_position = at
	_time += delta
	_shaking = maxf(_shaking - delta * 1.6, 0.0)
	var hard := _shaking * _shaking * get_viewport_rect().size.y * 0.04 / zoom.x
	offset = Vector2(sin(_time * 47.0) + sin(_time * 31.0), sin(_time * 53.0 + 1.0) + sin(_time * 37.0)) * 0.5 * hard


## The part of the way to go in so long, when half of it takes about `most` seconds, at any number of pictures a second.
static func _toward(most: float, delta: float) -> float:
	return 1.0 - pow(0.5, delta / most)
