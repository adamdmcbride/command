## Makes people.bin of O3DE's recordings (THIRD_PARTY.md): godot --headless --path FOLDER_OF_FBX_FILES --script make.gd
extends SceneTree

const RATE := 20.0
## From when, till when (0: 2 seconds from its end), and how slow its steps may be, in metres a second: slower than that, one walks.
const TAKE := {"Walk1": [2, 0, 0], "WalkStopTurn1": [2, 0, 0], "Jog1": [2, 0, 2.0], "Run1": [2, 0, 2.0], "RunPivotTurn1": [2, 0, 2.0], "TurnOnSpot1": [2, 32, 0]}
const NAMES := {"root": "root", "C_pelvis": "hips", "C_spine_01": "spine", "C_spine_02": "spine1", "C_spine_03": "spine2", "C_spine_04": "chest",
	"C_neck_01": "neck", "C_neck_02": "nape", "C_head": "head", "clavicle": "shoulder", "arm": "upper_arm", "elbow": "forearm", "wrist": "hand",
	"leg": "thigh", "knee": "shin", "foot": "foot"}

func ours(bone: String) -> String:
	bone = bone.trim_suffix("_JNT")
	if bone in NAMES:
		return NAMES[bone]
	return NAMES[bone.substr(2)] + "." + bone[0] if bone.substr(2) in NAMES else ""

func short(out: StreamPeerBuffer, x: float) -> void:
	out.put_16(clampi(roundi(x), -32767, 32767))

func _init() -> void:
	var out := StreamPeerBuffer.new()
	var kept: Array[int] = []
	for file: String in TAKE:
		var d := FBXDocument.new()
		var s := FBXState.new()
		d.append_from_file("res://" + file + ".fbx", s)
		var n := d.generate_scene(s, 60.0)
		var bones: Skeleton3D = n.find_children("*", "Skeleton3D", true, false)[0]
		var player: AnimationPlayer = n.find_children("*", "AnimationPlayer", true, false)[0]
		var motion := player.get_animation(player.get_animation_list()[-1])
		if kept.is_empty():
			for b in bones.get_bone_count():
				if ours(bones.get_bone_name(b)):
					kept.append(b)
			out.put_u8(kept.size())
			for b in kept:
				var up := bones.get_bone_parent(b)
				while up >= 0 and up not in kept:
					up = bones.get_bone_parent(up)
				var rest := (bones.get_bone_global_rest(up).affine_inverse() if up >= 0 else Transform3D()) * bones.get_bone_global_rest(b)
				var title := ours(bones.get_bone_name(b))
				out.put_u8(title.length())
				out.put_data(title.to_ascii_buffer())
				out.put_8(kept.find(up))
				var q := rest.basis.get_rotation_quaternion()
				for x: float in [rest.origin.x, rest.origin.y, rest.origin.z, q.x, q.y, q.z, q.w]:
					out.put_float(x)
			out.put_u8(TAKE.size())
		var till: float = TAKE[file][1] if TAKE[file][1] else motion.length - 2.0
		var frames := int((till - TAKE[file][0]) * RATE)
		out.put_u16(frames)
		short(out, TAKE[file][2] * 1000)
		for f in frames:
			var t: float = TAKE[file][0] + f / RATE
			for i in kept.size():
				var path := "Skeleton3D:" + bones.get_bone_name(kept[i])
				var turn := motion.find_track(path, Animation.TYPE_ROTATION_3D)
				var q := motion.rotation_track_interpolate(turn, t) if turn >= 0 else bones.get_bone_rest(kept[i]).basis.get_rotation_quaternion()
				if q.w < 0:
					q = -q
				if i < 2: # the root and the hips go places
					var p := motion.position_track_interpolate(motion.find_track(path, Animation.TYPE_POSITION_3D), t)
					for x in [p.x, p.y, p.z]:
						short(out, x * 1000)
				for x in [q.x, q.y, q.z]:
					short(out, x * 32767)
		print(file, " ", frames)
		n.free()
	FileAccess.open("res://people.bin", FileAccess.WRITE).store_buffer(out.data_array)
	print(kept.size(), " bones, ", out.get_size(), " bytes")
	quit()
