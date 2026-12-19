class_name CommandScenery
extends Node3D
## A world of CommandCraft's things: what is put stands on the land, level under buildings, with clutter by their walls; everything else is
## strewn by rule, and all is drawn in few calls. Shape `land`, lay lanes, put things, strew, then build(). Places are Vector2(x, z).

var land := CommandLand.new()
var ground := CommandGround.new()
var dice := RandomNumberGenerator.new()
## Barrels, crates, flowers and bushes by the walls of buildings.
var clutter := true
## Passed to CommandCraft: {roof = Color(...), wall = ...}.
var colours := {}
var _put: Array[Dictionary] = []
var _ways: Array[Dictionary] = []
var _near := {} # by squares of CELL metres
var _rivers: Array[Dictionary] = []
var _kept: Array[Vector3] = []
var _warned := PackedStringArray()
## Metres: how high the mountains are that stand round it all, far off. 0: none.
var mountains := 0.0
const CELL := 12.0

const HOMES: PackedStringArray = ["house", "cottage", "cabin", "barn", "tower", "church", "windmill", "hut", "adobe"]

func _init(number := 1) -> void:
	dice.seed = number

## A smooth line through places, a point about every metre.
static func curve(places: Array) -> PackedVector2Array:
	var c := Curve2D.new()
	c.bake_interval = 1.0
	for i in places.size():
		var t: Vector2 = (places[mini(i + 1, places.size() - 1)] - places[maxi(i - 1, 0)]) / 6.0
		c.add_point(places[i], -t, t)
	return c.get_baked_points()

## A way to walk, smooth through those places; things strewn stay off it. Returns its line, for row().
func lane(places: Array, wide := 3.5, kind := 3) -> PackedVector2Array:
	var line := curve(places)
	land.road(line, wide, kind)
	_ways.append({line = line, wide = wide})
	return line
func river(places: Array, wide := 9.0, deep := 3.5, kind := 2) -> PackedVector2Array:
	var line := curve(places)
	land.river(line, wide, deep, kind)
	_ways.append({line = line, wide = wide + 3})
	_rivers.append({line = line, wide = wide, deep = deep})
	return line

## What: one of CommandCraft.THINGS, or a mesh. Yaw 0 looks to -z. Big things get level ground, at once. high: the height it is at, rather
## than the land's: a boat's, a bridge's.
func put(what: Variant, at: Vector2, yaw := 0.0, size := 1.0, number := 0, high := NAN) -> void:
	var mesh: Mesh = what if what is Mesh else CommandCraft.thing(what, number if number > 0 else 1 + dice.randi() % (8 if what in HOMES else 5), colours)
	var box := mesh.get_aabb()
	var one := {what = what if what is String else (what.resource_name if what.resource_name != "" else "mesh"), own = what is Mesh, mesh = mesh, at = at, yaw = yaw, size = size, high = high, sink = 0.0, radius = Vector2(box.size.x, box.size.z).length() * size * 0.5}
	one.home = one.what in HOMES or (one.own and one.radius > 2.5 and box.size.y > 2)
	if one.home:
		land.flatten(at, one.radius * 0.8)
		land.smooth(at, one.radius * 2.2, 4)
		land.flatten(at, one.radius * 0.6)
	_put.append(one)
	var cell := Vector2i((at / CELL).floor())
	if not _near.has(cell): _near[cell] = []
	_near[cell].append(one)

## Along a line: a fence, lamps, trees. off: metres to its right (below 0: to its left); they look along it, and yaw more.
func row(what: Variant, line: PackedVector2Array, apart: float, off := 0.0, yaw := 0.0, size := 1.0) -> void:
	var left := apart * 0.5
	for i in line.size() - 1:
		var long := line[i].distance_to(line[i + 1])
		var way := (line[i + 1] - line[i]).normalized()
		while left < long:
			var at := line[i] + way * left + way.orthogonal() * -off
			if _clear(at, 0.0, -1): put(what if what is Mesh or what is String else what[dice.randi() % what.size()], at, rad_to_deg(-way.angle()) + yaw, size)
			left += apart
		left -= long

