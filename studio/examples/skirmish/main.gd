extends Node3D
## Two armies. Drag a box round your blue tanks, then click where they should go: they fight what they meet. The red ones are the engine's own player's.
## Arrows, the edges of the screen or the middle button move the camera; the wheel zooms, with alt it turns.

const WIDE := 1536.0
const KINDS := {
	"units": [
		{"name": "tank", "health": 700, "speed": 75, "turn": 110, "wide": 32, "sight": 420, "weapons": ["gun"], "seconds": 4, "metal": 50},
		{"name": "rockets", "health": 400, "speed": 60, "turn": 90, "wide": 32, "sight": 420, "weapons": ["rocket"], "seconds": 6, "metal": 80},
		{"name": "tower", "health": 1500, "wide": 48, "height": 40, "weapons": ["beam"]},
	],
	"weapons": [
		{"name": "gun", "kind": "cannon", "damage": 45, "range": 260, "reload": 1.3, "speed": 420, "blast": 12},
		{"name": "rocket", "kind": "missile", "damage": 90, "range": 360, "reload": 3.0, "speed": 360, "blast": 24},
		{"name": "beam", "kind": "beam", "damage": 60, "range": 330, "reload": 1.0},
	],
	"size": Vector2(WIDE, WIDE), "seed": 1,
}
const COLOURS := [Color(0.1, 0.3, 0.85), Color(0.8, 0.15, 0.08)]

var battle := CommandBattle.new()
var foe := CommandOpponent.new()
var crowd := CommandCrowd.new()
var blasts := CommandBlasts.new()
var shots := CommandShots.new()
var camera := CommandStrategyCamera.new()
var box := Panel.new()
var kinds := {}        # a unit's name and team: its kind in the crowd
var drawn := {}        # a unit: its copy in the crowd
var chosen: PackedInt32Array = []
var time := 0.0
var dragged := Vector2.ZERO


func _ready() -> void:
	battle.start(KINDS.merged({"heights": hills()}))
	for team in 2:
		battle.add_team(team, team)
		for i in 60:
			var place := Vector2(430 + (i % 5) * 60, 420 + (i / 5) * 65)
			battle.add_unit("rockets" if i % 4 == 0 else "tank", team, place if team == 0 else Vector2(WIDE, WIDE) - place, 90 if team == 0 else 270)
		for i in 3:
			battle.add_unit("tower", team, Vector2(330 if team == 0 else WIDE - 330, 550 + i * 250))
	foe.start(battle, 1, "normal", KINDS)
	scene()


func hills() -> PackedFloat32Array:
	var n := FastNoiseLite.new()
	n.frequency = 0.02
	var out: PackedFloat32Array = []
	for z in int(WIDE / 8) + 1:
		for x in int(WIDE / 8) + 1:
			out.push_back(50 + n.get_noise_2d(x, z) * 45)  # below 0 is water
	return out


func of(team: int) -> PackedInt32Array:
	var out: PackedInt32Array = []
	for unit in battle.get_units():
		if battle.get_unit(unit).team == team and battle.get_unit(unit).name != "tower":
			out.push_back(unit)
	return out


func part(size: Vector3, at: Vector3, colour: Color) -> MeshInstance3D:
	var node := MeshInstance3D.new()
	node.mesh = BoxMesh.new()
	node.mesh.size = size
	node.position = at
	var paint := StandardMaterial3D.new()
	paint.albedo_color = colour
	paint.roughness = 0.6
	node.mesh.material = paint
	return node


## The models, facing +z as the simulation does: a hull, and a turret that turns.
func model(name: String, side: int) -> Node3D:
	var root := Node3D.new()
	var grey := Color(0.35, 0.37, 0.4)
	var team: Color = COLOURS[side]
	var turret := Node3D.new()
	turret.name = "turret"
	root.add_child(turret)
	if name == "tower":
		root.add_child(part(Vector3(40, 14, 40), Vector3(0, 7, 0), grey))
		root.add_child(part(Vector3(20, 30, 20), Vector3(0, 25, 0), team))
		turret.position.y = 42
	else:
		root.add_child(part(Vector3(5, 7, 24), Vector3(-8, 4, 0), Color(0.1, 0.1, 0.1)))
		root.add_child(part(Vector3(5, 7, 24), Vector3(8, 4, 0), Color(0.1, 0.1, 0.1)))
		root.add_child(part(Vector3(12, 6, 22), Vector3(0, 7, 0), team))
		turret.position.y = 10
	turret.add_child(part(Vector3(11, 6, 11), Vector3(0, 2, 0), team))
	if name == "rockets":
		turret.add_child(part(Vector3(12, 6, 13), Vector3(0, 6, -1), grey))
	else:
		turret.add_child(part(Vector3(2, 2, 15), Vector3(0, 3, 11), grey))
	for node in turret.get_children() + root.get_children():
		node.owner = root
	return root


