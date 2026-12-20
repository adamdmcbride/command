extends Control
## The studio's window: your games, and a place to say what the next one is to be. All it does it has `ces` do, the program it is in.

const INK := Color("e8ecf2")
const DIM := Color("8d97a8")
const PANEL := Color("1b2029")
const ACCENT := Color("4f8cff")

class Work:
	var pid := 0
	var pipe: FileAccess
	var errors: FileAccess
	var heard := PackedByteArray()
	var log: Array[Dictionary] = []
	var now := ""
	var wish := ""
	var failed := false
	var sign_in := ""               # which AI wants the person to

	func on() -> bool:
		return pid != 0

	## What it has told since last asked.
	func lines() -> Array[Dictionary]:
		var all: Array[Dictionary] = []
		while pipe.is_open():
			var some := pipe.get_buffer(4096)
			heard.append_array(some)
			if some.size() < 4096:
				break
		while true:
			var cut := heard.find(10)
			if cut < 0:
				return all
			var line: Variant = JSON.parse_string(heard.slice(0, cut).get_string_from_utf8())
			heard = heard.slice(cut + 1)
			if line is Dictionary:
				all.append(line)
		return all

var ces := OS.get_executable_path()
var place := OS.get_environment("COMMAND_GAMES")
var others: Array = []              # games that live elsewhere
var ais: Array = []
var work: Dictionary[String, Work] = {}
var game := ""                      # the one shown; "" for a new one
var seen := ""

var _list: VBoxContainer
var _page: VBoxContainer
var _talk: RichTextLabel
var _state: Label
var _wish: TextEdit
var _go: Button
var _who: OptionButton
var _local: Button
var _far: Label
var _landmarks: Button
var _download_error := ""
var getting := Work.new()           # the AIs that make pictures, models and sounds on this Mac
var release: Node                   # the installed studio's logs, updates and reports (release.gd); null when not installed
var _update: Button


func _ready() -> void:
	if OS.get_name() == "Windows" and ces.get_file().to_lower() == "ces-engine.exe":
		ces = ces.get_base_dir().path_join("ces.exe")
	if place == "":
		var home := OS.get_environment("HOME")
		if home == "":
			home = OS.get_environment("USERPROFILE")
		place = home.path_join("Command Engine Games")
	var installed: GDScript = load("res://release.gd")
	if installed and installed.wanted():
		release = installed.new()
		add_child(release)
	var big := DisplayServer.screen_get_scale()
	if DisplayServer.get_name() != "headless" and big > 1.0:
		get_window().content_scale_factor = big
		get_window().size = Vector2i(Vector2(1120, 720) * big)
		get_window().move_to_center()
	get_window().min_size = Vector2i(Vector2(760, 520) * big)
	get_window().title = "Command Engine Studio"
	var file := FileAccess.open("user://others.json", FileAccess.READ)
	if file:
		var kept: Variant = JSON.parse_string(file.get_as_text())
		if kept is Array:
			others = kept
	var found: Variant = _told(["ask"])
	if found is Array:
		ais = found
	theme = _look()
	_lay()
	_games()
	_show("")
	_here()


func _notification(what: int) -> void:
	if what == NOTIFICATION_APPLICATION_FOCUS_IN and _list:
		_games()


func _process(_delta: float) -> void:
	for at: String in work:
		_hear(at, work[at])
	if getting.on():
		_got()


# --- what it looks like

func _box(color: Color, round := 10, pad := 12) -> StyleBoxFlat:
	var box := StyleBoxFlat.new()
	box.bg_color = color
	box.set_corner_radius_all(round)
	box.set_content_margin_all(pad)
	return box


