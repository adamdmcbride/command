extends SceneTree
## Upscale-next copy of godot/foundation/render_tests/upscale_cost_v1.gd (claude/upscale-temporal
## 704315111) for the Pi 5 FSR 2 run. Changes: the SubViewport is shown in the window (owner rule
## R-0684: runs show on the machine's own screen) with the mode written over it. The timing is
## the SubViewport's GPU time, as before; drawing it into the window is not in it. Whether Godot
## fell back from Forward+ to Mobile (no FSR 2 there) is read from its log by the job script.
##
## R-0670: what Godot's own upscalers cost on this machine, 1280 x 720 into 1920 x 1080: the scene
## of upscale_views_v1.gd drawn into a 1920 x 1080 SubViewport (so the window's size and the
## desktop's scale do not matter), GPU time of the viewport, median of `--frames` frames, for
## native 1080p, native 720p, and 0.667 with bilinear (in the tone-curve pass), FSR 1 and FSR 2.
## The upscaler's own cost is its time less bilinear's at the same scale. Needs a display.
##   Godot --path godot --script res://foundation/render_tests/upscale_cost_v1.gd -- [--frames 120] [--modes native,bilinear,fsr,fsr2,native720] [--plain]
## `--plain`: no sun shadows and plain materials (Haswell's HasVK cannot encode the jumps of Godot's
## shadowed scene shader, "Shader too large to encode its jumps"); the upscalers' cost does not change.
## Each line is also written to user://upscale_cost.txt, as a crash loses what was printed.

var _camera: Camera3D
var _units: MultiMesh
var _plain := false
var _log: FileAccess


func _say(line: String) -> void:
	print(line)
	if _log == null:
		_log = FileAccess.open("user://upscale_cost.txt", FileAccess.WRITE)
	_log.store_line(line)
	_log.flush()


func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	if DisplayServer.get_name() == "headless":
		print("UPSCALE_COST_SKIPPED no display")
		quit()
		return
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	OS.low_processor_usage_mode = false
	Engine.max_fps = 30                # (GPU time per frame does not need more; a small machine stays cooler)
	var frames := 120
	var modes := PackedStringArray(["native", "bilinear", "fsr", "fsr2", "native720"])
	var args := OS.get_cmdline_user_args()
	for index in range(0, args.size() - 1, 2):
		match args[index]:
			"--frames": frames = int(args[index + 1])
			"--modes": modes = args[index + 1].split(",")
	_plain = "--plain" in args
	var port := SubViewport.new()
	port.size = Vector2i(1920, 1080)
	port.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(port)
	_make(port)
	# what is drawn, on the screen: the viewport's picture over the whole window, the mode on it
	var shown := TextureRect.new()
	shown.texture = port.get_texture()
	shown.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	shown.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	shown.set_anchors_preset(Control.PRESET_FULL_RECT)
	root.add_child(shown)
	var title := Label.new()
	title.position = Vector2(16, 12)
	title.add_theme_font_size_override("font_size", 28)
	root.add_child(title)
	var rid := port.get_viewport_rid()
	RenderingServer.viewport_set_measure_render_time(rid, true)
	_say("UPSCALE_COST device=%s driver=%s method=%s" % [RenderingServer.get_video_adapter_name(), RenderingServer.get_current_rendering_driver_name(), RenderingServer.get_current_rendering_method()])
	for mode in modes:
		title.text = "Command upscale test: %s (%s)" % [mode, RenderingServer.get_video_adapter_name()]
		port.size = Vector2i(1280, 720) if mode == "native720" else Vector2i(1920, 1080)
		port.scaling_3d_scale = 1.0 if mode.begins_with("native") else 0.6667
		port.scaling_3d_mode = {"fsr": Viewport.SCALING_3D_MODE_FSR, "fsr2": Viewport.SCALING_3D_MODE_FSR2}.get(mode, Viewport.SCALING_3D_MODE_BILINEAR)
		var times: Array = []
		for frame in frames + 30:
			_camera.position.x = sin(frame * 0.05) * 20.0     # (a slow pan: temporal ones do their real work)
			await process_frame
			if frame >= 30:
				times.append(RenderingServer.viewport_get_measured_render_time_gpu(rid))
		times.sort()
		_say("UPSCALE_COST %s gpu_ms=%.3f p10=%.3f p90=%.3f frames=%d" % [mode, times[times.size() / 2], times[times.size() / 10], times[times.size() * 9 / 10], times.size()])
	# what the window showed last (proof that the run was on the screen), next to upscale_cost.txt
	var picture := root.get_texture().get_image()
	if picture != null:
		picture.save_png("user://upscale_cost_window.png")
	_say("UPSCALE_COST_DONE")
	quit()


