extends Node3D
# The engine's ray-traced see-through features, each off and on against a worked-out answer, with no game:
#   godot --path misc/rt_see_through -- [--out=DIR]
# One line a check, then SEE_THROUGH_PASS or SEE_THROUGH_FAIL; pictures go to DIR. A difference alone is no pass:
# a check compares the picture's colours with the answer. Run on Metal (Apple) so far; Vulkan is untested.

const RT := "rendering/raytracing/"
const SUN := 0.9

var checks := 0
var failures := 0
var out := ""
var stage: Node3D
var camera: Camera3D
var _globals := {}


func _ready() -> void:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--out="):
			out = arg.get_slice("=", 1)
	get_tree().create_timer(900.0).timeout.connect(func() -> void:
		print("SEE_THROUGH_FAIL timed out")
		get_tree().quit(1))
	var device := RenderingServer.get_rendering_device()
	var name := RenderingServer.get_current_rendering_driver_name()
	if device == null or not device.has_feature(RenderingDevice.SUPPORTS_RAY_QUERY):
		print("SEE_THROUGH_SKIP no ray queries here (%s)" % name)
		get_tree().quit(0)
		return
	if "--plant" in OS.get_cmdline_user_args(): # (the game's texture not given: the check of it must fail)
		await _behind_in_water()
		print("SEE_THROUGH_%s planted" % ("FAIL" if failures else "PASS"))
		get_tree().quit(1 if failures else 0)
		return
	await _sun()
	await _smoke()
	await _thin()
	await _blended()
	await _water()
	await _glass()
	await _glass(true)
	await _round_glass()
	await _behind_in_water()
	await _behind_in_glass()
	await _sky()
	await _sparse_rays()
	await _switching()
	print("SEE_THROUGH_%s %d checks, %d failures (%s, %s)" % ["FAIL" if failures else "PASS", checks, failures, name, RenderingServer.get_video_adapter_name()])
	get_tree().quit(1 if failures else 0)


# ---- Scenes

func _stage(eye: Vector3, at: Vector3) -> void:
	if stage != null:
		stage.free()
	stage = Node3D.new()
	add_child(stage)
	var env := WorldEnvironment.new()
	env.environment = Environment.new()
	env.environment.background_mode = Environment.BG_COLOR
	env.environment.background_color = Color.BLACK
	stage.add_child(env)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees.x = -90 # (straight down: a shadow lies right under its caster)
	sun.shadow_enabled = true
	sun.light_energy = SUN
	sun.light_specular = 0.0
	stage.add_child(sun)
	camera = Camera3D.new()
	stage.add_child(camera)
	camera.look_at_from_position(eye, at)


func _mesh(mesh: Mesh, material: Material, at: Vector3) -> MeshInstance3D:
	var node := MeshInstance3D.new()
	node.mesh = mesh
	node.material_override = null
	(mesh as PrimitiveMesh).material = material
	stage.add_child(node)
	node.position = at
	return node


func _box(size: Vector3, material: Material, at: Vector3) -> MeshInstance3D:
	var box := BoxMesh.new()
	box.size = size
	return _mesh(box, material, at)


func _plane(size: Vector2, material: Material, at: Vector3) -> MeshInstance3D:
	var plane := PlaneMesh.new()
	plane.size = size
	return _mesh(plane, material, at)


func _flat(color: Color, unshaded := false) -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.albedo_color = color
	m.cull_mode = BaseMaterial3D.CULL_DISABLED
	m.specular_mode = BaseMaterial3D.SPECULAR_DISABLED
	if unshaded:
		m.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	return m


# Grey from 0 to 1 across u or v, so a pixel's value says where on it is seen.
func _ramp(along_v: bool) -> StandardMaterial3D:
	var image := Image.create(256, 256, false, Image.FORMAT_RGB8)
	for y in 256:
		for x in 256:
			var g := (y if along_v else x) / 255.0
			image.set_pixel(x, y, Color(g, g, g))
	var m := _flat(Color.WHITE, true)
	m.albedo_texture = ImageTexture.create_from_image(image)
	m.texture_repeat = false
	return m


func _global(name: StringName, type: int, value: Variant) -> void:
	if _globals.has(name):
		RenderingServer.global_shader_parameter_set(name, value)
	else:
		RenderingServer.global_shader_parameter_add(name, type, value)
		_globals[name] = true


func _set_rt(name: String, value: Variant) -> void:
	ProjectSettings.set_setting(RT + name, value)


