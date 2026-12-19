extends Node
## Runs the examples one after another. After --:
##   test        each must change the picture, must draw the same twice, and must be gone when it is taken away
##   test blind  the same with the effects left out: every one must fail (the test of the test)
##   bench       frame times with 0, 1, 100 and 1000 copies
##   out=FOLDER  where the pictures go; only=NAME,NAME
const ALL := { # the frame to look at, and how much of the picture must change at least
	"shield": [40, 0.04], "weapons": [26, 0.03], "trails": [80, 0.004], "explosion": [14, 0.02], "combat": [87, 0.01], "scars": [60, 0.01],
	"flames": [40, 0.008], "haze": [24, 0.008], "lights": [30, 0.02], "orbs": [40, 0.02], "battle": [150, 0.06],
	"weather": [80, 0.2], "snow": [80, 0.2], "wind": [100, 0.01], "strategy": [58, 0.01],
}
var out := ""
var faults := 0
var passes := 0 # counted, so that one that stops halfway is no pass

func _ready() -> void:
	var args := OS.get_cmdline_user_args()
	var names := ALL.keys()
	for a in args:
		if a.begins_with("out="):
			out = a.substr(4)
		if a.begins_with("only="):
			names = Array(a.substr(5).split(","))
	await get_tree().process_frame
	for n: String in names:
		if "bench" in args:
			await bench(n)
		else:
			await test(n, "blind" in args)
	if not "bench" in args:
		print("EFFECTS_PASS %d" % passes if passes == names.size() else "EFFECTS_FAIL %d of %d" % [names.size() - passes, names.size()])
	get_tree().quit(0 if "bench" in args or passes == names.size() else 1)

func open(n: String, ask: Dictionary) -> Node3D:
	var e: Node3D = load("res://examples/%s.tscn" % n).instantiate()
	e.preset = ask
	add_child(e)
	return e

func shot(n: String, ask: Dictionary, at: int) -> Image:
	var e := open(n, ask)
	while e.tick < at:
		await get_tree().process_frame
	var i: Image = e.picture()
	i.convert(Image.FORMAT_RGB8)
	e.queue_free()
	await get_tree().process_frame
	await get_tree().process_frame
	return i

func test(n: String, blind: bool) -> void:
	var at: int = ALL[n][0]
	var bare: Image = await shot(n, {off = "1"}, at)
	var with: Image = await shot(n, {off = "1"} if blind else {}, at)
	var again: Image = await shot(n, {}, at)
	if out:
		bare.save_png("%s/%s-off.png" % [out, n])
		with.save_png("%s/%s-on.png" % [out, n])
		var far: Image = await shot(n, {far = "1"}, at)
		far.save_png("%s/%s-far.png" % [out, n])
	var changed := difference(bare, with, 20)
	var twice := difference(with, again, 12)
	var wrong := ""
	if changed < ALL[n][1]:
		wrong += " only %.4f of the picture changed, not %.3f" % [changed, ALL[n][1]]
	if twice > 0.0015:
		wrong += " not the same twice: %.4f" % twice
	var more := look(n, bare, with)
	if n == "strategy": # the same in a world of another measure, and not there at all when it is hidden
		var eight: Image = await shot(n, {off = "1"} if blind else {unit = "8"}, at)
		var measure := difference(with, eight, 20)
		if measure > 0.004 or (blind and measure < 0.004):
			more += " not the same at 8 units to a metre: %.4f" % measure
		var hidden: Image = await shot(n, {hide = "1"}, at)
		if difference(bare, hidden, 8) > 0.0:
			more += " hidden, it is still seen"
	if n == "weather": # wet ground, before lightning lights it
		var dry: Image = await shot(n, {off = "1"}, 70)
		var wet: Image = await shot(n, {off = "1"} if blind else {}, 70)
		if darker(dry, wet, Rect2(0.0, 0.7, 0.4, 0.3)) < 0.2:
			more += " wet ground is not darker"
		if darker(with, wet, Rect2(0.0, 0.7, 0.4, 0.3)) < 0.2:
			more += " lightning does not light the ground"
	wrong += more
	faults += int(wrong != "")
	passes += int(wrong == "")
	print("%s %s changed=%.4f twice=%.5f%s" % ["FAIL" if wrong else "PASS", n, changed, twice, wrong])

