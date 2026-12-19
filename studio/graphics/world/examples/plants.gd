extends "stage.gd"
# Wind: a meadow and a wood of generated plants, one draw each. Run it: engine --path . res://examples/plants.tscn

const Shapes := preload("shapes.gd")

var grass: CommandPlantMaterial
var pine: CommandPlantMaterial
var bush: CommandPlantMaterial


func build() -> void:
	floor_plane(400, Color(0.42, 0.44, 0.17))
	grass = kind(grass_mesh(), 60000, 60.0, 0.55, Vector2(0.7, 1.3), 1, 0.0)
	grass.set_plant(0.55, 0.8, 0.1)
	grass.set_two_sided(true)
	pine = kind(pine_mesh(), 150, 58.0, 7.0, Vector2(0.7, 1.25), 2, 18.0)
	pine.set_plant(7.0, 2.2, 0.5)
	bush = kind(bush_mesh(), 70, 55.0, 2.0, Vector2(0.6, 1.2), 3, 7.0)
	bush.set_plant(2.0, 1.4, 0.8)
	wind(0.6)
	look(Vector3(-7, 2.6, 13), Vector3(3, 2.2, -4))


func kind(mesh: Mesh, n: int, wide: float, _high: float, sizes: Vector2, seed_: int, clear: float) -> CommandPlantMaterial:
	var rng := RandomNumberGenerator.new()
	rng.seed = seed_
	var mm := MultiMesh.new()
	mm.transform_format = MultiMesh.TRANSFORM_3D
	mm.mesh = mesh
	mm.instance_count = n
	for i in n:
		var at := Vector2(rng.randf_range(-wide, wide), rng.randf_range(-wide, wide))
		while at.length() < clear:
			at = Vector2(rng.randf_range(-wide, wide), rng.randf_range(-wide, wide))
		var s := rng.randf_range(sizes.x, sizes.y)
		mm.set_instance_transform(i, Transform3D(Basis(Vector3.UP, rng.randf() * TAU).scaled(Vector3(s, s, s)), Vector3(at.x, 0, at.y)))
	var node := MultiMeshInstance3D.new()
	node.multimesh = mm
	var m := CommandPlantMaterial.from(Shapes.surface())
	m.set_shader_parameter("roughness", 0.9)
	node.material_override = m
	add_child(node)
	return m


func wind(strength: float) -> void:
	for m: CommandPlantMaterial in [grass, pine, bush]:
		m.set_wind(Vector2(1.0, 0.35), strength)
		m.set_gusts(26.0, 9.0, 0.75)


func clock(t: float) -> void:
	for m: CommandPlantMaterial in [grass, pine, bush]:
		m.set_clock(t)


func grass_mesh() -> Mesh:
	var s := Shapes.new()
	var rng := RandomNumberGenerator.new()
	rng.seed = 4
	s.begin()
	for b in 9:
		var a := rng.randf() * TAU
		var foot := Vector3(rng.randf_range(-0.22, 0.22), 0, rng.randf_range(-0.22, 0.22))
		var x := Vector3(cos(a), 0, sin(a)) * 0.018
		var tip := foot + Vector3(rng.randf_range(-0.12, 0.12), rng.randf_range(0.3, 0.55), rng.randf_range(-0.12, 0.12))
		var mid := foot.lerp(tip, 0.55) + Vector3(0, 0.05, 0)
		var c := Color(0.17, 0.26, 0.07).lerp(Color(0.35, 0.36, 0.12), rng.randf())
		s.face([foot - x, mid - x * 0.8, mid + x * 0.8, foot + x], c)
		s.face([mid - x * 0.8, tip, mid + x * 0.8], c.lightened(0.15))
	return s.done()


func pine_mesh() -> Mesh:
	var s := Shapes.new()
	s.begin()
	for i in 4:
		s.drum(Vector3(0, i * 1.2, 0), Vector3(0, (i + 1) * 1.2, 0), 0.26 - i * 0.05, 0.21 - i * 0.05, Color(0.16, 0.10, 0.06), 8)
	for i in 7:
		var y := 1.3 + i * 0.8
		var r := 1.75 * (1.0 - i / 8.0)
		var c := Color(0.06, 0.15, 0.07).lerp(Color(0.12, 0.24, 0.09), i / 7.0)
		for k in 11: # drooping, jagged skirts
			var a := TAU * k / 11.0 + i * 0.4
			var b := a + TAU / 11.0
			var m := (a + b) / 2
			var at := func(t: float, rr: float, h: float) -> Vector3: return Vector3(cos(t) * rr, h, sin(t) * rr)
			s.face([at.call(a, r * 0.62, y + 0.1), Vector3(0, y + 1.15, 0), at.call(b, r * 0.62, y + 0.1)], c.lightened(0.04 * (k % 3)))
			s.face([at.call(a, r * 0.62, y + 0.1), at.call(b, r * 0.62, y + 0.1), at.call(m, r * 1.1, y - 0.3)], c.lightened(0.08))
			s.face([at.call(m, r * 1.1, y - 0.3), at.call(b, r * 0.62, y + 0.1), at.call(a, r * 0.62, y + 0.1)], c.darkened(0.4))
	return s.done()


func bush_mesh() -> Mesh:
	var s := Shapes.new()
	var rng := RandomNumberGenerator.new()
	rng.seed = 9
	s.begin()
	for b in 9:
		var way := Vector3(rng.randf_range(-1, 1), rng.randf_range(0.6, 1.3), rng.randf_range(-1, 1))
		var tip := way * rng.randf_range(0.7, 1.4)
		s.drum(Vector3.ZERO, tip, 0.05, 0.02, Color(0.15, 0.1, 0.06), 5)
		for k in 16:
			var at := tip * rng.randf_range(0.45, 1.05) + Vector3(rng.randf_range(-0.35, 0.35), rng.randf_range(-0.2, 0.35), rng.randf_range(-0.35, 0.35))
			var x := Vector3(rng.randf_range(-1, 1), rng.randf_range(-0.4, 0.4), rng.randf_range(-1, 1)).normalized() * 0.2
			var y := Vector3(rng.randf_range(-0.5, 0.5), 1, rng.randf_range(-0.5, 0.5)).normalized() * 0.26
			var c := Color(0.12, 0.2, 0.05).lerp(Color(0.26, 0.3, 0.08), rng.randf())
			s.face([at - x, at + y, at + x], c)
			s.face([at + x, at + y, at - x], c)
	return s.done()


func checks() -> Array:
	var close := [Vector3(-7, 2.6, 13), Vector3(3, 2.2, -4)]
	var high := [Vector3(-45, 45, 60), Vector3(0, 0, 0)]
	return [
		["wind", close[0], close[1], func(): clock(3.0); wind(0.9), func(): clock(3.0); wind(0.0), 0.10],
		["wind-moves", close[0], close[1], func(): clock(4.0); wind(0.6), func(): clock(3.5); wind(0.6), 0.04],
		["wind-high", high[0], high[1], func(): clock(3.0); wind(0.9), func(): clock(3.0); wind(0.0), 0.03],
	]
