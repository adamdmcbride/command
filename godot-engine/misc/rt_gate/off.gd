extends "gate.gd"
## With every newer ray-traced setting off, the picture must be the older engine's to the byte. Prints a hash a picture,
## "RT_OFF <what> <hash>"; run it with both engines and compare the lines:
##   godot --path misc/rt_gate -s off.gd
## "plant" in the arguments turns one of the new settings on: the hashes must then differ.

const OFF := ["rendering/raytracing/water_reflection", "rendering/raytracing/water_refraction", "rendering/raytracing/water_caustics", "rendering/raytracing/glass_refraction",
		"rendering/raytracing/thin_transmission", "rendering/raytracing/volume_shadows_traced"]


func _run() -> void:
	RenderingServer.render_loop_enabled = false
	_scene()
	_more()
	_still()
	for s: String in OFF:
		if ProjectSettings.has_setting(s):
			ProjectSettings.set_setting(s, false)
	if "plant" in OS.get_cmdline_user_args():
		ProjectSettings.set_setting("rendering/raytracing/thin_transmission", true)
	await _wait(120)                            # (the pipelines are made meanwhile)
	var shot := 0
	var drawn := 120                            # (by hand, which get_frames_drawn() does not count)
	for what: String in ["maps", "hard", "soft", "denoised", "lamps", "lamp_maps", "lamp_rays"]:
		ProjectSettings.set_setting(SUN + "ray_traced", what != "maps")
		ProjectSettings.set_setting(SUN + "ray_traced_soft", what != "hard")
		ProjectSettings.set_setting(SUN + "ray_traced_denoiser", what == "denoised")
		for lamp in lamps:
			lamp.visible = what.begins_with("lamp")
			lamp.shadow_enabled = what == "lamp_maps"
		ProjectSettings.set_setting(POINT + "ray_traced_local", what == "lamp_rays")
		ProjectSettings.set_setting(POINT + "ray_traced_local_rays", 1)
		# (the noise goes by the frame's number, and a start draws a frame more or less: each picture at a number of its own)
		shot += 1
		await _wait(480 + 128 * shot - Engine.get_frames_drawn() - drawn)
		drawn = 480 + 128 * shot - Engine.get_frames_drawn()
		var image := await _shot(0)
		var hash := HashingContext.new()
		hash.start(HashingContext.HASH_SHA256)
		hash.update(image.get_data())
		print("RT_OFF %s %s" % [what, hash.finish().hex_encode().left(20)])
	quit(0)


## What the newer passes look at: a leaf with a hole that light comes through, a surface with a shadow mesh of its own,
## a glass pane, a crowd, and the game's globals for water.
func _more() -> void:
	var holed := Image.create(32, 32, false, Image.FORMAT_RGBA8)
	holed.fill(Color.WHITE)
	holed.fill_rect(Rect2i(0, 0, 16, 32), Color(1, 1, 1, 0))
	var leaf := StandardMaterial3D.new()
	leaf.albedo_texture = ImageTexture.create_from_image(holed)
	leaf.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR
	leaf.cull_mode = BaseMaterial3D.CULL_DISABLED
	leaf.backlight_enabled = true
	leaf.backlight = Color(0.9, 0.5, 0.2)
	var card := PlaneMesh.new()
	card.size = Vector2(60, 60)
	card.material = leaf
	_put(card, Vector3(-60, 50, 120))
	var big := BoxMesh.new()
	big.size = Vector3(30, 30, 30)
	var small := BoxMesh.new()
	small.size = Vector3(10, 30, 10)
	var body := ArrayMesh.new()
	body.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, big.get_mesh_arrays())
	var shade := ArrayMesh.new()
	shade.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, small.get_mesh_arrays())
	body.shadow_mesh = shade
	_put(body, Vector3(90, 40, 110))
	var glass := StandardMaterial3D.new()
	glass.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	glass.albedo_color = Color(0.4, 0.7, 1.0, 0.4)
	glass.refraction_enabled = true
	var pane := BoxMesh.new()
	pane.size = Vector3(50, 50, 4)
	pane.material = glass
	_put(pane, Vector3(-130, 30, 130))
	var crowd := MultiMesh.new()
	crowd.transform_format = MultiMesh.TRANSFORM_3D
	crowd.mesh = small
	crowd.instance_count = 60
	for i in 60:
		crowd.set_instance_transform(i, Transform3D(Basis.from_scale(Vector3.ONE * (0.0 if i % 7 == 0 else 1.0)), Vector3(i % 10 * 22 - 100, 15, 150 + i / 10 * 22)))
	var many := MultiMeshInstance3D.new()
	many.multimesh = crowd
	world.add_child(many)
	RenderingServer.global_shader_parameter_add(&"rt_water", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(4, 0, 9.8, 1))
	RenderingServer.global_shader_parameter_add(&"rt_water_over", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(1, 0.2, 0.8, 20))


func _put(mesh: Mesh, at: Vector3) -> void:
	var node := MeshInstance3D.new()
	node.mesh = mesh
	node.position = at
	world.add_child(node)
