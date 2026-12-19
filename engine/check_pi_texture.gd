extends SceneTree
## Run --headless --script before allowing a new Pi kit to open a window.
## The Pi can sample ASTC LDR but Godot may also request an HDR fallback.
func _initialize() -> void:
	var bytes := PackedByteArray()
	# One opaque white, constant-colour ASTC block, repeated across the battle atlas dimensions.
	var block := PackedByteArray([252, 253, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255])
	for level in 11:
		var width := maxi(1, 1024 >> level)
		var height := maxi(1, 512 >> level)
		for i in ceili(width / 4.0) * ceili(height / 4.0):
			bytes.append_array(block)
	var image := Image.create_from_data(1024, 512, true, Image.FORMAT_ASTC_4x4_HDR, bytes)
	var error := image.decompress()
	var version := Engine.get_version_info()
	print("PI_CODEC engine=", version.hash, " studio=", ClassDB.class_exists("CommandBattle"),
			" compressed=", bytes.size(), " decompress=", error)
	if error != OK or image.is_compressed():
		push_error("Missing ASTC decoder. Rebuild the Pi kit with module_astcenc_enabled=yes.")
		quit(2)
		return
	image.convert(Image.FORMAT_RGBAH)
	if image.get_data_size() != 5592408 or image.get_mipmap_count() != 10 or image.get_pixel(0, 0) != Color.WHITE:
		push_error("Incorrect ASTC fallback pixels or mip chain")
		quit(3)
		return
	print("PI_CODEC_PASS RGBAHalf bytes=", image.get_data_size())
	quit()
