extends SceneTree
# What can be checked without drawing: engine --headless --path . --script res://tests/sums.gd

const Shapes := preload("res://examples/shapes.gd")
var bad := 0
var good := 0


func _initialize() -> void:
	run.call_deferred()


func check(what: String, ok: bool) -> void:
	print(("PASS " if ok else "FAIL ") + what)
	if ok:
		good += 1
	else:
		bad += 1


func near(a: Transform3D, b: Transform3D, far := 0.01) -> bool:
	return a.origin.distance_to(b.origin) < far and a.basis.x.distance_to(b.basis.x) < far and a.basis.y.distance_to(b.basis.y) < far


func run() -> void:
	motion()
	crowd()
	whole_poses()
	skin()
	far_shapes()
	ground()
	water()
	await picture()
	await icons()
	fog()
	covers()
	air()
	bodies()
	far_people()
	print("SUMS_%s %d passed, %d failed" % ["PASS" if bad == 0 else "FAIL", good, bad])
	quit(1 if bad else 0)


# Where the model's own nodes put a part at a time, by Godot's player.
func played(model: Node3D, at: float, path: String) -> Transform3D:
	var player: AnimationPlayer = model.find_children("*", "AnimationPlayer", true, false)[0]
	player.play("walk")
	player.seek(at, true)
	var n: Node3D = model.get_node(path)
	var t := Transform3D.IDENTITY
	while n != model:
		t = n.transform * t
		n = n.get_parent()
	return t


func walker() -> Node3D:
	return Shapes.through_gltf(Shapes.new().walker(), Shapes.walk_animation(), "walk")


func motion() -> void:
	var model := walker()
	root.add_child(model)
	var m := CommandMotion.bake(model, "walk", 32.0, true)
	check("motion: one step for each 1/32 s", m.get_steps() == 32 and absf(m.get_seconds() - 1.0) < 1e-4)
	check("motion: 16 bytes a part a step", m.get_bytes() == 32 * m.parts.size() * 16)
	var crowd := CommandCrowd.new()
	root.add_child(crowd)
	crowd.paused = true
	var kind := crowd.add_kind(model)
	var id := crowd.add(kind, Transform3D.IDENTITY)
	crowd.play(id, crowd.add_motion(kind, m), 1.0, 0.0)
	var ok := true
	for k in 8:
		for path in ["Body", "Body/Hip1", "Body/Hip2/Shin2", "Body/Turret/Guns"]:
			ok = ok and near(crowd.get_part_place(id, crowd.find_part(kind, path)), played(model, k / 8.0, path), 0.02)
		crowd.advance(0.125)
	check("motion: every part where Godot's own player puts it", ok)
	check("motion: it does move", not near(m.part_at(0.0, m.parts.find("Body/Hip1")), m.part_at(0.25, m.parts.find("Body/Hip1"))))
	ResourceSaver.save(m, "user://walk.res")
	var back: CommandMotion = ResourceLoader.load("user://walk.res", "", ResourceLoader.CACHE_MODE_IGNORE)
	check("motion: the same after saving", back != null and back.data == m.data and back.parts == m.parts)
	var f := CommandMotion.bake_poses(model, 2.0, 10.0, func(t: float) -> Dictionary: return {"Body/Turret": Transform3D(Basis(Vector3.UP, t))})
	var rest := Vector3(0, 1.69, 0)
	var turned: Transform3D = f.part_at(1.0, f.parts.find("Body/Turret"))
	check("motion: from a pose function, about the part's own joint", near(turned, Transform3D(Basis(), rest) * Transform3D(Basis(Vector3.UP, 1.0)) * Transform3D(Basis(), -rest)))
	crowd.free()
	model.free()