func _look() -> Theme:
	var look := Theme.new()
	var font := SystemFont.new()
	font.font_names = ["SF Pro Text", "Helvetica Neue", "Segoe UI", "sans-serif"]
	look.default_font = font
	look.default_font_size = 15
	for kind: String in ["Button", "OptionButton"]:
		look.set_stylebox("normal", kind, _box(Color("272e3a"), 8, 9))
		look.set_stylebox("hover", kind, _box(Color("323b4a"), 8, 9))
		look.set_stylebox("pressed", kind, _box(Color("3b4658"), 8, 9))
		look.set_stylebox("disabled", kind, _box(Color("1d222b"), 8, 9))
		look.set_stylebox("focus", kind, StyleBoxEmpty.new())
		look.set_color("font_color", kind, INK)
		look.set_color("font_disabled_color", kind, Color("5b6474"))
	look.set_stylebox("normal", "TextEdit", _box(Color("11151b"), 10, 14))
	var lit := _box(Color("11151b"), 10, 14)
	lit.border_color = ACCENT
	lit.set_border_width_all(1)
	look.set_stylebox("focus", "TextEdit", lit)
	look.set_color("font_color", "TextEdit", INK)
	look.set_color("font_placeholder_color", "TextEdit", DIM)
	look.set_color("font_color", "Label", INK)
	look.set_color("default_color", "RichTextLabel", INK)
	return look


func _words(text: String, size := 15, color := INK) -> Label:
	var label := Label.new()
	label.text = text
	label.add_theme_font_size_override("font_size", size)
	label.add_theme_color_override("font_color", color)
	label.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	return label


func _button(text: String, does: Callable, main := false, called := "") -> Button:
	var button := Button.new()
	button.text = text
	# which button, for the studio's own log (a game's name is never written: those buttons are called "open_game")
	button.pressed.connect(func() -> void: if release: release.action(called if called != "" else button.text))
	button.pressed.connect(does)
	if main:
		button.add_theme_stylebox_override("normal", _box(ACCENT, 8, 9))
		button.add_theme_stylebox_override("hover", _box(ACCENT.lightened(0.12), 8, 9))
		button.add_theme_stylebox_override("pressed", _box(ACCENT.darkened(0.15), 8, 9))
		button.add_theme_color_override("font_color", Color.WHITE)
	return button


func _lay() -> void:
	var row := HBoxContainer.new()
	row.set_anchors_preset(PRESET_FULL_RECT)
	row.add_theme_constant_override("separation", 0)
	add_child(row)
	var side := PanelContainer.new()
	side.add_theme_stylebox_override("panel", _box(Color("151921"), 0, 14))
	side.custom_minimum_size.x = 230
	row.add_child(side)
	var column := VBoxContainer.new()
	column.add_theme_constant_override("separation", 10)
	side.add_child(column)
	column.add_child(_words("Command Engine Studio", 17))
	column.add_child(_button("New game", func() -> void: _show(""), true))
	var roll := ScrollContainer.new()
	roll.size_flags_vertical = SIZE_EXPAND_FILL
	roll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	column.add_child(roll)
	_list = VBoxContainer.new()
	_list.size_flags_horizontal = SIZE_EXPAND_FILL
	roll.add_child(_list)
	_far = _words("", 13, DIM)
	_far.mouse_filter = MOUSE_FILTER_PASS
	_far.hide()
	column.add_child(_far)
	_local = _button("", _get, false, "local_ai")
	_local.hide()
	column.add_child(_local)
	_landmarks = _button("Get AI landmarks (640 MB)", _get.bind(true), false, "landmark_ai")
	_landmarks.tooltip_text = "Download Qwen3 from Hugging Face. Requires llama-completion on PATH."
	_landmarks.hide()
	column.add_child(_landmarks)
	column.add_child(_button("Open a game…", _open))
	column.add_child(_button("Gameplay add-ons…", func() -> void: OS.create_process(ces, ["addon", "window"])))
	if release:
		_update = _button("", func() -> void: release.restart(), true, "update")
		_update.hide()
		column.add_child(_update)
		release.update_ready.connect(func(version: String) -> void:
			_update.text = "Restart for version " + version
			_update.show())
		var logs := CheckButton.new()
		logs.text = "Send anonymous logs"
		logs.button_pressed = release.sending()
		logs.toggled.connect(func(on: bool) -> void: release.set_sending(on))
		column.add_child(logs)
		column.add_child(_button("Send report…", _report, false, "send_report"))
	var margin := MarginContainer.new()
	margin.size_flags_horizontal = SIZE_EXPAND_FILL
	for edge: String in ["left", "right", "top", "bottom"]:
		margin.add_theme_constant_override("margin_" + edge, 28)
	row.add_child(margin)
	_page = VBoxContainer.new()
	_page.add_theme_constant_override("separation", 14)
	margin.add_child(_page)


