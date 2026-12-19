extends Node3D
## Blow up the dam and ride the flood down to the sea. Arrows sail the boat, space breaks the dam.

const WIDE := 141
const LONG := 261
const DAM := 45.0       # z
const LAKE := 13.0      # how high it stands

var world := CommandPhysics.new()
var crates := []        # bodies
var hull := 0
var helm := Vector2.ZERO # steer and gas, besides the arrows
var broken := false
var seconds := 0.0      # since then
var won := false
var blast := AudioStreamPlayer.new()
var blasts := CommandBlasts.new()

@onready var boat: MeshInstance3D = $Boat
@onready var dam: CommandRubble = $Dam
@onready var camera: CommandCamera = $Camera

func _ready() -> void:
	make_land()
	dam.make(preload("res://models/dam.gd").new(), world, 40)
	dam.set_seconds(30)
	dam.stand(Transform3D(Basis(), Vector3(middle(DAM), 10.2, DAM)), 300000.0)
	world.fill(Vector3(middle(80), LAKE, 80))
	boat.mesh = preload("res://models/boat.gd").new().mesh()
	boat.position = Vector3(middle(80), LAKE + 0.3, 80)
	hull = world.add_box(Vector3(1.9, 0.9, 4.2), boat.transform, 2200.0)
	world.show(hull, boat)
	var wood: Mesh = preload("res://models/crate.gd").new().mesh()
	for i in 24: # some on the lake, and some in the dry valley
		var z := 57.0 + i if i < 12 else 110.0 - i * 5.0
		var node := MeshInstance3D.new()
		node.mesh = wood
		var at := Vector2(middle(z) + (i * 7) % 12 - 5.5, z)
		node.transform = Transform3D(Basis(Vector3.UP, i), Vector3(at.x, (LAKE if i < 12 else height(at.x, z)) + 0.6, z))
		add_child(node)
		crates.append(world.add_box(Vector3.ONE * 1.1, node.transform, 500.0))
		world.show(crates[-1], node)
	camera.height = 1.5
	camera.follow(boat, "behind", 9.0)
	add_child(blasts)
	var bang := CommandSound.new()
	bang.ready("blast")
	blast.stream = bang.stream()
	add_child(blast)

## Where the middle of the valley is, along x.
func middle(z: float) -> float:
	return sin(z * 0.045) * 9.0

func height(x: float, z: float) -> float:
	var bottom := 8.0
	if z < DAM: # it runs down to a fall, and then to the sea
		bottom = 7.0 - 3.5 * minf((DAM - z) / 110.0, 1.0) - 2.0 * smoothstep(2.0, -2.0, z) - 8.0 * smoothstep(-65.0, -95.0, z)
	var aside := maxf(0.0, absf(x - middle(z)) - lerpf(7.0, 18.0, smoothstep(DAM, 75.0, z)))
	var side := minf(aside * aside * 0.06, 9.0 + sin(x * 0.09 + z * 0.05) * 2.0 + aside * 0.12)
	side *= smoothstep(-120.0, -80.0, z)
	return bottom + maxf(side, smoothstep(104.0, 125.0, z) * 12.0) + sin(x * 0.9) * cos(z * 0.7) * 0.12

func make_land() -> void:
	var heights := PackedFloat32Array()
	for j in LONG:
		for i in WIDE:
			heights.push_back(height(i - WIDE / 2, j - LONG / 2))
	world.add_ground(heights, WIDE, 1.0, Vector3.ZERO, false)
	var ground: CommandGround = $Ground
	ground.position = Vector3(-(WIDE / 2), 0, -(LONG / 2))
	ground.set_heights(heights, WIDE, LONG, 1.0)
	ground.set_water(0.0, 8.0, 4.0, 1500.0)
	ground.set_waves(0.7)

func _physics_process(delta: float) -> void:
	if Input.is_action_just_pressed("jump") and not broken:
		break_dam()
	world.sail(hull, Input.get_axis("down", "up") + helm.y, Input.get_axis("left", "right") + helm.x, 10.0)
	world.pour(Vector3(middle(95), 0, 95), 12.0 * delta) # a river feeds the lake
	world.step(delta)
	if broken and not won:
		seconds += delta
		won = boat.position.z < -95.0
	$Words.text = ("At sea after %.1f s!" % seconds) if won else ("%.0f km/h" % (world.get_velocity(hull).length() * 3.6)) if broken else "Space: the dam"

func break_dam() -> void:
	broken = true
	var at := Vector3(middle(DAM), 10.0, DAM)
	dam.hit(at, 13.0, 7.0)
	blasts.play("explosion", at, Vector3.UP, 2.0)
	blast.play()
	camera.shake(0.8)

## Down the middle of the valley, for the test.
func ride() -> void:
	var ahead := boat.position.z - 10.0
	var way := Vector2(middle(ahead) - boat.position.x, -10.0)
	var turn := Vector2(-boat.basis.z.x, -boat.basis.z.z).angle_to(way)
	helm = Vector2(clampf(turn * 2.0, -1.0, 1.0), 1.0)

## Whether the flood took a crate so far down.
func swept(z: float) -> bool:
	return crates.any(func(crate: int) -> bool: return world.get_transform(crate).origin.z < z)