## upscale_views_v1.gd's scene, its camera at step 0, with its tone curve and glow.
func _make(port: SubViewport) -> void:
	var world := Node3D.new()
	port.add_child(world)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color(0.35, 0.5, 0.7)
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color(0.5, 0.5, 0.55)
	environment.tonemap_mode = Environment.TONE_MAPPER_AGX
	environment.glow_enabled = true
	var holder := WorldEnvironment.new()
	holder.environment = environment
	world.add_child(holder)
	var sun := DirectionalLight3D.new()
	sun.rotation = Vector3(-0.9, 0.6, 0)
	sun.shadow_enabled = not _plain
	world.add_child(sun)
	_camera = Camera3D.new()
	_camera.fov = 45.0
	_camera.near = 1.0
	_camera.far = 2000.0
	world.add_child(_camera)
	_camera.look_at_from_position(Vector3(0, 70, 120), Vector3(0, 0, 0))
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(800, 800)
	var shader := Shader.new()
	shader.code = "shader_type spatial;\nvarying vec3 p;\nvoid vertex() { p = VERTEX; }\nvoid fragment() { vec2 c = floor(p.xz / 4.0); float h = fract(sin(dot(c, vec2(12.9898, 78.233))) * 43758.5453); ALBEDO = mix(vec3(0.2, 0.3, 0.12), vec3(0.45, 0.4, 0.25), h); ROUGHNESS = 0.9; }\n"
	var material := ShaderMaterial.new()
	material.shader = shader
	if _plain:
		var flat := StandardMaterial3D.new()
		flat.albedo_texture = _checker()
		flat.uv1_scale = Vector3(100, 100, 1)
		flat.texture_filter = BaseMaterial3D.TEXTURE_FILTER_NEAREST_WITH_MIPMAPS
		plane.material = flat
	else:
		plane.material = material
	ground.mesh = plane
	world.add_child(ground)
	for index in 14:
		var pole := MeshInstance3D.new()
		var mesh := CylinderMesh.new()
		mesh.top_radius = 0.12
		mesh.bottom_radius = 0.12
		mesh.height = 26.0
		pole.mesh = mesh
		pole.position = Vector3(-90 + index * 14.0, 13.0, -30 + (index % 3) * 12.0)
		pole.rotation.z = 0.12 * (index % 5 - 2)
		world.add_child(pole)
	var box := BoxMesh.new()
	box.size = Vector3(5, 4, 7)
	var paint := StandardMaterial3D.new()
	paint.vertex_color_use_as_albedo = true
	paint.metallic = 0.3
	paint.roughness = 0.5
	box.material = paint
	_units = MultiMesh.new()
	_units.transform_format = MultiMesh.TRANSFORM_3D
	_units.use_colors = true
	_units.mesh = box
	_units.instance_count = 60
	var army := MultiMeshInstance3D.new()
	army.multimesh = _units
	army.custom_aabb = AABB(Vector3(-400, -10, -400), Vector3(800, 100, 800))
	world.add_child(army)
	for index in 60:
		var lane := index % 6
		_units.set_instance_transform(index, Transform3D(Basis(Vector3.UP, 0.4 * lane), Vector3(-110.0 + (index / 6) * 22.0, 2, -20.0 + lane * 14.0)))
		_units.set_instance_color(index, Color(0.8, 0.15, 0.1) if index % 2 == 0 else Color(0.1, 0.3, 0.85))


## The ground's look without a shader of our own: one cell of 4 m in each of the 8 x 8 texels.
func _checker() -> ImageTexture:
	var image := Image.create(8, 8, true, Image.FORMAT_RGBA8)
	for y in 8:
		for x in 8:
			var h := fposmod(sin(float(x) * 12.9898 + float(y) * 78.233) * 43758.5453, 1.0)
			image.set_pixel(x, y, Color(0.2, 0.3, 0.12).lerp(Color(0.45, 0.4, 0.25), h))
	image.generate_mipmaps()
	return ImageTexture.create_from_image(image)
