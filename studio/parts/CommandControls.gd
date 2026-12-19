class_name CommandControls
extends Node
## The player's own keys. In a game it finds every action of project.godot, and more
## with add; the player can put each on another key, mouse button or button of a pad,
## and that is kept. The game asks Input as ever.
##
## A key is written as "W", "Ctrl+S", "Mouse left", "Mouse wheel up", "Pad a",
## "Pad left shoulder", "Pad right trigger", "Pad left stick up", "Pad up".

signal changed                             # a key, or whether a pad is played with
signal learned(action: StringName, lost: Array)   # after learn; `lost` had that key before. Action &"" if Esc was pressed

const MOUSE := {"left": MOUSE_BUTTON_LEFT, "right": MOUSE_BUTTON_RIGHT, "middle": MOUSE_BUTTON_MIDDLE, "wheel up": MOUSE_BUTTON_WHEEL_UP,
	"wheel down": MOUSE_BUTTON_WHEEL_DOWN, "back": MOUSE_BUTTON_XBUTTON1, "forward": MOUSE_BUTTON_XBUTTON2}
const PAD := {"a": JOY_BUTTON_A, "b": JOY_BUTTON_B, "x": JOY_BUTTON_X, "y": JOY_BUTTON_Y, "back": JOY_BUTTON_BACK, "guide": JOY_BUTTON_GUIDE,
	"start": JOY_BUTTON_START, "left stick": JOY_BUTTON_LEFT_STICK, "right stick": JOY_BUTTON_RIGHT_STICK, "left shoulder": JOY_BUTTON_LEFT_SHOULDER,
	"right shoulder": JOY_BUTTON_RIGHT_SHOULDER, "up": JOY_BUTTON_DPAD_UP, "down": JOY_BUTTON_DPAD_DOWN, "left": JOY_BUTTON_DPAD_LEFT, "right": JOY_BUTTON_DPAD_RIGHT}
const STICK := {"left stick left": [JOY_AXIS_LEFT_X, -1.0], "left stick right": [JOY_AXIS_LEFT_X, 1.0], "left stick up": [JOY_AXIS_LEFT_Y, -1.0],
	"left stick down": [JOY_AXIS_LEFT_Y, 1.0], "right stick left": [JOY_AXIS_RIGHT_X, -1.0], "right stick right": [JOY_AXIS_RIGHT_X, 1.0],
	"right stick up": [JOY_AXIS_RIGHT_Y, -1.0], "right stick down": [JOY_AXIS_RIGHT_Y, 1.0], "left trigger": [JOY_AXIS_TRIGGER_LEFT, 1.0], "right trigger": [JOY_AXIS_TRIGGER_RIGHT, 1.0]}
## What other makers print on the buttons.
const PRINTED := {"ps": {"a": "Cross", "b": "Circle", "x": "Square", "y": "Triangle", "left shoulder": "L1", "right shoulder": "R1", "left trigger": "L2",
		"right trigger": "R2", "back": "Share", "start": "Options"},
	"switch": {"a": "B", "b": "A", "x": "Y", "y": "X", "left shoulder": "L", "right shoulder": "R", "left trigger": "ZL", "right trigger": "ZR", "back": "Minus", "start": "Plus"}}
const MODIFIERS := [KEY_CTRL, KEY_ALT, KEY_SHIFT, KEY_META]
const POINTER_SPEED := 900.0               # points a second at full tilt
const OURS := -7                           # the device of clicks made from a pad

var file := "user://controls.cfg"
var pointer := false                       # the left stick moves the pointer; a clicks, x clicks right
var using_pad := false

var _actions := {}                         # name -> {"words", "section", "context", "usual": keys, "keys": keys}
var _kept := {}                            # name -> keys, as the player wants them
var _learning := &""
var _instead := ""


func _ready() -> void:
	process_mode = PROCESS_MODE_ALWAYS
	var saved := ConfigFile.new()
	if saved.load(file) == OK and saved.has_section("keys"):
		for action in saved.get_section_keys("keys"):
			_kept[StringName(action)] = Array(saved.get_value("keys", action))
	for action in _actions:
		_apply(action)
	_find.call_deferred()                  # (the other nodes have made theirs by then)


## One more action, or words for one of project.godot's (no keys: those it has). Keys
## may be the same only in different contexts.
func add(action: StringName, keys: Array = [], words := "", section := "", context := "") -> void:
	var usual := keys.map(func(key: String) -> String: return _key_of(_event_of(key))).filter(func(key: String) -> bool: return key != "")
	if usual.size() < keys.size():
		push_error("not a key among %s for %s" % [keys, action])
	var has := InputMap.has_action(action)
	if not has:
		InputMap.add_action(action, 0.2)
	if keys.is_empty() and has:
		usual = InputMap.action_get_events(action).map(_key_of).filter(func(key: String) -> bool: return key != "")
	_actions[action] = {"words": words if words != "" else String(action).capitalize(), "section": section, "context": context, "usual": usual, "keys": usual.duplicate()}
	if not keys.is_empty():
		_install(action)
	_apply(action)


