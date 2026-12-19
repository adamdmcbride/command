extends SceneTree
## The engine gate of the ray-traced passes (R-0478): a scene of boxes, no game's content. Each feature is drawn off,
## off again (the noise floor), on and on again; on must differ from off well past the floor, and lie nearer than off to a
## reference. Runs in a window for some seconds:
##   godot --path misc/rt_gate -s gate.gd -- [feature...] [out=<folder>]
## One line a feature, "RT_GATE <feature> PASS|FAIL|SKIP ..."; exit code 1 if any failed. SKIP: no hardware rays.

const SUN := "rendering/lights_and_shadows/directional_shadow/"
const POINT := "rendering/lights_and_shadows/positional_shadow/"
const DENOISE := "rendering/scaling_3d/metalfx_denoise"
const RC := "rendering/global_illumination/radiance_cascades/"

const REFLECT := "rendering/environment/screen_space_reflection/"
const SKY := "rendering/environment/sky_occlusion/"

var world: Node3D
var sun: DirectionalLight3D
var lamps: Array[OmniLight3D] = []
var _lamp_size := 0.0 # (_denoise widens them)
var flame: MeshInstance3D
var post: Node3D
var out := ""
var failed := 0


func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	# (drawn by hand and not shown: a covered window is given a frame a second, and the gate would take all day)
	RenderingServer.render_loop_enabled = false
	var wanted: Array = []
	for a in OS.get_cmdline_user_args():
		if a.begins_with("out="):
			out = a.substr(4)
		else:
			wanted.append(a)
	if wanted.is_empty():
		wanted = ["plain", "rc", "local", "sun", "upscale", "denoise", "sky", "impostor", "exposure", "reflection", "skinned", "moved", "hills", "trees", "emptied"]
	_scene()
	await _wait(30)
	var device := RenderingServer.get_rendering_device()
	if device == null or not ClassDB.class_has_integer_constant("RenderingDevice", "SUPPORTS_RAY_QUERY") or not device.has_feature(ClassDB.class_get_integer_constant("RenderingDevice", "SUPPORTS_RAY_QUERY")):
		for f in wanted:
			print("RT_GATE %s SKIP no rays on this renderer" % f)
		quit(0)
		return
	print("RT_GATE device %s" % RenderingServer.get_video_adapter_name())
	for f in wanted:
		_still()
		match f:
			"plain": await _plain()
			"rc": await _rc()
			"local": await _local()
			"sun": await _sun()
			"denoise": await _denoise()
			"upscale": await _upscale()
			"sky": await _sky()
			"impostor": await _impostor()
			"exposure": await _exposure()
			"reflection": await _reflection()
			"skinned": await _skinned()
			"moved": await _moved()
			"hills": await _hills()
			"trees": await _trees()
			"emptied": await _emptied()
			_: _result(f, false, "unknown")
	quit(1 if failed > 0 else 0)


func _box(at: Vector3, size: Vector3, color := Color(0.7, 0.7, 0.7)) -> MeshInstance3D:
	var node := MeshInstance3D.new()
	var mesh := BoxMesh.new()
	mesh.size = size
	var material := StandardMaterial3D.new()
	material.albedo_color = color
	mesh.material = material
	node.mesh = mesh
	node.position = at
	world.add_child(node)
	return node


func _scene() -> void:
	world = Node3D.new()
	root.add_child(world)
	var air := WorldEnvironment.new()
	air.environment = Environment.new()
	air.environment.background_mode = Environment.BG_COLOR
	air.environment.background_color = Color(0.01, 0.01, 0.015)
	air.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	air.environment.ambient_light_color = Color(0.1, 0.1, 0.1)
	world.add_child(air)
	_box(Vector3(0, -5, 0), Vector3(800, 10, 800))
	for i in 6:                                 # (posts of several heights: shadows short and long)
		_box(Vector3(-200 + i * 80, 20 + i * 12, -40), Vector3(14, 40 + i * 24, 14), Color(0.6, 0.5, 0.4))
	post = _box(Vector3(0, 15, 60), Vector3(40, 30, 6))
	sun = DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-35, 30, 0)
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 2000
	world.add_child(sun)
	for at in [Vector3(-120, 30, 90), Vector3(0, 30, 0), Vector3(130, 30, 80), Vector3(40, 35, 130), Vector3(-30, 35, 120), Vector3(-200, 25, 30)]:
		var lamp := OmniLight3D.new()
		lamp.position = at
		lamp.omni_range = 220
		lamp.light_energy = 6
		lamp.omni_attenuation = 0.6
		lamp.light_color = Color(1, 0.7, 0.4)
		world.add_child(lamp)
		lamps.append(lamp)
	flame = MeshInstance3D.new()                 # (added light, as an effect draws it: not solid)
	var ball := SphereMesh.new()
	ball.radius = 14
	ball.height = 28
	var glow := StandardMaterial3D.new()
	glow.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	glow.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	glow.blend_mode = BaseMaterial3D.BLEND_MODE_ADD
	glow.albedo_color = Color(0.9, 0.45, 0.15)
	ball.material = glow
	flame.mesh = ball
	flame.position = Vector3(60, 16, 60)
	world.add_child(flame)
	var eye := Camera3D.new()
	eye.far = 4000
	world.add_child(eye)
	eye.look_at_from_position(Vector3(0, 230, 330), Vector3(0, 10, 20))
	eye.make_current()


## Every feature off, the scene plain.
func _still() -> void:
	for s in [[SUN + "ray_traced", true], [SUN + "ray_traced_soft", true], [SUN + "ray_traced_denoiser", false], [SUN + "ray_traced_temporal", false], [SUN + "ray_traced_sun_angle", 0.0],
			[POINT + "ray_traced_local", false], [POINT + "ray_traced_local_restir", false], [RC + "enabled", false], [DENOISE, false], [SKY + "ray_traced", false], [SKY + "ray_traced_rays", 2], [SKY + "ray_traced_frames", 32], [SKY + "ground_light", 0.5]]:
		if ProjectSettings.has_setting(s[0]):
			ProjectSettings.set_setting(s[0], s[1])
	root.scaling_3d_mode = Viewport.SCALING_3D_MODE_BILINEAR
	root.scaling_3d_scale = 1.0
	sun.light_energy = 1.0
	flame.visible = false
	for lamp in lamps:
		lamp.visible = false
		lamp.shadow_enabled = false
		lamp.light_size = _lamp_size


func _wait(frames: int) -> void:
	for _i in frames:
		await process_frame
		RenderingServer.force_draw(false)


