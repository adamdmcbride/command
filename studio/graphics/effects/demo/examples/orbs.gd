extends "res://examples/example.gd"
## Energy orbs, full and nearly empty.
var orbs: CommandOrbs

func begin() -> void:
	orbs = use(CommandOrbs.new())
	for i in copies:
		if copies == 1:
			orbs.add(Vector3(-4, 2, 0), 1.2)
			orbs.add(Vector3(0, 2.2, 0), 1.4, Color(3, 1.2, 0.4), Color(0.7, 0.15, 0.1))
			orbs.set_energy(orbs.add(Vector3(4, 2, 0), 1.2, Color(1.4, 0.8, 3.5), Color(0.3, 0.1, 0.8)), 0.2)
		else:
			orbs.add(spot(i, 4) + Vector3(0, 1.5, 0), 1.0)

func view() -> Array: return [Vector3(0, 3.5, 8), Vector3(0, 2, 0)]