func _shot(label: String, frames := 24) -> Image:
	for i in frames:
		await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var image := get_viewport().get_texture().get_image()
	image.convert(Image.FORMAT_RGBA8)
	if out != "" and label != "":
		image.save_png(out.path_join(label + ".png"))
	return image


# The picture's colour (as displayed) round a point of the world.
func _at(image: Image, point: Vector3) -> Color:
	var c := Vector2i(camera.unproject_position(point))
	var sum := Color(0, 0, 0)
	for y in range(-2, 3):
		for x in range(-2, 3):
			sum += image.get_pixelv(c + Vector2i(x, y))
	return sum / 25.0


func _check(what: String, ok: bool, told: String) -> void:
	checks += 1
	failures += 0 if ok else 1
	print("%s %s: %s" % ["ok  " if ok else "FAIL", what, told])


func _near(a: Color, b: Color, within: float) -> bool:
	return absf(a.r - b.r) <= within and absf(a.g - b.g) <= within and absf(a.b - b.b) <= within


func _rgb(c: Color) -> String:
	return "(%.2f %.2f %.2f)" % [c.r, c.g, c.b]


# A part of the sun's full light at two places, as light (linear).
func _share(lit: Color, seen: Color) -> Color:
	var a := lit.srgb_to_linear()
	var b := seen.srgb_to_linear()
	return Color(b.r / maxf(a.r, 0.001), b.g / maxf(a.g, 0.001), b.b / maxf(a.b, 0.001))


# ---- Checks

# With every feature off, or on with nothing to see through, the sun is the sun.
func _sun() -> void:
	_stage(Vector3(0, 9, 9), Vector3.ZERO)
	_box(Vector3(20, 1, 20), _flat(Color(0.8, 0.8, 0.8)), Vector3(0, -0.5, 0))
	_box(Vector3(2, 0.2, 2), _flat(Color.WHITE), Vector3(-3, 3, 0))
	var off := await _shot("sun_off", 60)
	var lit := _at(off, Vector3(3, 0, 1))
	var shaded := _at(off, Vector3(-3, 0, 0))
	_check("sunlight with everything off", absf(lit.r - Color(0.8 * 1.0, 0, 0).r * pow(SUN, 1.0 / 2.2)) < 0.06 and shaded.r < 0.05, "lit %s, in shadow %s" % [_rgb(lit), _rgb(shaded)])
	for feature in ["volume_shadows_traced", "thin_transmission", "glass_refraction", "water_reflection"]:
		_set_rt(feature, true)
	var on := await _shot("sun_on")
	_check("sunlight with nothing to see through", _near(_at(on, Vector3(3, 0, 1)), lit, 0.01) and _near(_at(on, Vector3(-3, 0, 0)), shaded, 0.01), "lit %s, in shadow %s" % [_rgb(_at(on, Vector3(3, 0, 1))), _rgb(_at(on, Vector3(-3, 0, 0)))])
	for feature in ["volume_shadows_traced", "thin_transmission", "glass_refraction", "water_reflection"]:
		_set_rt(feature, false)


