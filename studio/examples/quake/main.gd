extends Node3D
## A Quake II map read from the player's own game files, lit by the studio's hybrid renderer.
## COMMAND_Q2_PAK names the pak file (baseq2/pak0.pak); COMMAND_Q2_MAP the map (maps/demo1.bsp).
## COMMAND_Q2_SECONDS: fly through for that long, print the frame rate and a picture, and quit.
## COMMAND_Q2_LIGHT=baked: the map's own lightmap lights the walls (every lamp with its shadows and bounces, already
## computed), so no lamp is drawn live; the default lights every lamp live with mapped shadows.
## COMMAND_Q2_LIGHT=traced: as baked, but ray tracing re-lights the lightmap all the time, COMMAND_Q2_TRACE texels
## a frame (default 6144), so lamps may move, dim or go out. COMMAND_Q2_FLICKER=1 dims half the lamps in turn.
## COMMAND_Q2_LIGHT=path: as traced, but the bounce light and the glowing surfaces' light are path traced too
## (COMMAND_Q2_RAYS rays a texel visit, default 2; COMMAND_Q2_GLOW scales glowing surfaces, default 2: the map's own overall brightness with the sky lit, picked by power).

## Texture times lightmap, doubled, in gamma space as Quake II did, for walls under light that never moves.
## Writing ALPHA here would sort solid walls with glass and skip opaque depth writes.
const BAKED_BODY := """
shader_type spatial;
render_mode unshaded, cull_back;
uniform sampler2D albedo_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D lightmap : filter_linear, repeat_disable;
uniform float glow = 0.0;
void fragment() {
	vec4 t = texture(albedo_texture, UV);
	vec3 lit = t.rgb * (texture(lightmap, UV2).rgb * 2.0 + glow); // as Quake II did, in its gamma space
	ALBEDO = pow(min(lit, vec3(1.0)), vec3(2.2));
"""
const BAKED := BAKED_BODY + "}"
const BAKED_CUTOUT := BAKED_BODY + "ALPHA = t.a; ALPHA_SCISSOR_THRESHOLD = 0.5; }"
const BAKED_SEE_THROUGH := """
shader_type spatial;
render_mode unshaded, cull_back, blend_mix, depth_draw_never;
uniform sampler2D albedo_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D lightmap : filter_linear, repeat_disable;
uniform float alpha = 1.0;
uniform float glow = 0.0;
void fragment() {
	vec4 t = texture(albedo_texture, UV);
	vec3 lit = t.rgb * (texture(lightmap, UV2).rgb * 2.0 + glow); // as Quake II did, in its gamma space
	ALBEDO = pow(min(lit, vec3(1.0)), vec3(2.2));
	ALPHA = t.a * alpha;
}
"""

## Things that move have no lightmap: they take their light from the probe grid (CommandBsp.probes_start), as
## order-1 spherical harmonics, and are drawn as the walls are (colour times twice the light, in gamma space).
const PROBE_LIT := """
shader_type spatial;
render_mode unshaded, cull_back;
uniform sampler2D sh0 : filter_linear, repeat_disable;
uniform sampler2D sh1 : filter_linear, repeat_disable;
uniform sampler2D sh2 : filter_linear, repeat_disable;
uniform sampler2D sh3 : filter_linear, repeat_disable;
uniform vec3 box_at;
uniform vec3 box_size;
uniform vec3 grid; // probes along x, y, z; the images hold the z slices side by side along x
uniform vec3 colour = vec3(0.6);
varying vec3 at;
varying vec3 facing;
void vertex() {
	at = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	facing = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}
// Trilinear: linear filtering within a slice (kept half a probe inside it), mixed between the two nearest slices.
vec4 probe(sampler2D sh, vec3 g) {
	float x = clamp(g.x, 0.5, grid.x - 0.5);
	float y = clamp(g.y, 0.5, grid.y - 0.5);
	float z = clamp(g.z - 0.5, 0.0, grid.z - 1.0);
	float z0 = floor(z);
	float z1 = min(z0 + 1.0, grid.z - 1.0);
	vec2 size = vec2(grid.x * grid.z, grid.y);
	vec4 a = texture(sh, vec2(x + z0 * grid.x, y) / size);
	vec4 b = texture(sh, vec2(x + z1 * grid.x, y) / size);
	return mix(a, b, z - z0);
}
void fragment() {
	vec3 g = (at - box_at) / box_size * grid;
	vec4 a = probe(sh0, g);
	float seen = max(a.a, 1e-3); // probes inside walls count for nothing
	vec3 n = normalize(facing);
	vec3 e = PI * 0.282095 * a.rgb + (2.0 * PI / 3.0) * 0.488603 * (probe(sh1, g).rgb * n.x + probe(sh2, g).rgb * n.y + probe(sh3, g).rgb * n.z);
	vec3 lit = colour * 2.0 * max(e / seen, vec3(0.0)) / PI;
	ALBEDO = pow(min(lit, vec3(1.0)), vec3(2.2));
}
"""

