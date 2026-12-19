shader_type spatial;
// Puffs (fire that turns to smoke, smoke, dust), flashes, sparks, dots and shock rings: one draw for all of them, far to near.
// 12 floats each: A = place, size; B = direction, turn; C = shape + 8 times its place in look_map, age 0..1, seed, wear (a puff; else how much is left)
render_mode unshaded, blend_premul_alpha, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled, skip_vertex_transform;
//use unit
//use noise
//use sun
//use depth
//use pixel
//use fire
//use cover
uniform sampler2D puff_map : filter_linear_mipmap, repeat_disable;
uniform sampler2D look_map : filter_nearest, repeat_disable; // two texels each: hot colour, opacity; cold colour, heat

//use sq
varying flat vec4 info; // shape, age, seed, wear
varying flat vec4 hot;
varying flat vec4 cold;
varying flat vec2 turn;
varying float softness;
varying vec2 q;

void vertex() {
	mat4 d = transpose(MODEL_MATRIX);
	vec3 at = d[0].xyz;
	float size = d[0].w;
	vec3 way = d[1].xyz;
	info = d[2];
	int look = int(info.x + 0.5) / 8;
	info.x -= float(look * 8);
	ivec2 cell = ivec2(look % 64 * 2, look / 64);
	hot = texelFetch(look_map, cell, 0);
	cold = texelFetch(look_map, cell + ivec2(1, 0), 0);
	hot.a *= info.x > 0.5 ? info.w : 1.0;
	q = VERTEX.xy;
	turn = vec2(cos(d[1].w), sin(d[1].w));
	int shape = int(info.x + 0.5);
	vec3 right = INV_VIEW_MATRIX[0].xyz;
	vec3 up = INV_VIEW_MATRIX[1].xyz;
	vec3 to_eye = (CAMERA_POSITION_WORLD / unit) - at;
	float px = pixel_size(length(to_eye), PROJECTION_MATRIX, VIEWPORT_SIZE);
	vec3 world;
	softness = size * 0.6;
	if (shape == 2) { // spark: a streak from where it was to where it is
		float long = length(way);
		vec3 f = long > 1e-5 ? way / long : up;
		vec3 side = cross(f, to_eye);
		float sl = length(side);
		side = sl > 1e-4 ? side / sl : right;
		float w = max(size, px * 0.8);
		hot.rgb *= mix(1.0, size / w, 0.5);
		world = at - way * (0.5 - 0.5 * q.y) + f * w * q.y + side * w * q.x;
		softness = 0.0;
	} else if (shape == 4 && dot(way, way) > 0.0) { // ring lying on a plane
		vec3 n = normalize(way);
		vec3 a = normalize(abs(n.y) < 0.99 ? cross(n, vec3(0.0, 1.0, 0.0)) : vec3(1.0, 0.0, 0.0));
		world = at + (a * q.x + cross(n, a) * q.y) * size;
		softness = 0.0;
	} else {
		size = max(size, px * 0.8);
		vec2 r = vec2(q.x * turn.x - q.y * turn.y, q.x * turn.y + q.y * turn.x);
		world = at + (right * r.x + up * r.y) * size;
		if (shape == 1) {
			softness = size * 0.35;
		}
	}
	// nothing fills the screen: what comes very near the eye fades
	hot.a *= smoothstep(0.15, 0.8, length(to_eye) / max(size, 0.3));
	VERTEX = (VIEW_MATRIX * vec4(world * unit, 1.0)).xyz;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

void fragment() {
	int shape = int(info.x + 0.5);
	float age = info.y;
	float seed = info.z;
	float soft = 1.0;
	if (softness > 0.0) {
		soft = clamp((VERTEX.z / unit - scene_at(SCREEN_UV, INV_PROJECTION_MATRIX).z) / softness, 0.0, 1.0);
	}
	float r = length(q);
	vec3 rgb = vec3(0.0);
	float a = 0.0;
	if (shape == 0) { // puff
		vec2 drift = texture(noise_map, q * 0.22 + seed * 7.3 + age * 0.12).rg - 0.5;
		vec2 u = q + drift * (0.25 + 0.35 * age);
		float cell = floor(seed * 16.0);
		vec2 corner = vec2(mod(cell, 4.0), floor(cell / 4.0));
		vec4 p = texture(puff_map, (corner + clamp(u * vec2(0.5, -0.5) + 0.5, 0.01, 0.99)) * 0.25);
		float inside = 1.0 - smoothstep(0.86, 1.0, max(abs(u.x), abs(u.y)));
		float thick = p.r * inside;
		float wear = mix(0.02, 0.92, pow(age, 0.85) * info.w);
		a = smoothstep(wear, wear + 0.5, thick * (0.72 + 0.56 * p.a));
		a *= hot.a * smoothstep(0.0, 0.05, age + 0.012) * (1.0 - smoothstep(0.65, 1.0, age)) * soft;
		// the baked slope, turned the way this puff is, lit by the sun
		vec2 s = p.gb * 2.0 - 1.0;
		s = vec2(s.x * turn.x - s.y * turn.y, s.x * turn.y + s.y * turn.x);
		vec3 n = vec3(s, sqrt(max(1.0 - dot(s, s), 0.05)));
		vec3 sun = (VIEW_MATRIX * vec4(normalize(sun_direction), 0.0)).xyz;
		float lit = clamp(dot(n, sun) * 0.62 + 0.38, 0.0, 1.0);
		vec3 body = cold.rgb * (sky_color * (0.55 + 0.45 * n.y) + sun_color * lit * lit) * mix(0.55, 1.0, p.a);
		float t = cold.w * (0.25 + 0.75 * p.a + 0.35 * thick) - age * (0.6 + 0.75 * cold.w);
		float glow = cold.w > 0.0 ? smoothstep(0.0, 0.45, t) : 0.0;
		rgb = (mix(body, burning(clamp(t, 0.0, 1.0), hot.rgb), glow)) * a;
		a *= mix(1.0, 0.8, glow * smoothstep(0.4, 1.0, t));
	} else if (shape == 1) { // flash: a hot middle, a halo and uneven rays
		float left = (1.0 - age) * (1.0 - age);
		float around = atan(q.y, q.x) / TAU;
		float ray = texture(noise_map, vec2(around * 2.0 + seed, seed * 3.1)).g;
		ray = pow(ray, 3.0) * pow(max(1.0 - r, 0.0), 1.6);
		float middle = exp(-r * r * 22.0);
		float halo = pow(max(1.0 - r, 0.0), 2.6) * 0.45;
		rgb = (hot.rgb * (halo + ray * 1.6) + mix(hot.rgb, vec3(max(hot.r, max(hot.g, hot.b))), 0.65) * middle) * left * hot.a * soft;
	} else if (shape == 2) { // spark
		float across = exp(-q.x * q.x * 5.0) * (1.0 - smoothstep(0.75, 1.0, abs(q.x)));
		float along = smoothstep(-1.0, 0.75, q.y) * (1.0 - smoothstep(0.82, 1.0, q.y));
		float left = 1.0 - age * age;
		vec3 c = mix(hot.rgb, vec3(max(hot.r, max(hot.g, hot.b))), 0.55 * across * along * (1.0 - age));
		rgb = c * across * along * left * hot.a;
	} else if (shape == 3) { // dot: an ember or a mote
		float m = sq(max(1.0 - r, 0.0));
		float blink = 0.6 + 0.4 * sin(age * 40.0 + seed * 60.0);
		rgb = hot.rgb * m * blink * (1.0 - age) * smoothstep(0.0, 0.1, age) * hot.a;
	} else { // ring
		float n = texture(noise_map, q * 0.35 + seed * 5.0).r;
		float x = r + (n - 0.5) * 0.06;
		float edge = exp(-sq((x - 0.9) * mix(13.0, 26.0, age)));
		float wake = smoothstep(0.25, 0.9, x) * (1.0 - smoothstep(0.88, 0.94, x)) * 0.22;
		float left = pow(1.0 - age, 1.6);
		rgb = hot.rgb * (edge * (0.5 + n) + wake) * left * hot.a;
	}
	vec4 o = cover(rgb, clamp(a, 0.0, 1.0));
	ALBEDO = o.rgb;
	ALPHA = o.a;
}
