extends Node3D
## What every example stands on: ground, a low sun, a camera, bloom. `begin` sets the effect up, `frame` runs each frame.
## From the command line, after --: out=FILE.png at=FRAME saves a picture and stops; off=1 leaves the effect out; copies=N; far=1 the high
## camera. Run with --fixed-fps 60 for the same picture each time.

var ask := {}
var preset := {} # the same, from a script
var camera := Camera3D.new()
var sun := DirectionalLight3D.new()
var tick := 0
var copies := 1

func begin() -> void: pass
func frame(_n: int) -> void: pass
## where the eye is and what it looks at
func view() -> Array: return [Vector3(0, 5, 12), Vector3(0, 1.5, 0)]

func _ready() -> void:
	for a in OS.get_cmdline_user_args():
		var p := a.split("=")
		ask[p[0]] = p[1] if p.size() > 1 else "1"
	if not preset.is_empty() or get_parent() != get_tree().root:
		ask = preset
	copies = int(ask.get("copies", "1"))
	var env := Environment.new()
	var sky := ProceduralSkyMaterial.new()
	sky.sky_top_color = Color(0.1, 0.16, 0.28)
	sky.sky_horizon_color = Color(0.32, 0.36, 0.42)
	sky.ground_bottom_color = Color(0.1, 0.1, 0.1)
	sky.ground_horizon_color = Color(0.3, 0.32, 0.34)
	env.background_mode = Environment.BG_SKY
	env.sky = Sky.new()
	env.sky.sky_material = sky
	env.ambient_light_energy = 0.7
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	env.glow_enabled = true
	env.glow_hdr_threshold = 1.0
	env.glow_intensity = 0.6
	env.glow_bloom = 0.02
	var we := WorldEnvironment.new()
	we.environment = env
	add_child(we)
	sun.rotation_degrees = Vector3(-38, -40, 0)
	sun.light_energy = 0.9
	sun.light_color = Color(1, 0.93, 0.82)
	sun.shadow_enabled = true
	add_child(sun)
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(800, 800)
	ground.mesh = plane
	var earth := StandardMaterial3D.new()
	var noise := NoiseTexture2D.new()
	noise.noise = FastNoiseLite.new()
	noise.noise.frequency = 0.03
	noise.noise.fractal_octaves = 6
	noise.generate_mipmaps = true
	noise.seamless = true
	noise.color_ramp = Gradient.new()
	noise.color_ramp.set_color(0, Color(0.2, 0.19, 0.16))
	noise.color_ramp.set_color(1, Color(0.36, 0.34, 0.28))
	earth.albedo_texture = noise
	earth.uv1_scale = Vector3(100, 100, 100)
	earth.texture_filter = BaseMaterial3D.TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC
	earth.roughness = 0.95
	ground.material_override = earth
	add_child(ground)
	add_child(camera)
	var v := view()
	if ask.has("far"):
		v = [Vector3(0, 45, 30), Vector3(0, 0, 0)]
	if copies > 1:
		v = [Vector3(0, 8 + 4.5 * sqrt(copies), 10 + 4.5 * sqrt(copies)), Vector3(0, 0, 0)]
	camera.far = 1500
	camera.look_at_from_position(v[0], v[1])
	if not ask.has("off"):
		begin()

## Adds one of the effect classes, lit as this scene is.
func use(node: Node) -> Node:
	add_child(node)
	node.set_sun(sun.global_transform.basis.z, Color(0.95, 0.88, 0.78) * 0.75, Color(0.2, 0.23, 0.28))
	return node

func box(at: Vector3, size: Vector3, color := Color(0.4, 0.42, 0.45)) -> Node3D:
	var m := MeshInstance3D.new()
	m.mesh = BoxMesh.new()
	m.mesh.size = size
	m.position = at + Vector3(0, size.y * 0.5, 0)
	var s := StandardMaterial3D.new()
	s.albedo_color = color
	s.roughness = 0.6
	m.material_override = s
	add_child(m)
	return m

## A place for copy i of `copies`, spread out over the ground in front of the eye.
func spot(i: int, gap := 4.0) -> Vector3:
	if copies == 1:
		return Vector3.ZERO
	var wide := ceili(sqrt(copies))
	return Vector3((i % wide - (wide - 1) * 0.5) * gap, 0, (i / wide - (wide - 1) * 0.5) * gap)

func _process(_dt: float) -> void:
	tick += 1
	if not ask.has("off"):
		frame(tick)
	if ask.has("out") and tick == int(ask.get("at", "30")):
		picture().save_png(ask.out)
		print("COUNTS ", scene_file_path.get_file().get_basename(), " ", counts())
		get_tree().quit()

## The frame as it is now. Drawn on the spot: the window may be behind others, when the system draws nothing by itself.
func picture() -> Image:
	for i in 2:
		RenderingServer.force_draw(false)
	return get_viewport().get_texture().get_image()

func counts() -> Dictionary:
	for c in get_children():
		if c.has_method("counts"):
			return c.counts()
	return {}
