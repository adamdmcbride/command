extends SceneTree
# Far out, a game draws less by itself: crowds and icons of which nothing is set, from near and from ever farther off.
#   engine --path . --script res://tests/far.gd [-- sabotage] [out=FOLDER]
# sabotage: the crowd never gives way, so it must fail.

const Shapes := preload("res://examples/shapes.gd")
const WIDE := 30
const DEEP := 20
var units := CommandCrowd.new()
var woods := CommandCrowd.new()
var icons := CommandIcons.new()
var camera := Camera3D.new()
var sun := DirectionalLight3D.new()
var bad := 0
var out := ""


func _initialize() -> void:
	if RenderingServer.get_rendering_device() != null:
		print("WORLD_METHOD ", RenderingServer.get_current_rendering_method(), " ", RenderingServer.get_current_rendering_driver_name().to_lower())
	run.call_deferred()


func check(what: String, good: bool) -> void:
	print("%s  %s" % ["PASS" if good else "FAIL", what])
	bad += int(not good)


func build() -> void:
	root.size = Vector2i(1600, 900)
	var floor_ := MeshInstance3D.new()
	floor_.mesh = PlaneMesh.new()
	floor_.mesh.size = Vector2(9000, 9000)
	var paint := StandardMaterial3D.new()
	paint.albedo_color = Color(0.36, 0.42, 0.26)
	floor_.mesh.material = paint
	root.add_child(floor_)
	var sky := WorldEnvironment.new()
	sky.environment = Environment.new()
	sky.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	sky.environment.ambient_light_color = Color(0.5, 0.55, 0.65)
	root.add_child(sky)
	sun.rotation_degrees = Vector3(-38, -40, 0)
	sun.light_energy = 1.4
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 4000
	root.add_child(sun)
	camera.fov = 45
	camera.far = 9000
	for n in [units, woods, icons, camera]:
		root.add_child(n)
	var shapes := Shapes.new()
	var tank := shapes.tank()
	var walker := shapes.walker()
	for model in [tank, walker]:
		CommandModelMaterial.dress(model, CommandModelMaterial.MASK_VERTEX_ALPHA)
	var kinds := [units.add_kind(tank), units.add_kind(walker)]
	var mark := icons.add_shape(CommandIcons.SQUARE, CommandIcons.BAR)
	for i in WIDE * DEEP:
		var place := Vector3((i % WIDE - WIDE / 2.0) * 4.5, 0, (i / WIDE - DEEP / 2.0) * 4.5)
		var side := Color(0.1, 0.35, 0.95) if i % WIDE < WIDE / 2 else Color(0.9, 0.15, 0.1)
		var id := units.add(kinds[int(i % 3 == 0)], Transform3D(Basis(Vector3.UP, i), place))
		units.set_team(id, side)
		if i % 3: # the walkers are given no icon
			icons.add(mark, place + Vector3.UP, side, 4.0)
	var tree := Node3D.new()
	for part in [[0.5, 2.0, 1.0, Color(0.3, 0.2, 0.12)], [2.0, 5.0, 4.5, Color(0.12, 0.3, 0.1)]]:
		var m := MeshInstance3D.new()
		m.mesh = CylinderMesh.new()
		m.mesh.top_radius = 0.0 if part[0] > 1.0 else 0.4
		m.mesh.bottom_radius = part[0]
		m.mesh.height = part[1]
		m.mesh.material = StandardMaterial3D.new()
		m.mesh.material.albedo_color = part[3]
		m.position.y = part[2]
		tree.add_child(m)
	var pine := woods.add_kind(tree)
	for i in 1500:
		var turn := i * 2.399963
		woods.add(pine, Transform3D(Basis(Vector3.UP, turn).scaled(Vector3.ONE * (0.8 + i % 5 * 0.1)), Vector3(cos(turn), 0, sin(turn)) * (85 + sqrt(i) * 9)))
	for n in [tank, walker, tree]:
		n.free()


func look(far: float) -> void:
	camera.look_at_from_position(Vector3(0, 0.8, 0.6) * far, Vector3.ZERO)


