class_name CommandHud
extends CanvasLayer
## What a player reads over the game: words and bars in the corners and at the edges of any screen, and news that fades.

const PLACES := ["top left", "top", "top right", "left", "middle", "right", "bottom left", "bottom", "bottom right"]

var _safe := CommandSafe.new()
var _stacks := {}                          # place: the box of what is there, in a dark panel
var _rows := {}                            # name: what was put
var _news := Label.new()
var _fading: Tween
var _talk := PanelContainer.new()
var _who := Label.new()
var _words := Label.new()
var _answers := HFlowContainer.new()
var _mouse := Input.MOUSE_MODE_VISIBLE
var _lifted: Camera3D

## An answer was chosen: which, from 0.
signal answered(which: int)
## So that the hero stands still meanwhile.
var talking := false


func _init() -> void:
	layer = 50                             # (a CommandMenu is over it)
	add_child(_safe)
	var edge := MarginContainer.new()
	for side in ["left", "top", "right", "bottom"]:
		edge.add_theme_constant_override("margin_" + side, 20)
	edge.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_safe.add_child(edge)
	var flags := [Control.SIZE_SHRINK_BEGIN, Control.SIZE_SHRINK_CENTER, Control.SIZE_SHRINK_END]
	for i in PLACES.size():
		var stack := VBoxContainer.new()
		stack.size_flags_horizontal = flags[i % 3]
		stack.size_flags_vertical = flags[i / 3]
		stack.mouse_filter = Control.MOUSE_FILTER_IGNORE
		edge.add_child(stack)
		_stacks[PLACES[i]] = _panel(stack)
	_dress(_news, 28)
	_panel(_stacks["top"].get_parent().get_parent()).add_child(_news)
	_make_talk(edge)


## Words there, which the next put of that name changes; "" takes them away.
## An optional Color applies to this update. Omit it to restore the theme.
func put(name: String, words: String, place := "top left", size := 22, color: Variant = null) -> void:
	var label: Label = _rows.get(name)
	if label == null:
		label = Label.new()
		_dress(label, size)
		_add(name, label, place)
	if color is Color:
		if not label.has_theme_color_override("font_color") or label.get_theme_color("font_color") != color:
			label.add_theme_color_override("font_color", color)
	elif label.has_theme_color_override("font_color"):
		label.remove_theme_color_override("font_color")
	label.text = words
	label.visible = words != ""
	var stack := label.get_parent()
	stack.get_parent().visible = stack.get_children().any(func(one: Control) -> bool: return one.visible)


## A bar with its name: part is 0 to 1.
func bar(name: String, part: float, color := Color(0.85, 0.25, 0.2), place := "top left") -> void:
	var bar: ProgressBar = _rows.get(name)
	if bar == null:
		bar = ProgressBar.new()
		bar.custom_minimum_size = Vector2(200, 24)
		bar.max_value = 1.0
		bar.step = 0.0
		bar.show_percentage = false
		bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
		bar.add_theme_stylebox_override("background", _box(Color(0.0, 0.0, 0.0, 0.55)))
		var label := Label.new()
		label.text = name
		_dress(label, 15)
		label.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		bar.add_child(label)
		_add(name, bar, place)
	bar.add_theme_stylebox_override("fill", _box(color))
	bar.value = part


## News, for some seconds.
func say(words: String, seconds := 3.0) -> void:
	var panel: Control = _news.get_parent().get_parent()
	_news.text = words
	panel.visible = words != ""
	panel.modulate.a = 1.0
	if _fading:
		_fading.kill()
	_fading = create_tween()
	_fading.tween_interval(seconds)
	_fading.tween_property(panel, "modulate:a", 0.0, 0.5)
	_fading.tween_callback(panel.hide)


## What someone says, low in the picture with the speakers over it, and buttons for the answers (keys 1 to 9 too): the signal answered says which.
func talk(who: String, words: String, answers: Array = ["Go on"]) -> void:
	_who.text = who
	_who.visible = who != ""
	_words.text = words
	for old in _answers.get_children():
		_answers.remove_child(old)
		old.queue_free()
	for i in answers.size():
		var button := Button.new()
		button.text = str(answers[i])
		button.add_theme_font_size_override("font_size", 18)
		for state: Array in [["normal", Color(1, 1, 1, 0.13)], ["hover", Color(1.0, 0.78, 0.35, 0.95)], ["focus", Color(1.0, 0.78, 0.35, 0.95)], ["pressed", Color(0.85, 0.6, 0.2)]]:
			button.add_theme_stylebox_override(state[0], _padded(state[1], 14, 6))
		for state in ["font_hover_color", "font_focus_color", "font_pressed_color", "font_hover_pressed_color"]:
			button.add_theme_color_override(state, Color(0.15, 0.1, 0.05))
		button.pressed.connect(func() -> void: answered.emit(i))
		_answers.add_child(button)
	if not talking:
		talking = true
		_mouse = Input.mouse_mode
		Input.mouse_mode = Input.MOUSE_MODE_VISIBLE
		_talk.show()
		_lift(-0.5)
	if _answers.get_child_count() > 0:
		_answers.get_child(0).grab_focus()


