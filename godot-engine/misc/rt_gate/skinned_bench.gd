extends SceneTree
## What traced skinned characters cost (R-0478): `godot --path misc/rt_gate -s skinned_bench.gd -- [count=1000] [triangles=4000]`.
## Four ways in turn, five rounds: still (posed once, traced), traced (posed each frame, refit), maps (the sun traced,
## the characters in the shadow maps), cascades (nothing traced). Medians of a frame's GPU and drawing (CPU) ms.

const SUN := "rendering/lights_and_shadows/directional_shadow/"
const WAYS := ["none", "still", "traced", "maps", "cascades"]

var people: Array[Skeleton3D] = []
var skins: Array[MeshInstance3D] = []


func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	RenderingServer.render_loop_enabled = false
	var count := 100
	var triangles := 4000
	for a in OS.get_cmdline_user_args():
		if a.begins_with("count="):
			count = int(a.substr(6))
		elif a.begins_with("triangles="):
			triangles = int(a.substr(10))
	var world := Node3D.new()
	root.add_child(world)
	root.size = Vector2i(2560, 1440)
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(6000, 6000)
	ground.mesh = plane
	world.add_child(ground)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-35, 30, 0)
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 3000
	world.add_child(sun)
	var mesh := _mesh(triangles)
	var wide := int(ceil(sqrt(count)))
	for k in count:
		var bones := Skeleton3D.new()
		for b in 20:
			bones.add_bone("b%d" % b)
			if b > 0:
				bones.set_bone_parent(b, b - 1)
			bones.set_bone_rest(b, Transform3D(Basis(), Vector3(0, 0 if b == 0 else 3, 0)))
		bones.reset_bone_poses()
		var skin := MeshInstance3D.new()
		skin.mesh = mesh
		bones.add_child(skin)
		bones.position = Vector3((k % wide - wide * 0.5) * 34.0, 0, (k / wide - wide * 0.5) * 34.0)
		world.add_child(bones)
		skin.skeleton = NodePath("..")
		skin.skin = bones.create_skin_from_rest_transforms()
		people.append(bones)
		skins.append(skin)
	var eye := Camera3D.new()
	eye.far = 6000
	world.add_child(eye)
	var far := wide * 34.0
	eye.look_at_from_position(Vector3(0, far * 0.9 + 60, far * 1.0 + 80), Vector3.ZERO)
	eye.make_current()
	var rid := root.get_viewport_rid()
	RenderingServer.viewport_set_measure_render_time(rid, true)
	var gpu := {}
	var cpu := {}
	var frame := 0
	for way in WAYS:
		gpu[way] = []
		cpu[way] = []
	for round in 6:
		for way in WAYS:
			ProjectSettings.set_setting(SUN + "ray_traced", way != "cascades")
			ProjectSettings.set_setting(SUN + "ray_traced_skinned_triangles", 0 if way == "maps" else 1000000000)
			for skin in skins:
				skin.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF if way == "none" else GeometryInstance3D.SHADOW_CASTING_SETTING_ON
			for i in 60:
				frame += 1
				if way != "still":
					var bend := Quaternion(Vector3.BACK, sin(frame * 0.05) * 0.06)
					for bones in people:
						for b in range(1, 20):
							bones.set_bone_pose_rotation(b, bend)
				await process_frame
				RenderingServer.force_draw(false)
				if round > 0 and i >= 20:
					gpu[way].append(RenderingServer.viewport_get_measured_render_time_gpu(rid))
					cpu[way].append(RenderingServer.viewport_get_measured_render_time_cpu(rid))
	for way in WAYS:
		gpu[way].sort()
		cpu[way].sort()
		print("SKINNED_BENCH count=%d triangles=%d way=%s gpu_ms=%.2f cpu_ms=%.2f" % [count, mesh.get_faces().size() / 3, way, gpu[way][gpu[way].size() / 2], cpu[way][cpu[way].size() / 2]])
	print("SKINNED_BENCH memory buffers_mb=%.0f" % (RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_BUFFER_MEM_USED) / 1048576.0))
	quit(0)


## A round pillar 60 high bent by twenty bones.
func _mesh(triangles: int) -> ArrayMesh:
	var sides := 16
	var rings := maxi(triangles / (sides * 2), 1)
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	for ring in rings + 1:
		for side in sides:
			var turn := side * TAU / sides
			var y := 60.0 * ring / rings
			var bone := clampi(int(y / 3.0), 0, 18)
			tool.set_bones(PackedInt32Array([bone, bone + 1, 0, 0]))
			tool.set_weights(PackedFloat32Array([0.5, 0.5, 0.0, 0.0]))
			tool.set_normal(Vector3(cos(turn), 0, sin(turn)))
			tool.add_vertex(Vector3(cos(turn) * 7.0, y, sin(turn) * 7.0))
	for ring in rings:
		for side in sides:
			var a := ring * sides + side
			var b := ring * sides + (side + 1) % sides
			for k in [a, b, b + sides, a, b + sides, a + sides]:
				tool.add_index(k)
	return tool.commit()
