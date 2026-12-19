class_name CommandStyle
extends CanvasLayer
# An art style over a whole game. It works on the finished picture, so it fits whatever is in it; the HUD (2D, and layers from 0 up) stays as it is.

const STYLES: PackedStringArray = ["", "toon", "comic", "painting", "sketch", "pixel", "noir", "film", "retro"]
const LINES := {"toon": 0.85, "comic": 1.0, "sketch": 0.8}

@export var style := "":
	set(value):
		if not STYLES.has(value):
			push_error("no style \"%s\": %s" % [value, ", ".join(STYLES.slice(1))])
			return
		style = value
		_choose()
## 0 to 1: how much of it.
@export var strength := 1.0:
	set(value):
		strength = clampf(value, 0.0, 1.0)
		_choose()

var _picture := ColorRect.new()
var _edges := MeshInstance3D.new()


## A weak GPU (the project setting command/shaders/lite, which `ces build pi` sets) draws no style: every one of them reads the finished
## picture (and the lines the depth beside it), which on a tile GPU ends the tile pass and reads the whole screen back, 64 times a pixel
## for "painting". The game goes on as if no style were set; `lite` tells a game that it may offer one.
static func lite() -> bool:
	return bool(ProjectSettings.get_setting("command/shaders/lite", false))


func _init(which: String = "") -> void:
	layer = -100
	if lite():
		style = which
		return
	_picture.set_anchors_preset(Control.PRESET_FULL_RECT)
	_picture.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_picture.material = _drawn("CommandStyle_picture")
	add_child(_picture)
	var all := QuadMesh.new()
	all.size = Vector2(2, 2)
	_edges.mesh = all
	_edges.extra_cull_margin = 16384
	_edges.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_edges.material_override = _drawn("CommandStyle_edges")
	_edges.material_override.render_priority = -128 # under smoke and water
	add_child(_edges)
	style = which


# The shaders are the files beside this script (a part's shaders are placed with it).
func _drawn(file: String) -> ShaderMaterial:
	var made := ShaderMaterial.new()
	made.shader = load(get_script().resource_path.get_base_dir().path_join(file + ".gdshader"))
	return made


func _choose() -> void:
	if lite():
		visible = false
		set_process(false)
		return
	visible = style != "" and strength > 0.0
	_picture.material.set_shader_parameter("style", STYLES.find(style))
	_picture.material.set_shader_parameter("strength", strength)
	_edges.visible = visible and LINES.has(style)
	_edges.material_override.set_shader_parameter("ink", LINES.get(style, 0.0) * strength)


func _process(_delta: float) -> void:
	if not visible:
		return
	# as large on any screen as it is 1080 pixels high
	var size := get_viewport().get_visible_rect().size
	var real := Vector2(get_window().size)
	_picture.material.set_shader_parameter("unit", maxf(real.y / 1080.0, 0.75))
	_edges.material_override.set_shader_parameter("size", real * get_window().scaling_3d_scale)
	_picture.size = size