func crowd() -> void:
	var model := Shapes.new().walker()
	var c := CommandCrowd.new()
	root.add_child(c)
	c.paused = true
	var k := c.add_kind(model)
	var place := Transform3D(Basis(Vector3.UP, 0.7), Vector3(5, 0, 2))
	var a := c.add(k, place)
	var b := c.add(k, Transform3D.IDENTITY)
	check("crowd: 12 parts", c.get_parts(k).size() == 12)
	check("crowd: at rest, a part is where the model has it", near(c.get_part_place(a, c.find_part(k, "Body/Turret")), place * Transform3D(Basis(), Vector3(0, 1.69, 0))))
	c.pose_part(a, c.find_part(k, "Body/Turret"), Transform3D(Basis(Vector3.UP, 1.0)))
	c.pose_part(a, c.find_part(k, "Body/Turret/Guns"), Transform3D(Basis(Vector3.RIGHT, 0.5)))
	var want := place * Transform3D(Basis(), Vector3(0, 1.69, 0)) * Transform3D(Basis(Vector3.UP, 1.0)) * Transform3D(Basis(), Vector3(0, 0.42, -0.5)) * Transform3D(Basis(Vector3.RIGHT, 0.5))
	check("crowd: a turned part carries the parts on it", near(c.get_part_place(a, c.find_part(k, "Body/Turret/Guns")), want, 0.001))
	check("crowd: the other copy stays as it was", near(c.get_part_place(b, c.find_part(k, "Body/Turret")), Transform3D(Basis(), Vector3(0, 1.69, 0))))
	c.set_moving(a, Vector3(2, 0, 0))
	c.advance(1.5)
	check("crowd: a moving copy goes on by itself", c.get_place(a).origin.distance_to(Vector3(8, 0, 2)) < 0.001)
	c.remove(a)
	var again := c.add(k, Transform3D.IDENTITY)
	check("crowd: a removed copy's number is not used again", again != a and c.get_count() == 2)
	c.clear()
	check("crowd: cleared", c.get_count() == 0)
	model.free()
	c.free()


# A bent tube with two bones, to show that skinned models work as jointed ones do.
func skin() -> void:
	var model := Node3D.new()
	var s := Skeleton3D.new()
	s.name = "Bones"
	model.add_child(s)
	s.add_bone("low")
	s.add_bone("high")
	s.set_bone_parent(1, 0)
	s.set_bone_rest(1, Transform3D(Basis(), Vector3(0, 1, 0)))
	var a := []
	a.resize(Mesh.ARRAY_MAX)
	a[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(0, 0, 0), Vector3(1, 0, 0), Vector3(0, 2, 0)])
	a[Mesh.ARRAY_NORMAL] = PackedVector3Array([Vector3.BACK, Vector3.BACK, Vector3.BACK])
	a[Mesh.ARRAY_BONES] = PackedInt32Array([0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0])
	a[Mesh.ARRAY_WEIGHTS] = PackedFloat32Array([1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0])
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, a)
	var m := MeshInstance3D.new()
	m.name = "Tube"
	m.mesh = mesh
	s.add_child(m)
	m.skeleton = NodePath("..")
	m.skin = s.create_skin_from_rest_transforms()
	root.add_child(model)
	var c := CommandCrowd.new()
	root.add_child(c)
	var k := c.add_kind(model)
	var id := c.add(k, Transform3D.IDENTITY)
	var parts := c.get_mesh(k).surface_get_arrays(0)
	check("skin: bones are parts", c.find_part(k, "Bones:high") == 2)
	check("skin: points follow their bones", parts[Mesh.ARRAY_CUSTOM0][8] == 2.0 and parts[Mesh.ARRAY_VERTEX][2].distance_to(Vector3(0, 2, 0)) < 0.001)
	c.pose_part(id, 2, Transform3D(Basis(Vector3.BACK, PI / 2)))
	check("skin: a turned bone turns about its joint", near(c.get_part_place(id, 2), Transform3D(Basis(Vector3.BACK, PI / 2), Vector3(0, 1, 0))))
	c.free()
	model.free()