## The talk is over.
func quiet() -> void:
	if talking:
		talking = false
		_talk.hide()
		Input.mouse_mode = _mouse
		_lift(0.0)


## All of a talk from where it is, after talk.go(...): await hud.converse(talk, "Ana"). Then look at its values.
func converse(talk_: CommandTalk, who: String) -> void:
	while true:
		var words := ""
		while true:
			var line := talk_.say()
			if line == "":
				break
			words += ("\n" if words != "" else "") + line
		var answers := talk_.choices()
		if words == "" and answers.is_empty():
			break
		talk(who, words, Array(answers) if not answers.is_empty() else ["Goodbye"])
		var which: int = await answered
		if answers.is_empty():
			break
		talk_.choose(which)
	quiet()


func _unhandled_key_input(event: InputEvent) -> void:
	var which: int = event.keycode - KEY_1
	if talking and event.pressed and which >= 0 and which < _answers.get_child_count():
		get_viewport().set_input_as_handled()
		answered.emit(which)


# The camera looks lower, so that who speaks is over the box.
func _lift(to: float) -> void:
	if to < 0:
		_lifted = get_viewport().get_camera_3d()
	if is_instance_valid(_lifted):
		var tween := create_tween().set_parallel().set_trans(Tween.TRANS_SINE)
		tween.tween_property(_lifted, "v_offset", to, 0.3)
		tween.tween_property(_lifted, "h_offset", to * -1.6, 0.3) # past the hero's shoulder


func _make_talk(where: Control) -> void:
	_talk.add_theme_stylebox_override("panel", _padded(Color(0.06, 0.07, 0.12, 0.74), 22, 12))
	_talk.custom_minimum_size.x = 620
	_talk.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	_talk.size_flags_vertical = Control.SIZE_SHRINK_END
	_talk.hide()
	where.add_child(_talk)
	var rows := VBoxContainer.new()
	_talk.add_child(rows)
	_dress(_who, 20)
	_who.horizontal_alignment = HORIZONTAL_ALIGNMENT_LEFT
	_who.add_theme_color_override("font_color", Color(1.0, 0.8, 0.4))
	_dress(_words, 19)
	_words.horizontal_alignment = HORIZONTAL_ALIGNMENT_LEFT
	_words.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_words.custom_minimum_size.x = 560
	_answers.add_theme_constant_override("h_separation", 10)
	for row: Control in [_who, _words, _answers]:
		rows.add_child(row)


func _add(name: String, row: Control, place: String) -> void:
	if not _stacks.has(place):
		push_error("No place %s: %s" % [place, ", ".join(PLACES)])
		place = "top left"
	_rows[name] = row
	_stacks[place].add_child(row)
	_stacks[place].get_parent().show()
	if "right" in place:
		row.size_flags_horizontal = Control.SIZE_SHRINK_END
	elif not "left" in place:
		row.size_flags_horizontal = Control.SIZE_SHRINK_CENTER


## A dark rounded panel there, seen when something is in it: the box for that.
func _panel(where: Control) -> VBoxContainer:
	var panel := PanelContainer.new()
	panel.add_theme_stylebox_override("panel", _padded(Color(0.06, 0.07, 0.12, 0.62), 16, 8))
	panel.size_flags_horizontal = where.size_flags_horizontal
	panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	panel.hide()
	where.add_child(panel)
	var rows := VBoxContainer.new()
	rows.mouse_filter = Control.MOUSE_FILTER_IGNORE
	panel.add_child(rows)
	return rows


func _dress(label: Label, size: int) -> void:
	label.add_theme_font_size_override("font_size", size)
	label.add_theme_constant_override("outline_size", 6)
	label.add_theme_color_override("font_outline_color", Color(0.0, 0.0, 0.0, 0.75))
	label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	label.mouse_filter = Control.MOUSE_FILTER_IGNORE


func _padded(color: Color, wide: int, high: int) -> StyleBoxFlat:
	var box := _box(color)
	box.set_corner_radius_all(14)
	box.content_margin_left = wide
	box.content_margin_right = wide
	box.content_margin_top = high
	box.content_margin_bottom = high
	return box


func _box(color: Color) -> StyleBoxFlat:
	var box := StyleBoxFlat.new()
	box.bg_color = color
	box.set_corner_radius_all(9)
	return box
