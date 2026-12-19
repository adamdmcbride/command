extends "res://examples/example.gd"
## A storm: rain, wind, wet ground with puddles, lightning. Copies are how many bolts strike at once.
var weather: CommandWeather

func kind() -> String: return "storm"

func begin() -> void:
	weather = use(CommandWeather.new())
	weather.load_text("weather storm\n rain amount 1 speed 14\n wind speed 9 gust 0.6\n ground wet 1 puddles 0.5\n")
	weather.set_seed(5)
	weather.turn(kind(), 0.0)

func frame(n: int) -> void:
	if kind() == "storm" and n % 40 == 36:
		for i in copies:
			weather.strike(spot(i, 4) + Vector3(9, 0, -16))

func _ready() -> void:
	super()
	sun.light_energy = 0.6 if kind() == "storm" else 0.8
	box(Vector3(-4, 0, 0), Vector3(2, 1.4, 3), Color(0.15, 0.25, 0.5))
	box(Vector3(1, 0, -3), Vector3(2.4, 3, 2.4))
	box(Vector3(5, 0, 1), Vector3(1.6, 0.8, 2.4), Color(0.5, 0.18, 0.12))
	var lamp := OmniLight3D.new()
	lamp.position = Vector3(1, 2, 2)
	lamp.light_color = Color(1, 0.6, 0.25)
	lamp.light_energy = 4
	lamp.omni_range = 9
	add_child(lamp)

func view() -> Array: return [Vector3(0, 5, 13), Vector3(0, 1.5, 0)]
