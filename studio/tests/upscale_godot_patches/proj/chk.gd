extends SceneTree
# claude-upgp: FSR 1 at 0.67 with rendering/scaling_3d/fsr_half_precision both ways (flipped at run time), optional resize.
var frame := 0
var half_first := OS.get_environment("FSR_HALF") != "0"
var out := OS.get_environment("OUT")
var resize_at := int(OS.get_environment("RESIZE_AT")) if OS.get_environment("RESIZE_AT") != "" else 0
var quit_at := int(OS.get_environment("QUIT_AT")) if OS.get_environment("QUIT_AT") != "" else 300
var shots := {}

func _initialize() -> void:
	ProjectSettings.set_setting("rendering/scaling_3d/fsr_half_precision", half_first)
	var vp := get_root()
	vp.scaling_3d_mode = Viewport.SCALING_3D_MODE_FSR
	vp.scaling_3d_scale = 0.67
	var w := Node3D.new()
	vp.add_child(w)
	var cam := Camera3D.new(); cam.transform = Transform3D.IDENTITY.looking_at(Vector3(0, -2.5, -6)).translated(Vector3(0, 2.5, 6)); w.add_child(cam)
	var sun := DirectionalLight3D.new(); sun.rotation_degrees = Vector3(-50, 30, 0); sun.shadow_enabled = true; w.add_child(sun)
	var env := WorldEnvironment.new(); env.environment = Environment.new(); env.environment.background_mode = Environment.BG_COLOR
	env.environment.background_color = Color(0.25, 0.35, 0.5); env.environment.ambient_light_color = Color(0.4, 0.4, 0.45)
	env.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR; w.add_child(env)
	var img := Image.create(256, 256, false, Image.FORMAT_RGBA8)
	for y in 256:
		for x in 256:
			img.set_pixel(x, y, Color.WHITE if ((x >> 3) + (y >> 3)) % 2 == 0 else Color(0.1, 0.1, 0.1))
	var mat := StandardMaterial3D.new(); mat.albedo_texture = ImageTexture.create_from_image(img)
	var floor_mesh := MeshInstance3D.new(); floor_mesh.mesh = PlaneMesh.new(); floor_mesh.mesh.size = Vector2(12, 12)
	floor_mesh.material_override = mat; w.add_child(floor_mesh)
	for i in 5:
		var m := MeshInstance3D.new(); m.mesh = SphereMesh.new() if i % 2 else BoxMesh.new()
		m.position = Vector3(-3 + i * 1.5, 0.5, -i * 0.4); m.material_override = mat; w.add_child(m)
	var rd := RenderingServer.get_rendering_device()
	print("FSRCHK start half_first=%s half_supported=%s driver=%s adapter=%s method=%s" % [half_first,
		rd.has_feature(1) if rd else "no_rd", RenderingServer.get_current_rendering_driver_name(),
		RenderingServer.get_video_adapter_name(), RenderingServer.get_current_rendering_method()])

func shot(tag: String) -> void:
	var im := get_root().get_texture().get_image()
	shots[tag] = im
	var sum := 0.0
	for y in range(0, im.get_height(), 16):
		for x in range(0, im.get_width(), 16):
			sum += im.get_pixel(x, y).get_luminance()
	var mean := sum / ((im.get_height() / 16) * (im.get_width() / 16))
	im.save_png(out + "/" + tag + ".png")
	print("FSRCHK shot %s size=%dx%d mean_luma=%.3f half_setting=%s" % [tag, im.get_width(), im.get_height(), mean,
		ProjectSettings.get_setting("rendering/scaling_3d/fsr_half_precision")])

func _process(_d: float) -> bool:
	frame += 1
	if frame == 90:
		shot("half" if half_first else "full")
		ProjectSettings.set_setting("rendering/scaling_3d/fsr_half_precision", not half_first)
	elif frame == 180:
		shot("full" if half_first else "half")
		var m: Dictionary = shots["half"].compute_image_metrics(shots["full"], false)
		print("FSRCHK diff half_vs_full max=%s mean=%.4f rms=%.4f psnr=%.2f" % [m.max, m.mean, m.root_mean_squared, m.peak_snr])
	if resize_at and frame == resize_at:
		DisplayServer.window_set_size(Vector2i(1100, 650))
		print("FSRCHK resize to 1100x650 at frame %d" % frame)
	if resize_at and frame == resize_at + 40:
		DisplayServer.window_set_size(Vector2i(1280, 720))
		print("FSRCHK resize back at frame %d" % frame)
	if frame >= quit_at:
		print("FSRCHK done frames=%d" % frame)
		return true
	return false
