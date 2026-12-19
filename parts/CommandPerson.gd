class_name CommandPerson
extends CommandModel
## A person about 1.8 m tall, for CommandCharacters: people.set_mesh(CommandPerson.new().mesh()). Stands as make_person's bones rest, facing -z.

const H := 1.75

var shirt := Color(0.85, 0.36, 0.2)
var trousers := Color(0.2, 0.26, 0.38)
var skin := Color(0.87, 0.64, 0.5)
var hair := Color(0.23, 0.14, 0.09)
var shoes := Color(0.22, 0.14, 0.1)
## short, long, bun, curly or none.
var cut := "short"
## straw, cap, hood or none.
var hat := ""
## tunic, dress, vest or apron.
var wears := "tunic"
var beard := false
var bag := false
## Its arms hang at its sides: a figure that will not move. CommandCharacters needs them as they are.
var at_ease := false


## Another person, dressed otherwise; the same for the same number.
func varied(number: int) -> CommandPerson:
	var chance := RandomNumberGenerator.new()
	chance.seed = number * 7919
	for i in 3:
		chance.randi() # the first few of seeds near each other are near too
	shirt = Color.from_hsv([0.0, 0.04, 0.09, 0.13, 0.26, 0.5, 0.58, 0.83][chance.randi() % 8], chance.randf_range(0.4, 0.68), chance.randf_range(0.42, 0.75))
	trousers = Color.from_hsv([0.07, 0.09, 0.6, 0.3][chance.randi() % 4], chance.randf_range(0.25, 0.55), chance.randf_range(0.25, 0.5))
	skin = [Color(0.92, 0.7, 0.56), Color(0.87, 0.62, 0.46), Color(0.74, 0.5, 0.35), Color(0.55, 0.35, 0.24), Color(0.4, 0.25, 0.17)][chance.randi() % 5]
	hair = [Color(0.1, 0.07, 0.06), Color(0.28, 0.16, 0.09), Color(0.45, 0.25, 0.1), Color(0.72, 0.5, 0.2), Color(0.55, 0.2, 0.08), Color(0.7, 0.68, 0.66)][chance.randi() % (3 if skin.v < 0.6 else 6)]
	cut = ["short", "long", "bun", "curly", "short"][chance.randi() % 5]
	wears = ["dress", "apron"][chance.randi() % 2] if cut in ["long", "bun"] else ["tunic", "vest", "tunic", "apron"][chance.randi() % 4]
	beard = cut == "short" and chance.randf() < 0.5
	hat = ["", "straw", "cap", "", "hood", ""][chance.randi() % 6]
	bag = chance.randf() < 0.3
	return self


func _make() -> void:
	set_sharp_angle(50)
	_legs()
	_body()
	_arms()
	_head()


func _legs() -> void:
	var dark := shoes.darkened(0.35)
	_paint(trousers)
	_tube([0, 0.47, 0, 0.05,  0, 0.50, 0, 0.064,  0, 0.54, 0, 0.066,  0, 0.585, 0, 0.06])
	scale(Vector3(1.25, 1, 0.95))
	_limb([0.057, 0.53, 0, 0.05,  0.058, 0.46, 0, 0.056,  0.058, 0.38, -0.003, 0.05,  0.057, 0.31, -0.007, 0.045,  0.056, 0.25, -0.008, 0.044,
		0.056, 0.2, -0.004, 0.046,  0.056, 0.16, 0.002, 0.04], 12)
	_paint(shoes)
	_limb([0.056, 0.185, 0.002, 0.043,  0.056, 0.175, 0.002, 0.05,  0.056, 0.155, 0.002, 0.049,  0.056, 0.14, 0.003, 0.041,  0.056, 0.08, 0.008, 0.038,  0.056, 0.04, 0.008, 0.036], 12)
	_limb([0.057, 0.034, 0.046, 0.016,  0.057, 0.038, 0.034, 0.034,  0.057, 0.04, -0.01, 0.037,  0.059, 0.036, -0.06, 0.037,  0.06, 0.032, -0.1, 0.032,  0.06, 0.028, -0.122, 0.014], 12)
	_paint(dark)
	_limb([0.057, 0.01, 0.045, 0.02,  0.057, 0.01, 0.03, 0.036,  0.058, 0.01, -0.04, 0.034,  0.06, 0.01, -0.085, 0.038,  0.06, 0.01, -0.12, 0.018], 10)
	scale(Vector3(1, 0.62, 1))


