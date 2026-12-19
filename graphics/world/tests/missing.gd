extends SceneTree
# Does a crowd ever leave a unit out? Draws 1,200 units, many of them small or thin, as a crowd and as plain models, and asks of each
# one in view whether the crowd drew it. Near, far off, at the picture's edge, with the simpler shapes, and where the crowd is moved.
#   engine --path . --script res://tests/missing.gd [-- sabotage] [out=FOLDER]

const Shapes := preload("res://examples/shapes.gd")
var crowd: CommandCrowd
var plain: Node3D
var camera: Camera3D
var stage: Node3D
var units := [] # [place, size, name]
var bad := 0
var out := ""


func _initialize() -> void:
	if RenderingServer.get_rendering_device() != null:
		print("WORLD_METHOD ", RenderingServer.get_current_rendering_method(), " ", RenderingServer.get_current_rendering_driver_name().to_lower())
	run.call_deferred()


func wait(n: int) -> void:
	for i in n:
		await process_frame


func one(mesh: Mesh, material: Material) -> Node3D:
	var n := Node3D.new()
	var m := MeshInstance3D.new()
	m.name = "Body"
	m.mesh = mesh
	m.set_surface_override_material(0, material)
	n.add_child(m)
	m.position.y = mesh.get_aabb().size.y / 2 - mesh.get_aabb().get_center().y
	return n


func models() -> Dictionary:
	var paint := StandardMaterial3D.new()
	paint.albedo_color = Color(0.9, 0.2, 0.1)
	var both := paint.duplicate()
	both.cull_mode = BaseMaterial3D.CULL_DISABLED
	var spindle := CylinderMesh.new()
	spindle.top_radius = 0.0
	spindle.bottom_radius = 0.05
	spindle.height = 1.6
	var plate := CylinderMesh.new()
	plate.top_radius = 0.6
	plate.bottom_radius = 0.6
	plate.height = 0.02
	var sheet := PlaneMesh.new() # no thickness, and must be seen from behind
	sheet.size = Vector2(1, 1)
	sheet.orientation = PlaneMesh.FACE_Z
	sheet.subdivide_width = 12
	sheet.subdivide_depth = 12
	var ball := SphereMesh.new()
	ball.radius = 0.15
	ball.height = 0.3
	var s := Shapes.new()
	s.begin()
	for i in 4: # a mast of thin struts
		var a := Vector3(cos(i * PI / 2), 0, sin(i * PI / 2)) * 0.3
		var b := Vector3(cos((i + 1) * PI / 2), 0, sin((i + 1) * PI / 2)) * 0.3
		s.drum(a, a * 0.4 + Vector3.UP * 2, 0.02, 0.02, Color.RED)
		for j in 4:
			var y := Vector3.UP * j * 0.5
			s.drum(a * (1 - j * 0.15) + y, b * (1 - j * 0.15 - 0.15) + y + Vector3.UP * 0.5, 0.015, 0.015, Color.RED)
	return {"spindle": one(spindle, paint), "plate": one(plate, paint), "sheet": one(sheet, both), "ball": one(ball, paint),
			"mast": one(s.done(), paint), "tank": Shapes.new().tank()}


