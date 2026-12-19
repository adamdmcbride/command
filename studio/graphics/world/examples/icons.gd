extends "stage.gd"
# Far-out icons: the same field of things from near, between and far. Run it: engine --path . res://examples/icons.tscn

const Shapes := preload("shapes.gd")

var icons: CommandIcons
var ids: PackedInt32Array
var colours := [Color(0.1, 0.4, 1.0), Color(0.95, 0.15, 0.1), Color(1.0, 0.75, 0.1), Color(0.2, 0.8, 0.3)]


func build() -> void:
	floor_plane(3000, Color(0.45, 0.47, 0.35))
	var shapes := Shapes.new()
	var tank := shapes.tank()
	add_child(tank)
	CommandModelMaterial.dress(tank, CommandModelMaterial.MASK_VERTEX_ALPHA)
	icons = CommandIcons.new()
	add_child(icons)
	var kinds := []
	for s in [[CommandIcons.SQUARE, CommandIcons.BAR], [CommandIcons.DIAMOND, CommandIcons.DOT], [CommandIcons.CIRCLE, CommandIcons.CROSS],
			[CommandIcons.HEXAGON, CommandIcons.STAR], [CommandIcons.TRIANGLE, CommandIcons.DOT], [CommandIcons.SHIELD, CommandIcons.CHEVRON],
			[CommandIcons.PENTAGON, CommandIcons.NONE], [CommandIcons.STAR, CommandIcons.NONE]]:
		kinds.append(icons.add_shape(s[0], s[1]))
	# a game's own picture: here a ring with a hole, made on the spot
	var own := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	for y in 64:
		for x in 64:
			var r := Vector2(x - 31.5, y - 31.5).length()
			own.set_pixel(x, y, Color(1, 1, 1, clampf(29 - r, 0, 1) * clampf(r - 14, 0, 1)) if int(r) % 8 > 1 else Color(0, 0, 0, clampf(29 - r, 0, 1) * clampf(r - 14, 0, 1)))
	kinds.append(icons.add_picture(own, true))
	var rng := RandomNumberGenerator.new()
	rng.seed = 3
	for i in 320:
		var at := Vector3((i % 20 - 10) * 14.0 + rng.randf_range(-5, 5), 0, (i / 20 - 8) * 14.0 + rng.randf_range(-5, 5))
		var copy: Node3D = tank.duplicate()
		copy.position = at
		copy.rotation.y = rng.randf() * TAU
		add_child(copy)
		CommandModelMaterial.set_look(copy, colours[i % 20 / 5])
		var id := icons.add(kinds[rng.randi() % kinds.size()], at + Vector3.UP, colours[i % 20 / 5], 4.0)
		icons.set_chosen(id, i % 17 == 0)
		ids.append(id)
	tank.queue_free()
	icons.set_changeover(46, 22)
	look(Vector3(0, 150, 130), Vector3(0, 0, 10))


func reset() -> void:
	icons.show()


func checks() -> Array:
	var on := func(): icons.show()
	var off := func(): icons.hide()
	return [
		["far", Vector3(0, 430, 330), Vector3(0, 0, 10), on, off, 0.02],
		["between", Vector3(0, 80, 95), Vector3(0, 0, -20), on, off, 0.01],
		["near-none", Vector3(-30, 16, 40), Vector3(-30, 0, 10), on, off, 0.0005],
	]