func ground() -> void:
	var g := CommandGround.new()
	root.add_child(g)
	const W := 700
	const H := 420
	var h := PackedFloat32Array()
	for z in H:
		for x in W:
			h.append(sin(x * 0.05) * 20.0 + cos(z * 0.03) * 15.0)
	g.set_heights(h, W, H, 2.0)
	check("ground: the height at a point of the grid is the one given", absf(g.height_at(Vector2(222, 100)) - h[50 * W + 111]) < 1e-4)
	check("ground: and between points, between them", absf(g.height_at(Vector2(223, 100)) - (h[50 * W + 111] + h[50 * W + 112]) / 2) < 1e-4)
	var land := CommandLand.new()
	land.start(Vector2(60, 60))
	land.hills(9.0, 12.0, 5)
	var other := CommandGround.new()
	other.set_heights(land.heights(), land.get_wide(), land.get_wide(), land.get_cell())
	var most := 0.0
	for i in 500:
		var at := Vector2(fmod(i * 7.31, 59.0), fmod(i * 3.17, 59.0))
		most = maxf(most, absf(other.height_at(at) - land.height(at - Vector2(30, 30))))
	check("ground: the same height as CommandLand's, between points too (%.5f m off)" % most, most < 0.001)
	other.free()
	for eye in [Vector3(300, 30, 200), Vector3(0, 10, 0), Vector3(700, 900, 400), Vector3(-5000, 100, 0)]:
		g.choose_for(eye)
		var p := g.get_patches()
		var seen := {}
		var twice := false
		for i in range(0, p.size(), 3):
			var n := int(p[i + 2] / 64.0)
			for z in n:
				for x in n:
					var key := Vector2i(int(p[i] / 64.0) + x, int(p[i + 1] / 64.0) + z)
					twice = twice or seen.has(key)
					seen[key] = n
		var whole := not twice
		var even := true
		for z in ceili((H - 1) / 32.0):
			for x in ceili((W - 1) / 32.0):
				var n: int = seen.get(Vector2i(x, z), 0)
				whole = whole and n > 0
				var right: int = seen.get(Vector2i(x + 1, z), n)
				even = even and maxi(n, right) <= 2 * mini(n, right)
		check("ground: seen from %s, patches cover the land once, neighbours at most twice the size" % eye, whole and even)
	g.free()


func icons() -> void:
	root.size = Vector2i(1600, 900)
	var cam := Camera3D.new()
	root.add_child(cam)
	cam.current = true
	var c := CommandIcons.new()
	root.add_child(c)
	var kind := c.add_shape(CommandIcons.SQUARE, CommandIcons.DOT)
	c.set_changeover(40, 20)
	var near_one := c.add(kind, Vector3(0, 0, -10), Color.RED, 2.0)
	var far_one := c.add(kind, Vector3(0, 0, -900), Color.RED, 2.0)
	for i in 3:
		await process_frame
	check("icons: none near, all icon far off", c.get_blend(near_one) == 0.0 and c.get_blend(far_one) == 1.0 and c.get_drawn() == 1)
	c.free()
	cam.free()


func fog() -> void:
	var f := CommandFog.new()
	root.add_child(f)
	f.set_grid(4, 4, 10.0, Vector2.ZERO)
	var cells := PackedByteArray()
	cells.resize(16)
	cells[0] = CommandFog.VISIBLE
	cells[1] = CommandFog.SEEN
	f.set_sight(1, cells)
	check("fog: no viewer, nothing seen", f.get_sight(Vector3(5, 0, 5)) == CommandFog.UNSEEN)
	f.set_viewers([1])
	check("fog: a viewer sees its cells", f.get_sight(Vector3(5, 0, 5)) == CommandFog.VISIBLE and f.get_sight(Vector3(15, 0, 5)) == CommandFog.SEEN and f.get_sight(Vector3(25, 0, 5)) == CommandFog.UNSEEN)
	var gone := []
	f.ghost_gone.connect(func(id: int): gone.append(id))
	var id := f.add_ghost(BoxMesh.new(), Transform3D(Basis(), Vector3(15, 0, 5)), Color.RED)
	var other := PackedByteArray()
	other.resize(16)
	other[1] = CommandFog.VISIBLE
	f.set_sight(2, other)
	check("fog: another side's sight does not count", gone.is_empty())
	f.set_viewers([1, 2])
	var third := PackedByteArray()
	third.resize(16)
	third[0] = CommandFog.DETECTED
	third[1] = CommandFog.DETECTED
	third[2] = CommandFog.DETECTED
	f.set_sight(3, third)
	f.set_viewers([1, 3])
	check("fog: detected is better than seen before, and worse than seen", f.get_sight(Vector3(5, 0, 5)) == CommandFog.VISIBLE and f.get_sight(Vector3(15, 0, 5)) == CommandFog.DETECTED and f.get_sight(Vector3(25, 0, 5)) == CommandFog.DETECTED)
	f.set_viewers([1, 2])
	check("fog: allies see together, and a ghost goes once its place is seen", f.get_sight(Vector3(15, 0, 5)) == CommandFog.VISIBLE and gone == [id] and f.get_marks() == 0)
	f.free()