const METRES := 1.0 / 32.0 # a player is 56 units tall: 1.75 m
const WARM := 8.0

var camera: Camera3D
var path: Array[Vector3] = []
## The map's player starts: the camera stands at each in turn, looking all the way round.
var tour: Array = []
const STAY := 3.0
var shots := 0
var bsp: CommandBsp
var trace_per_frame := 0
var flicker := false
var lamp_colours: Array[Color] = []
var seconds := 0.0
var time := 0.0
var frames := 0
var slow := 0.0
var gpu_ms := 0.0
var cpu_ms := 0.0
## Frames spent saving a picture (a readback and a PNG) are left out of the timing.
var skip := 0
var probes_per_frame := 0
var movers: Array[MeshInstance3D] = []
var timed := 0.0
var skipped := 0

func _ready() -> void:
	var pak := OS.get_environment("COMMAND_Q2_PAK")
	var map := OS.get_environment("COMMAND_Q2_MAP")
	if map.is_empty():
		map = "maps/demo1.bsp"
	seconds = float(OS.get_environment("COMMAND_Q2_SECONDS"))
	bsp = CommandBsp.new()
	if pak.is_empty() or not bsp.open(pak, map, METRES):
		push_error("Set COMMAND_Q2_PAK to your Quake II pak0.pak (the map %s was not found)." % map)
		set_process(false)
		get_tree().quit(2)
		return
	# Room in the shadow atlas for 148 lamps (4 + 16 + 64 + 64), the smallest 512 pixels square; Godot shows the nearest first.
	var view := get_viewport()
	view.positional_shadow_atlas_size = 8192
	for q in 4:
		view.set_positional_shadow_atlas_quadrant_subdiv(q, [Viewport.SHADOW_ATLAS_QUADRANT_SUBDIV_4, Viewport.SHADOW_ATLAS_QUADRANT_SUBDIV_16, Viewport.SHADOW_ATLAS_QUADRANT_SUBDIV_64, Viewport.SHADOW_ATLAS_QUADRANT_SUBDIV_64][q])
	var world := MeshInstance3D.new()
	world.mesh = bsp.mesh()
	add_child(world)
	var light_mode := OS.get_environment("COMMAND_Q2_LIGHT")
	var baked := light_mode in ["baked", "traced", "path"]
	if light_mode == "traced" or light_mode == "path":
		var traced: Texture2D = bsp.trace_start(light_mode == "path")
		if light_mode == "path":
			bsp.trace_set_path(int(OS.get_environment("COMMAND_Q2_RAYS")) if OS.has_environment("COMMAND_Q2_RAYS") else 2,
					float(OS.get_environment("COMMAND_Q2_GLOW")) if OS.has_environment("COMMAND_Q2_GLOW") else 2.0,
					float(OS.get_environment("COMMAND_Q2_KEEP")) if OS.has_environment("COMMAND_Q2_KEEP") else 0.95)
			# Sampling to compare: COMMAND_Q2_LD=1 low-discrepancy samples, COMMAND_Q2_RESTIR=n kept glow samples from
			# n candidates a visit, COMMAND_Q2_FILTER=1 edge-aware filter on the bounce light, COMMAND_Q2_NEAR=share of each
			# slice spent again near the camera.
			var restir := int(OS.get_environment("COMMAND_Q2_RESTIR")) if OS.has_environment("COMMAND_Q2_RESTIR") else 0
			bsp.trace_set_sampling((1 if OS.get_environment("COMMAND_Q2_LD") == "1" else 0) | (2 if restir > 0 else 0) | (4 if OS.get_environment("COMMAND_Q2_FILTER") == "1" else 0),
					maxi(restir, 1), float(OS.get_environment("COMMAND_Q2_NEAR")) if OS.has_environment("COMMAND_Q2_NEAR") else 0.0)
		if traced == null:
			push_error("No ray queries here: the map's own lightmap is used.")
			traced = bsp.lightmap()
		else:
			trace_per_frame = int(OS.get_environment("COMMAND_Q2_TRACE")) if OS.has_environment("COMMAND_Q2_TRACE") else 6144
			print("traced lightmap: %d texels, %d a frame" % [bsp.trace_texels(), trace_per_frame])
			flicker = OS.get_environment("COMMAND_Q2_FLICKER") == "1"
			for l in bsp.lights():
				lamp_colours.append(l.colour)
		_bake(world.mesh, traced)
		# Things that move, lit by the probe grid: COMMAND_Q2_MOVERS of them (default 0), COMMAND_Q2_PROBES probes re-lit
		# a frame (default 1024).
		var mover_count := int(OS.get_environment("COMMAND_Q2_MOVERS")) if OS.has_environment("COMMAND_Q2_MOVERS") else 0
		if light_mode == "path" and mover_count > 0:
			var sh: Array = bsp.probes_start(1.0, 32768, 32)
			if sh.size() == 4:
				probes_per_frame = int(OS.get_environment("COMMAND_Q2_PROBES")) if OS.has_environment("COMMAND_Q2_PROBES") else 1024
				var lit := Shader.new()
				lit.code = PROBE_LIT
				var box: AABB = bsp.probe_box()
				var ball := SphereMesh.new()
				ball.radius = 0.35
				ball.height = 0.7
				for m in mover_count:
					var look := ShaderMaterial.new()
					look.shader = lit
					for c in 4:
						look.set_shader_parameter("sh%d" % c, sh[c])
					look.set_shader_parameter("box_at", box.position)
					look.set_shader_parameter("box_size", box.size)
					look.set_shader_parameter("grid", Vector3(bsp.probe_grid()))
					look.set_shader_parameter("colour", Color.from_hsv(float(m) / mover_count, 0.25, 0.75))
					var one := MeshInstance3D.new()
					one.mesh = ball
					one.material_override = look
					add_child(one)
					movers.append(one)
	elif baked:
		_bake(world.mesh, bsp.lightmap())
	var lamps := 0
	# Measuring switches: COMMAND_Q2_SHADOWS=0 (no lamp shadows), COMMAND_Q2_LAMPS=n (the n brightest).
	var shadows := OS.get_environment("COMMAND_Q2_SHADOWS") != "0"
	var all: Array = bsp.lights()
	for l in all: # the camera flies the same path whatever is measured
		path.append(l.position)
	all.sort_custom(func(a, b): return a.intensity > b.intensity)
	if baked:
		all = []
	elif OS.has_environment("COMMAND_Q2_LAMPS"):
		all = all.slice(0, int(OS.get_environment("COMMAND_Q2_LAMPS")))
	for l in all:
		var lamp := OmniLight3D.new()
		lamp.position = l.position
		lamp.light_color = l.colour
		lamp.omni_range = l.intensity * METRES # the map's number is its reach in units
		lamp.light_energy = 1.5
		lamp.shadow_enabled = shadows # mapped once and kept (the lamp and the walls never move), or traced with ReSTIR
		add_child(lamp)
		lamps += 1
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.02, 0.02, 0.03)
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(0.03, 0.03, 0.035)
	env.tonemap_mode = Environment.TONE_MAPPER_LINEAR if baked else Environment.TONE_MAPPER_AGX # baked: the map's own look
	var we := WorldEnvironment.new()
	we.environment = env
	add_child(we)
	camera = Camera3D.new()
	add_child(camera)
	RenderingServer.viewport_set_measure_render_time(get_viewport().get_viewport_rid(), true)
	camera.fov = 90
	camera.near = 0.05
	# Stand at the map's player starts (always in open space); without any, fly from lamp to lamp.
	tour = bsp.starts()
	path = path.slice(0, mini(path.size(), 24))
	print("map %s: %d surfaces, %d lamps, adapter %s" % [map, world.mesh.get_surface_count(), lamps, RenderingServer.get_video_adapter_name()])

