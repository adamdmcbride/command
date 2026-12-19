extends Node3D
## A buggy put together and painted. A click paints what it points at, W changes the wheels, Z takes the last change back.

const COLORS := ["dark red", "steel blue", "dark olive green", "goldenrod"]

var garage := CommandGarage.new()
var again := CommandGarage.new()
var wheel := {}
var clicks := 0

func _ready() -> void:
	var sky := CommandSky.new()
	add_child(sky)
	var floor := MeshInstance3D.new()
	var ground := CommandModel.new()
	ground.paint_with(CommandSurface.make("concrete"))
	ground.cylinder(4, 0.2, 64)
	floor.mesh = ground.mesh()
	floor.position.y = -0.1
	add_child(floor)
	garage.open("").put("body", "res://models/body.gd", "", Vector3(0, 0.75, 0))
	garage.put("gun", "res://models/gun.gd", "body", Vector3(0, 0.6, 0.5))
	for z in [-1.1, 1.1]:
		var end := "front" if z < 0 else "back"
		garage.put("wheel_%s_left" % end, "res://models/wheel.gd", "body", Vector3(-0.95, -0.27, z))
		garage.mirror("wheel_%s_left" % end)
	add_child(garage.model())
	var camera := Camera3D.new()
	add_child(camera)
	camera.look_at_from_position(Vector3(-3.6, 2.6, -4.4), Vector3(0, 0.6, 0))
	camera.fov = 42

## Dressed for show: painted, worn, with other wheels.
func dress() -> void:
	garage.paint("body", "dark red").paint(AABB(Vector3(-2, 0.95, -2), Vector3(4, 1, 1.8)), "ivory").finish("gun", 0.25, 1.0)
	garage.brush(Vector3(-0.8, 0.75, -0.2), 0.22, "goldenrod").swap("wheels", "res://models/spiked.gd")

## What is seen of the model there, on its left or right side.
func color(at: Vector3) -> Color:
	return garage.hit(at + Vector3(signf(at.x), 0, 0), at - Vector3(signf(at.x), 0, 0)).get("color", Color.BLACK)

func like(at: Vector3, name: String) -> bool:
	var seen := color(at)
	var wanted := Color(name)
	return absf(seen.r - wanted.r) + absf(seen.g - wanted.g) + absf(seen.b - wanted.b) < 0.1

func _unhandled_input(event: InputEvent) -> void:
	if event.is_action_pressed("wheels"):
		garage.swap("wheels", "res://models/spiked.gd")
	elif event.is_action_pressed("undo"):
		garage.undo()
	elif event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		var camera := get_viewport().get_camera_3d()
		var from := camera.project_ray_origin(event.position)
		var met := garage.hit(from, from + camera.project_ray_normal(event.position) * 50)
		if met:
			garage.paint(met.part, COLORS[clicks % COLORS.size()])
			clicks += 1