func triangles(m: ArrayMesh) -> int:
	var n := 0
	for s in m.get_surface_count():
		n += m.surface_get_array_index_len(s) / 3
	return n


func far_shapes() -> void:
	var c := CommandCrowd.new()
	root.add_child(c)
	var model := Shapes.new().tank()
	var plain := c.add_kind(model)
	var n := [triangles(c.get_mesh(plain)), triangles(c.get_mesh(plain, 1)), triangles(c.get_mesh(plain, 2))]
	check("far shapes: made by themselves, under half and a fifth of the triangles (%s)" % [n], n[1] <= n[0] * 0.5 and n[2] <= n[0] * 0.2 and n[2] > 20)
	# the game's own: a turret box in a model whose parts come in another order, and one part the first does not have
	var own := Node3D.new()
	var hull := MeshInstance3D.new()
	hull.name = "Hull"
	own.add_child(hull)
	var extra := Node3D.new()
	extra.name = "Aerial"
	hull.add_child(extra)
	for where: Array in [[hull, "Turret"], [extra, "Tip"]]:
		var box := MeshInstance3D.new()
		box.mesh = BoxMesh.new()
		box.name = where[1]
		where[0].add_child(box)
	var kind := c.add_kind(model, null, own)
	var far := c.get_mesh(kind, 2)
	var which: PackedFloat32Array = far.surface_get_arrays(0)[Mesh.ARRAY_CUSTOM0]
	var parts := {}
	for i in range(0, which.size(), 4):
		parts[int(which[i])] = true
	check("far shapes: the game's own is used as it is", triangles(far) == 24 and triangles(c.get_mesh(kind, 1)) == n[1])
	check("far shapes: its parts follow the model's by name, and unknown ones what they hang from", parts.keys().size() == 2 and parts.has(c.find_part(kind, "Hull/Turret")) and parts.has(c.find_part(kind, "Hull")))
	own.free()
	model.free()
	c.free()


func water() -> void:
	var g := CommandGround.new()
	root.add_child(g)
	var h := PackedFloat32Array()
	h.resize(65 * 65)
	for i in h.size():
		h[i] = i % 65 - 32.0
	g.set_heights(h, 65, 65, 1.0)
	check("water: none until asked for", g.depth_at(Vector2(2, 5)) == 0.0)
	g.set_water(1.0)
	check("water: as deep as its level over the land, and none on dry land", absf(g.depth_at(Vector2(2, 5)) - 31.0) < 1e-3 and g.depth_at(Vector2(60, 5)) == 0.0)
	g.clear_water()
	check("water: gone again", g.depth_at(Vector2(2, 5)) == 0.0)
	g.set_water(1.0)
	check("water: a pond has no waves", g.wave_at(Vector2(2, 5)) == 1.0)
	g.set_waves(0.8)
	var most := 0.0
	for i in 200:
		most = maxf(most, absf(g.wave_at(Vector2(i % 20, i * 0.3)) - 1.0))
	check("water: waves as high as asked, at most (%.2f)" % most, most > 0.1 and most <= 0.8)
	check("water: calm at the shore", absf(g.wave_at(Vector2(32.9, 5)) - 1.0) < 0.02)
	g.set_waves(0.0)
	check("water: and none if none are wanted", g.wave_at(Vector2(2, 5)) == 1.0)
	var land := CommandLand.new()
	land.start(Vector2(80, 60))
	land.raise(Vector2(10, 5), 30.0, 6.0)
	land.island(15.0, 4.0)
	g.set_land(land)
	check("land: its places are the ground's", absf(g.height_at(Vector2(10.3, 5.2)) - land.height(Vector2(10.3, 5.2))) < 1e-4 and g.position == Vector3(-40, 0, -30))
	check("land: an island has a sea", absf(g.depth_at(Vector2(39, 0)) + land.height(Vector2(39, 0))) < 1e-3 and g.depth_at(Vector2(10, 5)) == 0.0)
	land.start(Vector2(80, 60))
	land.hills(5.0, 20.0)
	land.raise(Vector2.ZERO, 200.0, 9.0)
	g.set_land(land)
	check("land: another takes its place, and one that is no island has none", g.position == Vector3(-40, 0, -30) and g.depth_at(Vector2(39, 0)) == 0.0)
	g.free()


