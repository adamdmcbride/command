extends SceneTree
## The engine gate of traced baking (RT-BAKE): a room of plain shapes, no game's content. The lightmapper's rays are
## traced by the device's ray tracer ("ours") or by Godot's triangle grid ("godot"), and both bakes are held against a
## reference, a very long grid bake. Runs in a window, with an editor build:
##   godot --path misc/rt_bake_gate -s gate.gd -- [part...] [out=<folder>] [ref=<folder>] [off] [rays=N] [refrays=N]
## Parts: furnace (a closed glowing box, whose light is known by formula), ref (bakes the reference, kept in ref=),
## room (ours and Godot's against it, pictures), dense (the room with many triangles: times). `off` gives our bakes
## the setting off: the gate must then fail. One line a part, "RT_BAKE <part> PASS|FAIL ..."; exit code 1 if any failed.

const PERF := "rendering/lightmapping/bake_performance/"
const QUALITY := "rendering/lightmapping/bake_quality/"

var world: Node3D
var gi: LightmapGI
var eye: Camera3D
var out := "user://"
var ref := "user://"
var off := false
var rays := 512
var ref_rays := 4096
var failed := 0
var dense := false
var oidn := ""


func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	var wanted: Array = []
	for a in OS.get_cmdline_user_args():
		if a.begins_with("out="):
			out = a.substr(4)
		elif a.begins_with("ref="):
			ref = a.substr(4)
		elif a.begins_with("rays="):
			rays = int(a.substr(5))
		elif a.begins_with("refrays="):
			ref_rays = int(a.substr(8))
		elif a.begins_with("oidn="):
			oidn = a.substr(5)
		elif a == "off":
			off = true
		else:
			wanted.append(a)
	if wanted.is_empty():
		wanted = ["furnace", "ref", "room", "dense"]
	DirAccess.make_dir_recursive_absolute(out)
	DirAccess.make_dir_recursive_absolute(ref)
	if not ClassDB.class_has_method("LightmapGI", "bake"):
		print("RT_BAKE FAIL this engine cannot bake from a script")
		quit(1)
		return
	print("RT_BAKE device %s" % RenderingServer.get_video_adapter_name())
	for part in wanted:
		if world != null:
			world.free()
		match part:
			"furnace": await _furnace()
			"ref": await _reference(false)
			"room": await _room(false)
			"denoise": await _denoise()
			"refdense": await _reference(true)
			"dense": await _room(true)
			_: _result(part, false, "unknown")
	quit(1 if failed > 0 else 0)


func _result(part: String, ok: bool, what: String) -> void:
	if not ok:
		failed += 1
	print("RT_BAKE %s %s %s" % [part, "PASS" if ok else "FAIL", what])


## A new material can be baked once it has been drawn.
func _drawn() -> void:
	for _i in 4:
		await process_frame


func _add(node: Node, at := Vector3.ZERO) -> Node:
	if node is Node3D:
		node.position = at
	world.add_child(node)
	node.owner = world
	return node


func _mat(color: Color, glow := Color.BLACK) -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.albedo_color = color
	m.roughness = 1.0
	m.metallic_specular = 0.0
	if glow != Color.BLACK:
		m.emission_enabled = true
		m.emission = glow
	return m


func _shape(mesh: PrimitiveMesh, at: Vector3, color: Color, glow := Color.BLACK) -> MeshInstance3D:
	mesh.add_uv2 = true
	mesh.material = _mat(color, glow)
	var node := MeshInstance3D.new()
	node.mesh = mesh
	_add(node, at)
	return node


func _box(at: Vector3, size: Vector3, color := Color(0.75, 0.75, 0.75), glow := Color.BLACK) -> MeshInstance3D:
	var mesh := BoxMesh.new()
	mesh.size = size
	return _shape(mesh, at, color, glow)


func _new_world() -> void:
	world = Node3D.new()
	root.add_child(world)
	gi = LightmapGI.new()
	gi.use_denoiser = false
	gi.quality = LightmapGI.BAKE_QUALITY_HIGH
	gi.max_texture_size = 4096
	gi.texel_scale = 6.0
	_add(gi)


func _furnace_world() -> void:
	_new_world()
	gi.bounces = 4
	gi.environment_mode = LightmapGI.ENVIRONMENT_MODE_DISABLED
	var mesh := BoxMesh.new()
	mesh.size = Vector3(6, 6, 6)
	mesh.flip_faces = true
	_shape(mesh, Vector3.ZERO, Color(0.5, 0.5, 0.5).linear_to_srgb(), Color.WHITE)


