extends Node3D
## 20,000 trees and houses, of which a few hundred are in memory. Arrows move.

var places := CommandPlaces.new()
var camera := Camera3D.new()
var first := -1


func _ready() -> void:
	var ground := MeshInstance3D.new()
	var sheet := PlaneMesh.new()
	sheet.size = Vector2(8000, 8000)
	ground.mesh = sheet
	ground.material_override = CommandSurface.make("grass")
	add_child(ground)
	add_child(camera)
	camera.far = 4000
	camera.position = Vector3(0, 30, 0)
	camera.rotation_degrees.x = -8
	add_child(places)
	var chance := RandomNumberGenerator.new()
	chance.seed = 7
	for i in 20000:
		var at := Vector3(chance.randf_range(-2000, 2000), 0, chance.randf_range(-2000, 2000))
		var turn := Basis(Vector3.UP, chance.randf() * TAU)
		var id := places.put("res://house.tscn" if i % 12 == 0 else "res://tree.tscn", Transform3D(turn, at), 220 if i % 12 == 0 else 150)
		if first < 0 and at.length() < 100:
			first = id
	places.wait()


func _process(delta: float) -> void:
	camera.position.x += Input.get_axis("left", "right") * delta * 60
	camera.position.z += Input.get_axis("up", "down") * delta * 60