# One puff of smoke above the ground (the protocol: RenderForwardClustered::_rt_volume_sources()).
func _smoke() -> void:
	_stage(Vector3(0, 9, 9), Vector3.ZERO)
	_box(Vector3(20, 1, 20), _flat(Color(0.8, 0.8, 0.8)), Vector3(0, -0.5, 0))
	var sheet := Image.create(16, 16, true, Image.FORMAT_RGBA8)
	sheet.fill(Color(0.8, 0.8, 0.8, 0.8)) # (premultiplied: white, eight tenths there)
	sheet.generate_mipmaps()
	var sheets := Texture2DArray.new()
	sheets.create_from_images([sheet])
	var shader := Shader.new()
	shader.code = "shader_type spatial; uniform sampler2DArray sheets; uniform vec4 grids[16];"
	var material := ShaderMaterial.new()
	material.shader = shader
	material.set_shader_parameter("sheets", sheets)
	material.set_shader_parameter("grids", [Vector4(1, 1, 1, 0)])
	var quad := QuadMesh.new()
	quad.material = material
	var puffs := MultiMesh.new()
	puffs.transform_format = MultiMesh.TRANSFORM_3D
	puffs.use_colors = true
	puffs.use_custom_data = true
	puffs.mesh = quad
	puffs.instance_count = 1
	var tint := Color(1.0, 0.5, 0.25)
	var data := PackedFloat32Array([4, 0, 0, 0, 0, 0, 1, 4, 0, 0, 0, 0, tint.r, tint.g, tint.b, 1, 0, 100, 0, 0])
	puffs.buffer = data
	var id := puffs.get_rid().get_id()
	_global(&"rt_volume", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(20, 0.4, 16, 1000))
	_global(&"rt_volume_kinds", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, -1, -1, -1))
	_global(&"rt_volume_shares", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(1, 0, 0, 0))
	_global(&"rt_volume_source", RenderingServer.GLOBAL_VAR_TYPE_IVEC2, Vector2i(id & 0xFFFFFFFF, (id >> 32) & 0xFFFFFFFF))
	var off := await _shot("smoke_off")
	_set_rt("volume_shadows_traced", true)
	for i in 8:
		await get_tree().process_frame
		puffs.buffer = data
	var on := await _shot("smoke_on")
	var scatter: float = ProjectSettings.get_setting(RT + "volume_shadows_scatter")
	var least: float = ProjectSettings.get_setting(RT + "volume_shadows_floor")
	var want := Color(maxf(0.2 + 0.8 * tint.r * scatter, least), maxf(0.2 + 0.8 * tint.g * scatter, least), maxf(0.2 + 0.8 * tint.b * scatter, least))
	var got := _share(_at(off, Vector3.ZERO), _at(on, Vector3.ZERO))
	_check("light through smoke", _near(got, want, 0.05), "got %s, worked out %s" % [_rgb(got), _rgb(want)])
	var beside := _share(_at(off, Vector3(5, 0, 0)), _at(on, Vector3(5, 0, 0)))
	_check("light beside the smoke", _near(beside, Color.WHITE, 0.03), _rgb(beside))
	_set_rt("volume_shadows_traced", false)
	_global(&"rt_volume_source", RenderingServer.GLOBAL_VAR_TYPE_IVEC2, Vector2i.ZERO)


# A cloth (backlight) and a leaf with a hole (alpha scissor), above the ground.
func _thin() -> void:
	_stage(Vector3(0, 9, 9), Vector3.ZERO)
	_box(Vector3(20, 1, 20), _flat(Color(0.8, 0.8, 0.8)), Vector3(0, -0.5, 0))
	var passes := Color(0.9, 0.5, 0.2)
	var cloth := _flat(Color.WHITE)
	cloth.backlight_enabled = true
	cloth.backlight = passes
	_many(_plane(Vector2(3, 3), cloth, Vector3(-4, 3, 0)))
	var holed := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	holed.fill(Color.WHITE)
	holed.fill_rect(Rect2i(0, 0, 32, 64), Color(1, 1, 1, 0)) # (its left half is cut away)
	var leaf := _flat(Color.WHITE)
	leaf.backlight_enabled = true
	leaf.backlight = passes
	leaf.albedo_texture = ImageTexture.create_from_image(holed)
	leaf.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR
	_plane(Vector2(4, 4), leaf, Vector3(1, 3, 0))
	var solid := _flat(Color.WHITE)
	_plane(Vector2(2, 2), solid, Vector3(5, 3, 0))
	var off := await _shot("thin_off", 60)
	_set_rt("thin_transmission", true)
	var on := await _shot("thin_on", 60)
	var lit := _at(off, Vector3(0, 0, 4))
	var want := passes.srgb_to_linear()
	var dark := _share(lit, _at(off, Vector3(-4, 0, 0)))
	var cloth_got := _share(lit, _at(on, Vector3(-4, 0, 0)))
	_check("light through cloth, off", dark.r < 0.02, _rgb(dark))
	_check("light through cloth (a multimesh)", _near(cloth_got, want, 0.05), "got %s, worked out %s" % [_rgb(cloth_got), _rgb(want)])
	var leaf_got := _share(lit, _at(on, Vector3(2, 0, 0)))
	_check("light through a leaf", _near(leaf_got, want, 0.05), "got %s, worked out %s" % [_rgb(leaf_got), _rgb(want)])
	var hole := _share(lit, _at(on, Vector3(0, 0, 0)))
	_check("light through the leaf's hole", _near(hole, Color.WHITE, 0.04), _rgb(hole))
	var hard := _share(lit, _at(on, Vector3(5, 0, 0)))
	_check("a solid caster's shadow stays", hard.r < 0.02, _rgb(hard))
	_set_rt("thin_transmission", false)


