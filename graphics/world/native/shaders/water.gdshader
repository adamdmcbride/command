shader_type spatial;
#ifdef UNDER
render_mode cull_disabled;
#endif
render_mode shadows_disabled, diffuse_lambert;
#ifdef LITE
render_mode unshaded; // a weak GPU: lit below by the sun and the ambient light only
#endif
// Water at one level, still or (with WAVES) rolling. How deep it is comes from the land's heights, not from what is drawn behind it,
// so it costs one pass over its own pixels and looks the same on every renderer. With FLOW, water that flows (flow.cpp).
//LAND
//FOG
uniform sampler2D grain : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 shallow : source_color = vec4(0.10, 0.36, 0.36, 1.0);
uniform vec4 deep : source_color = vec4(0.012, 0.06, 0.10, 1.0);
uniform vec4 foam : source_color = vec4(0.85, 0.9, 0.9, 1.0);
uniform float clear_to = 8.0; // metres down one can see
uniform float shore = 4.0; // metres out from the edge the foam reaches
uniform float ripple = 1.0;
uniform vec2 drift = vec2(0.8, 0.5); // metres a second
uniform float clock = -1.0;
uniform vec3 eye;
uniform vec4 sheet; // the water's corners: x, z, x, z
uniform float level;
uniform vec4 bed : source_color = vec4(0.45, 0.38, 0.27, 1.0); // the bottom, past where there is land to see
uniform sampler2D ripples : filter_linear, repeat_disable; // of what moves in it: how high, and how white
uniform vec4 ripple_fit = vec4(0.0); // its corner's x and z, one over how wide it is, and 1 if there are any
varying vec3 at;
#ifdef FLOW
uniform sampler2D flow_map : filter_nearest, repeat_disable; // water.rs's Flow::read
uniform vec4 flow_fit; // the first cell's x and z, and how wide one is
varying vec3 lies; // its normal
varying vec3 runs; // how deep, and how fast along x and z
#endif
varying vec2 rest; // where this bit of water is when still
#if defined(LITE) && !defined(FLOW)
varying float steep; // how steeply the land goes down there (for the foam's width): worked out at the corners, not by the pixel
#endif
#ifdef WAVES
// Gerstner waves, longest first: ground.cpp's wave_at has the same.
uniform vec4 waves[6]; // which way (x, z), radians a metre, height
uniform vec2 waves_too[6]; // how much they sharpen, and where in its round each is now
uniform int wave_count = 6;
uniform float calm = 1.0; // water shallower than this is calmer
uniform float crests = 1.0; // the height of the highest
#endif

// How far below the water's level the land is: off the land's edges it goes on getting deeper.
float depth(vec2 p) {
	vec2 off = max(max(-p, p - (land.xy - 1.0) * land.z), vec2(0.0));
	float y = height(p);
	if (off.x + off.y > 0.0) {
		y = min(y, level); // the land ends there, however high it was: no hole in the sea
	}
	return level - y + length(off) * 0.08;
}