func _shot(frames := 60) -> Image:
	await _wait(frames)
	var image := root.get_texture().get_image()
	image.convert(Image.FORMAT_RGB8)
	return image


## The mean difference of two pictures, of 255.
func _apart(a: Image, b: Image) -> float:
	var x := a.get_data()
	var y := b.get_data()
	if x.size() != y.size():
		return 255.0
	var sum := 0
	for i in x.size():
		sum += absi(x[i] - y[i])
	return float(sum) / x.size()


## How far two pictures' added light over `dark` falls in the same places (the correlation, 1 the same).
func _alike(dark: Image, a: Image, b: Image) -> float:
	var d := dark.get_data()
	var x := a.get_data()
	var y := b.get_data()
	var n := float(d.size())
	var sx := 0.0
	var sy := 0.0
	var sxx := 0.0
	var syy := 0.0
	var sxy := 0.0
	for i in d.size():
		var u := float(x[i] - d[i])
		var v := float(y[i] - d[i])
		sx += u
		sy += v
		sxx += u * u
		syy += v * v
		sxy += u * v
	return (n * sxy - sx * sy) / maxf(sqrt((n * sxx - sx * sx) * (n * syy - sy * sy)), 1.0)


func _result(feature: String, ok: bool, what: String, pictures := {}) -> void:
	if not ok:
		failed += 1
	if out != "":
		DirAccess.make_dir_recursive_absolute(out)
		for name in pictures:
			pictures[name].save_png("%s/%s-%s.png" % [out, feature, name])
	print("RT_GATE %s %s %s" % [feature, "PASS" if ok else "FAIL", what])


func _needs(feature: String, setting: String) -> bool:
	if ProjectSettings.has_setting(setting):
		return true
	_result(feature, false, "this engine has no %s" % setting)
	return false


## Radiance cascades: an effect's added light lights the ground about it. Reference: a lamp in its place.
func _rc() -> void:
	if not _needs("rc", RC + "enabled"):
		return
	sun.light_energy = 0.02
	flame.visible = true
	var off := await _shot()
	var again := await _shot()
	ProjectSettings.set_setting(RC + "enabled", true)
	var on := await _shot(120)
	ProjectSettings.set_setting(RC + "intensity", 1.0)
	var on_again := await _shot()
	ProjectSettings.set_setting(RC + "enabled", false)
	var lamp := lamps[0]
	var was := lamp.position
	lamp.position = flame.position + Vector3(0, 10, 0)
	lamp.visible = true
	lamp.omni_range = 120
	lamp.light_energy = 2
	var reference := await _shot()
	lamp.position = was
	lamp.omni_range = 220
	lamp.light_energy = 6
	var floor_ := _apart(off, again)
	var change := _apart(off, on)
	# (no light of its own: lit where the lamp lights it, dark where it does not)
	var near := _apart(off.get_region(Rect2i(480, 200, 280, 240)), on.get_region(Rect2i(480, 200, 280, 240)))
	var far := _apart(off.get_region(Rect2i(0, 200, 160, 240)), on.get_region(Rect2i(0, 200, 160, 240)))
	# (brighter wherever the lamp says: the two pictures' light, over the dark one, agree in where it falls)
	var place := _alike(off, on, reference)
	_result("rc", change > 3.0 * floor_ + 0.2 and near > 3.0 * far + 0.2 and place > 0.5, "place=%.2f change=%.3f floor=%.3f repeat=%.3f near=%.3f far=%.3f" % [place, change, floor_, _apart(on, on_again), near, far], {"off": off, "on": on, "reference": reference})


## Local lights' traced shadows. Reference: the same lamps with shadow maps.
func _local() -> void:
	if not _needs("local", POINT + "ray_traced_local"):
		return
	sun.light_energy = 0.02
	for lamp in lamps:
		lamp.visible = true
	await _shot(240)                            # (the lamps' own pipelines are made meanwhile)
	var off := await _shot()
	var again := await _shot()
	ProjectSettings.set_setting(POINT + "ray_traced_local", true)
	var on := {}
	for k in [1, 4, 8]:
		ProjectSettings.set_setting(POINT + "ray_traced_local_rays", k)
		on[k] = await _shot()
	var on_again := await _shot()
	ProjectSettings.set_setting(POINT + "ray_traced_local", false)
	for lamp in lamps:
		lamp.shadow_enabled = true
	var reference := await _shot()
	var floor_ := _apart(off, again)
	var change := _apart(off, on[4])
	var miss := _apart(on[4], reference)
	var miss_off := _apart(off, reference)
	_result("local", change > 3.0 * floor_ + 0.2 and miss < 0.6 * miss_off, "change=%.3f floor=%.3f repeat_k8=%.3f to_reference: off=%.3f k1=%.3f k4=%.3f k8=%.3f" % [change, floor_, _apart(on[8], on_again), miss_off, _apart(on[1], reference), miss, _apart(on[8], reference)], {"off": off, "k1": on[1], "k4": on[4], "k8": on[8], "reference": reference})


## The sun's disc: a wide sun softens, and over frames it is steadier and nearer the mean of many one-frame pictures.
func _sun() -> void:
	if not _needs("sun", SUN + "ray_traced_temporal"):
		return
	var narrow := await _shot()
	var again := await _shot()
	ProjectSettings.set_setting(SUN + "ray_traced_sun_angle", 2.29)
	var one := await _shot()
	var one_next := await _shot(1)
	var total := PackedFloat32Array()
	total.resize(one.get_data().size())
	for n in 32:
		var data := (await _shot(1)).get_data()
		for i in data.size():
			total[i] += data[i]
	var mean := PackedByteArray()
	mean.resize(total.size())
	for i in total.size():
		mean[i] = int(round(total[i] / 32.0))
	var reference := Image.create_from_data(one.get_width(), one.get_height(), false, Image.FORMAT_RGB8, mean)
	ProjectSettings.set_setting(SUN + "ray_traced_temporal", true)
	var kept := await _shot()
	var kept_next := await _shot(1)
	# (a caster moved away leaves no trail: 12 frames on, the picture is the one a fresh start gives)
	post.visible = false
	var moved := await _shot(12)
	ProjectSettings.set_setting(SUN + "ray_traced_temporal", false)
	var clean := await _shot(2)
	post.visible = true
	var flicker := _apart(one, one_next)
	var flicker_kept := _apart(kept, kept_next)
	var trail := _apart(moved, clean)
	var ok := _apart(narrow, kept) > 3.0 * _apart(narrow, again) + 0.02 and flicker_kept < 0.5 * flicker and _apart(kept, reference) < _apart(one, reference) and trail < 2.0 * flicker + 0.02
	_result("sun", ok, "soft_change=%.3f floor=%.3f flicker: one=%.4f kept=%.4f to_reference: one=%.4f kept=%.4f trail=%.4f" % [_apart(narrow, kept), _apart(narrow, again), flicker, flicker_kept, _apart(one, reference), _apart(kept, reference), trail], {"narrow": narrow, "one": one, "kept": kept, "reference": reference})


