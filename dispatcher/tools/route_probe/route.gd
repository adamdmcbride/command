extends RefCounted

# Compare the launcher's intent with the global device after drawing.
# No layer receipt exists at this pin, even for a Vulkan device.
static func sample(requested: String) -> Dictionary:
	var driver := RenderingServer.get_current_rendering_driver_name()
	var device := RenderingServer.get_rendering_device()
	return {
		"schema": "command.route.v1",
		"job": "viewport_draw",
		"engine": Engine.get_version_info().hash,
		"requested": requested,
		"backend": driver,
		"method": RenderingServer.get_current_rendering_method(),
		"device": device.get_device_name() if device else null,
		"api_version": RenderingServer.get_video_adapter_api_version(),
		"layer_build": null,
		"fallback": null if requested.is_empty() else requested != driver,
		"verdict": classify(driver, device != null),
	}


static func classify(driver: String, has_device: bool) -> String:
	if not has_device:
		return "no_rendering_device"
	if driver == "metal" or driver == "d3d12":
		return "direct_native"
	if driver == "vulkan":
		return "layer_unverified"
	return "unknown_backend"
