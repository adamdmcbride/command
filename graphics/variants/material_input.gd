## Studio binds only the graph's selected ID. Rejection returns control to the graph.
extends RefCounted

static func digest(bytes: PackedByteArray) -> String:
	var ctx := HashingContext.new()
	ctx.start(HashingContext.HASH_SHA256)
	ctx.update(bytes)
	return ctx.finish().hex_encode()

static func read_checked(path: String, sha: String, length := -1) -> PackedByteArray:
	if not path.begins_with("res://") or ".." in path or not FileAccess.file_exists(path):
		return PackedByteArray()
	if length >= 0 and FileAccess.get_size(path) != length:
		return PackedByteArray()
	var data := FileAccess.get_file_as_bytes(path)
	return data if not data.is_empty() and digest(data) == sha else PackedByteArray()

static func bind_selected(asset: Dictionary, selected: String, material: BaseMaterial3D) -> Dictionary:
	var matches := (asset.variants as Array).filter(func(v): return v.id == selected)
	if matches.size() != 1 or material == null:
		return {}
	var v: Dictionary = matches[0]
	var contract: Dictionary = asset.material
	if material.get_meta("extras", {}).get("bar_shared_base_color_texture") != contract.token:
		return {}
	if material.transparency != BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR or not is_equal_approx(material.alpha_scissor_threshold, contract.alpha_cutoff) or material.cull_mode != BaseMaterial3D.CULL_DISABLED:
		return {}
	var limit := Limits.axis(RenderingServer.get_rendering_device(),Graph.TRIAL_MAX_AXIS)
	if not Limits.valid(v,limit):
		return {}
	var size := Vector2i(int(v.width),int(v.height))
	var data := read_checked(v.path, v.sha256,int(v.source_bytes))
	if data.is_empty() or data.size() != int(v.source_bytes):
		return {}
	if String(v.path).ends_with(".stex"):
		if not Limits.raw_stream(data,v,limit) or not ClassDB.can_instantiate("StreamedTexture2D"):
			return {}
		var stream: Texture2D = ClassDB.instantiate("StreamedTexture2D")
		if stream.call("load",v.path) != OK or stream.get_size() != Vector2(size):
			return {}
		material.albedo_texture = stream
		material.albedo_texture_force_srgb = true
		return {"asset":asset.asset_id,"variant":selected,"sha256":v.sha256,"bytes":int(v.resident_bytes),"levels":int(v.levels),"bound":material.albedo_texture == stream}
	var image := Image.new()
	match String(v.path).get_extension():
		"ktx2":
			if not Limits.uastc(data,v,limit):
				return {}
			if image.load_ktx_from_buffer(data) != OK or not image.is_compressed():
				return {}
		"rgba8":
			if data.size() != int(v.resident_bytes):
				return {}
			image = Image.create_from_data(size.x, size.y, true, Image.FORMAT_RGBA8, data)
		_:
			return {}
	if image.get_size() != size or image.get_data_size() != int(v.resident_bytes) or image.get_mipmap_count()+1 != int(v.levels):
		return {}
	var texture := ImageTexture.create_from_image(image)
	if texture == null or texture.get_size() != Vector2(size):
		return {}
	material.albedo_texture = texture
	material.albedo_texture_force_srgb = true
	return {"asset":asset.asset_id, "variant":selected, "sha256":v.sha256, "bytes":image.get_data_size(),
		"levels":image.get_mipmap_count()+1, "format":image.get_format(), "bound":material.albedo_texture == texture}

const Limits := preload("res://texture_limits.gd")
const Graph := preload("res://foundation/render_graph_v1.gd")

static func apply(asset: Dictionary, facts: Dictionary, material: BaseMaterial3D) -> Dictionary:
	var request := facts.duplicate(true)
	request.max_axis = Limits.axis(RenderingServer.get_rendering_device(),int(request.get("max_axis",0)))
	var failed: Array = request.get("unavailable", [])
	request.unavailable = failed
	for attempt in asset.variants.size() + 1:
		var decision := Graph.choose_asset(asset, request)
		if not decision.get("ok", false):
			return {"decision":decision,"failed":failed}
		var id := String(decision.selected)
		if failed.has(id):
			break
		var receipt := bind_selected(asset, id, material)
		if not receipt.is_empty():
			return {"decision":decision,"failed":failed,"binding":receipt}
		failed.append(id)
	return {"failed":failed}