## MetalFX's upscalers against the picture drawn at twice the size: nearer it than a plain stretch is.
func _upscale() -> void:
	if not RenderingServer.get_rendering_device().has_feature(RenderingDevice.SUPPORTS_METALFX_TEMPORAL):
		print("RT_GATE upscale SKIP no MetalFX")
		return
	root.scaling_3d_mode = Viewport.SCALING_3D_MODE_BILINEAR
	root.scaling_3d_scale = 2.0
	var reference := await _shot(120)
	root.scaling_3d_scale = 0.67
	var plain := await _shot(60)
	root.scaling_3d_mode = Viewport.SCALING_3D_MODE_METALFX_TEMPORAL
	var off := await _shot(120)
	var off_next := await _shot(1)
	ProjectSettings.set_setting(DENOISE, true)
	var on := await _shot(120)
	var on_next := await _shot(1)
	ProjectSettings.set_setting(DENOISE, false)
	_result("upscale", _apart(off, reference) < 0.8 * _apart(plain, reference), "to_reference: bilinear=%.4f temporal=%.4f denoise=%.4f flicker: temporal=%.4f denoise=%.4f" % [_apart(plain, reference), _apart(off, reference), _apart(on, reference), _apart(off, off_next), _apart(on, on_next)], {"plain": plain, "off": off, "on": on, "reference": reference})


## MetalFX's denoising upscaler over its temporal one: six lamps on one ray a pixel are noise. Steadier, nearer the mean
## of many frames with every lamp traced, the added light over it unharmed, and a cut of the camera leaves nothing.
func _denoise() -> void:
	if not _needs("denoise", DENOISE):
		return
	if not RenderingServer.get_rendering_device().has_feature(RenderingDevice.SUPPORTS_METALFX_TEMPORAL):
		print("RT_GATE denoise SKIP no MetalFX")
		return
	root.scaling_3d_mode = Viewport.SCALING_3D_MODE_METALFX_TEMPORAL
	root.scaling_3d_scale = 0.67
	sun.light_energy = 0.02
	flame.visible = true
	for lamp in lamps:
		lamp.visible = true
		lamp.light_size = 6
	var eye := root.get_camera_3d()
	var home := eye.global_transform
	ProjectSettings.set_setting(POINT + "ray_traced_local", true)
	ProjectSettings.set_setting(POINT + "ray_traced_local_rays", 8)
	await _shot(240)
	var total := PackedFloat32Array()
	var reference: Image
	for n in 32:
		reference = await _shot(2)
		var data := reference.get_data()
		total.resize(data.size())
		for i in data.size():
			total[i] += data[i]
	var mean := PackedByteArray()
	mean.resize(total.size())
	for i in total.size():
		mean[i] = int(round(total[i] / 32.0))
	reference = Image.create_from_data(reference.get_width(), reference.get_height(), false, Image.FORMAT_RGB8, mean)
	ProjectSettings.set_setting(POINT + "ray_traced_local_rays", 1)
	var off := await _shot(120)
	var off_next := await _shot(1)
	ProjectSettings.set_setting(DENOISE, true)
	var on := await _shot(120)
	var on_next := await _shot(1)
	# (a cut away and back: 8 frames on, no nearer the other view than a picture that never went there)
	eye.global_transform = home.rotated(Vector3.UP, PI)
	await _wait(30)
	eye.global_transform = home
	var cut := await _shot(8)
	ProjectSettings.set_setting(DENOISE, false)
	var flame_box := Rect2i(480, 200, 280, 240)
	var flicker := _apart(off, off_next)
	var flicker_on := _apart(on, on_next)
	var miss := _apart(off, reference)
	var miss_on := _apart(on, reference)
	var miss_flame := _apart(on.get_region(flame_box), reference.get_region(flame_box))
	var miss_cut := _apart(cut, on)
	_result("denoise", _apart(on, off) > 0.05 and flicker_on < 0.7 * flicker and miss_on < miss + 0.1 and miss_flame < 3.0 and miss_cut < 1.0, "flicker: off=%.4f on=%.4f to_reference: off=%.3f on=%.3f flame=%.3f after_cut=%.3f" % [flicker, flicker_on, miss, miss_on, miss_flame, miss_cut], {"off": off, "on": on, "cut": cut, "reference": reference})


