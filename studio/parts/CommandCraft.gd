class_name CommandCraft
extends CommandModel
## Hand-made looking things from code: crooked, worn at the edges, dark in the corners, no two alike; each drawn all at once.
## A ready one: node.mesh = CommandCraft.thing("house", 3). Of your own: a script that extends CommandCraft, with _make(), from the
## blocks below and all CommandModel has. The front is -z; what it stands on is at y = 0.

## Which of its kind it is: another number, another house.
var variant := 1
## 0 straight, 1 crooked.
var crooked := 0.6
## 0 new, 1 old.
var worn := 0.6
var moss := 0.0
## What things are coloured with; change any before making.
var look := {wall = Color(0.87, 0.78, 0.6), roof = Color(0.56, 0.3, 0.2), wood = Color(0.36, 0.22, 0.12), stone = Color(0.56, 0.53, 0.48),
	trim = Color(0.62, 0.2, 0.14), leaf = Color(0.28, 0.44, 0.1), straw = Color(0.72, 0.55, 0.26), cloth = Color(0.75, 0.24, 0.17)}
var dice := RandomNumberGenerator.new()
var _thing := ""
var _paint: Material
var _smoke := PackedVector3Array()
var _leaves := PackedFloat32Array()
static var _paints := {}
static var _made := {}

const THINGS: PackedStringArray = ["house", "cottage", "cabin", "barn", "tower", "church", "windmill", "hut", "adobe", "tent", "ship", "boat", "bridge",
	"dock", "well", "fountain", "stall", "cart", "barrel", "crate", "sack", "hay", "woodpile", "bench", "table", "sign", "lamp", "fence", "stone_wall", "gate",
	"campfire", "statue", "flowerpot", "flag", "stump", "tree", "spruce", "birch", "palm", "cactus", "bush", "flowers", "reeds", "mushrooms", "rock", "cliff", "cloud", "skyland", "coin", "tank", "turret", "person", "sheep", "cow", "chicken"]

## One of THINGS. The same name, number and colours give the same mesh, made once. colours: some of `look`.
static func thing(name: String, number := 1, colours := {}) -> ArrayMesh:
	var key := name + str(number) + str(colours)
	if not _made.has(key):
		assert(name in THINGS, "no thing called %s; there are: %s" % [name, ", ".join(THINGS)])
		var one := CommandCraft.new()
		one._thing = name
		one.variant = number
		one.look.merge(colours, true)
		# kept, as some take a while
		var file := "user://crafts/%s.res" % [key, (one.get_script() as GDScript).source_code].hash()
		var mesh: ArrayMesh = load(file) if FileAccess.file_exists(file) else null
		if mesh == null:
			mesh = one.mesh()
			DirAccess.make_dir_absolute("user://crafts")
			var bare: ArrayMesh = mesh.duplicate()
			for i in bare.get_surface_count(): bare.surface_set_material(i, null)
			ResourceSaver.save(bare, file)
		else:
			for i in mesh.get_surface_count(): mesh.surface_set_material(i, CommandFinish.material(i == mesh.get_surface_count() - 1 and mesh.get_meta("leaves", false)))
		_made[key] = mesh
	return _made[key]

func _make() -> void:
	begin()
	call("_" + _thing)

func _finish(from: ArrayMesh) -> ArrayMesh:
	if _thing == "person":
		var who := CommandPerson.new().varied(variant)
		who.at_ease = true
		from = who.mesh()
	var mesh := CommandFinish.mesh(from, {crooked = crooked, worn = worn, moss = moss, seed = variant, leaves = _leaves})
	mesh.set_meta("leaves", not _leaves.is_empty())
	mesh.set_meta("smoke", _smoke)
	mesh.resource_name = _thing if _thing != "" else (get_script() as GDScript).resource_path.get_file().get_basename()
	return mesh

## First in your own _make: the same number, the same thing.
func begin() -> void:
	dice.seed = hash(variant * 7919 + 13)

func some(low: float, high: float) -> float:
	return dice.randf_range(low, high)
func one_of(list: Array) -> Variant:
	return list[dice.randi() % list.size()]
func near(color: Color, much := 0.06) -> Color:
	return Color.from_hsv(fposmod(color.h + some(-much, much) * 0.25, 1), clampf(color.s + some(-much, much), 0, 1), clampf(color.v + some(-much, much), 0, 1))

# --- what it is made of ---

## For the shapes after it. What: plain, wood, planks, blocks, cobbles, brick, shingles, thatch, bark, cloth, metal, rock.
func stuff(what: String, color: Color, glow := 0.0) -> void:
	# near enough is the same: each is drawn in its own right until the end, and there may be 256
	color = Color(snappedf(color.r, 0.04), snappedf(color.g, 0.04), snappedf(color.b, 0.04))
	var key := what + color.to_html() + str(glow)
	if not _paints.has(key):
		var m := StandardMaterial3D.new()
		m.albedo_color = color
		if glow > 0:
			m.emission_enabled = true
			m.emission_energy_multiplier = glow
		m.set_meta("stuff", what)
		_paints[key] = m
	_paint = _paints[key]
	paint_with(_paint)
func wood(dark := 1.0) -> void: stuff("wood", look.wood * dark)
func stone(dark := 1.0) -> void: stuff("blocks", look.stone * dark)

# --- blocks ---

## Where that is, for one standing at `at` and turned so.
static func on(at: Vector3, yaw: float, off: Vector3) -> Vector3:
	return at + Basis(Vector3.UP, deg_to_rad(yaw)) * off
## A block, its middle there.
func block(size: Vector3, at: Vector3, yaw := 0.0, round := -1.0) -> void:
	box(size)
	var thin := minf(size.x, minf(size.y, size.z))
	if round < 0:
		round = 0.0 if thin < 0.25 else minf(thin * 0.14, 0.07)
	if round > 0: bevel(round)
	if yaw != 0: turn(Vector3.UP, yaw)
	move(at)
## A squared one from here to there.
func beam(from: Vector3, to: Vector3, thick := 0.16, wide := 0.0) -> void:
	var d := to - from
	block(Vector3(wide if wide > 0 else thick, thick, d.length()), Vector3.ZERO)
	var way := d.normalized()
	turn(Vector3.RIGHT, -rad_to_deg(asin(way.y)))
	turn(Vector3.UP, rad_to_deg(atan2(way.x, way.z)))
	move((from + to) * 0.5)
## A round one, a little bent.
func stick(from: Vector3, to: Vector3, thick := 0.08, thin := -1.0, sides := 7) -> void:
	var mid := from.lerp(to, 0.5) + Vector3(some(-1, 1), some(-1, 1), some(-1, 1)) * from.distance_to(to) * 0.04
	var end := thin if thin >= 0 else thick
	pipe([Vector4(from.x, from.y, from.z, thick), Vector4(mid.x, mid.y, mid.z, (thick + end) * 0.5), Vector4(to.x, to.y, to.z, end)], sides)
func drum(radius: float, height: float, at: Vector3, sides := 10, top := -1.0) -> void:
	cone(radius, radius if top < 0 else top, height, sides)
	move(at + Vector3.UP * height * 0.5)
func lump(radius: float, at: Vector3, flat := Vector3.ONE, rough := 0.2, sides := 8) -> void:
	ball(radius, maxi(sides, 4))
	bumps(radius * rough, radius * 1.1, dice.randi() % 999)
	scale(flat)
	turn(Vector3.UP, some(0, 360))
	move(at)
## Leaves in a ball that size about `at`. hang: 1 they droop, -1 they stand. Not round: only over the top half.
func leaves(at: Vector3, half: Vector3, many: int, color: Color, length := 0.35, wide := 0.22, hang := 0.15, sway := 0.6, round := true, tips := 0.12) -> void:
	_leaves.append_array([at.x, at.y, at.z, half.x, half.y, half.z, many, length, wide, hang, color.r, color.g, color.b, sway, 1.0 if round else 0.0, tips])
## A ribbon along places, so wide at each (both its sides are seen): a palm's leaf, a pennant, a blade.
func ribbon(path: Array, wides: Array, across: Vector3, fold := 0.0) -> void:
	var points := PackedVector3Array()
	var corners := PackedInt32Array()
	for i in path.size():
		for k: int in [-1, 0, 1]:
			points.append(path[i] + across * (k * wides[i]) + Vector3.DOWN * absf(k) * fold * wides[i])
	for i in path.size() - 1:
		for k in 2:
			var a := i * 3 + k
			corners.append_array([a, a + 1, a + 3, a + 1, a + 4, a + 3])
	for i in range(0, corners.size(), 3):
		corners.append_array([corners[i] + points.size(), corners[i + 2] + points.size(), corners[i + 1] + points.size()])
	points.append_array(points.duplicate())
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = points
	arrays[Mesh.ARRAY_INDEX] = corners
	var flat := ArrayMesh.new()
	flat.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	flat.surface_set_material(0, _paint)
	take(flat)

# --- parts of buildings ---

## Walls of stone from y up, corner stones and all. size: across, up, deep.
func stone_walls(size: Vector3, y := 0.0) -> void:
	stone()
	block(size + Vector3.UP * 0.5, Vector3(0, y + size.y * 0.5 - 0.25, 0), 0, 0.08)
	stuff("rock", look.stone * 1.1)
	var h := y - 0.1
	var i := 0
	while h < y + size.y - 0.2:
		var tall := some(0.28, 0.42)
		for sx: float in [-1, 1]:
			for sz: float in [-1, 1]:
				var long := 0.62 if i % 2 == 0 else 0.4
				block(Vector3(long, tall - 0.03, 1.0 - long) * some(0.94, 1.06), Vector3(sx * (size.x * 0.5 - long * 0.5 + 0.06), h + tall * 0.5, sz * (size.z * 0.5 - (1.0 - long) * 0.5 + 0.06)), some(-3, 3), 0.05)
		h += tall
		i += 1
	for k in int((size.x + size.z) * size.y * 0.5):
		var s := Vector3(some(0.35, 0.6), some(0.2, 0.32), 0.14)
		var side: int = one_of([0, 90, 180, 270])
		var wide := size.x if side % 180 == 0 else size.z
		var deep := size.z if side % 180 == 0 else size.x
		block(s, on(Vector3(0, y + some(0.2, size.y - 0.2), 0), side, Vector3(some(-0.4, 0.4) * wide, 0, -deep * 0.5)), side, 0.05)
## Plaster between beams.
func timber_walls(size: Vector3, y: float) -> void:
	stuff("plain", look.wall)
	block(size, Vector3(0, y + size.y * 0.5, 0), 0, 0)
	var x := size.x * 0.5 + 0.02
	var z := size.z * 0.5 + 0.02
	var top := y + size.y
	wood()
	for sx: float in [-1, 1]:
		for sz: float in [-1, 1]:
			beam(Vector3(sx * x, y, sz * z), Vector3(sx * x, top, sz * z), 0.26)
	for h: float in [y + 0.08, top - 0.06]:
		for s: float in [-1, 1]:
			beam(Vector3(-x - 0.16, h, s * z), Vector3(x + 0.16, h, s * z), 0.22)
			beam(Vector3(s * x, h, -z - 0.16), Vector3(s * x, h, z + 0.16), 0.22)
	for side: int in [0, 90, 180, 270]:
		var wide := size.x if side % 180 == 0 else size.z
		var out := -z if side % 180 == 0 else -x
		for s: float in [-1, 1]:
			beam(on(Vector3.ZERO, side, Vector3(s * wide * 0.5, y + 0.1, out)), on(Vector3.ZERO, side, Vector3(s * wide * 0.3, top, out)), 0.13)
			beam(on(Vector3.ZERO, side, Vector3(s * wide * 0.27, y, out)), on(Vector3.ZERO, side, Vector3(s * wide * 0.27, top, out)), 0.14)
## Round logs, their ends crossing.
func log_walls(size: Vector3, y := 0.0) -> void:
	stuff("plain", look.wood * 0.5)
	block(Vector3(size.x - 0.1, size.y, size.z - 0.1), Vector3(0, y + size.y * 0.5, 0), 0, 0)
	wood(1.25)
	var r := 0.17
	var h := y + r
	var i := 0
	while h < y + size.y:
		for s: float in [-1, 1]:
			stick(Vector3(-size.x * 0.5 - 0.35, h, s * size.z * 0.5), Vector3(size.x * 0.5 + 0.35, h, s * size.z * 0.5), r * some(0.95, 1.08), -1, 8)
			stick(Vector3(s * size.x * 0.5, h + r, -size.z * 0.5 - 0.35), Vector3(s * size.x * 0.5, h + r, size.z * 0.5 + 0.35), r * some(0.95, 1.08), -1, 8)
		h += r * 1.9
		i += 1
