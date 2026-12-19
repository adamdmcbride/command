shader_type spatial;
// A bubble, found by shooting a ray at a sphere for each pixel of a rough hull, so its edge is round at any distance and from inside.
// A = middle, radius; B = where four hits were (packed directions from the middle); C = the hits' whole-number strength 0..255 + age 0..1
// COLOR = colour when strong, strength 0..1; CUSTOM = colour when weak, whole-number seed + how open it is 0..1
render_mode unshaded, blend_premul_alpha, depth_draw_never, depth_test_disabled, cull_front, shadows_disabled, fog_disabled, skip_vertex_transform;
//use unit
//use noise
//use depth
//use unpack
uniform float now = 0.0;
//use sq
varying flat vec4 ball;
varying flat vec3 hit_way[4];
varying flat vec4 hits;
varying flat vec4 strong;
varying flat vec4 weak;
varying vec3 world;

void vertex() {
	mat4 d = transpose(MODEL_MATRIX);
	float open = fract(INSTANCE_CUSTOM.w);
	ball = vec4(d[0].xyz, d[0].w * mix(0.6, 1.0, open));
	for (int i = 0; i < 4; i++) {
		hit_way[i] = unpack_direction(d[1][i]);
	}
	hits = d[2];
	strong = COLOR;
	weak = INSTANCE_CUSTOM;
	world = ball.xyz + VERTEX * ball.w * 1.12;
	VERTEX = (VIEW_MATRIX * vec4(world * unit, 1.0)).xyz;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

// distance to the edges of a honeycomb, 0 on an edge
float honeycomb(vec2 p) {
	vec2 s = vec2(1.0, 1.7320508);
	vec2 a = mod(p, s) - s * 0.5;
	vec2 b = mod(p + s * 0.5, s) - s * 0.5;
	vec2 c = dot(a, a) < dot(b, b) ? a : b;
	c = abs(c);
	return 0.5 - max(c.x, dot(c, vec2(0.5, 0.8660254)));
}

// what the shell looks like at a point of it (n: from the middle): xyz light
vec3 shell(vec3 n, vec3 ray, float px) {
	float strength = strong.a;
	float seed = floor(weak.w);
	vec3 c = mix(weak.rgb, strong.rgb, smoothstep(0.1, 0.65, strength));
	float rim = pow(1.0 - abs(dot(n, ray)), 2.6);
	// honeycomb from the three sides, gone before it gets too fine to see
	vec3 w = pow(abs(n), vec3(8.0));
	w /= w.x + w.y + w.z;
	float cells = 9.0;
	float h = honeycomb(n.yz * cells) * w.x + honeycomb(n.zx * cells) * w.y + honeycomb(n.xy * cells) * w.z;
	float comb = (1.0 - smoothstep(0.02, 0.075, h)) * (1.0 - smoothstep(0.03, 0.1, px * cells));
	vec2 u = vec2(atan(n.z, n.x) / TAU * 3.0, n.y * 0.6);
	float n1 = texture(noise_map, vec2(n.x + n.z * 0.6, n.y - n.z * 0.4) * 0.35 + vec2(now * 0.04, -now * 0.06) + seed * 0.13).g;
	// a weak shield gets patchy and flutters
	float flutter = mix(1.0, 0.55 + 0.45 * sin(now * 17.0 + seed * 5.0 + n1 * 6.0), (1.0 - strength) * 0.8);
	float patch_ = mix(smoothstep(0.35, 0.65, n1), 1.0, smoothstep(0.0, 0.7, strength));
	float light = (rim * 0.85 + 0.05 + 0.05 * n1 + comb * (0.04 + rim * 0.25)) * mix(0.35, 1.0, strength) * patch_ * flutter;
	vec3 o = c * light;
	for (int i = 0; i < 4; i++) {
		float power = floor(hits[i]) / 255.0;
		if (power <= 0.0) {
			continue;
		}
		float age = fract(hits[i]);
		float left = 1.0 - age;
		float off = acos(clamp(dot(n, hit_way[i]), -1.0, 1.0));
		float wave = exp(-sq((off - age * 1.5 - 0.02) * mix(9.0, 5.0, age))) * left * left;
		float splash = exp(-off * off * mix(60.0, 12.0, age)) * left * left * left;
		float lit_cells = comb * exp(-off * off * 2.2) * left;
		vec3 hc = mix(c, vec3(max(c.r, max(c.g, c.b))), 0.5);
		o += hc * power * (wave * 1.1 * (0.6 + 0.8 * comb) + splash * 1.8 + lit_cells * 1.6);
	}
	return o;
}

void fragment() {
	vec3 eye = (CAMERA_POSITION_WORLD / unit);
	vec3 ray = normalize(world - eye);
	vec3 scene_view = scene_at(SCREEN_UV, INV_PROJECTION_MATRIX);
	float until = length(scene_view);
	vec3 m = eye - ball.xyz;
	float b = dot(m, ray);
	float c = dot(m, m) - ball.w * ball.w;
	float disc = b * b - c;
	// the pixel's size on the ball, for a smooth edge and for leaving out fine detail
	float near_t = max(-b, 0.1);
	float px = near_t * 2.0 / (abs(PROJECTION_MATRIX[1][1]) * VIEWPORT_SIZE.y);
	float off = sqrt(max(dot(m, m) - b * b, 0.0));
	float cover = clamp((ball.w - off) / px + 0.5, 0.0, 1.0);
	if (cover <= 0.0 || b - sqrt(max(disc, 0.0)) > 1e8) {
		discard;
	}
	float root = sqrt(max(disc, 0.0));
	float t0 = -b - root;
	float t1 = -b + root;
	float open = fract(weak.w);
	vec3 rgb = vec3(0.0);
	if (t0 > 0.0 && t0 < until) {
		rgb += shell((m + ray * t0) / ball.w, ray, px / ball.w);
	}
	if (t1 > 0.0 && t1 < until) {
		rgb += shell((m + ray * t1) / ball.w, ray, px / ball.w) * 0.35;
	}
	// a bright line where the bubble meets the ground
	vec3 ground = eye + (INV_VIEW_MATRIX * vec4(scene_view, 0.0)).xyz;
	float gap = abs(distance(ground, ball.xyz) - ball.w);
	float line = exp(-sq(gap / max(ball.w * 0.018, px * 1.5)));
	rgb += mix(weak.rgb, strong.rgb, smoothstep(0.1, 0.65, strong.a)) * line * 0.9 * (0.3 + 0.7 * strong.a) * step(0.0, t1);
	// opening and closing: a bright flash of the whole shell
	rgb *= cover * (1.0 + 2.5 * open * (1.0 - open) * 4.0) * smoothstep(0.0, 0.4, open);
	ALBEDO = rgb;
	ALPHA = 0.0;
}
