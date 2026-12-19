extends CommandModel
## A person 1.75 m tall, standing as CommandCharacters.make_person's bones rest. Few triangles: there are hundreds of them. Paints that differ only in
## colour are drawn as one.

const H := 1.75
var shirt := Color(0.85, 0.36, 0.2)

func _make() -> void:
	var skin := Color(0.87, 0.66, 0.52)
	paint(Color(0.2, 0.26, 0.38), 0.9)
	tube([0, 0.47, 0, 0.06,  0, 0.53, 0, 0.085,  0, 0.585, 0, 0.075])
	limb([0.057, 0.53, 0, 0.056,  0.056, 0.40, -0.003, 0.047,  0.055, 0.28, -0.008, 0.037,  0.055, 0.16, 0.002, 0.034,  0.055, 0.04, 0.01, 0.031])
	paint(shirt, 0.9)
	tube([0, 0.54, 0, 0.09,  0, 0.64, 0, 0.085,  0, 0.765, 0, 0.1,  0, 0.825, 0, 0.034])
	limb([0.085, 0.785, 0, 0.03,  0.125, 0.79, 0, 0.037,  0.2, 0.711, 0, 0.029])
	paint(skin, 0.9)
	limb([0.185, 0.726, 0, 0.022,  0.24, 0.67, 0, 0.023,  0.325, 0.58, -0.005, 0.016,  0.372, 0.53, -0.006, 0.012])
	tube([0, 0.80, 0, 0.034,  0, 0.885, 0, 0.03])
	ball(0.066 * H, 8)
	move(Vector3(0, 0.925, -0.004) * H)
	paint(Color(0.23, 0.14, 0.09), 0.9)
	ball(0.07 * H, 8)
	move(Vector3(0, 0.95, 0.012) * H)
	paint(Color(0.16, 0.13, 0.12), 0.9)
	limb([0.055, 0.028, 0.03, 0.025,  0.055, 0.03, -0.02, 0.03,  0.055, 0.022, -0.1, 0.018])

## A pipe through places: x, y, z and thickness, as parts of its height.
func tube(numbers: Array) -> void:
	var path := PackedVector4Array()
	for i in range(0, numbers.size(), 4):
		path.push_back(Vector4(numbers[i], numbers[i + 1], numbers[i + 2], numbers[i + 3]) * H)
	pipe(path, 7)

## The same on both sides.
func limb(numbers: Array) -> void:
	tube(numbers)
	mirror(Vector3.RIGHT)