## The wall under a roof's two ends: across, deep, from y up to rise.
func gable(wide: float, long: float, y: float, rise: float) -> void:
	prism(PackedVector2Array([Vector2(-wide / 2 * 0.98, 0), Vector2(0, rise * 0.96), Vector2(wide / 2 * 0.98, 0)]), long)
	turn(Vector3.RIGHT, -90)
	move(Vector3(0, y, 0))
## A roof, its ridge along z. kind: shingles, thatch or planks. over: how far it hangs out.
func roof(wide: float, long: float, y: float, rise: float, kind := "shingles", over := 0.5, at := Vector3.ZERO) -> void:
	var half := wide * 0.5
	var full := half + over
	var place := func(t: float) -> Vector2:
		var x := t * full
		return Vector2(x, y + 0.14 + rise * (1 - x / half) - sin(t * PI) * rise * 0.04 + smoothstep(0.7, 1.0, t) * over * 0.5)
	var deep := long * 0.5 + over * 0.8
	var thick := 0.34 if kind == "thatch" else 0.16
	var rows := 4 if kind == "thatch" else maxi(4, int(Vector2(full, rise).length() / 0.52))
	for s: float in [-1, 1]:
		for i in rows:
			var a: Vector2 = place.call(float(i) / rows)
			var b: Vector2 = place.call(float(i + 1) / rows)
			var slope := rad_to_deg(atan2(a.y - b.y, b.x - a.x))
			var d := (b - a).length()
			var mid := (a + b) * 0.5
			var flare := 1.0 + 0.04 * (1.0 - float(i) / rows)
			var lay := func(size: Vector3, z: float, up: float, more: float) -> void:
				block(size, Vector3(0, up, 0), 0, -1.0 if kind == "thatch" else 0.0)
				turn(Vector3.BACK, -slope + more)
				move(Vector3(mid.x, mid.y, z))
				if s < 0: turn(Vector3.UP, 180)
				move(at)
			if kind == "thatch":
				stuff("thatch", look.straw * (0.94 + 0.04 * (i % 2)))
				lay.call(Vector3(d * 1.35, thick, deep * 2 * flare), 0, 0, 3)
				continue
			stuff("planks", look.wood * 0.6)
			lay.call(Vector3(d * 1.04, 0.1, deep * 2 * 0.985), 0, -0.04, 0)
			stuff("wood", look.roof)
			var z := -deep * flare
			while z < deep * flare - 0.1:
				var w := minf(some(0.42, 0.75), deep * flare - z)
				lay.call(Vector3(d * some(1.22, 1.45), some(0.07, 0.11), w - 0.02), (z + w * 0.5) * (1 if s > 0 else -1), 0.05 + some(0, 0.03), some(2.0, 5.0))
				z += w
	var top: Vector2 = place.call(0.0)
	if kind == "thatch":
		stuff("thatch", look.straw * 0.85)
		pipe([Vector4(0, top.y + 0.12, -deep - 0.12, 0.27), Vector4(0, top.y + 0.06, 0, 0.27), Vector4(0, top.y + 0.12, deep + 0.12, 0.27)], 8)
		move(at)
	else:
		wood(0.8)
		beam(Vector3(0, top.y + 0.17, -deep - 0.2) + at, Vector3(0, top.y + 0.17, deep + 0.2) + at, 0.24)
	wood()
	for e: float in [-1, 1]:
		for s: float in [-1, 1]:
			for k in 2:
				var a: Vector2 = place.call(k * 0.5)
				var b: Vector2 = place.call(k * 0.5 + 0.5)
				beam(Vector3(s * a.x, a.y - 0.1, e * (deep - 0.05)) + at, Vector3(s * b.x, b.y - 0.1, e * (deep - 0.05)) + at, 0.26, 0.12)
## Its middle on the face of a wall that looks the way yaw says (0: -z).
func window(at: Vector3, yaw := 0.0, wide := 0.8, high := 1.0, shutters := true, flowers_ := false) -> void:
	stuff("plain", Color(1.0, 0.74, 0.36), 1.0)
	block(Vector3(wide, high, 0.1), on(at, yaw, Vector3(0, 0, 0)), yaw, 0)
	wood(0.9)
	for s: float in [-1, 1]:
		block(Vector3(0.13, high + 0.2, 0.22), on(at, yaw, Vector3(s * wide * 0.5, 0, -0.06)), yaw)
		block(Vector3(wide + (0.3 if s > 0 else 0.5), 0.13, 0.24 if s > 0 else 0.34), on(at, yaw, Vector3(0, s * high * 0.5, -0.08)), yaw)
	block(Vector3(0.06, high, 0.1), on(at, yaw, Vector3(0, 0, -0.05)), yaw, 0)
	block(Vector3(wide, 0.06, 0.1), on(at, yaw, Vector3(0, 0, -0.05)), yaw, 0)
	if shutters:
		for s: float in [-1, 1]:
			stuff("planks", near(look.trim, 0.04))
			block(Vector3(wide * 0.52, high + 0.06, 0.07), on(at, yaw, Vector3(s * (wide * 0.8 + 0.08), 0, -0.12)), yaw + s * some(6, 22), 0)
	if flowers_:
		wood(1.2)
		block(Vector3(wide + 0.3, 0.24, 0.28), on(at, yaw, Vector3(0, -high * 0.5 - 0.22, -0.26)), yaw)
		var p := on(at, yaw, Vector3(0, -high * 0.5 - 0.06, -0.28))
		var long := (Basis(Vector3.UP, deg_to_rad(yaw)) * Vector3(wide * 0.6, 0.16, 0.18)).abs()
		leaves(p, long, 40, look.leaf, 0.18, 0.12)
		leaves(p + Vector3.UP * 0.08, long, 26, one_of([Color(0.9, 0.25, 0.3), Color(0.95, 0.75, 0.2), Color(0.85, 0.4, 0.75)]), 0.11, 0.12)
## at: the middle of its foot.
func door(at: Vector3, yaw := 0.0, wide := 1.1, high := 2.1, hood := true) -> void:
	for k in 4:
		stuff("wood", near(look.trim.lerp(look.wood, 0.45), 0.05))
		block(Vector3(wide * 0.24, high, 0.12), on(at, yaw, Vector3((k - 1.5) * wide * 0.25, high * 0.5, 0)), yaw)
	stuff("metal", Color(0.12, 0.11, 0.1))
	for h: float in [0.25, 0.75]:
		block(Vector3(wide * 0.8, 0.09, 0.04), on(at, yaw, Vector3(-wide * 0.1, high * h, -0.08)), yaw, 0)
	lump(0.06, on(at, yaw, Vector3(wide * 0.36, high * 0.48, -0.12)))
	wood()
	for s: float in [-1, 1]:
		block(Vector3(0.22, high + 0.1, 0.3), on(at, yaw, Vector3(s * (wide * 0.5 + 0.08), high * 0.5, -0.05)), yaw)
	block(Vector3(wide + 0.7, 0.26, 0.36), on(at, yaw, Vector3(0, high + 0.12, -0.06)), yaw)
	stuff("rock", look.stone)
	block(Vector3(wide + 0.7, 0.24, 0.8), on(at, yaw, Vector3(0, 0.02, -0.45)), yaw + some(-3, 3), 0.07)
	block(Vector3(wide + 0.1, 0.16, 0.6), on(at, yaw, Vector3(0.1, -0.06, -1.0)), yaw + some(-6, 6), 0.06)
	if hood:
		stuff("wood", look.roof)
		for k in 5:
			block(Vector3(0.38, 0.08, 1.15), Vector3(0, 0, 0))
			turn(Vector3.RIGHT, 24 + some(-2, 2))
			turn(Vector3.UP, yaw)
			move(on(at, yaw, Vector3((k - 2) * 0.39, high + 0.62, -0.5)))
		wood()
		for s: float in [-1, 1]:
			beam(on(at, yaw, Vector3(s * (wide * 0.5 + 0.25), high - 0.35, 0)), on(at, yaw, Vector3(s * (wide * 0.5 + 0.25), high + 0.4, -0.85)), 0.12)
## A stone stack from the ground, or from y, so high; smoke comes out of it.
func chimney(at: Vector3, height: float, wide := 0.8) -> void:
	stone(0.92)
	var h := at.y - 0.2
	while h < at.y + height:
		var tall := some(0.45, 0.7)
		var fat := wide * (1.45 if h < at.y + height * 0.35 and at.y < 0.5 else 1.0)
		block(Vector3(fat * some(0.95, 1.06), tall + 0.02, fat * some(0.95, 1.06)), Vector3(at.x, h + tall * 0.5, at.z), some(-3, 3), 0.07)
		h += tall
	_smoke.append(Vector3(at.x, h + 0.6, at.z))
	stuff("rock", look.stone * 0.85)
	block(Vector3(wide * 1.35, 0.2, wide * 1.35), Vector3(at.x, h + 0.08, at.z), some(-3, 3))
	stuff("plain", Color(0.62, 0.33, 0.2))
	drum(0.17, 0.42, Vector3(at.x - 0.15, h + 0.16, at.z), 8, 0.13)
	drum(0.14, 0.32, Vector3(at.x + 0.18, h + 0.16, at.z), 8, 0.11)
func lantern(at: Vector3) -> void:
	stuff("plain", Color(1, 0.75, 0.35), 2.0)
	drum(0.11, 0.26, at - Vector3.UP * 0.14, 6, 0.14)
	stuff("metal", Color(0.14, 0.12, 0.1))
	drum(0.2, 0.16, at + Vector3.UP * 0.12, 6, 0.03)
	drum(0.14, 0.05, at - Vector3.UP * 0.18, 6)

# --- buildings ---

const ROOFS := [Color(0.56, 0.3, 0.2), Color(0.42, 0.29, 0.2), Color(0.6, 0.36, 0.22), Color(0.4, 0.44, 0.46)]

func _roofs() -> void:
	var plain: bool = look.roof == ROOFS[0]
	look.roof = near(ROOFS[(variant * 7 / 3) % ROOFS.size()] if plain else look.roof, 0.05)
	look.wall = near(look.wall, 0.07)
	look.trim = near(one_of([look.trim, Color(0.2, 0.4, 0.4), Color(0.3, 0.42, 0.2), Color(0.5, 0.3, 0.12)]), 0.05)

func _house() -> void:
	_roofs()
	var w := some(4.6, 5.8)
	var l := some(5.6, 7.2)
	var low := some(2.5, 2.9)
	var tall := variant % 4 != 2
	stone_walls(Vector3(w, low, l))
	var y := low
	var up := Vector3(w + 0.5, 2.4, l + 0.5)
	if tall:
		wood()
		for k in 7:
			beam(Vector3(-w * 0.5 - 0.42, low - 0.12, (k - 3) * l / 6.4), Vector3(w * 0.5 + 0.42, low - 0.12, (k - 3) * l / 6.4), 0.2)
		timber_walls(up, low)
		y += up.y
	else:
		up = Vector3(w, 0, l)
	var rise := up.x * some(0.62, 0.78)
	stuff("plain", look.wall)
	gable(up.x - 0.1, up.z - 0.05, y, rise)
	wood()
	for e: float in [-1, 1]:
		beam(Vector3(0, y, e * up.z * 0.5), Vector3(0, y + rise * 0.8, e * up.z * 0.5), 0.2)
		beam(Vector3(-up.x * 0.28, y + rise * 0.4, e * up.z * 0.5), Vector3(up.x * 0.28, y + rise * 0.4, e * up.z * 0.5), 0.18)
	roof(up.x, up.z, y, rise, "thatch" if variant % 5 == 3 else "shingles", 0.6)
	var f := -l * 0.5
	var side: float = one_of([-1.0, 1.0])
	door(Vector3(side * w * 0.16, 0, f - 0.02), 0)
	window(Vector3(-side * w * 0.27, 1.5, f), 0, 0.85, 1.0, true, true)
	lantern(Vector3(side * (w * 0.16 + 0.95), 2.0, f - 0.3))
	for e: float in [-1, 1]:
		window(Vector3(e * w * 0.5, 1.5, some(-1, 0)), -90 * e, 0.9, 1.0, true, variant % 2 == 0)
		window(Vector3(e * w * 0.5, 1.5, l * 0.3), -90 * e, 0.7, 0.9, false)
		if tall:
			for k: float in [-0.27, 0.05]:
				window(Vector3(e * up.x * 0.5, low + 1.3, up.z * (k + 0.1)), -90 * e, 0.8, 1.0, k < 0, false)
			window(Vector3(0, low + 1.35, e * up.z * 0.5), 0 if e < 0 else 180, 1.3, 1.1, true, e < 0)
	window(Vector3(0.0, y + rise * 0.36, -up.z * 0.5), 0, 0.6, 0.6, false)
	chimney(Vector3(-side * (w * 0.5 + (0.45 if not tall else 0.7)), 0, l * 0.16), y + rise * 0.95, 0.85)
	if variant % 3 != 0: _dormer(Vector3(side * up.x * 0.26, y + rise * 0.26, up.z * 0.08), -90 * side)
	if variant % 3 == 2: _wing(Vector3(side * (w * 0.5 + 1.2), 0, l * 0.2))
