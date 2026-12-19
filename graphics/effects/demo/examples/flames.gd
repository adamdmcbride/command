extends "res://examples/example.gd"
## Engine flames on flying things: jets and rockets, from the side and from behind.
var flames: CommandFlames
var ids: PackedInt64Array = []

func begin() -> void:
	flames = use(CommandFlames.new())
	for i in copies:
		var o := spot(i, 4) + Vector3(0, 2.5, 0)
		if copies == 1:
			flames.add(Vector3(-5, 3, 0), Vector3(-1, 0, 0.2), 0.45, 3.5)
			flames.add(Vector3(-1, 4, 0), Vector3(-0.3, -1, 0), 0.5, 3.0, CommandFlames.ROCKET, Color(6, 3.2, 1.2), Color(2.5, 0.8, 0.2))
			flames.add(Vector3(2.5, 2.2, 1), Vector3(0.25, 0.2, 1), 0.4, 3.0)
			flames.add(Vector3(5, 3, 0), Vector3(1, 0, 0), 0.3, 2.5, CommandFlames.JET, Color(2, 5, 3), Color(0.2, 2, 0.8))
		else:
			flames.add(o, Vector3(sin(i), 0, cos(i)), 0.35, 2.5, i % 2)

func _ready() -> void:
	super()
	if copies == 1:
		var b := box(Vector3(-4, 2.6, -0.2), Vector3(2, 0.8, 0.8))
		box(Vector3(4.2, 2.7, 0), Vector3(1.6, 0.6, 0.6))
		box(Vector3(2.5, 1.8, 0.2), Vector3(0.8, 0.8, 1.6))
