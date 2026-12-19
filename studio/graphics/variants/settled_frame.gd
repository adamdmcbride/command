extends RefCounted
## For a frozen visual test only. Never stall gameplay for a shader.
## Preserve every raw hash, including the first image before pipelines are ready.
static func capture(view: Viewport, label: String, limit: int = 80) -> Image:
	if not RenderingServer.has_method("get_rendering_not_ready_reasons"):
		push_error("Renderer readiness unavailable for " + label)
		return null
	var previous := PackedByteArray()
	var streak := 0
	for i in limit:
		await RenderingServer.frame_post_draw
		var pending := int(RenderingServer.call("get_rendering_not_ready_reasons"))
		var image := view.get_texture().get_image()
		if image == null or image.is_empty():
			push_error("Empty frame for " + label)
			return null
		var hash_ctx := HashingContext.new()
		hash_ctx.start(HashingContext.HASH_SHA256)
		hash_ctx.update(image.get_data())
		var digest := hash_ctx.finish()
		print("CAPTURE ", label, " ", i, " ", pending, " ", digest.hex_encode(), " ", image.get_size())
		streak = (streak + 1 if previous == digest else 1) if pending == 0 else 0
		previous = digest
		# A completed job may still need a draw before its pipeline is bound.
		if i >= 3 and streak >= 3:
			return image
	push_error("No ready, stable frame for %s in %d draws" % [label, limit])
	return null