func _dormer(at: Vector3, yaw: float) -> void:
	stuff("plain", look.wall)
	block(Vector3(1.4, 1.3, 1.6), at + Vector3.UP * 0.5, yaw, 0)
	window(on(at, yaw, Vector3(0, 0.6, -0.8)), yaw, 0.7, 0.75, false)
	stuff("wood", look.roof)
	for s: float in [-1, 1]:
		for k in 4:
			block(Vector3(1.25, 0.09, 0.55), Vector3.ZERO)
			turn(Vector3.BACK, -s * 42 + some(-2, 2))
			move(Vector3(s * 0.46, 1.5, -0.95 + k * 0.53))
			turn(Vector3.UP, yaw)
			move(at)
func _wing(at: Vector3) -> void:
	stone(0.95)
	block(Vector3(2.6, 2.4, 3.0), at + Vector3.UP * 1.1, 0, 0.07)
	var out := signf(at.x)
	stuff("wood", look.roof)
	for i in 6:
		for k in 6:
			block(Vector3(0.75, 0.08, some(0.5, 0.62)), Vector3.ZERO)
			turn(Vector3.BACK, -out * 28 + some(-3, 3))
			move(at + Vector3(out * (i * 0.52 - 1.2), 3.7 - i * 0.28, -1.55 + k * 0.62))
	window(at + Vector3(0, 1.2, -1.52), 0, 0.8, 0.8, true)
	wood()
	beam(at + Vector3(-1.3, 2.3, -1.55), at + Vector3(1.3, 2.3, -1.55), 0.2)

func _cottage() -> void:
	_roofs()
	var w := some(4.8, 5.6)
	var l := some(4.6, 5.6)
	stuff("plain", look.wall)
	block(Vector3(w, 2.6, l), Vector3(0, 1.1, 0), 0, 0.12)
	stuff("rock", look.stone)
	for k in 34:
		var side: int = one_of([0, 90, 180, 270])
		var wide := w if side % 180 == 0 else l
		var deep := l if side % 180 == 0 else w
		lump(some(0.2, 0.36), on(Vector3(0, some(0, 0.35), 0), side, Vector3(some(-0.5, 0.5) * wide, 0, -deep * 0.5)), Vector3(1, 0.75, 0.7), 0.25, 6)
	var rise := w * 0.72
	stuff("plain", look.wall)
	gable(w, l - 0.1, 2.35, rise)
	wood()
	for sx: float in [-1, 1]:
		for sz: float in [-1, 1]:
			stick(Vector3(sx * w * 0.5, 0, sz * l * 0.5), Vector3(sx * w * 0.5, 2.5, sz * l * 0.5), 0.17)
	roof(w, l, 2.3, rise, "thatch", 0.75)
	door(Vector3(0.3, 0, -l * 0.5 - 0.02), 0, 1.0, 1.95, false)
	window(Vector3(-w * 0.3, 1.35, -l * 0.5), 0, 0.7, 0.8, true, true)
	window(Vector3(0, 3.2, -l * 0.5 + 0.06), 0, 0.6, 0.6, false)
	for e: float in [-1, 1]: window(Vector3(e * w * 0.5, 1.35, 0.4), -90 * e, 0.8, 0.8, true, true)
	chimney(Vector3(w * 0.2, 2.2, l * 0.25), rise + 1.3, 0.7)
	lantern(Vector3(1.25, 1.8, -l * 0.5 - 0.25))

func _cabin() -> void:
	_roofs()
	var w := some(4.4, 5.2)
	var l := some(5.0, 6.0)
	stuff("rock", look.stone)
	for k in 20:
		var a := k * TAU / 20
		lump(0.42, Vector3(cos(a) * w * 0.55, 0.05, sin(a) * l * 0.53).clamp(Vector3(-w * 0.5, 0, -l * 0.5), Vector3(w * 0.5, 1, l * 0.5)), Vector3(1, 0.7, 1), 0.2, 6)
	log_walls(Vector3(w, 2.5, l), 0.2)
	var rise := w * 0.62
	stuff("planks", look.wood * 1.2)
	gable(w, l - 0.2, 2.6, rise)
	roof(w, l, 2.6, rise, "shingles", 0.75)
	door(Vector3(0.5, 0.25, -l * 0.5 - 0.15), 0, 1.0, 2.0, false)
	window(Vector3(-1.1, 1.5, -l * 0.5 - 0.15), 0, 0.8, 0.8)
	for e: float in [-1, 1]: window(Vector3(e * (w * 0.5 + 0.15), 1.5, 0.3), -90 * e, 0.8, 0.8)
	chimney(Vector3(w * 0.5 + 0.5, 0, l * 0.1), 2.6 + rise * 1.05, 0.85)
	wood(1.1)
	for e: float in [-1, 1]:
		stick(Vector3(e * w * 0.45, 0, -l * 0.5 - 1.3), Vector3(e * w * 0.45, 2.5, -l * 0.5 - 1.3), 0.14)
		beam(Vector3(e * w * 0.45, 2.5, -l * 0.5 - 1.4), Vector3(e * w * 0.45, 2.9, -l * 0.5), 0.14)
	for k in 8:
		stuff("wood", look.roof)
		block(Vector3(0.6, 0.08, 1.9), Vector3.ZERO)
		turn(Vector3.RIGHT, 16 + some(-2, 2))
		move(Vector3((k - 3.5) * 0.62, 2.72, -l * 0.5 - 0.8))
	wood(1.15)
	for k in 7: block(Vector3(w, 0.1, 0.22), Vector3(0, 0.14, -l * 0.5 - 0.25 - k * 0.24), some(-0.7, 0.7))

func _barn() -> void:
	look.wall = near(Color(0.55, 0.17, 0.12), 0.05)
	_roofs()
	look.wall = near(Color(0.55, 0.17, 0.12), 0.04)
	var w := 7.0
	var l := 9.0
	stone_walls(Vector3(w, 0.8, l))
	stuff("planks", look.wall)
	block(Vector3(w - 0.1, 3.0, l - 0.1), Vector3(0, 2.2, 0), 0, 0)
	gable(w - 0.1, l - 0.1, 3.7, 3.8)
	for e: float in [-1, 1]:
		for k in 14:
			stuff("wood", near(look.wall, 0.04))
			var x := (k - 6.5) * w / 14.2
			var tall := 2.9 + 3.4 * (1 - absf(x) / (w * 0.5))
			block(Vector3(w / 14.2 - 0.03, tall, 0.1), Vector3(x, 0.8 + tall * 0.5, e * l * 0.5))
	stuff("wood", Color(0.85, 0.8, 0.7))
	for sx: float in [-1, 1]:
		for sz: float in [-1, 1]: beam(Vector3(sx * w * 0.5, 0.6, sz * l * 0.5), Vector3(sx * w * 0.5, 3.7, sz * l * 0.5), 0.3)
	roof(w, l, 3.6, 3.8, "shingles", 0.7)
	var f := -l * 0.5 - 0.08
	stuff("planks", look.wood)
	block(Vector3(3.2, 3.2, 0.1), Vector3(0, 1.6, f))
	stuff("wood", Color(0.85, 0.8, 0.7))
	for s: float in [-1, 1]:
		beam(Vector3(s * 1.65, 0, f - 0.08), Vector3(s * 1.65, 3.2, f - 0.08), 0.22)
		beam(Vector3(s * 1.5, 0.2, f - 0.1), Vector3(s * 0.08, 1.6, f - 0.1), 0.15)
		beam(Vector3(s * 1.5, 3.0, f - 0.1), Vector3(s * 0.08, 1.6, f - 0.1), 0.15)
	for h: float in [0.1, 1.6, 3.25]: beam(Vector3(-1.75, h, f - 0.08), Vector3(1.75, h, f - 0.08), 0.2)
	beam(Vector3(0, 0, f - 0.08), Vector3(0, 3.2, f - 0.08), 0.16)
	window(Vector3(0, 5.0, f), 0, 0.9, 0.9, false)
	for e: float in [-1, 1]: for k: float in [-2.5, 1.5]: window(Vector3(e * w * 0.5, 2.2, k), -90 * e, 0.9, 0.8)

func _round_roof(radius: float, y: float, high: float, bell := 0.25) -> void:
	stuff("planks", look.wood * 0.6)
	lathe(PackedVector2Array([Vector2(radius * 0.97, y + 0.02), Vector2(radius * 0.5, y + high * 0.42), Vector2(0.05, y + high)]), 16)
	var rows := maxi(5, int(high / 0.5))
	for i in rows:
		var t := float(i) / rows
		var at := func(u: float) -> Vector2: return Vector2(radius * (1 - u) - sin(u * PI) * radius * bell * 0.6, y + high * u)
		var a: Vector2 = at.call(t)
		var b: Vector2 = at.call(t + 1.0 / rows)
		var count := maxi(5, int(TAU * a.x / 0.55))
		var slope := rad_to_deg(atan2(b.y - a.y, a.x - b.x))
		stuff("wood", look.roof)
		for k in count:
			block(Vector3((b - a).length() * some(1.3, 1.5), 0.08, TAU * a.x / count * 1.02), Vector3(0, 0.05, 0))
			taper(1.0)
			turn(Vector3.BACK, -slope + 5 + some(-2, 2))
			move(Vector3((a.x + b.x) * 0.5, (a.y + b.y) * 0.5, 0))
			turn(Vector3.UP, (k + 0.5 * (i % 2)) * 360.0 / count + some(-1.5, 1.5))
	stuff("metal", Color(0.75, 0.55, 0.2))
	lump(0.16, Vector3(0, y + high + 0.1, 0))
	drum(0.04, 0.9, Vector3(0, y + high, 0), 6)
func _round_walls(radius: float, top: float, high: float, what := "blocks") -> void:
	stuff(what, look.stone if what == "blocks" else look.wall)
	lathe(PackedVector2Array([Vector2(0, -0.6), Vector2(radius * 1.12, -0.6), Vector2(radius * 1.1, 0.5), Vector2(radius, 0.9), Vector2(top, high), Vector2(0, high)]), 18)
	stuff("rock", look.stone * 1.08)
	for k in int(radius * high * 1.4):
		var h := some(0.1, 1.0 if what != "blocks" else high - 0.4)
		var r := lerpf(radius, top, h / high)
		block(Vector3(0.22, some(0.22, 0.36), some(0.35, 0.65)), Vector3(r, h, 0), 0, 0.05)
		turn(Vector3.UP, some(0, 360))

func _tower() -> void:
	_roofs()
	_round_walls(2.3, 1.9, 8.5)
	stuff("wood", look.wood)
	for k in 12:
		beam(Vector3(1.7, 7.4, 0), Vector3(2.5, 8.3, 0), 0.2)
		turn(Vector3.UP, k * 30)
	stuff("plain", look.wall)
	lathe(PackedVector2Array([Vector2(0, 8.3), Vector2(2.45, 8.3), Vector2(2.5, 10.2), Vector2(0, 10.2)]), 14)
	wood()
	for k in 14:
		beam(Vector3(2.48, 8.3, 0), Vector3(2.5, 10.2, 0), 0.18)
		turn(Vector3.UP, k * 360.0 / 14)
	ring(2.5, 0.14, 14)
	move(Vector3(0, 8.35, 0))
	_round_roof(3.2, 10.1, 4.6)
	door(Vector3(0, 0, -2.42), 0, 1.1, 2.1, true)
	for k in 5: window(on(Vector3(0, 9.25, 0), 38 + k * 72, Vector3(0, 0, -2.4)), 38 + k * 72, 0.7, 0.9, false)
	for k in 3: window(on(Vector3(0, 3.2 + k * 1.5, 0), 40 + k * 120, Vector3(0, 0, -2.12 + k * 0.06)), 40 + k * 120, 0.5, 0.9, false)
	pennant(Vector3(0, 15.4, 0))
## A flag.
func pennant(at: Vector3, color := Color(0, 0, 0, 0)) -> void:
	stuff("cloth", look.cloth if color.a == 0 else color)
	var path := []
	for i in 7: path.append(at + Vector3(i * 0.2, -0.28, sin(i * 1.1) * 0.09))
	ribbon(path, [0.28, 0.27, 0.25, 0.21, 0.16, 0.1, 0.01], Vector3.UP)

