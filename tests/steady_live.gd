extends SceneTree
func _initialize() -> void:
	start.call_deferred()
func start() -> void:
	print("PROBE_DRIVER ",RenderingServer.get_current_rendering_driver_name()," drawing=",ClassDB.class_exists("CommandDrawing")," refresh=",DisplayServer.screen_get_refresh_rate())
	if not ClassDB.class_exists("CommandDrawing"):
		quit(4)
		return
	var camera := Camera3D.new()
	camera.position.z = 4
	root.add_child(camera)
	var shape := MeshInstance3D.new()
	shape.mesh = BoxMesh.new()
	root.add_child(shape)
	var sun := DirectionalLight3D.new()
	root.add_child(sun)
	var kind := OS.get_environment("CASE")
	Engine.max_fps = 30 if kind == "manual" else 0
	var before := Engine.max_fps
	var last := ""
	var violations := 0
	for n in range(245):
		await RenderingServer.frame_post_draw
		var info := str(Engine.max_fps," ",root.scaling_3d_scale," ",root.size)
		if n in [0, 164,244] or info!=last:
			print("PROBE ",kind," ",n," ",info)
			last=info
		if kind != "control" and Engine.max_fps != before:
			violations+=1
		if kind in ["pin","manual"] and root.scaling_3d_scale != 1.0:
			violations+=1
		if root.size.x * root.scaling_3d_scale < 1279.99 or root.size.y * root.scaling_3d_scale < 719.99:
			violations+=1
		if n==90:
			root.size=Vector2i(1280,720)
		elif n==145:
			root.size=Vector2i(1920,1080)
		# Force a repeatable late frame in this private timing regression.
		OS.delay_msec(36)
	print("PROBE_END ",kind," violations=",violations)
	quit(int(violations>0))