## Buildings on both sides of a line, `off` metres from it, their doors to it, no two alike. Returns how many found room.
func street(line: PackedVector2Array, what: Array, apart := 12.0, off := 4.0, most := 1000) -> int:
	var count := 0
	for side: float in [-1, 1]:
		var i := int(apart * (0.5 if side < 0 else 0.9))
		while i < line.size() - 2 and count < most:
			var way := (line[i + 1] - line[i]).normalized()
			var out := way.orthogonal() * side
			var name: String = what[count % what.size()]
			var long := CommandCraft.thing(name, 1 + count % 10, colours).get_aabb().size.z
			var at := line[i] + out * (off + long * 0.5 + dice.randf_range(-0.5, 1.5))
			if _clear(at, 4.0, minf(off, 4.5)) and (_edge() >= 0 or land.height(at) > 0.7):
				put(name, at, rad_to_deg(atan2(out.x, out.y)) + dice.randf_range(-9, 9), dice.randf_range(0.94, 1.06), 1 + count % 10)
				count += 1
				i += int(apart + dice.randf_range(0, 4))
			else:
				i += 3
	return count

## Nothing strewn, or of a street's, comes within radius of it: a square, a view.
func keep(at: Vector2, radius: float) -> void:
	_kept.append(Vector3(at.x, at.y, radius))

func _clear(at: Vector2, radius: float, lanes: float) -> bool:
	for k in _kept:
		if at.distance_to(Vector2(k.x, k.y)) < k.z: return false
	var cell := Vector2i((at / CELL).floor())
	for x in range(-1, 2):
		for y in range(-1, 2):
			for one: Dictionary in _near.get(cell + Vector2i(x, y), []):
				if one.radius > 0.8 and one.at.distance_to(at) < one.radius * 0.85 + radius: return false
	return lanes < 0 or lane_at(at) >= lanes
## Metres to the nearest lane's or river's edge.
func lane_at(at: Vector2) -> float:
	var least := 1e6
	for one in _ways:
		least = minf(least, land.nearest_sample(at, one.line, 2) - one.wide * 0.5)
	return least

## Many, where it suits: trees, rocks, flowers. how (any of): kind (of ground, 0 grass; -1 any), height (Vector2), steepest (degrees), clear
## (metres from lanes; 1), size (Vector2(0.8, 1.25)), at and within (round one place), from and beyond (not near one), bunch (0 even to 1 in
## clumps; 0.5), river (within so many metres of a river's edge: reeds).
func strew(what: Variant, many: int, apart := 3.0, how := {}) -> int:
	var count := 0
	var names: Array = what if what is Array else [what]
	var clumps := FastNoiseLite.new()
	clumps.seed = dice.randi()
	clumps.frequency = 0.03
	var size: Vector2 = how.get("size", Vector2(0.8, 1.25))
	var bunch: float = how.get("bunch", 0.5)
	for p in land.scatter(many * (3 if bunch > 0 or how.has("at") else 1) if not how.has("river") else 100000, apart, how.get("kind", 0), how.get("steepest", 32.0), how.get("height", Vector2(0.6, 1e6)), dice.randi()):
		var at := Vector2(p.x, p.z)
		if count >= many: break
		if how.has("at") and at.distance_to(how.at) > how.get("within", 20.0): continue
		if how.has("from") and at.distance_to(how.from) < how.get("beyond", 20.0): continue
		if how.has("river") and absf(_river_at(at)) > how.river: continue
		if clumps.get_noise_2dv(at) * 1.6 < bunch - 0.7 + dice.randf_range(-0.2, 0.2): continue
		if not _clear(at, 0.9, -1.0 if how.has("river") else how.get("clear", 1.0)): continue
		var name: Variant = names[dice.randi() % names.size()]
		put(name, at, dice.randf() * 360, dice.randf_range(size.x, size.y), 1 + dice.randi() % 4)
		count += 1
	if count < many / 2: _warned.append("strew found room for %d of %d %s" % [count, many, what])
	return count