func covers() -> void:
	var f := CommandFog.new()
	root.add_child(f)
	f.set_grid(4, 4, 10.0, Vector2.ZERO)
	var solid := StandardMaterial3D.new()
	check("fog cover: a solid material comes back as it is", f.cover(solid) == solid)
	var top := Node3D.new()
	var smoke := CPUParticles3D.new()
	smoke.mesh = QuadMesh.new()
	var m := StandardMaterial3D.new()
	m.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	m.billboard_mode = BaseMaterial3D.BILLBOARD_PARTICLES
	smoke.mesh.material = m
	top.add_child(smoke)
	var glow := MeshInstance3D.new()
	glow.mesh = QuadMesh.new()
	var s := ShaderMaterial.new()
	s.shader = Shader.new()
	s.shader.code = "shader_type spatial;\nrender_mode blend_add;\nuniform float bright = 1.0;\n/* } */ void fragment() { if (bright > 0.0) { ALBEDO = vec3(bright); } }\n"
	s.set_shader_parameter("bright", 0.4)
	glow.material_override = s
	top.add_child(glow)
	var box := MeshInstance3D.new()
	box.mesh = BoxMesh.new()
	box.material_override = solid
	top.add_child(box)
	check("fog cover: every see-through thing under a node, and nothing solid", f.cover_all(top) == 2 and box.material_override == solid and smoke.material_override is ShaderMaterial)
	check("fog cover: the game's own shader keeps its material and its numbers", glow.material_override == s and s.get_shader_parameter("bright") == 0.4 and "fw_seen" in s.shader.code)
	var once := s.shader
	f.cover(s)
	check("fog cover: covering twice changes nothing", s.shader == once)
	top.free()
	f.free()


func air() -> void:
	var a := CommandPlantMaterial.new()
	a.set_wind(Vector2(1, 0), 0.5)
	var windy := a.shader
	a.set_wind(Vector2(1, 0), 0.0)
	check("wind: none costs none, as plants get a shader without it", a.shader != windy and "STILL" in a.shader.code)
	CommandPlantMaterial.set_air_everywhere(Vector3(0, 0, 10))
	var b := CommandPlantMaterial.new()
	check("wind: one wind for every plant, those made later too", a.shader == windy and a.get_shader_parameter("wind_way") == Vector2(0, 1) and absf(b.get_shader_parameter("wind_strength") - 0.5) < 1e-4)


func twelve(t: Transform3D) -> PackedFloat32Array:
	var b := t.basis
	var o := t.origin
	return PackedFloat32Array([b.x.x, b.y.x, b.z.x, o.x, b.x.y, b.y.y, b.z.y, o.y, b.x.z, b.y.z, b.z.z, o.z])


