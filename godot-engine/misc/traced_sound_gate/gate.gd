extends SceneTree
# The gate of traced sound (RT-SOUND). It records what is heard and holds it against formulas.
#   <editor> --path misc/traced_sound_gate --fixed-fps 60 --write-movie <tmp>/m.avi -s gate.gd -- out=<dir> [off] [cpu] [quick]
# off: the node is left disabled, so every check that tells traced sound from Godot's own must fail.
# cpu: without the device's ray tracer. Without a movie the timings of the delays are only as good as the audio driver's.

const RATE := 48000
const C := 343.0

var off := false
var cpu := false
var quick := false
var out_dir := ""
var bad := 0
var ts: Node
var cam: Camera3D
var capture: AudioEffectCapture

func _initialize() -> void:
	for a in OS.get_cmdline_user_args():
		if a == "off": off = true
		if a == "cpu": cpu = true
		if a == "quick": quick = true
		if a.begins_with("out="): out_dir = a.substr(4)
	Engine.max_fps = 0
	capture = AudioEffectCapture.new()
	capture.buffer_length = 12.0
	AudioServer.add_bus_effect(0, capture)
	cam = Camera3D.new()
	cam.far = 10.0
	root.add_child(cam)
	_run()

func check(ok: bool, what: String) -> void:
	if not ok: bad += 1
	print(("ok   " if ok else "BAD  ") + what)

func node(on: bool) -> void:
	if ts:
		ts.free()
		ts = null
	ts = ClassDB.instantiate("TracedSound")
	ts.enabled = on and not off
	ts.hardware = not cpu
	ts.synchronous = true
	ts.echo = false
	root.add_child(ts)

func slowest_frame(count: int) -> float:
	var longest := 0.0
	for i in count:
		var t := Time.get_ticks_usec()
		await process_frame
		longest = maxf(longest, (Time.get_ticks_usec() - t) / 1000.0)
	return longest

func quad(f: PackedVector3Array, a: Vector3, b: Vector3, c: Vector3, d: Vector3) -> void:
	f.append_array([a, b, c, a, c, d])

func box(lo: Vector3, hi: Vector3) -> PackedVector3Array:
	var f := PackedVector3Array()
	var p := func(x, y, z): return Vector3(hi.x if x else lo.x, hi.y if y else lo.y, hi.z if z else lo.z)
	quad(f, p.call(0,0,0), p.call(0,0,1), p.call(0,1,1), p.call(0,1,0))
	quad(f, p.call(1,0,0), p.call(1,0,1), p.call(1,1,1), p.call(1,1,0))
	quad(f, p.call(0,0,0), p.call(0,0,1), p.call(1,0,1), p.call(1,0,0))
	quad(f, p.call(0,1,0), p.call(0,1,1), p.call(1,1,1), p.call(1,1,0))
	quad(f, p.call(0,0,0), p.call(0,1,0), p.call(1,1,0), p.call(1,0,0))
	quad(f, p.call(0,0,1), p.call(0,1,1), p.call(1,1,1), p.call(1,0,1))
	return f

func wav(samples: PackedFloat32Array, loop := false) -> AudioStreamWAV:
	var b := PackedByteArray()
	b.resize(samples.size() * 2)
	for i in samples.size():
		b.encode_s16(i * 2, int(clampf(samples[i], -1, 1) * 32767.0))
	var w := AudioStreamWAV.new()
	w.format = AudioStreamWAV.FORMAT_16_BITS
	w.mix_rate = RATE
	w.data = b
	if loop:
		w.loop_mode = AudioStreamWAV.LOOP_FORWARD
		w.loop_end = samples.size()
	return w

func click() -> AudioStreamWAV:
	var s := PackedFloat32Array()
	s.resize(4800)
	s[2000] = 1.0 # (Godot itself fades a sound's first few hundred frames in)
	return wav(s)

