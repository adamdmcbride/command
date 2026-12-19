extends SceneTree

const Route = preload("route.gd")


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() != 1 or args[0] not in ["native", "fsr2"]:
		quit(2)
		return
	root.scaling_3d_mode = (Viewport.SCALING_3D_MODE_FSR2 if args[0] == "fsr2"
			else Viewport.SCALING_3D_MODE_METALFX_TEMPORAL)
	root.scaling_3d_scale = 0.5
	var camera := Camera3D.new()
	root.add_child(camera)
	var box := MeshInstance3D.new()
	box.mesh = BoxMesh.new()
	box.position.z = -2
	box.rotation.z = 0.3
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.albedo_color = Color.GREEN
	box.material_override = material
	root.add_child(box)
	for frame in 12:
		await RenderingServer.frame_post_draw
	var image := root.get_texture().get_image()
	if image == null or image.is_empty():
		quit(3)
		return
	var center := image.get_pixel(image.get_width() / 2, image.get_height() / 2)
	var corner := image.get_pixel(2, 2)
	if center.g < 0.8 or center.r > 0.2 or center.b > 0.2 or corner.g > 0.6:
		push_error("Missing 3D marker: %s / %s" % [center, corner])
		quit(3)
		return
	var rd := RenderingServer.get_rendering_device()
	var record := Route.sample("vulkan")
	record.job = "upscale"
	record.mode = args[0]
	record.marker_readback = true
	record.native_jobs = rd.call("native_jobs_get") if rd and rd.has_method("native_jobs_get") else null
	if image.save_png(OS.get_environment("ROUTE_PNG")) != OK:
		quit(4)
		return
	print("COMMAND_ROUTE ", JSON.stringify(record))
	quit(0 if record.backend == "vulkan" and rd else 1)
