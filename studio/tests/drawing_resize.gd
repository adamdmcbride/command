extends SceneTree
func _initialize() -> void:
	start.call_deferred()
var failed := false
func check(ok: bool, desc: String) -> void:
	print("CHECK ",desc," ",ok)
	if not ok:
		failed=true
		push_error(desc)
func start() -> void:
	var d = ClassDB.instantiate("CommandDrawing")
	check(not d.measure(root),"pinned root refuses calibration")
	d.settle(root)
	check(root.scaling_3d_scale == 1.0, "pinned root scale intact")
	var sub := SubViewport.new()
	sub.size = Vector2i(1920,1080)
	root.add_child(sub)
	sub.scaling_3d_scale = 0.75
	check(d.measure(sub), "separate viewport can calibrate")
	sub.size = Vector2i(1280,720)
	await process_frame
	check(not d.measure(sub) and sub.scaling_3d_scale==1.0,"resize discards timing and clamps restore")
	sub.size = Vector2i(1920,1080)
	await process_frame
	check(sub.scaling_3d_scale==0.75,"restore after resize")
	sub.scaling_3d_scale = 1.0
	sub.size = Vector2i(1600,900)
	await process_frame
	check(sub.scaling_3d_scale == 1.0,"external override retained")
	print("DRAW_END ",failed)
	quit(int(failed))