## Send report: a short note from the person, then the recent logs, to the studio's makers.
func _report() -> void:
	var ask := AcceptDialog.new()
	ask.title = "Send a report"
	ask.ok_button_text = "Send"
	var box := VBoxContainer.new()
	box.add_child(_words("What happened? (This and the studio's recent logs are sent; never your games or files.)", 14, INK))
	var note := TextEdit.new()
	note.custom_minimum_size = Vector2(460, 120)
	box.add_child(note)
	ask.add_child(box)
	add_child(ask)
	ask.confirmed.connect(func() -> void:
		var told := AcceptDialog.new()
		told.dialog_text = release.send_report(note.text)
		add_child(told)
		told.popup_centered())
	ask.popup_centered()


# --- your games

func _all() -> Array[String]:
	var all: Array[String] = []
	for at: String in (DirAccess.get_directories_at(place) if DirAccess.dir_exists_absolute(place) else PackedStringArray()):
		if FileAccess.file_exists(place.path_join(at).path_join("project.godot")):
			all.append(place.path_join(at))
	for at: Variant in others:
		if at is String and FileAccess.file_exists((at as String).path_join("project.godot")) and at not in all:
			all.append(at)
	for at: String in work:
		if at not in all:
			all.append(at)
	all.sort_custom(func(a: String, b: String) -> bool: return _changed(a) > _changed(b))
	return all


func _changed(at: String) -> int:
	var newest := 0
	for file: String in ["project.godot", "main.gd", "main.tscn", "NOTES.md", "game.js"]:
		newest = maxi(newest, FileAccess.get_modified_time(at.path_join(file)))
	return newest


func _name(at: String) -> String:
	for line: String in FileAccess.get_file_as_string(at.path_join("project.godot")).split("\n"):
		if line.begins_with("config/name="):
			return line.trim_prefix("config/name=").strip_edges().trim_prefix("\"").trim_suffix("\"")
	return "A new game" if at else ""


func _games() -> void:
	for old in _list.get_children():
		old.queue_free()
	for at in _all():
		var busy := work.has(at) and work[at].on()
		var button := _button(("● " if busy else "") + _name(at), _show.bind(at), false, "open_game")
		button.alignment = HORIZONTAL_ALIGNMENT_LEFT
		button.clip_text = true
		button.tooltip_text = at
		if at == game:
			button.add_theme_stylebox_override("normal", _box(Color("323b4a"), 8, 9))
		_list.add_child(button)


func _open() -> void:
	DisplayServer.file_dialog_show("Open a game", place, "", false, DisplayServer.FILE_DIALOG_MODE_OPEN_DIR, [], func(good: bool, paths: PackedStringArray, _filter: int) -> void:
		if not good or paths.is_empty():
			return
		var at := paths[0].trim_suffix("/")
		if not FileAccess.file_exists(at.path_join("project.godot")):
			_show(game)
			_state.text = "There is no game in that folder."
			return
		if at not in others:
			others.append(at)
			var file := FileAccess.open("user://others.json", FileAccess.WRITE)
			if file:
				file.store_string(JSON.stringify(others))
		_show(at))


func _picture(at: String) -> Texture2D:
	var newest := 0
	var best := ""
	var folder := at.path_join(".command")
	var pictures := DirAccess.open(folder)
	for file: String in (pictures.get_files() if pictures else PackedStringArray()):
		var path := folder.path_join(file)
		var when := FileAccess.get_modified_time(path)
		if file.ends_with(".png") and not pictures.is_link(path) and when > newest:
			newest = when
			best = path
	if best == "" or FileAccess.get_size(best) > 30_000_000:
		return null
	var image := Image.new()
	if image.load_png_from_buffer(FileAccess.get_file_as_bytes(best)) != OK:
		return null
	return ImageTexture.create_from_image(image)


