extends RefCounted
## Shared by Studio preview, Command and exported games. Inputs are measured
## capabilities and remaining residency, not a choice of graphics backend.
## A decision is a plan. Only the caller can confirm a resource actually bound.
const CANVAS_SETTING := "rendering/one_mode/auto_canvas_scale"
const TRIAL_MAX_AXIS := 4096


## RenderingDevice describes the selected route. Keep driver-specific features
## separate. A buffer address alone says nothing about bindless descriptors.
const DEVICE_FEATURES := {
	"metalfx_spatial":"SUPPORTS_METALFX_SPATIAL", "metalfx_temporal":"SUPPORTS_METALFX_TEMPORAL",
	"buffer_address":"SUPPORTS_BUFFER_DEVICE_ADDRESS", "image_atomic":"SUPPORTS_IMAGE_ATOMIC_32_BIT",
	"ray_query":"SUPPORTS_RAY_QUERY", "ray_query_hardware":"SUPPORTS_RAY_QUERY_HARDWARE",
	"ray_pipeline":"SUPPORTS_RAYTRACING_PIPELINE", "rate_map":"SUPPORTS_RASTERIZATION_RATE_MAP",
}
const DEVICE_LIMITS := {
	"texture_2d":"LIMIT_MAX_TEXTURE_SIZE_2D", "invocations":"LIMIT_MAX_COMPUTE_WORKGROUP_INVOCATIONS",
	"push_bytes":"LIMIT_MAX_PUSH_CONSTANT_SIZE", "uniform_bytes":"LIMIT_MAX_UNIFORM_BUFFER_SIZE",
	"storage_buffers":"LIMIT_MAX_STORAGE_BUFFERS_PER_SHADER_STAGE",
}


## One lean can run clustered Forward+ on a device with only 16 textures
## per stage. Preserve the reported method on that route. Keep the legacy
## fallback inference for paths outside Studio One.
static func _stage_limit(facts: Dictionary, textures: int, frame: String) -> void:
	facts.limits["textures_stage"] = textures
	if frame == "auto" and facts.get("driver") == "vulkan" and facts.get("one_mode") == "lean":
		return
	if facts.method == "forward_plus" and textures > 0 and textures < 48:
		facts.method = "mobile"
		facts["method_note"] = "asked for forward_plus; this card has %d textures a stage" % textures


static func read_device(facts: Dictionary, device: RenderingDevice) -> void:
	facts["pipeline_cache_uuid"] = device.get_device_pipeline_cache_uuid()
	facts["one_mode"] = OS.get_environment("GODOT_ONE_MODE")
	var textures := device.limit_get(RenderingDevice.LIMIT_MAX_TEXTURES_PER_SHADER_STAGE)
	_stage_limit(facts, textures, OS.get_environment("GODOT_ONE_FRAME"))
	for name in DEVICE_FEATURES:
		var feature: String = DEVICE_FEATURES[name]
		facts.features[name] = ClassDB.class_has_integer_constant("RenderingDevice", feature) and device.has_feature(ClassDB.class_get_integer_constant("RenderingDevice", feature))
	for name in DEVICE_LIMITS:
		var limit: String = DEVICE_LIMITS[name]
		if ClassDB.class_has_integer_constant("RenderingDevice", limit):
			facts.limits[name] = device.limit_get(ClassDB.class_get_integer_constant("RenderingDevice", limit)) & 0x7fffffffffff
	var usage := RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT
	facts.formats["rgba16f_sampled_color"] = device.texture_is_format_supported_for_usage(RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT, usage)
	facts.formats["r11g11b10_sampled_color"] = device.texture_is_format_supported_for_usage(RenderingDevice.DATA_FORMAT_B10G11R11_UFLOAT_PACK32, usage)


## Scope the calibration to the driver that rendered it. Reuse across launches
## requires a pipeline cache identity. This key grants no driver approval.
static func device_key(facts: Dictionary) -> String:
	if facts.get("diagnostic_overrides", false) or not OS.get_environment("GODOT_RENDER_CAPS").is_empty():
		return ""
	var fields := {}
	for name in ["system", "engine", "method", "driver", "adapter", "api_version", "pipeline_cache_uuid"]:
		var value = facts.get(name)
		if not value is String or value.strip_edges().is_empty():
			return ""
		fields[name] = value
	for name in ["driver_info", "one_mode", "features", "limits", "formats", "subgroup"]:
		fields[name] = facts.get(name)
	return JSON.stringify(fields, "", true).sha256_text()