func _river_at(at: Vector2) -> float:
	var least := 1e6
	for one in _rivers:
		least = minf(least, land.nearest_sample(at, one.line) - one.wide * 0.5)
	return least

## All of it, drawn. Once, last.
func build() -> void:
	if clutter:
		for one in _rivers: strew(["reeds", "reeds", "rock"], int(one.line.size() * 0.5), 1.3, {river = 1.6, kind = -1, steepest = 60, bunch = 0.6})
		_clutter()
	add_child(ground)
	ground.set_land(land)
	ground.set_layer(0, Color(0.3, 0.4, 0.1), Color(0.46, 0.47, 0.15))
	ground.set_layer(1, Color(0.46, 0.43, 0.38), Color(0.34, 0.32, 0.29))
	ground.set_layer(2, Color(0.86, 0.73, 0.5), Color(0.78, 0.64, 0.42))
	ground.set_layer(3, Color(0.56, 0.42, 0.27), Color(0.45, 0.33, 0.2))
	ground.set_grass(0.22)
	var rock := CommandSurface.make("crag")
	ground.set_layer_textures(1, rock.albedo_texture, rock.normal_texture, 4.0)
	if _edge() >= 0: _beyond()
	_smoke()
	for one in _rivers: _stream(one)
	if _edge() < 0:
		ground.set_water_colours(Color(0.2, 0.72, 0.68), Color(0.03, 0.3, 0.42), Color(1, 1, 1))
	var meshes: Array[ArrayMesh] = []
	var places: Array[Transform3D] = []
	var into := PackedInt32Array()
	var cells := {}
	var groups := {}
	for one in _put:
		if one.mesh is ArrayMesh and one.mesh.surface_get_material(0) in [CommandFinish.material(), CommandFinish.material(true)]:
			# all of one square is one mesh, and what is small another, seen from less far
			var cell := [(one.at / 64.0).floor(), one.mesh.get_aabb().get_longest_axis_size() * one.size < 1.6]
			if not cells.has(cell): cells[cell] = cells.size()
			meshes.append(one.mesh)
			places.append(_where(one))
			into.append(cells[cell])
			continue
		var key := [one.mesh, (one.at / 70.0).floor()]
		if not groups.has(key): groups[key] = []
		groups[key].append(one)
	var made := CommandFinish.gathered(meshes, places, into, cells.size())
	for cell: Array in cells:
		var node := MeshInstance3D.new()
		node.mesh = made[cells[cell]]
		if cell[1]:
			node.visibility_range_end = 150
			node.visibility_range_end_margin = 10
		add_child(node)
	for key: Array in groups:
		var mesh: Mesh = key[0]
		var all: Array = groups[key]
		var many := MultiMesh.new()
		many.transform_format = MultiMesh.TRANSFORM_3D
		many.mesh = mesh
		many.instance_count = all.size()
		var tall := 0.0
		for i in all.size():
			many.set_instance_transform(i, _where(all[i]))
			tall = maxf(tall, mesh.get_aabb().get_longest_axis_size() * all[i].size)
		var node := MultiMeshInstance3D.new()
		node.multimesh = many
		if tall < 6:
			node.visibility_range_end = 60 + tall * 60
			node.visibility_range_end_margin = 10
		if tall < 0.5: node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		add_child(node)

func _edge() -> float:
	return land.height(Vector2(land.get_wide() * land.get_cell() * 0.499, 0)) + 2.0 # (hills that dip are no sea)

## The land goes on to the horizon.
func _beyond() -> void:
	var low := 1e6
	var half := land.get_wide() * land.get_cell() * 0.5
	for k in 64: low = minf(low, land.height((Vector2.from_angle(k * TAU / 64) * half * 1.4).clamp(Vector2.ONE * -half * 0.99, Vector2.ONE * half * 0.99)))
	if mountains > 0: _range(low - 0.3, half)
	var flat := PlaneMesh.new()
	flat.size = Vector2.ONE * 8000
	var look := StandardMaterial3D.new()
	look.albedo_color = Color(0.34, 0.42, 0.22)
	look.roughness = 1
	flat.material = look
	var node := MeshInstance3D.new()
	node.mesh = flat
	node.position.y = low - 0.3
	add_child(node)

