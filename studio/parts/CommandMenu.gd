class_name CommandMenu
extends CanvasLayer
## A game's title, pause and end screens, and its settings: volume, full screen, language
## and keys, kept from one time to the next. Mouse, keys or a pad; Esc pauses. Put one in
## the main scene. The way it looks is the game's theme, if it has one.

signal began                               # Play was pressed
signal paused(on: bool)

const FILE := "user://settings.cfg"

@export var title := ""                    # on the title screen; "" for none: the game begins at once
@export var words := ""                    # under it: how to play
var controls: CommandControls              # its own, unless the game has one
var still := true                          # the game stands still behind it: not for one played online

static var _at_once := false               # after Play again, no title

var _screen := ""                          # "", "title", "pause", "over", "settings" or "keys"
var _back := ""                            # where the settings lead back to
var _mouse := Input.MOUSE_MODE_VISIBLE
var _said := ["", ""]
var _own := []                             # the game's own settings
var _saved := ConfigFile.new()
var _shade := ColorRect.new()
var _card := PanelContainer.new()
var _box := VBoxContainer.new()


func _init() -> void:
	_saved.load(FILE)


func _ready() -> void:
	layer = 100
	process_mode = PROCESS_MODE_ALWAYS
	if AudioServer.get_bus_index("Music") < 0:
		AudioServer.add_bus()
		AudioServer.set_bus_name(AudioServer.bus_count - 1, "Music")
	for bus in ["Master", "Music"]:
		_volume(_saved.get_value("settings", bus, 1.0), bus, false)
	if _saved.get_value("settings", "full_screen", false):
		_full_screen(true)
	CommandAccess.speak(_saved.get_value("settings", "language", ""))
	for pad: Array in [["ui_accept", JOY_BUTTON_A], ["ui_cancel", JOY_BUTTON_B]]:
		var button := InputEventJoypadButton.new()
		button.device = -1
		button.button_index = pad[1]
		if not InputMap.action_has_event(pad[0], button):
			InputMap.action_add_event(pad[0], button)
	if controls == null:
		controls = CommandControls.new()
		add_child(controls)
	_shade.set_anchors_preset(Control.PRESET_FULL_RECT)
	add_child(_shade)
	var middle := CenterContainer.new()
	middle.set_anchors_preset(Control.PRESET_FULL_RECT)
	_shade.add_child(middle)
	_card.theme = ThemeDB.get_project_theme()
	if _card.theme == null:
		_card.theme = _look()
	_card.add_child(_box)
	middle.add_child(_card)
	get_viewport().size_changed.connect(_fit)
	_card.minimum_size_changed.connect(_fit)
	_fit()
	_shade.hide()
	if title != "" and not _at_once:
		_show.call_deferred("title")
	else:
		_play.call_deferred()
	_at_once = false


## Whether any of it is on the screen.
func is_open() -> bool:
	return _screen != ""


## Start exactly as the Play button does.
func play() -> void:
	_play()


func pause() -> void:
	if _screen == "":
		_show("pause")


## The end of the game: over("You win!", "Score 12"), and Play again.
func over(says: String, more := "") -> void:
	_said = [says, more]
	_show("over")


## The game from its beginning, its main scene made anew.
func again() -> void:
	_at_once = true
	_close()
	get_tree().reload_current_scene()


## One more thing in the settings, kept: a bool is a switch, a number 0 to 1 a slider, an Array of words a choice (its first is usual).
## `changed` is called with it now, and whenever it changes.
func add_setting(name: String, usual: Variant, changed: Callable) -> void:
	_own.append([name, usual, changed])
	changed.call(_saved.get_value("settings", name, usual[0] if usual is Array else usual))


# ---- for itself ----

func _unhandled_input(event: InputEvent) -> void:
	var start: bool = event is InputEventJoypadButton and event.pressed and event.button_index == JOY_BUTTON_START
	if not start and not event.is_action_pressed("ui_cancel"):
		return
	match _screen:
		"":
			if event is InputEventJoypadButton and not start:
				return                         # (b is for the game)
			_show("pause")
		"pause":
			_close()
		"settings":
			_show(_back)
		"keys":
			_show("settings")
		_:
			return
	get_viewport().set_input_as_handled()