func run() -> void:
	var sabotage := false
	for a in OS.get_cmdline_user_args():
		sabotage = sabotage or a == "sabotage"
		out = a.substr(4) if a.begins_with("out=") else out
	if out != "":
		DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(out))
	var e := Environment.new()
	e.background_mode = Environment.BG_COLOR
	e.background_color = Color(0, 0.35, 0)
	e.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	e.ambient_light_color = Color.WHITE
	e.ambient_light_energy = 1.0
	var w := WorldEnvironment.new()
	w.environment = e
	root.add_child(w)
	camera = Camera3D.new()
	camera.fov = 45
	root.add_child(camera)
	stage = Node3D.new()
	root.add_child(stage)
	crowd = CommandCrowd.new()
	stage.add_child(crowd)
	plain = Node3D.new()
	stage.add_child(plain)
	var kinds := models()
	var names := kinds.keys()
	var number := {}
	for k in names:
		number[k] = crowd.add_kind(kinds[k])
	var rng := RandomNumberGenerator.new()
	rng.seed = 6
	for i in 1200:
		var name: String = "tank" if i % 2 == 0 else names[(i / 2) % 5]
		var t := Transform3D(Basis(Vector3.UP, rng.randf() * TAU), Vector3((i % 40 - 20) * 3.6, 0, (i / 40 - 15) * 3.6))
		crowd.add(number[name], t)
		var copy: Node3D = kinds[name].duplicate()
		copy.transform = t
		plain.add_child(copy)
		var box := AABB()
		for m: MeshInstance3D in copy.find_children("*", "MeshInstance3D", true, false):
			var in_unit := Transform3D()
			var n: Node3D = m
			while n != copy:
				in_unit = n.transform * in_unit
				n = n.get_parent()
			box = box.merge(in_unit * m.get_aabb())
		units.append([t, box, name])
	if sabotage:
		crowd.set_changeover(120, 60)
	await wait(5)
	await look("near", Vector3(0, 5, 9), Vector3(0, 0, 0))
	await look("middling", Vector3(3, 22, 26), Vector3(0, 0, 0))
	await look("far", Vector3(0, 75, 60), Vector3(0, 0, 0))
	await look("straight-down", Vector3(1, 30, 0.1), Vector3(1, 0, 0))
	camera.fov = 100
	await look("wide-lens", Vector3(0, 6, 0), Vector3(0, 1, -10))
	camera.fov = 45
	camera.keep_aspect = Camera3D.KEEP_WIDTH
	await look("width-kept", Vector3(0, 5, 9), Vector3(0, 0, 0))
	camera.keep_aspect = Camera3D.KEEP_HEIGHT
	crowd.set_detail(1e9, 0)
	await look("middle-shapes", Vector3(0, 9, 12), Vector3(0, 0, 0))
	crowd.set_detail(1e9, 1e9)
	await look("far-shapes", Vector3(0, 9, 12), Vector3(0, 0, 0))
	crowd.set_detail(110, 36)
	stage.transform = Transform3D(Basis(Vector3.UP, 0.5).scaled(Vector3.ONE * 8), Vector3(500, 40, -300))
	await look("moved-and-scaled", stage.transform * Vector3(0, 12, 16), stage.transform * Vector3.ZERO)
	stage.transform = Transform3D.IDENTITY
	root.content_scale_mode = Window.CONTENT_SCALE_MODE_DISABLED
	root.size = Vector2i(600, 900)
	camera.look_at_from_position(Vector3(0, 12, 16), Vector3.ZERO)
	await wait(6)
	root.size = Vector2i(1600, 900)
	await look("window-widened", Vector3(0, 12, 16), Vector3.ZERO)
	await flung()
	await scaled()
	for k in kinds.values():
		k.free()
	print("MISSING_%s%s" % ["PASS" if bad == 0 else "FAIL", " (sabotaged)" if sabotage else ""])
	quit(1 if bad else 0)


func shot() -> Image:
	await wait(4)
	RenderingServer.force_draw()
	RenderingServer.force_draw()
	var i := root.get_texture().get_image()
	i.convert(Image.FORMAT_RGB8)
	return i