func _show(at: String) -> void:
	game = at
	_games()
	for old in _page.get_children():
		_page.remove_child(old)
		old.queue_free()
	var there := at != "" and FileAccess.file_exists(at.path_join("project.godot"))
	if at == "":
		var top := Control.new()
		top.size_flags_vertical = SIZE_EXPAND_FILL
		_page.add_child(top)
	_page.add_child(_words(_name(at) if at else "What game shall we make?", 28))
	if there:
		var picture := TextureRect.new()
		picture.texture = _picture(at)
		picture.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		picture.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		picture.size_flags_vertical = SIZE_EXPAND_FILL
		picture.size_flags_stretch_ratio = 1.6
		picture.visible = picture.texture != null
		_page.add_child(picture)
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 10)
		_page.add_child(row)
		row.add_child(_button("Play", _play, true))
		row.add_child(_button("Make it an app", _build))
		row.add_child(_button("Show its files", func() -> void: OS.shell_show_in_file_manager(at)))
	_talk = RichTextLabel.new()
	_talk.size_flags_vertical = SIZE_EXPAND_FILL
	_talk.scroll_following = true
	_talk.selection_enabled = true
	_talk.add_theme_stylebox_override("normal", _box(PANEL, 10, 14))
	_talk.add_theme_stylebox_override("focus", _box(PANEL, 10, 14))
	_talk.visible = work.has(at)
	_page.add_child(_talk)
	_wish = TextEdit.new()
	_wish.placeholder_text = "What shall change?" if there else "A fox jumps between floating islands and gathers ten coins…"
	_wish.wrap_mode = TextEdit.LINE_WRAPPING_BOUNDARY
	_wish.custom_minimum_size.y = 74 if at else 120
	_wish.gui_input.connect(func(event: InputEvent) -> void:
		var key := event as InputEventKey
		if key and key.pressed and key.keycode in [KEY_ENTER, KEY_KP_ENTER] and not key.shift_pressed:
			_wish.accept_event()
			_ask())
	_page.add_child(_wish)
	var last := HBoxContainer.new()
	last.add_theme_constant_override("separation", 10)
	_page.add_child(last)
	_state = _words("", 14, DIM)
	_state.size_flags_horizontal = SIZE_EXPAND_FILL
	last.add_child(_state)
	_who = null
	if ais.size() > 1:
		_who = OptionButton.new()
		for who: String in ais:
			_who.add_item({"claude": "Claude", "codex": "ChatGPT"}.get(who, who))
		var kept := FileAccess.get_file_as_string("user://who") if FileAccess.file_exists("user://who") else ""
		_who.select(maxi(ais.find(kept), 0))
		_who.item_selected.connect(func(n: int) -> void:
			var file := FileAccess.open("user://who", FileAccess.WRITE)
			if file:
				file.store_string(ais[n]))
		last.add_child(_who)
	if work.has(at) and not work[at].on() and work[at].sign_in:
		var who := work[at].sign_in
		last.add_child(_button("Sign in to " + ("Claude" if who == "claude" else "ChatGPT"), func() -> void: OS.create_process(ces, ["ask", "sign_in", who])))
	_go = _button("", _ask, true)
	last.add_child(_go)
	if at == "":
		var foot := Control.new()
		foot.size_flags_vertical = SIZE_EXPAND_FILL
		foot.size_flags_stretch_ratio = 1.4
		_page.add_child(foot)
	if ais.is_empty():
		_wish.visible = not there
		_wish.placeholder_text = "Game name"
		_state.text = "Edit the game files directly or connect an MCP agent." if there else "Start with a playable 3D project."
	_write()
	if _wish.visible:
		_wish.grab_focus()