func _body() -> void:
	var skirt := wears == "dress"
	var under := shirt.darkened(0.12)
	# what hangs below the belt
	_paint(trousers if wears == "vest" else under if not skirt else shirt)
	if skirt:
		_turned([0.055, 0.27, 0.128, 0.262, 0.118, 0.34, 0.095, 0.45, 0.076, 0.55, 0.01, 0.56], Vector3(1.36, 1, 1.0))
		_paint(shirt.lightened(0.35))
		_turned([0.12, 0.272, 0.131, 0.262, 0.129, 0.285, 0.12, 0.29], Vector3(1.36, 1, 1.0))
	elif wears != "vest":
		_turned([0.05, 0.455, 0.1, 0.445, 0.094, 0.48, 0.074, 0.55, 0.01, 0.56], Vector3(1.36, 1, 0.98))
	_paint(shirt)
	_tube([0, 0.54, 0, 0.066,  0, 0.56, 0, 0.069,  0, 0.60, 0, 0.066,  0, 0.66, 0, 0.07,  0, 0.71, 0, 0.078,  0, 0.765, 0, 0.08,  0, 0.80, 0, 0.066,  0, 0.825, 0, 0.034])
	scale(Vector3(1.28, 1, 0.9))
	# its collar
	_paint(shirt.lightened(0.3))
	ring(0.046 * H, 0.011 * H, 18)
	scale(Vector3(1.05, 0.9, 1))
	turn(Vector3.RIGHT, -14)
	move(Vector3(0, 0.822, -0.004) * H)
	# a belt and its buckle
	_paint(shoes)
	_turned([0.06, 0.538, 0.0765, 0.54, 0.0765, 0.566, 0.06, 0.568], Vector3(1.24, 1, 0.95))
	_paint(Color(0.85, 0.68, 0.3))
	box(Vector3(0.03, 0.026, 0.014) * H)
	bevel(0.004, 2)
	move(Vector3(0, 0.553, -0.07) * H)
	if wears == "vest":
		_paint(trousers.lerp(shoes, 0.6))
		for side: float in [-1, 1]: # two halves, open before
			_tube([side * 0.052, 0.565, -0.02, 0.045,  side * 0.052, 0.65, -0.024, 0.047,  side * 0.056, 0.73, -0.028, 0.051,  side * 0.062, 0.785, -0.014, 0.036], 10)
		_tube([0, 0.56, 0.02, 0.062,  0, 0.65, 0.02, 0.064,  0, 0.74, 0.022, 0.07,  0, 0.79, 0.016, 0.055], 12)
		scale(Vector3(1.3, 1, 0.9))
	elif wears == "apron":
		_paint(Color(0.9, 0.85, 0.74))
		_turned([0.06, 0.4, 0.074, 0.405, 0.068, 0.55, 0.05, 0.56], Vector3(1, 1, 0.3))
		turn(Vector3.RIGHT, 9)
		move(Vector3(0, 0.006, -0.0) * H)
		move(Vector3(0, 0, -0.148) * H)
		_turned([0.03, 0.56, 0.05, 0.565, 0.047, 0.715, 0.03, 0.725], Vector3(1, 1, 0.3))
		move(Vector3(0, 0, -0.062) * H)
		_limb([0.04, 0.71, -0.068, 0.008,  0.047, 0.77, -0.058, 0.008,  0.045, 0.808, -0.03, 0.007], 8)
	elif wears == "tunic":
		_paint(shirt.darkened(0.4)) # laces
		for k in 3:
			box(Vector3(0.026, 0.005, 0.012) * H)
			move(Vector3(0, 0.735 + k * 0.022, -0.0725 + k * 0.004) * H)
	if bag:
		_paint(shoes.lightened(0.12))
		_tube([-0.085, 0.805, 0.0, 0.011,  -0.06, 0.78, -0.066, 0.011,  0.0, 0.7, -0.073, 0.011,  0.075, 0.6, -0.055, 0.011,  0.095, 0.56, 0.0, 0.011,  0.06, 0.63, 0.062, 0.011,  0.0, 0.72, 0.07, 0.011,  -0.07, 0.79, 0.055, 0.011,  -0.085, 0.805, 0.0, 0.011], 8)
		box(Vector3(0.05, 0.085, 0.1) * H)
		bevel(0.02, 2)
		move(Vector3(0.12, 0.5, 0.0) * H)
		_paint(shoes.darkened(0.1))
		box(Vector3(0.054, 0.04, 0.104) * H)
		bevel(0.015, 2)
		move(Vector3(0.121, 0.528, 0.0) * H)


