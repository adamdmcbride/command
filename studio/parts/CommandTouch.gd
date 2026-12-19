class_name CommandTouch
extends RefCounted
## Fingers on a screen as a game wants them: taps, double taps, holds, a drag with
## one finger, two fingers that move, pinch and turn. Fed with touch events and
## the time, it emits; it knows no game and no screen.

signal tapped(at: Vector2, double: bool)
signal two_finger_tapped(at: Vector2)
signal held(at: Vector2)                   # still down, not moved
signal hold_released(at: Vector2)          # let go without having moved
signal dragged(at: Vector2, by: Vector2)   # one finger, not after a hold
signal drag_ended(at: Vector2, speed: Vector2)
signal box_changed(rect: Rect2)            # a finger that moves after a hold
signal box_ended(rect: Rect2)
signal two_fingers(middle: Vector2, by: Vector2, scale: float, turn: float)

const SLOP := 14.0
const TAP_MSEC := 260
const DOUBLE_MSEC := 320
const HOLD_MSEC := 420

var _down: Dictionary = {}                 # index -> {"at", "start", "since"}
var _mode := ""                            # "", "wait", "drag", "held", "box", "two", "spent"
var _last_tap := {"at": Vector2(-1e6, 0), "msec": -100000}
var _two := [Vector2.ZERO, 1.0, 0.0]
var _two_since := 0
var _two_moved := false
var _speed := Vector2.ZERO


func active() -> bool:
	return not _down.is_empty()


func cancel() -> void:
	_down.clear()
	_mode = ""


func touch(event: InputEvent, now: int) -> void:
	if event is InputEventScreenTouch:
		if event.canceled:
			cancel()
		elif event.pressed:
			_press(event.index, event.position, now)
		else:
			_release(event.index, event.position, now)
	elif event is InputEventScreenDrag and _down.has(event.index):
		_move(event.index, event.position, now)


## Called every frame: a hold is what does not happen.
func tick(now: int) -> void:
	if _mode == "wait" and _down.size() == 1:
		var finger: Dictionary = _down.values()[0]
		if now - int(finger["since"]) >= HOLD_MSEC:
			_mode = "held"
			held.emit(finger["start"])


func _press(index: int, at: Vector2, now: int) -> void:
	_down[index] = {"at": at, "start": at, "since": now}
	if _down.size() == 1:
		_mode = "wait"
	elif _down.size() == 2 and _mode in ["wait", "drag"]:
		_mode = "two"
		_two_since = now
		_two_moved = false
		_two = _measure()
	elif _down.size() > 2:
		_mode = "spent"


func _measure() -> Array:
	var ends: Array = _down.values()
	var a: Vector2 = ends[0]["at"]
	var b: Vector2 = ends[1]["at"]
	return [(a + b) * 0.5, maxf(a.distance_to(b), 1.0), (b - a).angle()]


func _move(index: int, at: Vector2, _now: int) -> void:
	var finger: Dictionary = _down[index]
	var by: Vector2 = at - finger["at"]
	finger["at"] = at
	match _mode:
		"wait":
			if at.distance_to(finger["start"]) > SLOP:
				_mode = "drag"
				_speed = by
				dragged.emit(at, at - finger["start"])
		"drag":
			_speed = _speed.lerp(by, 0.5)
			dragged.emit(at, by)
		"held", "box":
			if _mode == "box" or at.distance_to(finger["start"]) > SLOP:
				_mode = "box"
				box_changed.emit(Rect2(finger["start"], at - finger["start"]).abs())
		"two":
			if _down.size() != 2:
				return
			var now_two := _measure()
			var turn := wrapf(float(now_two[2]) - float(_two[2]), -PI, PI)
			if not _two_moved and at.distance_to(finger["start"]) < SLOP:
				return
			if not _two_moved:
				_two_moved = true
				_two = now_two
				return
			two_fingers.emit(now_two[0], now_two[0] - _two[0], float(now_two[1]) / float(_two[1]), turn)
			_two = now_two


func _release(index: int, at: Vector2, now: int) -> void:
	if not _down.has(index):
		return
	var finger: Dictionary = _down[index]
	_down.erase(index)
	match _mode:
		"wait":
			if now - int(finger["since"]) <= TAP_MSEC:
				var double: bool = now - int(_last_tap["msec"]) <= DOUBLE_MSEC and at.distance_to(_last_tap["at"]) < SLOP * 2.5
				_last_tap = {"at": at, "msec": -100000 if double else now}
				tapped.emit(at, double)
		"drag":
			drag_ended.emit(at, _speed)
		"held":
			hold_released.emit(finger["start"])
		"box":
			box_ended.emit(Rect2(finger["start"], at - finger["start"]).abs())
		"two":
			if not _two_moved and now - _two_since <= TAP_MSEC:
				two_finger_tapped.emit(_two[0])
	if _down.is_empty():
		_mode = ""
	else:
		_mode = "spent"                    # (what is left of a gesture does nothing more)