func whole_poses() -> void:
	var model := Shapes.new().tank()
	root.add_child(model)
	var c := CommandCrowd.new()
	root.add_child(c)
	var k := c.add_kind(model)
	var place := Transform3D(Basis(Vector3.UP, 0.4), Vector3(9, 0, -3))
	var ids := PackedInt32Array([c.add(k, place), c.add(k, place), c.add(k, place)])
	var names := c.get_parts(k)
	var local := PackedFloat32Array()
	var inside := PackedFloat32Array()
	var turret: Node3D = model.get_node("Hull/Turret")
	turret.transform *= Transform3D(Basis(Vector3.UP, 1.1).scaled(Vector3(1.0, 2.0, 0.5)), Vector3(0.1, 0.2, 0.3))
	model.get_node("Hull/Turret/Gun").transform *= Transform3D(Basis(Vector3.RIGHT, 0.6), Vector3(0, 0, -1))
	for name in names:
		local.append_array(twelve(model.get_node(name).transform))
		inside.append_array(twelve(model.global_transform.affine_inverse() * model.get_node(name).global_transform))
	var all := PackedFloat32Array()
	var all_in := PackedFloat32Array()
	for i in 3:
		all.append_array(local)
		all_in.append_array(inside)
	c.remove(ids[1])
	var right := func() -> bool:
		for id in [ids[0], ids[2]]:
			for p in names.size():
				var want: Transform3D = place * model.global_transform.affine_inverse() * (model.get_node(names[p]) as Node3D).global_transform
				var got := c.get_part_place(id, p)
				if got.origin.distance_to(want.origin) > 1e-3 or got.basis.x.distance_to(want.basis.x) > 1e-3 or got.basis.z.distance_to(want.basis.z) > 1e-3:
					return false
		return true
	check("poses: at rest until set", not right.call())
	c.set_poses(ids, all)
	check("poses: every part of many copies at once, stretched ones too, passing over a copy that is gone", right.call())
	c.release_parts(ids[0])
	c.release_parts(ids[2])
	c.set_poses(ids, all_in, true)
	check("poses: the same given in the model's space", right.call())
	c.release_parts(ids[0])
	check("poses: released", near(c.get_part_place(ids[0], c.find_part(k, "Hull/Turret")), place * Transform3D(Basis(), Vector3(0, 0.86, 0.1))))
	model.free()
	c.free()


func picture() -> void:
	var i := Image.create(1500, 700, false, Image.FORMAT_RGB8)
	i.fill(Color(0.5, 0.2, 0.1))
	var folder := "user://picture-test"
	check("picture: cut into tiles on disk", CommandGround.cut_picture(i, folder) and DirAccess.get_files_at(folder).size() == 6 + 2 + 1 + 1)
	var g := CommandGround.new()
	root.add_child(g)
	var h := PackedFloat32Array()
	h.resize(65 * 65)
	g.set_heights(h, 65, 65, 4.0)
	var cam := Camera3D.new()
	root.add_child(cam)
	cam.current = true
	cam.look_at_from_position(Vector3(128, 20, 128), Vector3(128, 0, 100))
	check("picture: opened from there", g.set_picture_folder(folder))
	await process_frame
	await process_frame
	var began := g.get_picture_waiting()
	for n in 300:
		if g.get_picture_waiting() == 0:
			break
		await process_frame
	check("picture: what the camera needs is loaded, bit by bit (%d waited for)" % began, began > 0 and g.get_picture_waiting() == 0)
	check("picture: none where there is none", not g.set_picture_folder("user://nothing-there"))
	g.free()
	cam.free()


# A body as other programs export one: bones named, turned and sized their own way, under a node that is turned and sized too.
func body() -> Node3D:
	var model := Node3D.new()
	var armature := Node3D.new()
	var bones := Skeleton3D.new()
	model.add_child(armature)
	armature.add_child(bones)
	for node: Node in [armature, bones]:
		node.owner = model
	armature.name = "armature"
	bones.name = "bones"
	armature.transform = Transform3D(Basis(Vector3.RIGHT, -PI / 2).scaled(Vector3.ONE * 0.01), Vector3.ZERO) # z up, centimetres
	for row: Array in [["pelvis", -1, Vector3(0, 0, 100)], ["spine_01", 0, Vector3(0, 0, 20)], ["neck_01", 1, Vector3(0, 0, 40)], ["head", 2, Vector3(0, 0, 10)],
			["thigh_l", 0, Vector3(10, 0, -5)], ["calf_l", 4, Vector3(0, 0, -45)], ["foot_l", 5, Vector3(0, 0, -42)],
			["thigh_r", 0, Vector3(-10, 0, -5)], ["calf_r", 7, Vector3(0, 0, -45)], ["foot_r", 8, Vector3(0, 0, -42)]]:
		var b := bones.add_bone(row[0])
		var rest := Transform3D(Basis.IDENTITY, row[2])
		if row[1] >= 0:
			bones.set_bone_parent(b, row[1])
		if row[0] == "thigh_r": # one bone is twice its size, and what hangs on it half as far off
			rest.basis = Basis.from_scale(Vector3.ONE * 2)
		elif row[0] == "calf_r":
			rest.origin /= 2
			rest.basis = Basis.from_scale(Vector3.ONE * 0.5)
		bones.set_bone_rest(b, rest)
	bones.reset_bone_poses()
	return model