func _church() -> void:
	_roofs()
	var w := 6.0
	var l := 10.0
	stone_walls(Vector3(w, 4.2, l))
	stuff("blocks", look.stone)
	gable(w, l, 4.2, 4.2)
	roof(w, l, 4.15, 4.3, "shingles", 0.5)
	stuff("rock", look.stone * 1.05)
	for e: float in [-1, 1]:
		for k: float in [-3.2, 0, 3.2]:
			block(Vector3(0.9, 3.2, 0.6), Vector3(e * 3.2, 1.5, k))
			block(Vector3(0.5, 1.0, 0.5), Vector3(e * 3.05, 3.4, k))
		for k: float in [-1.6, 1.6]: window(Vector3(e * 3.0, 2.2, k), -90 * e, 0.8, 2.0, false)
	stone()
	block(Vector3(3.2, 9.0, 3.2), Vector3(0, 4.2, -l * 0.5 - 1.0), 0, 0.1)
	stuff("rock", look.stone * 1.1)
	for h: float in [3.0, 6.0, 8.6]: block(Vector3(3.5, 0.28, 3.5), Vector3(0, h, -l * 0.5 - 1.0))
	for side: int in [0, 90, 270]: window(on(Vector3(0, 7.3, -l * 0.5 - 1.0), side, Vector3(0, 0, -1.6)), side, 0.9, 1.5, false)
	window(Vector3(0, 4.5, -l * 0.5 - 2.6), 0, 1.0, 1.4, false)
	stuff("planks", look.wood * 0.6)
	cone(2.5, 0.1, 5.2, 4)
	turn(Vector3.UP, 45)
	move(Vector3(0, 11.3, -l * 0.5 - 1))
	for side in 4:
		for i in 9:
			var half := 1.95 * (1 - i / 9.0)
			var n := maxi(1, int(half * 2 / 0.55))
			stuff("wood", look.roof)
			for k in n:
				block(Vector3(half * 2 / n - 0.02, 0.8, 0.08), Vector3.ZERO, 0, 0)
				turn(Vector3.RIGHT, 18.5 + some(-2, 2))
				move(Vector3((k + 0.5 - n * 0.5) * half * 2 / n, 8.95 + i * 0.57, -half - 0.08))
				turn(Vector3.UP, side * 90)
				move(Vector3(0, 0, -l * 0.5 - 1))
	stuff("metal", Color(0.8, 0.6, 0.2))
	block(Vector3(0.1, 1.3, 0.1), Vector3(0, 14.3, -l * 0.5 - 1))
	block(Vector3(0.7, 0.1, 0.1), Vector3(0, 14.5, -l * 0.5 - 1))
	door(Vector3(0, 0, -l * 0.5 - 2.65), 0, 1.5, 2.5, true)

func _windmill() -> void:
	_roofs()
	_round_walls(3.0, 2.0, 7.5, "plain" if variant % 2 else "blocks")
	wood()
	for k in 10:
		beam(Vector3(2.0, 6.7, 0), Vector3(2.9, 7.4, 0), 0.18)
		turn(Vector3.UP, k * 36)
	stuff("planks", look.wood * 1.2)
	drum(3.0, 0.16, Vector3(0, 7.4, 0), 16)
	wood()
	for k in 16:
		beam(Vector3(2.85, 7.5, 0), Vector3(2.85, 8.4, 0), 0.11)
		turn(Vector3.UP, k * 22.5)
	ring(2.85, 0.07, 20)
	move(Vector3(0, 8.4, 0))
	stuff("plain", look.wall)
	drum(2.0, 2.0, Vector3(0, 7.5, 0), 14, 1.9)
	_round_roof(2.5, 9.4, 3.0, 0.1)
	door(Vector3(0, 0, -3.02), 0, 1.1, 2.1, true)
	for k: int in [60, 180, 300]: window(on(Vector3(0, 3.6, 0), k, Vector3(0, 0, -2.6)), k, 0.8, 1.0)
	window(Vector3(0.9, 8.6, -1.72), -20, 0.6, 0.7, false)
	var hub := Vector3(0, 9.0, -2.9)
	wood()
	stick(hub + Vector3(0, 0, 2.0), hub + Vector3(0, 0, -0.3), 0.24)
	stuff("metal", Color(0.2, 0.18, 0.16))
	lump(0.36, hub + Vector3(0, 0, -0.25))
	for k in 4:
		var turned := Basis(Vector3.FORWARD, deg_to_rad(18 + k * 90))
		var p := func(x: float, y: float) -> Vector3: return hub + turned * Vector3(x, y, 0)
		wood()
		beam(p.call(0, 0), p.call(0, 5.6), 0.2)
		for i in 9:
			beam(p.call(-0.12, 1.0 + i * 0.55), p.call(1.35, 1.0 + i * 0.55), 0.07)
		beam(p.call(1.35, 0.95), p.call(1.35, 5.5), 0.08)
		beam(p.call(0.65, 0.95), p.call(0.65, 5.5), 0.06)
		stuff("cloth", Color(0.9, 0.84, 0.7))
		box(Vector3(1.3, 4.4, 0.03))
		bevel(0.01)
		move(Vector3(0.67, 3.25, 0.07))
		turn(Vector3.FORWARD, 18 + k * 90)
		move(hub)

func _hut() -> void:
	var r := some(2.4, 2.9)
	wood(1.2)
	for k in 12:
		var a := k * TAU / 12
		stick(Vector3(cos(a) * r, -0.6, sin(a) * r), Vector3(cos(a) * r, 0.9, sin(a) * r), 0.14)
	for k in 12:
		stuff("wood", near(look.wood * 1.5, 0.05))
		block(Vector3(0.5, 0.12, r * 2.1 * sqrt(maxf(0.1, 1 - pow((k - 5.5) / 6.2, 2)))), Vector3((k - 5.5) * r / 6, 0.85, 0))
	stuff("plain", near(Color(0.85, 0.64, 0.34), 0.04))
	for k in 34:
		if k > 23 and k < 28: continue
		var a := k * TAU / 34
		stick(Vector3(cos(a) * r * 0.86, 0.85, sin(a) * r * 0.86), Vector3(cos(a) * r * 0.86, 3.0, sin(a) * r * 0.86), 0.2, 0.19, 6)
	stuff("plain", Color(0.1, 0.07, 0.05))
	drum(r * 0.78, 2.0, Vector3(0, 0.9, 0), 12)
	for i in 4:
		stuff("thatch", look.straw * (0.85 + 0.06 * i))
		var low := r * (1.45 - i * 0.36)
		cone(low, low * 0.52, 1.15, 14)
		move(Vector3(0, 3.0 + i * 0.75, 0))
		leaves(Vector3(0, 2.55 + i * 0.75, 0), Vector3(low, 0.15, low), int(low * 50), look.straw * (0.85 + 0.06 * i), 0.4, 0.11, 1.2, 0.2, false, 0.1)
	lump(0.3, Vector3(0, 6.1, 0))
	stuff("wood", look.wood * 1.4)
	for k in 4: block(Vector3(1.5, 0.12, 0.4), Vector3(0, 0.62 - k * 0.22, -r - 0.2 - k * 0.34))

func _adobe() -> void:
	var w := some(5, 6)
	var l := some(5, 6)
	look.wall = near(Color(0.8, 0.56, 0.36), 0.05)
	stuff("plain", look.wall)
	block(Vector3(w, 3.6, l), Vector3(0, 1.4, 0), 0, 0.3)
	block(Vector3(w + 0.25, 0.4, l + 0.25), Vector3(0, 3.2, 0), 0, 0.18)
	if variant % 2 == 0: block(Vector3(w * 0.55, 2.4, l * 0.6), Vector3(w * 0.15, 4.4, l * 0.12), 0, 0.25)
	else: block(Vector3(2.6, 2.6, 3.0), Vector3(w * 0.5 + 1.0, 1.1, 0.6), 0, 0.25)
	wood(1.2)
	for k in 6: for e: float in [-1, 1]: stick(Vector3((k - 2.5) * w / 6.4, 2.8, e * (l * 0.5 + 0.45)), Vector3((k - 2.5) * w / 6.4, 2.8, e * l * 0.4), 0.12)
	door(Vector3(-0.6, 0, -l * 0.5 - 0.02), 0, 1.1, 2.0, false)
	window(Vector3(1.3, 1.6, -l * 0.5), 0, 0.8, 0.8)
	for e: float in [-1, 1]: window(Vector3(e * w * 0.5, 1.6, 0), -90 * e, 0.8, 0.8, false)
	_awning(Vector3(-0.6, 2.5, -l * 0.5), 3.0, 1.6)
	stuff("plain", Color(0.66, 0.36, 0.22))
	lathe(PackedVector2Array([Vector2(0.01, 0), Vector2(0.3, 0), Vector2(0.46, 0.4), Vector2(0.28, 0.75), Vector2(0.34, 0.85), Vector2(0.2, 0.85)]), 10)
	move(Vector3(w * 0.42, 0, -l * 0.5 - 0.5))
func _awning(at: Vector3, wide: float, out: float) -> void:
	var n := int(wide / 0.38)
	for k in n:
		stuff("cloth", look.cloth if k % 2 else Color(0.93, 0.87, 0.74))
		block(Vector3(wide / n, 0.05, out), Vector3.ZERO, 0, 0)
		turn(Vector3.RIGHT, 22)
		move(at + Vector3((k + 0.5 - n * 0.5) * wide / n, 0, -out * 0.5))
		block(Vector3(wide / n, 0.3, 0.04), at + Vector3((k + 0.5 - n * 0.5) * wide / n, -out * 0.2 - 0.16, -out * 0.97), 0, 0)
	wood()
	for s: float in [-1, 1]: stick(Vector3(at.x + s * wide * 0.48, 0, at.z - out * 0.95), Vector3(at.x + s * wide * 0.48, at.y - out * 0.2, at.z - out * 0.95), 0.08)

func _tent() -> void:
	var c := near(look.cloth.lerp(Color(0.85, 0.75, 0.55), 0.3 if variant % 2 else 0.8), 0.05)
	stuff("cloth", c)
	gable(3.2, 3.6, 0, 2.4)
	stuff("plain", Color(0.14, 0.09, 0.06))
	gable(1.2, 3.64, 0, 1.9)
	stuff("cloth", c * 1.08)
	for s: float in [-1, 1]:
		block(Vector3(0.06, 3.0, 4.0), Vector3(0, 0, 0))
		turn(Vector3.BACK, s * 34)
		move(Vector3(s * 0.82, 1.22, 0))
	wood()
	for e: float in [-1, 1]:
		stick(Vector3(-1.75, -0.1, e * 1.9), Vector3(0.2, 2.8, e * 1.9), 0.07)
		stick(Vector3(1.75, -0.1, e * 1.9), Vector3(-0.2, 2.8, e * 1.9), 0.07)

func _stall() -> void:
	look.cloth = one_of([look.cloth, Color(0.2, 0.42, 0.5), Color(0.78, 0.5, 0.14), Color(0.35, 0.45, 0.2)])
	wood(1.2)
	for s: float in [-1, 1]:
		for z: float in [-0.8, 0.9]: stick(Vector3(s * 1.5, 0, z), Vector3(s * 1.5, 2.4 if z > 0 else 2.1, z), 0.09)
		beam(Vector3(s * 1.5, 0.85, -0.8), Vector3(s * 1.5, 0.85, 0.5), 0.12)
	for k in 4:
		stuff("wood", near(look.wood * 1.4, 0.05))
		block(Vector3(3.2, 0.09, 0.3), Vector3(0, 0.93, -0.75 + k * 0.32), some(-1, 1))
	stuff("planks", look.wood * 1.2)
	block(Vector3(3.0, 0.7, 0.08), Vector3(0, 0.5, -0.82))
	var n := 8
	for k in n:
		stuff("cloth", look.cloth if k % 2 else Color(0.93, 0.87, 0.74))
		block(Vector3(3.6 / n, 0.06, 2.5), Vector3.ZERO, 0, 0)
		turn(Vector3.RIGHT, 13)
		move(Vector3((k - 3.5) * 3.6 / n, 2.42, 0))
		block(Vector3(3.6 / n, 0.34, 0.05), Vector3((k - 3.5) * 3.6 / n, 1.97, -1.22), 0, 0)
	for k in 4:
		wood(1.5)
		block(Vector3(0.62, 0.2, 0.5), Vector3((k - 1.5) * 0.74, 1.06, -0.5), some(-5, 5))
		stuff("plain", one_of([Color(0.85, 0.2, 0.12), Color(0.95, 0.6, 0.1), Color(0.5, 0.65, 0.15), Color(0.6, 0.2, 0.4), Color(0.9, 0.8, 0.4)]))
		for j in 9: lump(0.1, Vector3((k - 1.5) * 0.74 + some(-0.22, 0.22), 1.2 + some(0, 0.08), -0.5 + some(-0.18, 0.18)), Vector3.ONE, 0.1, 6)

