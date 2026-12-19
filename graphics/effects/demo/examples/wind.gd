extends "res://examples/example.gd"
## One wind that smoke, trails and grass go by. The grass is the example's own: see grass.gdshader for how a plant uses it.
var weather: CommandWeather
var blasts: CommandBlasts
var trails: CommandTrails
var trail := 0

func begin() -> void:
	weather = use(CommandWeather.new())
	weather.turn("windy", 0.0)

func _ready() -> void:
	super()
	blasts = use(CommandBlasts.new())
	trails = use(CommandTrails.new())
	for i in copies:
		blasts.smoke(spot(i) + Vector3(-5, 0.2, 0), 1.5)
	trail = trails.add(Color(0.7, 0.68, 0.65, 0.8), 0.3, 2.0, CommandTrails.SMOKE)
	var blade := ArrayMesh.new()
	var a := []
	a.resize(Mesh.ARRAY_MAX)
	a[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(-0.05, 0, 0), Vector3(0.05, 0, 0), Vector3(0, 1, 0)])
	a[Mesh.ARRAY_NORMAL] = PackedVector3Array([Vector3.UP, Vector3.UP, Vector3.UP])
	blade.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, a)
	var m := MultiMesh.new()
	m.transform_format = MultiMesh.TRANSFORM_3D
	m.mesh = blade
	m.instance_count = 6000
	var r := RandomNumberGenerator.new()
	r.seed = 3
	for i in m.instance_count:
		m.set_instance_transform(i, Transform3D(Basis(Vector3.UP, r.randf() * TAU) * Basis.from_scale(Vector3.ONE * r.randf_range(0.7, 1.3)), Vector3(r.randf_range(-9, 9), 0, r.randf_range(1, 8))))
	var g := MultiMeshInstance3D.new()
	g.multimesh = m
	var s := ShaderMaterial.new()
	s.shader = load("res://examples/grass.gdshader")
	g.material_override = s
	add_child(g)

func _process(dt: float) -> void:
	trails.extend(trail, Vector3(5 + cos(tick * 0.06) * 2, 3 + sin(tick * 0.06) * 1.6, -2))
	super(dt)

func view() -> Array: return [Vector3(0, 4, 13), Vector3(0, 2, 0)]