# The notes the bands are measured at.
func tones() -> AudioStreamWAV:
	var s := PackedFloat32Array()
	s.resize(RATE)
	for i in RATE:
		s[i] = 0.45 * sin(TAU * 250.0 * i / RATE) + 0.45 * sin(TAU * 8000.0 * i / RATE)
	return wav(s, true)

func noise_burst() -> AudioStreamWAV:
	var s := PackedFloat32Array()
	s.resize(RATE / 50)
	var r := RandomNumberGenerator.new()
	r.seed = 5
	for i in s.size():
		s[i] = r.randf_range(-0.9, 0.9)
	s.resize(RATE / 5)
	return wav(s)

func middle_burst() -> AudioStreamWAV:
	var s := PackedFloat32Array()
	s.resize(RATE / 4)
	var r := RandomNumberGenerator.new()
	r.seed = 5
	for k in 60:
		var hz := r.randf_range(1800, 3200)
		var at := r.randf_range(0, TAU)
		for i in RATE / 50:
			s[i + 1000] += 0.05 * sin(TAU * hz * i / RATE + at) * sin(PI * i * 50.0 / RATE)
	return wav(s)

func player(stream: AudioStream, at: Vector3, db := -20.0) -> AudioStreamPlayer3D:
	var p := AudioStreamPlayer3D.new()
	p.stream = stream
	p.unit_size = 1.0
	p.volume_db = db
	p.max_db = 6.0
	p.attenuation_filter_db = 0.0
	p.position = at
	root.add_child(p)
	return p

func frames(n: int) -> void:
	for i in n:
		await physics_frame

# Plays a sound at a place and gives what was heard, in stereo frames.
func hear(stream: AudioStream, at: Vector3, seconds: float, info := {}, db := -20.0) -> PackedVector2Array:
	await frames(3)
	capture.clear_buffer()
	var p := player(stream, at, db)
	p.play()
	await frames(30) # (the search for a way round goes on from trace to trace)
	if ts and not off:
		info.merge(ts.get_heard(p))
	await frames(int(seconds * 60) - 30)
	if ts and not off:
		info["room"] = ts.get_room()
	var got := capture.get_buffer(capture.get_frames_available())
	p.stop()
	p.queue_free()
	await frames(3)
	return got

func arrival(b: PackedVector2Array) -> int:
	var top := 0.0
	for v in b: top = maxf(top, absf(v.x) + absf(v.y))
	if top <= 0.0: return -1
	for i in b.size():
		if absf(b[i].x) + absf(b[i].y) > top * 0.5: return i
	return -1

# The level of one note over the recording's last part, in dB (both ears' power).
func note(b: PackedVector2Array, hz: float) -> float:
	var n := RATE / 4
	var from := b.size() - n - 2000
	if from < 0: return -200.0
	var c := Vector2(); var s := Vector2()
	for i in n:
		var a := TAU * hz * i / RATE
		c += b[from + i] * cos(a)
		s += b[from + i] * sin(a)
	return 10.0 * log(maxf((c.length_squared() + s.length_squared()) / (float(n) * n), 1e-20)) / log(10.0)

func energy(b: PackedVector2Array, from := 0) -> float:
	var e := 0.0
	for i in range(from, b.size()): e += b[i].length_squared()
	return e

# The time to fall by 60 dB, after Schroeder, from the line between -5 and -25 dB.
func decay(b: PackedVector2Array, from: int) -> float:
	var left := energy(b, from)
	var total := left
	var n := 0.0; var sx := 0.0; var sy := 0.0; var sxx := 0.0; var sxy := 0.0
	for i in range(from, b.size()):
		var y := 10.0 * log(maxf(left / total, 1e-12)) / log(10.0)
		if y <= -5.0 and y >= -25.0:
			var x := float(i - from) / RATE
			n += 1; sx += x; sy += y; sxx += x * x; sxy += x * y
		left -= b[i].length_squared()
	if n < 10: return 0.0
	return -60.0 / ((n * sxy - sx * sy) / (n * sxx - sx * sx))