func _bridge() -> void:
	stone()
	var n := 14
	var at := func(t: float) -> Vector3: return Vector3(lerpf(-5, 5, t), sin(t * PI) * 1.5, 0)
	for i in n:
		var a: Vector3 = at.call(float(i) / n)
		var b: Vector3 = at.call(float(i + 1) / n)
		var m := (a + b) * 0.5
		var slope := rad_to_deg(atan2(b.y - a.y, b.x - a.x))
		for z: float in [-1, 1]:
			stuff("rock", look.stone * some(0.9, 1.12))
			block(Vector3(0.86, some(0.85, 1.0), 0.42), Vector3.ZERO, 0, 0.07)
			turn(Vector3.BACK, slope + some(-2, 2))
			move(m + Vector3(0, 0.45, z * 1.5))
		stuff("cobbles", look.stone * 0.95)
		block(Vector3(0.82, 0.5, 3.0), Vector3.ZERO, 0, 0)
		turn(Vector3.BACK, slope)
		move(m - Vector3.UP * 0.12)
		for z: float in [-1, 1]:
			stuff("rock", look.stone * some(0.85, 1.0))
			block(Vector3(0.7, 0.7, 0.5), Vector3.ZERO, 0, 0.06)
			turn(Vector3.BACK, rad_to_deg(atan2((0.5 - (i + 0.5) / n) * 5.0, 2.0)))
			move(Vector3(m.x * 0.82, sin((i + 0.5) / n * PI) * 1.75 - 1.1, z * 1.42))
	for s: float in [-1, 1]:
		stuff("blocks", look.stone * 0.95)
		block(Vector3(1.8, 3.4, 3.3), Vector3(s * 4.9, -1.5, 0), 0, 0.1)
		stuff("rock", look.stone * 1.1)
		for z: float in [-1, 1]:
			block(Vector3(0.75, 1.7, 0.75), Vector3(s * 5.1, 0.6, z * 1.5))
			block(Vector3(0.95, 0.22, 0.95), Vector3(s * 5.1, 1.5, z * 1.5))

func _dock() -> void:
	wood(1.1)
	for k in 5:
		for s: float in [-1, 1]: stick(Vector3(s * 0.95, -2.6, -k * 2.2), Vector3(s * 0.95, some(0.75, 1.1), -k * 2.2), 0.15)
		beam(Vector3(-1.2, 0.25, -k * 2.2), Vector3(1.2, 0.25, -k * 2.2), 0.18)
	for k in 30:
		stuff("wood", near(look.wood * 1.5, 0.06))
		block(Vector3(2.1 + some(-0.1, 0.1), 0.09, 0.28), Vector3(some(-0.05, 0.05), 0.4, 0.4 - k * 0.32), some(-2, 2))

## A boat's planked sides, its keel at y = 0 and its bow to -z.
func hull(long: float, wide: float, deep: float, thick := 0.15) -> void:
	# planks run along ribs, each row a ribbon of a solid skin
	var rows := 5
	var steps := 9
	var rim := func(t: float, h: float) -> Vector3: # t: 0 stern to 1 bow; h: 0 keel to 1 edge
		var w := wide * 0.5 * pow(sin(clampf(0.14 + t * 0.86, 0, 1) * PI), 0.55) * (0.35 + 0.65 * sqrt(h))
		if t > 0.97: w = 0.04
		return Vector3(w, deep * h + pow(absf(t - 0.45) * 1.8, 2.4) * deep * 0.55, lerpf(long * 0.5, -long * 0.5, t) - h * (0.14 * long if t > 0.8 else 0.0) * (t - 0.8) * 5)
	for s: float in [-1, 1]:
		for r in rows:
			stuff("wood", near(look.wood * (1.15 if r < rows - 1 else 0.7), 0.03))
			for i in steps:
				var a: Vector3 = rim.call(float(i) / steps, (r + 0.5) / rows)
				var b: Vector3 = rim.call(float(i + 1) / steps, (r + 0.5) / rows)
				a.x *= s
				b.x *= s
				var more := (b - a).normalized() * 0.04
				beam(a - more, b + more, deep / rows * 1.3, thick)
## Full of wind from behind (+z): the middle of its top there, wide to each side, so high; paint first.
func sail(at: Vector3, wide: float, high: float) -> void:
	for k in 4:
		var path := []
		var wides := []
		var x := (k - 1.5) * 0.5
		for i in 9:
			var t := i / 8.0
			path.append(at + Vector3(x * wide * (0.94 + 0.1 * t), -high * t, -sin(t * PI * 0.95) * high * 0.3 * (1.1 - 0.5 * absf(x))))
			wides.append(wide * 0.252 * (0.94 + 0.1 * t))
		ribbon(path, wides, Vector3(1, 0, (-0.16 if x < 0 else 0.16) * (1.0 if absf(x) > 0.5 else 0.4)))

func _boat() -> void:
	hull(4.2, 1.7, 0.7, 0.1)
	wood(1.3)
	for k: float in [-0.9, 0.5]: block(Vector3(1.35, 0.08, 0.34), Vector3(0, 0.5, k))
	for s: float in [-1, 1]: stick(Vector3(s * 0.3, 0.6, -1.4), Vector3(s * 1.3, 0.75, 1.3), 0.04)
	block(Vector3(1.2, 0.1, 3.0), Vector3(0, 0.12, 0))
func _ship() -> void:
	look.wood = look.wood * 1.1
	hull(15.0, 4.6, 2.8, 0.24)
	stuff("planks", look.wood * 1.25)
	prism(PackedVector2Array([Vector2(-1.6, 6.6), Vector2(1.6, 6.6), Vector2(2.1, 2), Vector2(2.0, -2.5), Vector2(0.9, -6.2), Vector2(-0.9, -6.2), Vector2(-2.0, -2.5), Vector2(-2.1, 2)]), 0.3)
	move(Vector3(0, 2.2, 0))
	block(Vector3(4.1, 2.6, 3.2), Vector3(0, 3.0, 6.0), 0, 0.12)
	wood(0.8)
	block(Vector3(4.5, 0.24, 3.7), Vector3(0, 4.3, 5.9))
	for k in 9:
		for s: float in [-1, 1]: beam(Vector3(s * 2.15, 4.3, 4.2 + k * 0.42), Vector3(s * 2.15, 5.2, 4.2 + k * 0.42), 0.1)
	for s: float in [-1, 1]: beam(Vector3(s * 2.15, 5.2, 4.1), Vector3(s * 2.15, 5.25, 7.7), 0.16)
	for k: float in [-1.1, 0, 1.1]: window(Vector3(k, 3.4, 7.62), 180, 0.7, 0.8, false)
	for s: float in [-1, 1]: lantern(Vector3(s * 1.9, 5.7, 7.6))
	for m: Array in [[2.4, 11.5, 1.0], [-2.6, 10.0, 0.85]]:
		wood(1.2)
		stick(Vector3(0, 1, m[0]), Vector3(0, m[1] + 1.2, m[0]), 0.24, 0.14)
		for j in 2:
			var y: float = m[1] - j * 4.2 * m[2]
			var wide: float = (2.3 + j * 0.7) * m[2]
			wood(1.1)
			stick(Vector3(-wide - 0.3, y, m[0] - 0.2), Vector3(wide + 0.3, y, m[0] - 0.2), 0.12)
			stuff("cloth", Color(0.93, 0.86, 0.7) if (j + int(m[0])) % 2 else look.cloth)
			sail(Vector3(0, y, m[0] - 0.3), wide, 3.8 * m[2])
		pennant(Vector3(0, m[1] + 1.1, m[0]))
	stuff("plain", Color(0.25, 0.2, 0.14))
	for s: float in [-1, 1]:
		for z: float in [0.2, 1.6, 3.6]: stick(Vector3(s * 2.1, 2.9, z + 0.8), Vector3(0, 9.0, 2.4), 0.04, 0.04, 4)
		for z: float in [-4.2, -2.2]: stick(Vector3(s * 1.8, 2.9, z), Vector3(0, 8.0, -2.6), 0.04, 0.04, 4)
	wood()
	stick(Vector3(0, 3.0, -6.0), Vector3(0, 5.0, -10.5), 0.18, 0.1)
	stuff("plain", Color(0.25, 0.2, 0.14))
	stick(Vector3(0, 5.0, -10.4), Vector3(0, 10.5, -2.6), 0.04, 0.04, 4)
# --- props ---

func _well() -> void:
	for i in 3:
		for k in 11:
			stuff("rock", look.stone * some(0.85, 1.12))
			block(Vector3(0.36, 0.3, 0.6), Vector3(1.0, 0.12 + i * 0.28, 0), 0, 0.06)
			turn(Vector3.UP, (k + 0.5 * (i % 2)) * 360.0 / 11 + some(-2, 2))
	stuff("plain", Color(0.05, 0.1, 0.13))
	drum(0.9, 0.55, Vector3.ZERO, 12)
	wood()
	for s: float in [-1, 1]: beam(Vector3(s * 1.05, 0, 0), Vector3(s * 1.05, 2.5, 0), 0.18)
	stick(Vector3(-1.2, 1.9, 0), Vector3(1.25, 1.9, 0), 0.11)
	stuff("plain", Color(0.6, 0.48, 0.3))
	stick(Vector3(0.1, 1.9, 0), Vector3(0.1, 1.2, 0), 0.03)
	wood(1.3)
	drum(0.16, 0.32, Vector3(0.1, 0.9, 0), 8, 0.2)
	stuff("wood", look.roof)
	for s: float in [-1, 1]:
		for k in 5:
			for i in 2:
				block(Vector3(0.75, 0.07, 0.56), Vector3.ZERO)
				turn(Vector3.BACK, -s * 40 + some(-3, 3))
				move(Vector3(s * (0.28 + i * 0.5), 2.9 - i * 0.42, (k - 2) * 0.0))
				turn(Vector3.UP, 90)
				move(Vector3((k - 2) * 0.56, 0, 0))
	wood()
	beam(Vector3(-1.5, 3.16, 0), Vector3(1.5, 3.16, 0), 0.16)
func _fountain() -> void:
	for k in 14:
		stuff("rock", look.stone * some(0.95, 1.15))
		block(Vector3(0.4, 0.75, 1.1), Vector3(2.3, 0.3, 0), 0, 0.07)
		turn(Vector3.UP, k * 360.0 / 14)
	stuff("plain", Color(0.2, 0.5, 0.6))
	drum(2.2, 0.45, Vector3.ZERO, 16)
	stuff("rock", look.stone * 1.1)
	lathe(PackedVector2Array([Vector2(0.01, 0), Vector2(0.6, 0), Vector2(0.3, 0.6), Vector2(0.25, 1.4), Vector2(1.0, 1.7), Vector2(1.1, 1.9), Vector2(0.3, 1.8), Vector2(0.18, 2.6), Vector2(0.3, 2.8), Vector2(0.01, 2.95)]), 14)
	leaves(Vector3(0, 1.8, 0), Vector3(1.1, 0.1, 1.1), 60, Color(0.7, 0.9, 1.0), 1.2, 0.08, 1.6, 0.3, false)
func _cart() -> void:
	for k in 5:
		stuff("wood", near(look.wood * 1.4, 0.05))
		block(Vector3(0.3, 0.09, 2.4), Vector3((k - 2) * 0.31, 0.8, 0))
	for s: float in [-1, 1]:
		for h in 2:
			stuff("wood", near(look.wood * 1.25, 0.05))
			block(Vector3(0.07, 0.24, 2.4), Vector3(s * 0.82, 1.0 + h * 0.28, 0))
		wood()
		for z: float in [-1.05, 0, 1.05]: block(Vector3(0.1, 0.85, 0.12), Vector3(s * 0.88, 1.1, z))
		for k in 8:
			beam(Vector3(s * 1.02, 0.6, 0), Vector3(s * 1.02, 0.6 + 0.55 * cos(k * TAU / 8), 0.55 * sin(k * TAU / 8)), 0.07)
		ring(0.58, 0.07, 18)
		turn(Vector3.BACK, 90)
		move(Vector3(s * 1.02, 0.6, 0))
		stick(Vector3(s * 0.55, 0.75, -1.1), Vector3(s * 0.5, 0.45, -3.0), 0.07)
	stick(Vector3(-1.1, 0.6, 0), Vector3(1.1, 0.6, 0), 0.08)
	stuff("wood", look.wood)
	for z: float in [-1.2, 1.2]: block(Vector3(1.6, 0.5, 0.08), Vector3(0, 1.1, z))
	if variant % 3 == 0: _hay_at(Vector3(0, 1.25, 0), Vector3(0.75, 0.55, 1.1))
	elif variant % 3 == 1:
		for k in 4: _barrel_at(Vector3((k % 2) * 0.7 - 0.35, 0.85, (k / 2) * 0.9 - 0.45), 0.75)
	else:
		for k in 14:
			stuff("plain", one_of([Color(0.9, 0.5, 0.1), Color(0.4, 0.55, 0.15), Color(0.8, 0.25, 0.15)]))
			lump(0.24, Vector3(some(-0.55, 0.55), 1.0 + some(0, 0.35), some(-0.9, 0.9)), Vector3.ONE, 0.1)
