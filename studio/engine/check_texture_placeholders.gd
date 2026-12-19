extends SceneTree
# Verify placeholder view types in an isolated Studio Vulkan project.
var _textures := [Texture2DRD.new(), Texture2DArrayRD.new(), TextureCubemapRD.new(), TextureCubemapArrayRD.new(), Texture3DRD.new()]
var _expected := [RenderingDevice.TEXTURE_TYPE_2D, RenderingDevice.TEXTURE_TYPE_2D_ARRAY, RenderingDevice.TEXTURE_TYPE_CUBE, RenderingDevice.TEXTURE_TYPE_CUBE_ARRAY, RenderingDevice.TEXTURE_TYPE_3D]

func _initialize() -> void:
	_start.call_deferred()

func _start() -> void:
	if RenderingServer.get_current_rendering_driver_name().to_lower() != "vulkan" or RenderingServer.get_rendering_device() == null:
		push_error("Requires Studio Vulkan and a rendering device")
		quit(2)
		return
	RenderingServer.call_on_render_thread(_read)

func _read() -> void:
	var rd := RenderingServer.get_rendering_device()
	var failures := 0
	for i in _textures.size():
		var wrapper = _textures[i]
		for cycle in 2:
			var rid: RID = wrapper.get_rid()
			var image := RenderingServer.texture_get_rd_texture(rid)
			var actual := -1
			if image.is_valid() and rd.texture_is_valid(image):
				actual = int(rd.texture_get_format(image).texture_type)
			if actual != _expected[i] or wrapper.get_rid() != rid:
				failures += 1
			print("RD_PLACEHOLDER class=%s cycle=%d expected=%d actual=%d" % [wrapper.get_class(), cycle, _expected[i], actual])
			wrapper.texture_rd_rid = RID()
	_done.call_deferred(failures)

func _done(failures: int) -> void:
	_textures.clear()
	quit(1 if failures else 0)