func _write() -> void:
	var now: Work = work.get(game)
	var busy := now != null and now.on()
	_go.text = "Stop" if busy else ("Change it" if FileAccess.file_exists(game.path_join("project.godot")) else "Make it")
	if ais.is_empty():
		_go.visible = game.is_empty()
		_go.text = "Create game"
	if not now:
		return
	if busy:
		_state.text = now.now + "…"
	_talk.visible = true
	_talk.clear()
	for line in now.log:
		_talk.push_color(line.color)
		_talk.add_text(line.text + "\n\n")
		_talk.pop()


# --- what it does

## What `ces` answers to this at once.
func _told(words: PackedStringArray) -> Variant:
	var out: Array = []
	return JSON.parse_string(out[0]) if OS.execute(ces, words, out) == 0 else null


# OS.execute uses a double-quoted shell argument on Unix. create_process
# passes argv directly there. Windows quotes both with the same convention.
static func _argument(args: Dictionary, capture: bool = true) -> String:
	var text := JSON.stringify(args)
	if OS.get_name() == "Windows":
		var quoted := ""
		var slashes := 0
		for character in text:
			if character == '"':
				quoted += "\\".repeat(slashes + 1)
			quoted += character
			slashes = slashes + 1 if character == "\\" else 0
		return quoted
	if not capture:
		return text
	return text.replace("\\", "\\\\").replace("\"", "\\\"").replace("$", "\\$").replace(String.chr(96), "\\" + String.chr(96))


func _do(what: String, args: Dictionary) -> void:
	OS.create_process(ces, [what, _argument(args, false)])


func _play() -> void:
	_do("play", {"project": game, "live": true})


func _build() -> void:
	var at := game
	_state.text = "Making it an app…"
	var out := []
	var thread := Thread.new()
	thread.start(func() -> int: return OS.execute(ces, ["build", _argument({"project": at})], out))
	while thread.is_alive():
		await get_tree().create_timer(0.2).timeout
	var failed: int = thread.wait_to_finish()
	if at != game:
		return
	if failed:
		_state.text = "It could not be made an app."
		_state.tooltip_text = out[0] if out else ""
		_state.mouse_filter = MOUSE_FILTER_PASS
	else:
		_state.text = "It is in the game's build folder."
		OS.shell_show_in_file_manager(at.path_join("build"))


func _ask() -> void:
	var at := game
	if work.has(at) and work[at].on():
		work[at].pipe.close()           # (that is what stops it)
		work[at].now = "Stopping"
		_write()
		return
	var wish := _wish.text.strip_edges()
	if wish == "":
		_state.text = "Enter a game name." if ais.is_empty() else "Describe your game."
		return
	if ais.is_empty():
		if not at.is_empty():
			return
		at = _new(wish)
		var output := []
		if OS.execute(ces, ["new_game", _argument({"project": at, "name": wish, "kind": "3d"})], output, true) == 0:
			_show(at)
		else:
			_state.text = "Could not create the game in " + at
			_state.tooltip_text = str(output.front()) if output else ""
		return
	if at == "":
		at = _new(wish)
	var run := OS.execute_with_pipe(ces, ["ask", ais[_who.selected] if _who else ais[0], at], false)
	if run.is_empty():
		_state.text = "The AI could not be started."
		return
	var one: Work = work.get(at, Work.new())
	work[at] = one
	one.pid = run.pid
	one.pipe = run.stdio
	one.errors = run.stderr
	one.heard.clear()
	one.now = "Thinking"
	one.wish = wish
	one.failed = false
	one.sign_in = ""
	one.log.append({"text": wish, "color": ACCENT.lightened(0.35)})
	one.pipe.store_line(JSON.stringify(wish))
	one.pipe.flush()
	_show(at)