func _hay_at(at: Vector3, half: Vector3) -> void:
	stuff("thatch", look.straw)
	lump(1.0, at, half * 0.9, 0.15, 10)
	leaves(at, half, int(60 + 90 * half.length()), look.straw, 0.4, 0.06, 0.1, 0.1)
func _barrel_at(at: Vector3, size := 1.0) -> void:
	stuff("planks", near(look.wood * 1.35, 0.05))
	lathe(PackedVector2Array([Vector2(0.01, 0), Vector2(0.3, 0), Vector2(0.38, 0.28), Vector2(0.4, 0.45), Vector2(0.38, 0.62), Vector2(0.3, 0.9), Vector2(0.27, 0.9), Vector2(0.26, 0.84), Vector2(0.01, 0.84)]), 12)
	scale(Vector3.ONE * size)
	move(at)
	stuff("metal", Color(0.2, 0.18, 0.17))
	for h: float in [0.16, 0.74]:
		cone(0.375, 0.375, 0.07, 12)
		scale(Vector3.ONE * size)
		move(at + Vector3.UP * h * size)
func _barrel() -> void:
	_barrel_at(Vector3.ZERO)
	if variant % 2 == 0:
		_barrel_at(Vector3(0.8, 0, 0.25), 0.9)
		_crate_at(Vector3(0.1, 0, 0.85), 0.7, 20)
func _crate_at(at: Vector3, size: float, yaw := 0.0) -> void:
	stuff("planks", near(look.wood * 1.5, 0.05))
	block(Vector3.ONE * size * 0.92, at + Vector3.UP * size * 0.5, yaw)
	wood(1.2)
	var h := size * 0.46
	for sx: float in [-1, 1]:
		for sz: float in [-1, 1]:
			beam(on(at, yaw, Vector3(sx * h, 0, sz * h)), on(at, yaw, Vector3(sx * h, size, sz * h)), 0.11)
			beam(on(at, yaw, Vector3(-h, size * (0.06 if sx < 0 else 0.94), sz * h)), on(at, yaw, Vector3(h, size * (0.06 if sx < 0 else 0.94), sz * h)), 0.1)
			beam(on(at, yaw, Vector3(sz * h, size * (0.06 if sx < 0 else 0.94), -h)), on(at, yaw, Vector3(sz * h, size * (0.06 if sx < 0 else 0.94), h)), 0.1)
func _crate() -> void:
	_crate_at(Vector3.ZERO, 0.85, some(-20, 20))
	if variant % 2 == 0:
		_crate_at(Vector3(0.95, 0, 0.1), 0.7, some(-30, 30))
		_crate_at(Vector3(0.25, 0.86, 0.05), 0.6, some(-40, 40))
func _sack() -> void:
	for k in 2 + variant % 2:
		stuff("cloth", near(Color(0.7, 0.58, 0.4), 0.05))
		var at := Vector3(k * 0.55 - 0.4, 0.34, (k % 2) * 0.3)
		lump(0.36, at, Vector3(0.95, 1.1, 0.9), 0.15, 8)
		drum(0.08, 0.2, at + Vector3.UP * 0.32, 6, 0.16)
func _hay() -> void: _hay_at(Vector3(0, 0.6, 0), Vector3(1.2, 1.0, 1.2))
func _woodpile() -> void:
	for i in 4:
		for k in 6 - i:
			stuff("bark", look.wood * 0.9)
			var at := Vector3((k - (5 - i) * 0.5) * 0.3, 0.15 + i * 0.26, 0)
			stick(at + Vector3(0, 0, -0.6 + some(-0.06, 0.06)), at + Vector3(0, 0, 0.6), 0.14, 0.14, 7)
			stuff("wood", Color(0.78, 0.6, 0.38))
			for e: float in [-1, 1]:
				cylinder(0.12, 0.03, 7)
				turn(Vector3.RIGHT, 90)
				move(at + Vector3(0, 0, e * 0.66))
func _bench() -> void:
	wood(1.4)
	for k in 2: block(Vector3(1.7, 0.09, 0.22), Vector3(0, 0.48, k * 0.25 - 0.1), some(-1, 1))
	wood()
	for s: float in [-1, 1]: block(Vector3(0.14, 0.46, 0.45), Vector3(s * 0.6, 0.22, 0))
func _table() -> void:
	for k in 3:
		stuff("wood", near(look.wood * 1.4, 0.05))
		block(Vector3(1.9, 0.09, 0.32), Vector3(0, 0.8, (k - 1) * 0.33))
	wood()
	for s: float in [-1, 1]:
		beam(Vector3(s * 0.7, 0, -0.4), Vector3(s * 0.7, 0.8, 0.3), 0.1)
		beam(Vector3(s * 0.7, 0, 0.4), Vector3(s * 0.7, 0.8, -0.3), 0.1)
		block(Vector3(1.8, 0.08, 0.28), Vector3(0, 0.44, s * 0.85))
		for e: float in [-1, 1]: block(Vector3(0.1, 0.42, 0.24), Vector3(e * 0.6, 0.2, s * 0.85))
	stuff("plain", Color(0.7, 0.6, 0.45))
	drum(0.09, 0.2, Vector3(0.3, 0.84, 0.1), 8)
	drum(0.09, 0.2, Vector3(-0.5, 0.84, -0.15), 8)
func _sign() -> void:
	wood()
	stick(Vector3.ZERO, Vector3(0, 2.3, 0), 0.1)
	for k in 2 + variant % 2:
		stuff("wood", near(look.wood * 1.6, 0.05))
		block(Vector3(1.1, 0.28, 0.07), Vector3(0.25 if k % 2 else -0.25, 2.0 - k * 0.38, -0.1), some(-25, 25))
func _lamp() -> void:
	stuff("rock", look.stone)
	lump(0.26, Vector3(0, 0.05, 0), Vector3(1, 0.6, 1))
	wood()
	stick(Vector3(0, -0.2, 0), Vector3(0.04, 2.7, 0), 0.11, 0.08)
	beam(Vector3(-0.1, 2.6, 0), Vector3(0.65, 2.6, 0), 0.1)
	beam(Vector3(0, 2.1, 0), Vector3(0.45, 2.58, 0), 0.07)
	lantern(Vector3(0.55, 2.25, 0))
func _fence() -> void: # 2.4 m along x
	wood(1.3)
	for x: float in [-1.2, 0, 1.2]: stick(Vector3(x, -0.3, 0), Vector3(x + some(-0.05, 0.05), some(0.95, 1.15), some(-0.04, 0.04)), 0.09)
	for h: float in [0.4, 0.78]:
		stuff("wood", near(look.wood * 1.5, 0.05))
		beam(Vector3(-1.25, h + some(-0.06, 0.06), -0.08), Vector3(1.25, h + some(-0.06, 0.06), -0.08), 0.13, 0.07)
func _stone_wall() -> void: # 2.4 m along x
	for i in 3:
		var x := -1.25 + (i % 2) * 0.15
		while x < 1.15:
			var w := some(0.35, 0.6)
			stuff("rock", look.stone * some(0.85, 1.15))
			lump(0.5, Vector3(x + w * 0.5, 0.15 + i * 0.27, some(-0.04, 0.04)), Vector3(w, 0.36, 0.5 - i * 0.05), 0.12, 6)
			x += w * 0.92
func _gate() -> void:
	_stone_tower(Vector3(-2.6, 0, 0))
	_stone_tower(Vector3(2.6, 0, 0))
	wood()
	for h: float in [4.0, 4.5]: beam(Vector3(-3, h, 0), Vector3(3, h, 0), 0.35)
	for k in 6: beam(Vector3(k - 2.5, 4.0, 0), Vector3(k - 2.5, 5.0, 0), 0.22)
	lantern(Vector3(-1.4, 3.5, -0.4))
	lantern(Vector3(1.4, 3.5, -0.4))
func _stone_tower(at: Vector3, high := 5.0) -> void:
	stone()
	block(Vector3(1.5, high, 1.5), at + Vector3.UP * (high * 0.5 - 0.2), 0, 0.1)
	stuff("rock", look.stone * 1.1)
	block(Vector3(1.8, 0.3, 1.8), at + Vector3.UP * high)
	for sx: float in [-1, 1]: for sz: float in [-1, 1]: block(Vector3(0.5, 0.5, 0.5), at + Vector3(sx * 0.6, high + 0.35, sz * 0.6))
func _campfire() -> void:
	for k in 8:
		stuff("rock", look.stone * some(0.7, 1))
		lump(0.22, Vector3(cos(k * TAU / 8), 0.05, sin(k * TAU / 8)) * Vector3(0.65, 1, 0.65), Vector3(1, 0.8, 1), 0.2, 6)
	wood(0.6)
	for k in 5: stick(Vector3(cos(k * 1.3) * 0.45, 0.05, sin(k * 1.3) * 0.45), Vector3(0, 0.55, 0), 0.08)
	stuff("plain", Color(1, 0.45, 0.1), 5.0)
	lump(0.2, Vector3(0, 0.3, 0), Vector3(1, 2.0, 1), 0.3)
func _statue() -> void:
	stone()
	block(Vector3(1.6, 1.0, 1.6), Vector3(0, 0.4, 0))
	stuff("rock", look.stone * 1.1)
	block(Vector3(1.9, 0.24, 1.9), Vector3(0, 0.95, 0))
	var c: Color = look.stone * 0.95
	_body(Vector3(0, 1.05, 0), 1.35, {shirt = c, legs = c, skin = c, hair = c, boots = c}, "rock")
	stick(Vector3(0.6, 1.1, -0.3), Vector3(0.6, 4.0, -0.3), 0.06)
func _flowerpot() -> void:
	stuff("plain", Color(0.68, 0.36, 0.22))
	lathe(PackedVector2Array([Vector2(0.01, 0), Vector2(0.2, 0), Vector2(0.3, 0.4), Vector2(0.34, 0.42), Vector2(0.34, 0.48), Vector2(0.01, 0.44)]), 10)
	leaves(Vector3(0, 0.6, 0), Vector3(0.3, 0.25, 0.3), 40, look.leaf, 0.24, 0.14)
	leaves(Vector3(0, 0.72, 0), Vector3(0.3, 0.2, 0.3), 22, one_of([Color(0.9, 0.25, 0.3), Color(0.95, 0.75, 0.2), Color(0.8, 0.4, 0.8)]), 0.14, 0.14)
func _flag() -> void:
	wood()
	stick(Vector3(0, -0.3, 0), Vector3(0, 4.5, 0), 0.08, 0.05)
	pennant(Vector3(0, 4.2, 0))

# --- in the air ---

func _cloud() -> void:
	crooked = 0.0
	worn = 0.0
	set_sharp_angle(180)
	stuff("plain", Color(1.0, 1.0, 1.0), 0.5)
	for k in 16:
		var t := some(-1, 1)
		lump(some(0.9, 1.7) * (1.2 - absf(t) * 0.5), Vector3(t * 4.6, some(0.0, 1.5) * (1 - absf(t)), some(-1.5, 1.5) * (1 - t * t)), Vector3(1.15, 0.85, 1), 0.0, 18)