func _show(screen: String) -> void:
	if _screen == "":
		_mouse = Input.mouse_mode
		Input.mouse_mode = Input.MOUSE_MODE_VISIBLE
		if still and screen == "title":
			_still_soon()
		elif still:
			get_tree().paused = true
		paused.emit(true)
	_screen = screen
	for old in _box.get_children():
		_box.remove_child(old)
		old.queue_free()
	_shade.show()
	# the title is over the game as it looks; the rest is on a card
	_shade.color = Color(0.03, 0.03, 0.09, 0.22 if screen == "title" else 0.5)
	_card.self_modulate.a = 0.0 if screen == "title" else 1.0
	match screen:
		"title":
			_heading(title, words)
			_button("Play", _play)
			_settings()
		"pause":
			_heading("Paused")
			_button("Go on", _close)
			_button("Start again", again)
			_settings()
		"over":
			_heading(_said[0], _said[1])
			_button("Play again", again)
			_settings()
		"settings":
			_heading("Settings")
			_slider("Volume", _saved.get_value("settings", "Master", 1.0), _volume.bind("Master"))
			_slider("Music", _saved.get_value("settings", "Music", 1.0), _volume.bind("Music"))
			if not OS.has_feature("mobile"):
				_switch("Full screen", _is_full(), _full_screen)
			var spoken := CommandAccess.languages()
			if spoken.size() > 1:
				var named: Array = spoken.map(func(one: String) -> String: return TranslationServer.get_locale_name(one))
				_choice("Language", named, spoken.find(TranslationServer.get_locale().left(2)), func(which: int) -> void:
					_keep("language", CommandAccess.speak(spoken[which])))
			for one: Array in _own:
				_one(one[0], one[1], one[2])
			if not controls.list().is_empty() and not OS.has_feature("mobile"):
				_button("Keys", _show.bind("keys"))
			_button("Back", _show.bind(_back))
		"keys":
			_heading("Keys")
			var list := controls.panel()
			list.custom_minimum_size = Vector2(420, 260)
			_box.add_child(list)
			_button("Back", _show.bind("settings"))
	_fit.call_deferred()
	for child in _box.find_children("*", "Control", true, false):
		if child is BaseButton or child is Slider:
			child.grab_focus()
			break


## Behind the title the game is to be seen, so it begins before it stands still.
func _still_soon() -> void:
	for i in 4:
		await get_tree().process_frame
	if _screen != "":
		get_tree().paused = true


func _settings() -> void:
	_button("Settings", func() -> void:
		_back = _screen
		_show("settings"))
	if not OS.has_feature("web") and not OS.has_feature("mobile"):
		_button("Quit", func() -> void: get_tree().quit())


func _play() -> void:
	_close()
	began.emit()


func _close() -> void:
	if _screen == "":
		return
	_screen = ""
	_shade.hide()
	get_tree().paused = false
	Input.mouse_mode = _mouse
	paused.emit(false)


func _heading(says: String, more := "") -> void:
	var heading := Label.new()
	heading.text = says
	heading.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	heading.theme_type_variation = &"HeaderLarge"
	heading.add_theme_constant_override("outline_size", 12)
	heading.add_theme_color_override("font_outline_color", Color(0.05, 0.05, 0.12, 0.85))
	_box.add_child(heading)
	if more != "":
		var under := Label.new()
		under.text = more
		under.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
		under.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		under.custom_minimum_size.x = 560
		under.add_theme_constant_override("outline_size", 6)
		under.add_theme_color_override("font_outline_color", Color(0.05, 0.05, 0.12, 0.85))
		_box.add_child(under)
	var gap := Control.new()
	gap.custom_minimum_size.y = 12
	_box.add_child(gap)


func _button(says: String, does: Callable) -> void:
	var button := Button.new()
	button.text = says
	button.custom_minimum_size = Vector2(240, 0)
	if not _box.get_children().any(func(one: Node) -> bool: return one is Button):
		button.theme_type_variation = &"First" # the one to press
	button.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	button.pressed.connect(does)
	_box.add_child(button)


func _row(says: String, control: Control) -> void:
	var row := HBoxContainer.new()
	var label := Label.new()
	label.text = says
	label.custom_minimum_size.x = 180
	row.add_child(label)
	control.custom_minimum_size.x = 220
	control.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	control.accessibility_name = says
	row.add_child(control)
	_box.add_child(row)


func _slider(says: String, value: float, does: Callable) -> void:
	var slider := HSlider.new()
	slider.max_value = 1.0
	slider.step = 0.05
	slider.value = value
	slider.value_changed.connect(does)
	_row(says, slider)


