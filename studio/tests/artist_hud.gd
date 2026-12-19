extends SceneTree
# Run from a Studio project with CommandHud and CommandSafe installed.
var failed := false


func check(ok: bool, why: String) -> void:
	if not ok:
		failed = true
		push_error(why)


func _initialize() -> void:
	var hud := CommandHud.new()
	hud.put("score", "1")
	var row: Label = hud._rows["score"]
	check(not row.has_theme_color_override("font_color"), "legacy put inherits theme")
	var first := Color(0.25, 0.5, 1.0, 0.5)
	hud.put("score", "2", "top left", 22, first)
	check(row.get_theme_color("font_color") == first, "color and alpha")
	hud.put("score", "3", "top left", 22, Color.WHITE)
	check(row.get_theme_color("font_color") == Color.WHITE and row.has_theme_color_override("font_color"), "explicit white")
	hud.put("peer", "peer", "top left", 16, Color.RED)
	hud.put("score", "")
	check(not row.visible and row.get_parent().get_parent().visible, "hide only this row")
	hud.put("score", "4", "top left", 22)
	check(hud._rows["score"] == row and row.visible and not row.has_theme_color_override("font_color"), "row reused with theme restored")
	check(hud._rows["peer"].get_theme_color("font_color") == Color.RED, "independent rows")
	hud.free()
	quit(1 if failed else 0)
