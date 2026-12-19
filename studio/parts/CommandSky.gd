class_name CommandSky
extends Node3D
## The sky, the sun and the air of a 3D game, at any hour: add one and the world is lit. Needs no WorldEnvironment or light of the game's.
##   add_child(CommandSky.new())          a fine afternoon
##   sky.hour = 19.2                      sunset
##   create_tween().tween_property(sky, "hour", 20.5, 60.0)

## 0 to 24. The sun rises at 6 and sets at 18 (in the colours of the hour before and after).
@export_range(0, 24) var hour := 15.0:
	set(value):
		hour = fposmod(value, 24.0)
		_changed = true
## How much of the sky is cloud, 0 to 1.
@export_range(0, 1) var clouds := 0.35:
	set(value):
		clouds = value
		_changed = true
## How soon things fade in the distance: 0 clear, 1 thick fog.
@export_range(0, 1) var mist := 0.1:
	set(value):
		mist = value
		_changed = true
## The way the sun goes: degrees round from its path over x.
@export var north := 30.0:
	set(value):
		north = value
		_changed = true

## To change what else there is: sun.shadow_enabled, environment.glow_bloom ...
var sun := DirectionalLight3D.new()
var environment := Environment.new()
var _look := ShaderMaterial.new()
var _changed := false
var _since := 0.0
var _passed := 0.0

# By the sun's height in degrees: overhead, horizon, sunlight, how strong that is, and how much the sky lights.
const TIMES := [
	[-90.0, Color(0.004, 0.007, 0.02), Color(0.012, 0.02, 0.045), Color(0.55, 0.68, 1.0), 0.55, 6.0],
	[-12.0, Color(0.008, 0.014, 0.045), Color(0.04, 0.05, 0.11), Color(0.55, 0.68, 1.0), 0.55, 6.0],
	[-2.0, Color(0.08, 0.06, 0.24), Color(0.66, 0.24, 0.24), Color(1.0, 0.4, 0.2), 0.0, 3.0],
	[2.0, Color(0.23, 0.15, 0.46), Color(1.0, 0.4, 0.2), Color(1.0, 0.48, 0.2), 2.1, 2.3],
	[12.0, Color(0.11, 0.22, 0.62), Color(0.86, 0.58, 0.42), Color(1.0, 0.76, 0.48), 2.1, 1.6],
	[35.0, Color(0.05, 0.21, 0.66), Color(0.36, 0.6, 0.88), Color(1.0, 0.92, 0.78), 1.9, 1.3],
	[90.0, Color(0.045, 0.2, 0.66), Color(0.34, 0.6, 0.9), Color(1.0, 0.96, 0.88), 1.9, 1.3],
]

# The sky's shader is CommandSky.gdshader beside this script (a part's shaders are placed with it). With command/shaders/lite (a weak GPU, which
# `ces build pi` sets) it is the cheap one: two octaves of plane noise, a small radiance map that is made again a face at a time.
static func lite() -> bool:
	return bool(ProjectSettings.get_setting("command/shaders/lite", false))


func _shader() -> Shader:
	var shader: Shader = load(get_script().resource_path.get_base_dir().path_join("CommandSky.gdshader"))
	if not lite():
		return shader
	var made := Shader.new()
	var code := shader.code
	code = code.insert(code.find(";") + 1, "\n#define LITE\n")
	made.code = code
	return made


