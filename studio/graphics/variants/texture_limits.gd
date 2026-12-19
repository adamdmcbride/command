## Checks bounds before a texture or streamed mip allocation. This trial only
## admits complete 2D chains, including non-square and non-power-of-two images.
extends RefCounted

const Graph := preload("res://foundation/render_graph_v1.gd")

static func axis(device: RenderingDevice, supplied: int) -> int:
	var limit := mini(supplied, Graph.TRIAL_MAX_AXIS)
	if device != null:
		for kind in [RenderingDevice.LIMIT_MAX_TEXTURE_SIZE_2D, RenderingDevice.LIMIT_MAX_FRAMEBUFFER_WIDTH, RenderingDevice.LIMIT_MAX_FRAMEBUFFER_HEIGHT]:
			limit = mini(limit, device.limit_get(kind))
	return limit

static func region(size: Vector2i, start: Vector2i, extent: Vector2i, limit: int) -> bool:
	if mini(size.x,size.y) <= 0 or maxi(size.x,size.y) > mini(limit,Graph.TRIAL_MAX_AXIS):
		return false
	if start.x < 0 or start.y < 0 or extent.x <= 0 or extent.y <= 0:
		return false
	return start.x <= size.x - extent.x and start.y <= size.y - extent.y

static func valid(row: Dictionary, limit: int) -> bool:
	for key in ["width","height","levels","resident_bytes","source_bytes"]:
		var v = row.get(key)
		if not (v is int or v is float) or not is_finite(float(v)) or v <= 0 or v > 134217728 or int(v) != v:
			return false
	if row.width > limit or row.height > limit:
		return false
	var size := Vector2i(int(row.width),int(row.height))
	if not region(size,Vector2i.ZERO,size,limit):
		return false
	var levels := 0
	var bytes := 0
	var blocks := str(row.get("path","")).ends_with(".ktx2")
	while true:
		levels += 1
		bytes += ((size.x+3)>>2) * ((size.y+3)>>2) * 16 if blocks else size.x*size.y*4
		if size == Vector2i.ONE:
			break
		size = Vector2i(size.x >> 1, size.y >> 1).max(Vector2i.ONE)
	return int(row.levels) == levels and int(row.resident_bytes) == bytes

## GSTF v1 raw RGBA8. Check the entire table, including the largest future
## promotion, before exposing the stream to the engine. Reject predictor/Zstd.
static func raw_stream(data: PackedByteArray, row: Dictionary, limit: int) -> bool:
	if not valid(row,limit) or data.size() != row.source_bytes or data.size() < 44 or data.slice(0,4).get_string_from_ascii() != "GSTF":
		return false
	var levels := int(row.levels)
	var tail := 28 + levels*8
	if tail + 16 + int(row.resident_bytes) != data.size():
		return false
	var expected := [1,int(row.width),int(row.height),int(row.resident_bytes),Image.FORMAT_RGBA8,levels-1]
	for i in expected.size():
		if data.decode_u32(4+i*4) != expected[i]:
			return false
	if data.decode_u64(tail) != 0 or data.decode_u64(tail+8) != 0:
		return false
	var offset := 0
	for i in levels:
		var length := maxi(1,int(row.width)>>i)*maxi(1,int(row.height)>>i)*4
		if data.decode_u32(28+i*8) != offset or data.decode_u32(32+i*8) != length:
			return false
		offset += length
	return true

## For callers owning a device RID. No format substitution or resizing.
static func create_rgba8(device: RenderingDevice, row: Dictionary, pixels: PackedByteArray, limit: int) -> RID:
	if device == null or not valid(row,axis(device,limit)) or not str(row.get("path","")).ends_with(".rgba8"):
		return RID()
	if pixels.size() != row.resident_bytes or pixels.size() != row.source_bytes:
		return RID()
	var format := RDTextureFormat.new()
	format.width = int(row.width)
	format.height = int(row.height)
	format.mipmaps = int(row.levels)
	format.format = RenderingDevice.DATA_FORMAT_R8G8B8A8_UNORM
	format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	if not device.texture_is_format_supported_for_usage(format.format,format.usage_bits):
		return RID()
	return device.texture_create(format,RDTextureView.new(),[pixels])

static func uastc(data: PackedByteArray, row: Dictionary, limit: int) -> bool:
	if not valid(row,limit) or data.size() != row.source_bytes or data.size() < 80+24*int(row.levels):
		return false
	if data.slice(0,12).hex_encode() != "ab4b5458203230bb0d0a1a0a":
		return false
	# UASTC, two dimensions, no array or cube, Zstd supercompression.
	var fields := [0,1,int(row.width),int(row.height),0,0,1,int(row.levels),2]
	for i in fields.size():
		if data.decode_u32(12+4*i) != fields[i]:
			return false
	var end := data.size()
	for i in int(row.levels):
		var p := 80+24*i
		var offset := data.decode_u64(p)
		var stored := data.decode_u64(p+8)
		var width := maxi(1,int(row.width)>>i)
		var height := maxi(1,int(row.height)>>i)
		if offset < 80+24*int(row.levels) or stored < 1 or offset > end-stored:
			return false
		if data.decode_u64(p+16) != ((width+3)>>2)*((height+3)>>2)*16:
			return false
		end = offset
	return true
