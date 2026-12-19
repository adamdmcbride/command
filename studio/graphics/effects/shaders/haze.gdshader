shader_type spatial;
// Bent air. 0: shimmer over something hot, 1: a ring that pushes outwards.
// A = middle, size; B = the way the air goes (its length: how far it reaches), style; C = seed, age 0..1, strength, seconds
render_mode unshaded, blend_mix, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled, skip_vertex_transform;
//use unit
//use noise
//use depth
uniform sampler2D screen_map : hint_screen_texture, filter_linear, repeat_disable;
varying flat vec4 info; // style, seed, age, strength
varying flat float seconds;
varying flat float span;
varying vec2 q;

void vertex() {
	mat4 d = transpose(MODEL_MATRIX);
	vec3 at = d[0].xyz;
	float size = d[0].w;
	info = vec4(d[1].w, d[2].xyz);
	seconds = d[2].w;
	q = VERTEX.xy;
	vec3 right = INV_VIEW_MATRIX[0].xyz;
	vec3 up = INV_VIEW_MATRIX[1].xyz;
	float reach = length(d[1].xyz);
	vec3 world = at + (right * q.x + up * q.y) * size;
	if (info.x < 0.5 && reach > 1e-3) {
		vec3 f = d[1].xyz / reach;
		vec3 side = cross(f, (CAMERA_POSITION_WORLD / unit) - at);
		float sl = length(side);
		side = sl > 1e-4 ? side / sl : right;
		world = at + f * (q.y * 0.5 + 0.5) * reach + (f * q.y + side * q.x) * size;
	}
	vec3 v = (VIEW_MATRIX * vec4(world * unit, 1.0)).xyz;
	// how much of the screen a metre is here, so bending looks the same from anywhere
	span = size * abs(PROJECTION_MATRIX[1][1]) * 0.5 / max(-v.z / unit, 0.1);
	VERTEX = v;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

void fragment() {
	float r = length(q);
	float mask;
	vec2 bend;
	if (info.x < 0.5) {
		float t = seconds;
		vec2 a = texture(noise_map, vec2(q.x * 0.12 + info.y, q.y * 0.2 - t * 0.55)).rg;
		vec2 b = texture(noise_map, vec2(q.x * 0.2 - info.y, q.y * 0.33 - t * 0.9)).gr;
		bend = (a + b - 1.0);
		mask = pow(max(1.0 - q.x * q.x, 0.0), 1.5) * smoothstep(-1.0, -0.6, q.y) * (1.0 - smoothstep(0.0, 1.0, q.y));
	} else {
		float x = (r - 0.8) / 0.18;
		mask = exp(-x * x) * (1.0 - info.z) * (1.0 - smoothstep(0.92, 1.0, r));
		bend = -q / max(r, 1e-3);
	}
	bend *= vec2(VIEWPORT_SIZE.y / VIEWPORT_SIZE.x, -1.0) * span * info.w * mask * 0.16;
	vec2 uv = SCREEN_UV + bend;
	// what is in front of the hot air is not bent
	if (scene_at(uv, INV_PROJECTION_MATRIX).z > VERTEX.z / unit) {
		uv = SCREEN_UV;
	}
	ALBEDO = textureLod(screen_map, uv, 0.0).rgb;
	ALPHA = smoothstep(0.0, 0.08, mask);
}