## how much of two pictures differs by more than so many of 255 steps
func difference(a: Image, b: Image, steps: int) -> float:
	var p := a.get_data()
	var q := b.get_data()
	var n := 0
	for i in range(0, p.size(), 3):
		if absi(p[i] - q[i]) > steps or absi(p[i + 1] - q[i + 1]) > steps or absi(p[i + 2] - q[i + 2]) > steps:
			n += 1
	return float(n) / (p.size() / 3)

## the mean change of red, green, blue where the picture changed, in a part of it
func change(a: Image, b: Image, part: Rect2) -> Vector3:
	var size := Vector2(a.get_size())
	var r := Rect2i(part.position * size, part.size * size)
	var sum := Vector3.ZERO
	var n := 0
	for y in range(r.position.y, r.end.y, 2):
		for x in range(r.position.x, r.end.x, 2):
			var c := b.get_pixel(x, y) - a.get_pixel(x, y)
			if absf(c.r) + absf(c.g) + absf(c.b) > 0.08:
				sum += Vector3(c.r, c.g, c.b)
				n += 1
	return sum / maxi(n, 1)

## how much of a part of it got darker
func darker(a: Image, b: Image, part: Rect2) -> float:
	var size := Vector2(a.get_size())
	var r := Rect2i(part.position * size, part.size * size)
	var n := 0
	for y in range(r.position.y, r.end.y):
		for x in range(r.position.x, r.end.x):
			n += int(b.get_pixel(x, y).get_luminance() < a.get_pixel(x, y).get_luminance() - 0.012)
	return float(n) / r.get_area()

## what is particular to each
func look(n: String, bare: Image, with: Image) -> String:
	var left := change(bare, with, Rect2(0, 0, 0.5, 1))
	var right := change(bare, with, Rect2(0.5, 0, 0.5, 1))
	match n:
		"shield":
			if left.z <= left.x:
				return " the strong one is not blue"
			if right.x <= right.z:
				return " the weak one is not red"
		"scars":
			var plain := change(bare, with, Rect2(0.62, 0.2, 0.2, 0.5))
			if plain.x >= 0:
				return " the mark on the slope is not dark"
		"lights":
			if left.x + left.y + left.z <= 0 or right.x + right.y + right.z <= 0:
				return " it got no brighter"
		"haze":
			var all := (left + right) * 0.5
			if absf(all.x + all.y + all.z) > 0.45:
				return " bent air should not be brighter or darker"
		"weather":
			if change(bare, with, Rect2(0.55, 0.0, 0.2, 0.3)).z <= 0.1:
				return " no lightning"
		"snow":
			var earth := change(bare, with, Rect2(0.0, 0.6, 1.0, 0.4))
			if earth.x + earth.y + earth.z <= 0.3:
				return " the ground is not white"
		"explosion", "weapons", "orbs", "flames":
			if left.x + left.y + left.z + right.x + right.y + right.z <= 0.1:
				return " it does not glow"
	return ""

func bench(n: String) -> void:
	var view := get_viewport().get_viewport_rid()
	RenderingServer.viewport_set_measure_render_time(view, true)
	var line := "BENCH %-9s" % n
	for copies: int in [0, 1, 100, 1000]:
		if n == "battle" and copies > 1:
			continue
		var ask := {copies = str(maxi(copies, 1))}
		if copies == 0:
			ask.off = "1"
		var e := open(n, ask)
		var gpu: PackedFloat64Array = []
		var draw: PackedFloat64Array = []
		var own: PackedFloat64Array = []
		var most := 0
		while e.tick < 130:
			await get_tree().process_frame
			var from := Time.get_ticks_usec()
			RenderingServer.force_draw(false)
			if e.tick > 40:
				draw.append((Time.get_ticks_usec() - from) / 1000.0)
				gpu.append(RenderingServer.viewport_get_measured_render_time_gpu(view))
				var c: Dictionary = e.counts()
				own.append(c.get("cpu_ms", 0.0))
				most = maxi(most, c.get("sprite", 0) + c.get("trail", 0))
		for a in [gpu, draw, own]:
			a.sort()
		line += " | x%d gpu %.2f (worst %.2f) cpu %.2f effects %.2f pieces %d" % [copies, gpu[gpu.size() / 2], gpu[-1], draw[draw.size() / 2], own[own.size() / 2], most]
		e.queue_free()
		await get_tree().process_frame
		await get_tree().process_frame
	print(line)