## Every action: {action, words, section, context, keys}.
func list() -> Array[Dictionary]:
	_find()
	var all: Array[Dictionary] = []
	for action: StringName in _actions:
		all.append({"action": action, "words": tr(_actions[action]["words"]), "section": tr(_actions[action]["section"]), "context": _actions[action]["context"], "keys": _actions[action]["keys"].duplicate()})
	return all


## An action's key as it is printed on this keyboard or pad, whichever the player has in
## hand, such as "W" or "Cross". With words: "Settings [F10]".
func text(action: StringName, words := "") -> String:
	var found := ""
	for key: String in _keys(action):
		if found == "" or (key.begins_with("Pad ") == using_pad and found.begins_with("Pad ") != using_pad):
			found = key
	var shown := printed(found)
	return shown if words == "" else words if shown == "" else "%s [%s]" % [words, shown]


## What is written on one key, "Pad a" or "Ctrl+W".
func printed(key: String) -> String:
	if key.begins_with("Pad "):
		var button := key.substr(4)
		var pads := Input.get_connected_joypads()
		var theirs: Dictionary = PRINTED.get(pad_maker(Input.get_joy_name(pads[0])) if not pads.is_empty() else "", {})
		return theirs.get(button, button.capitalize())
	if key.begins_with("Mouse ") or key == "":
		return key
	var event := _event_of(key) as InputEventKey
	var bare := key.substr(0, key.length() - key.get_slice("+", key.get_slice_count("+") - 1).length()) if not key.ends_with("+") else key.left(-1)
	return bare + _printed_key(event.physical_keycode)


## "xbox", "ps" or "switch".
static func pad_maker(joy_name: String) -> String:
	var lower := joy_name.to_lower()
	for word in ["playstation", "dualsense", "dualshock", "ps3", "ps4", "ps5", "sony"]:
		if lower.contains(word):
			return "ps"
	for word in ["nintendo", "switch", "joy-con", "pro controller"]:
		if lower.contains(word):
			return "switch"
	return "xbox"


## The action that a key or button is for, exactly: Ctrl+A is not A. One with Shift that
## has no meaning of its own means what it does without. &"" for none.
func which(event: InputEvent, context := "") -> StringName:
	var key := _key_of(event)
	var found := _holder(key, context)
	return found if found != &"" or not key.contains("Shift+") else _holder(key.replace("Shift+", ""), context)


## Puts an action on these keys, and keeps it. Another of its context that had one loses
## it: returns those.
func rebind(action: StringName, keys: Array) -> Array:
	_find()
	var lost := []
	if not _actions.has(action):
		push_error("no action %s" % action)
		return lost
	var own := keys.map(func(key: String) -> String: return _key_of(_event_of(key))).filter(func(key: String) -> bool: return key != "")
	var new := own.filter(func(key: String) -> bool: return not _actions[action]["keys"].has(key))  # (what two share from the first, they may)
	for other: StringName in _actions:
		var theirs: Array = _actions[other]["keys"]
		if other != action and _actions[other]["context"] == _actions[action]["context"] and theirs.any(func(key: String) -> bool: return new.has(key)):
			lost.append(other)
			_set_keys(other, theirs.filter(func(key: String) -> bool: return not new.has(key)))
	_set_keys(action, own)
	_save()
	return lost


## The next key or button that is pressed goes to this action, in place of `instead`, or
## as one more; Esc: none. Then `learned`.
func learn(action: StringName, instead := "") -> void:
	_learning = action
	_instead = instead


## As they were at first: one action, or all.
func reset(action: StringName = &"") -> void:
	_find()
	for one: StringName in [action] if action != &"" else _actions.keys():
		_set_keys(one, _actions[one]["usual"].duplicate())
	_save()


## A list of all the keys for a menu, where each can be changed: click one and press another, right click takes it away.
func panel() -> Control:
	var made := KeyList.new()
	made.controls = self
	return made


# ---- for itself ----

func _find() -> void:
	for action in InputMap.get_actions():
		if not _actions.has(action) and not String(action).begins_with("ui_") and not String(action).contains("/") and not String(action).contains("."):
			add(action)


func _keys(action: StringName) -> Array:
	if not _actions.has(action):
		_find()
	return _actions[action]["keys"] if _actions.has(action) else []


