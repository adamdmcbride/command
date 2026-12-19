extends RefCounted
# Models made of bevelled boxes and drums, for the examples: no art files. A point's colour alpha says where the team's colour
# goes (0 team, 1 paint); UV2.x = 2 marks a lamp.

var st: SurfaceTool
var rng := RandomNumberGenerator.new()

const STEEL := Color(0.30, 0.31, 0.33)
const DARK := Color(0.09, 0.095, 0.10)
const PALE := Color(0.52, 0.51, 0.48)
const TEAM := Color(0.6, 0.6, 0.6, 0.0)


static func surface() -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.vertex_color_use_as_albedo = true
	m.roughness = 0.55
	m.metallic = 0.25
	return m


func begin() -> void:
	st = SurfaceTool.new()
	st.begin(Mesh.PRIMITIVE_TRIANGLES)


func done() -> ArrayMesh:
	st.index()
	var m := st.commit()
	m.surface_set_material(0, shared)
	return m


static var shared := surface()


func face(points: Array, colour: Color, lamp := false) -> void:
	var n: Vector3 = (points[2] - points[0]).cross(points[1] - points[0]).normalized()
	for i in range(1, points.size() - 1):
		for p in [points[0], points[i], points[i + 1]]:
			st.set_normal(n)
			st.set_color(colour)
			st.set_uv(Vector2(p.x + p.y, p.z))
			st.set_uv2(Vector2(2.0 if lamp else 0.0, 0.0))
			st.add_vertex(p)


# A bevelled box; top: how much narrower its top is (x, z).
func box(at: Vector3, size: Vector3, colour: Color, bevel := 0.05, top := Vector2.ONE, lamp := false, turn := Basis.IDENTITY) -> void:
	var h := size * 0.5
	var b := minf(bevel, minf(h.x, minf(h.y, h.z)) * 0.8)
	var p := func(x: float, y: float, z: float, a: int) -> Vector3:
		# a corner's three points: pulled in along two axes, flush on axis a
		var v := Vector3(x * (h.x - (0.0 if a == 0 else b)), y * (h.y - (0.0 if a == 1 else b)), z * (h.z - (0.0 if a == 2 else b)))
		var f := v.y / size.y + 0.5
		v.x *= lerpf(1.0, top.x, f)
		v.z *= lerpf(1.0, top.y, f)
		return at + turn * v
	var edge := colour.lightened(0.18)
	edge.a = colour.a
	var add := func(q: Array, c: Color) -> void:
		var mid := Vector3.ZERO
		for v in q:
			mid += v
		mid /= q.size()
		var n: Vector3 = (q[2] - q[0]).cross(q[1] - q[0])
		if n.dot(mid - at) < 0.0:
			q.reverse()
		face(q, c, lamp)
	for s in [-1.0, 1.0]:
		add.call([p.call(s, -1, -1, 0), p.call(s, 1, -1, 0), p.call(s, 1, 1, 0), p.call(s, -1, 1, 0)], colour)
		add.call([p.call(-1, s, -1, 1), p.call(1, s, -1, 1), p.call(1, s, 1, 1), p.call(-1, s, 1, 1)], colour)
		add.call([p.call(-1, -1, s, 2), p.call(1, -1, s, 2), p.call(1, 1, s, 2), p.call(-1, 1, s, 2)], colour)
		for t in [-1.0, 1.0]:
			add.call([p.call(s, t, -1, 0), p.call(s, t, 1, 0), p.call(s, t, 1, 1), p.call(s, t, -1, 1)], edge)
			add.call([p.call(s, -1, t, 0), p.call(s, 1, t, 0), p.call(s, 1, t, 2), p.call(s, -1, t, 2)], edge)
			add.call([p.call(-1, s, t, 1), p.call(1, s, t, 1), p.call(1, s, t, 2), p.call(-1, s, t, 2)], edge)
			for u in [-1.0, 1.0]:
				add.call([p.call(s, t, u, 0), p.call(s, t, u, 1), p.call(s, t, u, 2)], edge)


# A drum along an axis, from one end to the other.
func drum(a: Vector3, b: Vector3, ra: float, rb: float, colour: Color, sides := 10, lamp := false) -> void:
	var way := (b - a).normalized()
	var x := way.cross(Vector3.UP if absf(way.y) < 0.9 else Vector3.RIGHT).normalized()
	var y := way.cross(x)
	var ring := func(c: Vector3, r: float, i: int) -> Vector3:
		var t := TAU * i / sides
		return c + (x * cos(t) + y * sin(t)) * r
	var bottom := []
	var top := []
	for i in sides:
		bottom.append(ring.call(a, ra, i))
		top.append(ring.call(b, rb, sides - 1 - i))
		face([ring.call(a, ra, i), ring.call(b, rb, i), ring.call(b, rb, i + 1), ring.call(a, ra, i + 1)], colour, lamp)
	face(bottom, colour, lamp)
	face(top, colour, lamp)


