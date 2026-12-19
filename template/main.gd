extends Node2D

@export var speed := 300.0

@onready var player: Polygon2D = $Player


func _process(delta: float) -> void:
	player.position += Input.get_vector("left", "right", "up", "down") * speed * delta
