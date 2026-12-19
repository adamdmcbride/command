extends "res://examples/example.gd"
## Every weapon look: bolts, plasma, a big shot, a missile, a beam, lightning.
var shots: CommandShots

func begin() -> void:
	shots = use(CommandShots.new())
	for i in copies:
		var o := spot(i, 6)
		shots.beam(o + Vector3(-9, 1, -5.5), o + Vector3(8, 0.4, -6), Color(4, 0.5, 0.4), 0.22)
		shots.lightning(o + Vector3(-9, 1, -8), o + Vector3(6, 0.3, -9))

func frame(n: int) -> void:
	if n % 40 != 1:
		return
	for i in copies:
		var o := spot(i, 6)
		for k in 4:
			shots.bolt(o + Vector3(-9 - k * 3.0, 1, 2.5 + k * 0.3), Vector3(34, 0, 0), Color(5, 2, 0.5), 0.1, 0.66)
		shots.plasma(o + Vector3(-9, 1, 0.8), Vector3(26, 0, 0), Color(0.4, 1.7, 4), 0.45, 0.66)
		shots.big(o + Vector3(-9, 1.2, -2.4), Vector3(16, 0, 0), Color(4.5, 1.7, 0.4), 1.1, 0.66)
		shots.missile(o + Vector3(-9, 1, 5), Vector3(20, 0, 0), Color(5, 2.6, 1.1), 0.25, 0.66)

func view() -> Array: return [Vector3(0, 9, 11), Vector3(0, 0.5, -2)]