## Traced sky occlusion: the floor of a square well as deep as it is half wide sees 55.4% of the sky (the cosine-weighted
## solid angle of its mouth, in closed form); open ground all of it. Reference: that, and the picture at 64 rays.
func _sky() -> void:
	if not _needs("sky", SKY + "ray_traced"):
		return
	sun.light_energy = 0.0005                   # (the sky's light alone, and no gloss on it)
	var ground := (world.get_child(1) as MeshInstance3D).mesh.surface_get_material(0) as StandardMaterial3D
	ground.metallic_specular = 0.0
	var well: Array[MeshInstance3D] = []
	var at := Vector3(0, 0, 280)
	for side in 4:
		var turn := Basis(Vector3.UP, side * PI / 2.0)
		var wall := _box(at + turn * Vector3(42, 20, 0), Vector3(4, 40, 88))
		wall.basis = turn
		well.append(wall)
	var eye := root.get_camera_3d()
	var home := eye.global_transform
	var environment: Environment = root.find_children("*", "WorldEnvironment", true, false)[0].environment
	var was := environment.ambient_light_color
	environment.ambient_light_color = Color(0.8, 0.8, 0.8)
	eye.look_at_from_position(at + Vector3(0, 320, 40), at)
	var off := await _shot()
	var again := await _shot()
	ProjectSettings.set_setting(SKY + "ray_traced", true)
	var on := await _shot()
	var on_next := await _shot(1)
	ProjectSettings.set_setting(SKY + "ray_traced_frames", 1)
	var one := await _shot(4)
	var one_next := await _shot(1)
	ProjectSettings.set_setting(SKY + "ray_traced_rays", 64)
	var reference := await _shot()
	ProjectSettings.set_setting(SKY + "ray_traced_rays", 2)
	ProjectSettings.set_setting(SKY + "ray_traced_frames", 32)
	var pixel := Vector2i(eye.unproject_position(at))
	var aside := Vector2i(eye.unproject_position(at + Vector3(200, 0, 0)))
	# (the walls gone: 30 frames on no shade of them is left)
	await _wait(40)
	for wall in well:
		wall.visible = false
	var gone := await _shot(30)
	ProjectSettings.set_setting(SKY + "ray_traced", false)
	var bare := await _shot()
	for wall in well:
		wall.free()
	eye.global_transform = home
	environment.ambient_light_color = was
	ground.metallic_specular = 0.5
	var share := _light(on, pixel) / _light(off, pixel)
	var share_open := _light(on, aside) / _light(off, aside)
	var flicker := _apart(one, one_next)
	var flicker_on := _apart(on, on_next)
	var trail := _apart(gone, bare)
	_result("sky", absf(share - 0.554) < 0.04 and share_open > 0.94 and _apart(on, reference) < 0.25 * _apart(off, reference) and flicker_on < 0.5 * flicker and trail < 0.5,
			"well=%.3f (0.554) open=%.3f floor=%.3f to_reference: off=%.3f one=%.3f on=%.3f flicker: one=%.4f on=%.4f trail=%.4f" % [share, share_open, _apart(off, again), _apart(off, reference), _apart(one, reference), _apart(on, reference), flicker, flicker_on, trail], {"off": off, "one": one, "on": on, "reference": reference, "gone": gone})


## Traced impostors: a wood of sixty trees drawn as pictures of themselves. Reference: the trees. Nearer it than flat
## pictures are, and with the trees themselves left in the rays' structure only (cast_shadow SHADOWS_ONLY), as shadowed.
func _impostor() -> void:
	var tool = load((get_script() as Script).resource_path.get_base_dir().path_join("impostor_v1.gd"))
	var tree := _tree_mesh()
	var wood: Array[MeshInstance3D] = []
	var rows: Array = []
	var dice := RandomNumberGenerator.new()
	dice.seed = 7
	for i in 60:
		var one := MeshInstance3D.new()
		one.mesh = tree
		one.transform = Transform3D(Basis(Vector3.UP, dice.randf() * TAU).scaled(Vector3.ONE * dice.randf_range(0.8, 1.3)), Vector3(dice.randf_range(-190, 190), 0, dice.randf_range(0, 200)))
		world.add_child(one)
		wood.append(one)
		rows.append([0, one.transform, Color.WHITE])
	var flat = tool.new()
	await flat.bake(self, [tree], 64)
	var traced = tool.new()
	traced.traced = true
	await traced.bake(self, [tree], 64)
	for kind in [flat, traced]:
		world.add_child(kind.node)
		kind.put(rows, AABB(Vector3(-400, -100, -400), Vector3(800, 400, 800)))
		kind.node.visible = false
	var eye := root.get_camera_3d()
	var home := eye.global_transform
	var miss := {"flat": 0.0, "flat_shadowed": 0.0, "traced": 0.0, "bare": 0.0}
	var pictures := {}
	# (from six places on an arc, between the directions the pictures were taken from)
	for step in 6:
		eye.global_transform = Transform3D(Basis(Vector3.UP, deg_to_rad(step * 7.0)), Vector3.ZERO) * home
		var got := {}
		for way in ["reference", "bare", "flat", "flat_shadowed", "traced"]:
			var itself: bool = way == "reference"
			for one in wood:
				one.visible = itself or way in ["flat_shadowed", "traced"]
				one.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON if itself else GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY
			flat.node.visible = way in ["flat", "flat_shadowed"]
			traced.node.visible = way == "traced"
			got[way] = await _shot(30)
		for way in miss:
			miss[way] += _apart(got[way], got["reference"]) / 6.0
		if step == 2:
			pictures = got
	for one in wood:
		one.free()
	flat.node.free()
	traced.node.free()
	eye.global_transform = home
	_result("impostor", miss["traced"] < 0.7 * miss["flat"] and miss["traced"] < 0.9 * miss["flat_shadowed"], "to_reference: no_trees=%.3f flat=%.3f flat_with_shadows=%.3f traced=%.3f" % [miss["bare"], miss["flat"], miss["flat_shadowed"], miss["traced"]], pictures)


## A tree of boxes and cones, one mesh of one material, its colours in its vertices.
func _tree_mesh() -> ArrayMesh:
	var made := SurfaceTool.new()
	made.begin(Mesh.PRIMITIVE_TRIANGLES)
	var parts: Array = []
	var trunk := BoxMesh.new()
	trunk.size = Vector3(2, 10, 2)
	parts.append([trunk, Transform3D(Basis(), Vector3(0, 5, 0)), Color(0.45, 0.3, 0.2)])
	var branch := BoxMesh.new()
	branch.size = Vector3(9, 1.2, 1.2)
	parts.append([branch, Transform3D(Basis(), Vector3(5, 7, 0)), Color(0.45, 0.3, 0.2)])
	for k in 3:
		var cone := CylinderMesh.new()
		cone.top_radius = 0.0
		cone.bottom_radius = 8.0 - k * 2.0
		cone.height = 9.0
		cone.radial_segments = 10
		parts.append([cone, Transform3D(Basis(), Vector3(0, 13 + k * 6, 0)), Color(0.25, 0.5 + 0.1 * k, 0.2)])
	for part in parts:
		var arrays: Array = (part[0] as Mesh).surface_get_arrays(0)
		var colours := PackedColorArray()
		colours.resize((arrays[Mesh.ARRAY_VERTEX] as PackedVector3Array).size())
		colours.fill(part[2])
		arrays[Mesh.ARRAY_COLOR] = colours
		var piece := ArrayMesh.new()
		piece.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
		made.append_from(piece, 0, part[1])
	var material := StandardMaterial3D.new()
	material.vertex_color_use_as_albedo = true
	material.roughness = 1.0
	material.metallic_specular = 0.0
	made.set_material(material)
	return made.commit()