# Stained glass: a blended pane with the parameter rt_transmittance.
func _blended() -> void:
	_stage(Vector3(0, 9, 9), Vector3.ZERO)
	_box(Vector3(20, 1, 20), _flat(Color(0.8, 0.8, 0.8)), Vector3(0, -0.5, 0))
	var passes := Color(0.3, 0.6, 1.0)
	var shader := Shader.new()
	shader.code = "shader_type spatial; render_mode blend_mix, cull_disabled; uniform vec4 rt_transmittance : source_color; void fragment() { ALBEDO = rt_transmittance.rgb; ALPHA = 0.1; SPECULAR = 0.0; }"
	var pane := ShaderMaterial.new()
	pane.shader = shader
	pane.set_shader_parameter("rt_transmittance", passes)
	_plane(Vector2(3, 3), pane, Vector3(0, 3, 0))
	var off := await _shot("stained_off")
	_set_rt("thin_transmission", true)
	var on := await _shot("stained_on")
	var got := _share(_at(off, Vector3.ZERO), _at(on, Vector3.ZERO))
	_check("light through stained glass", _near(got, passes.srgb_to_linear(), 0.06), "got %s, worked out %s" % [_rgb(got), _rgb(passes.srgb_to_linear())])
	_set_rt("thin_transmission", false)


# Still water at y = 0 over a sea bed whose grey says how far off it is, with a red block above.
func _water() -> void:
	_stage(Vector3(0, 0.8, 6), Vector3(0, -0.4, -2))
	_plane(Vector2(40, 40), _ramp(true), Vector3(0, -1, 0))
	_box(Vector3(3, 2, 2), _flat(Color(1, 0, 0), true), Vector3(0, 1.3, -3))
	_global(&"rt_water", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 9.8, 1))
	_global(&"rt_water_look", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(1.333, 0, 1, 1))
	_global(&"rt_water_deep", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 0, 0))
	_global(&"rt_water_band0", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0.5, 0, 0, 0))
	var off := await _shot("water_off", 40)
	# Where the block's mirror image is: the ray to the point under the water as far as (0, 1.2, -2) is over it.
	var eye := camera.position
	var under := Vector3(0, -1.2, -2)
	var dir := (under - eye).normalized()
	var p := eye + dir * (eye.y / -dir.y)
	_set_rt("water_refraction", true)
	var refracted := await _shot("water_refracted")
	var r := _refract(dir, Vector3.UP, 1.0 / 1.333)
	var straight_v := (eye.z + dir.z * ((eye.y + 1.0) / -dir.y) + 20.0) / 40.0
	var bent_v := (p.z + r.z * (1.0 / -r.y) + 20.0) / 40.0
	var got_off := _at(off, p).g
	var got_bent := _at(refracted, p).g
	_check("the sea bed straight", absf(got_off - straight_v) < 0.02, "got %.3f, worked out %.3f" % [got_off, straight_v])
	_check("the sea bed through water", absf(got_bent - bent_v) < 0.02, "got %.3f, worked out %.3f (straight %.3f)" % [got_bent, bent_v, straight_v])
	_set_rt("water_refraction", false)
	_set_rt("water_reflection", true)
	var mirrored := await _shot("water_mirrored")
	var f0 := pow(0.333 / 2.333, 2.0)
	var share := f0 + (1.0 - f0) * pow(1.0 + dir.y, 5.0)
	var below := _at(off, p).srgb_to_linear()
	var want := (below * (1.0 - share) + Color(1, 0, 0) * share).linear_to_srgb()
	var got := _at(mirrored, p)
	_check("the water's reflection", _near(got, want, 0.04) and got.r - got.g > 0.1, "got %s, worked out %s (off %s)" % [_rgb(got), _rgb(want), _rgb(_at(off, p))])
	_set_rt("water_reflection", false)
	_global(&"rt_water", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 9.8, 0))


