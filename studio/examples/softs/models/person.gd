extends CommandModel
## A person 1.75 m tall, standing as CommandCharacters.make_person's bones rest: arms half down, facing -z.

const H := 1.75

func _make() -> void:
	var shirt := Color(0.85, 0.36, 0.2)
	var skin := Color(0.87, 0.66, 0.52)
	var trousers := Color(0.2, 0.26, 0.38)
	paint(trousers, 0.9)
	tube([0, 0.47, 0, 0.055,  0, 0.50, 0, 0.073,  0, 0.54, 0, 0.076,  0, 0.585, 0, 0.066])
	scale(Vector3(1.25, 1, 0.92))
	limb([0.057, 0.53, 0, 0.056,  0.057, 0.46, 0, 0.055,  0.056, 0.38, -0.003, 0.046,  0.055, 0.31, -0.007, 0.038,  0.055, 0.28, -0.008, 0.037,
		0.055, 0.25, -0.007, 0.036,  0.055, 0.16, 0.002, 0.034,  0.055, 0.055, 0.01, 0.031])
	paint(shirt, 0.9)
	tube([0, 0.54, 0, 0.07,  0, 0.545, 0, 0.0765,  0, 0.60, 0, 0.07,  0, 0.66, 0, 0.07,  0, 0.71, 0, 0.079,  0, 0.765, 0, 0.081,  0, 0.80, 0, 0.066,  0, 0.825, 0, 0.034])
	scale(Vector3(1.3, 1, 0.86))
	limb([0.085, 0.785, 0, 0.03,  0.105, 0.795, 0, 0.036,  0.125, 0.79, 0, 0.037,  0.15, 0.763, 0, 0.033,  0.19, 0.721, 0, 0.029,  0.2, 0.711, 0, 0.029])
	paint(skin, 0.7)
	limb([0.185, 0.726, 0, 0.022,  0.21, 0.70, 0, 0.023,  0.225, 0.685, 0, 0.024,  0.24, 0.67, 0, 0.023,  0.28, 0.627, -0.002, 0.021,  0.325, 0.58, -0.005, 0.016,
		0.342, 0.562, -0.006, 0.021,  0.36, 0.543, -0.006, 0.019,  0.372, 0.53, -0.006, 0.008])
	tube([0, 0.80, 0, 0.034,  0, 0.84, 0, 0.029,  0, 0.885, 0, 0.03])
	ball(0.066 * H, 24)
	scale(Vector3(0.88, 1.15, 1.0))
	move(Vector3(0, 0.925, -0.004) * H)
	ball(0.012 * H, 10)
	move(Vector3(0, 0.918, -0.07) * H)
	paint(Color(0.1, 0.09, 0.1), 0.3)
	ball(0.008 * H, 10)
	move(Vector3(0.022, 0.936, -0.06) * H)
	mirror(Vector3.RIGHT)
	paint(Color(0.23, 0.14, 0.09), 0.8)
	ball(0.07 * H, 24)
	scale(Vector3(0.9, 1.0, 1.0))
	move(Vector3(0, 0.95, 0.012) * H)
	paint(Color(0.16, 0.13, 0.12), 0.6)
	limb([0.055, 0.024, 0.032, 0.014,  0.055, 0.032, 0.024, 0.03,  0.055, 0.032, -0.01, 0.03,  0.055, 0.026, -0.06, 0.026,  0.055, 0.022, -0.095, 0.02,  0.055, 0.02, -0.104, 0.008])

## A pipe through places: x, y, z and thickness, as parts of its height.
func tube(numbers: Array) -> void:
	var path := PackedVector4Array()
	for i in range(0, numbers.size(), 4):
		path.push_back(Vector4(numbers[i], numbers[i + 1], numbers[i + 2], numbers[i + 3]) * H)
	pipe(path, 16)

## The same on both sides.
func limb(numbers: Array) -> void:
	tube(numbers)
	mirror(Vector3.RIGHT)