## Two rooms joined by a doorway, sun through a window, a lamp, a glowing panel, coloured walls, round things.
func _room_world(many: bool) -> void:
	dense = many
	_new_world()
	gi.bounces = 4
	gi.generate_probes_subdiv = LightmapGI.GENERATE_PROBES_SUBDIV_8
	gi.environment_mode = LightmapGI.ENVIRONMENT_MODE_CUSTOM_COLOR
	gi.environment_custom_color = Color(0.5, 0.65, 0.9)
	gi.environment_custom_energy = 0.6
	var grey := Color(0.8, 0.8, 0.78)
	# (No two faces share a plane: what a ray meets there first is a matter of rounding.)
	_box(Vector3(0, -0.1, 0), Vector3(12.6, 0.2, 8.6))                                  # floor
	_box(Vector3(0, 3.6, 0), Vector3(12.6, 0.2, 8.6), grey)                             # ceiling
	_box(Vector3(-6.1, 1.75, 0), Vector3(0.2, 3.6, 8.3), Color(0.85, 0.25, 0.2))        # red wall
	_box(Vector3(6.1, 1.75, 0), Vector3(0.2, 3.6, 8.3), Color(0.25, 0.7, 0.3))          # green wall
	_box(Vector3(0, 1.75, -4.1), Vector3(12.3, 3.6, 0.2), grey)                         # back wall
	_box(Vector3(-4.6, 1.75, 4.1), Vector3(3.1, 3.6, 0.2), grey)                        # front wall, with a window
	_box(Vector3(3.6, 1.75, 4.1), Vector3(5.1, 3.6, 0.2), grey)
	_box(Vector3(-1, 0.375, 4.1), Vector3(4.2, 0.85, 0.18), grey)
	_box(Vector3(-1, 3.23, 4.1), Vector3(4.2, 0.66, 0.18), grey)
	_box(Vector3(2, 1.75, -2.6), Vector3(0.2, 3.6, 3.0), grey)                          # dividing wall, with a doorway
	_box(Vector3(2, 1.75, 2.75), Vector3(0.2, 3.6, 2.6), grey)
	_box(Vector3(2, 3.03, 0.15), Vector3(0.18, 1.06, 2.7), grey)
	_box(Vector3(-3.5, 0.48, -2), Vector3(1.6, 1.0, 1.6), Color(0.6, 0.55, 0.45))
	_box(Vector3(-0.5, 0.33, 1), Vector3(1.8, 0.7, 1.0), Color(0.45, 0.35, 0.28))
	_box(Vector3(4.8, 1.8, -3.9), Vector3(1.2, 0.8, 0.1), Color(0.1, 0.1, 0.1), Color(1.0, 0.55, 0.2) * 1.0)
	var segments := 160 if many else 24
	for i in (14 if many else 5):
		var ball := SphereMesh.new()
		var r := 0.35 + 0.08 * (i % 3)
		ball.radius = r
		ball.height = 2 * r
		ball.radial_segments = segments
		ball.rings = segments / 2
		_shape(ball, Vector3(-4.8 + 0.8 * (i % 7) + (2.4 if i % 7 > 4 else 0.0), r, 2.4 - 1.9 * (i % 3)), Color.from_hsv(0.09 * i, 0.35, 0.8))
	var ring := TorusMesh.new()
	ring.inner_radius = 0.3
	ring.outer_radius = 0.7
	ring.rings = 160 if many else 32
	ring.ring_segments = 80 if many else 16
	_shape(ring, Vector3(-3.5, 1.2, -2), Color(0.8, 0.7, 0.3))
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-38, 28, 0)
	sun.light_energy = 2.5
	sun.light_angular_distance = 0.5
	sun.shadow_enabled = true
	sun.light_bake_mode = Light3D.BAKE_STATIC
	_add(sun)
	var lamp := OmniLight3D.new()
	lamp.omni_range = 9
	lamp.light_energy = 1.2
	lamp.light_size = 0.15
	lamp.light_color = Color(1, 0.8, 0.6)
	lamp.shadow_enabled = true
	lamp.light_bake_mode = Light3D.BAKE_STATIC
	_add(lamp, Vector3(4.4, 2.6, 1.6))
	var air := WorldEnvironment.new()
	air.environment = Environment.new()
	air.environment.background_mode = Environment.BG_COLOR
	air.environment.background_color = Color(0.5, 0.65, 0.9)
	air.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	air.environment.ambient_light_color = Color(0, 0, 0)
	air.environment.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	_add(air)
	eye = Camera3D.new()
	_add(eye)
	eye.fov = 78
	eye.look_at_from_position(Vector3(-5.5, 2.5, -3.4), Vector3(1.4, 0.9, 1.2))
	eye.make_current()