#ifdef FLOW
vec4 cell(ivec2 c) {
	return texelFetch(flow_map, clamp(c, ivec2(0), textureSize(flow_map, 0) - 1), 0);
}
void vertex() {
	ivec2 c = min(ivec2(INSTANCE_CUSTOM.xy + VERTEX.xz), textureSize(flow_map, 0) - 1);
	vec4 w = cell(c);
	vec4 a = cell(c - ivec2(1, 0)), b = cell(c + ivec2(1, 0)), d = cell(c - ivec2(0, 1)), e = cell(c + ivec2(0, 1));
	vec4 tops = mix(vec4(w.r), vec4(a.r, b.r, d.r, e.r), step(vec4(-40.0), vec4(a.g, b.g, d.g, e.g)));
	at = vec3(flow_fit.x + float(c.x) * flow_fit.z, w.r, flow_fit.y + float(c.y) * flow_fit.z);
	rest = at.xz;
	lies = normalize(vec3(tops.x - tops.y, 2.0 * flow_fit.z, tops.z - tops.w));
	runs = w.gba / METRE;
	VERTEX = at;
	NORMAL = vec3(0.0, 1.0, 0.0);
}
#else
void vertex() {
	vec2 corner = INSTANCE_CUSTOM.zw;
	vec2 spot = clamp(corner + VERTEX.xz * COLOR.r, sheet.xy, sheet.zw);
	vec2 grid = slid(VERTEX.xz, INSTANCE_CUSTOM.xy, distance(vec3(spot.x, level, spot.y), eye));
	spot = clamp(corner + grid * COLOR.r, sheet.xy, sheet.zw);
	at = vec3(spot.x, level, spot.y);
	rest = spot;
#ifdef LITE
	float y0 = height(spot);
	steep = length(vec2(height(spot + vec2(land.z, 0.0)) - y0, height(spot + vec2(0.0, land.z)) - y0)) / land.z;
#endif
#ifdef WAVES
	float much = smoothstep(0.0, calm, depth(spot));
	float away = distance(at, eye);
	for (int i = 0; i < wave_count; i++) {
		vec2 way = waves[i].xy;
		float turn = waves[i].z * dot(way, spot) - waves_too[i].y;
		float high = waves[i].w * much * (1.0 - smoothstep(125.0, 280.0, away * waves[i].z)); // too small to see far off
		at += high * vec3(way.x * waves_too[i].x * cos(turn), sin(turn), way.y * waves_too[i].x * cos(turn));
	}
#endif
	VERTEX = at;
	NORMAL = vec3(0.0, 1.0, 0.0);
#if defined(LITE) && defined(WAVES)
	// lit at the corners, so the waves' lean is worked out here (it is what the pixels do otherwise)
	vec3 lean = vec3(0.0, 1.0, 0.0);
	for (int i = 0; i < wave_count; i++) {
		vec2 way = waves[i].xy;
		float turn = waves[i].z * dot(way, spot) - waves_too[i].y;
		float high = waves[i].w * much * (1.0 - smoothstep(0.5, 2.0, away * waves[i].z * 0.0022));
		lean -= waves[i].z * high * vec3(way.x * cos(turn), waves_too[i].x * sin(turn), way.y * cos(turn));
	}
	NORMAL = normalize(lean);
#endif
}
#endif