# A thick slab of clear glass, turned, before a wall whose grey says where along it is seen.
func _glass(many := false) -> void:
	_stage(Vector3(0, 0, 8), Vector3(0, 0, -4))
	var wall := _plane(Vector2(10, 10), _ramp(false), Vector3(0, 0, -4))
	wall.rotation_degrees.x = 90
	var material := _flat(Color(1, 1, 1, 0))
	material.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	RenderingServer.material_set_param(material.get_rid(), &"rt_glass_ior", 1.5)
	RenderingServer.material_set_param(material.get_rid(), &"rt_transmittance", Color.WHITE)
	var slab: Node3D = _box(Vector3(6, 6, 2), material, Vector3(0, 0, 1))
	slab.rotation_degrees.y = 50
	if many:
		slab = _many(slab)
	var off := await _shot("glass_off", 40)
	_set_rt("glass_refraction", true)
	var on := await _shot("glass_on_many" if many else "glass_on", 40)
	var normal := slab.basis.z
	var dir := Vector3(0, 0, -1)
	var inside := _refract(dir, normal, 1.0 / 1.5)
	var entry := slab.position + dir * (1.0 / dir.dot(normal)) # (on the near face, along the middle ray)
	var leaves := entry + inside * (2.0 / absf(inside.dot(normal)))
	var shift := leaves.x
	var straight := _at(off, Vector3(0, 0, -4)).g
	var bent := _unmirror(_at(on, Vector3(0, 0, -4)), -dir.dot(normal), 1.5).g
	_check("through a glass slab" + (" of a multimesh" if many else ""), absf((bent - straight) * 10.0 - shift) < 0.2 and absf(shift) > 0.5, "the wall shifts %.2f, worked out %.2f" % [(bent - straight) * 10.0, shift])
	_set_rt("glass_refraction", false)


func _refract(d: Vector3, n: Vector3, eta: float) -> Vector3:
	var c := d.dot(n)
	return eta * d - (eta * c + sqrt(1.0 - eta * eta * (1.0 - c * c))) * n


# The same thing as a multimesh of one.
func _many(node: MeshInstance3D) -> Node3D:
	var many := MultiMesh.new()
	many.transform_format = MultiMesh.TRANSFORM_3D
	many.mesh = node.mesh
	many.instance_count = 1
	many.set_instance_transform(0, node.transform)
	var shown := MultiMeshInstance3D.new()
	shown.multimesh = many
	stage.add_child(shown)
	var place := Node3D.new() # (for its transform)
	stage.add_child(place)
	place.transform = node.transform
	node.free()
	return place


func _mirror_share(cosine: float, ior: float) -> float:
	var f0 := pow((ior - 1.0) / (ior + 1.0), 2.0)
	return f0 + (1.0 - f0) * pow(1.0 - cosine, 5.0)


# A displayed colour without the black its glass mirrors.
func _unmirror(c: Color, cosine: float, ior: float) -> Color:
	var linear := c.srgb_to_linear() * (1.0 / (1.0 - _mirror_share(cosine, ior)))
	linear.a = 1.0
	return linear.linear_to_srgb()


func _clear(ior: float) -> StandardMaterial3D:
	var material := _flat(Color(1, 1, 1, 0))
	material.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	RenderingServer.material_set_param(material.get_rid(), &"rt_glass_ior", ior)
	return material


# A ball of glass before a wall mostly off the screen: smooth (not its triangles' facets), and what is seen in it
# off the screen is the wall, drawn nowhere.
func _round_glass() -> void:
	_stage(Vector3(0, 0, 8), Vector3(0, 0, -4))
	camera.fov = 14.0 # (at the wall the screen shows 1.5 up and 2.6 to each side)
	var wall := _plane(Vector2(20, 20), _ramp(false), Vector3(0, 0, -4))
	wall.rotation_degrees.x = 90
	var ball := SphereMesh.new()
	ball.radius = 1.0
	ball.height = 2.0
	_mesh(ball, _clear(1.5), Vector3.ZERO)
	_set_rt("glass_refraction", true)
	var on := await _shot("ball", 40)
	_set_rt("glass_refraction", false)
	var worst := 0.0
	var told := ""
	var off_screen := 0
	for i in range(-6, 7):
		var aim := Vector3(i * 0.15, 0, 0)
		var dir := (aim - camera.position).normalized()
		var b := camera.position.dot(dir)
		var entry := camera.position + dir * (-b - sqrt(b * b - camera.position.length_squared() + 1.0))
		var inside := _refract(dir, entry, 1.0 / 1.5)
		var leaves := entry + inside * (-2.0 * entry.dot(inside))
		var out := _refract(inside, -leaves, 1.5)
		var wall_x := leaves.x + out.x * ((-4.0 - leaves.z) / out.z)
		var want := wall_x / 20.0 + 0.5
		# Near the rim the ball's near side mirrors the wall too, by its share.
		var mirrored := 0.0
		var mirror := dir - entry * (2.0 * dir.dot(entry))
		if mirror.z < 0.0:
			var mirror_x := entry.x + mirror.x * ((-4.0 - entry.z) / mirror.z)
			if absf(mirror_x) < 10.0:
				mirrored = mirror_x / 20.0 + 0.5
		var share := _mirror_share(-dir.dot(entry), 1.5)
		var seen := Color(want, want, want).srgb_to_linear() * (1.0 - share) + Color(mirrored, mirrored, mirrored).srgb_to_linear() * share
		want = seen.linear_to_srgb().g
		var got := _at(on, aim).g
		if not camera.is_position_in_frustum(Vector3(wall_x, 0, -4)) and absf(wall_x) < 9.5:
			off_screen += 1
		if absf(wall_x) < 9.5:
			worst = maxf(worst, absf(got - want))
			told += " %.2f/%.2f" % [got, want]
	_check("a ball of glass, smooth, and the wall off screen in it", worst < 0.03 and off_screen >= 2, "%d off screen, furthest out by %.3f; got/worked out%s" % [off_screen, worst, told])