func look(what: String, from: Vector3, at: Vector3) -> void:
	camera.look_at_from_position(from, at)
	crowd.hide()
	plain.show()
	var real: Image = await shot()
	crowd.show()
	plain.hide()
	var ours: Image = await shot()
	if out != "":
		real.save_png("%s/missing-%s-plain.png" % [out, what])
		ours.save_png("%s/missing-%s-crowd.png" % [out, what])
	var a := real.get_data()
	var b := ours.get_data()
	var wide := real.get_width()
	var high := real.get_height()
	var seen := 0
	var gone := {}
	for u in units:
		var rect := Rect2()
		var first := true
		var behind := false
		for c in 8:
			var p: Vector3 = stage.global_transform * (u[0] * u[1].get_endpoint(c))
			if camera.is_position_behind(p):
				behind = true
				break
			var q := camera.unproject_position(p)
			rect = Rect2(q, Vector2.ZERO) if first else rect.expand(q)
			first = false
		if behind:
			continue
		var r := Rect2i(rect.grow(1)).intersection(Rect2i(0, 0, wide, high))
		if r.get_area() == 0 or r.get_area() > 200000:
			continue
		var n := 0
		var m := 0
		for y in range(r.position.y, r.end.y):
			for x in range(r.position.x, r.end.x):
				var i := (y * wide + x) * 3
				n += int(a[i] > 45 or a[i + 2] > 45)
				m += int(b[i] > 45 or b[i + 2] > 45)
		if n < 5: # nothing to speak of in view
			continue
		seen += 1
		if m < n * 0.4:
			gone[u[2]] = gone.get(u[2], 0) + 1
	if seen < 10 or gone.size() > 0:
		bad += 1
	print("%s missing/%s: %d units in view, missing %s" % ["PASS" if seen >= 10 and gone.is_empty() else "FAIL", what, seen, gone if gone.size() else "none"])


# Units whose places are out of view, but whose parts a game has moved into it.
func flung() -> void:
	var model := Shapes.new().tank()
	var k := crowd.add_kind(model)
	crowd.clear()
	crowd.show()
	plain.hide()
	camera.look_at_from_position(Vector3(0, 12, 16), Vector3.ZERO)
	var empty: Image = await shot()
	var ids := PackedInt32Array([crowd.add(k, Transform3D(Basis(), Vector3(-60, 0, 0)))])
	var places := PackedFloat32Array()
	for name in crowd.get_parts(k):
		var t: Transform3D = model.get_node(name).transform
		if not "/" in name:
			t.origin.x += 60
		places.append_array([t.basis.x.x, t.basis.y.x, t.basis.z.x, t.origin.x, t.basis.x.y, t.basis.y.y, t.basis.z.y, t.origin.y, t.basis.x.z, t.basis.y.z, t.basis.z.z, t.origin.z])
	crowd.set_poses(ids, places)
	var full: Image = await shot()
	var n := count(empty, full)
	print("%s missing/moved-parts: %d pixels of a unit whose parts are far from its place" % ["PASS" if n > 2000 else "FAIL", n])
	bad += int(n <= 2000)
	crowd.clear()
	model.free()


func count(a: Image, b: Image) -> int:
	var p := a.get_data()
	var q := b.get_data()
	var n := 0
	for i in range(0, p.size(), 3):
		n += int(absi(p[i] - q[i]) + absi(p[i + 1] - q[i + 1]) + absi(p[i + 2] - q[i + 2]) > 30)
	return n


# A model eight times the size, from eight times as far, in a world of eight units a metre, must look the same.
func scaled() -> void:
	var pictures := []
	for units_ in [1.0, 8.0, 8.0]:
		CommandWorld.set_metre(units_ if pictures.size() < 2 else 1.0)
		var model := Shapes.new().tank()
		var look_ := CommandModelMaterial.from(Shapes.surface())
		look_.set_mask(CommandModelMaterial.MASK_VERTEX_ALPHA)
		look_.set_wear(0.7, 1.5)
		for m: MeshInstance3D in model.find_children("*", "MeshInstance3D", true, false):
			m.set_surface_override_material(0, look_)
		(model.get_child(0) as Node3D).scale = Vector3.ONE * units_
		crowd.clear()
		var id := crowd.add(crowd.add_kind(model), Transform3D.IDENTITY)
		crowd.set_damage(id, 0.5)
		model.free()
		camera.far = 4000
		camera.look_at_from_position(Vector3(2, 2.5, 3.5) * units_, Vector3(0, 0.5, 0) * units_)
		pictures.append(await shot())
	CommandWorld.set_metre(1.0)
	var same := count(pictures[0], pictures[1])
	var other := count(pictures[0], pictures[2])
	var good := same * 5 < other and other > 5000
	bad += int(not good)
	print("%s scale: %d pixels differ with the scale set, %d without it" % ["PASS" if good else "FAIL", same, other])