func part(parent: Node3D, name: String, at: Vector3, mesh: ArrayMesh) -> MeshInstance3D:
	var m := MeshInstance3D.new()
	m.name = name
	m.position = at
	m.mesh = mesh
	parent.add_child(m)
	return m


# A four-legged walker with a turning turret: 12 parts. Faces -Z.
func walker() -> Node3D:
	var root := Node3D.new()
	root.name = "Walker"
	begin()
	box(Vector3(0, 0, 0), Vector3(1.7, 0.55, 2.3), STEEL, 0.1, Vector2(0.86, 0.9))
	box(Vector3(0, 0.3, 0), Vector3(1.3, 0.16, 1.8), TEAM, 0.05)
	box(Vector3(0, -0.05, -1.12), Vector3(0.9, 0.3, 0.25), DARK, 0.05)
	box(Vector3(0, 0.0, -1.22), Vector3(0.62, 0.09, 0.12), PALE, 0.02, Vector2.ONE, true)
	for s in [-1.0, 1.0]:
		box(Vector3(s * 0.86, 0.06, 0.0), Vector3(0.22, 0.34, 1.1), TEAM, 0.05)
		drum(Vector3(s * 0.4, 0.1, 1.1), Vector3(s * 0.4, 0.14, 1.4), 0.16, 0.13, DARK)
		drum(Vector3(s * 0.4, 0.14, 1.4), Vector3(s * 0.4, 0.14, 1.41), 0.1, 0.1, PALE, 8, true)
	var body := part(root, "Body", Vector3(0, 1.35, 0), done())
	begin()
	drum(Vector3(0, 0, 0), Vector3(0, 0.18, 0), 0.62, 0.58, DARK, 14)
	box(Vector3(0, 0.45, 0.1), Vector3(1.25, 0.6, 1.4), STEEL, 0.1, Vector2(0.75, 0.75))
	box(Vector3(0, 0.79, 0.15), Vector3(0.75, 0.12, 0.8), TEAM, 0.04)
	for s in [-1.0, 1.0]:
		box(Vector3(s * 0.68, 0.42, 0.1), Vector3(0.14, 0.4, 0.8), TEAM, 0.04, Vector2(1, 0.8))
		box(Vector3(s * 0.3, 0.55, -0.6), Vector3(0.2, 0.08, 0.06), PALE, 0.02, Vector2.ONE, true)
	var turret := part(body, "Turret", Vector3(0, 0.34, 0), done())
	begin()
	for s in [-1.0, 1.0]:
		box(Vector3(s * 0.22, 0, -0.1), Vector3(0.22, 0.26, 0.6), DARK, 0.04)
		drum(Vector3(s * 0.22, 0, -0.3), Vector3(s * 0.22, 0, -1.7), 0.085, 0.07, STEEL, 10)
		drum(Vector3(s * 0.22, 0, -1.45), Vector3(s * 0.22, 0, -1.8), 0.12, 0.12, DARK, 10)
	part(turret, "Guns", Vector3(0, 0.42, -0.5), done())
	begin()
	drum(Vector3(0, 0, 0), Vector3(0, 0.3, 0), 0.05, 0.04, DARK, 6)
	box(Vector3(0, 0.38, 0), Vector3(0.7, 0.16, 0.1), PALE, 0.03)
	part(turret, "Dish", Vector3(0.25, 0.82, 0.4), done())
	for l in 4:
		var s := -1.0 if l % 2 == 0 else 1.0
		var f := -1.0 if l < 2 else 1.0
		begin()
		drum(Vector3(-0.16 * s, 0, 0), Vector3(0.2 * s, 0, 0), 0.24, 0.24, DARK, 12)
		box(Vector3(0.36 * s, 0.1, 0), Vector3(0.75, 0.3, 0.34), STEEL, 0.06, Vector2.ONE, false, Basis(Vector3(0, 0, 1), 0.45 * s))
		box(Vector3(0.42 * s, 0.24, 0), Vector3(0.5, 0.1, 0.24), TEAM, 0.03, Vector2.ONE, false, Basis(Vector3(0, 0, 1), 0.45 * s))
		var upper := part(body, "Hip%d" % l, Vector3(0.85 * s, -0.05, 0.8 * f), done())
		begin()
		drum(Vector3(0, 0, -0.2), Vector3(0, 0, 0.2), 0.17, 0.17, DARK, 10)
		box(Vector3(0.12 * s, -0.75, 0), Vector3(0.24, 1.35, 0.28), STEEL, 0.05, Vector2(1.35, 1.2))
		box(Vector3(0.22 * s, -0.62, 0), Vector3(0.08, 0.8, 0.22), TEAM, 0.02)
		box(Vector3(0.12 * s, -1.5, -0.06), Vector3(0.46, 0.2, 0.62), DARK, 0.06, Vector2(0.7, 0.7))
		part(upper, "Shin%d" % l, Vector3(0.68 * s, 0.3, 0), done())
	return root


