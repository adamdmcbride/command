shader_type spatial;
// Beams and bolts.
// A = one end, half width; B = other end, style (0 bolt, 1 beam); C = seed, seconds old, how much is left 0..1, -; COLOR = colour, opacity
render_mode unshaded, blend_premul_alpha, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled, skip_vertex_transform;
//use unit
//use noise
//use pixel
//use sq
varying flat vec4 info; // style, seed, seconds, left
varying flat vec4 hot;
varying float along; // metres over the half width, from the first end
varying flat float total;
varying vec2 q;

void vertex() {
	mat4 d = transpose(MODEL_MATRIX);
	vec3 a = d[0].xyz;
	vec3 b = d[1].xyz;
	info = vec4(d[1].w, d[2].x, d[2].y, d[2].z);
	hot = COLOR;
	q = VERTEX.xy;
	vec3 f = b - a;
	float long = max(length(f), 1e-4);
	f /= long;
	vec3 at = mix(a, b, q.y * 0.5 + 0.5);
	vec3 to_eye = (CAMERA_POSITION_WORLD / unit) - at;
	float px = pixel_size(length(to_eye), PROJECTION_MATRIX, VIEWPORT_SIZE);
	float w = max(d[0].w, px * (d[1].w < 0.5 ? 2.2 : 1.5));
	hot.rgb *= mix(1.0, d[0].w / w, info.x < 0.5 ? 0.35 : 0.75); // a beam far off is fine, not bright
	vec3 side = cross(f, to_eye);
	float sl = length(side);
	side = sl > 1e-4 ? side / sl : INV_VIEW_MATRIX[0].xyz;
	at += f * w * q.y + side * w * q.x;
	total = long / w + 2.0;
	along = (q.y * 0.5 + 0.5) * total;
	VERTEX = (VIEW_MATRIX * vec4(at * unit, 1.0)).xyz;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

void fragment() {
	float x = abs(q.x);
	float from_end = min(along, total - along); // round ends
	float cap = from_end < 1.0 ? sqrt(max(0.0, 1.0 - (1.0 - from_end) * (1.0 - from_end))) : 1.0;
	vec3 white = vec3(max(hot.r, max(hot.g, hot.b)));
	vec3 rgb;
	if (info.x < 0.5) {
		float u = along / total;
		float w = mix(0.35, 1.0, smoothstep(0.0, 0.9, u)) * cap + 1e-3;
		float glow = exp(-sq(x / w) * 4.5);
		float core = exp(-sq(x / w) * 34.0);
		float run = pow(u, 1.4);
		rgb = (hot.rgb * glow * 0.55 + mix(hot.rgb, white, 0.6) * core) * run;
	} else {
		float left = info.w;
		float n = texture(noise_map, vec2(along * 0.035 - info.z * 3.1, q.x * 0.13 + info.y)).g;
		float fine = texture(noise_map, vec2(along * 0.11 - info.z * 5.3, info.y * 3.0)).a;
		float w = cap * (0.25 + 0.75 * left) + 1e-3;
		float core = exp(-sq(x / (w * (0.2 + 0.09 * fine))));
		float glow = exp(-sq(x / w) * 5.0) * (0.25 + 0.75 * n);
		float s = 0.45 * w * sin(along * 0.32 - info.z * 26.0 + info.y * 50.0);
		float strand = exp(-sq((q.x - s) * 9.0)) + exp(-sq((q.x + s) * 9.0));
		rgb = hot.rgb * (glow * 0.4 + strand * 0.2) + mix(hot.rgb, white, 0.5) * core * 0.75;
		rgb *= left * (0.85 + 0.3 * fine);
	}
	ALBEDO = rgb * hot.a * (1.0 - smoothstep(0.8, 1.0, x));
	ALPHA = 0.0;
}
