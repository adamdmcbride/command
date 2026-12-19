extends SceneTree

const Route = preload("route.gd")


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() != 1 or args[0] not in ["metal", "vulkan"]:
		quit(2)
		return
	var patch := ColorRect.new()
	patch.color = Color.GREEN
	patch.size = Vector2(64, 64)
	root.add_child(patch)
	await RenderingServer.frame_post_draw
	var picture := root.get_texture().get_image()
	if picture == null or picture.is_empty() or picture.get_pixel(32, 32).g < 0.9:
		push_error("Missing green marker")
		quit(3)
		return
	var record := Route.sample(args[0])
	record.marker_readback = true
	print("COMMAND_ROUTE ", JSON.stringify(record))
	quit(1 if record.verdict == "direct_native" else 2)
