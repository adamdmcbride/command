extends "stage.gd"
# Crowds and model materials: a marching army of generated walkers and tanks. Run it: engine --path . res://examples/crowd.tscn

const Shapes := preload("shapes.gd")
const TEAMS := [Color(0.05, 0.3, 0.95), Color(0.9, 0.1, 0.06), Color(0.95, 0.62, 0.04), Color(0.1, 0.65, 0.25)]

var crowd: CommandCrowd
var walker: int
var tank: int
var auto_tank: int
var own_tank: int # the same tank, but with low-detail shapes of the game's own
var walk: int
var walk_bytes: int
var ids: PackedInt32Array
var walkers: PackedInt32Array
var tanks: PackedInt32Array
var count := 400


func build() -> void:
	floor_plane(800)
	var shapes := Shapes.new()
	crowd = CommandCrowd.new()
	add_child(crowd)
	var model := Shapes.through_gltf(shapes.walker(), Shapes.walk_animation(), "walk")
	paint(model)
	walker = crowd.add_kind(model)
	var motion := CommandMotion.bake(model, "walk", 30.0, true)
	walk_bytes = motion.get_bytes()
	walk = crowd.add_motion(walker, motion)
	var t := shapes.tank()
	paint(t)
	tank = crowd.add_kind(t)
	auto_tank = tank
	var low := blocks(Color(1, 0.8, 0.1))
	own_tank = crowd.add_kind(t, low, low)
	low.free()
	t.free()
	model.free()
	fill(count)
	look(Vector3(-13, 9, 20), Vector3(0, 1, -2))


# A game's own low-detail shape: two boxes, named for the parts they stand for. Yellow, to be easily told from the simplified one.
func blocks(colour: Color) -> Node3D:
	var shapes := Shapes.new()
	var root := Node3D.new()
	shapes.begin()
	shapes.box(Vector3(0, 0.5, 0), Vector3(2, 0.8, 3), colour)
	var hull := shapes.part(root, "Hull", Vector3.ZERO, shapes.done())
	shapes.begin()
	shapes.box(Vector3(0, 0.3, 0), Vector3(1.2, 0.5, 1.4), colour)
	shapes.part(hull, "Turret", Vector3(0, 0.86, 0.1), shapes.done())
	return root


func own_shapes(on: bool) -> void:
	tank = own_tank if on else auto_tank
	fill(count)


# Every generated model keeps its team colour in its points' alpha.
func paint(model: Node3D) -> void:
	var looks := {}
	for m: MeshInstance3D in model.find_children("*", "MeshInstance3D", true, false):
		var old := m.get_active_material(0)
		if not looks.has(old): # one for all parts that share a material, so the model is one draw
			looks[old] = CommandModelMaterial.from(old)
			looks[old].set_mask(CommandModelMaterial.MASK_VERTEX_ALPHA)
			looks[old].set_glow(null, 0, Color(0.6, 0.9, 1.0), 2.5, false)
		var look: CommandModelMaterial = looks[old]
		m.set_surface_override_material(0, look)


func fill(n: int) -> void:
	crowd.clear()
	ids.clear()
	walkers.clear()
	tanks.clear()
	var rng := RandomNumberGenerator.new()
	rng.seed = 12
	var wide := ceili(sqrt(n))
	for i in n:
		var at := Vector3((i % wide - wide / 2.0) * 6.0 + rng.randf_range(-1, 1), 0, (i / wide - wide / 2.0) * 6.0 + rng.randf_range(-1, 1))
		var face := rng.randf_range(-0.5, 0.5)
		var kind := tank if i % 3 == 2 else walker
		var id := crowd.add(kind, Transform3D(Basis(Vector3.UP, face), at))
		crowd.set_team(id, TEAMS[(i % wide) * 4 / wide])
		ids.append(id)
		if kind == walker:
			walkers.append(id)
			crowd.play(id, walk, rng.randf_range(0.8, 1.2), 0.0, rng.randf())
		else:
			tanks.append(id)


func pose(on: bool) -> void:
	var rng := RandomNumberGenerator.new()
	rng.seed = 5
	for id in walkers:
		crowd.release_parts(id)
		if on:
			crowd.pose_part(id, crowd.find_part(walker, "Body/Turret"), Transform3D(Basis(Vector3.UP, rng.randf_range(-1.8, 1.8))))
			crowd.pose_part(id, crowd.find_part(walker, "Body/Turret/Guns"), Transform3D(Basis(Vector3.RIGHT, rng.randf_range(0.0, 0.5))))
			crowd.spin_part(id, crowd.find_part(walker, "Body/Turret/Dish"), Vector3.UP, 2.0)
	for id in tanks:
		crowd.release_parts(id)
		if on:
			crowd.pose_part(id, crowd.find_part(tank, "Hull/Turret"), Transform3D(Basis(Vector3.UP, rng.randf_range(-2.5, 2.5))))
			crowd.pose_part(id, crowd.find_part(tank, "Hull/Turret/Gun"), Transform3D(Basis(Vector3.RIGHT, rng.randf_range(0.0, 0.35))))
			crowd.spin_part(id, crowd.find_part(tank, "Hull/Turret/Radar"), Vector3.UP, 3.0)


