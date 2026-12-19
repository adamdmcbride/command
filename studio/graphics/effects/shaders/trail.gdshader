shader_type spatial;
// Pieces of ribbon: smoke trails (0), glowing trails (1) and lightning (2).
// A = one end, half width there; B = other end, half width; C = direction at each end (packed), age 0..1 at each end; COLOR
// CUSTOM = how far along the ribbon each end is, in widths (both less a shared multiple of 64), style, seed
render_mode unshaded, blend_premul_alpha, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled, skip_vertex_transform;
//use unit
//use noise
//use sun
//use pixel
//use unpack
//use cover
varying flat vec4 tint;
varying flat vec2 look; // style, seed
varying vec3 side_view;
varying vec4 run; // across, metres along, age, half width

void vertex() {
	mat4 d = transpose(MODEL_MATRIX);
	float u = VERTEX.y;
	vec3 a = d[0].xyz;
	vec3 b = d[1].xyz;
	vec3 da = unpack_direction(d[2].x);
	vec3 db = unpack_direction(d[2].y);
	tint = COLOR;
	look = INSTANCE_CUSTOM.zw;
	vec3 at = mix(a, b, u);
	vec3 way = normalize(mix(da, db, u) + vec3(0.0, 1e-5, 0.0));
	if (look.x < 1.5) { // a smooth curve through the ends (Hermite)
		float l = distance(a, b);
		float u2 = u * u, u3 = u2 * u;
		at = a * (2.0 * u3 - 3.0 * u2 + 1.0) + da * l * (u3 - 2.0 * u2 + u) + b * (3.0 * u2 - 2.0 * u3) + db * l * (u3 - u2);
	}
	vec3 to_eye = (CAMERA_POSITION_WORLD / unit) - at;
	float px = pixel_size(length(to_eye), PROJECTION_MATRIX, VIEWPORT_SIZE);
	float half_width = mix(d[0].w, d[1].w, u);
	float w = max(half_width, px * (look.x > 1.5 ? 2.4 : 1.0));
	tint.a *= look.x < 0.5 ? mix(1.0, mix(d[0].w, d[1].w, 0.5) / max(mix(d[0].w, d[1].w, 0.5), px), 0.9) : 1.0;
	vec3 side = cross(way, to_eye);
	float sl = length(side);
	side = sl > 1e-4 ? side / sl : INV_VIEW_MATRIX[0].xyz;
	at += side * VERTEX.x * w;
	side_view = (VIEW_MATRIX * vec4(side, 0.0)).xyz;
	run = vec4(VERTEX.x, mix(INSTANCE_CUSTOM.x, INSTANCE_CUSTOM.y, u), mix(d[2].z, d[2].w, u), w);
	VERTEX = (VIEW_MATRIX * vec4(at * unit, 1.0)).xyz;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

void fragment() {
	float x = run.x;
	float age = clamp(run.z, 0.0, 1.0);
	float seed = look.y;
	if (look.x < 0.5) {
		float big = texture(noise_map, vec2(run.y * 0.078125 + seed, x * 0.13 + seed * 3.0 + age * 0.08)).g;
		float fine = texture(noise_map, vec2(run.y * 0.09375 - seed, x * 0.11 - age * 0.12)).a;
		float round = sqrt(max(1.0 - x * x, 0.0));
		float thick = round * (0.35 + 1.0 * big) + (fine - 0.5) * 0.3;
		// it comes apart into tufts, more and more, with nothing between them
		float tuft = texture(noise_map, vec2(run.y * 0.015625 + seed * 1.7, seed * 5.0 + x * 0.04)).r;
		float apart = smoothstep(age * 0.75 - 0.2, age * 0.75 + 0.1, tuft + (big - 0.5) * 0.25);
		float wear = mix(0.12, 0.85, pow(age, 0.8));
		float a = smoothstep(wear - 0.1, wear + 0.75, thick) * pow(1.0 - age, 1.8) * apart * tint.a;
		a *= round * round;
		vec3 n = normalize(side_view * (x + (fine - 0.5) * 0.7) + vec3(0.0, 0.0, round + 0.15));
		vec3 sun = (VIEW_MATRIX * vec4(normalize(sun_direction), 0.0)).xyz;
		float lit = clamp(dot(n, sun) * 0.6 + 0.4, 0.0, 1.0);
		vec4 o = cover(tint.rgb * (sky_color + sun_color * lit * lit) * a, a);
		ALBEDO = o.rgb;
		ALPHA = o.a;
	} else {
		vec3 white = vec3(max(tint.r, max(tint.g, tint.b)));
		float glow = exp(-x * x * (look.x < 1.5 ? 3.5 : 4.5));
		float core = exp(-x * x * (look.x < 1.5 ? 16.0 : 60.0));
		float left = look.x < 1.5 ? pow(1.0 - age, 1.7) : 1.0;
		vec3 c = tint.rgb * glow * (look.x < 1.5 ? 0.6 : 0.4) + mix(tint.rgb, white, look.x < 1.5 ? 0.45 : 0.9) * core * (look.x < 1.5 ? 0.6 : 1.6);
		ALBEDO = c * left * tint.a * (1.0 - smoothstep(0.75, 1.0, abs(x)));
		ALPHA = 0.0;
	}
}
