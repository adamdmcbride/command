extends SceneTree
## The engine gate of MetalRayTracing inside the frame: a kernel written in Metal's own language draws into the frame's
## colour from a CompositorEffect, through intersection functions (a ball in a box) and curves (a hair), on a structure
## moved that same frame. Each picture is read back: the thing must stand where that frame put it, not the one before.
##   godot --path misc/rt_frame_gate -s gate.gd -- [plant=move|bytes] [out=<folder>]
## plant: leaves out the move, or the frame's small buffer; the gate must then fail.

const Effect := preload("effect.gd")
const W := 640
var plant := ""
var out := ""
var failed := 0


func _initialize() -> void:
	_run.call_deferred()


func _say(what: String, ok: bool, detail: String) -> void:
	print("RT_GATE frame_%s %s %s" % [what, "PASS" if ok else "FAIL", detail])
	failed += 0 if ok else 1


func _run() -> void:
	RenderingServer.render_loop_enabled = false
	for a in OS.get_cmdline_user_args():
		if a.begins_with("plant="):
			plant = a.substr(6)
		elif a.begins_with("out="):
			out = a.substr(4)
	if not ClassDB.class_exists("MetalRayTracing") or RenderingServer.get_rendering_device() == null or not ClassDB.instantiate("MetalRayTracing").is_available():
		print("RT_GATE frame SKIP no Metal rays here")
		quit(0)
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	var effect := Effect.new()
	effect.plant = plant
	var compositor := Compositor.new()
	compositor.compositor_effects = [effect]
	camera.compositor = compositor
	for i in 6:
		await _draw()
	if effect.error != "":
		_say("ready", false, effect.error)
	for shape in ["ball", "hair"]:
		effect.shape = shape
		await _draw()
		var worst := 0.0
		var seen := 0
		var us := 0.0
		for i in 24:
			effect.at = -1.2 + 2.4 * float((i * 7) % 24) / 23.0 # (jumps about, so last frame's place is wrong)
			await _draw()
			us = maxf(us, effect.usec if i > 2 else 0.0)
			var middle := _middle(i, shape)
			if middle >= 0.0:
				seen += 1
				worst = maxf(worst, absf(middle - (effect.at / 3.2 + 0.5) * W))
		_say(shape, seen == 24 and worst < 4.0, "seen %d of 24, at worst %.1f px off its place, %.0f us of the processor's at most %s" % [seen, worst, us, effect.error])
	print("RT_GATE frame_result %s" % ("PASS" if failed == 0 else "FAIL"))
	quit(1 if failed else 0)


func _draw() -> void:
	RenderingServer.force_draw(false)
	await process_frame


func _middle(i: int, shape: String) -> float:
	var image := root.get_texture().get_image()
	if out != "" and i == 5:
		DirAccess.make_dir_recursive_absolute(out)
		image.save_png(out.path_join("frame_%s.png" % shape))
	var sum := 0.0
	var n := 0
	for y in range(0, image.get_height(), 6):
		for x in image.get_width():
			var c := image.get_pixel(x, y)
			if c.r > 0.6 and c.g < 0.2:
				sum += x
				n += 1
	return sum / n * W / image.get_width() if n > 3 else -1.0
