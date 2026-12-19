extends SceneTree
# Frame times, each scene alone, vsync off: engine --path . --disable-vsync --script res://tests/bench.gd

const Shapes := preload("res://examples/shapes.gd")


func _initialize() -> void:
	if RenderingServer.get_rendering_device() != null:
		print("WORLD_METHOD ", RenderingServer.get_current_rendering_method(), " ", RenderingServer.get_current_rendering_driver_name().to_lower())
	run.call_deferred()


func wait(n: int) -> void:
	for i in n:
		await process_frame


# [frame ms, worst-in-20 ms, gpu ms]
func time() -> Array:
	var rid := root.get_viewport_rid()
	RenderingServer.viewport_set_measure_render_time(rid, true)
	await wait(90)
	var each := PackedFloat32Array()
	var gpus := PackedFloat32Array()
	var last := Time.get_ticks_usec()
	for i in 240:
		await process_frame
		RenderingServer.force_draw() # even if another window covers this one; then only the gpu time counts
		var now := Time.get_ticks_usec()
		each.append((now - last) / 1000.0)
		last = now
		gpus.append(RenderingServer.viewport_get_measured_render_time_gpu(rid))
	var sum := 0.0
	for e in each:
		sum += e
	each.sort()
	gpus.sort()
	return [sum / each.size(), each[int(each.size() * 0.95)], gpus[120]]


func say(what: String, extra := "") -> void:
	var t: Array = await time()
	print("TIME %-44s frame %6.2f ms  (19 in 20 under %6.2f)  gpu %5.2f ms  draws %4d  %s" % [what, t[0], t[1], t[2],
			RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME), extra])


func run() -> void:
	print("NOTE %s, %s, %s" % [RenderingServer.get_video_adapter_name(), root.size, ProjectSettings.get_setting("rendering/anti_aliasing/quality/msaa_3d")])
	await wait(30)
	var s: Node = load("res://examples/crowd.tscn").instantiate()
	root.add_child(s)
	var c: CommandCrowd = s.crowd
	c.hide()
	await say("crowd scene with no crowd")
	c.show()
	for n in [100, 1000, 5000]:
		s.fill(n)
		var wide := sqrt(n) * 6.0
		s.look(Vector3(0, wide * 0.55 + 8, wide * 0.75 + 10), Vector3(0, 0, wide * 0.08))
		await say("%d copies, recorded walk" % n)
		s.pose(true)
		for id in s.ids:
			c.set_moving(id, -c.get_place(id).basis.z * 0.6, 0.15)
		print("NOTE %s" % c.get_cost())
		await say("%d copies, all posed by hand and moving" % n)
		print("NOTE %s" % c.get_cost())
	var rows := PackedFloat32Array()
	for n in [1000, 5000]:
		s.fill(n)
		for id in s.ids:
			c.release_parts(id)
		var lists := [[s.walker, PackedInt32Array(s.walkers)], [s.tank, PackedInt32Array(s.tanks)]]
		var all := []
		for l in lists:
			rows = PackedFloat32Array()
			for i in l[1].size() * c.get_parts(l[0]).size():
				rows.append_array([1, 0, 0, 0, 0, 1, 0, 0.1, 0, 0, 1, 0])
			all.append(rows)
		var spent := 0
		for turn in 60:
			var began := Time.get_ticks_usec()
			for l in 2:
				c.set_poses(lists[l][1], all[l])
			spent += Time.get_ticks_usec() - began
			await process_frame
		print("TIME set_poses, every part of %d copies: %.2f ms a call; then drawing costs %s" % [n, spent / 60000.0, c.get_cost()])
	s.queue_free()
	await wait(5)
	for e in [["ground", "ground", 0], ["ground", "ground", 1], ["plants", "", 0], ["ground", "ground", 6], ["icons", "icons", 0], ["fog", "fog", 0]]:
		s = load("res://examples/%s.tscn" % e[0]).instantiate()
		root.add_child(s)
		await wait(5)
		if s.checks().size() > 0:
			var view: Array = s.checks()[e[2]]
			s.look(view[1], view[2])
		if e[0] == "plants":
			for turn in 3: # back and forth, as the two are close
				s.wind(0.0)
				await say("plants, no wind")
				s.wind(0.8)
				await say("plants, wind")
		else:
			var node: Node3D = s.get(e[1])
			if e[2] == 6:
				for turn in 2:
					s.picture(0)
					await say("ground, no picture")
					s.picture(2)
					while s.busy():
						await process_frame
					await say("ground, painted picture")
				s.picture(0)
				for turn in 3:
					s.water(false)
					await say("ground, no water")
					s.water(true)
					await say("ground, water over half the picture")
				s.queue_free()
				await wait(5)
				continue
			if e[0] == "fog":
				for turn in 3:
					s.show_smoke(1)
					await say("fog, smoke over it")
					s.show_smoke(2)
					await say("fog, smoke covered by it")
				s.show_smoke(0)
				node.hide()
				await say("fog scene without")
				node.show()
				await say("fog scene with")
			node.hide()
			await say("%s scene without" % e[0])
			node.show()
			await say("%s scene with" % e[0])
			if e[0] == "ground":
				print("NOTE %s" % s.ground.get_cost())
		s.queue_free()
		await wait(5)
	print("BENCH_PASS")
	quit()