# A tank: hull, turret, gun and a radar, 5 parts.
func tank() -> Node3D:
	var root := Node3D.new()
	root.name = "Tank"
	begin()
	box(Vector3(0, 0.62, 0), Vector3(1.5, 0.5, 3.1), STEEL, 0.1, Vector2(0.92, 0.82))
	for s in [-1.0, 1.0]:
		box(Vector3(s * 0.98, 0.42, 0), Vector3(0.52, 0.7, 3.3), DARK, 0.14, Vector2(1, 0.94))
		box(Vector3(s * 1.0, 0.84, 0), Vector3(0.56, 0.1, 3.0), TEAM, 0.03)
		for w in 5:
			drum(Vector3(s * 1.2, 0.36, -1.2 + w * 0.6), Vector3(s * 1.28, 0.36, -1.2 + w * 0.6), 0.26, 0.24, STEEL, 10)
		box(Vector3(s * 0.55, 0.72, -1.5), Vector3(0.24, 0.1, 0.1), PALE, 0.02, Vector2.ONE, true)
		box(Vector3(s * 0.4, 0.8, 1.2), Vector3(0.4, 0.2, 0.5), DARK, 0.04)
	var hull := part(root, "Hull", Vector3.ZERO, done())
	begin()
	drum(Vector3(0, 0, 0), Vector3(0, 0.12, 0), 0.7, 0.7, DARK, 16)
	box(Vector3(0, 0.38, 0.1), Vector3(1.4, 0.55, 1.6), STEEL, 0.12, Vector2(0.7, 0.72))
	box(Vector3(0, 0.67, 0.2), Vector3(0.8, 0.1, 0.8), TEAM, 0.03)
	for s in [-1.0, 1.0]:
		box(Vector3(s * 0.62, 0.32, 0.5), Vector3(0.18, 0.3, 0.7), TEAM, 0.04)
	var turret := part(hull, "Turret", Vector3(0, 0.86, 0.1), done())
	begin()
	box(Vector3(0, 0, -0.1), Vector3(0.42, 0.36, 0.5), DARK, 0.07)
	drum(Vector3(0, 0, -0.3), Vector3(0, 0, -2.2), 0.12, 0.09, STEEL, 12)
	drum(Vector3(0, 0, -2.0), Vector3(0, 0, -2.4), 0.14, 0.14, DARK, 12)
	part(turret, "Gun", Vector3(0, 0.36, -0.6), done())
	begin()
	drum(Vector3(0, 0, 0), Vector3(0, 0.2, 0), 0.05, 0.05, DARK, 6)
	box(Vector3(0, 0.27, 0), Vector3(0.55, 0.12, 0.12), PALE, 0.03)
	part(turret, "Radar", Vector3(-0.3, 0.72, 0.5), done())
	return root


# A walking cycle for walker(), as an ordinary Godot animation a glTF file could hold.
static func walk_animation() -> Animation:
	var a := Animation.new()
	a.length = 1.0
	a.loop_mode = Animation.LOOP_LINEAR
	for l in 4:
		var s := -1.0 if l % 2 == 0 else 1.0
		var phase := 0.0 if l == 0 or l == 3 else 0.5
		var hip := a.add_track(Animation.TYPE_ROTATION_3D)
		a.track_set_path(hip, "Body/Hip%d" % l)
		var shin := a.add_track(Animation.TYPE_ROTATION_3D)
		a.track_set_path(shin, "Body/Hip%d/Shin%d" % [l, l])
		for k in 17:
			var t := k / 16.0
			var c := t + phase
			var lift := maxf(0.0, sin(TAU * c))
			a.rotation_track_insert_key(hip, t, Quaternion(Vector3.UP, cos(TAU * c) * 0.38) * Quaternion(Vector3.BACK, lift * 0.45 * s))
			a.rotation_track_insert_key(shin, t, Quaternion(Vector3.BACK, -lift * 0.4 * s) * Quaternion(Vector3.RIGHT, cos(TAU * c) * 0.2))
	var bob := a.add_track(Animation.TYPE_POSITION_3D)
	a.track_set_path(bob, "Body")
	for k in 17:
		a.position_track_insert_key(bob, k / 16.0, Vector3(0, 1.35 + sin(TAU * k / 8.0) * 0.06, 0))
	return a


# The same model after a trip through a glTF file's bytes, with the animation in it.
static func through_gltf(model: Node3D, animation: Animation, name: String) -> Node3D:
	var player := AnimationPlayer.new()
	player.name = "AnimationPlayer"
	model.add_child(player)
	own(model, model)
	var library := AnimationLibrary.new()
	library.add_animation(name, animation)
	player.add_animation_library("", library)
	var out := GLTFDocument.new()
	var state := GLTFState.new()
	var err := out.append_from_scene(model, state)
	assert(err == OK)
	var bytes := out.generate_buffer(state)
	model.free()
	var back := GLTFDocument.new()
	var read := GLTFState.new()
	err = back.append_from_buffer(bytes, "", read)
	assert(err == OK)
	return back.generate_scene(read)


static func own(node: Node, root: Node) -> void:
	for c in node.get_children():
		c.owner = root
		own(c, root)
