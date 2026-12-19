extends SceneTree
# Draws a fixed scene whose see-through things read the depth and the picture behind them. Saves a picture, prints
# frame and GPU times. With a second picture (OLD) also prints how far apart they are. -- OUT.png [OLD.png]
const SOFT := "shader_type spatial;\nrender_mode unshaded, cull_disabled, shadows_disabled;\nuniform sampler2D depth_tex : hint_depth_texture, filter_nearest, repeat_disable;\nvoid fragment() {\n\tfloat d = textureLod(depth_tex, SCREEN_UV, 0.0).r;\n\tvec4 p = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, d, 1.0);\n\tfloat gap = abs(VERTEX.z - p.z / p.w);\n\tALBEDO = vec3(0.2, 0.5, 0.9);\n\tALPHA = 0.35 * clamp(gap * 0.5, 0.0, 1.0);\n}\n"
const SEEN := "shader_type spatial;\nrender_mode unshaded, cull_disabled, shadows_disabled;\nuniform sampler2D seen : hint_screen_texture, filter_nearest, repeat_disable;\nvoid fragment() {\n\tALBEDO = 1.0 - textureLod(seen, SCREEN_UV, 0.0).rgb;\n}\n"

func _stats() -> Array:
	var o := []
	OS.execute("bash", ["-c", "cat /sys/class/drm/card*/device/gpu_stats"], o)
	var r := {"bin": [0.0, 0.0], "render": [0.0, 0.0]}
	for l in String(o[0]).split("\n"):
		var p := l.split("\t", false)
		if p.size() == 4 and p[0] != "queue" and float(p[3]) > 0.0:
			r[p[0]] = [float(p[2]), float(p[3]) / 1e6]
	return [r, Time.get_ticks_usec()]

func _quad(code: String, at: Vector3, size: Vector2, priority: int) -> MeshInstance3D:
	var s := Shader.new()
	s.code = code
	var m := ShaderMaterial.new()
	m.shader = s
	m.render_priority = priority
	var q := QuadMesh.new()
	q.size = size
	q.material = m
	var i := MeshInstance3D.new()
	i.mesh = q
	i.position = at
	return i

func _initialize() -> void:
	OS.low_processor_usage_mode = false
	Engine.max_fps = 0
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_EXCLUSIVE_FULLSCREEN)
	var args := OS.get_cmdline_user_args()
	var world := Node3D.new()
	root.add_child(world)
	var cam := Camera3D.new()
	cam.position = Vector3(0, 0, 10)
	world.add_child(cam)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-40, 30, 0)
	world.add_child(sun)
	for k in 60:
		var b := MeshInstance3D.new()
		var box := BoxMesh.new()
		box.size = Vector3(1, 1, 1) * (0.6 + 0.02 * k)
		var mat := StandardMaterial3D.new()
		mat.albedo_color = Color.from_hsv(k / 60.0, 0.7, 0.9)
		box.material = mat
		b.mesh = box
		b.position = Vector3(-9 + 2 * (k % 10), -5 + 2 * (k / 10), -4 - (k * 7 % 5))
		b.rotation_degrees = Vector3(k * 13, k * 29, 0)
		world.add_child(b)
	world.add_child(_quad(SEEN, Vector3(-4, 2, 0), Vector2(4, 3), -10))
	for k in 6:
		world.add_child(_quad(SOFT, Vector3(0, 0, -5.0 - 0.3 * k), Vector2(30, 16), k))
	for i in 120:
		await process_frame
	var a := _stats()
	for i in 200:
		await process_frame
	var b := _stats()
	await RenderingServer.frame_post_draw
	var im := root.get_texture().get_image()
	im.save_png(args[0])
	var line := "FETCH_PROBE %s frame_ms=%.2f bin_ms=%.2f render_ms=%.2f jobs=%.1f gpu=%s" % [args[0].get_file(), (b[1] - a[1]) / 2e5, (b[0].bin[1] - a[0].bin[1]) / 200, (b[0].render[1] - a[0].render[1]) / 200, (b[0].render[0] - a[0].render[0]) / 200, RenderingServer.get_video_adapter_api_version()]
	if args.size() > 1:
		var old := Image.load_from_file(args[1])
		im.convert(Image.FORMAT_RGB8)
		old.convert(Image.FORMAT_RGB8)
		var d := im.compute_image_metrics(old, false)
		line += " picture: max=%s mean=%.4f %s" % [d["max"], d["mean"], "SAME" if d["max"] <= 2 else "DIFFERENT"]
	print(line)
	quit()