# The camera looks down at water; a red box is above and behind it.
func _behind_in_water() -> void:
	_stage(Vector3(0, 4, 0), Vector3(0, 0, -0.01))
	_plane(Vector2(40, 40), _flat(Color(0.2, 0.2, 0.2), true), Vector3(0, -1, 0))
	_box(Vector3(6, 1, 6), _flat(Color(1, 0, 0), true), Vector3(0, 9, 0))
	_global(&"rt_water", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 9.8, 1))
	_global(&"rt_water_look", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(2.4, 0, 1, 1))
	_global(&"rt_water_deep", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 0, 0))
	_global(&"rt_water_band0", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0.5, 0, 0, 0))
	var off := await _shot("behind_water_off", 40)
	_set_rt("water_reflection", true)
	var on := await _shot("behind_water_on")
	_set_rt("water_reflection", false)
	var at := Vector3(0, 0, -0.1)
	var share := _mirror_share(1.0, 2.4)
	var want := (_at(off, at).srgb_to_linear() * (1.0 - share) + Color(1, 0, 0) * share).linear_to_srgb()
	var got := _at(on, at)
	_check("a box behind the camera, in the water", _near(got, want, 0.04) and got.r - got.g > 0.1, "got %s, worked out %s (off %s)" % [_rgb(got), _rgb(want), _rgb(_at(off, at))])
	# The same handed to the game's own water shader: in its texture, and the picture left alone.
	var device := RenderingServer.get_rendering_device()
	var format := RDTextureFormat.new()
	format.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
	format.width = get_viewport().size.x
	format.height = get_viewport().size.y
	format.usage_bits = RenderingDevice.TEXTURE_USAGE_STORAGE_BIT | RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_TO_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	var rid := device.texture_create(format, RDTextureView.new())
	var mirror := Texture2DRD.new()
	mirror.texture_rd_rid = rid
	if not "--plant" in OS.get_cmdline_user_args():
		_global(&"rt_water_mirror", RenderingServer.GLOBAL_VAR_TYPE_SAMPLER2D, mirror)
	_set_rt("water_reflection", true)
	on = await _shot("behind_water_handed")
	var held := Image.create_from_data(format.width, format.height, false, Image.FORMAT_RGBAH, device.texture_get_data(rid, 0))
	var c := held.get_pixelv(Vector2i(camera.unproject_position(at)))
	_set_rt("water_reflection", false)
	await _shot("behind_water_handed_off")
	held = Image.create_from_data(format.width, format.height, false, Image.FORMAT_RGBAH, device.texture_get_data(rid, 0))
	_global(&"rt_water_mirror", RenderingServer.GLOBAL_VAR_TYPE_SAMPLER2D, null)
	_check("the same, handed to the game's water", c.is_equal_approx(Color(1, 0, 0, 1)) and _near(_at(on, at), _at(off, at), 0.01) and held.is_invisible(), "handed %s, the picture %s (off %s), then cleared %s" % [c, _rgb(_at(on, at)), _rgb(_at(off, at)), held.is_invisible()])
	await get_tree().process_frame
	mirror.texture_rd_rid = RID()
	device.free_rid(rid)
	_global(&"rt_water", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 9.8, 0))


