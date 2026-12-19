shader_type spatial;
// Wet ground, puddles and lying snow on whatever solid is in the picture and faces up: one square over the screen. The place, and so the light,
// is that of the solid there, so puddles shine in every light and snow takes shadows. How much darker wet things are, and the rings
// drops make, follow S. Lagarde's "Water drop" articles (2012-2013).
render_mode blend_premul_alpha, depth_draw_never, depth_test_disabled, cull_disabled, shadows_disabled, fog_disabled, skip_vertex_transform, diffuse_lambert, specular_schlick_ggx;
//use unit
//use noise
//use depth
//use pixel
//use cover
//use sq
uniform float wet = 0.0;
uniform float puddles = 0.0;
uniform float snow = 0.0;
uniform float rain = 0.0;
uniform float now = 0.0;
uniform vec3 sky_color = vec3(0.35, 0.4, 0.5);

void vertex() {
	POSITION = vec4(VERTEX.xy, 0.5, 1.0);
	vec4 v = INV_PROJECTION_MATRIX * vec4(VERTEX.xy, 0.5, 1.0);
	VERTEX = v.xyz / v.w;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

vec2 hash2(vec2 p) {
	vec3 a = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
	a += dot(a, a.yzx + 33.33);
	return fract((a.xx + a.yz) * a.zy);
}

// the slope of rings where drops fall, a drop to each cell now and then
vec2 rings(vec2 p, float t) {
	vec2 cell = floor(p);
	vec2 h = hash2(mod(cell, 512.0));
	float turn = t + h.x;
	vec2 middle = 0.35 + 0.3 * hash2(mod(cell, 512.0) + floor(mod(turn, 64.0)) * 7.0);
	float age = fract(turn);
	vec2 d = fract(p) - middle;
	float r = length(d) / 0.35;
	float ring = sin(clamp((age - r) * 9.0, 0.0, 3.0) * PI) * max(1.0 - age, 0.0) * (1.0 - smoothstep(0.7, 1.0, r));
	return d / max(length(d), 1e-4) * ring * step(h.y, rain);
}

void fragment() {
	float raw = texture(depth_map, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	bool sky = raw >= 0.9999999;
#else
	bool sky = raw <= 1e-7;
#endif
	vec3 view = scene_at(SCREEN_UV, INV_PROJECTION_MATRIX);
	// which way it faces, from the nearer of the neighbours on each side, so that edges are clean
	vec2 one = 1.0 / VIEWPORT_SIZE;
	vec3 l = view - scene_at(SCREEN_UV - vec2(one.x, 0.0), INV_PROJECTION_MATRIX);
	vec3 r = scene_at(SCREEN_UV + vec2(one.x, 0.0), INV_PROJECTION_MATRIX) - view;
	vec3 d = view - scene_at(SCREEN_UV - vec2(0.0, one.y), INV_PROJECTION_MATRIX);
	vec3 u = scene_at(SCREEN_UV + vec2(0.0, one.y), INV_PROJECTION_MATRIX) - view;
	vec3 slope = cross(abs(l.z) < abs(r.z) ? l : r, abs(d.z) < abs(u.z) ? d : u);
	vec3 n = slope / max(length(slope), 1e-12);
	n = dot(n, view) > 0.0 ? -n : n;
	vec3 up_view = normalize((VIEW_MATRIX * vec4(0.0, 1.0, 0.0, 0.0)).xyz);
	float up = dot(n, up_view);
	float lies = smoothstep(0.7, 0.9, up);
	if (sky || lies < 0.004) {
		discard;
	}
	vec3 at = (INV_VIEW_MATRIX * vec4(view * unit, 1.0)).xyz / unit;
	float px = pixel_size(-view.z, PROJECTION_MATRIX, VIEWPORT_SIZE);
	float lod = max(log2(px * 256.0 * 0.03), 0.0);
	float coarse = textureLod(noise_map, at.xz * 0.011 + 0.37, max(lod - 1.4, 0.0)).r;
	float middle = textureLod(noise_map, at.zx * 0.03 + 0.11, lod).r;
	float fine = textureLod(noise_map, at.xz * 0.13, lod + 2.1).a;
	float basin = coarse * 0.55 + middle * 0.35 + fine * 0.1;
	float level = mix(0.8, 0.4, puddles);
	float water = puddles > 0.001 ? smoothstep(level, level + 0.13, basin) * smoothstep(0.94, 0.985, up) : 0.0;

	vec2 tilt = vec2(0.0);
	if (water > 0.01 && px < 0.1) {
		float near_by = 1.0 - smoothstep(0.02, 0.1, px);
		tilt = (rings(at.xz * 2.1, now * 1.6) + rings(at.zx * 3.3 + 17.0, now * 1.9).yx) * 0.22 * near_by;
	}
	tilt += (textureLod(noise_map, at.xz * 0.4 + now * 0.03, lod + 3.7).rg - 0.5) * 0.02;

	float lying = 0.0;
	if (snow > 0.001) {
		float e = mix(0.95, -0.15, snow);
		lying = smoothstep(e, e + 0.3, coarse * 0.5 + middle * 0.42 + fine * 0.08) * lies;
		tilt += (textureLod(noise_map, at.xz * 0.07, lod + 1.2).rg - 0.5) * 0.3 * lying;
	}
	float soaked = wet * lies * (1.0 - lying);
	water *= lies * (1.0 - lying);
	float dark = soaked * (0.3 + 0.25 * water);
	vec3 to_eye = normalize(-view);
	float graze = pow(1.0 - clamp(dot(to_eye, up_view), 0.0, 1.0), 5.0);
	float sheen = water * wet * (0.07 + 0.7 * graze) * (1.0 + tilt.x * 2.5 + tilt.y * 1.5);
	vec4 o = cover(vec3(0.0), dark);
	ALBEDO = vec3(0.86, 0.89, 0.95) * lying;
	EMISSION = sky_color * max(sheen, 0.0); // the sky in the water, also where there is none to reflect
	ALPHA = mix(o.a, 1.0, lying);
	ROUGHNESS = mix(mix(0.5, 0.06, water), 0.85, lying);
	METALLIC = 0.0;
	SPECULAR = mix(soaked * mix(0.12, 0.5, water), 0.3, lying);
	NORMAL = normalize(mix(n, normalize((VIEW_MATRIX * vec4(tilt.x, 1.0, tilt.y, 0.0)).xyz), max(max(water, 0.35), lying)));
	LIGHT_VERTEX = view * unit;
}
