shader_type spatial;
// Flames out of engines: one square along the flame and one facing the eye at the nozzle, so it reads from behind too.
// A = nozzle, radius; B = the way and length of the flame, style (0 jet, 1 rocket); C = seed, seconds, power 0..1, -; COLOR = middle; CUSTOM = outside
render_mode unshaded, blend_premul_alpha, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled, skip_vertex_transform;
//use unit
//use noise
//use pixel
varying flat vec4 info; // style, seed, seconds, power
varying flat vec3 hot;
varying flat vec3 outer;
varying flat float facing;
varying float disc;
varying vec2 q;

void vertex() {
	mat4 d = transpose(MODEL_MATRIX);
	vec3 at = d[0].xyz;
	vec3 to_eye = (CAMERA_POSITION_WORLD / unit) - at;
	float px = pixel_size(length(to_eye), PROJECTION_MATRIX, VIEWPORT_SIZE);
	float radius = max(d[0].w, px);
	info = vec4(d[1].w, d[2].xyz);
	hot = COLOR.rgb * mix(1.0, d[0].w / radius, 0.4);
	outer = INSTANCE_CUSTOM.rgb * mix(1.0, d[0].w / radius, 0.4);
	disc = UV.x;
	q = VERTEX.xy;
	float power = d[2].z;
	float flick = texture(noise_map, vec2(d[2].y * 1.7, d[2].x)).a;
	float long = length(d[1].xyz) * (0.2 + 0.8 * power) * (0.85 + 0.3 * flick);
	vec3 f = normalize(d[1].xyz + vec3(0.0, 1e-5, 0.0));
	facing = abs(dot(f, normalize(to_eye)));
	vec3 world;
	if (disc > 0.5) {
		world = at + f * radius * 0.4 + (INV_VIEW_MATRIX[0].xyz * q.x + INV_VIEW_MATRIX[1].xyz * q.y) * radius * 2.6;
	} else {
		vec3 side = cross(f, to_eye);
		float sl = length(side);
		side = sl > 1e-4 ? side / sl : INV_VIEW_MATRIX[0].xyz;
		world = at + f * long * (q.y * 0.5 + 0.5) + side * q.x * radius * 1.6;
	}
	VERTEX = (VIEW_MATRIX * vec4(world * unit, 1.0)).xyz;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

void fragment() {
	vec3 white = vec3(max(hot.r, max(hot.g, hot.b)));
	float power = info.w;
	vec3 rgb;
	if (disc > 0.5) {
		float r = length(q);
		float glow = pow(max(1.0 - r, 0.0), 2.5);
		float core = exp(-r * r * 26.0);
		rgb = (outer * glow * 0.4 + mix(hot, white, 0.6) * core * 0.7) * mix(0.45, 1.5, facing);
	} else {
		float u = q.y * 0.5 + 0.5;
		float n = texture(noise_map, vec2(q.x * 0.12 + info.y, u * 0.45 - info.z * 2.6)).g;
		float w;
		if (info.x < 0.5) {
			w = 0.62 * pow(1.0 - u, 0.6);
		} else {
			w = (0.5 + 0.5 * smoothstep(0.0, 0.35, u)) * pow(1.0 - u, 0.8) * (0.7 + 0.5 * n);
		}
		float x = abs(q.x + (n - 0.5) * 0.35 * u) / (w + 1e-3);
		float sheath = exp(-x * x * 2.4) * (1.0 - u) * (0.55 + 0.7 * n);
		float core = exp(-x * x * 11.0) * pow(1.0 - u, 1.8);
		float beads = 0.0;
		if (info.x < 0.5) {
			// the standing diamonds of a jet
			float k = u * 6.5;
			beads = pow(0.5 + 0.5 * cos(TAU * k), 5.0) * exp(-x * x * 8.0) * exp(-u * 3.2) * power;
		}
		rgb = outer * sheath * 0.9 + hot * core * 0.5 + mix(hot, white, 0.6) * (beads * 0.7 + core * core * 0.3);
		rgb *= smoothstep(0.0, 0.04, u) * mix(1.0, 0.45, facing * facing) * (1.0 - smoothstep(0.85, 1.0, abs(q.x)));
	}
	ALBEDO = rgb * power;
	ALPHA = 0.0;
}