func marks(outline: bool, ring: bool) -> void:
	for i in ids.size():
		if i % 5 == 0:
			crowd.set_marked(ids[i], outline, ring, Color(1, 1, 1))


func each(f: Callable) -> void:
	for i in ids.size():
		f.call(ids[i], i)


func night(floor_: float) -> void:
	sun.light_energy = 0.03
	sky.environment.ambient_light_energy = 0.02
	sky.environment.background_energy_multiplier = 0.03
	crowd.set_team_floor(floor_)


# Every part of every copy, as a game that animates its units itself would give them: here, stretched tall and turned.
func whole(on: bool) -> void:
	for kind in [[walker, walkers], [tank, tanks]]:
		for id in kind[1]:
			crowd.release_parts(id)
		if on:
			var places := PackedFloat32Array()
			var rests := []
			var posed := PackedFloat32Array()
			for name in crowd.get_parts(kind[0]):
				var p := crowd.get_part_place(kind[1][0], crowd.find_part(kind[0], name))
				rests.append(Transform3D(Basis().scaled(Vector3(0.7, 1.6, 0.7))) * crowd.get_place(kind[1][0]).affine_inverse() * p)
			for t: Transform3D in rests:
				posed.append_array([t.basis.x.x, t.basis.y.x, t.basis.z.x, t.origin.x, t.basis.x.y, t.basis.y.y, t.basis.z.y, t.origin.y, t.basis.x.z, t.basis.y.z, t.basis.z.z, t.origin.z])
			for id in kind[1]:
				places.append_array(posed)
			crowd.set_poses(kind[1], places, true)


func reset() -> void:
	sun.light_energy = 1.8
	sky.environment.ambient_light_energy = 0.75
	sky.environment.background_energy_multiplier = 1.0
	crowd.set_team_floor(0.0)
	whole(false)
	crowd.show()
	if tank != auto_tank:
		own_shapes(false)
	marks(false, false)
	for i in ids.size():
		crowd.set_team(ids[i], TEAMS[(i % ceili(sqrt(ids.size()))) * 4 / ceili(sqrt(ids.size()))])
		crowd.set_damage(ids[i], 0.0)
		crowd.set_built(ids[i], 1.0)
		crowd.set_glow(ids[i], 1.0)


func checks() -> Array:
	var close := [Vector3(-13, 9, 20), Vector3(0, 1, -2)]
	var high := [Vector3(0, 150, 95), Vector3(0, 0, 5)]
	var group := func(name: String, view: Array, on: Callable, off: Callable, least: float) -> Array:
		return [name, view[0], view[1], on, off, least]
	return [
		group.call("crowd", close, func(): crowd.show(), func(): crowd.hide(), 0.15),
		group.call("crowd-high", high, func(): crowd.show(), func(): crowd.hide(), 0.05),
		group.call("own-low-detail", high, func(): own_shapes(true), func(): own_shapes(false), 0.01),
		group.call("posed-parts", close, func(): pose(true), func(): pose(false), 0.02),
		group.call("poses-at-once", close, func(): whole(true), func(): whole(false), 0.05),
		group.call("team-at-night", close, func(): night(0.15), func(): night(0.0), 0.02),
		group.call("recorded-walk", close, func(): crowd.advance(0.3), func(): crowd.advance(-0.3), 0.02),
		group.call("outlines-rings", close, func(): marks(true, true), func(): marks(false, false), 0.01),
		group.call("outlines-rings-high", high, func(): marks(true, true), func(): marks(false, false), 0.005),
		group.call("team-colour", close, func(): each(func(id, i): crowd.set_team(id, TEAMS[i % 4])), func(): each(func(id, _i): crowd.set_team(id, Color(0.5, 0.5, 0.5))), 0.03),
		group.call("damage", close, func(): each(func(id, i): crowd.set_damage(id, (i % 6) / 5.0)), func(): each(func(id, _i): crowd.set_damage(id, 0.0)), 0.04),
		group.call("being-built", close, func(): each(func(id, i): crowd.set_built(id, 0.1 + (i * 7 % 10) / 10.0)), func(): each(func(id, _i): crowd.set_built(id, 1.0)), 0.06),
		group.call("glow", close, func(): each(func(id, _i): crowd.set_glow(id, 1.0)), func(): each(func(id, _i): crowd.set_glow(id, 0.0)), 0.002),
	]
