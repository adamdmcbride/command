extends SceneTree
# Puts pictures on one sheet: engine --headless --path . --script res://tests/sheet.gd -- OUT.jpg COLUMNS WIDTH A.png B.png ...

func _initialize() -> void:
	var a := OS.get_cmdline_user_args()
	var across := int(a[1])
	var w := int(a[2])
	var h := w * 9 / 16
	var files := a.slice(3)
	var sheet := Image.create(across * (w + 4), ceili(files.size() / float(across)) * (h + 4), false, Image.FORMAT_RGB8)
	for i in files.size():
		var p := Image.load_from_file(files[i])
		p.convert(Image.FORMAT_RGB8)
		p.resize(w, h, Image.INTERPOLATE_LANCZOS)
		sheet.blit_rect(p, Rect2i(0, 0, w, h), Vector2i(i % across * (w + 4), i / across * (h + 4)))
	quit(0 if sheet.save_jpg(a[0], 0.9) == OK else 1)
