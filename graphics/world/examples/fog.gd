extends "stage.gd"
# Fog of war over generated land: what one side sees, has seen and has not. Run it: engine --path . res://examples/fog.tscn

const Shapes := preload("shapes.gd")
const Land := preload("ground.gd")
const CELLS := 128
const METRES := 8.0

var fog: CommandFog
var ground: CommandGround
var ghosts: Array[int] = []
var radar_on := false
var smoke: Array[MeshInstance3D] = []
var plain: Array[Material] = []
var covered: Array[Material] = []


func build() -> void:
	ground = CommandGround.new()
	ground.position = Vector3(-512, 0, -512)
	add_child(ground)
	ground.set_heights(Land.heights(513, 21, 90.0), 513, 513, 2.0)
	sun.directional_shadow_max_distance = 900.0
	fog = CommandFog.new()
	add_child(fog)
	fog.set_grid(CELLS, CELLS, METRES, Vector2(-512, -512))
	fog.set_viewers([0])
	see(Vector2(0, 60))
	var model := Shapes.new().tank()
	var crowd := CommandCrowd.new()
	add_child(crowd)
	var look := CommandModelMaterial.from(Shapes.surface())
	look.set_mask(CommandModelMaterial.MASK_VERTEX_ALPHA)
	for m: MeshInstance3D in model.find_children("*", "MeshInstance3D", true, false):
		m.set_surface_override_material(0, look)
	var kind := crowd.add_kind(model)
	model.free()
	var rng := RandomNumberGenerator.new()
	rng.seed = 8
	for i in 30:
		crowd.add(kind, Transform3D(Basis(Vector3.UP, rng.randf() * TAU).scaled(Vector3.ONE * 2.5), on_land(rng.randf_range(-80, 60), rng.randf_range(10, 120))))
	for p in [Vector2(-110, 10), Vector2(-128, 22), Vector2(-117, 38), Vector2(-60, -35), Vector2(-40, -42)]:
		ghosts.append(fog.add_ghost(crowd.get_mesh(kind), Transform3D(Basis(Vector3.UP, p.x).scaled(Vector3.ONE * 2.5), on_land(p.x, p.y)), Color(1.0, 0.25, 0.1)))
	for p in [Vector2(140, -60), Vector2(160, -20), Vector2(-160, -120), Vector2(30, -190), Vector2(52, -170)]:
		fog.add_blip(on_land(p.x, p.y) + Vector3.UP * 4, Color(1.0, 0.2, 0.12), 46.0, 2.0)
	make_smoke()
	look(Vector3(0, 250, 300), Vector3(0, 0, 0))


# Two kinds of see-through thing: smoke in an ordinary material, and a glow in a shader of the game's own.
func make_smoke() -> void:
	var puff := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	for y in 64:
		for x in 64:
			puff.set_pixel(x, y, Color(1, 1, 1, pow(clampf(1.0 - Vector2(x - 31.5, y - 31.5).length() / 32.0, 0, 1), 1.5)))
	var grey := StandardMaterial3D.new()
	grey.albedo_texture = ImageTexture.create_from_image(puff)
	grey.albedo_color = Color(0.75, 0.72, 0.68, 0.7)
	grey.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	grey.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	grey.billboard_mode = BaseMaterial3D.BILLBOARD_ENABLED
	var glow := ShaderMaterial.new()
	glow.shader = Shader.new()
	glow.shader.code = "shader_type spatial;\nrender_mode unshaded, blend_add, cull_disabled;\nvoid fragment() {\n\tfloat r = length(UV - 0.5) * 2.0; // { not a bracket\n\tALBEDO = vec3(1.0, 0.45, 0.1) * 1.5;\n\tALPHA = max(0.0, 1.0 - r);\n}\n"
	var rng := RandomNumberGenerator.new()
	rng.seed = 3
	for p in [Vector2(10, 60), Vector2(70, 110), Vector2(-120, 0), Vector2(150, -70), Vector2(-170, -130), Vector2(40, -180)]:
		for i in 7:
			var q := MeshInstance3D.new()
			q.mesh = QuadMesh.new()
			q.mesh.size = Vector2.ONE * (16 + i * 5)
			q.position = on_land(p.x, p.y) + Vector3(i * 4 + rng.randf_range(-4, 4), 6 + i * 9, rng.randf_range(-4, 4))
			if i == 0:
				q.rotation.x = -0.7
			smoke.append(q)
			plain.append(glow if i == 0 else grey)
			add_child(q)
	var grey2 := fog.cover(grey)
	var glow2 := fog.cover(glow.duplicate())
	for m in plain:
		covered.append(glow2 if m == glow else grey2)
	show_smoke(0)