## Auto exposure over a change of the 3D scale (as going into a traced view makes): the picture stays as bright. With its
## speed 0, the exposure held, as Command holds it for a traced picture; and adapting, 4 frames on. No rays needed.
func _exposure() -> void:
	var eye := root.get_camera_3d()
	var look := CameraAttributesPractical.new()
	look.auto_exposure_enabled = true
	look.auto_exposure_min_sensitivity = 10.0
	look.auto_exposure_speed = 8.0
	eye.attributes = look
	root.scaling_3d_scale = 0.99
	await _shot(240)
	var before := await _shot(60)
	look.auto_exposure_speed = 0.6
	root.scaling_3d_scale = 0.77
	var adapting := await _shot(4)
	root.scaling_3d_scale = 0.99
	look.auto_exposure_speed = 8.0
	await _wait(240)
	look.auto_exposure_speed = 0.0
	await _wait(4)
	root.scaling_3d_scale = 0.67
	var held := await _shot(60)
	root.scaling_3d_scale = 0.99
	# begun anew (off and on again) it is within its limits from the first frame, and a hitch is not gone past
	look.auto_exposure_speed = 0.6
	look.auto_exposure_min_sensitivity = 6000.0
	look.auto_exposure_max_sensitivity = 6400.0
	look.auto_exposure_enabled = false
	await _wait(8)
	look.auto_exposure_enabled = true
	var begun := await _shot(1)
	var settled := await _shot(120)
	OS.delay_msec(2500)
	var hitched := await _shot(1)
	root.scaling_3d_scale = 1.0
	eye.attributes = null
	var middle := Vector2i(before.get_width() / 2, before.get_height() * 3 / 4)
	var light := _light(before, middle)
	var of := _light(settled, middle)
	_result("exposure_limits", absf(_light(begun, middle) / of - 1.0) < 0.02 and absf(_light(hitched, middle) / of - 1.0) < 0.02, "brightness at its darkest limit, of settled: begun=%.3f after_a_hitch=%.3f (1)" % [_light(begun, middle) / of, _light(hitched, middle) / of], {"begun": begun, "settled": settled})
	_result("exposure", absf(_light(held, middle) / light - 1.0) < 0.05 and absf(_light(adapting, middle) / light - 1.0) < 0.05, "brightness after a change of scale, of before: held=%.3f adapting=%.3f (1)" % [_light(held, middle) / light, _light(adapting, middle) / light], {"before": before, "held": held})


## What a mirror shows off the screen: a hanging wall, seen only in the plate below the eye, has its texture's average
## colour. Reference: the wall with no texture, in that colour.
func _reflection() -> void:
	if not _needs("reflection", REFLECT + "ray_traced_hit_textures"):
		return
	var eye := root.get_camera_3d()
	var home := eye.global_transform
	var sun_home := sun.rotation_degrees
	var environment: Environment = root.find_children("*", "WorldEnvironment", true, false)[0].environment
	var was := environment.ambient_light_color
	environment.ambient_light_color = Color(0.8, 0.8, 0.8)
	environment.ssr_enabled = true
	ProjectSettings.set_setting(REFLECT + "ray_traced", true)
	ProjectSettings.set_setting(REFLECT + "ray_traced_hit_shading", true)
	sun.rotation_degrees = Vector3(-50, 180, 0) # (behind the wall, whose shadow falls into the view)
	post.visible = false
	var plate := _box(Vector3(0, 1, 70), Vector3(120, 2, 60))
	var mirror := (plate.mesh as BoxMesh).material as StandardMaterial3D
	mirror.albedo_color = Color.WHITE
	mirror.metallic = 1.0
	mirror.roughness = 0.0
	var wall := _box(Vector3(0, 300, -60), Vector3(600, 400, 4), Color.WHITE)
	var paint := (wall.mesh as BoxMesh).material as StandardMaterial3D
	var one := Color(0.9, 0.2, 0.1)
	var other := Color(0.1, 0.35, 0.5)
	var image := Image.create(64, 64, false, Image.FORMAT_RGB8)
	image.fill(one)
	image.fill_rect(Rect2i(0, 0, 64, 32), other)
	paint.albedo_texture = ImageTexture.create_from_image(image)
	eye.look_at_from_position(Vector3(0, 60, 100), Vector3(0, 0, 70))
	var pixel := Vector2i(eye.unproject_position(Vector3(0, 2, 70)))
	var off := await _shot()
	var again := await _shot()
	ProjectSettings.set_setting(REFLECT + "ray_traced_hit_textures", true)
	var on := await _shot()
	paint.albedo_texture = null
	paint.albedo_color = ((one.srgb_to_linear() + other.srgb_to_linear()) * 0.5).linear_to_srgb()
	paint.albedo_color.a = 1.0
	var reference := await _shot(300) # (a material's colour is read again every 240 frames)
	ProjectSettings.set_setting(REFLECT + "ray_traced_hit_textures", false)
	environment.ssr_enabled = false
	environment.ambient_light_color = was
	plate.free()
	wall.free()
	post.visible = true
	eye.global_transform = home
	sun.rotation_degrees = sun_home
	var light := _light(reference, pixel)
	var share := _light(on, pixel) / maxf(light, 0.0001)
	var share_off := _light(off, pixel) / maxf(light, 0.0001)
	_result("reflection", light > 0.01 and absf(share - 1.0) < 0.05 and share_off > 2.0, "a textured wall off the screen, in a mirror, of its worked-out colour: with its texture=%.3f (1) colour alone=%.3f (worked out %.2f) floor=%.3f to_reference=%.3f" % [share, share_off, 2.0 / (one.srgb_to_linear().g + other.srgb_to_linear().g), _apart(off, again), _apart(on, reference)], {"off": off, "on": on, "reference": reference})


