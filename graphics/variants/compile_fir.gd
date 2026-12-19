## Private Angel Crossing review input. Run against an empty staging project.
extends SceneTree

const TREE := "fir_tree_tall_6__tree_fir_tall_1"
const TOKEN := "ad0_fir_1_rgb_ad0_fir_2_alpha"
const MODEL := "features/ad0_fir/" + TREE + ".glb"
const SOURCE := "textures/" + TOKEN + ".ktx2"
const HASH := "90feca148e965028f9bfb1c6fb3b3dde4650e9d078bb4010fd9e9ffd3200545a"
const MODEL_HASH := "0da8b64905b0a629b7cbd67183e5a5dafc7f0b5ba4babf75ff7a35bdb9aaf25a"

func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	quit(0 if args.size() == 1 and compile_asset(args[0]) else 1)

func save(name: String, data: PackedByteArray) -> bool:
	var file := FileAccess.open("res://" + name, FileAccess.WRITE)
	return file != null and file.store_buffer(data)

func compile_asset(root_path: String) -> bool:
	var model := root_path.path_join(MODEL)
	var source := root_path.path_join(SOURCE)
	if FileAccess.get_sha256(model) != MODEL_HASH or FileAccess.get_sha256(source) != HASH:
		return false
	var data := FileAccess.get_file_as_bytes(source)
	var image := Image.new()
	if image.load_ktx_from_buffer(data) != OK or image.get_size() != Vector2i(1024,512) or image.get_mipmap_count() != 10:
		return false
	if not save("fir.glb", FileAccess.get_file_as_bytes(model)) or not save("fir.ktx2", data):
		return false
	# Retain the authored mip chain, including cutout alpha, from level two down.
	if image.is_compressed() and image.decompress() != OK:
		return false
	image.convert(Image.FORMAT_RGBA8)
	var mip := image.get_data().slice(image.get_mipmap_offset(2))
	if mip.size() != 174764 or not save("fir.rgba8", mip):
		return false
	var asset := {
		"asset_id": "angel_crossing_1_4/" + TREE, "review_only": true,
		"mesh": "res://fir.glb", "mesh_sha256": MODEL_HASH,
		"bounds_mesh_local": {"min":[-23.162700653,-24.114995956,-154.55619812], "max":[24.263616562,23.336269379,1.456524014]},
		"material": {"slot":"albedo_texture", "token":TOKEN, "srgb":true, "alpha_cutoff":0.42, "double_sided":true},
		"variants":[
			{"id":"fir.full", "path":"res://fir.ktx2", "sha256":HASH, "quality":1.0,
			"requires":["ktx2_uastc","rgba_block_4x4"], "width":1024, "height":512, "levels":11,
			"source_bytes":data.size(), "resident_bytes":699088, "fallback":"fir.base"},
			{"id":"fir.base", "path":"res://fir.rgba8", "sha256":FileAccess.get_sha256("res://fir.rgba8"),
			"quality":0.5, "requires":["rgba8"], "width":256, "height":128, "levels":9,
			"source_bytes":mip.size(), "resident_bytes":mip.size(), "fallback":""}
		]
	}
	return save("fir.json", JSON.stringify(asset, "\t").to_utf8_buffer())
