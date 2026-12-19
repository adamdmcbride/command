# A copy of Command's godot/foundation/impostor_v1.gd (which knows no game), for rt_gate's 'impostor'.
extends RefCounted
## Flat stand-ins: far things drawn as two triangles with a picture of themselves, from
## pictures made here at load out of their own meshes (looked at from FRAMES x FRAMES
## directions of the upper half, since a strategy view looks down). All kinds, all teams
## in one draw. All renderers; no pass reads the screen. Knows no game.
##
##   await impostors.bake(tree, [mesh, ...])       behind a loading screen
##   impostors.node                                a MultiMeshInstance3D to put in a world
##   impostors.put([[kind, transform, team_colour], ...])
##   ImpostorsV1.wanted(size_px, tier)             whether a thing is far enough, with hysteresis
##
## Nothing a player must see gets smaller: a stand-in covers at least `least_px` pixels,
## and what is selected or may be shot at is drawn the same way as what is not. Team
## colour: the whole thing is tinted by it, as much as `tint` says.

const FRAMES := 8
const SHADER := """shader_type spatial;
render_mode cull_disabled;
uniform sampler2D looks : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D faces : filter_linear_mipmap, repeat_disable;
uniform vec4 kinds[32];                        // middle x y z, radius
uniform float kind_count = 1.0;
uniform float frames = 8.0;
uniform float tint = 0.0;
uniform float least = 0.0;                     // of the picture's height
uniform bool heights = false;                  // faces.b is the height (traced), not how far it faces the eye
void vertex() {
	int kind = int(INSTANCE_CUSTOM.x + 0.5);
	vec4 ball = kinds[kind];
	float scale = length(MODEL_MATRIX[1].xyz);
	vec3 middle = (MODEL_MATRIX * vec4(ball.xyz, 1.0)).xyz;
	// from the thing to the eye, as the thing sees it
	vec3 eye = normalize((inverse(mat3(MODEL_MATRIX)) * (CAMERA_POSITION_WORLD - middle)));
	eye.y = max(eye.y, 0.02);
	eye /= dot(abs(eye), vec3(1.0));
	vec2 place = vec2(eye.x + eye.z, eye.x - eye.z) * 0.5 + 0.5;
	vec2 frame = clamp(round(place * (frames - 1.0)), vec2(0.0), vec2(frames - 1.0));
	vec2 back = frame / (frames - 1.0) * 2.0 - 1.0;
	vec3 look = vec3(back.x + back.y, 0.0, back.x - back.y) * 0.5;
	look.y = 1.0 - abs(look.x) - abs(look.z);
	look = normalize(look + vec3(0.0, 0.0001, 0.0));
	vec3 right = abs(look.y) > 0.999 ? vec3(1.0, 0.0, 0.0) : normalize(cross(vec3(0.0, 1.0, 0.0), look));
	vec3 up = cross(look, right);
	float far = -(VIEW_MATRIX * vec4(middle, 1.0)).z;
	float size = max(ball.w, least * far / abs(PROJECTION_MATRIX[1][1]) / max(scale, 0.0001));
	UV = (frame + UV) / frames;
	UV.y = (UV.y + float(kind)) / kind_count;
	VERTEX = ball.xyz + (right * VERTEX.x + up * VERTEX.y) * 2.0 * size;
	NORMAL = look;
	TANGENT = right;
	BINORMAL = up;
}
void fragment() {
	vec4 seen = texture(looks, UV);
	vec4 face = texture(faces, UV);
	if (heights) { vec2 n = face.rg * 2.0 - 1.0; face.b = sqrt(max(1.0 - dot(n, n), 0.0)); }
	ALBEDO = mix(seen.rgb, COLOR.rgb * (0.35 + 0.65 * seen.rgb), tint);
	if (seen.a < 0.45) discard;
	NORMAL = normalize(TANGENT * (face.r * 2.0 - 1.0) + BINORMAL * (face.g * 2.0 - 1.0) + (FRONT_FACING ? NORMAL : -NORMAL) * max(face.b, 0.05));
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
}
"""
## Traced (R-0478 #8): each pixel's ray is followed into the picture, which keeps how high every point of the thing
## stands toward where it was looked at from, and stops where it meets it. So a thing stands in its own shape between
## the directions it was pictured from, hides its own far side, and is drawn and shadowed at its true depth.
## PASS: stands alone (a material). In: the two pictures; faces.b is the height. Rays: one a pixel, of STEPS steps
## through a picture, none against the scene. No denoiser. Needs no ray tracing hardware.
## Learned from GPU Gems 3's "True Impostors" and RiLoD (2025, reshadable impostors); written anew.
const TRACED := """shader_type spatial;
render_mode cull_disabled;
uniform sampler2D looks : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D faces : filter_linear_mipmap, repeat_disable;
uniform vec4 kinds[32];                        // middle x y z, radius
uniform float kind_count = 1.0;
uniform float frames = 8.0;
uniform float tint = 0.0;
uniform float least = 0.0;                     // of the picture's height
const int STEPS = 12;
const float THICK = 0.35;                      // of the radius: what lies deeper behind a surface is past it
varying flat vec3 middle;
varying flat vec3 right;
varying flat vec3 up;
varying flat vec3 look;
varying flat vec3 cell;                        // frame x y, kind
varying flat float size;
varying vec3 here;
void vertex() {
	int kind = int(INSTANCE_CUSTOM.x + 0.5);
	vec4 ball = kinds[kind];
	float scale = length(MODEL_MATRIX[1].xyz);
	middle = (MODEL_MATRIX * vec4(ball.xyz, 1.0)).xyz;
	mat3 turn = mat3(normalize(MODEL_MATRIX[0].xyz), normalize(MODEL_MATRIX[1].xyz), normalize(MODEL_MATRIX[2].xyz));
	vec3 toward = normalize(CAMERA_POSITION_WORLD - middle);
	vec3 eye = transpose(turn) * toward;
	eye.y = max(eye.y, 0.02);
	eye /= dot(abs(eye), vec3(1.0));
	vec2 place = vec2(eye.x + eye.z, eye.x - eye.z) * 0.5 + 0.5;
	vec2 frame = clamp(round(place * (frames - 1.0)), vec2(0.0), vec2(frames - 1.0));
	vec2 back = frame / (frames - 1.0) * 2.0 - 1.0;
	vec3 l = vec3(back.x + back.y, 0.0, back.x - back.y) * 0.5;
	l.y = 1.0 - abs(l.x) - abs(l.z);
	l = normalize(l + vec3(0.0, 0.0001, 0.0));
	vec3 r = abs(l.y) > 0.999 ? vec3(1.0, 0.0, 0.0) : normalize(cross(vec3(0.0, 1.0, 0.0), l));
	right = turn * r;
	up = turn * cross(l, r);
	look = turn * l;
	cell = vec3(frame, float(kind));
	float far = -(VIEW_MATRIX * vec4(middle, 1.0)).z;
	size = max(ball.w * scale, least * far / abs(PROJECTION_MATRIX[1][1]));
	// (the card faces the eye, and holds the ball the thing is in)
	vec3 cr = abs(toward.y) > 0.999 ? vec3(1.0, 0.0, 0.0) : normalize(cross(vec3(0.0, 1.0, 0.0), toward));
	here = middle + (cr * VERTEX.x + cross(toward, cr) * VERTEX.y) * 2.0 * size;
	VERTEX = (inverse(MODEL_MATRIX) * vec4(here, 1.0)).xyz;
}
vec2 spot(vec2 p) {
	vec2 uv = (cell.xy + vec2(p.x, -p.y) * 0.5 + 0.5) / frames;
	uv.y = (uv.y + cell.z) / kind_count;
	return uv;
}
void fragment() {
	vec3 d = normalize(here - CAMERA_POSITION_WORLD);
	vec3 o = (here - middle) / size;
	vec3 at = vec3(dot(right, o), dot(up, o), dot(look, o));
	vec3 go = vec3(dot(right, d), dot(up, d), dot(look, d));
	go /= max(-go.z, 0.05);                    // a step of 1 goes 1 down
	float lod = clamp(log2(max(length(dFdx(o)), length(dFdy(o))) * 0.5 * float(textureSize(looks, 0).x) / frames), 0.0, 3.0);
	float before = 1.0;
	float hit = 2.0;
	for (int i = 0; i <= STEPS; i++) {
		float z = 1.0 - 2.0 * float(i) / float(STEPS);
		vec2 p = at.xy + go.xy * (at.z - z);
		if (max(abs(p.x), abs(p.y)) < 1.0) {
			vec2 uv = spot(p);
			float high = textureLod(faces, uv, lod).b * 2.0 - 1.0;
			if (z <= high && high - z < THICK + 2.0 / float(STEPS) && textureLod(looks, uv, lod).a >= 0.45) {
				// between this step and the last, by halves
				float top = before;
				float low = z;
				for (int k = 0; k < 4; k++) {
					float m = (top + low) * 0.5;
					if (m <= textureLod(faces, spot(at.xy + go.xy * (at.z - m)), lod).b * 2.0 - 1.0) { low = m; } else { top = m; }
				}
				hit = low;
				break;
			}
		}
		before = z;
	}
	if (hit > 1.5) discard;
	vec2 p = at.xy + go.xy * (at.z - hit);
	vec4 seen = textureLod(looks, spot(p), lod);
	vec2 n = textureLod(faces, spot(p), lod).rg * 2.0 - 1.0;
	ALBEDO = mix(seen.rgb, COLOR.rgb * (0.35 + 0.65 * seen.rgb), tint);
	vec3 place = middle + (right * p.x + up * p.y + look * hit) * size;
	vec4 seen_at = VIEW_MATRIX * vec4(place, 1.0);
	vec4 clip = PROJECTION_MATRIX * seen_at;
	DEPTH = clip.z / clip.w;
	LIGHT_VERTEX = seen_at.xyz;
	NORMAL = normalize(mat3(VIEW_MATRIX) * (right * n.x + up * n.y + look * sqrt(max(1.0 - dot(n, n), 0.0025))));
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
}
"""
const FACE := """shader_type spatial;
render_mode unshaded, fog_disabled;
uniform float radius = 0.0;
uniform float middle = 0.0;
void fragment() {
	// the camera that takes the pictures looks straight, so view space is the frame's own
	vec3 n = normalize(NORMAL) * vec3(0.5, 0.5, 1.0) + vec3(0.5, 0.5, 0.0);
	if (radius > 0.0) {
		n.z = clamp((VERTEX.z + middle) / radius * 0.5 + 0.5, 0.0, 1.0); // (traced: its height, not what x and y tell)
	}
	#if CURRENT_RENDERER != RENDERER_COMPATIBILITY
	// (shown as sRGB there; Compatibility writes what is unshaded as it is)
	n = mix(pow((n + 0.055) / 1.055, vec3(2.4)), n / 12.92, lessThan(n, vec3(0.04045)));
	#endif
	ALBEDO = n;
}
"""