func _arms() -> void:
	# shoulder, elbow, wrist
	var a := Vector3(0.1, 0.79, 0)
	var b := Vector3(0.15, 0.68, 0.012) if at_ease else Vector3(0.225, 0.685, 0)
	var c := Vector3(0.165, 0.565, -0.03) if at_ease else Vector3(0.325, 0.58, -0.005)
	var on := func(t: float) -> Vector3: return a.lerp(b, t) if t < 1 else b.lerp(c, t - 1)
	var along := func(list: Array, sides: int) -> void: # how far along, and how thick
		var all := []
		for i in range(0, list.size(), 2):
			var p: Vector3 = on.call(list[i])
			all.append_array([p.x, p.y, p.z, list[i + 1]])
		_limb(all, sides)
	_paint(shirt)
	along.call([-0.25, 0.03, 0.0, 0.037, 0.2, 0.037, 0.5, 0.034, 0.85, 0.032, 1.0, 0.033, 1.3, 0.033, 1.6, 0.034, 1.66, 0.03], 12)
	_paint(shirt.lightened(0.3)) # cuffs
	along.call([1.6, 0.03, 1.62, 0.037, 1.74, 0.037, 1.76, 0.028], 12)
	_paint(skin)
	along.call([1.6, 0.024, 1.85, 0.021, 2.0, 0.021], 10)
	var d := (c - b).normalized()
	var side := Vector3(0, 0, -1) # where its thumb is
	var flat := d.cross(side)
	var run := func(list: Array) -> void: # along the hand, to the thumb's side, out of its back, how thick
		var all := []
		for i in range(0, list.size(), 4):
			var p: Vector3 = c + d * list[i] + side * list[i + 1] + flat * list[i + 2]
			all.append_array([p.x, p.y, p.z, list[i + 3]])
		_limb(all, 8)
	run.call([-0.005, 0, 0, 0.02, 0.012, 0, 0, 0.026, 0.03, 0, 0, 0.026, 0.045, 0, 0, 0.018])
	for k in 4:
		var across := 0.0195 - k * 0.013
		var long := [0.034, 0.039, 0.037, 0.029][k] as float
		run.call([0.034, across, 0, 0.0078, 0.04 + long * 0.5, across * 1.08, -0.003, 0.0076, 0.04 + long, across, -0.014, 0.0064, 0.04 + long + 0.004, across, -0.016, 0.003])
	run.call([0.008, 0.018, 0, 0.009, 0.026, 0.034, -0.004, 0.0088, 0.044, 0.038, -0.012, 0.0072, 0.05, 0.038, -0.014, 0.003])