func _init() -> void:
	process_mode = PROCESS_MODE_ALWAYS  # A title can change the sky while paused.
	_look.shader = _shader()
	var sky := Sky.new()
	sky.sky_material = _look
	# the light of the sky is made anew when it changes, which the shader's own clock would have it do each frame (2.5 ms)
	sky.process_mode = Sky.PROCESS_MODE_INCREMENTAL if lite() else Sky.PROCESS_MODE_REALTIME
	sky.radiance_size = Sky.RADIANCE_SIZE_64 if lite() else Sky.RADIANCE_SIZE_256
	environment.background_mode = Environment.BG_SKY
	environment.sky = sky
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	environment.tonemap_mode = Environment.TONE_MAPPER_FILMIC # AgX, the other good one, turns strong colours grey
	environment.tonemap_white = 5.0
	environment.adjustment_enabled = true
	environment.adjustment_saturation = 1.15
	environment.glow_enabled = not lite() # (a screen-sized chain of passes)
	environment.glow_intensity = 0.5
	environment.fog_enabled = true
	environment.fog_aerial_perspective = 0.8
	environment.fog_sky_affect = 0.0
	environment.ssao_enabled = RenderingServer.get_current_rendering_method() != "mobile" # which has none, and warns
	environment.ssao_intensity = 1.2
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 120.0
	sun.light_angular_distance = 0.5
	sun.sky_mode = DirectionalLight3D.SKY_MODE_LIGHT_ONLY
	add_child(sun)
	var world := WorldEnvironment.new()
	world.environment = environment
	add_child(world)
	_light()


# The sky changes twice a second at most.
func _process(delta: float) -> void:
	if not get_tree().paused:
		_passed += delta
	elif not _changed:
		return
	_since += delta
	if _since >= (0.5 if clouds > 0.0 or _changed else 60.0):
		_light()


func _light() -> void:
	_since = 0.0
	_changed = false
	var round_ := (hour - 6.0) / 24.0 * TAU
	var way := Vector3(cos(round_), sin(round_) * 0.94, sin(round_) * 0.34).normalized().rotated(Vector3.UP, deg_to_rad(north))
	var high := rad_to_deg(asin(way.y))
	var i := 1
	while i < TIMES.size() - 1 and TIMES[i][0] < high:
		i += 1
	var a: Array = TIMES[i - 1]
	var b: Array = TIMES[i]
	var t := clampf(inverse_lerp(a[0], b[0], high), 0.0, 1.0)
	var overhead: Color = a[1].lerp(b[1], t)
	var horizon: Color = a[2].lerp(b[2], t)
	var light: Color = a[3].lerp(b[3], t)
	var night := smoothstep(-2.0, -12.0, high)
	var sun_way := way
	if high < -2.0: # the moon's light, from the other side
		way = -way
	# never lower than this, or shadows are too long to play by (the sky shows it lower)
	var lowest := deg_to_rad(12.0)
	if asin(way.y) < lowest:
		var flat := Vector3(way.x, 0, way.z).normalized()
		way = flat * cos(lowest) + Vector3.UP * sin(lowest)
	if way.y > 0.999:
		way = Vector3(0.04, 1, 0).normalized()
	var gray := smoothstep(0.6, 1.0, clouds)
	overhead = overhead.lerp(horizon.lerp(Color(0.5, 0.53, 0.57), 0.5 * (1.0 - night)), gray * 0.8)
	sun.look_at_from_position(Vector3.ZERO, -way, Vector3.UP)
	sun.light_color = light
	sun.light_energy = lerpf(a[4], b[4], t) * (1.0 - 0.75 * gray)
	sun.visible = sun.light_energy > 0.01
	# what is not in the sun: lit by the sky; more by evening and night than it would be, to see by
	var more := lerpf(a[5], b[5], t)
	environment.ambient_light_color = overhead.lerp(horizon, 0.4).lerp(Color(0.1, 0.11, 0.14), 0.3).linear_to_srgb()
	environment.ambient_light_energy = more * 0.8
	environment.ambient_light_sky_contribution = 1.0 / more
	environment.fog_light_color = horizon.linear_to_srgb()
	environment.fog_density = pow(mist, 2.5) * 0.1 + mist * 0.001
	for pair in [["overhead", overhead], ["horizon", horizon], ["sunlight", light], ["sun_way", sun_way if high >= -2.0 else -sun_way], ["clouds", clouds], ["night", night], ["drift", _passed]]:
		var value: Variant = pair[1]
		_look.set_shader_parameter(pair[0], Vector3(value.r, value.g, value.b) if value is Color else value)