func _holder(key: String, context: String) -> StringName:
	if key != "":
		for action: StringName in _actions:
			if _actions[action]["context"] == context and _actions[action]["keys"].has(key):
				return action
	return &""


func _apply(action: StringName) -> void:
	if _kept.has(action):
		_actions[action]["keys"] = _kept[action].filter(func(key: Variant) -> bool: return key is String and _event_of(key) != null)
		_install(action)


func _set_keys(action: StringName, keys: Array) -> void:
	_actions[action]["keys"] = keys
	if keys == _actions[action]["usual"]:
		_kept.erase(action)
	else:
		_kept[action] = keys.duplicate()
	_install(action)


func _install(action: StringName) -> void:
	InputMap.action_erase_events(action)
	for key: String in _actions[action]["keys"]:
		var event := _event_of(key)
		InputMap.action_add_event(action, event)
		if event is InputEventKey and event.ctrl_pressed and OS.get_name() == "macOS":
			var command := event.duplicate()  # (Command is a Mac's Ctrl; either will do)
			command.ctrl_pressed = false
			command.meta_pressed = true
			InputMap.action_add_event(action, command)


func _save() -> void:
	var saved := ConfigFile.new()
	saved.load(file)                       # (the game may keep other things there)
	if saved.has_section("keys"):
		saved.erase_section("keys")
	for action: StringName in _kept:
		saved.set_value("keys", action, PackedStringArray(_kept[action]))
	saved.save(file)
	changed.emit()


static func _event_of(key: String) -> InputEvent:
	if key.begins_with("Mouse "):
		var button := InputEventMouseButton.new()
		button.device = -1
		button.button_index = MOUSE.get(key.substr(6), MOUSE_BUTTON_NONE)
		return button if button.button_index != MOUSE_BUTTON_NONE else null
	if key.begins_with("Pad "):
		var name := key.substr(4)
		if PAD.has(name):
			var button := InputEventJoypadButton.new()
			button.device = -1
			button.button_index = PAD[name]
			return button
		if STICK.has(name):
			var stick := InputEventJoypadMotion.new()
			stick.device = -1
			stick.axis = STICK[name][0]
			stick.axis_value = STICK[name][1]
			return stick
		return null
	var event := InputEventKey.new()
	event.device = -1
	var rest := key
	for modifier in ["Ctrl", "Alt", "Shift"]:
		if rest.begins_with(modifier + "+") and rest.length() > modifier.length() + 1:
			rest = rest.substr(modifier.length() + 1)
			event.set(modifier.to_lower() + "_pressed", true)
	# (places on the keyboard, so that WASD is a cross on every layout)
	event.physical_keycode = OS.find_keycode_from_string(rest)
	return event if event.physical_keycode != KEY_NONE else null


static func _key_of(event: InputEvent) -> String:
	if event is InputEventMouseButton:
		var button: Variant = MOUSE.find_key(event.button_index)
		return "Mouse " + button if button != null else ""
	if event is InputEventJoypadButton:
		var button: Variant = PAD.find_key(event.button_index)
		return "Pad " + button if button != null else ""
	if event is InputEventJoypadMotion:
		for name: String in STICK:
			if STICK[name][0] == event.axis and STICK[name][1] * event.axis_value > 0.0:
				return "Pad " + name
	if not event is InputEventKey:
		return ""
	var code: Key = event.physical_keycode if event.physical_keycode != KEY_NONE else event.keycode
	if code == KEY_NONE:
		return ""
	var key := OS.get_keycode_string(code)
	if code in MODIFIERS:
		return key
	return ("Ctrl+" if event.ctrl_pressed or event.meta_pressed else "") + ("Alt+" if event.alt_pressed else "") + ("Shift+" if event.shift_pressed else "") + key


static func _printed_key(code: Key) -> String:
	if DisplayServer.get_name() != "headless":
		var label := DisplayServer.keyboard_get_label_from_physical(code)
		if label != KEY_NONE:
			code = label
	return {KEY_BRACKETLEFT: "[", KEY_BRACKETRIGHT: "]", KEY_SEMICOLON: ";", KEY_EQUAL: "=", KEY_MINUS: "-", KEY_QUOTELEFT: "`", KEY_COMMA: ",", KEY_PERIOD: ".",
		KEY_SLASH: "/", KEY_BACKSLASH: "\\", KEY_APOSTROPHE: "'", KEY_ESCAPE: "Esc"}.get(code, OS.get_keycode_string(code))