static func choose_asset(manifest: Dictionary, facts: Dictionary) -> Dictionary:
	var requested := str(facts.get("requested", ""))
	var result := {"ok": false, "asset_id": str(manifest.get("asset_id", "")), "requested": requested,
		"selected": "", "variant": {}, "reason": "invalid_manifest", "rejected": [],
		"fallback": false, "resident_bytes": 0}
	if result.asset_id == "" or requested == "" or not manifest.get("variants") is Array:
		return result
	var rows := {}
	for row in manifest.variants:
		if not row is Dictionary or not row.get("id") is String or row.id == "" or rows.has(row.id):
			return result
		rows[row.id] = row
	var visited := {}
	var id := requested
	while id != "":
		if visited.has(id) or not rows.has(id):
			result.reason = "fallback_cycle" if visited.has(id) else "missing_variant"
			return result
		visited[id] = true
		var variant: Dictionary = rows[id]
		var refusal := _refusal(variant, facts)
		if refusal == "":
			result.ok = true
			result.selected = id
			result.variant = variant.duplicate(true)
			result.fallback = id != requested
			result.reason = "fallback" if result.fallback else "requirements_met"
			result.resident_bytes = int(variant.resident_bytes)
			return result
		result.rejected.append({"id": id, "reason": refusal})
		result.reason = refusal
		id = str(variant.get("fallback", ""))
	return result


static func _refusal(row: Dictionary, facts: Dictionary) -> String:
	if row.id in facts.get("unavailable", []):
		return "unavailable"
	var limit := mini(TRIAL_MAX_AXIS, int(facts.get("max_axis", 0)))
	var w := int(row.get("width", 0))
	var h := int(row.get("height", 0))
	if w < 1 or h < 1 or maxi(w, h) > limit:
		return "axis_limit"
	if not row.get("requires") is Array or row.requires.is_empty():
		return "missing_requirements"
	for requirement in row.requires:
		if requirement not in facts.get("available", []):
			return "missing_" + str(requirement)
	var cost := int(row.get("resident_bytes", 0))
	if cost < 1 or cost > int(facts.get("budget_bytes", 0)):
		return "residency_budget"
	return ""


## At project setup. The fork makes the final decision per viewport after
## culling, including screen reads, empty HUDs and unsupported post effects.
static func allow_canvas_scale(enabled: bool) -> void:
	ProjectSettings.set_setting(CANVAS_SETTING, enabled)


## The launcher supplies a runtime-specific qualification set after checking
## the kit, Mesa driver and device. Never persist these decisions to disk.
const VERIFIED := "rendering/one_mode/verified_techniques"
const CEG_GRID_SETTING := "rendering/one_mode/auto_ceg_grid"
const TECHNIQUES := {
	"sensor_rgb": ["rendering/one_mode/auto_sensor_rgb", "COMMAND_PI_SENSOR_RGB"],
	"particle_ids": ["rendering/one_mode/auto_particle_ids", "COMMAND_PI_PARTICLE_IDS"],
	"compact_rigs": ["rendering/one_mode/auto_compact_rigs", "COMMAND_PI_COMPACT_RIGS"],
	"compact_orders": ["rendering/one_mode/auto_compact_orders", "COMMAND_PI_COMPACT_ORDERS"],
	"scale_canvas": [CANVAS_SETTING, "COMMAND_PI_CANVAS_SCALE"],
	"ground_corners": ["rendering/one_mode/auto_ground_volume", "COMMAND_PI_GROUND_CORNERS"],
	"leaf_normals": ["rendering/one_mode/auto_leaf_cut", "COMMAND_PI_LEAF_CUT"],
	"ceg_grid": [CEG_GRID_SETTING, "COMMAND_PI_CEG_WIDTH"],
	"atlas_tap": ["rendering/one_mode/auto_atlas_tap", "COMMAND_PI_ATLAS_TAP"],
	"fog_tap": ["rendering/one_mode/auto_fog_tap", "COMMAND_PI_FOG_TAP"],
}
static var _managed := {}
static var _whole_grid := false


