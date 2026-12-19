extends SceneTree
## XP-0: the Godot binding's step on a SimpleAI-against-SimpleAI real start
## (Angel Crossing, every BAR gadget), frame by frame. Prints per-frame times of
## BarSimNative.step(1) (the binding alone) and the final state hash.
##   godot --headless --path godot --script /abs/binding_bench.gd -- --frames 30000 --seed 2 --out /abs/frames.txt [--threads N]

const Adapter = preload("res://sim_native/native_sim_adapter_v1.gd")
const MatchOptions = preload("res://sim_native/native_match_options_v1.gd")

func _init() -> void:
	_run.call_deferred()

func _run() -> void:
	var args := OS.get_cmdline_user_args()
	var frames := 30000
	var seed := 2
	var out := ""
	var threads := 1
	var i := 0
	while i < args.size():
		match args[i]:
			"--frames": frames = int(args[i + 1]); i += 1
			"--seed": seed = int(args[i + 1]); i += 1
			"--out": out = args[i + 1]; i += 1
			"--threads": threads = int(args[i + 1]); i += 1
		i += 1
	var repo := ProjectSettings.globalize_path("res://").path_join("..").simplify_path()
	var data_dir := repo.path_join("sim/data.nosync")
	var map_dir := data_dir.path_join("maps/angel_crossing_1_4")
	var spec := {
		"defs_path": data_dir.path_join("defs.json"), "heights_path": map_dir.path_join("heights.f32"),
		"feature_defs_path": data_dir.path_join("feature_defs.json"), "map_json_path": map_dir.path_join("map.json"),
		"scripts_dir": data_dir, "mapx": 1024, "mapy": 1024, "local_team_id": 0, "lua": "all", "seed": seed,
		"units": [{"def": "corcom", "team": 0, "x": 1500, "z": 1500, "heading": 0}, {"def": "armcom", "team": 1, "x": 6692, "z": 6692, "heading": 0}],
		"ai_teams": {0: "SimpleAI", 1: "SimpleAI"},
	}
	var built: Dictionary = MatchOptions.build(spec)
	if not built.get("ok", false):
		print("XP0_BINDING_FAIL options ", built.get("error", ""))
		quit(1); return
	var options: Dictionary = built["options"]
	print("XP0_BINDING notices ", options.get("notices", []))
	var adapter = Adapter.new()
	adapter.realtime = false
	root.add_child(adapter)
	var opened: Dictionary = adapter.open_session_with_options(options)
	if not opened.get("ok", false):
		print("XP0_BINDING_FAIL session ", opened.get("error", ""))
		quit(1); return
	var sim = adapter._sim
	if threads > 1 and sim.has_method("set_threads"):
		sim.set_threads(threads)
	var f := FileAccess.open(out, FileAccess.WRITE) if out != "" else null
	var total := 0
	var t_all := Time.get_ticks_usec()
	for n in range(frames):
		var t0 := Time.get_ticks_usec()
		sim.step(1)
		var dt := Time.get_ticks_usec() - t0
		total += dt
		if f != null:
			f.store_line("%d %d" % [n, dt])
		if n % 3000 == 0:
			sim.take_unit_events()
	var wall := Time.get_ticks_usec() - t_all
	if f != null:
		f.close()
	print("XP0_BINDING frames=%d step_ms_total=%.1f ms_per_frame=%.4f loop_wall_ms=%.1f units=%d hash=%s lua=%s" % [frames, total / 1000.0, total / 1000.0 / frames, wall / 1000.0, (sim.units() as Array).size(), String(sim.state_hash()), str(opened.get("lua", false))])
	adapter.close_session("xp0_done")
	adapter.free()
	quit(0)