func told(kind: int, what: int) -> int:
	return RenderingServer.viewport_get_render_info(root.get_viewport_rid(), kind, what)


# What is drawn from so far off.
func seen(name: String, far: float) -> Dictionary:
	look(far)
	for i in 24:
		await process_frame
	RenderingServer.force_draw()
	RenderingServer.force_draw()
	var d := {"triangles": told(RenderingServer.VIEWPORT_RENDER_INFO_TYPE_VISIBLE, RenderingServer.VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME),
		"shadow triangles": told(RenderingServer.VIEWPORT_RENDER_INFO_TYPE_SHADOW, RenderingServer.VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME),
		"draws": RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME), "icons": icons.get_drawn(), "units": models(units), "woods": models(woods)}
	print("NOTE  %-8s %5d m: %s" % [name, far, d])
	if out:
		root.get_texture().get_image().save_png("%s-%s.png" % [out, name])
	return d


func models(crowd: CommandCrowd) -> int:
	var c := crowd.get_cost()
	return c.near + c.middle + c.far + c.partial + c.get("tiny", 0)


func run() -> void:
	for word in OS.get_cmdline_user_args():
		if word.begins_with("out="):
			out = word.substr(4)
	build()
	if "sabotage" in OS.get_cmdline_user_args():
		units.set_changeover(0, 0)
	var shown := DisplayServer.get_name() != "headless"
	var near := await seen("near", 70)
	var half := await seen("half", 190)
	check("near, there are models and no icons", near.units > 100 and near.icons == 0)
	var all := WIDE * DEEP
	# out and back, each frame: what has no model has an icon
	var neither := 0
	var both := 0
	for i in 200:
		look(180 + (i if i < 100 else 199 - i) * 2.5)
		await process_frame
		neither += int(models(units) < all and icons.get_drawn() < all - models(units))
		both += int(models(units) > 0 and icons.get_drawn() > 0)
	check("no frame shows neither (%d do)" % neither, neither == 0)
	check("one takes over from the other little by little (%d frames)" % both, both > 20)
	var far := await seen("far", 700)
	check("far out, icons alone: %d models, %d icons" % [far.units, far.icons], far.units == 0 and far.icons == all)
	# At 45 degrees the near edge of the 433 m forest is still off screen.
	check("forest enters the view", far.woods > half.woods and far.woods < 1500)
	var forest := await seen("forest", 1300)
	check("trees, which have no icons, are still there: %d" % forest.woods, forest.woods == 1500)
	var farther := await seen("farther", 2200)
	check("farther, trees still are: %d" % farther.woods, farther.woods == 1500)
	# A 9 m tree at 2200 m can still span more than four pixels at 900p.
	check("some trees still cast shadows", woods.get_cost().get("shadows", 0) > 0)
	var tiny := await seen("tiny", 3400)
	check("tiny trees remain visible", tiny.woods == 1500)
	check("and cast no shadows", woods.get_cost().get("shadows", -1) == 0)
	if shown:
		check("fewer triangles far out: %d, %d, %d" % [near.triangles, far.triangles, farther.triangles], far.triangles < near.triangles and farther.triangles < far.triangles and tiny.triangles < farther.triangles)
		check("fewer in the shadows: %d, %d, %d" % [near["shadow triangles"], far["shadow triangles"], farther["shadow triangles"]], far["shadow triangles"] < near["shadow triangles"] and farther["shadow triangles"] < far["shadow triangles"] and tiny["shadow triangles"] < far["shadow triangles"] / 4)
	icons.hide()
	var bare := await seen("bare", 700)
	check("with the icons hidden, models again: %d" % bare.units, bare.units == all)
	icons.show()
	await seen("again", 700)
	icons.clear()
	var none := await seen("none", 700)
	check("and with them gone: %d models, %d marks" % [none.units, none.icons], none.units == all and none.icons == 0)
	print("FAR_%s %d wrong" % ["PASS" if bad == 0 else "FAIL", bad])
	quit(1 if bad else 0)
