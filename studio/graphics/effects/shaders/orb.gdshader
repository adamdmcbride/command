shader_type spatial;
// Balls of energy, each one drawn on a square: 0 an energy orb, 1 a plasma ball, 2 a big shot that tears itself apart as it flies.
// A = middle, radius; B = the way it flies (length 1, or 0), style; C = seed, seconds old, energy 0..1, -; COLOR; CUSTOM = second colour
render_mode unshaded, blend_premul_alpha, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled, skip_vertex_transform;
//use unit
//use noise
//use depth
//use pixel
//use sq
varying flat vec4 info; // style, seed, seconds, energy
varying flat vec3 hot;
varying flat vec3 second;
varying flat float alpha;
varying flat float tail;
varying flat float radius;
varying flat vec2 screen_way;
varying vec2 q; // in radii, x along the way it flies

void vertex() {
	mat4 d = transpose(MODEL_MATRIX);
	vec3 at = d[0].xyz;
	float px = pixel_size(distance((CAMERA_POSITION_WORLD / unit), at), PROJECTION_MATRIX, VIEWPORT_SIZE);
	radius = max(d[0].w, px * 1.5);
	info = vec4(d[1].w, d[2].xyz);
	hot = COLOR.rgb;
	alpha = COLOR.a;
	second = INSTANCE_CUSTOM.rgb;
	vec3 right = INV_VIEW_MATRIX[0].xyz;
	vec3 up = INV_VIEW_MATRIX[1].xyz;
	vec2 w = vec2(dot(d[1].xyz, right), dot(d[1].xyz, up));
	tail = length(w);
	w = tail > 0.01 ? w / tail : vec2(1.0, 0.0);
	screen_way = w;
	vec2 c = VERTEX.xy;
	q = c * 2.4;
	if (info.x > 0.5) {
		q.x = c.x > 0.0 ? 2.4 : -2.4 - tail * (info.x > 1.5 ? 4.2 : 2.6);
	}
	vec2 p = (w * q.x + vec2(-w.y, w.x) * q.y) * radius;
	VERTEX = (VIEW_MATRIX * vec4((at + right * p.x + up * p.y) * unit, 1.0)).xyz;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

// noise on a turning ball
float on_ball(vec3 n, float turn, float scale) {
	float c = cos(turn), s = sin(turn);
	n.xz = vec2(n.x * c - n.z * s, n.x * s + n.z * c);
	vec3 w = n * n;
	return texture(noise_map, n.yz * scale + info.y).r * w.x + texture(noise_map, n.zx * scale + 0.37 + info.y).r * w.y
			+ texture(noise_map, n.xy * scale + 0.71 + info.y).r * w.z;
}

void fragment() {
	float time = info.z;
	float energy = info.w;
	float r = length(q);
	vec3 white = vec3(max(hot.r, max(hot.g, hot.b)));
	vec3 rgb = vec3(0.0);
	float a = 0.0;
	float z = r < 1.0 ? sqrt(1.0 - r * r) : 0.0;
	vec3 n = vec3(q, z);
	float edge = 1.0 - smoothstep(1.0 - fwidth(r) * 1.5, 1.0, r);
	float around = atan(q.y, q.x) / TAU;
	if (info.x < 0.5) {
		float one = on_ball(n, time * 0.9, 0.28);
		float two = on_ball(n.yzx, -time * 1.3, 0.45);
		float vein = pow(clamp(1.0 - abs(one - two) * 5.0, 0.0, 1.0), 3.0);
		float rim = pow(1.0 - z, 2.2);
		float heart = exp(-r * r * mix(22.0, 12.0, energy)) * energy;
		rgb = (second * 0.12 + hot * (vein * (0.25 + 0.75 * energy) + rim * 0.65)) * edge;
		rgb += mix(hot, white, 0.5) * heart * 0.9;
		a = edge * 0.45;
		// two tilted rings turning round it
		for (int i = 0; i < 2; i++) {
			float turn = time * (i == 0 ? 1.1 : -0.8) + info.y * 9.0 + float(i) * 2.0;
			vec3 axis = normalize(vec3(sin(turn), 1.2, cos(turn)));
			float d = length(vec2(dot(q, normalize(axis.xy + 1e-4)) / max(abs(axis.z), 0.12), dot(q, normalize(vec2(-axis.y, axis.x) + 1e-4))));
			float front = dot(q, normalize(axis.xy + 1e-4)) < 0.0 || r > 1.0 ? 1.0 : 0.25;
			rgb += hot * exp(-sq((d - 1.45) * 22.0)) * 0.55 * front * energy;
		}
		float n2 = texture(noise_map, vec2(around * 2.0, time * 0.12 + info.y)).r;
		rgb += hot * exp(-max(r - 1.0, 0.0) * 3.4) * (1.0 - edge) * 0.16 * (0.3 + energy) * (0.5 + n2);
	} else if (info.x < 1.5) {
		float one = on_ball(n, time * 4.0, 0.35);
		float two = on_ball(n.yzx, -time * 5.5, 0.6);
		float boil = clamp(one * 0.9 + two * 0.9 - 0.45, 0.0, 1.0);
		rgb = mix(hot * 0.3, mix(hot, white, 0.5) * 0.8, smoothstep(0.25, 1.0, boil + z * 0.35)) * edge;
		a = edge * 0.3;
		float back = max(-q.x, 0.0);
		float w = max(1.0 - back / (2.4 + tail * 2.6), 0.0);
		float lick = texture(noise_map, vec2(q.x * 0.16 + time * 2.2, q.y * 0.22 + info.y)).g;
		float comet = q.x < 0.0 ? exp(-sq(q.y / (w + 0.02)) * 2.2) * w * w * (0.25 + lick) : 0.0;
		float halo = exp(-max(r - 0.8, 0.0) * 2.6);
		rgb += hot * (comet * 0.6 + halo * 0.14 * (1.0 - edge * 0.7) * (1.0 - smoothstep(1.2, 2.2, r)));
	} else {
		float back = max(-q.x, 0.0);
		float reach = 2.4 + tail * 4.2;
		float w = pow(max(1.0 - back / reach, 0.0), 0.75);
		float torn = texture(noise_map, vec2(q.x * 0.085 + time * 1.5, q.y * 0.13 + info.y)).g;
		float fine = texture(noise_map, vec2(q.x * 0.2 + time * 2.6, q.y * 0.3 - info.y)).a;
		float y = abs(q.y) / (w * 1.12 + 0.02);
		float body = q.x > 0.0 ? r / 1.05 : y;
		// behind the ball it frays: what is left of it gets thinner and more broken
		float fray = back / reach;
		float heat = 0.95 - body * 0.8 - fray * 1.05 + (torn - 0.5) * (0.9 + fray * 1.6) + (fine - 0.5) * 0.35;
		heat *= q.x > 0.0 ? 1.0 - smoothstep(0.9, 1.35, r + (torn - 0.5) * 0.35) : 1.0 - smoothstep(0.8, 1.15, y);
		heat = clamp(heat, 0.0, 1.0);
		float crack = sq(clamp(1.0 - abs(on_ball(n, time * 3.0, 0.3) - on_ball(n.yzx, -time * 4.0, 0.4)) * 6.0, 0.0, 1.0)) * edge;
		rgb = second * smoothstep(0.02, 0.3, heat) * 0.6;
		rgb = mix(rgb, hot * 0.45, smoothstep(0.2, 0.65, heat));
		rgb = mix(rgb, mix(hot, white, 0.5) * 0.9, smoothstep(0.6, 1.0, heat));
		rgb += white * crack * 0.3;
		rgb += hot * exp(-max(r - 0.9, 0.0) * 1.7) * 0.08 * (1.0 - edge) * (1.0 - smoothstep(1.2, 2.3, r));
		a = smoothstep(0.05, 0.4, heat) * 0.55;
	}
	// the square's border never shows
	float out_x = q.x < 0.0 ? -q.x / (2.4 + (info.x > 0.5 ? tail * (info.x > 1.5 ? 4.2 : 2.6) : 0.0)) : q.x / 2.4;
	float inside = 1.0 - smoothstep(0.8, 1.0, max(out_x, abs(q.y) / 2.4));
	float soft = clamp((VERTEX.z / unit - scene_at(SCREEN_UV, INV_PROJECTION_MATRIX).z) / radius + 0.6 * edge, 0.0, 1.0);
	ALBEDO = rgb * inside * alpha * soft;
	ALPHA = clamp(a * inside * alpha * soft, 0.0, 1.0);
}