func _range(low: float, half: float) -> void:
	var shape := FastNoiseLite.new()
	shape.seed = dice.seed
	shape.frequency = 1.0 / 420.0
	shape.fractal_type = FastNoiseLite.FRACTAL_RIDGED
	shape.fractal_octaves = 5
	var wide := 300
	var deep := 64
	var points := PackedVector3Array()
	var tall := PackedFloat32Array()
	for j in deep:
		for i in wide + 1:
			var t := j / (deep - 1.0)
			var way := Vector2.from_angle(i * TAU / wide)
			var at := way * (half * 1.45 + pow(t, 1.3) * (half * 1.5 + mountains * 5.0))
			var rise := smoothstep(0.0, 0.62, t) * (0.15 + 0.85 * pow(0.5 + 0.5 * shape.get_noise_2dv(at), 1.4)) + 0.07 * t * shape.get_noise_2dv(at * 5.0)
			tall.append(rise)
			points.append(Vector3(at.x, low + mountains * 1.25 * rise, at.y))
	var made := SurfaceTool.new()
	made.begin(Mesh.PRIMITIVE_TRIANGLES)
	for k in points.size():
		made.set_uv(Vector2(tall[k], 0))
		made.add_vertex(points[k])
	for j in deep - 1:
		for i in wide:
			var a := j * (wide + 1) + i
			for k: int in [a, a + wide + 1, a + 1, a + 1, a + wide + 1, a + wide + 2]: made.add_index(k)
	made.generate_normals()
	var look := ShaderMaterial.new()
	look.shader = Shader.new()
	look.shader.code = FAR
	look.set_shader_parameter("rock", CommandSurface.make("crag").albedo_texture)
	var node := MeshInstance3D.new()
	node.mesh = made.commit()
	node.mesh.surface_set_material(0, look)
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(node)

func _smoke() -> void:
	var from: Array[Vector3] = []
	for i in _put.size():
		if i % 3 == 0: continue # not all are at home
		for p: Vector3 in _put[i].mesh.get_meta("smoke", PackedVector3Array()): from.append(_where(_put[i]) * p)
	if from.is_empty(): return
	var look := ShaderMaterial.new()
	look.shader = Shader.new()
	look.shader.code = SMOKE
	var quad := QuadMesh.new()
	quad.material = look
	var many := MultiMesh.new()
	many.transform_format = MultiMesh.TRANSFORM_3D
	many.use_custom_data = true
	many.mesh = quad
	many.instance_count = from.size() * 7
	for i in many.instance_count:
		many.set_instance_transform(i, Transform3D(Basis(), from[i / 7]))
		many.set_instance_custom_data(i, Color(fposmod((i % 7) / 7.0 + i * 0.013, 1.0), dice.randf(), 0))
	var node := MultiMeshInstance3D.new()
	node.multimesh = many
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	node.extra_cull_margin = 12
	add_child(node)

const FAR := "shader_type spatial;
render_mode cull_disabled, specular_disabled;
uniform sampler2D rock : filter_linear_mipmap_anisotropic, repeat_enable;
varying vec3 at;
void vertex() { at = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }
void fragment() {
	vec3 face = normalize(cross(dFdy(VERTEX), dFdx(VERTEX)));
	face *= sign(dot(face, VIEW));
	NORMAL = normalize(mix(NORMAL * sign(dot(NORMAL, face)), face, 0.75));
	vec3 up = normalize((INV_VIEW_MATRIX * vec4(face, 0.0)).xyz);
	float grain = texture(rock, vec2(at.x + at.z, at.y) / 130.0).g + texture(rock, at.xz / 47.0).g - 0.9;
	float high = UV.x + grain * 0.1;
	vec3 color = mix(vec3(0.07, 0.13, 0.03), vec3(0.025, 0.065, 0.02), smoothstep(0.02, 0.1, high + grain * 0.1));
	color = mix(color, vec3(0.17, 0.16, 0.17) * (0.75 + grain * 0.6), smoothstep(0.27, 0.31, high + (0.75 - abs(up.y)) * 0.25));
	color = mix(color, vec3(0.86, 0.9, 1.0), smoothstep(0.42, 0.45, high - (0.65 - abs(up.y)) * 0.35));
	ALBEDO = color;
	ROUGHNESS = 1.0;
}"