func save(b: PackedVector2Array, name: String) -> void:
	if out_dir == "": return
	DirAccess.make_dir_recursive_absolute(out_dir)
	var bytes := PackedByteArray()
	bytes.resize(b.size() * 4)
	for i in b.size():
		bytes.encode_s16(i * 4, int(clampf(b[i].x, -1, 1) * 32767.0))
		bytes.encode_s16(i * 4 + 2, int(clampf(b[i].y, -1, 1) * 32767.0))
	var w := AudioStreamWAV.new()
	w.format = AudioStreamWAV.FORMAT_16_BITS
	w.stereo = true
	w.mix_rate = RATE
	w.data = bytes
	w.save_to_wav(out_dir.path_join(name + ".wav"))

func wall_of(f: PackedVector3Array, material := "concrete") -> void:
	ts.add_faces(f, material)

# A wall 5 m high and 80 m wide, 0.2 m thick, across z = 0.
func barrier() -> PackedVector3Array:
	return box(Vector3(-40, -40, -0.1), Vector3(40, 5, 0.1))

# The same, up to the sky, with a doorway 1 m wide from x = 3.
func doorway() -> PackedVector3Array:
	var f := box(Vector3(-60, -60, -0.1), Vector3(3, 60, 0.1))
	f.append_array(box(Vector3(4, -60, -0.1), Vector3(60, 60, 0.1)))
	return f

func maekawa(detour: float, hz: float) -> float:
	return 10.0 * log(3.0 + 20.0 * 2.0 * detour * hz / C) / log(10.0)

# A sound through geometry against the same in Godot: dB at each note.
func through(f: PackedVector3Array, at: Vector3, material: String, info := {}) -> Vector2:
	node(false)
	var plain := await hear(tones(), at, 1.6, {})
	node(true)
	wall_of(f, material)
	var traced := await hear(tones(), at, 1.6, info)
	info["left"] = 0.0; info["right"] = 0.0
	for i in range(traced.size() - RATE / 4, traced.size()):
		info["left"] += traced[i].x * traced[i].x
		info["right"] += traced[i].y * traced[i].y
	return Vector2(note(traced, 250) - note(plain, 250), note(traced, 8000) - note(plain, 8000))