## A folder for a new game, from what it is to be.
func _new(wish: String) -> String:
	var name := ""
	for word in wish.to_lower().split(" ", false).slice(0, 5):
		for letter in word:
			if letter in "abcdefghijklmnopqrstuvwxyz0123456789":
				name += letter
		name += " "
	name = name.strip_edges().left(40).strip_edges()
	if name == "":
		name = "game"
	var at := place.path_join(name)
	var n := 2
	while DirAccess.dir_exists_absolute(at):
		at = place.path_join("%s %d" % [name, n])
		n += 1
	DirAccess.make_dir_recursive_absolute(at)
	return at


func _hear(at: String, one: Work) -> void:
	if not one.on():
		return
	var ended := not OS.is_process_running(one.pid)
	var fresh := false
	for line in one.lines():
		fresh = true
		if line.has("says") and line.says:
			one.log.append({"text": str(line.says), "color": INK})
		elif line.has("does"):
			one.now = str(line.does)
		elif line.has("sign_in"):
			one.sign_in = str(line.sign_in)
		elif line.get("end"):
			one.failed = true
			one.log.append({"text": str(line.end), "color": Color("ff9d7a")})
	if ended:
		if one.now == "Stopping":
			one.log.append({"text": "Stopped.", "color": DIM})
		one.pid = 0
		one.pipe.close()
		if at == game:
			var half := _wish.text
			_show(at)
			_wish.text = one.wish if one.failed and half == "" else half
			_state.text = "" if one.failed else "Done."
		else:
			_games()
	elif fresh and at == game:
		_write()


# --- this Mac's own AIs: those that suit it, with nothing to choose

func _here() -> void:
	var here: Variant = _told(["local"])
	if here is not Dictionary:
		return
	_far.show()
	_local.hide()
	var needs: Array = here.get("world_model_missing", [])
	_landmarks.visible = "models/Qwen3-0.6B-Q8_0.gguf" in needs
	_far.text = "Native worlds available" if needs else "AI landmarks available"
	_far.tooltip_text = "Install " + ", ".join(needs) if needs else "Use make with models to design new landmarks."
	if here.get("media_host") != null:
		_far.text = "Media via " + str(here.media_host) + "\n" + _far.text
	elif here.get("media_ready", false):
		_far.text = "Media installed\n" + _far.text
	elif not here.suits.is_empty() and not here.room:
		_far.text += "\nNo room for AI media"
		_far.tooltip_text += "\nMedia needs %d GB on disk." % int(here.gb)
	elif not here.suits.is_empty():
		_local.show()
		_local.text = "Get AI media (%d GB)" % int(here.gb)
		_local.tooltip_text = "Chosen for this Mac's %d GB of memory. Installs files for %s. World tools are separate." % [int(here.memory), _and(here.missing)]


func _and(words: Array) -> String:
	return ", ".join(words.slice(0, -1)) + " and " + str(words[-1]) if words.size() > 1 else str(words[0])


func _get(world := false) -> void:
	if getting.on():
		getting.pipe.close()
		return
	var run := OS.execute_with_pipe(ces, ["local", "get", "world"] if world else ["local", "get"], false)
	if run.is_empty():
		return
	_download_error = ""
	_landmarks.hide()
	_local.show()
	getting.pid = run.pid
	getting.pipe = run.stdio
	getting.errors = run.stderr
	getting.heard.clear()
	_far.show()
	_far.text = "Getting local AI…"
	_far.tooltip_text = ""
	_local.text = "Downloading…" if world else "Stop"
	_local.disabled = world
	_local.tooltip_text = "Verifying the model before installation" if world else "What has come is kept"


func _got() -> void:
	var ended := not OS.is_process_running(getting.pid)
	for line in getting.lines():
		if line.has("now"):
			_far.text = "Getting local AI: %d%%" % int(float(line.far) * 100.0)
			_far.tooltip_text = "What makes %s" % line.now
		elif line.get("failed"):
			_download_error = str(line.end)
	if ended:
		getting.pid = 0
		_local.disabled = false
		getting.pipe.close()
		_here()
		if _download_error and _download_error != "Stopped.":
			_far.show()
			_far.text = "It did not come whole"
			_far.tooltip_text = _download_error