func _switch(says: String, on: bool, does: Callable) -> void:
	var button := CheckButton.new()
	button.button_pressed = on
	button.toggled.connect(does)
	_row(says, button)


func _choice(says: String, among: Array, which: int, does: Callable) -> void:
	var button := OptionButton.new()
	for one: String in among:
		button.add_item(one)
	button.select(maxi(which, 0))
	button.item_selected.connect(does)
	_row(says, button)


func _one(name: String, usual: Variant, changed: Callable) -> void:
	var now: Variant = _saved.get_value("settings", name, usual[0] if usual is Array else usual)
	var does := func(value: Variant) -> void:
		var chosen: Variant = usual[value] if usual is Array else value
		_keep(name, chosen)
		changed.call(chosen)
	if usual is bool:
		_switch(name, now, does)
	elif usual is Array:
		_choice(name, usual, usual.find(now), does)
	else:
		_slider(name, now, does)


func _keep(name: String, value: Variant) -> void:
	_saved.set_value("settings", name, value)
	_saved.save(FILE)


func _volume(value: float, bus: String, keep := true) -> void:
	var index := AudioServer.get_bus_index(bus)
	# (a slider in halves sounds even when its square is the loudness)
	AudioServer.set_bus_volume_db(index, linear_to_db(value * value))
	AudioServer.set_bus_mute(index, value <= 0.0)
	if keep:
		_keep(bus, value)


func _is_full() -> bool:
	return get_window().mode in [Window.MODE_FULLSCREEN, Window.MODE_EXCLUSIVE_FULLSCREEN]


func _full_screen(on: bool) -> void:
	get_window().mode = Window.MODE_FULLSCREEN if on else Window.MODE_WINDOWED
	_keep("full_screen", on)


## The same size on every screen, whatever the game's own scale; smaller if it would not all fit.
func _fit() -> void:
	var size := get_viewport().get_visible_rect().size
	var all := _card.get_combined_minimum_size() + Vector2(32, 32)      # (much to say: all of it smaller)
	var big := minf(size.x / maxf(640.0, all.x), size.y / maxf(400.0, all.y))
	_shade.scale = Vector2(big, big)
	_shade.set_anchors_preset(Control.PRESET_TOP_LEFT)
	_shade.size = size / big


func _look() -> Theme:
	var made := Theme.new()
	made.default_font_size = 18
	made.set_font_size("font_size", "HeaderLarge", 54)
	made.set_constant("separation", "VBoxContainer", 8)
	var bold := FontVariation.new()
	bold.variation_embolden = 0.8
	made.set_font("font", "HeaderLarge", bold)
	made.set_type_variation("First", "Button")
	made.set_font("font", "First", bold)
	var card := StyleBoxFlat.new()
	card.bg_color = Color(0.08, 0.09, 0.16, 0.9)
	card.border_color = Color(1, 1, 1, 0.14)
	card.set_border_width_all(1)
	card.set_corner_radius_all(20)
	card.set_content_margin_all(26)
	card.shadow_color = Color(0, 0, 0, 0.35)
	card.shadow_size = 18
	made.set_stylebox("panel", "PanelContainer", card)
	for color: String in ["font_color", "font_hover_color", "font_pressed_color", "font_focus_color"]:
		made.set_color(color, "First", Color(0.16, 0.1, 0.03))
	for state: Array in [["normal", 0.16], ["hover", 0.3], ["pressed", 0.1], ["focus", 0.0]]:
		var box := StyleBoxFlat.new()
		box.bg_color = Color(0.1, 0.11, 0.2, 0.7).lerp(Color(0.5, 0.55, 0.8, 0.8), state[1])
		box.set_corner_radius_all(11)
		box.set_content_margin_all(8)
		if state[0] == "focus":
			box.draw_center = false
			box.border_color = Color(1, 1, 1, 0.85)
			box.set_border_width_all(2)
		else:
			var gold: StyleBoxFlat = box.duplicate()
			gold.bg_color = Color(1.0, 0.76, 0.28).lightened(state[1] - 0.1)
			made.set_stylebox(state[0], "First", gold)
		for kind in ["Button", "OptionButton"]:
			made.set_stylebox(state[0], kind, box)
		if state[0] != "focus":
			made.set_stylebox(state[0], "CheckButton", StyleBoxEmpty.new())
	return made