const SMOKE := "shader_type spatial;
render_mode unshaded, shadows_disabled, depth_draw_never;
global uniform vec4 command_wind;
varying float t;
varying float own;
void vertex() {
	t = fract(TIME * 0.09 + INSTANCE_CUSTOM.x);
	own = INSTANCE_CUSTOM.y;
	vec3 at = MODEL_MATRIX[3].xyz + vec3(0.0, t * 6.5, 0.0) + (command_wind.xyz * 0.6 + vec3(1.6, 0.0, 0.8)) * t * t * 1.5 + vec3(sin(t * 7.0 + own * 6.0), 0.0, cos(t * 6.0 + own * 4.0)) * 0.25 * t;
	float size = 0.5 + 1.9 * t;
	VERTEX = (VIEW_MATRIX * vec4(at, 1.0)).xyz + vec3(VERTEX.xy * size, 0.0);
	POSITION = PROJECTION_MATRIX * vec4(VERTEX, 1.0);
}
void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float edge = length(p) + 0.18 * sin(atan(p.y, p.x) * 3.0 + own * 20.0 + t * 4.0);
	ALBEDO = vec3(0.82, 0.8, 0.78);
	ALPHA = smoothstep(0.95, 0.1, edge) * smoothstep(0.0, 0.12, t) * (1.0 - t) * 0.42;
}"

## Water down a river's bed.
func _stream(one: Dictionary) -> void:
	var made := SurfaceTool.new()
	made.begin(Mesh.PRIMITIVE_TRIANGLES)
	var line: PackedVector2Array = one.line
	if land.height(line[0]) < land.height(line[-1]): line.reverse()
	var level := 1e6
	var far := 0.0
	var half: float = one.wide * 0.8
	for i in line.size():
		var way := (line[mini(i + 1, line.size() - 1)] - line[maxi(i - 1, 0)]).normalized().orthogonal() * half
		level = minf(level, land.height(line[i]) + one.deep * 0.66)
		if i > 0: far += line[i].distance_to(line[i - 1])
		for s: float in [-1, 1]:
			made.set_uv(Vector2(s * half, far))
			made.add_vertex(Vector3(line[i].x + way.x * s, level, line[i].y + way.y * s))
		if i > 0:
			for k: int in [0, 1, 2, 1, 3, 2]: made.add_index(i * 2 - 2 + k)
	made.generate_normals()
	var look := stream_look(half)
	var node := MeshInstance3D.new()
	node.mesh = made.commit()
	node.mesh.surface_set_material(0, look)
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(node)

## River water's look: the shader beside this script, and with command/shaders/lite (a weak GPU) the cheap one.
func stream_look(bank := 4.0) -> ShaderMaterial:
	var shader: Shader = load(get_script().resource_path.get_base_dir().path_join("CommandScenery_stream.gdshader"))
	var look := ShaderMaterial.new()
	if ProjectSettings.get_setting("command/shaders/lite", false):
		var lite := Shader.new()
		var text := shader.code
		lite.code = text.insert(text.find(";") + 1, "\n#define LITE\n")
		shader = lite
	look.shader = shader
	if shader.code.contains("#define LITE"):
		look.set_shader_parameter("bank", bank)
	return look

func _where(one: Dictionary) -> Transform3D:
	var high: float = one.high
	if is_nan(high):
		high = land.height(one.at)
		# on a slope, as low as its lowest side, mostly
		if one.radius > 0.5:
			var low := high
			for k in 6: low = minf(low, land.height(one.at + Vector2.from_angle(k * TAU / 6) * one.radius * 0.5))
			high = lerpf(high, low, 0.7 if one.home or one.what == "rock" else 0.4)
	return Transform3D(Basis(Vector3.UP, deg_to_rad(one.yaw)).scaled(Vector3.ONE * one.size), Vector3(one.at.x, high, one.at.y))