## Land that floats: its top is flat, at y = 0, 8 m wide; to jump on.
func _skyland() -> void:
	stuff("rock", near(Color(0.55, 0.45, 0.38), 0.05))
	var edge := PackedVector2Array()
	for p: Array in [[0.02, -4.6], [0.7, -4.0], [1.5, -2.8], [2.6, -1.7], [3.7, -0.9], [3.95, -0.45], [0.02, -0.4]]: edge.append(Vector2(p[0], p[1]))
	lathe(edge, 12)
	bumps(0.5, 1.6, dice.randi() % 999)
	for k in 9:
		var a := k * TAU / 9 + some(-0.3, 0.3)
		var out := some(0.7, 2.6)
		lump(some(0.55, 0.85), Vector3(cos(a) * out, out - 4.1, sin(a) * out), Vector3(1, some(1.2, 1.7), 1), 0.3, 7)
	stuff("plain", near(look.leaf * 1.1, 0.03))
	lathe(PackedVector2Array([Vector2(0.02, -0.7), Vector2(3.7, -0.75), Vector2(4.15, -0.45), Vector2(4.1, -0.12), Vector2(3.9, 0), Vector2(0.02, 0)]), 24)
	for k in 26: # grass hangs over its edge
		var a := k * TAU / 26 + some(-0.06, 0.06)
		ball(1, 12)
		var high := some(0.3, 0.75)
		scale(Vector3(some(0.42, 0.62), high, 0.4))
		turn(Vector3.UP, -rad_to_deg(a) + 90)
		move(Vector3(cos(a) * 3.82, 0.02 - high, sin(a) * 3.82))
	for k in 5:
		var a := some(0, TAU)
		leaves(Vector3(cos(a) * 3.3, 0.0, sin(a) * 3.3), Vector3(0.35, 0.1, 0.35), 14, look.leaf * 1.2, 0.28, 0.06, -1.0, 0.4, false)
	for k in 2:
		var c: Color = one_of([Color(0.95, 0.3, 0.3), Color(0.98, 0.8, 0.2), Color(0.98, 0.95, 0.9)])
		var a := some(0, TAU)
		for j in 3: leaves(Vector3(cos(a) * 3.2 + some(-0.3, 0.3), 0.28, sin(a) * 3.2 + some(-0.3, 0.3)), Vector3(0.05, 0.03, 0.05), 6, c, 0.11, 0.12, -0.1, 0.4)
func _coin() -> void:
	crooked = 0.0
	stuff("plain", Color(1.0, 0.72, 0.12), 0.25)
	cylinder(0.42, 0.1, 24)
	bevel(0.03, 2)
	turn(Vector3.RIGHT, 90)
	stuff("plain", Color(0.85, 0.5, 0.05), 0.15)
	cylinder(0.31, 0.112, 24)
	turn(Vector3.RIGHT, 90)
	stuff("plain", Color(1.0, 0.82, 0.25), 0.35)
	var star := PackedVector2Array()
	for k in 10: star.append(Vector2.from_angle(k * TAU / 10 - PI / 2) * (0.22 if k % 2 == 0 else 0.1))
	prism(star, 0.14)
	turn(Vector3.RIGHT, 90)

# --- for war ---

## 3 x 5 m, its colour look.cloth; its "turret" is another thing, to turn: at (0, 1.35, 0.3).
func _tank() -> void:
	crooked = 0.0
	worn = 0.8
	var paint_ := look.cloth as Color
	stuff("plain", paint_)
	var side := PackedVector2Array([Vector2(-2.5, 0.75), Vector2(-2.1, 0.4), Vector2(2.2, 0.4), Vector2(2.5, 0.8), Vector2(2.3, 1.3), Vector2(-1.3, 1.35), Vector2(-2.45, 0.95)])
	_slab(side, 1.9, 0.0)
	stuff("plain", paint_ * 0.8)
	for s: float in [-1, 1]:
		_slab(PackedVector2Array([Vector2(-2.6, 0.95), Vector2(-2.4, 0.9), Vector2(2.4, 0.95), Vector2(2.65, 0.75), Vector2(2.65, 0.85), Vector2(2.45, 1.08), Vector2(-2.45, 1.05)]), 0.72, s * 1.2) # over the tracks
	stuff("metal", Color(0.13, 0.12, 0.11))
	for s: float in [-1, 1]:
		for k in 30: # track
			var t := k / 30.0 * 10.6
			var at := Vector2(-2.1 + t, 0.06) if t < 4.2 else Vector2(2.1, 0.46) + Vector2.from_angle(PI / 2 - (t - 4.2) / 1.1 * PI) * Vector2(0.42, -0.4) if t < 5.3 else Vector2(2.1 - (t - 5.3), 0.86) if t < 9.5 else Vector2(-2.1, 0.46) + Vector2.from_angle(-PI / 2 - (t - 9.5) / 1.1 * PI) * Vector2(0.42, -0.4)
			block(Vector3(0.62, 0.09, 0.32), Vector3.ZERO)
			if t >= 4.2 and t < 5.3 or t >= 9.5: turn(Vector3.RIGHT, 90)
			move(Vector3(s * 1.2, at.y, at.x))
	for s: float in [-1, 1]:
		for k in 6:
			stuff("metal", Color(0.2, 0.19, 0.18))
			cylinder(0.36, 0.5, 14)
			turn(Vector3.FORWARD, 90)
			move(Vector3(s * 1.2, 0.44, -2.1 + k * 0.84))
			stuff("plain", paint_ * 0.9)
			cylinder(0.2, 0.6, 10)
			turn(Vector3.FORWARD, 90)
			move(Vector3(s * 1.2, 0.44, -2.1 + k * 0.84))
	stuff("metal", Color(0.25, 0.23, 0.2))
	for s: float in [-1, 1]: # lamps, pipes, a box and a tow rope
		drum(0.13, 0.12, Vector3(s * 0.75, 1.15, -1.85), 10)
		stick(Vector3(s * 0.7, 0.85, 2.3), Vector3(s * 0.7, 1.0, 2.8), 0.14, 0.14)
	for k in 5: block(Vector3(1.3, 0.05, 0.12), Vector3(0, 1.36, 1.2 + k * 0.22))
	stuff("wood", look.wood * 1.2)
	block(Vector3(0.5, 0.32, 0.9), Vector3(1.2, 1.2, 1.4))
	stuff("cloth", Color(0.5, 0.45, 0.3))
	stick(Vector3(-1.45, 1.2, 1.0), Vector3(-0.95, 1.2, 1.0), 0.17, 0.17, 10)
	move(Vector3(0, 0, 0.6))
	stuff("plain", Color(1.0, 0.9, 0.6), 1.0)
	for s: float in [-1, 1]: lump(0.1, Vector3(s * 0.75, 1.22, -1.93), Vector3(1, 1, 0.6), 0.0, 10)
func _slab(side: PackedVector2Array, wide: float, x: float) -> void:
	var flat := PackedVector2Array()
	for p in side: flat.append(Vector2(p.y, p.x)) # as seen from above, before it is stood up
	prism(flat, wide)
	bevel(0.05, 2)
	turn(Vector3.FORWARD, -90)
	move(Vector3(x, 0, 0))
func _turret() -> void:
	crooked = 0.0
	worn = 0.8
	var paint_ := look.cloth as Color
	stuff("plain", paint_ * 1.08)
	cone(1.15, 0.85, 0.75, 10)
	scale(Vector3(1, 1, 1.2))
	bevel(0.07, 2)
	move(Vector3(0, 0.4, 0.15))
	block(Vector3(0.9, 0.5, 0.5), Vector3(0, 0.4, -1.15))
	bevel(0.06, 2)
	block(Vector3(1.3, 0.4, 0.5), Vector3(0, 0.42, 1.45))
	bevel(0.06, 2)
	pipe([Vector4(0, 0.42, -1.2, 0.17), Vector4(0, 0.43, -1.9, 0.14), Vector4(0, 0.45, -3.3, 0.11)], 12)
	stuff("plain", paint_ * 0.6)
	pipe([Vector4(0, 0.448, -3.2, 0.11), Vector4(0, 0.45, -3.25, 0.18), Vector4(0, 0.455, -3.65, 0.18), Vector4(0, 0.456, -3.66, 0.07)], 12)
	stuff("plain", paint_ * 0.85)
	drum(0.4, 0.14, Vector3(0.35, 0.76, 0.3), 14)
	drum(0.3, 0.1, Vector3(-0.4, 0.76, 0.2), 12)
	stuff("metal", Color(0.15, 0.15, 0.14))
	stick(Vector3(-0.7, 0.7, 1.0), Vector3(-0.78, 2.6, 1.25), 0.025, 0.01)
	stuff("plain", Color(0.95, 0.92, 0.85))
	for s: float in [-1, 1]: # a stripe
		block(Vector3(0.04, 0.16, 1.1), Vector3(s * 1.02, 0.42, 0.2))

# --- plants and rocks ---

func _stump() -> void:
	stuff("bark", look.wood)
	drum(0.42, 0.55, Vector3.DOWN * 0.1, 9, 0.34)
	stuff("wood", Color(0.75, 0.58, 0.36))
	drum(0.32, 0.03, Vector3(0, 0.44, 0), 9)
	stuff("bark", look.wood)
	for k in 5: stick(Vector3(cos(k * 1.3) * 0.2, 0.2, sin(k * 1.3) * 0.2), Vector3(cos(k * 1.3) * 0.75, -0.1, sin(k * 1.3) * 0.75), 0.15, 0.05, 5)
func trunk(high: float, thick: float, lean: Vector3) -> void:
	stuff("bark", look.wood * 0.95)
	pipe([Vector4(0, -0.4, 0, thick * 1.5), Vector4(0, 0.15, 0, thick * 1.15), Vector4(lean.x * 0.25, high * 0.5, lean.z * 0.25, thick * 0.8), Vector4(lean.x, high, lean.z, thick * 0.5)], 8)
	for k in 5:
		var a := k * TAU / 5 + some(-0.3, 0.3)
		stick(Vector3(cos(a) * thick * 0.5, 0.4, sin(a) * thick * 0.5), Vector3(cos(a) * thick * 2.6, -0.2, sin(a) * thick * 2.6), thick * 0.55, thick * 0.2, 5)
func crown(at: Vector3, r: float, color: Color, much := 1.0) -> void:
	stuff("plain", color * 0.5)
	lump(r * 0.74, at, Vector3(1, 0.8, 1), 0.15, 7)
	leaves(at, Vector3(r, r * 0.8, r) * 0.92, int(130 * r * r * much), color, 0.42, 0.3, 0.25, 0.7)
func _tree() -> void:
	crooked = 0.3
	var high := some(2.6, 3.6)
	var lean := Vector3(some(-0.5, 0.5), 0, some(-0.5, 0.5))
	var color := near(look.leaf, 0.07)
	trunk(high, some(0.24, 0.34), lean)
	var top := lean + Vector3.UP * (high + 0.9)
	crown(top + Vector3.UP * 0.7, 1.45, color * 1.06)
	for k in 5:
		var a := k * TAU / 5 + some(-0.4, 0.4)
		var at := top + Vector3(cos(a) * some(1.1, 1.6), some(-0.7, 0.5), sin(a) * some(1.1, 1.6))
		stuff("bark", look.wood * 0.95)
		stick(lean * 0.6 + Vector3.UP * high * 0.75, at, 0.13, 0.05, 5)
		crown(at, some(0.95, 1.3), near(color, 0.03))
func _birch() -> void:
	look.wood = Color(0.8, 0.78, 0.72)
	crooked = 0.3
	var color := near(Color(0.5, 0.56, 0.12) if variant % 2 else Color(0.78, 0.52, 0.1), 0.05)
	var lean := Vector3(some(-0.4, 0.4), 0, some(-0.4, 0.4))
	trunk(4.6, 0.16, lean)
	for k in 6: crown(lean * (0.5 + k * 0.1) + Vector3(some(-0.7, 0.7), 2.9 + k * 0.5, some(-0.7, 0.7)), 1.0 - k * 0.07, near(color, 0.03))
func _spruce() -> void:
	crooked = 0.25
	var high := some(5.0, 7.0)
	var color := near(look.leaf.lerp(Color(0.1, 0.3, 0.16), 0.7), 0.04)
	trunk(high * 0.9, 0.2, Vector3.ZERO)
	var tiers := 8
	for i in tiers:
		var u := float(i) / (tiers - 1)
		var r := (high * 0.27) * pow(1 - u, 0.85) + 0.22
		var y := high * (0.16 + 0.8 * u)
		stuff("plain", color * 0.45)
		cone(r * 0.75, 0.05, high * 0.2, 8)
		move(Vector3(0, y + high * 0.06, 0))
		leaves(Vector3(0, y - 0.05, 0), Vector3(r * 0.72, high * 0.09, r * 0.72), int(26 + 34 * r), near(color, 0.02), 0.45 + r * 0.32, 0.34, 0.75, 0.35, false, 0.5)
func _palm() -> void:
	crooked = 0.2
	var high := some(4.5, 6.5)
	var bend := Vector3(some(-1.6, 1.6), 0, some(-1.6, 1.6))
	stuff("bark", Color(0.5, 0.38, 0.25))
	var path := PackedVector4Array()
	for i in 13:
		var t := i / 12.0
		var p := bend * t * t
		path.append(Vector4(p.x, high * t - 0.4 * (1 - t), p.z, 0.2 * (1.25 - 0.5 * t) * (1.1 if i % 2 else 0.95)))
	pipe(path, 8)
	var top := bend + Vector3.UP * high
	for k in 13:
		var a := k * TAU / 13 + some(-0.2, 0.2)
		var out := Vector3(cos(a), 0, sin(a))
		var up := some(0.5, 1.9)
		var long := some(2.0, 2.7)
		var leaf := []
		for i in 6:
			var t := i / 5.0
			leaf.append(top + out * long * (t - 0.18 * t * t * t) + Vector3.UP * (up * t - 2.3 * t * t + 0.1))
		stuff("plain", near(look.leaf * 1.1, 0.06))
		ribbon(leaf, [0.12, 0.36, 0.42, 0.36, 0.24, 0.02], out.cross(Vector3.UP), 0.45)
	stuff("plain", Color(0.35, 0.2, 0.1))
	for k in 4: lump(0.17, top + Vector3(cos(k * 1.6) * 0.22, -0.15, sin(k * 1.6) * 0.22), Vector3.ONE, 0.1, 6)
