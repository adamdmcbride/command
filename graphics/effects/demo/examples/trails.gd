extends "res://examples/example.gd"
## Smoke and glowing trails behind things that fly.
var trails: CommandTrails
var ids: PackedInt64Array = []

func begin() -> void:
	trails = use(CommandTrails.new())
	for i in copies:
		ids.append(trails.add(Color(0.5, 0.49, 0.47, 0.8), 0.3, 1.6, CommandTrails.SMOKE))
		ids.append(trails.add(Color(0.5, 2.0, 4.5), 0.16, 0.9, CommandTrails.GLOW))

func frame(n: int) -> void:
	var at: PackedVector3Array = []
	var t := n / 60.0
	for i in copies:
		var o := spot(i, 3)
		at.append(o + Vector3(cos(t * 2.0 + i) * 6, 2.5 + sin(t * 3.0 + i) * 1.2, sin(t * 2.0 + i) * 4))
		at.append(o + Vector3(cos(t * 2.6 + 2.0 + i) * 4, 2.0 + cos(t * 4.0) * 1.2, sin(t * 2.6 + 2.0 + i) * 5))
	trails.extend_many(ids, at)

func view() -> Array: return [Vector3(0, 9, 10), Vector3(0, 2, 0)]
