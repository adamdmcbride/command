extends SceneTree
const Capture := preload("res://settled_frame.gd")
const InputAsset := preload("res://material_input.gd")

func _initialize() -> void:
	# The foliage shader reads TIME. Compare materials at one wind phase.
	Engine.time_scale = 0.0
	if DisplayServer.get_name() != "headless":
		print("DEVICE ", JSON.stringify({"driver":RenderingServer.get_current_rendering_driver_name(),
			"renderer":RenderingServer.get_current_rendering_method(), "adapter":RenderingServer.get_video_adapter_name()}))
	var asset: Dictionary = JSON.parse_string(FileAccess.get_file_as_string("res://fir.json"))
	var doc := GLTFDocument.new()
	var state := GLTFState.new()
	if doc.append_from_buffer(InputAsset.read_checked(asset.mesh, asset.mesh_sha256), "res://", state) != OK:
		quit(2)
		return
	var scene := doc.generate_scene(state)
	var meshes := scene.find_children("*","MeshInstance3D",true,false)
	if scene is MeshInstance3D:
		meshes.append(scene)
	if meshes.size() != 1:
		scene.free()
		quit(3)
		return
	root.add_child(scene)
	var camera := Camera3D.new()
	root.add_child(camera)
	var view := int(OS.get_environment("FIR_VIEW"))
	if view < 0 or view > 3:
		quit(4)
		return
	var yaw := view * PI / 3.0
	camera.position = Vector3(0,76,[205,380,780,1200][view]).rotated(Vector3.UP,yaw)
	camera.rotation.y = yaw
	camera.fov = 48
	var light := DirectionalLight3D.new()
	root.add_child(light)
	light.rotation_degrees = Vector3(-35,-20,0)
	RenderingServer.set_default_clear_color(Color(0.70,0.81,0.94))
	var ok := await test(asset, meshes[0])
	scene.queue_free()
	if ok:
		print("VERIFY_PASS")
	quit(0 if ok else 1)

func test(asset: Dictionary, mesh: MeshInstance3D) -> bool:
	var mat := mesh.mesh.surface_get_material(0) as BaseMaterial3D
	var game_loader := "res://bridge/client/command_engine_world_assets_v1.gd"
	var loader = load(game_loader) if FileAccess.file_exists(game_loader) else null
	if FileAccess.file_exists(game_loader) and loader == null:
		return false
	var foliage: ShaderMaterial
	var available := ["rgba8"]
	# Probe the real decoder in this test. Production callers supply device facts.
	var probe := Image.new()
	var source := InputAsset.read_checked("res://fir.ktx2",asset.variants[0].sha256,int(asset.variants[0].source_bytes))
	var limit := Limits.axis(RenderingServer.get_rendering_device(),4096)
	if not Limits.uastc(source,asset.variants[0],limit):
		return false
	if probe.load_ktx_from_buffer(source) == OK and probe.is_compressed() and probe.get_data_size() == 699088:
		available.append_array(["ktx2_uastc","rgba_block_4x4"])
	var facts := {"requested":"fir.full","max_axis":4096,"budget_bytes":699088,"available":available}
	for item in [["near",699088,"fir.full"],["budget",174764,"fir.base"],["restore",699088,"fir.full"],["hash",699088,"fir.base"],["unsupported",699088,"fir.base"],["refuse",1,""]]:
		var input := asset.duplicate(true)
		var request := facts.duplicate(true)
		request.budget_bytes = item[1]
		if item[0] == "hash":
			input.variants[0].sha256 = "0".repeat(64)
		if item[0] == "unsupported":
			request.available = ["rgba8"]
		var previous := mat.albedo_texture
		var result := InputAsset.apply(input,request,mat)
		result.case = item[0]
		print("RESULT ",JSON.stringify(result))
		if item[2] == "":
			if result.has("binding") or mat.albedo_texture != previous or result.get("decision",{}).get("ok",true):
				return false
			continue
		if result.get("binding",{}).get("variant") != item[2] or not result.binding.bound or result.binding.bytes != result.decision.resident_bytes:
			return false
		if item[0] == "hash" and result.failed != ["fir.full"]:
			return false
		if loader != null:
			if foliage == null:
				foliage = loader.foliage_material(mat, mesh.transform * mesh.mesh.get_aabb(), mesh.basis)
			else:
				foliage.set_shader_parameter("leaves", mat.albedo_texture)
				foliage.set_shader_parameter("rt_alpha_cut_texture", mat.albedo_texture)
			if foliage == null or foliage.get_shader_parameter("leaves") != mat.albedo_texture or foliage.get_shader_parameter("rt_alpha_cut_texture") != mat.albedo_texture:
				return false
			mesh.set_surface_override_material(0,foliage)
			print("GAME ",item[0]," ",foliage.shader.resource_path)
		if DisplayServer.get_name() != "headless":
			var frame := await Capture.capture(root, item[0])
			if frame == null or frame.get_size() != Vector2i(1920, 1080):
				return false
			if frame.save_png(OS.get_environment("FIR_OUTPUT")+"-"+item[0]+".png") != OK:
				return false
	if not limits_test(asset,mat):
		return false
	var old := mat.albedo_texture
	for key in ["width","sha256","resident_bytes"]:
		var bad := asset.duplicate(true)
		bad.variants[0][key] = "wrong" if key == "sha256" else 4097
		if not InputAsset.bind_selected(bad,"fir.full",mat).is_empty():
			return false
	return InputAsset.bind_selected(asset,"unknown",mat).is_empty() and mat.albedo_texture == old

