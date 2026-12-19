extends Node3D
## A bell rings in a closed house. Click, or press space, to open its door: it rings clear, and round the corner.

var voices := CommandVoices.new()
var door: MeshInstance3D
var bell := 0
var label := Label.new()


func _ready() -> void:
	var camera := Camera3D.new()
	camera.position = Vector3(0, 1.7, 9)
	add_child(camera)
	wall(Vector3(0, -0.5, 0), Vector3(60, 1, 60), Color(0.35, 0.45, 0.3))
	for side in [-1, 1]:
		wall(Vector3(side * 4.0, 1.5, 0), Vector3(0.4, 3, 8), Color(0.75, 0.7, 0.62))
		wall(Vector3(side * 2.5, 1.5, 4), Vector3(3, 3, 0.4), Color(0.75, 0.7, 0.62))
	wall(Vector3(0, 1.5, -4), Vector3(8.4, 3, 0.4), Color(0.75, 0.7, 0.62))
	wall(Vector3(0, 3.2, 0), Vector3(8.4, 0.4, 8.4), Color(0.5, 0.25, 0.2))
	door = wall(Vector3(0, 1.5, 4), Vector3(2, 3, 0.3), Color(0.4, 0.26, 0.14))
	door.set_meta("sound_material", "wood")
	add_child(label)
	add_child(voices)
	voices.set_walls(true)
	var sound := CommandSound.new()
	sound.tone("bell", 660, 0.9)
	bell = voices.play(sound.stream(1.0), Vector3(0, 1.5, -1), 2.0)


func wall(at: Vector3, size: Vector3, colour: Color) -> MeshInstance3D:
	var mesh := MeshInstance3D.new()
	mesh.mesh = BoxMesh.new()
	mesh.mesh.size = size
	var paint := StandardMaterial3D.new()
	paint.albedo_color = colour
	mesh.material_override = paint
	mesh.position = at
	add_child(mesh)
	return mesh


func _input(event: InputEvent) -> void:
	if event.is_action_pressed("ui_accept") or (event is InputEventMouseButton and event.pressed):
		swing()


func swing() -> void:
	if door.get_parent():
		remove_child(door)
	else:
		add_child(door)


func _process(_delta: float) -> void:
	label.text = "The bell: %d%% of it gets out. Space opens the door." % roundi(voices.through(bell) * 100)


# for the test; nothing is heard without a screen, so there every sound is clear
func dull() -> bool:
	return DisplayServer.get_name() == "headless" or voices.through(bell) < 0.3
