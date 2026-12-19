extends SceneTree
# Draws each example with a feature and without it, from the same camera, and fails if the two do not differ enough.
#   engine --path . --script res://tests/pictures.gd -- crowd ground ... [out=FOLDER] [only=NAME] [sabotage]
# sabotage leaves every feature off, and every fault on: every check must then fail, which shows that the checks can.

var out := "res://out"
var failed := 0
var passed := 0


func _initialize() -> void:
	if RenderingServer.get_rendering_device() != null:
		print("WORLD_METHOD ", RenderingServer.get_current_rendering_method(), " ", RenderingServer.get_current_rendering_driver_name().to_lower())
	run.call_deferred()


func wait(n: int) -> void:
	for i in n:
		await process_frame


func shot(scene: Node) -> Image:
	await wait(6)
	for i in 600:
		if not scene.busy():
			break
		await process_frame
	RenderingServer.force_draw() # twice, as the fog's depths can be a frame old on Metal's mobile renderer; and
	RenderingServer.force_draw() # drawn even if another window covers this one
	var i := root.get_texture().get_image()
	i.convert(Image.FORMAT_RGB8)
	return i


# The share of pixels that differ by more than a little (12 of 255 in some channel).
func differ(a: Image, b: Image) -> float:
	var x := a.duplicate()
	var y := b.duplicate()
	x.resize(800, 450, Image.INTERPOLATE_BILINEAR)
	y.resize(800, 450, Image.INTERPOLATE_BILINEAR)
	var p: PackedByteArray = x.get_data()
	var q: PackedByteArray = y.get_data()
	var n := 0
	for i in range(0, p.size(), 3):
		if absi(p[i] - q[i]) > 12 or absi(p[i + 1] - q[i + 1]) > 12 or absi(p[i + 2] - q[i + 2]) > 12:
			n += 1
	return n / float(p.size() / 3)


func run() -> void:
	var sabotage := false
	var only := ""
	var names := []
	for a in OS.get_cmdline_user_args():
		if a.begins_with("out="):
			out = a.substr(4)
		elif a.begins_with("only="):
			only = a.substr(5)
		elif a == "sabotage":
			sabotage = true
		else:
			names.append(a)
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(out))
	for name in names:
		var scene: Node = load("res://examples/%s.tscn" % name).instantiate()
		root.add_child(scene)
		await wait(20)
		for c in scene.find_children("*", "", true, false):
			if "paused" in c:
				c.paused = true
		for check in scene.checks():
			if only != "" and not only in check[0]:
				continue
			scene.reset()
			scene.look(check[1], check[2])
			check[4].call()
			var without: Image = await shot(scene)
			if not sabotage:
				check[3].call()
			var with: Image = await shot(scene)
			var d: float = differ(with, without)
			var good: bool = d >= check[5]
			print("%s %s/%s: %.1f%% of the picture changed (at least %.1f%%)" % ["PASS" if good else "FAIL", name, check[0], d * 100, check[5] * 100])
			if good:
				passed += 1
			else:
				failed += 1
			if not sabotage:
				if with.save_png("%s/%s-%s.png" % [out, name, check[0]]) != OK:
					quit(2)
					return
				if without.save_png("%s/%s-%s-without.png" % [out, name, check[0]]) != OK:
					quit(2)
					return
		# what must not show: a measure of the picture, and the most it may be
		for check in scene.faults() if scene.has_method("faults") else []:
			if only != "" and not only in check[0]:
				continue
			scene.reset()
			scene.look(check[1], check[2])
			check[4 if sabotage else 3].call()
			var picture: Image = await shot(scene)
			var much: float = check[5].call(picture)
			var fine: bool = much <= check[6]
			print("%s %s/%s: %.2f shows (at most %.2f)" % ["PASS" if fine else "FAIL", name, check[0], much, check[6]])
			if fine:
				passed += 1
			else:
				failed += 1
			if picture.save_png("%s/%s-%s.png" % [out, name, check[0]]) != OK:
				quit(2)
				return
		scene.queue_free()
		await wait(5)
	print("PICTURES_%s %d passed, %d failed%s" % ["PASS" if failed == 0 and passed > 0 else "FAIL", passed, failed, " (sabotaged)" if sabotage else ""])
	quit(0 if failed == 0 else 1)