# A pane of dense glass facing the camera; behind the camera a sunlit box, green on one side and blue on the other.
func _behind_in_glass() -> void:
	_stage(Vector3(0, 0, 8), Vector3.ZERO)
	var sun: DirectionalLight3D
	for node in stage.get_children():
		if node is DirectionalLight3D:
			sun = node
	sun.rotation_degrees = Vector3(-30, 180, 0) # (its light goes toward +z and down)
	var sides := Image.create(64, 64, false, Image.FORMAT_RGB8)
	sides.fill(Color(0, 1, 0))
	sides.fill_rect(Rect2i(0, 0, 32, 64), Color(0, 0, 1))
	var painted := _flat(Color.WHITE)
	painted.albedo_texture = ImageTexture.create_from_image(sides)
	var board := _plane(Vector2(8, 8), painted, Vector3(0, 0, 14))
	board.rotation_degrees.x = -90 # (faces -z)
	var painted_left := (board.basis * Vector3(-1, 0, 0)).x # (u = 0, blue, is on this side)
	_box(Vector3(6, 6, 0.5), _clear(2.4), Vector3.ZERO)
	var off := await _shot("behind_glass_off", 40)
	_set_rt("glass_refraction", true)
	var on := await _shot("behind_glass_on")
	_set_rt("glass_refraction", false)
	# The mirrored ray to x = 2 on the board goes by x = 2 * 8 / (8 + 14) on the pane.
	var x := 2.0 * 7.75 / (7.75 + 13.75)
	var ok := true
	var told := ""
	var lit := SUN * cos(deg_to_rad(30.0))
	for side: float in [-1.0, 1.0]:
		var dir := (Vector3(x * side, 0, 0.25) - camera.position).normalized()
		var share := _mirror_share(-dir.z, 2.4)
		var blue := side * painted_left > 0.0
		var want := (Color(0, 0, 1) if blue else Color(0, 1, 0)) * (lit * share)
		want.a = 1.0
		want = want.linear_to_srgb()
		var got := _at(on, Vector3(x * side, 0, 0.25))
		ok = ok and _near(got, want, 0.05)
		told += " got %s, worked out %s;" % [_rgb(got), _rgb(want)]
	_check("a painted, sunlit board behind the camera, in the glass", ok, told + " off %s" % _rgb(_at(off, Vector3(x, 0, 0.25))))


# A sky not on screen, in the water: its colour says which way it lies.
func _sky() -> void:
	_stage(Vector3(0, 3, 0), Vector3(0, 0, -4))
	for node in stage.get_children():
		if node is WorldEnvironment:
			var shader := Shader.new()
			shader.code = "shader_type sky; void sky() { COLOR = pow(EYEDIR * 0.4 + 0.5, vec3(2.2)); }"
			var material := ShaderMaterial.new()
			material.shader = shader
			node.environment.sky = Sky.new()
			node.environment.sky.sky_material = material
			node.environment.background_mode = Environment.BG_SKY
			node.environment.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
			node.environment.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	_plane(Vector2(60, 60), _flat(Color(0.0, 0.0, 0.0), true), Vector3(0, -1, 0))
	_global(&"rt_water", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 9.8, 1))
	_global(&"rt_water_look", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(2.4, 0, 1, 1))
	_set_rt("water_reflection", true)
	var on := await _shot("sky_in_water", 60)
	_set_rt("water_reflection", false)
	_global(&"rt_water", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 9.8, 0))
	var ok := true
	var told := ""
	for x: float in [-2.0, 2.0]:
		var at := Vector3(x, 0, -4)
		var dir := (at - camera.position).normalized()
		var up := Vector3(dir.x, -dir.y, dir.z)
		var sky := Color(pow(up.x * 0.4 + 0.5, 2.2), pow(up.y * 0.4 + 0.5, 2.2), pow(up.z * 0.4 + 0.5, 2.2))
		var want := (sky * _mirror_share(-dir.y, 2.4))
		want.a = 1.0
		want = want.linear_to_srgb()
		var got := _at(on, at)
		ok = ok and _near(got, want, 0.04)
		told += " got %s, worked out %s;" % [_rgb(got), _rgb(want)]
	_check("the sky off screen, in the water", ok, told)


# The smoke, cloth and leaf again, with the denoiser tracing the sun for a quarter of the pixels a frame.
func _sparse_rays() -> void:
	ProjectSettings.set_setting("rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser", true)
	ProjectSettings.set_setting("rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser_ray_divisor", 4)
	print("(sun rays for a quarter of the pixels:)")
	await _smoke()
	await _thin()
	ProjectSettings.set_setting("rendering/lights_and_shadows/directional_shadow/ray_traced_denoiser", false)