## Bakes with the given tracer; returns the atlas layers as float images, the probes and the times.
func _bake(traced: bool, ray_count: int, denoise := false, per_pass := 4) -> Dictionary:
	ProjectSettings.set_setting(PERF + "max_rays_per_pass", per_pass)
	ProjectSettings.set_setting(PERF + "ray_traced", traced)
	ProjectSettings.set_setting(QUALITY + "high_quality_ray_count", ray_count)
	ProjectSettings.set_setting(QUALITY + "high_quality_probe_ray_count", ray_count)
	gi.use_denoiser = denoise
	gi.light_data = null
	var start := Time.get_ticks_usec()
	var err: int = gi.bake(world, "user://bake.res")
	var wall := (Time.get_ticks_usec() - start) / 1000.0
	var result := {"ok": err == OK, "wall_ms": wall}
	if err != OK:
		return result
	result["info"] = ClassDB.class_call_static("LightmapperRD", "get_last_bake_info")
	var layers: Array[Image] = []
	for texture: TextureLayered in gi.light_data.lightmap_textures:
		for i in texture.get_layers():
			var image := texture.get_layer_data(i)
			image.convert(Image.FORMAT_RGBF)
			layers.append(image)
	result["layers"] = layers
	var probes = gi.light_data.get("probe_data")
	result["sh"] = probes["sh"] if probes != null and probes.has("sh") else PackedColorArray()
	return result


func _texels(layers: Array[Image]) -> PackedFloat32Array:
	var all := PackedFloat32Array()
	for image in layers:
		all.append_array(image.get_data().to_float32_array())
	return all


## How far a bake is from the reference: the relative error of single texels (noise and all) and of 8 x 8 blocks
## (the light itself, noise averaged), the ratio of the mean light, and the share of blocks over 10% away.
func _against(bake: Array[Image], reference: Array[Image]) -> Dictionary:
	var sum_sq := 0.0
	var count := 0
	var total := 0.0
	var total_ref := 0.0
	var block_sq := 0.0
	var blocks := 0
	var far := 0
	if bake.size() != reference.size():
		return {"texel": 9.9, "block": 9.9, "mean": 0.0, "far": 1.0}
	var light := 0.0
	var lit := 0
	for l in reference.size():
		var r0 := reference[l].get_data().to_float32_array()
		for i in range(1, r0.size(), 3):
			if r0[i] > 0.0:
				light += r0[i]
				lit += 1
	var floor_ := 0.1 * light / maxi(lit, 1)          # (a texel this dark is held against this much light)
	for l in reference.size():
		if bake[l].get_size() != reference[l].get_size():
			return {"texel": 9.9, "block": 9.9, "mean": 0.0, "far": 1.0}
		var a := bake[l].get_data().to_float32_array()
		var b := reference[l].get_data().to_float32_array()
		var w := reference[l].get_width()
		var h := reference[l].get_height()
		for by in range(0, h - 7, 8):
			for bx in range(0, w - 7, 8):
				var sa := 0.0
				var sb := 0.0
				var n := 0
				for y in range(by, by + 8):
					var at := (y * w + bx) * 3 + 1
					for x in 8:
						var u := a[at]
						var v := b[at]
						at += 3
						if v <= 0.0:
							continue
						var e := (u - v) / maxf(v, floor_)
						sum_sq += e * e
						sa += u
						sb += v
						n += 1
				if n > 0:
					count += n
					total += sa
					total_ref += sb
				if n >= 32:
					var e := (sa - sb) / maxf(sb, floor_ * n)
					block_sq += e * e
					blocks += 1
					if absf(e) > 0.1:
						far += 1
	return {"texel": sqrt(sum_sq / maxi(count, 1)), "block": sqrt(block_sq / maxi(blocks, 1)), "mean": total / maxf(total_ref, 1e-9), "far": float(far) / maxi(blocks, 1)}


func _furnace() -> void:
	_furnace_world()
	await _drawn()
	var bake := _bake(not off, 1024)
	if not bake.ok:
		_result("furnace", false, "the bake failed")
		return
	# Every ray meets a wall that gives 1 and returns half of what meets it: 1 + 1/2 + 1/4 + 1/8.
	# (Judged by the middle texel and the middle 80%: Godot's atlas blends a chart's edge with its neighbours.)
	var expected := 1.875
	var all := []
	for image: Image in bake.layers:
		for v in image.get_data().to_float32_array():
			if v > 0.0:
				all.append(v)
	all.sort()
	var n := all.size()
	var middle: float = all[n / 2]
	var ok: bool = absf(middle / expected - 1.0) < 0.01 and all[n / 10] > expected * 0.95 and all[n * 9 / 10] < expected * 1.05 and bake.info.ray_traced
	_result("furnace", ok, "light=%.4f expected=%.4f error=%.2f%% 10%%..90%%=%.4f..%.4f ray_traced=%s" % [middle, expected, 100 * (middle / expected - 1.0), all[n / 10], all[n * 9 / 10], bake.info.ray_traced])