func _run() -> void:
	await frames(5)
	# 1. Open air.
	for d in [5.0, 20.0, 100.0]:
		node(false)
		var plain := await hear(click(), Vector3(0, 0, -d), 0.8)
		node(true)
		var traced := await hear(click(), Vector3(0, 0, -d), 0.8)
		var late := float(arrival(traced) - arrival(plain)) / RATE
		check(absf(late - d / C) < (0.001 if OS.has_feature("movie") else 0.03), "open air %d m: arrives %.2f ms late; %.2f ms by the speed of sound (within 1 ms)" % [d, late * 1000, d / C * 1000])
		var db := 10.0 * log(energy(traced) / maxf(energy(plain), 1e-20)) / log(10.0)
		check(absf(db) < 0.2, "open air %d m: %.2f dB from the law of distance (within 0.2)" % [d, db])

	# A player that plays again, elsewhere (a pool of voices): each time as if it were new.
	var late := []
	for on in [false, true]:
		node(on)
		var pool := player(click(), Vector3(0, 0, -5))
		for d in [5.0, 60.0, 20.0]:
			pool.position = Vector3(0, 0, -d)
			await frames(3)
			capture.clear_buffer()
			pool.play()
			await frames(30)
			late.append(arrival(capture.get_buffer(capture.get_frames_available())))
		pool.free()
	for i in 3:
		var d: float = [5.0, 60.0, 20.0][i]
		check(absf(float(late[3 + i] - late[i]) / RATE - d / C) < (0.001 if OS.has_feature("movie") else 0.03), "one player, sound %d, %d m off: arrives %.2f ms late; %.2f by the speed of sound (within 1 ms)" % [i + 1, d, 1000.0 * (late[3 + i] - late[i]) / RATE, 1000.0 * d / C])

	# 2. Sealed in concrete: only what comes through the wall (0.015 and 0.001 of the amplitude).
	var f := box(Vector3(-3, -3, -13), Vector3(3, 3, -7))
	f.append_array(box(Vector3(-3.2, -3.2, -13.2), Vector3(3.2, 3.2, -6.8)))
	var info := {}
	var got := await through(f, Vector3(0, 0, -10), "concrete", info)
	var want: float = 20.0 * log(0.015) / log(10.0)
	check(absf(got.x - want) < 1.0, "sealed in concrete: %.1f dB at 250 Hz; %.1f through the wall (within 1)" % [got.x, want])
	check(got.y < got.x - 8.0, "sealed in concrete: high notes a further %.1f dB down (over 8)" % (got.x - got.y))
	info = {}
	got = await through(f, Vector3(0, 0, -10), "wood", info)
	want = 20.0 * log(0.07) / log(10.0)
	check(absf(got.x - want) < 1.0, "sealed in wood: %.1f dB at 250 Hz; %.1f through the wall (within 1)" % [got.x, want])

	# 3. Behind a wall, over the top: Maekawa's barrier.
	cam.position = Vector3(0, 1, 5)
	info = {}
	got = await through(barrier(), Vector3(0, 1, -5), "concrete", info)
	var way := 2.0 * Vector2(4.9, 4.0).length() + 0.2
	want = -maekawa(way - 10.0, 250)
	check(absf(got.x - want) < 1.5, "behind a wall: %.1f dB at 250 Hz; %.1f by Maekawa (within 1.5)" % [got.x, want])
	want = -maekawa(way - 10.0, 8000)
	check(absf(got.y - want) < 3.0, "behind a wall: %.1f dB at 8 kHz; %.1f by Maekawa (within 3)" % [got.y, want])
	check(absf(info.get("bend_length", 0.0) - way) < way * 0.02, "behind a wall: the way over is %.2f m; %.2f by geometry (within 2%%)" % [info.get("bend_length", 0.0), way])

	# The same for a mixer of one's own: position in; gain, delay and echo out.
	node(true)
	wall_of(barrier())
	await frames(3)
	var said: Dictionary = ts.hear(7, Vector3(0, 1, -5), true)
	check(said["ready"] and absf(20.0 * log(said["gain"]) / log(10.0) + maekawa(way - 10.0, 250)) < 1.5 and absf(said["delay"] - way / C) < 0.002, "a voice asked for by place: %s" % said)

	# 4. Through a doorway, from the side.
	cam.position = Vector3(0, 0, 5)
	info = {}
	got = await through(doorway(), Vector3(-2, 0, -5), "concrete", info)
	var from := Vector2(0, 5); var to := Vector2(-2, -5)
	way = from.distance_to(Vector2(3, 0.1)) + 0.2 + Vector2(3, -0.1).distance_to(to)
	var direct := from.distance_to(to)
	want = -maekawa(way - direct, 250)
	check(absf(got.x - want) < 1.5, "doorway: %.1f dB at 250 Hz; %.1f by Maekawa (within 1.5)" % [got.x, want])
	check(absf(info.get("bend_length", 0.0) - way) < way * 0.02, "doorway: the way round is %.2f m; %.2f by geometry (within 2%%)" % [info.get("bend_length", 0.0), way])
	var dir := Vector3(3, 0, -4.9).normalized()
	var angle := rad_to_deg(dir.angle_to(info.get("heard_direction", Vector3.UP)))
	check(angle < 8.0, "doorway: heard %.1f degrees from the door's edge (within 8)" % angle)
	check(info["right"] > info["left"] * 1.1, "doorway: the right ear, the door's side, hears more (%.2f times)" % (info["right"] / maxf(info["left"], 1e-12)))
	cam.position = Vector3(0, 1, 5)
	node(false)
	var p0 := arrival(await hear(click(), Vector3(0, 1, -5), 0.8, {}, 10.0))
	node(true)
	wall_of(barrier())
	var t0 := arrival(await hear(click(), Vector3(0, 1, -5), 0.8, {}, 10.0))
	way = 2.0 * Vector2(4.9, 4.0).length() + 0.2
	check(absf(float(t0 - p0) / RATE - way / C) < (0.001 if OS.has_feature("movie") else 0.03), "behind a wall: arrives %.2f ms late; %.2f ms by the way over (within 1 ms)" % [1000.0 * (t0 - p0) / RATE, 1000 * way / C])

	# 5. Rooms.
	for r in [["small room", Vector3(5, 3, 4), "plaster", [0.12, 0.06, 0.04]], ["large hall", Vector3(30, 12, 20), "concrete", [0.05, 0.07, 0.08]]]:
		var size: Vector3 = r[1]
		cam.position = Vector3(-size.x * 0.2, size.y * -0.1, size.z * 0.2)
		var at := Vector3(size.x * 0.25, size.y * 0.1, -size.z * 0.2)
		var v := size.x * size.y * size.z
		var s := 2.0 * (size.x * size.y + size.y * size.z + size.z * size.x)
		var rt := []
		var rev := []
		for k in 3:
			var area: float = -s * log(1.0 - r[3][k]) + 4.0 * [0.0002, 0.0017, 0.0182][k] * v
			rt.append(0.161 * v / area)
			rev.append(16.0 * PI * (1.0 - r[3][k]) * exp(-[0.0002, 0.0017, 0.0182][k] * 4.0 * v / s) / area)
		node(false)
		var plain := await hear(middle_burst(), at, 6.0)
		node(true)
		ts.echo = true
		wall_of(box(-size / 2, size / 2), r[2])
		info = {}
		var traced := await hear(middle_burst(), at, 6.0, info)
		var t: Vector3 = info.get("room", {}).get("decay", Vector3())
		var e: Vector3 = info.get("echo", Vector3())
		for k in 3:
			check(absf(t[k] / rt[k] - 1.0) < 0.15, "%s, %s notes: dies in %.2f s; %.2f by Eyring (within 15%%)" % [r[0], ["low", "middle", "high"][k], t[k], rt[k]])
			var db := 10.0 * log(maxf(e[k], 1e-9) / rev[k]) / log(10.0)
			check(absf(db) < 1.5, "%s, %s notes: the echo %.1f dB from a diffuse room's, 16 pi (1 - a) / A (within 1.5)" % [r[0], ["low", "middle", "high"][k], db])
		var heard := decay(traced, arrival(traced) + RATE / 50)
		check(absf(heard / rt[1] - 1.0) < 0.2, "%s as recorded, middle notes: dies in %.2f s; %.2f by Eyring (within 20%%)" % [r[0], heard, rt[1]])
		var dry := energy(plain)
		var wet := energy(traced) - dry
		var db2 := 10.0 * log(maxf(wet / dry, 1e-9) / (rev[1] * cam.position.distance_squared_to(at))) / log(10.0)
		check(absf(db2) < 2.0, "%s as recorded: the echo's energy %.1f dB from the room's by formula (within 2)" % [r[0], db2])

	if quick:
		finish()
		return

	# 6. Godot's own sound is left alone when the node is off or gone.
	node(false)
	var one := await hear(noise_burst(), Vector3(3, 0, -4), 0.5)
	ts.free(); ts = null
	var two := await hear(noise_burst(), Vector3(3, 0, -4), 0.5)
	if OS.has_feature("movie"):
		check(one.size() > 0 and one == two, "node off: the recording is Godot's own, frame for frame (%d frames)" % one.size())
	else: # (the audio thread keeps its own time)
		check(absf(energy(one) / energy(two) - 1.0) < 0.01, "node off: as loud as Godot's own")

	# 6b. Boxes and ground given by a game, in its own units (8 to the metre), are walls as meshes are.
	node(true)
	ts.set_boxes("walls", PackedFloat32Array([0, 0, -5, 20, 20, 0.2, 0.3]), "concrete")
	var by_metre := {}
	await hear(tones(), Vector3(0, 0, -10), 0.8, by_metre)
	node(true)
	ts.units_per_meter = 8.0
	ts.set_boxes("walls", PackedFloat32Array([0, 0, -40, 160, 160, 1.6, 0.3]), "concrete")
	var by_unit := {}
	await hear(tones(), Vector3(0, 0, -80), 0.8, by_unit, 0.0)
	var gains := [by_metre.get("gain", Vector3.ONE), by_unit.get("gain", Vector3.ONE)]
	check(gains[0].y < 0.3 and (gains[0] - gains[1]).length() < 0.02, "a box 8 times as big at 8 units a metre: gain %s for %s" % [gains[1], gains[0]])
	var inside := {}
	await hear(tones(), Vector3(0, 100, -40), 0.8, inside, 0.0)
	check(inside.has("gain") and inside["gain"].y > 0.9 * gains[1].y, "a sound within a box is heard (%s)" % inside.get("gain", "not"))
	node(true)
	ts.set_ground(PackedFloat32Array([-20, -20, -20, -20, 30, 30, 30, 30, -20, -20, -20, -20]), 4, 10.0, Vector3(-15, 0, -20), "rock")
	var hill := {}
	await hear(tones(), Vector3(0, -5, -19), 0.8, hill)
	check(hill.get("gain", Vector3.ONE).z < 0.3, "behind a hill the high notes are %.3f of themselves" % hill.get("gain", Vector3.ONE).z)
	ts.amount = 0.0
	var plain_hill := await hear(tones(), Vector3(0, -5, -19), 0.8)
	node(false)
	var open_hill := await hear(tones(), Vector3(0, -5, -19), 0.8)
	check(off or absf(note(plain_hill, 8000) - note(open_hill, 8000)) < 0.3, "amount 0: nothing muffled (%.2f dB)" % (note(plain_hill, 8000) - note(open_hill, 8000)))

	# 7. Costs: a town of 400 boxes and 120 spheres (over 50,000 triangles), in meshes.
	var town := Node3D.new()
	root.add_child(town)
	for i in 520:
		var m := MeshInstance3D.new()
		m.mesh = BoxMesh.new() if i < 400 else SphereMesh.new()
		if i < 400: m.mesh.size = Vector3(4, 6 + i % 5, 4)
		else:
			m.mesh.radial_segments = 24
			m.mesh.rings = 10
		m.position = Vector3(i % 23 * 10 - 110, 1, i / 23 * 10 - 110)
		town.add_child(m)
	cam.position = Vector3(5, 2, 5)
	for at_most in [[1, 32], [32, 32], [200, 32], [200, 512]]:
		var n: int = at_most[0]
		var ms := []
		var told := {}
		for on in [false, true]:
			node(on)
			ts.synchronous = false
			ts.echo = true
			ts.max_sounds = at_most[1]
			var ps := []
			for i in n:
				var p := player(tones(), Vector3(fmod(i * 37.3, 200.0) - 100, 2, fmod(i * 91.7, 200.0) - 100), -40)
				p.play()
				ps.append(p)
			await frames(40)
			while ts.is_rebuilding() and ts.enabled: await process_frame
			await frames(20)
			var t0us := Time.get_ticks_usec()
			var started := 0
			var main := 0.0; var trace := 0.0
			for i in 120:
				await physics_frame
				if i < 60 and on and not off: started = ts.get_costs()["sounds"]
				main += ts.get_costs()["main_usec"]
				trace += ts.get_costs()["trace_ms"]
			ms.append((Time.get_ticks_usec() - t0us) / 120000.0)
			told = ts.get_costs()
			told["main"] = main / 120000.0
			told["trace"] = trace / 120.0
			told["started"] = started
			told["sounding"] = ps.filter(func(p): return p.playing).size()
			for p in ps: p.free()
			await frames(2)
		print("cost %d sounds, the loudest %d traced: a trace %.2f ms (10 a second, off the main thread), the main thread %.3f ms a frame; frame %.2f ms off, %.2f on; %d triangles, %s" % [n, told.get("traced", 0), told["trace"], told["main"], ms[0], ms[1], told["triangles"], "hardware rays" if told["hardware"] else "processor"])
		check(told["sounding"] == n and told["sounds"] == n, "%d sounds: all sounding, %d of them known" % [n, told["sounds"]])
		if not off: check(told["traced"] == mini(n, at_most[1]), "%d sounds: the loudest %d traced of at most %d" % [n, told["traced"], at_most[1]])
		if not off:
			check(told["main"] < 1.0 and told["traces"] > 5, "%d sounds: the main thread pays under 1 ms, %d traces made" % [n, told["traces"]])
			check(told["hardware"] != cpu, "%d sounds: traced by %s" % [n, "the processor" if cpu else "the device's rays"])
	# The scene looked at again, a little each frame.
	if not off:
		node(true)
		ts.synchronous = false
		var one_player := player(tones(), Vector3(9, 2, 9), -40)
		one_player.play()
		var slowest := 0.0
		# A town of its own, as files have them: some meshes compressed, one big, and many of one.
		var other := Node3D.new()
		root.add_child(other)
		var sphere := SphereMesh.new()
		for i in 60:
			var made := ArrayMesh.new()
			sphere.radius = 0.5 + i * 0.01
			made.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, sphere.get_mesh_arrays(), [], {}, 0 if i % 2 == 0 else Mesh.ARRAY_FLAG_COMPRESS_ATTRIBUTES)
			var piece := MeshInstance3D.new()
			piece.mesh = made
			piece.position = Vector3(i * 3 - 90, 1, 140)
			other.add_child(piece)
		sphere.radial_segments = 400
		sphere.rings = 300
		var big := MeshInstance3D.new()
		big.mesh = ArrayMesh.new()
		big.mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, sphere.get_mesh_arrays())
		big.position = Vector3(0, 1, 160)
		other.add_child(big)
		var trees := MultiMeshInstance3D.new()
		trees.multimesh = MultiMesh.new()
		trees.multimesh.transform_format = MultiMesh.TRANSFORM_3D
		trees.multimesh.mesh = BoxMesh.new()
		trees.multimesh.instance_count = 500
		var rows := PackedFloat32Array()
		for i in 500:
			rows.append_array([1, 0, 0, i % 25 * 4, 0, 1, 0, 1, 0, 0, 1, 170 + i / 25 * 4])
		trees.multimesh.buffer = rows
		other.add_child(trees)
		await frames(10)
		var plain := await slowest_frame(30)
		# Switched off and on, everything is read for the first time; then it is only looked at again.
		for again in [false, true]:
			var began := Time.get_ticks_usec()
			if again:
				await frames(60)
				ts.get_costs()
				began = Time.get_ticks_usec()
				ts.rebuild()
			else:
				ts.enabled = false
				ts.get_costs()
				began = Time.get_ticks_usec()
				ts.enabled = true
			var switched := Time.get_ticks_usec() - began
			var spread := 0
			var longest := 0.0
			while (ts.is_rebuilding() or spread < 10) and spread < 1200:
				var t := Time.get_ticks_usec()
				spread += 1
				await process_frame
				longest = maxf(longest, (Time.get_ticks_usec() - t) / 1000.0)
			longest = maxf(longest, await slowest_frame(30))
			slowest = ts.get_costs()["main_usec_worst"]
			print("cost: %d meshes %s over %d frames, the slowest of them %.2f ms on the main thread (switching on %.2f ms; the longest frame %.2f ms, %.2f without)" % [town.get_child_count() + 62, "looked at again" if again else "read for the first time", spread, slowest / 1000.0, switched / 1000.0, longest, plain])
			check(slowest < 1500.0, "%s never takes 1.5 ms of a frame" % ("a rebuild" if again else "a first reading"))
			check(switched < 1500, "nor does switching on" if not again else "nor does asking for it")
		# What came back is what was sent: the same count of triangles as the arrays have, and the same sound.
		var expected := 0
		for m in town.get_children() + other.get_children():
			var each: Mesh = m.multimesh.mesh if m is MultiMeshInstance3D else m.mesh
			expected += each.get_faces().size() / 3 * (m.multimesh.instance_count if m is MultiMeshInstance3D else 1)
		for i in 60:
			if ts.get_costs()["triangles"] == expected: break
			await frames(2)
		check(ts.get_costs()["triangles"] == expected, "all of it is read: %d triangles of %d" % [ts.get_costs()["triangles"], expected])
		other.free()
		one_player.free()
	var tracer = ClassDB.instantiate("SoundTracer")
	tracer.add_preset("concrete")
	var faces := PackedVector3Array()
	for m in town.get_children():
		for v in m.mesh.get_faces(): faces.append(m.transform * v)
	tracer.set_hardware(not cpu)
	tracer.set_geometry(faces, PackedInt32Array())
	for n in [1, 32, 200]:
		var at := PackedVector3Array()
		for i in n: at.append(Vector3(fmod(i * 37.3, 200.0) - 100, 2, fmod(i * 91.7, 200.0) - 100))
		var took := []
		for i in 12: took.append(tracer.trace(cam.position, at)["ms"])
		took.sort()
		print("cost %d sounds: one trace after another, %.2f ms each (median of 12), structures %.1f ms once" % [n, took[6], tracer.trace(cam.position, at)["setup_ms"]])
	tracer.shutdown()
	town.free()

	if out_dir != "" and not off and not cpu:
		await examples()
	finish()