## These Game shader variants differ from the original client's particle paths.
const GAME_TECHNIQUES := {
	"ceg_native_ids": ["rendering/one_mode/auto_ceg_native_ids", "COMMAND_CEG_NATIVE_IDS"],
	"ceg_idle_copy": ["rendering/one_mode/auto_ceg_idle_copy", "COMMAND_CEG_IDLE_COPY"],
}
## The last attached world owns new choices. A displaced world can still
## receive option changes and exit signals while its successor loads.
static var _owners: Array[int] = []


static func configure(owner: Node, auto: bool, facts: Dictionary, allowed: Array) -> Dictionary:
	var id := owner.get_instance_id()
	if not _owners.has(id):
		_owners.append(id)
	elif _owners.back() != id:
		return {}
	var key := device_key(facts)
	var mode := OS.get_environment("GODOT_ONE_MODE")
	var active: bool = (auto and not key.is_empty()
		and facts.get("driver") == "vulkan" and facts.get("method") == "forward_plus"
		and mode in ["lean", "full"] and facts.get("one_mode") == mode
		and OS.get_environment("GODOT_ONE_FRAME") == "auto")
	if OS.get_environment("GODOT_ONE_TRACE") == "1":
		print("ONE_DEVICE ", JSON.stringify({"device_key":key, "api":facts.get("api_version"), "driver":facts.get("driver"), "mode":facts.get("one_mode"), "auto":active}))
	return _apply(active, key, allowed)


static func release(owner: Node) -> void:
	var id := owner.get_instance_id()
	if not _owners.is_empty() and _owners.back() == id:
		_apply(false, "", [])
	_owners.erase(id)


static func enabled(id: String) -> bool:
	var pair: Array = GAME_TECHNIQUES[id]
	if OS.has_environment(pair[1]):
		return OS.get_environment(pair[1]) == "1"
	return _managed.has(pair[0]) and is_same(ProjectSettings.get_setting(pair[0], false), true)


static func qualification(row: Dictionary, scope: String) -> String:
	if scope.is_empty() or not is_same(row.get("scope"), scope):
		return "unverified_route"
	for key in ["compatible", "pixels_exact", "ticks_exact", "executed", "clean"]:
		if not is_same(row.get(key), true):
			return key + "_unverified"
	var result := str(row.get("performance", ""))
	return result if result in ["neutral", "faster"] else "performance_unverified"


## Whole-row uploads bypass the region planner. Only use the 64-wide layout
## when the measured route explicitly included both settings.
static func _grid_matches(row: Dictionary) -> bool:
	var whole := OS.get_environment("COMMAND_PI_WHOLE_ROWS") == "1"
	return is_same(row.get("whole_rows", false), whole) and (not whole or is_same(row.get("width"), 64))


static func qualified_whole_grid() -> bool:
	return _whole_grid and OS.get_environment("COMMAND_PI_WHOLE_ROWS") == "1"


## Standalone policy fixtures cannot override a live owner's choices.
static func apply_verified(auto: bool) -> Dictionary:
	if not _owners.is_empty():
		return {}
	return _apply(auto, "", TECHNIQUES.keys())


static func _apply(auto: bool, device: String, allowed: Array) -> Dictionary:
	# Release our own previous choices on reconfiguration. Leave explicit
	# settings and diagnostic overrides in charge of their own techniques.
	for key in _managed:
		if is_same(ProjectSettings.get_setting(key, null), true):
			ProjectSettings.set_setting(key, null)
	_managed.clear()
	_whole_grid = false
	var records: Variant = ProjectSettings.get_setting(VERIFIED, {})
	if not auto or not records is Dictionary or records.is_empty():
		return {}
	var scope := OS.get_environment("COMMAND_GRAPH_SCOPE")
	var decisions := {}
	for id in allowed:
		var pair: Array = TECHNIQUES.get(id, GAME_TECHNIQUES.get(id, []))
		if pair.is_empty():
			continue
		var key: String = pair[0]
		var env: String = pair[1]
		if OS.has_environment(env) or ProjectSettings.has_setting(key):
			decisions[id] = "explicit"
			continue
		var row: Variant = records.get(id)
		var reason := qualification(row, scope) if row is Dictionary else "unverified"
		if device != "" and reason in ["neutral", "faster"] and not is_same(row.get("device_key"), device):
			reason = "unverified_device"
		if id == "ceg_grid" and reason in ["neutral", "faster"] and not _grid_matches(row):
			reason = "unverified_layout"
		decisions[id] = reason
		if reason in ["neutral", "faster"]:
			ProjectSettings.set_setting(key, true)
			_managed[key] = true
			if id == "ceg_grid":
				_whole_grid = row.get("whole_rows", false)
	print("ONE_POLICY ", JSON.stringify(decisions))
	return decisions