func scene() -> void:
	CommandWorld.set_metre(8.0)
	for node in [crowd, blasts, shots]:
		add_child(node)
	for kind in KINDS.units:
		for team in 2:
			var prototype := model(kind.name, team)
			kinds[[kind.name, team]] = crowd.add_kind(prototype)
			prototype.free()
	var ground := CommandGround.new()
	add_child(ground)
	ground.set_heights(hills(), int(WIDE / 8) + 1, int(WIDE / 8) + 1, 8.0)
	camera.nearest = 80
	camera.farthest = 2500
	camera.area = Rect2(0, 0, WIDE, WIDE)
	camera.ground = battle.get_height
	camera.sun = $Sun
	add_child(camera)
	camera.go(Vector3(800, 0, 800), 950, 0)
	box.mouse_filter = Control.MOUSE_FILTER_IGNORE
	box.self_modulate.a = 0.5
	box.hide()
	add_child(box)


func _physics_process(delta: float) -> void:
	time += delta
	if time < 1.0 / 30.0:
		return
	time -= 1.0 / 30.0
	foe.think()
	battle.step()
	for e in battle.take_events():
		match e.what:
			"destroyed":
				blasts.play("big_explosion" if e.name == "tower" else "explosion", e.at)
			"explosion":
				blasts.impact(e.at)
			"fired":
				shot(e)
			"beam":
				shots.beam(e.at, e.to, Color(4, 0.6, 0.3), 2.0)
	draw()


func shot(e: Dictionary) -> void:
	var way: Vector3 = (e.to - e.at).normalized()
	blasts.muzzle(e.at, way)
	if e.weapon != "beam":
		var speed := 420.0 if e.weapon == "gun" else 300.0
		var fly := shots.bolt if e.weapon == "gun" else shots.missile
		fly.call(e.at, way * speed, Color(5, 2.2, 0.6), 1.5, e.at.distance_to(e.to) / speed)


func draw() -> void:
	var seen := {}
	var rows: PackedFloat32Array = battle.get_view().units
	for i in range(0, rows.size(), 12):
		var unit := int(rows[i])
		seen[unit] = true
		var kind: int = kinds[[KINDS.units[int(rows[i + 1]) - 1].name, int(rows[i + 2])]]
		var up := Vector3(rows[i + 10], sqrt(maxf(0, 1 - rows[i + 10] ** 2 - rows[i + 11] ** 2)), rows[i + 11])
		var ahead := Vector3(0, 0, 1).rotated(Vector3.UP, deg_to_rad(rows[i + 6]))
		var side := up.cross(ahead).normalized()
		var place := Transform3D(Basis(side, up, side.cross(up)), Vector3(rows[i + 3], rows[i + 4], rows[i + 5]))
		if not drawn.has(unit):
			drawn[unit] = crowd.add(kind, place)
		crowd.set_place(drawn[unit], place)
		crowd.set_damage(drawn[unit], 1 - rows[i + 8])
		crowd.pose_part(drawn[unit], crowd.find_part(kind, "turret"), Basis(Vector3.UP, deg_to_rad(rows[i + 7] - rows[i + 6])))
		crowd.set_marked(drawn[unit], 0.0, 1.0 if unit in chosen else 0.0, Color(0.4, 1, 0.5))
	for unit in drawn.keys():
		if not seen.has(unit):
			crowd.remove(drawn[unit])
			drawn.erase(unit)


func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventMouseMotion and box.visible:
		box.position = dragged.min(event.position)
		box.size = (dragged - event.position).abs()
	if not event is InputEventMouseButton or event.button_index != MOUSE_BUTTON_LEFT:
		return
	if event.pressed:
		dragged = event.position
		box.size = Vector2.ZERO
		box.show()
		return
	box.hide()
	var area := Rect2(dragged, Vector2.ZERO).expand(event.position)
	if area.size.length() > 8:
		chosen = []
		for unit in of(0):
			if area.has_point(camera.unproject_position(battle.get_unit(unit).at)):
				chosen.push_back(unit)
	else:
		var there := camera.place_under(event.position)
		if there.is_finite():
			battle.fight(chosen, Vector2(there.x, there.z))