func _head() -> void:
	_paint(skin)
	_tube([0, 0.80, 0.004, 0.036,  0, 0.84, 0.002, 0.031,  0, 0.895, 0, 0.032])
	_tube([0, 0.868, -0.02, 0.012,  0, 0.875, -0.019, 0.032,  0, 0.89, -0.016, 0.05,  0, 0.912, -0.011, 0.064,  0, 0.938, -0.005, 0.074,  0, 0.965, 0, 0.0785,  0, 0.99, 0.002, 0.0755,  0, 1.01, 0.004, 0.064,  0, 1.028, 0.005, 0.04,  0, 1.033, 0.005, 0.01], 24)
	_ball(Vector3(0, 0.931, -0.078), Vector3(0.0115, 0.0105, 0.0135), 12)
	_ball(Vector3(0.078, 0.942, 0.004), Vector3(0.011, 0.021, 0.016), 10)
	mirror(Vector3.RIGHT)
	_paint(skin.lerp(Color(0.8, 0.25, 0.18), 0.16)) # its cheeks
	_ball(Vector3(0.041, 0.919, -0.0535), Vector3(0.0165, 0.012, 0.006), 12)
	mirror(Vector3.RIGHT)
	_paint(Color(0.95, 0.94, 0.92))
	_ball(Vector3(0.029, 0.953, -0.0665), Vector3(0.014, 0.0165, 0.0105), 12)
	mirror(Vector3.RIGHT)
	_paint([Color(0.16, 0.1, 0.06), Color(0.12, 0.24, 0.36), Color(0.14, 0.26, 0.14)][int(shirt.g * 97) % 3])
	_ball(Vector3(0.0275, 0.952, -0.0745), Vector3(0.0098, 0.0125, 0.006), 12)
	mirror(Vector3.RIGHT)
	_paint(Color(0.03, 0.025, 0.03))
	_ball(Vector3(0.0275, 0.952, -0.0783), Vector3(0.0055, 0.0072, 0.004), 8)
	mirror(Vector3.RIGHT)
	_paint(hair.darkened(0.2))
	_limb([0.013, 0.9785, -0.0785, 0.003,  0.027, 0.9825, -0.0745, 0.0052,  0.044, 0.9785, -0.066, 0.003], 6)
	_paint(Color(0.45, 0.14, 0.12).lerp(skin, 0.2))
	_tube([-0.022, 0.9025, -0.0665, 0.0015,  -0.011, 0.897, -0.0685, 0.0034,  0.0, 0.8955, -0.069, 0.0036,  0.011, 0.897, -0.0685, 0.0034,  0.022, 0.9025, -0.0665, 0.0015], 6)
	_paint(hair)
	if beard:
		_ball(Vector3(0, 0.89, -0.018), Vector3(0.063, 0.042, 0.064), 16)
		for side: float in [-1, 1]:
			_tube([0, 0.911, -0.083, 0.006,  side * 0.016, 0.91, -0.08, 0.008,  side * 0.034, 0.9, -0.066, 0.005], 6)
	if cut != "none":
		_ball(Vector3(0, 0.968, 0.014), Vector3(0.087, 0.085, 0.084), 20)
		for side: float in [-1, 1]: # over its brow, to both sides of the parting
			_tube([0.02, 1.03, -0.03, 0.012,  0.02 + side * 0.016, 1.018, -0.062, 0.019,  0.012 + side * 0.044, 0.996, -0.064, 0.017,  side * 0.073, 0.968, -0.036, 0.014,  side * 0.08, 0.94, -0.018, 0.007], 8)
	match cut:
		"long":
			_tube([0, 0.98, 0.05, 0.06,  0, 0.92, 0.06, 0.062,  0, 0.86, 0.066, 0.052,  0, 0.8, 0.068, 0.036,  0, 0.765, 0.066, 0.008], 14)
			scale(Vector3(1.3, 1, 0.85))
			_limb([0.074, 0.97, -0.005, 0.02,  0.083, 0.9, -0.004, 0.02,  0.08, 0.84, -0.012, 0.015,  0.074, 0.81, -0.02, 0.003], 8)
		"bun":
			_ball(Vector3(0, 1.02, 0.07), Vector3(0.043, 0.04, 0.04), 12)
		"curly":
			for k in 22:
				var up := 1.0 - (k + 0.5) / 22.0 * 1.15
				var out := sqrt(maxf(0.0, 1 - up * up))
				var at := Vector3(cos(k * 2.4) * out * 0.083, 0.968 + up * 0.078, 0.02 + sin(k * 2.4) * out * 0.078)
				if at.z > -0.045 or at.y > 1.0: _ball(at, Vector3.ONE * 0.03, 8)
	match hat:
		"straw":
			_paint(Color(0.82, 0.64, 0.3))
			_turned([0.0, 1.002, 0.165, 0.985, 0.168, 0.993, 0.092, 1.012, 0.08, 1.07, 0.05, 1.085, 0.0, 1.087], Vector3.ONE)
			_paint(shirt.darkened(0.25))
			_turned([0.085, 1.012, 0.0935, 1.014, 0.089, 1.035, 0.08, 1.036], Vector3.ONE)
		"cap":
			_paint(shirt.lerp(Color(0.25, 0.2, 0.2), 0.6))
			_ball(Vector3(0, 1.022, 0.012), Vector3(0.1, 0.038, 0.1), 16)
			_turned([0.0, 0.99, 0.088, 0.99, 0.09, 1.015, 0.0, 1.02], Vector3.ONE)
			_ball(Vector3(0, 0.997, -0.075), Vector3(0.055, 0.008, 0.05), 12)
		"hood":
			_paint(shirt.darkened(0.3))
			_ball(Vector3(0, 0.965, 0.03), Vector3(0.1, 0.1, 0.088), 18)
			_turned([0.06, 0.9, 0.1, 0.87, 0.13, 0.79, 0.126, 0.78, 0.05, 0.84], Vector3(1.05, 1, 0.8))


func _paint(color: Color) -> void:
	paint(color, 0.85) # all alike, and so drawn at once


func _ball(at: Vector3, half: Vector3, sides: int) -> void:
	ball(H, sides)
	scale(half)
	move(at * H)


## Turned about y: radius and height by turns, as parts of its own height; then so wide and deep.
func _turned(numbers: Array, size: Vector3) -> void:
	var outline := PackedVector2Array()
	for i in range(0, numbers.size(), 2):
		outline.push_back(Vector2(maxf(numbers[i], 0.001), numbers[i + 1]) * H)
	lathe(outline, 20)
	scale(size)


## A pipe through places: x, y, z and thickness, as parts of its height.
func _tube(numbers: Array, sides := 16) -> void:
	var path := PackedVector4Array()
	for i in range(0, numbers.size(), 4):
		path.push_back(Vector4(numbers[i], numbers[i + 1], numbers[i + 2], numbers[i + 3]) * H)
	pipe(path, sides)


## The same on both sides.
func _limb(numbers: Array, sides := 16) -> void:
	_tube(numbers, sides)
	mirror(Vector3.RIGHT)
