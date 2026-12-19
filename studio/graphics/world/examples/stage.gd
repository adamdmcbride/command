extends Node3D
# What every example shares: a sun, a sky, a camera, and a plain floor if asked for. An example fills in build(); checks() lists what
# the picture test turns on and off.

var sun: DirectionalLight3D
var camera: Camera3D
var sky: WorldEnvironment


func _ready() -> void:
	sun = DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-42, -38, 0)
	sun.light_energy = 1.8
	sun.light_color = Color(1.0, 0.95, 0.87)
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 260.0
	add_child(sun)
	sky = WorldEnvironment.new()
	var e := Environment.new()
	e.background_mode = Environment.BG_SKY
	e.sky = Sky.new()
	var s := ProceduralSkyMaterial.new()
	s.sky_top_color = Color(0.25, 0.42, 0.65)
	s.sky_horizon_color = Color(0.68, 0.74, 0.8)
	s.ground_horizon_color = Color(0.55, 0.57, 0.57)
	s.ground_bottom_color = Color(0.2, 0.19, 0.17)
	e.sky.sky_material = s
	e.ambient_light_energy = 0.75
	e.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	e.tonemap_exposure = 1.0
	e.glow_enabled = true
	e.glow_intensity = 0.5
	e.glow_hdr_threshold = 1.2
	sky.environment = e
	add_child(sky)
	camera = Camera3D.new()
	camera.fov = 45.0
	camera.far = 6000.0
	add_child(camera)
	build()


func build() -> void:
	pass


# The plain state each check starts from.
func reset() -> void:
	pass


# Whether something is still being loaded.
func busy() -> bool:
	return false


# [name, camera from, camera at, on: Callable, off: Callable, the least share of pixels that must change]
func checks() -> Array:
	return []


func look(from: Vector3, at: Vector3) -> void:
	camera.look_at_from_position(from, at, Vector3.UP if absf((at - from).normalized().y) < 0.99 else Vector3.FORWARD)


func floor_plane(size: float, colour := Color(0.62, 0.57, 0.46)) -> void:
	var m := MeshInstance3D.new()
	var p := PlaneMesh.new()
	p.size = Vector2(size, size)
	m.mesh = p
	var sm := StandardMaterial3D.new()
	sm.albedo_color = colour
	sm.roughness = 1.0
	var noise := FastNoiseLite.new()
	noise.seed = 7
	noise.frequency = 0.02
	var img := noise.get_seamless_image(256, 256)
	img.convert(Image.FORMAT_RGB8)
	img.adjust_bcs(1.0, 0.35, 1.0)
	img.generate_mipmaps()
	sm.albedo_texture = ImageTexture.create_from_image(img)
	sm.uv1_scale = Vector3.ONE * size / 40.0
	m.material_override = sm
	add_child(m)
