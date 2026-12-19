extends SceneTree

const Route = preload("route.gd")


func _initialize() -> void:
	for case in [
		["metal", true, "direct_native"],
		["d3d12", true, "direct_native"],
		["vulkan", true, "layer_unverified"],
		["vulkan", false, "no_rendering_device"],
		["other", true, "unknown_backend"],
	]:
		if Route.classify(case[0], case[1]) != case[2]:
			push_error(str(case))
			quit(1)
			return
	var record := Route.sample("vulkan")
	if record.verdict != "no_rendering_device" or record.layer_build != null:
		push_error(str(record))
		quit(1)
		return
	if Route.sample("").fallback != null:
		quit(1)
		return
	print("Route negatives passed")
	quit()
