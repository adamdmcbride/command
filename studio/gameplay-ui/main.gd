extends MarginContainer

var packages: Array = []
var picker := OptionButton.new()
var action := OptionButton.new()
var fields := VBoxContainer.new()
var feedback := RichTextLabel.new()
var submit := Button.new()
var register := Button.new()
var entries: Dictionary = {}
var raw_options := false
var worker := Thread.new()

func _ready() -> void:
	var page := VBoxContainer.new()
	page.add_theme_constant_override("separation", 12)
	add_child(page)
	var title := Label.new()
	title.text = "Gameplay add-ons"
	title.add_theme_font_size_override("font_size", 26)
	page.add_child(title)
	var row := HBoxContainer.new()
	page.add_child(row)
	picker.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	picker.item_selected.connect(_select)
	row.add_child(picker)
	register.text = "Register add-on…"
	register.pressed.connect(func(): _choose(true, "Choose an add-on folder", _configure))
	row.add_child(register)
	action.item_selected.connect(_form)
	page.add_child(action)
	page.add_child(fields)
	submit.pressed.connect(_run)
	page.add_child(submit)
	feedback.selection_enabled = true
	feedback.size_flags_vertical = Control.SIZE_EXPAND_FILL
	page.add_child(feedback)
	_refresh()

func _invoke(request: Dictionary) -> Dictionary:
	var child := OS.execute_with_pipe(OS.get_executable_path(), ["addon", "window-request"])
	if child.is_empty(): return {"ok":false, "error":"Could not start Studio."}
	var pipe: FileAccess = child.stdio
	pipe.store_line(JSON.stringify(request))
	var line := pipe.get_line()
	while OS.is_process_running(child.pid): OS.delay_msec(5)
	if line.is_empty():
		var errors: FileAccess = child.stderr
		var detail := errors.get_buffer(errors.get_length()).get_string_from_utf8().strip_edges()
		return {"ok":false, "error":detail if not detail.is_empty() else "Studio closed without a response."}
	var data: Variant = JSON.parse_string(line)
	if data is Dictionary: return data
	return {"ok": false, "error": "Studio returned an invalid response."}

func _refresh() -> void:
	var result := _invoke({"gameplay":{}})
	packages = result.get("addons", [])
	picker.clear()
	for pack in packages:
		picker.add_item(str(pack.get("name", pack.id)))
	_select(picker.selected)
	if packages.is_empty(): feedback.text = str(result.get("error", "Register a gameplay add-on to get started."))

func _select(index: int) -> void:
	action.clear()
	if index >= 0:
		var pack: Dictionary = packages[index]
		if pack.get("installed", false):
			for name in pack.get("actions", []): action.add_item(name)
		else: action.add_item("configure")
	_form(action.selected)
	if index >= 0 and packages[index].has("error"): feedback.text = str(packages[index].error)

func _form(index: int) -> void:
	for child in fields.get_children():
		fields.remove_child(child)
		child.queue_free()
	entries.clear()
	feedback.text = ""
	raw_options = false
	submit.disabled = index < 0 or worker.is_started()
	submit.text = "Run"
	if index < 0: return
	var verb := action.get_item_text(index)
	submit.text = verb.capitalize()
	if not packages[picker.selected].get("installed", false): return
	var specs: Dictionary = packages[picker.selected].get("parameters", {})
	raw_options = not specs.has(verb)
	var params: Array = specs.get(verb, [{"key":"options","label":"Options (JSON)","type":"string"}])
	for parameter in params:
		var row := HBoxContainer.new()
		var label := Label.new()
		label.text = parameter.label
		label.custom_minimum_size.x = 170
		row.add_child(label)
		var input := LineEdit.new()
		input.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		if raw_options: input.text = "{}"
		row.add_child(input)
		entries[parameter.key] = {"input":input,"type":parameter.type}
		if parameter.type == "file":
			var browse := Button.new()
			browse.text = "Choose…"
			browse.pressed.connect(func(): _choose(false, label.text, func(path: String): input.text = path))
			row.add_child(browse)
		fields.add_child(row)

func _choose(directory: bool, title: String, selected: Callable) -> void:
	var dialog := FileDialog.new()
	dialog.access = FileDialog.ACCESS_FILESYSTEM
	dialog.file_mode = FileDialog.FILE_MODE_OPEN_DIR if directory else FileDialog.FILE_MODE_OPEN_FILE
	dialog.title = title
	if directory: dialog.dir_selected.connect(selected)
	else: dialog.file_selected.connect(selected)
	dialog.visibility_changed.connect(func(): if not dialog.visible: dialog.queue_free())
	add_child(dialog)
	dialog.popup_centered_ratio(0.72)

func _configure(package: String) -> void:
	_choose(false, "Choose the add-on configuration JSON", func(path: String):
		var result := _invoke({"install":[package,path]})
		_refresh()
		feedback.text = str(result.get("error", "Registered " + str(result.get("installed", package)))))

func _run() -> void:
	var verb := action.get_item_text(action.selected)
	var pack: Dictionary = packages[picker.selected]
	if not pack.get("installed", false):
		_configure(pack.id)
		return
	var options := {}
	for key in entries:
		var value: String = entries[key].input.text
		if value.is_empty(): continue
		if entries[key].type == "integer":
			value = value.strip_edges()
			if not value.is_valid_int():
				feedback.text = "%s requires a whole number." % key
				return
			options[key] = value.to_int()
		else: options[key] = value
	if raw_options:
		var data: Variant = JSON.parse_string(options.get("options", "{}"))
		if not data is Dictionary:
			feedback.text = "Enter a JSON object."
			return
		options = data
	_busy(true)
	feedback.text = "Running %s…" % verb
	var request := {"gameplay":{"addon":pack.id,"action":verb,"options":options}}
	if worker.start(_invoke.bind(request)) != OK:
		feedback.text = "Could not start the add-on."
		_busy(false)

func _busy(active: bool) -> void:
	picker.disabled = active
	action.disabled = active
	register.disabled = active
	submit.disabled = active or action.selected < 0

func _process(_delta: float) -> void:
	if worker.is_started() and not worker.is_alive():
		var result: Dictionary = worker.wait_to_finish()
		feedback.text = JSON.stringify(result, "  ")
		_busy(false)

func _exit_tree() -> void:
	if worker.is_started(): worker.wait_to_finish()
