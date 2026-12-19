extends Node
## The installed studio's part of a release (R-0691/R-0692): asks once whether logs may be sent, writes what the window does and how fast it
## draws into the studio's event log, finds updates and offers a restart, and sends a report when asked. Only there when the launcher
## started the studio (it names the folders in COMMAND_STUDIO_*); a studio run any other way has none of this.

signal update_ready(version: String)

var data := OS.get_environment("COMMAND_STUDIO_DATA")
var launcher := OS.get_environment("COMMAND_STUDIO_LAUNCHER")
var version := OS.get_environment("COMMAND_STUDIO_VERSION")
var session := OS.get_environment("COMMAND_STUDIO_SESSION")
var _install := ""
var _frames := 0
var _slow := 0
var _worst := 0.0
var _since := 0.0
var _checker: Thread


static func wanted() -> bool:
	return OS.get_environment("COMMAND_STUDIO_DATA") != "" and OS.get_environment("COMMAND_STUDIO_LAUNCHER") != ""


func _ready() -> void:
	if FileAccess.file_exists(data.path_join("install-id")):
		_install = FileAccess.get_file_as_string(data.path_join("install-id")).strip_edges()
	var memory := OS.get_memory_info()
	log_event("system", {
		"os": OS.get_name() + " " + OS.get_version(),
		"gpu": RenderingServer.get_video_adapter_name(),
		"gpu_vendor": RenderingServer.get_video_adapter_vendor(),
		"driver": RenderingServer.get_video_adapter_api_version(),
		"renderer": str(ProjectSettings.get_setting_with_override("rendering/renderer/rendering_method")),
		"ram_mb": int(memory.get("physical", 0) / 1048576),
		"cpu": OS.get_processor_name(),
		"threads": OS.get_processor_count(),
		"screen": DisplayServer.screen_get_size(),
		"scale": DisplayServer.screen_get_scale(),
		"locale": OS.get_locale_language(),
	})
	if not _settings().get("asked", false):
		_ask.call_deferred()
	_checker = Thread.new()
	_checker.start(_check)


func _exit_tree() -> void:
	if _checker and _checker.is_started():
		_checker.wait_to_finish()


func _process(delta: float) -> void:
	_frames += 1
	_since += delta
	_worst = maxf(_worst, delta)
	if delta > 1.0 / 30.0:
		_slow += 1
	if _since >= 60.0:
		log_event("perf", {
			"fps": snappedf(_frames / _since, 0.1), "worst_ms": snappedf(_worst * 1000.0, 0.1), "slow_frames": _slow,
			"gpu": RenderingServer.get_video_adapter_name(),
			"memory_mb": int(OS.get_static_memory_usage() / 1048576),
			"video_mb": int(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED) / 1048576),
			"window": DisplayServer.window_get_size(),
		})
		_frames = 0
		_slow = 0
		_worst = 0.0
		_since = 0.0


## One line in today's event log (the launcher sends it later, if allowed). Names and numbers only: never what someone wrote.
func log_event(kind: String, fields := {}) -> void:
	var line := fields.duplicate()
	line["v"] = 1
	line["t"] = int(Time.get_unix_time_from_system() * 1000.0)
	line["kind"] = kind
	line["from"] = "window"
	line["app"] = version
	line["session"] = session
	line["install"] = _install
	var day := Time.get_datetime_string_from_system(true).substr(0, 10).replace("-", "")
	DirAccess.make_dir_recursive_absolute(data.path_join("logs"))
	var path := data.path_join("logs").path_join("events-%s.jsonl" % day)
	var file := FileAccess.open(path, FileAccess.READ_WRITE if FileAccess.file_exists(path) else FileAccess.WRITE)
	if file:
		file.seek_end()
		file.store_line(JSON.stringify(line))


func action(name: String) -> void:
	log_event("action", {"name": name})


func _settings() -> Dictionary:
	var kept: Variant = JSON.parse_string(FileAccess.get_file_as_string(data.path_join("settings.json"))) if FileAccess.file_exists(data.path_join("settings.json")) else null
	return kept if kept is Dictionary else {}


func sending() -> bool:
	return _settings().get("send_logs", false) == true


func set_sending(yes: bool) -> void:
	OS.execute(launcher, ["--consent", "yes" if yes else "no"])


func _ask() -> void:
	var ask := ConfirmationDialog.new()
	ask.title = "Help make Command Engine Studio better"
	ask.dialog_text = "May the studio send anonymous logs to its makers?\n\nThey hold how fast it runs, crashes and errors, and which tools and buttons are used.\nNever what you write, your games or your files. You can change this at any time."
	ask.ok_button_text = "Send logs"
	ask.cancel_button_text = "Don't send"
	ask.dialog_autowrap = true
	ask.min_size = Vector2i(520, 0)
	add_child(ask)
	ask.confirmed.connect(func() -> void: set_sending(true))
	ask.canceled.connect(func() -> void: set_sending(false))
	ask.popup_centered()


## Off the main thread: is there a newer studio? If so it is downloaded now and used at the next start.
func _check() -> void:
	var out := []
	if OS.execute(launcher, ["--download-update"], out) != 0 or out.is_empty():
		return
	var told: Variant = JSON.parse_string(out[0])
	if told is Dictionary and told.get("ready", false):
		update_ready.emit.call_deferred(str(told.get("latest", "")))


func restart() -> void:
	log_event("action", {"name": "restart_for_update"})
	OS.create_process(launcher, [])
	get_tree().quit()


## Send report: what the person wrote, and the recent logs. Answers with what happened, in words.
func send_report(note: String) -> String:
	var out := []
	OS.execute(launcher, ["--send-report", note], out)
	var told: Variant = JSON.parse_string(out[0]) if out.size() > 0 else null
	if told is Dictionary and told.get("sent", false):
		return "Sent. Thank you."
	if told is Dictionary and told.has("saved"):
		return "Saved as " + str(told["saved"]) + ": send this file to the studio's makers."
	return "Could not send: " + (str(told.get("error", "")) if told is Dictionary else "no answer")