var node: MultiMeshInstance3D
var cell := 64
var bake_ms := 0.0
var material: ShaderMaterial
var _kinds: Array = []


## `pixels`: how large a thing is on the screen (screen_detail_v1). `tier`: its Tier.
static func wanted(pixels: float, tier) -> bool:
	return tier.step(pixels) > 0


## (measures: true makes the pictures as before PERF-1: a forced draw each, the pixels on
## the main thread)
static var as_before := false
## Whether bake() makes traced stand-ins (above) or the flat ones. Not on Compatibility, whose depth is another.
var traced := false


func bake(tree: SceneTree, meshes: Array, side := 64, colours: Array = []) -> void:
	var from := Time.get_ticks_usec()
	cell = side
	traced = traced and RenderingServer.get_current_rendering_method() != "gl_compatibility"
	meshes = meshes.slice(0, 32)
	var port := SubViewport.new()
	port.own_world_3d = true
	port.transparent_bg = true
	port.size = Vector2i(FRAMES * side, FRAMES * side)
	port.msaa_3d = Viewport.MSAA_DISABLED
	port.render_target_update_mode = SubViewport.UPDATE_DISABLED
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	port.add_child(camera)
	tree.root.add_child(port)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_CLEAR_COLOR
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color.WHITE
	environment.ambient_light_energy = 1.0
	camera.environment = environment
	camera.current = true
	var looks := Image.create_empty(FRAMES * side, FRAMES * side * meshes.size(), false, Image.FORMAT_RGBA8)
	var faces := looks.duplicate() as Image
	var face_material := ShaderMaterial.new()
	face_material.shader = Shader.new()
	face_material.shader.code = FACE
	_kinds.clear()
	for index in meshes.size():
		var mesh: Mesh = meshes[index]
		var bounds := mesh.get_aabb()
		var middle := bounds.get_center()
		var radius := bounds.size.length() * 0.5
		_kinds.append(Vector4(middle.x, middle.y, middle.z, radius))
		# one picture of all directions: a copy of the mesh turned for each
		var width := radius * 2.0
		camera.size = width * FRAMES
		camera.near = 0.01
		camera.far = radius * 4.0 + 1.0
		camera.position = Vector3(0, 0, radius * 2.0 + 0.5)
		var copies: Array = []
		for y in FRAMES:
			for x in FRAMES:
				var look := direction(Vector2(x, y) / (FRAMES - 1.0))
				var right := Vector3.RIGHT if absf(look.y) > 0.999 else Vector3.UP.cross(look).normalized()
				var turned := Basis(right, look.cross(right), look).transposed()
				var copy := MeshInstance3D.new()
				copy.mesh = mesh
				copy.transform = Transform3D(turned, Vector3((x + 0.5 - FRAMES * 0.5) * width, (FRAMES * 0.5 - y - 0.5) * width, 0) - turned * middle)
				port.add_child(copy)
				copies.append(copy)
		var seen := await _picture(tree, port)
		face_material.set_shader_parameter("radius", radius if traced else 0.0)
		face_material.set_shader_parameter("middle", camera.position.z)
		for copy in copies:
			copy.material_override = face_material
		var normal := await _picture(tree, port)
		# (the pixels on a worker: some 150 ms a picture of script on the main thread, PERF-1)
		if as_before:
			_finish(seen, normal, colours[index] if colours.size() > index else Color.WHITE, looks, faces, FRAMES * side * index)
		else:
			var task := WorkerThreadPool.add_task(_finish.bind(seen, normal, colours[index] if colours.size() > index else Color.WHITE, looks, faces, FRAMES * side * index), false, "a stand-in's picture")
			while not WorkerThreadPool.is_task_completed(task):
				await tree.process_frame
			WorkerThreadPool.wait_for_task_completion(task)
		for copy in copies:
			copy.free()
	port.queue_free()
	looks.generate_mipmaps()
	faces.generate_mipmaps()
	material = ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = TRACED if traced else SHADER
	material.set_shader_parameter("looks", ImageTexture.create_from_image(looks))
	material.set_shader_parameter("faces", ImageTexture.create_from_image(faces))
	var rows := _kinds.duplicate()
	while rows.size() < 32:
		rows.append(Vector4.ONE)
	material.set_shader_parameter("kinds", rows)
	material.set_shader_parameter("kind_count", float(meshes.size()))
	material.set_shader_parameter("frames", float(FRAMES))
	var quad := QuadMesh.new()
	quad.size = Vector2.ONE
	var multi := MultiMesh.new()
	multi.transform_format = MultiMesh.TRANSFORM_3D
	multi.use_colors = true
	multi.use_custom_data = true
	multi.mesh = quad
	node = MultiMeshInstance3D.new()
	node.multimesh = multi
	node.material_override = material
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	bake_ms = (Time.get_ticks_usec() - from) / 1000.0


