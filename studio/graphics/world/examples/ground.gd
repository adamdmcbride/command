extends "stage.gd"
# Ground: a 2 km land from noise, with no art. Run it: engine --path . res://examples/ground.tscn

var ground: CommandGround
const N := 1025
const CELL := 2.0
const WATER := 1.5


static func heights(n: int, seed_: int, tall := 150.0) -> PackedFloat32Array:
	var ridges := FastNoiseLite.new()
	ridges.seed = seed_
	ridges.frequency = 0.0022 * 1025.0 / n
	ridges.fractal_type = FastNoiseLite.FRACTAL_RIDGED
	ridges.fractal_octaves = 6
	var where := FastNoiseLite.new()
	where.seed = seed_ + 1
	where.frequency = 0.0016 * 1025.0 / n
	var bumps := FastNoiseLite.new()
	bumps.seed = seed_ + 2
	bumps.frequency = 0.008 * 1025.0 / n
	var out := PackedFloat32Array()
	out.resize(n * n)
	for z in n:
		for x in n:
			var m := smoothstep(-0.05, 0.45, where.get_noise_2d(x, z))
			out[z * n + x] = m * (ridges.get_noise_2d(x, z) * 0.5 + 0.5) * tall + bumps.get_noise_2d(x, z) * 5.0 * (1.0 - m * 0.5)
	return out


func build() -> void:
	ground = CommandGround.new()
	ground.position = Vector3(-1024, 0, -1024)
	add_child(ground)
	ground.set_heights(heights(N, 21), N, N, CELL)
	ground.set_layer_where(3, Vector2(0, 42), Vector2(88, 2000), 7.0)
	sun.rotation_degrees = Vector3(-17, 75, 0)
	sun.directional_shadow_max_distance = 1500.0
	sky.environment.fog_enabled = true
	sky.environment.fog_density = 0.00007
	sky.environment.fog_light_color = Color(0.62, 0.7, 0.78)


func spot(x: float, z: float, up: float) -> Vector3:
	return Vector3(x, ground.height_at(Vector2(x + 1024, z + 1024)) + up, z)


func flat_colour(on: bool) -> void:
	for l in 4:
		ground.set_layer_where(l, Vector2(0, 90) if l == 0 else Vector2(17, 90) if l == 1 else Vector2(31, 90) if l == 2 else Vector2(0, 42), Vector2(-1e6, 1e6) if l < 3 else Vector2(88, 2000), 7.0) if on else (ground.set_layer_where(l, Vector2(89, 90), Vector2(1e6, 2e6), 1.0) if l > 0 else null)


func paint_mask(on: bool) -> void:
	if not on:
		ground.set_mask(null)
		return
	var i := Image.create(256, 256, false, Image.FORMAT_RGBA8)
	for y in 256:
		for x in 256:
			var d := absf(x - 128 + sin(y * 0.05) * 30.0)
			i.set_pixel(x, y, Color(1, clampf(1.5 - d / 5.0, 0, 1), clampf((absf(y - 128.0) - 60) / 30, 0, 1), 0))
	ground.set_mask(ImageTexture.create_from_image(i))


func ripples(on: bool) -> void:
	if not on:
		ground.set_normal_map(null)
		return
	var i := Image.create(512, 512, true, Image.FORMAT_RGB8)
	for y in 512:
		for x in 512:
			i.set_pixel(x, y, Color(0.5 + 0.35 * cos((x + sin(y * 0.1) * 4.0) * 0.6), 0.5, 1.0))
	i.generate_mipmaps()
	ground.set_normal_map(ImageTexture.create_from_image(i), 0.8)


# A place to look at the water's edge from: over the water, with the mountains behind.
func shore() -> Array:
	var best := Vector3(0, 1e9, 0)
	for z in range(-300, 900, 8):
		for x in range(-900, 900, 8):
			var h := func(a: float, b: float) -> float: return ground.height_at(Vector2(x + a + 1024, z + b + 1024)) - WATER
			if absf(h.call(0, 0)) < 0.25 and h.call(0, -40) > 3 and h.call(0, 25) < -1.0 and h.call(0, 60) < -0.5:
				var score := Vector2(x, z - 100).length()
				if score < best.y:
					best = Vector3(x, score, z)
	return [Vector3(best.x + 12, WATER + 14, best.z + 55), Vector3(best.x, WATER, best.z - 4)]


# A flat place above the water.
func meadow() -> Vector3:
	for z in range(-300, 900, 8):
		for x in range(-900, 900, 8):
			var flat := true
			for d in [Vector2(0, 0), Vector2(0, -8), Vector2(0, -20), Vector2(8, -10), Vector2(-8, -10)]:
				var p: Vector2 = Vector2(x + 1024, z + 1024) + d
				flat = flat and ground.normal_at(p).y > 0.985 and ground.height_at(p) > WATER + 1 and ground.height_at(p) < 60
			if flat:
				return Vector3(x, ground.height_at(Vector2(x + 1024, z + 1024)), z)
	return Vector3()


func water(on: bool) -> void:
	if on:
		ground.set_water(WATER)
		ground.get_water_material().set_shader_parameter("clock", 3.0)
	else:
		ground.clear_water()