func _cactus() -> void:
	crooked = 0.3
	stuff("bark", Color(0.26, 0.42, 0.18))
	var h := some(2.2, 3.4)
	pipe([Vector4(0, -0.3, 0, 0.3), Vector4(0, h * 0.5, 0, 0.34), Vector4(0.05, h, 0, 0.28), Vector4(0.05, h + 0.25, 0, 0.05)], 9)
	for s: float in [-1, 1]:
		var y := some(0.8, h * 0.6)
		pipe([Vector4(0, y, 0, 0.18), Vector4(s * 0.7, y + 0.1, 0, 0.2), Vector4(s * 0.8, y + 0.4, 0, 0.2), Vector4(s * 0.8, y + some(0.8, 1.2), 0, 0.17), Vector4(s * 0.8, y + 1.35, 0, 0.04)], 8)
func _bush() -> void:
	var color := near(look.leaf, 0.08)
	for k in 3: 
		var r := some(0.4, 0.62)
		crown(Vector3(k * 0.5 - 0.5, r * 0.62, some(-0.25, 0.25)), r, near(color, 0.03), 2.6)
	if variant % 3 == 0: leaves(Vector3(0, 0.6, 0), Vector3(0.9, 0.4, 0.6), 40, one_of([Color(0.9, 0.4, 0.5), Color(0.95, 0.9, 0.85), Color(0.85, 0.25, 0.2)]), 0.13, 0.13)
func _flowers() -> void:
	leaves(Vector3(0, 0.05, 0), Vector3(0.6, 0.15, 0.6), 60, look.leaf * 1.05, 0.38, 0.07, -1.0, 0.6, false)
	for k in 2:
		var c: Color = one_of([Color(0.95, 0.3, 0.3), Color(0.98, 0.8, 0.2), Color(0.75, 0.4, 0.9), Color(0.98, 0.95, 0.9), Color(0.98, 0.55, 0.15), Color(0.35, 0.45, 0.95)])
		for j in 5: leaves(Vector3(some(-0.5, 0.5), some(0.34, 0.5), some(-0.5, 0.5)), Vector3(0.05, 0.03, 0.05), 6, c, 0.11, 0.12, -0.1, 0.6)
func _reeds() -> void:
	leaves(Vector3(0, -0.1, 0), Vector3(0.45, 0.15, 0.45), 46, look.leaf * 0.95, 1.3, 0.07, -2.4, 0.8, false)
	stuff("plain", Color(0.4, 0.24, 0.12))
	for k in 4: drum(0.05, 0.28, Vector3(some(-0.3, 0.3), some(1.0, 1.3), some(-0.3, 0.3)), 6)
func _mushrooms() -> void:
	for k in 4:
		var s := some(0.12, 0.3)
		var at := Vector3(some(-0.4, 0.4), 0, some(-0.4, 0.4))
		stuff("plain", Color(0.9, 0.84, 0.72))
		drum(s * 0.4, s * 1.5, at, 7, s * 0.3)
		stuff("plain", near(Color(0.78, 0.2, 0.13), 0.06))
		lump(s, at + Vector3.UP * s * 1.5, Vector3(1, 0.6, 1), 0.05)
func _rock() -> void:
	moss = 0.6 if variant % 2 else 0.2
	for k in 1 + variant % 3:
		stuff("rock", near(look.stone, 0.04))
		var r := some(0.5, 0.95) * (1.0 if k == 0 else 0.6)
		ball(r, 8)
		bumps(r * 0.35, r * 1.3, variant * 7 + k)
		scale(Vector3(some(0.9, 1.5), some(0.6, 0.95), some(0.9, 1.3)))
		turn(Vector3.UP, some(0, 360))
		move(Vector3(0 if k == 0 else some(-1.2, 1.2), r * 0.25, 0 if k == 0 else some(-1.2, 1.2)))
	set_sharp_angle(18)
func _cliff() -> void:
	moss = 0.6
	crooked = 1.0
	for k in 6:
		stuff("rock", near(look.stone, 0.04))
		var h := some(2.0, 4.5)
		ball(1.0, 10)
		bumps(0.32, 0.9, variant * 11 + k)
		scale(Vector3(some(1.2, 2.0), h, some(1.1, 1.7)))
		turn(Vector3.UP, some(0, 360))
		move(Vector3(some(-2.4, 2.4), h * 0.15, some(-1.2, 1.2)))
	set_sharp_angle(16)

# --- the living ---

func _body(at: Vector3, size: float, c: Dictionary, what := "cloth") -> void:
	var wide := some(0.92, 1.12) if what == "cloth" else 1.0
	var p := func(x: float, y: float, z: float) -> Vector3: return at + Vector3(x * wide, y, z) * size
	var bare := "plain" if what == "cloth" else what
	var held := some(0.0, 0.3) if dice.randf() < 0.5 else 0.0 # one hand up before it
	for s: float in [-1, 1]:
		var step := s * 0.12
		stuff(what, c.legs)
		pipe([_v4(p.call(s * 0.1, 0.9, 0), 0.13 * size), _v4(p.call(s * 0.12, 0.48, -step * 0.8), 0.095 * size), _v4(p.call(s * 0.125, 0.3, -step * 0.9), 0.085 * size)], 12)
		stuff(what, c.boots)
		pipe([_v4(p.call(s * 0.125, 0.4, -step * 0.8), 0.105 * size), _v4(p.call(s * 0.125, 0.22, -step), 0.085 * size), _v4(p.call(s * 0.125, 0.06, -step), 0.09 * size)], 12)
		lump(0.12 * size, p.call(s * 0.13, 0.06, -step - 0.08), Vector3(0.85, 0.6, 1.5), 0.0, 12)
		var up := held if s > 0 else 0.0
		var elbow: Vector3 = p.call(s * 0.31, 1.04, 0.06)
		var hand: Vector3 = p.call(s * (0.3 - up * 0.4), 0.8 + up * 1.1, -0.1 - up * 0.9)
		stuff(what, c.shirt)
		pipe([_v4(p.call(s * 0.17, 1.34, 0), 0.09 * size), _v4(p.call(s * 0.25, 1.27, 0.01), 0.1 * size), _v4(elbow, 0.08 * size), _v4(elbow.lerp(hand, 0.75), 0.085 * size)], 12)
		stuff(bare, c.skin)
		lump(0.075 * size, hand, Vector3(0.85, 1.1, 1), 0.0, 10)
	stuff(what, c.shirt)
	lathe(PackedVector2Array([Vector2(0.01, 0.62), Vector2(0.25, 0.6), Vector2(0.245, 0.64), Vector2(0.205, 0.88), Vector2(0.195, 0.97), Vector2(0.235, 1.18), Vector2(0.235, 1.28), Vector2(0.17, 1.38), Vector2(0.09, 1.43), Vector2(0.01, 1.44)]), 18)
	scale(Vector3(wide, 1, 0.78) * size)
	move(at)
	stuff(what, c.boots)
	cone(0.215, 0.21, 0.075, 18)
	scale(Vector3(wide, 1, 0.8) * size)
	move(p.call(0, 0.92, 0))
	stuff(bare, c.skin)
	pipe([_v4(p.call(0, 1.38, 0.01), 0.07 * size), _v4(p.call(0, 1.5, 0), 0.065 * size)], 10)
	lump(0.19 * size, p.call(0, 1.63, -0.01), Vector3(0.9, 1.1, 0.95), 0.0, 18)
	lump(0.04 * size, p.call(0, 1.61, -0.19), Vector3(0.85, 1, 1), 0.0, 8)
	for s: float in [-1, 1]: lump(0.05 * size, p.call(s * 0.17, 1.62, 0), Vector3(0.5, 1, 0.8), 0.0, 8)
	stuff(bare, c.hair)
	lump(0.205 * size, p.call(0, 1.685, 0.04), Vector3(0.95, 1.0, 0.92), 0.06, 16)
func _v4(p: Vector3, r: float) -> Vector4: return Vector4(p.x, p.y, p.z, r)
func _person() -> void:
	crooked = 0.0
	worn = 0.0
	box(Vector3.ONE) # (a CommandPerson takes its place)
func _four_legs(color: Color, at: Vector2, high: float, thick: float) -> void:
	stuff("plain", color)
	for sx: float in [-1, 1]: for sz: float in [-1, 1]: stick(Vector3(sx * at.x, high, sz * at.y), Vector3(sx * at.x, 0, sz * at.y), thick * 1.2, thick, 6)
func _sheep() -> void:
	crooked = 0.1
	_four_legs(Color(0.16, 0.13, 0.12), Vector2(0.18, 0.28), 0.4, 0.05)
	var wool := near(Color(0.9, 0.86, 0.78), 0.04)
	stuff("plain", wool * 0.8)
	lump(0.34, Vector3(0, 0.6, 0), Vector3(1, 0.95, 1.4), 0.1)
	set_sharp_angle(60)
	leaves(Vector3(0, 0.62, 0), Vector3(0.36, 0.33, 0.5), 110, wool, 0.16, 0.22, 0.1, 0.05)
	stuff("plain", Color(0.16, 0.13, 0.12))
	lump(0.15, Vector3(0, 0.78, -0.58), Vector3(0.8, 1, 1.3), 0.05)
	for s: float in [-1, 1]: lump(0.07, Vector3(s * 0.15, 0.84, -0.5), Vector3(1.3, 0.5, 0.7), 0)
func _cow() -> void:
	crooked = 0.1
	var hide := near(one_of([Color(0.5, 0.28, 0.14), Color(0.8, 0.72, 0.6), Color(0.3, 0.2, 0.15)]), 0.04)
	stuff("plain", hide)
	var body := func(y: float, z: float, r: float) -> Vector4: return Vector4(0, y, z, r)
	pipe([body.call(1.05, 0.85, 0.1), body.call(1.08, 0.75, 0.34), body.call(1.05, 0.2, 0.42), body.call(1.06, -0.4, 0.4), body.call(1.2, -0.8, 0.26), body.call(1.42, -1.1, 0.2), body.call(1.36, -1.4, 0.13), body.call(1.34, -1.48, 0.05)], 14)
	smooth(1)
	for sx: float in [-1, 1]:
		for z: float in [-0.5, 0.65]: pipe([Vector4(sx * 0.22, 0.95, z, 0.17), Vector4(sx * 0.25, 0.5, z, 0.085), Vector4(sx * 0.25, 0.02, z, 0.075)], 8)
		stick(Vector3(sx * 0.1, 1.55, -1.1), Vector3(sx * 0.32, 1.75, -1.15), 0.05, 0.02)
		lump(0.1, Vector3(sx * 0.26, 1.46, -1.05), Vector3(1.4, 0.5, 0.6), 0)
	stick(Vector3(0, 1.25, 0.9), Vector3(0, 0.55, 1.05), 0.03)
	stuff("plain", Color(0.85, 0.65, 0.55))
	lump(0.13, Vector3(0, 1.33, -1.45), Vector3(1, 0.8, 0.6), 0.05)
	set_sharp_angle(60)
func _chicken() -> void:
	crooked = 0.1
	stuff("plain", Color(0.9, 0.6, 0.15))
	for s: float in [-1, 1]: stick(Vector3(s * 0.06, 0.2, 0), Vector3(s * 0.06, 0, 0), 0.02)
	lump(0.04, Vector3(0, 0.46, -0.27), Vector3(0.7, 0.7, 1.5), 0)
	var c := near(one_of([Color(0.92, 0.88, 0.8), Color(0.6, 0.3, 0.12), Color(0.25, 0.2, 0.18)]), 0.04)
	stuff("plain", c)
	lump(0.16, Vector3(0, 0.28, 0), Vector3(0.9, 0.95, 1.2), 0.05)
	lump(0.09, Vector3(0, 0.46, -0.16), Vector3(1, 1.2, 1), 0.02)
	leaves(Vector3(0, 0.34, 0.17), Vector3(0.05, 0.08, 0.08), 12, c, 0.2, 0.1, -0.8, 0.1)
	stuff("plain", Color(0.8, 0.12, 0.08))
	lump(0.04, Vector3(0, 0.58, -0.16), Vector3(0.5, 1, 1.2), 0)