func _process(delta: float) -> void:
	time += delta
	if trace_per_frame > 0:
		# Once the first pass round has kept the map's own light (by WARM), every other lamp pulses.
		if flicker and time > WARM:
			for i in range(0, lamp_colours.size(), 2):
				bsp.trace_set_lamp(i, 0.5 + 0.5 * sin(time * 3.0 + i), lamp_colours[i])
		bsp.trace_set_view(camera.position)
		bsp.trace_step(trace_per_frame)
		if probes_per_frame > 0:
			bsp.probes_step(probes_per_frame)
	if not tour.is_empty():
		var k := int(time / STAY)
		var place: Dictionary = tour[k % tour.size()]
		var turn := fmod(time, STAY) / STAY
		camera.position = place.position + Vector3.UP * 22.0 * METRES # eye height
		camera.rotation = Vector3(0.0, deg_to_rad(place.facing - 90.0) + turn * TAU, 0.0)
		# A picture half way round at each of the first four starts, once timing has begun.
		if seconds > 0.0 and time > WARM and shots < 4 and turn > 0.5 and k > int(WARM / STAY) + shots:
			var shot := OS.get_environment("COMMAND_Q2_SHOT")
			if not shot.is_empty():
				get_viewport().get_texture().get_image().save_png(shot.get_basename() + "-%d.png" % shots)
				skip = 2
			shots += 1
	elif path.size() >= 2:
		var t := fmod(time * 0.25, float(path.size() - 1))
		var i := int(t)
		var a := path[i] + Vector3.DOWN * 0.6
		var b := path[i + 1] + Vector3.DOWN * 0.6
		var at := a.lerp(b, t - i)
		camera.position = at
		var ahead := a.lerp(b, minf(t - i + 0.2, 1.0))
		if ahead.distance_to(at) > 0.01:
			camera.look_at(ahead)
	else:
		return
	# The movers circle the camera, rising and falling, so they cross light and shadow.
	for m in movers.size():
		var a := time * 0.7 + TAU * m / movers.size()
		movers[m].position = camera.position + Vector3(cos(a) * 2.2, -0.4 + 0.5 * sin(time * 1.3 + m), sin(a) * 2.2)
	if seconds > 0.0:
		if time > WARM and skip > 0:
			skip -= 1
			skipped += 1
		elif time > WARM: # leave time for shaders to compile and the light cache to fill
			frames += 1
			timed += delta
			slow = maxf(slow, delta)
			gpu_ms += RenderingServer.viewport_get_measured_render_time_gpu(get_viewport().get_viewport_rid())
			cpu_ms += RenderingServer.viewport_get_measured_render_time_cpu(get_viewport().get_viewport_rid())
			# A running figure every 2 s of timing, so a run stopped early (heat) still says how fast it was.
			if int(timed / 2.0) != int((timed - delta) / 2.0):
				print("Q2_PROGRESS fps=%.2f frames=%d slowest_ms=%.1f gpu_ms=%.2f" % [frames / maxf(timed, 0.001), frames, slow * 1000.0, gpu_ms / maxi(frames, 1)])
		if time > seconds + WARM:
			if trace_per_frame > 0:
				print("trace_seen ", bsp.trace_seen())
				if OS.has_environment("COMMAND_Q2_SHOT"):
					bsp.trace_image().save_png(OS.get_environment("COMMAND_Q2_SHOT").get_basename() + "-lightmap.png")
			elif OS.has_environment("COMMAND_Q2_SHOT"):
				bsp.lightmap().get_image().save_png(OS.get_environment("COMMAND_Q2_SHOT").get_basename() + "-lightmap.png")
			print("Q2_FPS fps=%.2f frames=%d slowest_ms=%.1f gpu_ms=%.2f render_cpu_ms=%.2f picture_frames=%d wall_fps=%.2f" % [frames / maxf(timed, 0.001), frames, slow * 1000.0, gpu_ms / maxi(frames, 1), cpu_ms / maxi(frames, 1), skipped, (frames + skipped) / seconds])
			get_viewport().get_texture().get_image().save_png(OS.get_environment("COMMAND_Q2_SHOT") if OS.has_environment("COMMAND_Q2_SHOT") else "user://shot.png")
			get_tree().quit()


## Swaps each surface's material for the lightmapped one, keeping its texture, see-through amount and glow.
func _bake(mesh: ArrayMesh, lightmap: Texture2D) -> void:
	var solid := Shader.new()
	solid.code = BAKED
	var cutout := Shader.new()
	cutout.code = BAKED_CUTOUT
	var see_through := Shader.new()
	see_through.code = BAKED_SEE_THROUGH
	for i in mesh.get_surface_count():
		var old := mesh.surface_get_material(i) as StandardMaterial3D
		var m := ShaderMaterial.new()
		if old.transparency == BaseMaterial3D.TRANSPARENCY_ALPHA:
			m.shader = see_through
			m.set_shader_parameter("alpha", old.albedo_color.a)
		elif old.transparency == BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR:
			m.shader = cutout
		else:
			m.shader = solid
		m.set_shader_parameter("albedo_texture", old.albedo_texture)
		m.set_shader_parameter("lightmap", lightmap)
		# The lightmap already holds what glowing surfaces give themselves, as in Quake II: no glow on top.
		mesh.surface_set_material(i, m)
