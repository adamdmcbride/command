extends Node3D
## Hills with caves under them. Click to dig; with shift, to put back.

var land := CommandLand.new()
var earth := CommandEarth.new()
var camera := Camera3D.new()
var ball := RigidBody3D.new()
var world := CommandPhysics.new()
var stones: Array[int] = []


func _ready() -> void:
	land.start(Vector2(256, 256), 2.0)
	land.hills(14, 90, 3)
	land.hills(3, 25, 4)
	add_child(earth)
	earth.make(land.heights(), land.get_wide(), land.get_cell(), 0.5)
	earth.set_physics(world)
	add_child(camera)
	camera.far = 600
	look(Vector3(0, 0, 40), Vector3.ZERO)
	camera.make_current()
	var shape := CollisionShape3D.new()
	shape.shape = SphereShape3D.new()
	ball.add_child(shape)
	var round_shape := MeshInstance3D.new()
	round_shape.mesh = SphereMesh.new()
	ball.add_child(round_shape)
	ball.freeze = true
	add_child(ball)


func ground(x: float, z: float) -> float:
	return land.height(Vector2(x, z))


func look(from: Vector3, at: Vector3) -> void:
	camera.position = Vector3(from.x, ground(from.x, from.z) + 9, from.z)
	camera.look_at(Vector3(at.x, ground(at.x, at.z), at.z))


func pit() -> void:
	var at := Vector3(0, ground(0, 0), 0)
	earth.dig(at, 9)
	earth.tunnel(PackedVector3Array([at + Vector3(0, -5, 0), at + Vector3(-12, -7, -12), at + Vector3(-30, -8, -14)]), 3)


func drop(x: float, z: float) -> void:
	ball.position = Vector3(x, ground(x, z) + 4, z)
	ball.freeze = false


## A stone of CommandPhysics.
func stone(x: float, z: float) -> void:
	stones.push_back(world.add_sphere(0.5, Vector3(x, ground(x, z) + 4, z), 20.0))
	var node := MeshInstance3D.new()
	node.mesh = SphereMesh.new()
	node.material_override = CommandSurface.make("stone")
	add_child(node)
	world.show(stones[-1], node)


## How high a stone is over the land as it was before digging.
func over(i: int) -> float:
	var at := world.get_transform(stones[i]).origin
	return at.y - ground(at.x, at.z)


func _physics_process(delta: float) -> void:
	world.step(delta)


func _unhandled_input(event: InputEvent) -> void:
	var click := event as InputEventMouseButton
	if click and click.pressed and click.button_index == MOUSE_BUTTON_LEFT:
		var from := camera.project_ray_origin(click.position)
		var at: Variant = earth.hit(from, from + camera.project_ray_normal(click.position) * 300)
		if at != null:
			if click.shift_pressed:
				earth.fill(at, 3)
			else:
				earth.dig(at, 3)