## Skinned characters that bend and walk. Reference: the sun's shadow maps. Traced, left to the maps (no triangles
## allowed) and one of each, their shadows are where the maps' are, in the pose of the frame itself.
func _skinned() -> void:
	const TRIANGLES := SUN + "ray_traced_skinned_triangles"
	var others: Array[Node3D] = []
	for i in range(2, 9):
		others.append(world.get_child(i))
		others[-1].visible = false
	var people: Array[Skeleton3D] = [_character(), _character()]
	var walk := func(t: float) -> void:
		for k in 2:
			people[k].position = Vector3(-60 + k * 110 + t * 30, 0, 90 - k * 60)
			people[k].set_bone_pose_rotation(1, Quaternion(Vector3.BACK, sin(t * 3.0) * 1.2))
	var cast := func(on: bool) -> void:
		for k in 2:
			people[k].get_child(0).cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON if on else GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	var traced := func(on: bool) -> void:
		ProjectSettings.set_setting(SUN + "ray_traced", on)
	walk.call(0.0)
	traced.call(false)
	var start := await _shot()
	walk.call(1.5)
	var reference := await _shot()
	traced.call(true)
	cast.call(false)
	var none := await _shot()
	cast.call(true)
	var shots := {"start": start, "reference": reference, "none": none}
	var text := ""
	var ok := _apart(none, reference) > 0.1 and _apart(start, reference) > 0.3
	for way in [["traced", 4000000], ["maps", 0], ["one_of_each", 200]]:
		ProjectSettings.set_setting(TRIANGLES, way[1])
		walk.call(0.0)
		await _wait(4)
		for step in 16:                         # (walking: the picture is of the sixteenth frame, not of a rest)
			walk.call(1.5 * step / 15.0)
			await _wait(1)
		shots[way[0]] = await _shot(0)
		var off := _apart(shots[way[0]], reference)
		ok = ok and off < 0.35 * _apart(none, reference) and off < 0.35 * _apart(shots[way[0]], start)
		text += " %s=%.3f" % [way[0], off]
	ProjectSettings.set_setting(TRIANGLES, 4000000)
	for person in people:
		person.free()
	for node in others:
		node.visible = true
	_result("skinned", ok, "to_reference: no_shadow=%.3f the_first_pose=%.3f" % [_apart(none, reference), _apart(start, reference)] + text, shots)


## A crowd posed in its vertex shader: a multimesh that stays at the origin, whose shader carries its boxes away (as a
## game's batched units are). Reference: the shadow maps. Traced, their shadows are still where they stand.
func _moved() -> void:
	const MAPPED := SUN + "ray_traced_moved_vertices_mapped"
	var others: Array[Node3D] = []
	for i in range(2, 9):
		others.append(world.get_child(i))
		others[-1].visible = false
	var shader := Shader.new()
	shader.code = "shader_type spatial; void vertex() { VERTEX += vec3(float(INSTANCE_ID) * 40.0 - 100.0, 0.0, 60.0 - float(INSTANCE_ID % 2) * 90.0); }"
	var paint := ShaderMaterial.new()
	paint.shader = shader
	var box := BoxMesh.new()
	box.size = Vector3(14, 60, 14)
	var many := MultiMesh.new()
	many.transform_format = MultiMesh.TRANSFORM_3D
	many.mesh = box
	many.instance_count = 6
	many.custom_aabb = AABB(Vector3(-300, -50, -300), Vector3(600, 200, 600))
	for k in 6:
		many.set_instance_transform(k, Transform3D(Basis(), Vector3(0, 30, 0)))
	var crowd := MultiMeshInstance3D.new()
	crowd.multimesh = many
	crowd.material_override = paint
	world.add_child(crowd)
	ProjectSettings.set_setting(SUN + "ray_traced", false)
	var reference := await _shot()
	ProjectSettings.set_setting(SUN + "ray_traced", true)
	var traced := await _shot()
	ProjectSettings.set_setting(MAPPED, false)
	var unposed := await _shot()
	# (and as rigid pieces the rays meet in its place: with MAPPED still off, nothing of it is in the maps. Half of them
	# as a second piece, the other half of each a transform of zeros: hidden)
	var pieces := ArrayMesh.new()
	pieces.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, box.get_mesh_arrays())
	pieces.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, box.get_mesh_arrays())
	var rows := PackedFloat32Array()
	for piece in 2:
		for k in 6:
			if k % 2 == piece:
				rows.append_array([1, 0, 0, k * 40.0 - 100.0, 0, 1, 0, 30, 0, 0, 1, 60.0 - (k % 2) * 90.0])
			else:
				rows.append_array([0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0])
	var of_pieces := reference
	if RenderingServer.has_method("multimesh_set_ray_pieces"):
		RenderingServer.call("multimesh_set_ray_pieces", many.get_rid(), pieces.get_rid(), rows)
		of_pieces = await _shot()
	else:
		of_pieces = unposed
	ProjectSettings.set_setting(MAPPED, true)
	crowd.free()
	for node in others:
		node.visible = true
	var off := _apart(traced, reference)
	var lost := _apart(unposed, reference)
	var whole := _apart(of_pieces, reference)
	_result("moved", lost > 0.1 and off < 0.35 * lost and (whole < 0.35 * lost or of_pieces == unposed), "to_reference: traced=%.3f as_pieces=%.3f as_the_rays_see_it=%.3f" % [off, whole, lost], {"reference": reference, "traced": traced, "pieces": of_pieces, "unposed": unposed})


## Five trees: a crowd with a cut-out texture and leaves that sway.
func _cut_out_crowd() -> MultiMeshInstance3D:
	var holes := Image.create(16, 16, false, Image.FORMAT_RGBA8)
	for y in 16:
		for x in 16:
			holes.set_pixel(x, y, Color(0.2, 0.5, 0.2, 1.0 if (x / 4 + y / 4) % 2 == 0 else 0.0))
	var shader := Shader.new()
	shader.code = """shader_type spatial;
render_mode cull_disabled;
uniform sampler2D rt_alpha_cut_texture : source_color, filter_nearest;
void vertex() { VERTEX.x += sin(TIME + VERTEX.y) * 0.2; }
void fragment() {
	vec4 c = texture(rt_alpha_cut_texture, UV);
	ALBEDO = c.rgb;
	ALPHA = c.a;
	ALPHA_SCISSOR_THRESHOLD = 0.5;
}"""
	var leaves := ShaderMaterial.new()
	leaves.shader = shader
	leaves.set_shader_parameter("rt_alpha_cut_texture", ImageTexture.create_from_image(holes))
	var tree := ArrayMesh.new()
	var crown := BoxMesh.new()
	crown.size = Vector3(26, 60, 26)
	tree.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, crown.get_mesh_arrays())
	tree.surface_set_material(0, leaves)
	var many := MultiMesh.new()
	many.transform_format = MultiMesh.TRANSFORM_3D
	many.mesh = tree
	many.instance_count = 5
	for k in 5:
		many.set_instance_transform(k, Transform3D(Basis(), Vector3(k * 45.0 - 110.0, 30.0, 40.0 - (k % 2) * 80.0)))
	var wood := MultiMeshInstance3D.new()
	wood.multimesh = many
	world.add_child(wood)
	return wood