func bodies() -> void:
	var model := body()
	root.add_child(model)
	var bones: Skeleton3D = model.get_node("armature/bones")
	var people := CommandCharacters.new()
	root.add_child(people)
	check("body: its bones are found", people.use_skeleton(bones, Vector3.BACK))
	var foot := people.get_rest("foot_r")
	check("body: sizes and the node above go into its places %s" % foot, foot.distance_to(Vector3(-0.1, 0.08, 0)) < 0.001)
	check("body: code moves it", people.make_moves())
	var id := people.add(-1, Vector3(3, 0, 0))
	people.wear(id, model)
	for i in 40:
		people.drive(id, Vector3(3, 0, i * 0.05), Vector3(0, 0, 3))
		people.step(1.0 / 60, Vector3.ZERO)
	var most := 0.0
	for b in bones.get_bone_count():
		most = maxf(most, (bones.global_transform * bones.get_bone_global_pose(b)).origin.distance_to(people.get_bone(id, bones.get_bone_name(b)).origin))
	check("body: the model's bones are where they should be, to %.4f m" % most, most < 0.001)
	# a kick made for it, done by the person made by code
	var kick := Animation.new()
	kick.length = 1.0
	var track := kick.add_track(Animation.TYPE_ROTATION_3D)
	kick.track_set_path(track, "armature/bones:thigh_l")
	for at: float in [0.0, 1.0]:
		kick.rotation_track_insert_key(track, at, Quaternion(Vector3.RIGHT, -PI / 2 if at > 0 else 0.0))
	var person := CommandCharacters.new()
	root.add_child(person)
	person.make_person()
	check("body: an animation made for it goes on another", person.add_animation("kick", kick, "", bones))
	person.set_states("state kick\n clip kick once")
	var who := person.add(-1, Vector3.ZERO)
	for i in 70:
		person.step(1.0 / 60, Vector3(1e6, 0, 0)) # too far for its feet to find the ground
	var leg := person.get_bone(who, "shin.L").origin - person.get_bone(who, "thigh.L").origin
	check("body: its left leg is out in front %s" % leg, leg.normalized().dot(Vector3.FORWARD) > 0.99)
	for node: Node in [model, people, person]:
		node.free()


func far_people() -> void:
	var people := CommandCharacters.new()
	root.add_child(people)
	people.make_person()
	var mesh := ArrayMesh.new()
	var a := BoxMesh.new().get_mesh_arrays()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, a)
	mesh.surface_set_material(0, StandardMaterial3D.new())
	people.set_mesh(mesh)
	for i in 20:
		people.add(-1, Vector3(0, 0, -5.0 * i))
	people.step(0.02, Vector3.ZERO)
	var crowd: CommandCrowd = people.get_child(0, true)
	check("far people: those past 25 m are in a crowd (%d)" % crowd.get_count(), crowd.get_count() == 14)
	people.step(0.02, Vector3(0, 0, -94))
	check("far people: from the other end, the others (%d)" % crowd.get_count(), crowd.get_count() == 14)
	people.remove(0)
	check("far people: one that goes leaves it (%d)" % crowd.get_count(), crowd.get_count() == 13)
	people.set_detail(1e9)
	people.step(0.02, Vector3.ZERO)
	check("far people: none if all are to be drawn whole", crowd.get_count() == 0)
	people.free()