## This opt-in only selects the shader. A valid grid pair and terrain
## envelope must also be bound for a fragment to take the short path.
static func fog_envelope(shader: Shader, explored: bool) -> Shader:
	if explored or OS.get_environment("COMMAND_PI_FOG_BOUNDS") != "1" or not shader.code.contains("#define PI_NO_READS"):
		return shader
	if RenderingServer.get_current_rendering_driver_name() != "vulkan":
		return shader
	var trial := Shader.new()
	trial.code = "#define PI_FOG_BOUNDS\n" + shader.code
	return trial


## Union of all four channels in both endpoints. One additional cell
## beyond cubic support keeps boundary rounding on the normal path.
static func fog_extent(a: PackedByteArray, b: PackedByteArray, size: Vector2i) -> Vector4:
	if size.x < 1 or size.y < 1 or maxi(size.x, size.y) > TRIAL_MAX_AXIS or a.size() != size.x * size.y * 4 or b.size() != a.size():
		return Vector4(0, 0, 1, 1)
	var left := size.x
	var top := size.x * size.y
	var right := -1
	var bottom := -1
	var first := a.to_int32_array()
	var last := b.to_int32_array()
	for i in first.size():
		if (first[i] | last[i]) != 0:
			var x := i % size.x
			left = mini(left, x)
			right = maxi(right, x)
			top = mini(top, i)
			bottom = maxi(bottom, i)
	if right < 0:
		return Vector4(1, 1, 0, 0)
	return Vector4(left - 3, floori(float(top) / size.x) - 3, right + 4, floori(float(bottom) / size.x) + 4) / Vector4(size.x, size.y, size.x, size.y)


## This RF image is the immutable texture sampled by fog. Terrain
## deformation uses a distinct live RID. Whole replacements retag it.
static func tag_fog_heights(texture: ImageTexture, image: Image) -> void:
	if (not sensor_tiles() and OS.get_environment("COMMAND_PI_FOG_BOUNDS") != "1") or texture == null or image.get_format() != Image.FORMAT_RF:
		return
	var low := INF
	var high := -INF
	for h in image.get_data().to_float32_array():
		if not is_finite(h):
			return
		low = minf(low, h)
		high = maxf(high, h)
	if low > -32000.0 and high < 32000.0:
		texture.set_meta(&"fog_range", Vector2(low - 2.0, high + 2.0))

static func sensor_tiles() -> bool:
	return OS.get_environment("COMMAND_PI_RIMS") == "1" and OS.get_environment("COMMAND_PI_FOG_BOUNDS") != "1" and OS.get_environment("COMMAND_SHADER_TIER") == "pi5" and RenderingServer.get_current_rendering_driver_name() == "vulkan"

static func sensor_tile_shader(shader: Shader) -> Shader:
	if not sensor_tiles() or not shader.code.contains("#define PI_NO_READS"):
		return shader
	var trial  :=  Shader.new()
	trial.code = "#define PI_RIMS\n" + shader.code
	return trial

static func sensor_tile_mesh() -> ArrayMesh:
	var verts := PackedVector3Array()
	var indices := PackedInt32Array()
	for j in 16:
		for i in 24:
			var base := verts.size()
			for k in 4:
				var x := float(i + k % 2) / 12.0 - 1.0
				var y := float(j + (k >> 1)) / 8.0 - 1.0
				verts.push_back(Vector3(x, y, float(j * 24 + i)))
			for v: int in [0, 1, 2, 2, 1, 3]:
				indices.push_back(base + v)
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = verts
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh
