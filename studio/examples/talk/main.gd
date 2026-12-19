extends Control
## Talk to the smith; the story is in smith.ink.

var talk := CommandTalk.new()
var line := ""
var answers := PackedStringArray()

@onready var words := $Words as Label
@onready var buttons := $Buttons as VBoxContainer


func _ready() -> void:
	talk.start("res://smith.ink")
	meet()


func meet() -> void:
	talk.go("smith")
	listen()


func rat() -> void:
	talk.set_value("rats", maxi(0, talk.value("rats") - 1))


func answer(which: int) -> void:
	talk.choose(which)
	listen()


func listen() -> void:
	line = ""
	while true:
		var next := talk.say()
		if next.is_empty():
			break
		line += next + "\n"
	answers = talk.choices()
	words.text = line + "\nCoins: %d   Rats: %d   %s" % [talk.value("coins"), maxi(0, talk.value("rats")), "A sword!" if talk.value("sword") else ""]
	for old in buttons.get_children():
		old.queue_free()
	for which in answers.size():
		add(answers[which], answer.bind(which))
	if answers.is_empty():
		if talk.value("rats") > 0:
			add("Chase a rat", func() -> void: rat(); listen())
		add("Talk to the smith", meet)


func add(text: String, does: Callable) -> void:
	var button := Button.new()
	button.text = text
	button.pressed.connect(does)
	buttons.add_child(button)
