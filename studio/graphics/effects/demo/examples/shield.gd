extends "res://examples/example.gd"
## Energy shields: one strong, one nearly gone, both being hit.
var shields: CommandShields
var ids: Array[int] = []

func begin() -> void:
	shields = use(CommandShields.new())
	for i in copies:
		if copies == 1:
			ids.append(shields.add(Vector3(-4.5, 1.2, 0), 3.4))
			ids.append(shields.add(Vector3(4.5, 1.2, 0), 3.4))
			shields.set_strength(ids[1], 0.12)
		else:
			ids.append(shields.add(spot(i, 8) + Vector3(0, 1, 0), 3.0))
			shields.set_strength(ids[i], fmod(i * 0.37, 1.0))

func frame(n: int) -> void:
	if n % 20 == 10:
		for id in ids:
			var i := ids.find(id) if ids.size() < 10 else id & 0xffffff
			var at := Vector3(-4.5, 1.2, 0) if i == 0 else Vector3(4.5, 1.2, 0)
			if copies > 1:
				at = spot(i, 8) + Vector3(0, 1, 0)
			shields.hit(id, at + Vector3(sin(n * 1.7) * 1.5, 1.2, 2.0), 1.0)

func _ready() -> void:
	super()
	box(Vector3(-4.5, 0, 0), Vector3(1.6, 1.2, 2.2))
	box(Vector3(4.5, 0, 0), Vector3(1.6, 1.2, 2.2))
