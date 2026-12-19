extends Node
## What can be tested without a picture. Headless: ends with LOGIC_PASS or LOGIC_FAIL.
var faults := 0

func check(ok: bool, what: String) -> void:
	if not ok:
		faults += 1
		print("FAIL ", what)

func frames(n: int) -> void:
	for i in n:
		await get_tree().process_frame

func _ready() -> void:
	var cam := Camera3D.new()
	add_child(cam)
	cam.look_at_from_position(Vector3(0, 30, 40), Vector3.ZERO)
	var blasts := CommandBlasts.new()
	var shots := CommandShots.new()
	var trails := CommandTrails.new()
	var shields := CommandShields.new()
	var scars := CommandScars.new()
	var flames := CommandFlames.new()
	var haze := CommandHaze.new()
	var lights := CommandLights.new()
	var orbs := CommandOrbs.new()
	for n: Node in [blasts, shots, trails, shields, scars, flames, haze, lights, orbs]:
		add_child(n)
	# The next process_frame signal follows the first shared effects update.
	# Standalone starts on frame zero, while the preview driver loads later.
	var initial := flames.add(Vector3.ZERO, Vector3.LEFT)
	await frames(2)
	check(blasts.counts().flame == 1, "the first process frame draws effects")
	flames.remove(initial)
	await frames(2)
	check(blasts.counts().draws == 0, "unused, nothing is drawn")

	# text
	check(blasts.load_text("effect a\n flash size 2 color #ff0000 # a note\n sparks count 3..5") == "", "good text is taken")
	check("a" in blasts.names() and "explosion" in blasts.names(), "both the built-in effects and the new one are there")
	var wrong: String = blasts.load_text("flash size 2\neffect b\n flsh\n flash sise 2\n flash size two\n flash color red\n flash size")
	for part in ["line 1", "line 3: no 'flsh'", "line 4: no 'sise'", "line 5: 'two' is not a number", "line 6: 'red' is not a colour", "line 7: 'size' has no value"]:
		check(part in wrong, "says " + part)
	check(blasts.load_text("effect wild\n fire rate 999999999 count 99999999 life -1\n flash life 0") == "", "wild numbers are kept in bounds")
	blasts.stop(blasts.play("wild", Vector3.ZERO))

	# every built-in effect plays, shows something, and is over
	for n in blasts.names():
		blasts.clear_all()
		var id := blasts.play(n, Vector3.ZERO)
		var most := 0
		for i in 30:
			await frames(1)
			most = maxi(most, blasts.counts().sprite + blasts.counts().debris)
		check(most > 0 or n == "wild" or n == "b", n + " shows")
		blasts.stop(id)
	await frames(60 * 8)
	check(blasts.counts().sprite == 0 and blasts.counts().debris == 0 and blasts.counts().lights == 0, "all is over: %s" % blasts.counts())

	# the same seed gives the same, whatever came before
	var seen := []
	for i in 2:
		blasts.clear_all()
		blasts.play("explosion", Vector3.ZERO, Vector3.UP, 1.0, Color.WHITE, 7)
		var run := []
		for k in 40:
			await frames(1)
			run.append([blasts.counts().sprite, blasts.counts().debris])
		seen.append(run)
	check(seen[0] == seen[1], "a seed repeats")

	# things by number
	blasts.clear_all()
	var b := shots.bolt(Vector3.ZERO, Vector3(60, 0, 0), Color.RED, 0.1, 0.5)
	await frames(31)
	check(not shots.has(b), "a bolt ends with its life")
	var p := shots.plasma(Vector3.ZERO, Vector3(6, 0, 0))
	await frames(30)
	check(absf(shots.place(p).x - 3.0) < 0.15, "a shot flies by itself: %s" % shots.place(p))
	shots.move(p, Vector3(1, 2, 3), Vector3.ZERO)
	await frames(5)
	check(shots.place(p) == Vector3(1, 2, 3), "or is put where the game says")
	shots.remove(p)
	await frames(2)
	check(not shots.has(p), "removed")
	shots.move(p, Vector3.ZERO, Vector3.ZERO)
	shots.remove(p)
	var q := shots.bolt(Vector3.ZERO, Vector3.ZERO)
	check(q != p, "a number is not used twice")
	shots.remove(q)

	var s := shields.add(Vector3.ZERO, 3)
	shields.hit(s, Vector3(0, 3, 0))
	shields.hit(s, Vector3.ZERO)
	await frames(10)
	check(shields.counts().shield == 1, "a shield is drawn")
	shields.remove(s)
	await frames(60)
	check(shields.counts().shield == 0, "and folds away")

	var t := trails.add(Color.WHITE, 0.2, 0.5)
	for i in 30:
		trails.extend(t, Vector3(i * 0.5, 0, 0))
		await frames(1)
	check(trails.counts().trail > 5, "a trail is drawn")
	trails.finish(t)
	await frames(60)
	check(trails.counts().trail == 0, "and fades")

	for i in 100:
		scars.add(Vector3(i % 10, 0, i / 10), 0.5, Vector3.UP, 1.0)
	await frames(3)
	check(scars.counts().scar == 100, "100 marks")
	await frames(90)
	check(scars.counts().scar == 0, "that fade")
	scars.set_most(50)
	for i in 200:
		scars.add(Vector3(i % 10, 0, i / 10), 0.5, Vector3.UP, 1.0)
	await frames(3)
	check(scars.counts().scar == 50, "no more than asked for")
	await frames(90)

	lights.set_most(8)
	var lamps: PackedInt64Array = []
	for i in 100:
		lamps.append(lights.add(Vector3(i - 50, 1, 0)))
	await frames(3)
	check(lights.counts().lights == 8, "no more real lights than asked for")
	for l in lamps:
		lights.release(l, 0.1)
	await frames(20)
	check(lights.counts().lights == 0, "and they go out")

	var f := flames.add(Vector3.ZERO, Vector3.LEFT)
	var h := haze.add(Vector3.ZERO, 1.0)
	var o := orbs.add(Vector3.ZERO, 1.0)
	haze.pop(Vector3.ZERO, 2.0, 0.2)
	await frames(5)
	var c := orbs.counts()
	check(c.flame == 1 and c.haze == 2 and c.orb == 1, "flame, haze and orb are drawn")
	flames.remove(f)
	haze.remove(h)
	orbs.remove(o)
	await frames(20)
	check(orbs.counts().draws == 0, "at the end nothing is drawn: %s" % orbs.counts())

	# its own measure
	CommandWorld.set_metre(8.0)
	var far_shot := shots.bolt(Vector3(80, 8, 0), Vector3.ZERO)
	check(shots.place(far_shot).is_equal_approx(Vector3(80, 8, 0)), "places come back in the game's units")
	shots.remove(far_shot)
	await frames(3)

	# shown or not
	var make_all := func() -> void:
		blasts.play("burn", Vector3(0, 0, 0))
		shots.missile(Vector3(0, 8, 0), Vector3(40, 0, 0))
		shields.add(Vector3(0, 0, 0), 40)
		scars.add(Vector3(0, 0, 0), 2.0)
		flames.add(Vector3(0, 8, 0), Vector3.RIGHT)
		haze.add(Vector3(0, 8, 0), 2.0)
		lights.add(Vector3(0, 8, 0), Color.WHITE, 8, 3)
		orbs.add(Vector3(0, 8, 0))
	make_all.call()
	await frames(30)
	var all: Dictionary = orbs.counts()
	check(all.draws >= 7 and all.lights > 0, "all are shown: %s" % all)
	for k in [[shields, "shield"], [scars, "scar"], [orbs, "orb"], [haze, "haze"], [lights, "lights"], [trails, "trail"]]:
		k[0].enabled = false
		await frames(2)
		check(orbs.counts()[k[1]] == 0 and not k[0].enabled, "%s hidden" % k[1])
		k[0].enabled = true
		await frames(2)
		check(orbs.counts()[k[1]] > 0, "%s shown again" % k[1])
	blasts.enabled = false
	await frames(2)
	check(orbs.counts().sprite == 0, "blasts hidden")
	blasts.enabled = true
	shots.all_enabled = false
	await frames(2)
	check(orbs.counts().draws == 0 and orbs.counts().lights == 0, "all hidden: %s" % orbs.counts())
	orbs.all_enabled = true
	await frames(10)
	check(orbs.counts().draws >= 7, "all shown again")
	CommandWorld.set_metre(1.0)
	await frames(3)
	check(orbs.counts().draws == 0, "a new measure starts afresh")

	# weather
	var weather := CommandWeather.new()
	add_child(weather)
	await frames(2)
	check(weather.counts().draws == 0, "no weather, nothing is drawn")
	check("storm" in weather.names(), "the built-in weathers are there")
	check(weather.load_text("weather mine\n rain amount 0.5\n wind speed 8 way 90\n ground wet 1") == "", "a right weather has no faults")
	check("line 2" in weather.load_text("weather bad\n rain wetness 3"), "a wrong weather says which line")
	var hits := []
	weather.struck.connect(func(at: Vector3) -> void: hits.append(at))
	weather.turn("mine", 0.5)
	await frames(10)
	var half: Dictionary = weather.state()
	check(half.rain > 0.0 and half.rain < 0.5, "it comes bit by bit: %s" % half)
	await frames(40)
	check(is_equal_approx(weather.state().rain, 0.5) and weather.counts().draws == 2, "it rains and the ground is wet")
	var leaf := CommandPlantMaterial.new()
	await frames(2)
	check(leaf.get_shader_parameter("wind_strength") > 0.2 and leaf.get_shader_parameter("wind_way").y > 0.9, "plants go by the same wind, unasked")
	check(weather.wind().z > 5.0 and absf(weather.wind().x) < 1.0, "the wind blows the way asked: %s" % weather.wind())
	weather.strike(Vector3(1, 0, 2))
	await frames(3)
	check(hits == [Vector3(1, 0, 2)] and weather.state().flash > 0.0, "lightning tells where and flashes")
	weather.end(0.2)
	await frames(160)
	check(not weather.state().on and weather.wind() == Vector3.ZERO and not weather.counts().fall and not weather.counts().ground, "it ends, and takes all of it along")
	weather.queue_free()

	# not a number, and nothing there
	trails.extend(99999999, Vector3.ZERO)
	shields.set_strength(-1, 0.5)
	for n: Node in [blasts, shots, trails, shields, scars, flames, haze, lights, orbs]:
		n.queue_free()
	await frames(2)
	print("LOGIC_PASS" if faults == 0 else "LOGIC_FAIL %d" % faults)
	get_tree().quit(1 if faults else 0)