const Limits := preload("res://texture_limits.gd")
const Graph := preload("res://foundation/render_graph_v1.gd")

func limits_test(asset: Dictionary, mat: BaseMaterial3D) -> bool:
	var size := Vector2i(64,4096)
	if not Limits.region(size,Vector2i(0,4094),Vector2i(64,2),4096):
		return false
	if Limits.region(size,Vector2i(0,4095),Vector2i(64,2),4096):
		return false
	var trial := asset.duplicate(true)
	var stream: Dictionary = trial.variants[0]
	stream.merge(trial.variants[1],true)
	stream.id = "fir.stream"
	stream.fallback = "fir.base"
	stream.requires = ["gstf_raw"]
	stream.path = "res://fir.stex"
	stream.source_bytes = FileAccess.get_size(stream.path)
	stream.sha256 = FileAccess.get_sha256(stream.path)
	var bytes := FileAccess.get_file_as_bytes(stream.path)
	if not Limits.raw_stream(bytes,stream,4096):
		return false
	for at in [8,12,16,20,24,28,32,96,100]:
		var bad := bytes.duplicate()
		bad.encode_u32(at,4 if at == 100 else 8192)
		if Limits.raw_stream(bad,stream,4096):
			return false
	var facts := {"requested":"fir.stream","available":["rgba8","gstf_raw"],"budget_bytes":174764,"max_axis":4096}
	var result := InputAsset.apply(trial,facts,mat)
	if result.get("binding",{}).get("variant") != "fir.stream":
		return false
	stream.width = 8192
	var fallback := InputAsset.apply(trial,facts,mat)
	if fallback.get("binding",{}).get("variant") != "fir.base" or fallback.decision.rejected[0].reason != "axis_limit":
		return false
	var ktx := FileAccess.get_file_as_bytes("res://fir.ktx2")
	if not Limits.uastc(ktx,asset.variants[0],4096):
		return false
	for at in [20,24,28,32,36,40,80,88,96]:
		var bad := ktx.duplicate()
		bad.encode_u32(at,4294967295)
		if Limits.uastc(bad,asset.variants[0],4096):
			return false
	if DisplayServer.get_name() != "headless":
		var rd := RenderingServer.create_local_rendering_device()
		if rd == null:
			return false
		var choice := Graph.choose_asset(trial,facts)
		var pixels := InputAsset.read_checked(choice.variant.path,choice.variant.sha256)
		if Limits.create_rgba8(rd,stream,pixels,4096).is_valid() or Limits.create_rgba8(rd,choice.variant,pixels,128).is_valid():
			return false
		var rid := Limits.create_rgba8(rd,choice.variant,pixels,4096)
		if not rid.is_valid():
			return false
		var readback := rd.texture_get_data(rid,0)
		rd.free_rid(rid)
		rd.free()
		if readback != pixels:
			return false
		print("DEVICE_PASS ",readback.size())
	print("LIMITS_PASS ",result.decision.selected," -> ",fallback.decision.selected)
	return true