## Traced stand-ins drawn flat, or traced again (measures).
func draw_traced(yes: bool) -> void:
	if traced and material != null:
		var code := TRACED if yes else SHADER
		if material.shader.code != code:
			material.shader.code = code
			material.set_shader_parameter("heights", true)


## rows: [kind, Transform3D, Color] each; `bounds` of all of them.
func put(rows: Array, bounds := AABB()) -> void:
	var multi := node.multimesh
	if multi.instance_count < rows.size():
		multi.instance_count = maxi(rows.size(), multi.instance_count * 2)
	multi.visible_instance_count = rows.size()
	var floats := PackedFloat32Array()
	floats.resize(multi.instance_count * 20)
	for index in rows.size():
		var at: Transform3D = rows[index][1]
		var c: Color = rows[index][2]
		var o := index * 20
		floats[o] = at.basis.x.x; floats[o + 1] = at.basis.y.x; floats[o + 2] = at.basis.z.x; floats[o + 3] = at.origin.x
		floats[o + 4] = at.basis.x.y; floats[o + 5] = at.basis.y.y; floats[o + 6] = at.basis.z.y; floats[o + 7] = at.origin.y
		floats[o + 8] = at.basis.x.z; floats[o + 9] = at.basis.y.z; floats[o + 10] = at.basis.z.z; floats[o + 11] = at.origin.z
		floats[o + 12] = c.r; floats[o + 13] = c.g; floats[o + 14] = c.b; floats[o + 15] = c.a
		floats[o + 16] = rows[index][0]
	multi.buffer = floats
	if bounds.size != Vector3.ZERO:
		multi.custom_aabb = bounds


