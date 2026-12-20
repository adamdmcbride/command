extends Node2D
# Every frame, labels at one new font size write new glyphs into the same atlas, one after another, while the drawing
# thread reads the uploads queued before them. Before the fix the drawing thread can read pixels the next glyph frees.
# Same seed, same text: run.sh judges by exit code and by AddressSanitizer's report.

const FRAMES := 1200
const LABELS := 48
const CHARS := 24
var _rng := RandomNumberGenerator.new()
var _codes: PackedInt32Array = []
var _font: FontFile
var _frame := 0

func _ready() -> void:
	_rng.seed = 122206
	for c in range(0x4e00, 0x9fa6): # CJK: thousands of glyphs, so most are new
		_codes.append(c)
	_new_font()

func _new_font() -> void:
	# A new font every 64 frames, so no glyph is ever cached
	# (Godot's own DroidSansFallback.woff2, passed by run.sh: the same glyphs on every machine)
	_font = FontFile.new()
	var path := OS.get_cmdline_user_args()[0]
	if _font.load_dynamic_font(path) != OK:
		print("GLYPH_RACE_NO_FONT ", path)
		get_tree().quit(2)

func _process(_delta: float) -> void:
	for child in get_children():
		child.queue_free()
	if _frame % 64 == 0:
		_new_font()
	var size := 10 + _frame % 64
	for i in LABELS:
		var text := ""
		for j in CHARS:
			text += String.chr(_codes[_rng.randi_range(0, _codes.size() - 1)])
		var label := Label.new()
		label.text = text
		label.add_theme_font_override("font", _font)
		label.add_theme_font_size_override("font_size", size)
		label.add_theme_constant_override("outline_size", (i % 3) * 2)
		label.position = Vector2((i % 4) * 160, (i / 4) * 30)
		add_child(label)
	_frame += 1
	if _frame % 200 == 0:
		print("GLYPH_RACE_FRAME ", _frame) # where a stopped run stopped
	if _frame == FRAMES:
		print("GLYPH_RACE_DONE frames=%d" % _frame)
		get_tree().quit(0)
