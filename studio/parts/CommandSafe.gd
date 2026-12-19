class_name CommandSafe
extends MarginContainer
## The part of a phone's or a television's screen that nothing covers: no notch, round corner or bar.


func _ready() -> void:
	mouse_filter = MOUSE_FILTER_IGNORE
	set_anchors_and_offsets_preset(PRESET_FULL_RECT)
	get_viewport().size_changed.connect(_fit)
	_fit()


func _fit() -> void:
	if not OS.has_feature("mobile"):
		return
	var all := Vector2(DisplayServer.window_get_size())
	var safe := Rect2(DisplayServer.get_display_safe_area())
	var to := get_viewport_rect().size / all
	add_theme_constant_override("margin_left", int(safe.position.x * to.x))
	add_theme_constant_override("margin_top", int(safe.position.y * to.y))
	add_theme_constant_override("margin_right", int((all.x - safe.end.x) * to.x))
	add_theme_constant_override("margin_bottom", int((all.y - safe.end.y) * to.y))