func memory_bytes() -> int:
	# (two pictures with mipmaps)
	return FRAMES * cell * FRAMES * cell * _kinds.size() * 4 * 2 * 4 / 3


static func direction(place: Vector2) -> Vector3:
	var at := place * 2.0 - Vector2.ONE
	var look := Vector3(at.x + at.y, 0.0, at.x - at.y) * 0.5
	look.y = 1.0 - absf(look.x) - absf(look.z)
	return (look + Vector3(0, 0.0001, 0)).normalized()


func _picture(tree: SceneTree, port: SubViewport) -> Image:
	port.render_target_update_mode = SubViewport.UPDATE_ONCE
	if RenderingServer.render_loop_enabled and not as_before:
		# (drawn with the frame, read after it: force_draw drew the whole picture once
		# more in a match, PERF-1)
		await RenderingServer.frame_post_draw
	else:
		await tree.process_frame            # (whoever turned the drawing off draws by hand)
		RenderingServer.force_draw(false)
	var image := port.get_texture().get_image()
	image.convert(Image.FORMAT_RGBA8)
	return image


## A kind's two pictures into the sheets at row `at` (on a worker: the sheets' rows are
## the kind's own).
func _finish(seen: Image, normal: Image, colour: Color, looks: Image, faces: Image, at: int) -> void:
	if colour != Color.WHITE:
		for y in seen.get_height():
			for x in seen.get_width():
				var c := seen.get_pixel(x, y)
				seen.set_pixel(x, y, Color(c.r * colour.r, c.g * colour.g, c.b * colour.b, c.a))
	_spread(seen, normal)
	looks.blit_rect(seen, Rect2i(Vector2i.ZERO, seen.get_size()), Vector2i(0, at))
	faces.blit_rect(normal, Rect2i(Vector2i.ZERO, normal.get_size()), Vector2i(0, at))


## Colour carried a few pixels past the edge, so that mipmaps do not darken it.
func _spread(seen: Image, normal: Image) -> void:
	var wide := seen.get_width()
	var high := seen.get_height()
	for _pass in 2:
		var before := seen.duplicate() as Image
		var before_normal := normal.duplicate() as Image
		for y in high:
			for x in wide:
				if before.get_pixel(x, y).a > 0.004:
					continue
				for step in [Vector2i(1, 0), Vector2i(-1, 0), Vector2i(0, 1), Vector2i(0, -1)]:
					var from: Vector2i = Vector2i(x, y) + step
					if from.x < 0 or from.y < 0 or from.x >= wide or from.y >= high:
						continue
					var c := before.get_pixelv(from)
					if c.a > 0.004:
						seen.set_pixel(x, y, Color(c.r, c.g, c.b, 0.0075))
						normal.set_pixelv(Vector2i(x, y), before_normal.get_pixelv(from))
						break