func _ref_path(many: bool) -> String:
	return ref.path_join("reference-%s" % ("dense" if many else "room"))


func _reference(many: bool) -> void:
	_room_world(many)
	await _drawn()
	var bake := _bake(false, ref_rays, false, 64)
	if not bake.ok:
		_result("ref", false, "the bake failed")
		return
	for i in bake.layers.size():
		bake.layers[i].save_exr("%s-%d.exr" % [_ref_path(many), i])
	var file := FileAccess.open(_ref_path(many) + ".var", FileAccess.WRITE)
	file.store_var({"layers": bake.layers.size(), "sh": bake.sh, "ms": bake.wall_ms, "rays": ref_rays})
	_result("ref", true, "rays=%d tracer=grid wall=%.1fs atlas=%s x%d" % [ref_rays, bake.wall_ms / 1000.0, bake.layers[0].get_size(), bake.layers.size()])


func _shot(name: String) -> Image:
	for _i in 40:
		await process_frame
	var image := root.get_texture().get_image()
	image.save_png(out.path_join(name + ".png"))
	return image


func _probe_error(a: PackedColorArray, b: PackedColorArray) -> float:
	if a.size() != b.size() or a.is_empty():
		return 9.9
	var sum := 0.0
	var mean := 0.0
	var n := 0
	for i in range(0, a.size(), 9):                # (each probe's mean light, its first coefficient)
		sum += (a[i].g - b[i].g) * (a[i].g - b[i].g)
		mean += b[i].g
		n += 1
	return sqrt(sum / n) / maxf(mean / n, 1e-6)


func _room(many: bool) -> void:
	var part := "dense" if many else "room"
	_room_world(many)
	await _drawn()
	if not FileAccess.file_exists(_ref_path(many) + ".var"):
		_result(part, false, "no reference; run the ref part first")
		return
	var kept: Dictionary = FileAccess.open(_ref_path(many) + ".var", FileAccess.READ).get_var()
	var reference: Array[Image] = []
	for i in kept.layers:
		var image := Image.load_from_file("%s-%d.exr" % [_ref_path(many), i])
		image.convert(Image.FORMAT_RGBF)
		reference.append(image)
	var triangles := 0
	for m: MeshInstance3D in world.find_children("*", "MeshInstance3D", true, false):
		triangles += m.mesh.get_faces().size() / 3
	await _shot(part + "-unbaked")
	var lights := world.find_children("*", "Light3D", true, false)
	var times := {"ours": [], "godot": []}
	var bakes := {}
	for turn in [["godot", false], ["ours", true], ["godot", false], ["ours", true]]:          # (ABAB)
		var bake := _bake(turn[1] and not off, rays)
		if not bake.ok:
			_result(part, false, "the bake failed")
			return
		times[turn[0]].append(bake)
		bakes[turn[0]] = bake
		if times[turn[0]].size() == 2:
			await _shot("%s-%s" % [part, turn[0]])
	for k in bakes:
		bakes[k].layers[0].save_exr(out.path_join("%s-%s.exr" % [part, k]))
	# What ours gives in about the time Godot's takes.
	var long := _bake(not off, rays * 8)
	print("RT_BAKE %s time ours with %d rays wall=%.0fms: %s" % [part, rays * 8, long.wall_ms, _against(long.layers, reference)])
	await _shot("%s-ours-%d-rays" % [part, rays * 8])
	var told := {}
	for k in times:
		var best: Dictionary = times[k][0] if times[k][0].wall_ms < times[k][1].wall_ms else times[k][1]
		told[k] = best
		print("RT_BAKE %s time %s wall=%.0fms bake=%.0fms structures=%.0fms trace=%.0fms ray_traced=%s (other run %.0fms)" % [part, k, best.wall_ms, best.info.total_ms, best.info.structures_ms, best.info.trace_ms, best.info.ray_traced, maxf(times[k][0].wall_ms, times[k][1].wall_ms)])
	# Godot's own again, with as many rays to a submission as ours picks: what its tracer itself costs.
	var full := _bake(false, rays, false, 64)
	print("RT_BAKE %s time godot, 64 rays a pass (its default is 4) wall=%.0fms trace=%.0fms" % [part, full.wall_ms, full.info.trace_ms])
	var ours := _against(bakes.ours.layers, reference)
	var godot := _against(bakes.godot.layers, reference)
	var probe_ours := _probe_error(bakes.ours.sh, kept.sh)
	var probe_godot := _probe_error(bakes.godot.sh, kept.sh)
	var faster: float = told.godot.wall_ms / told.ours.wall_ms
	# Ours must hold the reference's light (blocks within 5%, the mean within 1%), be no noisier than Godot's, and
	# take less than half the time.
	var ok: bool = told.ours.info.ray_traced and ours.block < 0.05 and absf(ours.mean - 1.0) < 0.01 and ours.texel < 1.1 * godot.texel and probe_ours < 0.05 and faster > 2.0
	_result(part, ok, "triangles=%d rays=%d faster=%.1fx trace_faster=%.1fx ours: texel=%.2f%% block=%.2f%% mean=%.4f far=%.2f%% probes=%.2f%% godot: texel=%.2f%% block=%.2f%% mean=%.4f far=%.2f%% probes=%.2f%%" % [triangles, rays, faster, told.godot.info.trace_ms / maxf(told.ours.info.trace_ms, 0.1), 100 * ours.texel, 100 * ours.block, ours.mean, 100 * ours.far, 100 * probe_ours, 100 * godot.texel, 100 * godot.block, godot.mean, 100 * godot.far, 100 * probe_godot])