#if defined(LITE) && !defined(FLOW)
// A weak GPU: no lean of the water by pictures (the waves' own lean, from the corners), a ripple picture read once, the shore's slope worked
// out at the corners, the light worked out here (sunlit.gdshaderinc) and the fog of war too.
void fragment() {
	float t = clock < 0.0 ? TIME : clock;
	float down = (depth(at.xz) + at.y - level) / METRE;
	if (down <= 0.0) {
		discard;
	}
	vec4 a = texture(grain, (at.xz / METRE + drift * t) / 31.0);
	vec4 b = texture(grain, (at.zx / METRE - drift * t * 0.7) / 11.0 + 0.4);
	float across = length(fwidth(at.xz)) / METRE;
	float crest = 0.0;
#ifdef WAVES
	crest = clamp((at.y - level) / crests, -1.0, 1.0) * (1.0 - smoothstep(0.1, 0.8, across));
#endif
	float churned = 0.0;
	vec2 spot = (at.xz + NODE_POSITION_WORLD.xz - ripple_fit.xy) * ripple_fit.z;
	vec2 rim = min(spot, 1.0 - spot);
	if (ripple_fit.w > 0.0 && min(rim.x, rim.y) > 0.0) {
		churned = texture(ripples, spot).g * smoothstep(0.0, 0.1, min(rim.x, rim.y));
	}
	vec3 eye_way = (INV_VIEW_MATRIX * vec4(VIEW, 0.0)).xyz;
	vec2 whole = (land.xy - 1.0) * land.z;
	float ring = length(at.xz / whole * 2.0 - 1.0);
	float sea = smoothstep(0.25, 0.9, down / clear_to);
	float past = length(max(max(-at.xz, at.xz - whole), vec2(0.0)));
	float dark = down + sea * (max(0.0, ring - 0.9) * 0.5 * min(whole.x, whole.y) - past) * 0.08 / METRE;
	float through = dark / max(0.3, abs(eye_way.y));
	float murk = max(1.0 - exp(-through * 4.0 / clear_to), sea * smoothstep(0.8, 1.0, ring));
	vec3 colour = mix(shallow.rgb, deep.rgb, 1.0 - exp(-dark * 1.6 / clear_to));
	colour += (shallow.rgb * 0.45) * max(crest, 0.0) * max(crest, 0.0);
	float ragged = a.r * 0.6 + b.g * 0.4;
	float out_to = down / max(steep, 0.04) / shore;
	float line = 1.0 - smoothstep(0.15, 0.4, out_to + (ragged - 0.5) * 0.6);
	float roll = sin((out_to * 1.3 + t * 0.22 + a.b * 1.5) * 6.2831853);
	float band = smoothstep(0.75, 1.0, roll + (ragged - 0.5) * 0.8) * (1.0 - smoothstep(0.4, 1.3, out_to));
	float white = clamp(line * 0.85 + band * 0.35, 0.0, 1.0) * smoothstep(0.35, 0.6, ragged + line * 0.25) * (1.0 - 0.6 * smoothstep(0.5, 3.0, across));
	white = max(white, smoothstep(0.6, 0.95, crest) * smoothstep(0.5, 0.75, ragged) * 0.6);
	white = max(white, smoothstep(0.1, 0.9, churned) * smoothstep(0.75 - churned * 0.45, 0.95 - churned * 0.35, ragged) * 0.9);
	ALBEDO = mix(colour, foam.rgb, white);
	ALPHA = clamp(max(murk, white * 0.9), 0.0, 1.0) * smoothstep(0.0, 0.15, down);
	// lit here, by the sun and the ambient light only (sunlit.gdshaderinc): the sun's glint, and the sky's colour at a slant
	vec3 sun = (VIEW_MATRIX * vec4(command_sun.xyz, 0.0)).xyz;
	vec3 lean = normalize(NORMAL);
	float slant = 1.0 - max(dot(lean, normalize(VIEW)), 0.0);
	vec3 lit = ALBEDO * (command_ambient.rgb + command_sun_light.rgb * max(dot(lean, sun), 0.0) * 0.6);
	float mirror = (0.04 + 0.96 * slant * slant * slant * slant * slant) * (1.0 - white); // Fresnel: more of the sky's colour the lower the eye is
	lit = mix(lit, command_horizon.rgb, mirror);
	lit += command_sun_light.rgb * pow(max(dot(reflect(-normalize(VIEW), lean), sun), 0.0), 90.0) * 0.5 * (1.0 - white);
	if (any(lessThan(rest, vec2(0.0))) || any(greaterThan(rest, whole))) {
		lit = mix(sunlit(bed.rgb, vec3(0.0, 1.0, 0.0), 1.0, 1.0), lit, ALPHA);
		ALPHA = 1.0;
	}
#ifdef UNDER
	if (!FRONT_FACING) {
		lit = shallow.rgb * 1.6;
		ALPHA = mix(0.95, 0.45, smoothstep(0.4, 0.8, abs(eye_way.y)));
	}
#endif
	vec4 veil = fw_veil(at + NODE_POSITION_WORLD); // the fog of war, here and not in a sheet over the picture
	ALBEDO = mix(lit, veil.rgb, veil.a);
	ALPHA = mix(ALPHA, 1.0, veil.a);
}
#else
void fragment() {
	float t = clock < 0.0 ? TIME : clock;
#ifdef FLOW
	float down = runs.x;
#else
	float down = (depth(at.xz) + at.y - level) / METRE;
#endif
	if (down <= 0.0) {
		discard;
	}
	vec4 a = texture(grain, (at.xz / METRE + drift * t) / 31.0);
	vec4 b = texture(grain, (at.zx / METRE - drift * t * 0.7) / 11.0 + 0.4);
	vec4 c = texture(grain, (at.xz / METRE - drift.yx * t * 0.4) / 170.0);
	float across = length(fwidth(at.xz)) / METRE;
#ifdef FLOW
	// what is on it goes with it: two pictures in turn, each from its own start
	vec2 go = runs.yz;
	float quick = length(go);
	float turn = fract(t), other = fract(t + 0.5);
	float which = abs(1.0 - 2.0 * turn);
	vec2 p1 = at.xz / METRE - go * (turn - 0.5), p2 = at.xz / METRE - go * (other - 0.5);
	vec4 swirl = mix(texture(grain, p1 / 7.0), texture(grain, p2 / 7.0 + 0.37), which);
	vec4 small = mix(texture(grain, p1 / 1.9), texture(grain, p2 / 1.9 + 0.61), which);
	a = mix(a, swirl, 0.8);
	b = mix(b, small, 0.8);
#endif
	vec2 slope = ((a.ba - 0.5) * 0.5 + (b.ba - 0.5) * 0.35 * (1.0 - smoothstep(0.2, 2.0, across)) + (c.ba - 0.5) * 0.3) * ripple;
	float fine = 1.0 - smoothstep(0.01, 0.12, across); // up close, ripples
	if (fine > 0.0) {
		slope += (texture(grain, (at.xz / METRE + drift * t * 0.9) / 4.7).ba - 0.5) * 0.35 * fine * ripple;
		slope += (texture(grain, (at.zx / METRE - drift * t * 0.6) / 3.1).ba - 0.5) * 0.3 * fine * ripple;
	}
	vec3 n = vec3(-slope.x, 1.0, -slope.y);
	float crest = 0.0;
	float churned = 0.0;
	vec2 spot = (at.xz + NODE_POSITION_WORLD.xz - ripple_fit.xy) * ripple_fit.z;
	vec2 rim = min(spot, 1.0 - spot);
	if (ripple_fit.w > 0.0 && min(rim.x, rim.y) > 0.0) {
		float inside = smoothstep(0.0, 0.1, min(rim.x, rim.y));
		vec2 one = 1.0 / vec2(textureSize(ripples, 0));
		vec2 r = texture(ripples, spot).rg;
		vec2 tilt = vec2(texture(ripples, spot + vec2(one.x, 0.0)).r - texture(ripples, spot - vec2(one.x, 0.0)).r, texture(ripples, spot + vec2(0.0, one.y)).r - texture(ripples, spot - vec2(0.0, one.y)).r);
		n -= vec3(tilt.x, 0.0, tilt.y) * ripple_fit.z / (2.0 * one.x) * inside;
		churned = r.g * inside;
	}
#ifdef FLOW
	n = vec3(n.x, 0.0, n.z) * (0.6 + 0.5 * min(quick, 3.0)) + lies * 1.0 / max(lies.y, 0.1);
#endif
#ifdef WAVES
	float much = smoothstep(0.0, calm, depth(rest));
	for (int i = 0; i < wave_count; i++) {
		vec2 way = waves[i].xy;
		float turn = waves[i].z * dot(way, rest) - waves_too[i].y;
		float high = waves[i].w * much * (1.0 - smoothstep(0.5, 2.0, across * METRE * waves[i].z));
		n -= waves[i].z * high * vec3(way.x * cos(turn), waves_too[i].x * sin(turn), way.y * cos(turn));
	}
	crest = clamp((at.y - level) / crests, -1.0, 1.0) * (1.0 - smoothstep(0.1, 0.8, across));
#endif
	n = normalize(n);
	vec3 eye_way = (INV_VIEW_MATRIX * vec4(VIEW, 0.0)).xyz;
	// light dies away along its slanting way through the water (Beer's law)
#ifdef FLOW
	float sea = 0.0, ring = 0.0;
	float dark = down;
#else
	// Land ends in a square, which must not show under a sea: there the deep begins in a ring instead, and nothing of the bottom is seen.
	vec2 whole = (land.xy - 1.0) * land.z;
	float ring = length(at.xz / whole * 2.0 - 1.0);
	float sea = smoothstep(0.25, 0.9, down / clear_to);
	float past = length(max(max(-at.xz, at.xz - whole), vec2(0.0)));
	float dark = down + sea * (max(0.0, ring - 0.9) * 0.5 * min(whole.x, whole.y) - past) * 0.08 / METRE;
#endif
	float through = dark / max(0.3, abs(eye_way.y));
	float murk = max(1.0 - exp(-through * 4.0 / clear_to), sea * smoothstep(0.8, 1.0, ring));
	vec3 colour = mix(shallow.rgb, deep.rgb, 1.0 - exp(-dark * 1.6 / clear_to));
	colour += (shallow.rgb * 0.45) * max(crest, 0.0) * max(crest, 0.0); // light comes through the tops of waves
	// foam: a ragged line on the shore, and bands that roll in to it
	float ragged = a.r * 0.6 + b.g * 0.4;
#ifdef FLOW
	// white on its edge, where it is quick, and where it falls
	float fall = smoothstep(0.25, 0.8, length(lies.xz) / max(lies.y, 0.05));
	float streak = texture(grain, vec2((at.x + at.z) * 0.35, at.y * 0.12 + t * 0.9) / METRE).g;
	float rough = smoothstep(2.0, 9.0, quick) * 0.75;
	float white = smoothstep(0.75 - rough * 0.5, 1.0 - rough * 0.35, ragged + rough * 0.35) * rough;
	white = max(white, fall * smoothstep(0.35, 0.7, streak) * smoothstep(0.5, 2.0, quick));
	white = max(white, (1.0 - smoothstep(0.03, 0.14, down)) * smoothstep(0.4, 0.7, ragged) * (0.35 + 0.5 * smoothstep(0.3, 2.0, quick)));
#else
	float y = height(at.xz);
	float steep = length(vec2(height(at.xz + vec2(land.z, 0.0)) - y, height(at.xz + vec2(0.0, land.z)) - y)) / land.z;
	float out_to = down / max(steep, 0.04) / shore; // how far out, by how steeply the land goes down
	float line = 1.0 - smoothstep(0.15, 0.4, out_to + (ragged - 0.5) * 0.6);
	float roll = sin((out_to * 1.3 + t * 0.22 + c.r * 1.5) * 6.2831853);
	float band = smoothstep(0.75, 1.0, roll + (ragged - 0.5) * 0.8) * (1.0 - smoothstep(0.4, 1.3, out_to));
	float white = clamp(line * 0.85 + band * 0.35, 0.0, 1.0) * smoothstep(0.35, 0.6, ragged + line * 0.25) * (1.0 - 0.6 * smoothstep(0.5, 3.0, across));
	white = max(white, smoothstep(0.6, 0.95, crest) * smoothstep(0.5, 0.75, ragged) * 0.6); // and the highest crests break
#endif
	white = max(white, smoothstep(0.1, 0.9, churned) * smoothstep(0.75 - churned * 0.45, 0.95 - churned * 0.35, ragged) * 0.9); // and what goes through it churns it
	ALBEDO = mix(colour, foam.rgb, white);
	ROUGHNESS = mix(0.07 + smoothstep(0.5, 6.0, across) * 0.25, 0.8, white);
	SPECULAR = 0.5;
	METALLIC = 0.0;
	NORMAL = normalize((VIEW_MATRIX * vec4(n, 0.0)).xyz);
	ALPHA = clamp(max(murk, white * 0.9), 0.0, 1.0) * smoothstep(0.0, 0.15, down);
#ifndef FLOW
	if (any(lessThan(rest, vec2(0.0))) || any(greaterThan(rest, (land.xy - 1.0) * land.z))) {
		ALBEDO = mix(bed.rgb, ALBEDO, ALPHA);
		ALPHA = 1.0;
	}
#endif
#ifdef UNDER
	if (!FRONT_FACING) { // from below: the sky's light, but for what is too far aslant
		ALBEDO = shallow.rgb * 1.6;
		ALPHA = mix(0.95, 0.45, smoothstep(0.4, 0.8, abs(eye_way.y)));
	}
#endif
}
#endif
