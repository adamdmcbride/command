extends SceneTree
## Driven by gameplay_window.py using the linked Studio and a fresh registry.

var window
var inputs: Dictionary

func _initialize() -> void:
	check_window.call_deferred()

func fail(message: String) -> void:
	printerr(message)
	quit(1)

func choose(path: String, directory := false) -> bool:
	for child in window.get_children():
		if child is FileDialog and child.visible:
			child.hide()
			if directory: child.dir_selected.emit(path)
			else: child.file_selected.emit(path)
			return true
	return false

func register(config: String) -> bool:
	window.register.pressed.emit()
	await process_frame
	if not choose(inputs.package, true): return false
	await process_frame
	if not choose(config): return false
	await process_frame
	return true

func check_window() -> void:
	inputs = JSON.parse_string(OS.get_environment("CES_TEST_INPUTS"))
	if change_scene_to_file("res://main.tscn") != OK: fail("Missing Studio window"); return
	await scene_changed
	window = current_scene
	if RenderingServer.get_rendering_device() == null:
		fail("No graphics device for the packaged Studio window"); return
	if not await register(inputs.bad_config): fail("Missing registration dialog"); return
	if not window.feedback.text.contains("configuration must be a JSON object"):
		fail("Registration error was not shown"); return
	if not await register(inputs.config): fail("Could not choose configuration"); return
	var index := -1
	for i in window.packages.size():
		if window.packages[i].id == "window-test": index = i
	if index < 0: fail("Installed package missing"); return
	window.picker.select(index)
	window.picker.item_selected.emit(index)
	if window.action.get_item_text(window.action.selected) != "configure" or not window.entries.has("replay"):
		fail("Missing fields for add-on's configure action"); return
	window.entries.tick.input.text = "later"
	window.submit.pressed.emit()
	if not window.feedback.text.contains("whole number"): fail("Incorrect integer accepted"); return
	window.entries.tick.input.text = "42"
	window.entries.player.input.text = inputs.player
	window.entries.replay.input.get_parent().get_child(2).pressed.emit()
	await process_frame
	if not choose(inputs.replay): fail("Missing replay chooser"); return
	window.submit.pressed.emit()
	if not window.picker.disabled: fail("Window allowed conflicting action in progress"); return
	while window.worker.is_started(): await process_frame
	var reply: Variant = JSON.parse_string(window.feedback.text)
	if not reply is Dictionary or not reply.get("ok", false) or reply.get("options") != {"tick":42.0,"player":inputs.player,"replay":inputs.replay} or reply.get("config") != inputs.config:
		fail("Studio changed form values: " + window.feedback.text); return
	print("GAMEPLAY_WINDOW_PASS")
	quit()