# Features switched while the game runs: what cast a shadow still casts it. With water or glass traced, everything off
# screen joins what rays can hit, and leaves it again: many instances come and go, and nothing on screen moves.
func _switching() -> void:
	_stage(Vector3(0, 9, 9), Vector3.ZERO)
	_box(Vector3(20, 1, 20), _flat(Color(0.8, 0.8, 0.8)), Vector3(0, 0.5, 0))
	_box(Vector3(2, 0.2, 2), _flat(Color.WHITE), Vector3(-3, 4, 0))
	# A tree's leaves: cut out, and moved by their shader.
	var shader := Shader.new()
	shader.code = "shader_type spatial; render_mode cull_disabled; uniform sampler2D leaves : source_color; void vertex() { VERTEX.x += sin(TIME) * 0.02; } void fragment() { ALBEDO = vec3(0.2, 0.5, 0.2); ALPHA = texture(leaves, UV).a; ALPHA_SCISSOR_THRESHOLD = 0.5; }"
	var leaves := ShaderMaterial.new()
	leaves.shader = shader
	_plane(Vector2(2, 2), leaves, Vector3(3, 4, 0))
	var mesh := BoxMesh.new()
	mesh.size = Vector3(3, 12, 3)
	mesh.material = _flat(Color.WHITE)
	seed(1)
	var crowd: Array[MeshInstance3D] = []
	for i in 1200:
		var node := MeshInstance3D.new()
		node.mesh = mesh
		stage.add_child(node)
		crowd.append(node)
		node.position = Vector3((i % 40 - 20) * 12.0, randf_range(-5, 5), 120 + i / 40 * 12.0)
	_global(&"rt_water", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 9.8, 1))
	var places := [Vector3(-3, 1, 0), Vector3(3, 1, 0)]
	var ok := true
	var told := ""
	const TRACED := "rendering/lights_and_shadows/directional_shadow/ray_traced"
	for step: String in ["traced", "map", "traced", "water", "traced", "glass", "traced", "water", "map", "traced", "water", "traced"]:
		ProjectSettings.set_setting(TRACED, step != "map")
		_set_rt("water_reflection", step == "water")
		_set_rt("glass_refraction", step == "glass")
		var seen := await _shot("switch_" + step, 50)
		told += " " + step
		for at: Vector3 in places:
			var share := _share(_at(seen, Vector3(0, 1, 3)), _at(seen, at)).g
			ok = ok and share < 0.1
			told += " %.2f" % share
	_check("shadows while features are switched", ok, "light under a slab and a tree's leaves:" + told)
	# Things scaled to nothing, flat or to a line while rays can hit them. Whether the fault shows depends on how the
	# boxes fall, and a full build heals it: several layouts, each built anew before its things shrink.
	ok = true
	told = ""
	ProjectSettings.set_setting(TRACED, true)
	_set_rt("water_reflection", true)
	var sizes := {"nothing": Vector3.ZERO, "flat": Vector3(1, 0, 1), "line": Vector3(0, 1, 0)}
	for what: String in sizes:
		var lost := 0
		for layout in 8:
			seed(layout)
			for i in crowd.size():
				crowd[i].scale = Vector3.ONE
				crowd[i].position = Vector3((i % 40 - 20) * 12.0, randf_range(-5, 5), 120 + i / 40 * 12.0) if layout % 2 == 0 else Vector3(randf_range(-240, 240), randf_range(-5, 5), randf_range(100, 480))
			_set_rt("tlas_stable_slots", false)
			await _shot("", 3)
			_set_rt("tlas_stable_slots", true)
			await _shot("", 6)
			for node in crowd:
				node.scale = sizes[what]
			var seen := await _shot("", 12)
			var lit := places.filter(func(at: Vector3) -> bool: return _share(_at(seen, Vector3(0, 1, 3)), _at(seen, at)).g >= 0.1)
			lost += 1 if lit else 0
		ok = ok and lost == 0
		told += " %s %d;" % [what, lost]
	_check("shadows while others are scaled to nothing, flat or to a line", ok, "lost in so many of 8 layouts:" + told)
	_set_rt("water_reflection", false)
	_set_rt("glass_refraction", false)
	_global(&"rt_water", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(0, 0, 9.8, 0))