# 0: none; 1: as it is; 2: covered by the fog
func show_smoke(how: int) -> void:
	for i in smoke.size():
		smoke[i].visible = how > 0
		smoke[i].material_override = covered[i] if how == 2 else plain[i]


func on_land(x: float, z: float) -> Vector3:
	return Vector3(x, ground.height_at(Vector2(x + 512, z + 512)), z)


# Seen now round a point; seen before along a path to it.
func see(at: Vector2, radar := false) -> void:
	radar_on = radar
	var cells := PackedByteArray()
	cells.resize(CELLS * CELLS)
	for y in CELLS:
		for x in CELLS:
			var p := Vector2(x + 0.5, y + 0.5) * METRES - Vector2(512, 512)
			var known := CommandFog.UNSEEN
			if p.distance_to(at + Vector2(-110, -50)) < 90 or p.distance_to(Geometry2D.get_closest_point_to_segment(p, Vector2(-40, -90), Vector2(330, 260))) < 60:
				known = CommandFog.SEEN
			if radar and p.distance_to(at + Vector2(60, -60)) < 190:
				known = CommandFog.DETECTED
			if p.distance_to(at) < 95 or p.distance_to(at + Vector2(90, 40)) < 60:
				known = CommandFog.VISIBLE
			cells[y * CELLS + x] = known
	fog.set_sight(0, cells)


func reset() -> void:
	fog.show()
	if radar_on:
		see(Vector2(0, 60))
	fog.set_detected_look(Color(0.03, 0.05, 0.075, 0.62))
	show_smoke(0)


func checks() -> Array:
	var high := [Vector3(0, 250, 300), Vector3(0, 0, 0)]
	var close := [on_land(-55, 95) + Vector3(0, 22, 0), on_land(-110, 10)]
	var memory := func(on: bool): # seen-before shown as if never seen
		fog.set_look(Color(0.018, 0.022, 0.032), Color(0.04, 0.055, 0.085, 0.8) if on else Color(0.018, 0.022, 0.032, 1.0))
	return [
		["fog", high[0], high[1], func(): fog.show(), func(): fog.hide(), 0.4],
		["fog-close", close[0], close[1], func(): fog.show(), func(): fog.hide(), 0.15],
		["seen-before", high[0], high[1], func(): memory.call(true), func(): memory.call(false), 0.05],
		["detected", high[0], high[1], func(): see(Vector2(0, 60), true), func(): see(Vector2(0, 60)), 0.05],
		["detected-look", high[0], high[1], func(): see(Vector2(0, 60), true); fog.set_detected_look(Color(0.02, 0.2, 0.1, 0.4)), func(): see(Vector2(0, 60), true), 0.05],
		["smoke-covered", high[0], high[1], func(): show_smoke(2), func(): show_smoke(1), 0.01],
		["smoke-in-sight", high[0], high[1], func(): show_smoke(2), func(): show_smoke(0), 0.005],
		["smoke-no-fog", high[0], high[1], func(): fog.hide(); show_smoke(2), func(): fog.hide(); show_smoke(0), 0.02],
		["ghosts", close[0], close[1], func(): marks(true), func(): marks(false), 0.004],
		["blips", high[0], high[1], func(): blips(true), func(): blips(false), 0.001],
	]


var blip_ids: Array[int] = []

func blips(on: bool) -> void:
	for id in blip_ids:
		fog.remove(id)
	blip_ids.clear()
	if on:
		for p in [Vector2(140, -60), Vector2(-160, -120), Vector2(30, -190)]:
			blip_ids.append(fog.add_blip(on_land(p.x + 15, p.y + 15), Color(1.0, 0.75, 0.1), 46.0))


func marks(on: bool) -> void:
	if not on:
		for c in fog.get_children(true):
			if c is MultiMeshInstance3D:
				c.visible = false
	else:
		for c in fog.get_children(true):
			if c is MultiMeshInstance3D:
				c.visible = true