func _clutter() -> void:
	for one in _put.duplicate():
		if one.what not in HOMES: continue
		var box: AABB = one.mesh.get_aabb()
		var wide: float = box.size.x * 0.36 * one.size
		var deep: float = box.size.z * 0.36 * one.size
		var turned := func(x: float, z: float) -> Vector2: return one.at + Vector2(x, z).rotated(-deg_to_rad(one.yaw))
		var place := func(name: String, x: float, z: float, size := 1.0) -> void:
			var at: Vector2 = turned.call(x, z)
			if lane_at(at) > 0.2: put(name, at, one.yaw + dice.randf_range(-35, 35), size)
		for s: float in [-1, 1]:
			place.call(["barrel", "crate", "flowerpot", "sack"][dice.randi() % 4], s * (wide * 0.5 + 0.7), -deep - 1.0)
			place.call(["bush", "flowers", "flowers"][dice.randi() % 3], s * (wide + 0.9), -deep * dice.randf_range(0.2, 0.8), 0.8)
			place.call(["woodpile", "hay", "barrel", "bush", "cart", "crate"][dice.randi() % 6], s * (wide + 1.3), deep * dice.randf_range(0.0, 0.7), 0.9)
			place.call(["flowers", "bush", "rock"][dice.randi() % 3], s * wide * 0.7, deep + 1.1, 0.7)
		place.call(["bench", "table", "flowers", "sign"][dice.randi() % 4], -wide - 0.2, -deep - 2.2)

## Solid in CommandPhysics: the land, buildings as they are drawn, trunks and props as pills.
func solid(physics: CommandPhysics) -> void:
	physics.add_ground(land.heights(), land.get_wide(), land.get_cell(), Vector3.ZERO)
	for one in _put:
		var to := _where(one)
		if one.radius > 2.2 and one.what not in ["tree", "spruce", "birch", "palm"]: physics.add_mesh(one.mesh, to)
		elif one.what not in ["flowers", "reeds", "bush", "mushrooms", "person", "chicken"]:
			physics.add_capsule(0.4 * one.size, 2.0, Transform3D(Basis(), to.origin + Vector3.UP), 0)

## What is wrong with it, in words: look here before looking at it.
func faults() -> PackedStringArray:
	var out := PackedStringArray()
	var kinds := {}
	var tris := 0
	for i in _put.size():
		var one := _put[i]
		kinds[one.what] = kinds.get(one.what, 0) + 1
		for s in one.mesh.get_surface_count(): tris += one.mesh.surface_get_array_index_len(s) / 3
		if one.radius < 1.5 or not is_nan(one.high): continue
		var name := "%s at (%d, %d)" % [one.what, one.at.x, one.at.y]
		if one.what not in ["rock", "reeds", "cliff"] and land.height(one.at) < 0.1 and _edge() < 0: out.append(name + " is in the sea")
		if not one.home: continue
		var low := 1e6
		var high := -1e6
		for k in 8:
			var h := land.height(one.at + Vector2.from_angle(k * TAU / 8) * one.radius * 0.7)
			low = minf(low, h)
			high = maxf(high, h)
		if high - low > 1.5: out.append(name + ": the land under it slopes %.1f m" % (high - low))
		if lane_at(one.at) < one.radius * 0.3: out.append(name + " stands on a lane or in a river")
		for j in i:
			if _put[j].home and _put[j].at.distance_to(one.at) < (one.radius + _put[j].radius) * 0.65: out.append(name + " is in the " + _put[j].what)
	if out.size() > 12: out = out.slice(0, 12) + PackedStringArray(["and %d more" % (out.size() - 12)])
	out = _warned + out
	out.append("%d things of %d kinds, %d triangles close by: %s" % [_put.size(), kinds.size(), tris, kinds])
	return out