## Trees (a crowd with a cut-out texture and leaves that sway) and a building: their shadows against the shadow maps', at
## once and after tracing was switched off and on in play, with traced reflections on and off too (R-0478: lost then).
func _trees() -> void:
	var others: Array[Node3D] = []
	for i in range(2, 9):
		others.append(world.get_child(i))
		others[-1].visible = false
	var wood := _cut_out_crowd()
	var house := _box(Vector3(120, 25, 60), Vector3(50, 50, 50))
	const MIRROR := "rendering/environment/screen_space_reflection/ray_traced"
	var mirror_was: Variant = ProjectSettings.get_setting(MIRROR)
	ProjectSettings.set_setting(SUN + "ray_traced", false)
	var reference := await _shot()
	wood.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	house.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	var none := await _shot()
	wood.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON
	house.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON
	ProjectSettings.set_setting(SUN + "ray_traced", true)
	var first := await _shot()
	for round_index in 2:
		ProjectSettings.set_setting(MIRROR, round_index == 0)
		await _wait(30)
		ProjectSettings.set_setting(SUN + "ray_traced", false)
		await _wait(30)
		ProjectSettings.set_setting(SUN + "ray_traced", true)
		await _wait(30)
	ProjectSettings.set_setting(MIRROR, mirror_was)
	var again := await _shot()
	wood.free()
	house.free()
	for node in others:
		node.visible = true
	var lost := _apart(none, reference)
	var at_first := _apart(first, reference)
	var after := _apart(again, reference)
	_result("trees", lost > 0.1 and at_first < 0.4 * lost and after < 0.4 * lost, "to_reference: traced=%.3f after_switching=%.3f no_shadows=%.3f" % [at_first, after, lost], {"reference": reference, "none": none, "traced": first, "again": again})


## Shadows that stay when many casters leave the ray scene at once: a crowd of 1,200 behind the camera goes to the shadow
## maps (LAND-28b's rule), comes back as rigid pieces, and those are hidden, shrunk to nothing, scaled flat or to a line, or taken away (a Metal refit
## with instances of no size lost live ones beside them: fa674e8478). Less than some 1,000 at once does not show it.
func _emptied() -> void:
	const MAPPED := SUN + "ray_traced_moved_vertices_mapped"
	var others: Array[Node3D] = []
	for i in range(2, 9):
		others.append(world.get_child(i))
		others[-1].visible = false
	var tree := _cut_out_crowd()
	var slab := _box(Vector3(-60, 60, 90), Vector3(50, 4, 50))
	var shader := Shader.new()
	shader.code = "shader_type spatial; void vertex() { VERTEX.y += 0.01; }"
	var paint := ShaderMaterial.new()
	paint.shader = shader
	var block := BoxMesh.new()
	block.size = Vector3(3, 12, 3)
	var many := MultiMesh.new()
	many.transform_format = MultiMesh.TRANSFORM_3D
	many.mesh = block
	many.instance_count = 1200
	many.custom_aabb = AABB(Vector3(-400, -50, 400), Vector3(800, 200, 600))
	var rows := PackedFloat32Array()
	var hidden := PackedFloat32Array()
	for k in 1200:
		var at := Vector3((k % 40 - 20) * 12.0, 8.0 + k % 7, 480.0 + (k / 40) * 12.0)
		many.set_instance_transform(k, Transform3D(Basis(), at))
		rows.append_array([1, 0, 0, at.x, 0, 1, 0, at.y, 0, 0, 1, at.z])
		hidden.append_array([0, 0, 0, at.x, 0, 0, 0, at.y, 0, 0, 0, at.z])
	var pieces := ArrayMesh.new()
	pieces.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, block.get_mesh_arrays())
	var crowd := MultiMeshInstance3D.new()
	crowd.multimesh = many
	crowd.material_override = paint
	world.add_child(crowd)
	var singles: Array[MeshInstance3D] = []
	ProjectSettings.set_setting(SUN + "ray_traced", false)
	var reference := await _shot()
	tree.visible = false
	slab.visible = false
	var none := await _shot()
	tree.visible = true
	slab.visible = true
	var lost := _apart(none, reference)
	ProjectSettings.set_setting(SUN + "ray_traced", true)
	var can_pieces := RenderingServer.has_method("multimesh_set_ray_pieces")
	var steps := ["rays", "maps", "rays", "maps"]
	if can_pieces:
		steps.append_array(["pieces", "hidden", "pieces", "gone", "pieces", "half", "pieces", "flat_pieces", "pieces", "line_pieces", "maps"])
	steps.append_array(["singles", "shrunk", "singles", "flat", "singles", "line", "singles", "flat", "singles", "line", "singles", "removed"])
	seed(1)
	var told := ""
	var worst := 0.0
	var worst_picture := reference
	for step: String in steps:
		match step:
			"rays": ProjectSettings.set_setting(MAPPED, false)
			"maps":
				ProjectSettings.set_setting(MAPPED, true)
				if can_pieces:
					RenderingServer.call("multimesh_set_ray_pieces", many.get_rid(), RID(), PackedFloat32Array())
			"pieces": RenderingServer.call("multimesh_set_ray_pieces", many.get_rid(), pieces.get_rid(), rows)
			"hidden": RenderingServer.call("multimesh_set_ray_pieces", many.get_rid(), pieces.get_rid(), hidden)
			"gone": RenderingServer.call("multimesh_set_ray_pieces", many.get_rid(), pieces.get_rid(), PackedFloat32Array())
			"flat_pieces", "line_pieces":
				var thin := rows.duplicate()
				for k in 1200:
					thin[12 * k + 5] = 0.0 if step == "flat_pieces" else 1.0
					thin[12 * k] = 1.0 if step == "flat_pieces" else 0.0
					thin[12 * k + 10] = thin[12 * k]
				RenderingServer.call("multimesh_set_ray_pieces", many.get_rid(), pieces.get_rid(), thin)
			"half": RenderingServer.call("multimesh_set_ray_pieces", many.get_rid(), pieces.get_rid(), rows.slice(0, 12 * 600) + hidden.slice(12 * 600))
			"singles":
				for k in 1200:
					if singles.size() < 1200:
						var one := MeshInstance3D.new()
						one.mesh = block
						world.add_child(one)
						singles.append(one)
					# (elsewhere each time: whether a fault shows depends on how the boxes fall)
					singles[k].transform = Transform3D(Basis(), Vector3(randf_range(-240, 240), randf_range(8, 16), randf_range(480, 900)))
			"flat", "line":
				for one in singles:
					one.scale = Vector3(1, 0, 1) if step == "flat" else Vector3(0, 1, 0)
			"shrunk":
				for one in singles:
					RenderingServer.instance_set_transform(one.get_instance(), Transform3D(Basis(Vector3(), Vector3(), Vector3()), one.position))
			"removed":
				for one in singles:
					one.free()
				singles.clear()
		var seen := await _shot(50)
		var off := _apart(seen, reference)
		told += " %s=%.3f" % [step, off]
		if off > worst:
			worst = off
			worst_picture = seen
	ProjectSettings.set_setting(MAPPED, true)
	crowd.free()
	tree.free()
	slab.free()
	for node in others:
		node.visible = true
	_result("emptied", lost > 0.1 and worst < 0.4 * lost, "worst=%.3f without_them=%.3f%s" % [worst, lost, told], {"reference": reference, "worst": worst_picture})