func textures(on: bool) -> void:
	for l in 2: # one as graphics cards keep it, and one that is not, of another size
		var made := CommandSurface.make(["grass", "dirt"][l])
		var plain := Image.create(300, 200, false, Image.FORMAT_RGB8)
		plain.fill(Color(0.5, 0.2, 0.1))
		ground.set_layer_textures(l, (made.albedo_texture if l == 0 else ImageTexture.create_from_image(plain)) if on else null, made.normal_texture if on and l == 0 else null)


var paint: Image

# A painting 4,096 across: soft colours, and lines on it to show how sharp it is and that it lies straight.
func painting() -> Image:
	if paint:
		return paint
	var small := Image.create(128, 128, false, Image.FORMAT_RGB8)
	var noise := FastNoiseLite.new()
	noise.seed = 5
	noise.frequency = 0.04
	for y in 128:
		for x in 128:
			var n := noise.get_noise_2d(x, y) * 0.5 + 0.5
			small.set_pixel(x, y, Color(0.55, 0.42, 0.25).lerp(Color(0.2, 0.38, 0.42), n))
	small.resize(4096, 4096, Image.INTERPOLATE_CUBIC)
	for i in 64:
		var c := Color(0.85, 0.8, 0.6) if i % 8 == 0 else Color(0.35, 0.28, 0.2)
		small.fill_rect(Rect2i(i * 64, 0, 3, 4096), c)
		small.fill_rect(Rect2i(0, i * 64, 4096, 3), c)
	paint = small
	return paint


func picture(how: int, detail := 0.6) -> void: # 0: none; 1: one tile of it; 2: all of it
	if how == 0:
		ground.clear_picture()
		return
	ground.set_picture(painting(), detail)
	ground.set_picture_pages(1 if how == 1 else 64)


func busy() -> bool:
	return ground.get_picture_waiting() > 0


func reset() -> void:
	ground.clear_picture()
	ground.show()
	ground.clear_water()
	ground.set_grass(0.0)
	textures(false)
	flat_colour(true)
	paint_mask(false)
	ripples(false)
	ground.clear_shadow()
	sun.shadow_enabled = true


func checks() -> Array:
	var close := [spot(-250, 330, 26), spot(40, 20, 12)]
	var high := [Vector3(0, 1150, 900), Vector3(0, 0, 60)]
	return [
		["ground", close[0], close[1], func(): ground.show(), func(): ground.hide(), 0.4],
		["ground-high", high[0], high[1], func(): ground.show(), func(): ground.hide(), 0.5],
		["kinds-of-ground", close[0], close[1], func(): flat_colour(true), func(): flat_colour(false), 0.15],
		["mask", high[0], high[1], func(): paint_mask(true), func(): paint_mask(false), 0.1],
		["normal-map", close[0], close[1], func(): ripples(true), func(): ripples(false), 0.07],
		["baked-shadow", high[0], high[1], func(): ground.bake_shadow(-sun.global_basis.z), func(): sun.shadow_enabled = false; ground.clear_shadow(), 0.08],
		["water", shore()[0], shore()[1], func(): water(true), func(): water(false), 0.08],
		["water-high", high[0], high[1], func(): water(true), func(): water(false), 0.1],
		["waves", shore()[0], shore()[1], func(): water(true); ground.set_waves(1.5), func(): water(true); ground.set_waves(0.0), 0.05],
		["grass", meadow() + Vector3(0, 1.7, 0), meadow() + Vector3(0, 0.3, -8), func(): ground.set_grass(0.35), func(): ground.set_grass(0.0), 0.2],
		["textures", close[0], close[1], func(): textures(true), func(): textures(false), 0.1],
		["picture", high[0], high[1], func(): picture(2), func(): picture(0), 0.4],
		["picture-tiles", close[0], close[1], func(): picture(2), func(): picture(1), 0.05],
		["picture-detail", close[0], close[1], func(): picture(2, 1.0), func(): picture(2, 0.0), 0.1],
		["live-shadow", spot(330, 300, 120), spot(40, 20, 12), func(): sun.shadow_enabled = true, func(): sun.shadow_enabled = false, 0.03],
	]


# An island in a square of sea bed 9 m down, seen from above.
func islet(clear: float) -> void:
	var n := 257
	var h := PackedFloat32Array()
	h.resize(n * n)
	for i in n * n:
		h[i] = maxf(-9.0, 14.0 - Vector2(i % n - 128, i / n - 128).length() * 0.3)
	ground.set_heights(h, n, n, 2.0)
	ground.position = Vector3(-256, 0, -256)
	ground.set_waves(0.0)
	ground.set_water(0.0, clear, 4.0, 3000.0)
	ground.set_water_colours(Color.WHITE, Color.BLACK, Color.BLACK) # its depth shows the more
	sky.environment.fog_enabled = false


# How far the sea's brightness, of 255, differs in a ring round the land between where the land's sides are and its corners.
func squareness(picture: Image) -> float:
	var sums := [0.0, 0.0]
	for i in 720:
		var turn := i * TAU / 720.0
		var at := camera.unproject_position(Vector3(cos(turn), 0, sin(turn)) * 282.0) * Vector2(picture.get_size()) / get_viewport().get_visible_rect().size
		sums[int(absf(cos(2.0 * turn)) < 0.7071)] += picture.get_pixelv(Vector2i(at)).get_luminance() * 255.0 / 360.0
	return absf(sums[0] - sums[1])


func faults() -> Array:
	return [["land-edge-under-water", Vector3(0, 900, 1), Vector3.ZERO, func(): islet(7.0), func(): islet(60.0), squareness, 3.0]]