func _save_pfm(image: Image, path: String) -> void:
	var w := image.get_width()
	var h := image.get_height()
	var file := FileAccess.open(path, FileAccess.WRITE)
	file.store_string("PF\n%d %d\n-1.0\n" % [w, h])
	var data := image.get_data()
	for y in range(h - 1, -1, -1):
		file.store_buffer(data.slice(y * w * 12, (y + 1) * w * 12))


func _load_pfm(path: String, w: int, h: int) -> Image:
	var bytes := FileAccess.get_file_as_bytes(path)
	var all := bytes.slice(bytes.size() - w * h * 12)
	var data := PackedByteArray()
	for y in range(h - 1, -1, -1):
		data.append_array(all.slice(y * w * 12, (y + 1) * w * 12))
	return Image.create_from_data(w, h, false, Image.FORMAT_RGBF, data)


## Which denoiser: Godot's own (JNLM) or Intel's (OIDN), both on the same noisy bake. Told, not judged.
func _denoise() -> void:
	_room_world(false)
	await _drawn()
	var kept: Dictionary = FileAccess.open(_ref_path(false) + ".var", FileAccess.READ).get_var()
	var reference: Array[Image] = []
	for i in kept.layers:
		var image := Image.load_from_file("%s-%d.exr" % [_ref_path(false), i])
		image.convert(Image.FORMAT_RGBF)
		reference.append(image)
	for count in [32, 128, 512]:
		var raw := _bake(true, count)
		var jnlm := _bake(true, count, true)
		if count == 128:
			jnlm.layers[0].save_exr(out.path_join("denoise-jnlm.exr"))
			raw.layers[0].save_exr(out.path_join("denoise-noisy.exr"))
			await _shot("room-denoised-by-godot-128-rays")
		var learned: Array[Image] = []
		var took := 0.0
		for image: Image in raw.layers:
			var a := ProjectSettings.globalize_path("user://in.pfm")
			var b := ProjectSettings.globalize_path("user://out.pfm")
			_save_pfm(image, a)
			var start := Time.get_ticks_usec()
			var said := []
			if oidn == "" or OS.execute(oidn, ["-f", "RTLightmap", "--hdr", a, "-o", b], said, true) != 0:
				print("RT_BAKE denoise no OIDN ", said)
				return
			took += (Time.get_ticks_usec() - start) / 1000.0
			learned.append(_load_pfm(b, image.get_width(), image.get_height()))
			if count == 128 and learned.size() == 1:
				learned[0].save_exr(out.path_join("denoise-oidn.exr"))
		var n := _against(raw.layers, reference)
		var j := _against(jnlm.layers, reference)
		var o := _against(learned, reference)
		print("RT_BAKE denoise rays=%d noisy: texel=%.2f%% block=%.2f%% | JNLM: texel=%.2f%% block=%.2f%% mean=%.4f %.0fms | OIDN: texel=%.2f%% block=%.2f%% mean=%.4f %.0fms" % [count, 100 * n.texel, 100 * n.block, 100 * j.texel, 100 * j.block, j.mean, jnlm.info.denoise_ms, 100 * o.texel, 100 * o.block, o.mean, took])