## Ground raised by its vertex shader (as a game's height-mapped terrain is): its hills throw shadows on each other and on
## the box behind them. Reference: the shadow maps. Also all the sun from the maps with the ray scene still built.
func _hills() -> void:
	const MAPPED := SUN + "ray_traced_moved_vertices_mapped"
	const FROM_MAPS := SUN + "ray_traced_sun_from_maps"
	var others: Array[Node3D] = []
	for i in range(2, 9):
		others.append(world.get_child(i))
		others[-1].visible = false
	var shader := Shader.new()
	shader.code = """shader_type spatial;
float high(vec2 p) { return 1.0 + 70.0 * pow(max(sin(p.x * 0.03) * cos(p.y * 0.035), 0.0), 2.0); }
void vertex() {
	VERTEX.y = high(VERTEX.xz);
	NORMAL = normalize(vec3(high(VERTEX.xz - vec2(1.0, 0.0)) - high(VERTEX.xz + vec2(1.0, 0.0)), 2.0, high(VERTEX.xz - vec2(0.0, 1.0)) - high(VERTEX.xz + vec2(0.0, 1.0))));
}"""
	var paint := ShaderMaterial.new()
	paint.shader = shader
	var plane := PlaneMesh.new()
	plane.size = Vector2(500, 400)
	plane.subdivide_width = 250
	plane.subdivide_depth = 200
	var land := MeshInstance3D.new()
	land.mesh = plane
	land.material_override = paint
	land.custom_aabb = AABB(Vector3(-250, -10, -200), Vector3(500, 100, 400))
	world.add_child(land)
	ProjectSettings.set_setting(SUN + "ray_traced", false)
	var reference := await _shot()
	ProjectSettings.set_setting(SUN + "ray_traced", true)
	var traced := await _shot()
	ProjectSettings.set_setting(MAPPED, false)
	var flat := await _shot()
	ProjectSettings.set_setting(MAPPED, true)
	ProjectSettings.set_setting(FROM_MAPS, true)
	var maps := await _shot()
	ProjectSettings.set_setting(FROM_MAPS, false)
	land.free()
	for node in others:
		node.visible = true
	var off := _apart(traced, reference)
	var lost := _apart(flat, reference)
	var split := _apart(maps, reference)
	_result("hills", lost > 0.1 and off < 0.35 * lost and split < 0.35 * lost, "to_reference: traced=%.3f sun_from_maps=%.3f as_the_rays_see_it=%.3f" % [off, split, lost], {"reference": reference, "traced": traced, "flat": flat, "maps": maps})


## A pillar of two bones, bending in the middle: 128 triangles.
func _character() -> Skeleton3D:
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	for ring in 16:
		for side in 4:
			for corner in [[0, 0], [1, 0], [1, 1], [0, 0], [1, 1], [0, 1]]:
				var turn: float = (side + corner[1]) * PI / 2.0
				var y: float = (ring + corner[0]) * 4.0
				var bend := clampf((y - 24.0) / 16.0, 0.0, 1.0)
				tool.set_bones(PackedInt32Array([0, 1, 0, 0]))
				tool.set_weights(PackedFloat32Array([1.0 - bend, bend, 0.0, 0.0]))
				tool.set_normal(Vector3(cos(turn), 0, sin(turn)))
				tool.add_vertex(Vector3(cos(turn) * 9.0, y, sin(turn) * 9.0))
	var bones := Skeleton3D.new()
	bones.add_bone("foot")
	bones.add_bone("waist")
	bones.set_bone_parent(1, 0)
	bones.set_bone_rest(1, Transform3D(Basis(), Vector3(0, 32, 0)))
	bones.reset_bone_poses()
	var skin := MeshInstance3D.new()
	skin.mesh = tool.commit()
	var paint := StandardMaterial3D.new()
	paint.cull_mode = BaseMaterial3D.CULL_DISABLED
	skin.material_override = paint
	bones.add_child(skin)
	world.add_child(bones)
	skin.skeleton = NodePath("..")
	skin.skin = bones.create_skin_from_rest_transforms()
	return bones


## The light about a pixel, linear.
func _light(image: Image, at: Vector2i) -> float:
	var sum := 0.0
	for y in range(-3, 4):
		for x in range(-3, 4):
			sum += image.get_pixel(clampi(at.x + x, 0, image.get_width() - 1), clampi(at.y + y, 0, image.get_height() - 1)).srgb_to_linear().g
	return sum / 49.0


## The smallest scene there is: one sun, a floor and a box, no environment. Reference: the sun's shadow map.
func _plain() -> void:
	root.remove_child(world)
	var all := world
	world = Node3D.new()
	root.add_child(world)
	_box(Vector3(0, -0.1, 0), Vector3(10, 0.2, 10))
	_box(Vector3(0, 1, 0), Vector3(1, 1, 1))
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-50, 30, 0)
	light.shadow_enabled = true
	world.add_child(light)
	var eye := Camera3D.new()
	world.add_child(eye)
	eye.look_at_from_position(Vector3(0, 5, 6), Vector3.ZERO)
	eye.make_current()
	var on := await _shot()
	ProjectSettings.set_setting(SUN + "ray_traced", false)
	var reference := await _shot()
	light.shadow_enabled = false
	var off := await _shot()
	var again := await _shot()
	world.free()
	world = all
	root.add_child(world)
	(world.find_children("*", "Camera3D", true, false)[0] as Camera3D).make_current()
	var miss_off := _apart(off, reference)
	_result("plain", _apart(on, off) > 3.0 * _apart(off, again) + 0.05 and _apart(on, reference) < 0.6 * miss_off, "change=%.3f floor=%.3f to_reference: off=%.3f on=%.3f" % [_apart(on, off), _apart(off, again), miss_off, _apart(on, reference)], {"off": off, "on": on, "reference": reference})
