class_name CommandAccess
extends RefCounted
## A game for everyone: languages, screen readers, colours that all eyes tell apart.

## Match the team palette in Command, including its ordering for small teams.
const DISTINCT := ["0033ff", "ffbb00", "00ffdd", "bb0033", "990099", "bb77ff", "ddff99", "339999", "ff77bb", "bbbb77", "77bbff", "dd7733", "99bb99", "99ff55", "9933dd", "995500"]
## Fonts that systems have, for the languages that most games' own lack. (Not PingFang, which Godot finds and cannot read.)
const FONTS := {
	"zh": ["Hiragino Sans GB", "Microsoft YaHei UI", "Microsoft YaHei", "Noto Sans CJK SC", "Source Han Sans SC", "WenQuanYi Micro Hei", "Droid Sans Fallback"],
	"ja": ["Hiragino Sans", "Hiragino Kaku Gothic ProN", "Yu Gothic UI", "Meiryo UI", "Noto Sans CJK JP", "Source Han Sans JP"],
	"ko": ["Apple SD Gothic Neo", "Malgun Gothic", "Noto Sans CJK KR", "Source Han Sans KR", "NanumGothic"],
}

static var _loaded := {}                   # language -> its Translation
static var _fonts := {}                    # language -> SystemFont


## The colour of a team or kind, by its number.
static func color(index: int) -> Color:
	return Color(DISTINCT[posmod(index, DISTINCT.size())])


## The player's system asks for less that moves: no shaking, no sliding.
static func wants_less_motion() -> bool:
	return DisplayServer.get_name() != "headless" and DisplayServer.accessibility_should_reduce_animation() == 1


## The languages that the game has files for, locale/de.po and so on, and the one it is written in.
static func languages(written := "en") -> Array[String]:
	var found: Array[String] = [written]
	if DirAccess.dir_exists_absolute("res://locale"):
		for file in ResourceLoader.list_directory("res://locale"):
			if file.get_extension() == "po" and not found.has(file.get_basename()):
				found.append(file.get_basename())
	return found


## Speaks that language, or the player's own (""), if there is a file for it. Once as the game starts; returns
## which. What a game says with tr("words"), and every Label and Button, is then in it.
static func speak(language := "", written := "en") -> String:
	var wanted := language if language != "" else OS.get_locale_language()
	var chosen := wanted if languages(written).has(wanted) else written
	var path := "res://locale/%s.po" % chosen
	if not _loaded.has(chosen) and ResourceLoader.exists(path):
		_loaded[chosen] = load(path)
		TranslationServer.add_translation(_loaded[chosen])
	TranslationServer.set_locale(chosen)
	var theme := ThemeDB.get_project_theme()
	for font: Font in [ThemeDB.fallback_font, theme.default_font if theme != null else null]:
		if font != null:
			_add_fonts(font, wanted)
	return chosen


## To see what was forgotten: all that goes through translation gets accents and is longer.
static func pretend_language(on := true) -> void:
	ProjectSettings.set_setting("internationalization/pseudolocalization/expansion_ratio", 0.35 if on else 0.0)
	ProjectSettings.set_setting("internationalization/pseudolocalization/double_vowels", false)
	TranslationServer.pseudolocalization_enabled = on
	TranslationServer.reload_pseudolocalization()


## Chinese, Japanese and Korean, in whatever language the game is: names and chat.
static func _add_fonts(font: Font, language: String) -> void:
	var order := FONTS.keys()
	if order.has(language):
		order.erase(language)
		order.push_front(language)
	var all: Array[Font] = font.fallbacks.filter(func(other: Font) -> bool: return not _fonts.values().has(other))
	for one: String in order:
		if not _fonts.has(one):
			_fonts[one] = SystemFont.new()
			_fonts[one].font_names = FONTS[one]
		all.append(_fonts[one])
	font.fallbacks = all


## What a screen reader says of a control that has no words of its own: a slider, a picture.
static func describe(control: Control, words: String, more := "") -> void:
	control.accessibility_name = words
	control.accessibility_description = more


## It is read out whenever its text changes: an alert, a score.
static func read_out(control: Control, urgent := false) -> void:
	# (DisplayServer's in Godot 4.6, AccessibilityServer's in 4.8)
	control.set(&"accessibility_live", 2 if urgent else 1)


## What is wrong with a menu: what has no name, or what keys and pads cannot reach. [] when all is well.
static func audit(menu: Node) -> Array[String]:
	var found: Array[String] = []
	var left: Array[Node] = [menu]
	while not left.is_empty():
		var node: Node = left.pop_back()
		if node is ScrollBar or node is SplitContainer:
			continue
		left.append_array(node.get_children().filter(func(child: Node) -> bool: return not child is Window))
		if not (node is BaseButton or node is Slider or node is LineEdit or node is ItemList or node is TabBar) or node.is_queued_for_deletion():
			continue
		var control := node as Control
		var words := control.accessibility_name
		if words == "" and control is Button and not control is OptionButton:
			words = control.text           # (an OptionButton's text is its value)
		elif words == "" and control is LineEdit:
			words = control.placeholder_text
		var where := "%s (%s)" % [menu.get_path_to(control), control.get_class()]
		if words.strip_edges() == "" and not control is TabBar:
			found.append("no name: " + where)
		if control.focus_mode != Control.FOCUS_ALL:
			found.append("not reachable: " + where)
	return found