func _input(event: InputEvent) -> void:
	if _learning != &"":
		if event is InputEventKey or event is InputEventMouseButton or event is InputEventJoypadButton or event is InputEventJoypadMotion:
			get_viewport().set_input_as_handled()
			_hear(event)
		return
	if event.device == OURS:
		return
	var pad := using_pad
	if event is InputEventJoypadButton or (event is InputEventJoypadMotion and absf(event.axis_value) > 0.5):
		pad = true
	elif event is InputEventKey or event is InputEventMouseButton or (event is InputEventMouseMotion and not pointer):
		pad = false
	if pad != using_pad:
		using_pad = pad
		changed.emit()
	if pointer and event is InputEventJoypadButton and event.button_index in [JOY_BUTTON_A, JOY_BUTTON_X]:
		var click := InputEventMouseButton.new()
		click.device = OURS
		click.button_index = MOUSE_BUTTON_LEFT if event.button_index == JOY_BUTTON_A else MOUSE_BUTTON_RIGHT
		click.pressed = event.pressed
		click.position = get_viewport().get_screen_transform() * get_viewport().get_mouse_position()
		click.global_position = click.position
		get_viewport().set_input_as_handled()
		Input.parse_input_event(click)


func _hear(event: InputEvent) -> void:
	if event is InputEventJoypadMotion:
		if absf(event.axis_value) < 0.6:
			return
	elif event is InputEventKey and event.keycode in MODIFIERS:
		if event.pressed:                  # (it may be for what comes next; alone, when it is let go)
			return
	elif not event.is_pressed() or event.is_echo():
		return
	var action := _learning
	_learning = &""
	var key := _key_of(event)
	if key == "Escape" or key == "":
		learned.emit(&"", [])
		return
	var keys: Array = _keys(action).duplicate()
	if keys.has(key):
		keys.erase(_instead if _instead != key else "")
	elif keys.has(_instead):
		keys[keys.find(_instead)] = key
	else:
		keys.append(key)
	learned.emit(action, rebind(action, keys))


func _process(delta: float) -> void:
	if not pointer or Input.get_connected_joypads().is_empty():
		return
	var pad := Input.get_connected_joypads()[0]
	var tilt := Vector2(Input.get_joy_axis(pad, JOY_AXIS_LEFT_X), Input.get_joy_axis(pad, JOY_AXIS_LEFT_Y))
	if tilt.length() > 0.2:
		# (no jump where it begins, and fine near there)
		var way := tilt.normalized() * pow(minf((tilt.length() - 0.2) / 0.8, 1.0), 2.0)
		var view := get_viewport()
		view.warp_mouse((view.get_mouse_position() + way * POINTER_SPEED * delta / maxf(Engine.time_scale, 0.001)).clamp(Vector2.ZERO, view.get_visible_rect().size - Vector2.ONE))


class KeyList extends ScrollContainer:
	var controls: CommandControls
	var rows := VBoxContainer.new()

	func _ready() -> void:
		follow_focus = true
		horizontal_scroll_mode = SCROLL_MODE_DISABLED
		rows.size_flags_horizontal = SIZE_EXPAND_FILL
		add_child(rows)
		fill()
		controls.changed.connect(fill)
		controls.learned.connect(func(_action: StringName, _lost: Array) -> void: fill())

	func fill() -> void:
		var focused := get_viewport().gui_get_focus_owner()
		var again: String = focused.get_meta("of", "") if focused != null and is_ancestor_of(focused) else ""
		for row in rows.get_children():
			rows.remove_child(row)
			row.queue_free()
		var section := ""
		for one in controls.list():
			if one["section"] != section:
				section = one["section"]
				var heading := Label.new()
				heading.text = section
				heading.theme_type_variation = &"HeaderSmall"
				rows.add_child(heading)
			var row := HBoxContainer.new()
			rows.add_child(row)
			var words := Label.new()
			words.text = one["words"]
			words.size_flags_horizontal = SIZE_EXPAND_FILL
			row.add_child(words)
			for key: String in one["keys"]:
				button(row, one, key)
			button(row, one, "")
		var reset := Button.new()
		reset.text = tr("As they were")
		reset.pressed.connect(func() -> void: controls.reset())
		rows.add_child(reset)
		if again != "":
			for row in rows.get_children():
				for one in row.get_children():
					if one is Button and one.get_meta("of", "") == again:
						one.grab_focus()
						return

	func button(row: Control, one: Dictionary, key: String) -> void:
		var made := Button.new()
		made.text = controls.printed(key) if key != "" else "+"
		made.accessibility_name = "%s: %s" % [one["words"], made.text if key != "" else tr("another key")]
		made.set_meta("of", String(one["action"]))
		made.pressed.connect(func() -> void:
			made.text = tr("press a key")
			controls.learn(one["action"], key))
		if key != "":
			made.gui_input.connect(func(event: InputEvent) -> void:
				if event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_RIGHT:
					controls.rebind(one["action"], one["keys"].filter(func(other: String) -> bool: return other != key)))
		row.add_child(made)
