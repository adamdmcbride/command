extends Node3D
## A battle's worth of noise: 200 guns and an engine that goes by.

var voices := CommandVoices.new()
var shot: AudioStream
var engine: AudioStream
var truck := 0
var along := -60.0
var loud := true


func _ready() -> void:
	var camera := Camera3D.new()
	add_child(camera)
	add_child(voices)
	shot = made("shot")
	engine = made("engine")
	truck = voices.play(engine, Vector3(along, 0, -8), 2.0)


func made(sound: String) -> AudioStream:
	var one := CommandSound.new()
	one.ready(sound)
	return one.stream()


func _physics_process(delta: float) -> void:
	along += delta * 12
	voices.move(truck, Vector3(along, 0, -8))
	if loud:
		for i in 10:
			voices.play(shot, Vector3(randf_range(-80, 80), 0, randf_range(-160, -10)), 1.0, randf_range(0.9, 1.1))