# Sounds for a person to hear, plain and traced.
func shots() -> AudioStreamWAV:
	var s := PackedFloat32Array()
	s.resize(RATE * 2)
	var r := RandomNumberGenerator.new()
	r.seed = 9
	var low := 0.0
	for k in 3:
		for i in RATE / 4:
			var t := float(i) / RATE
			low += (r.randf_range(-1, 1) - low) * 0.15
			s[k * RATE / 2 + i] += (r.randf_range(-1, 1) * exp(-t * 60) + low * 2.0 * exp(-t * 18)) * 0.7
	for i in RATE / 2:
		s[RATE * 3 / 2 + i] = 0.35 * sin(TAU * (440 if i < RATE / 4 else 660) * i / RATE) * (1.0 - fmod(float(i) / RATE, 0.25) * 4.0)
	return wav(s)

func examples() -> void:
	var scenes := {
		"1-open-air-60m": [PackedVector3Array(), Vector3(0, 1, 5), Vector3(0, 1, -55), "concrete"],
		"2-behind-wall": [barrier(), Vector3(0, 1, 5), Vector3(0, 1, -5), "concrete"],
		"3-doorway": [doorway(), Vector3(0, 0, 5), Vector3(-2, 0, -5), "concrete"],
		"4-small-room": [box(Vector3(-2.5, -1.5, -2), Vector3(2.5, 1.5, 2)), Vector3(-1, 0, 1), Vector3(1, 0, -1), "plaster"],
		"5-large-hall": [box(Vector3(-15, -6, -10), Vector3(15, 6, 10)), Vector3(-6, 0, 4), Vector3(7, 0, -4), "concrete"],
	}
	for name in scenes:
		var x: Array = scenes[name]
		cam.position = x[1]
		# As loud in each as the sound itself would be at 10 m, or the echo would drown the near ones.
		var d := cam.position.distance_to(x[2])
		var db := -20.0 + 20.0 * log(minf(d, 20.0)) / log(10.0)
		node(false)
		save(await hear(shots(), x[2], 4.0, {}, db), name + "-godot")
		node(true)
		ts.echo = true
		wall_of(x[0], x[3])
		save(await hear(shots(), x[2], 4.0, {}, db), name + "-traced")

func finish() -> void:
	print("SOUND_GATE %s: %d bad%s%s" % ["PASS" if bad == 0 else "FAIL", bad, ", traced sound off" if off else "", ", processor" if cpu else ""])
	quit(0 if bad == 0 else 1)
