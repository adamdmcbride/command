shader_type spatial;
#ifdef LITE
render_mode cull_disabled, unshaded; // a weak GPU: lit at the blade's two ends, by the sun and the ambient light only (sunlit.gdshaderinc); no flowers; half precision
#define HALF mediump
#else
render_mode cull_disabled, diffuse_lambert, specular_schlick_ggx;
#define HALF
#endif
// Blades of grass round the eye. Each works out from the land's heights and kinds where it stands, and whether it does; nothing is
// kept for them, however large the land.
//LAND
//KINDS
//FOG
global uniform vec4 command_wind;
global uniform vec4 command_blown;
uniform vec3 eye;
uniform float reach;
uniform float full; // as far as every blade is there
uniform float tall;
uniform float spacing;
uniform float pixel; // how wide one is, a metre off
uniform float above; // no grass below this height: the water's
uniform vec4 walkers[8]; // places that push it aside, and how far
uniform int walking = 0;
varying HALF vec3 root_colour;
varying HALF vec3 tip_colour;
varying HALF float up;
#ifndef LITE
varying float near_by;
varying vec4 flower; // its colour; 1: there is one
#endif

// The ground's colour as it is from far off.
#ifdef LITE
// (one read of the land's grain, and none of its picture's far colour or its second grain: the ground under the grass has them)
vec3 lawn(vec2 p, vec4 a) {
	float blotch = smoothstep(0.2, 0.8, a.r * 0.7 + 0.15);
	vec3 c = mix(layer_colour[0].rgb, layer_second[0].rgb, blotch) * 0.95 * (0.8 + 0.4 * a.g);
	if (pictured) {
		vec2 whole = (land.xy - 1.0) * land.z;
		vec4 paint = painted(p / whole, vec2(0.0), vec2(0.0));
		c = mix(c, paint.rgb, paint.a);
	}
	return c;
}
#else
vec3 lawn(vec2 p) {
	vec4 a = widely(p), b = widest(p);
	float blotch = smoothstep(0.2, 0.8, textureLod(grain, p / (47.0 * METRE), 2.0).r * 0.3 + a.r * 0.4 + b.r * 0.3);
	vec3 c = mix(layer_colour[0].rgb, layer_second[0].rgb, blotch) * 0.95;
	if (layer_feel[0].z > 0.0 && layer_page[0].x >= 0.0 && layer_feel[0].w < 1.0) {
		c = mix(textureLod(layer_maps, vec3(0.5, 0.5, layer_page[0].x), 16.0).rgb * (0.85 + 0.3 * blotch), c, layer_feel[0].w);
	}
	c *= (0.8 + 0.4 * a.g) * (0.85 + 0.3 * b.r);
	if (pictured) {
		vec2 whole = (land.xy - 1.0) * land.z;
		vec4 paint = painted(p / whole, vec2(0.0), vec2(0.0));
		c = mix(c, paint.rgb, paint.a);
	}
	return c;
}
#endif

void vertex() {
	// VERTEX: which blade of the tile, and how far up it; UV: which side of it, and how soon it goes as the eye draws off
	ivec2 cell = ivec2(round(INSTANCE_CUSTOM.xy / spacing)) + ivec2(VERTEX.xz + 0.5);
	vec3 r = chance(cell);
	vec3 r2 = chance(cell + ivec2(7919, 104729));
	vec2 foot = (vec2(cell) + r.xy) * spacing;
	float t = VERTEX.y;
#ifdef LITE
	const bool blooms = false;
	vec4 near_grain = widely(foot); // read once: for the bumps, and for the colour
#else
	vec4 kind = textureLod(grain, foot / (83.0 * METRE) + 0.2, 1.0); // here and there flowers, of a kind together
	bool blooms = r2.z < 0.025 * smoothstep(0.55, 0.7, kind.g);
#endif
	t = blooms && t > 0.9 ? 0.78 : t;
	vec3 at = vec3(foot.x, height(foot), foot.y);
	VERTEX = at;
	float away = distance(at, eye);
	float keep = min(1.0, pow(full / max(away, 0.01), 1.6));
	float size = clamp((keep - UV.y) / (keep * 0.3), 0.0, 1.0) * (1.0 - smoothstep(0.7 * reach, reach, away));
	vec2 uv = (foot / land.z + 0.5) / land.xy;
	vec2 tilt = textureLod(normals, uv, 0.0).rg * 2.0 - 1.0;
	vec3 n = vec3(tilt.x, sqrt(max(0.02, 1.0 - dot(tilt, tilt))), tilt.y);
	vec2 edges = (land.xy - 1.0) * land.z;
	size *= step(above, at.y) * smoothstep(0.72, 0.84, n.y) * step(0.0, foot.x) * step(0.0, foot.y) * step(foot.x, edges.x) * step(foot.y, edges.y);
	if (size > 0.0) {
		vec4 m = masked ? textureLod(mask, uv, 0.0) : vec4(0.0);
		float slope = degrees(acos(clamp(n.y, 0.0, 1.0)));
#ifdef LITE
		float bumps = (near_grain.r - 0.5) * 1.6;
#else
		float bumps = (widely(foot).r - 0.5) * 1.6;
#endif
		float grown = 1.0;
		for (int k = 1; k < 5; k++) {
			grown *= 1.0 - covers(k, m, slope, at.y, bumps);
		}
		size *= smoothstep(0.35 + 0.4 * r2.x, 1.0, grown);
	}
	// taller and lusher in clumps
	vec4 clump = textureLod(grain, foot / (11.0 * METRE), 0.0);
	float lush = smoothstep(0.25, 0.8, clump.r);
	float high = tall * size * mix(0.45, 1.25, lush) * mix(0.65, 1.2, r.z);
	up = t;
#ifndef LITE
	flower = vec4(0.0);
	near_by = 0.0;
#endif
	if (high < 0.03 * tall) { // not here
		root_colour = tip_colour = vec3(0.0);
	} else {
		float turn = r2.x * TAU;
		vec2 facing = vec2(cos(turn), sin(turn));
		// the wind, and gusts that cross the land; a little of it always
		vec2 wind = command_wind.xz / METRE + vec2(1.6, 0.8);
		vec2 gone = command_blown.xz + TIME * vec2(1.6, 0.8) * METRE;
#ifdef LITE
		float gust = smoothstep(0.25, 0.75, textureLod(grain, (foot - gone) / (64.0 * METRE), 0.0).r);
#else
		float gust = smoothstep(0.25, 0.75, textureLod(grain, (foot - gone) / (64.0 * METRE), 0.0).r * 0.75 + textureLod(grain, (foot - gone) / (16.0 * METRE), 0.0).r * 0.25);
#endif
		float speed = length(wind);
		float push = speed / (speed + 7.0) * (0.25 + 1.1 * gust);
		float beat = TIME * (2.5 + 2.0 * r2.y) + r2.z * TAU;
		vec2 bend = facing * (0.25 + 0.4 * r2.y) + wind / speed * (push + 0.25 * push * sin(beat)) + vec2(-wind.y, wind.x) / speed * push * 0.2 * sin(beat * 1.3);
		for (int i = 0; i < walking; i++) {
			vec2 off = foot - walkers[i].xz;
			float near = (1.0 - smoothstep(0.3, 1.0, length(off) / walkers[i].w)) * step(abs(at.y - walkers[i].y), 2.0 * METRE);
			bend += normalize(off + 1e-4) * near * 1.6;
		}
		float over = length(bend);
		bend *= min(1.0, 1.25 / max(over, 1e-4));
		over = min(over, 1.25);
		// it bends like a rod, keeping its length
		VERTEX += high * vec3(bend.x * t * t * 0.85, t * (1.0 - 0.34 * over * over * t), bend.y * t * t * 0.85);
		// broad where few are left, never thinner than a pixel, and turned to be seen
		vec2 to_eye = normalize(eye.xz - at.xz + 1e-4);
		vec2 across = vec2(-to_eye.y, to_eye.x);
		across = normalize(mix(vec2(-facing.y, facing.x), across * (dot(across, vec2(-facing.y, facing.x)) < 0.0 ? -1.0 : 1.0), 0.6));
		float wide = max((0.007 + 0.005 * r2.y) * METRE * sqrt(tall / (0.35 * METRE)) * min(pow(keep, -0.62), 12.0), 0.55 * pixel * away) * min(1.0, size * 3.0);
#ifndef LITE
		if (blooms) {
			vec3 one = kind.r < 0.45 ? vec3(0.85, 0.83, 0.75) : kind.r < 0.55 ? vec3(0.85, 0.6, 0.08) : vec3(0.45, 0.25, 0.7);
			flower = vec4(one, 1.0);
			wide *= t > 0.6 ? 2.6 : 0.6;
		}
#endif
		VERTEX.xz += across * UV.x * wide * (1.0 - t * t);
		float close = 1.0 - smoothstep(0.15 * reach, 0.75 * reach, away);
#ifndef LITE
		near_by = close;
#endif
		// lit as the ground is, and rounded a little
		vec3 own = vec3(bend.x * -0.5 + across.x * UV.x * 0.5, 1.0, bend.y * -0.5 + across.y * UV.x * 0.5);
		NORMAL = normalize(mix(n, normalize(own), 0.55 * close + 0.1));
#ifdef LITE
		vec3 c = lawn(foot, near_grain);
#else
		vec3 c = lawn(foot);
#endif
		// no two alike: some dry, some fresh; a gust shows as a paler wave
		vec3 tint = mix(vec3(1.0), mix(vec3(0.8, 1.1, 0.75), vec3(1.35, 1.15, 0.85), smoothstep(0.35, 0.95, r.z * 0.6 + (1.0 - lush) * 0.5)), close * 0.8);
		float shade = mix(1.0, 0.5, close);
		root_colour = c * shade;
		tip_colour = c * tint * mix(1.05, 1.85 + 0.3 * gust, close);
#ifdef LITE
		// blades stand up, so a low sun lights them more than the ground; and it shines through those between it and the eye (light() below, at both ends)
		float ndl = dot(NORMAL, command_sun.xyz);
		float wrap = mix(max(ndl, 0.0), clamp((ndl + 0.4) / 1.4, 0.0, 1.0), close);
		float through = pow(clamp(dot(normalize(at - eye), -command_sun.xyz), 0.0, 1.0), 3.0) * 0.9 * close;
		vec4 veil = fw_veil(at + NODE_POSITION_WORLD); // the fog of war, at the root: no read a pixel
		root_colour = mix(root_colour * (command_ambient.rgb + command_sun_light.rgb * wrap), veil.rgb, veil.a);
		tip_colour = mix(tip_colour * (command_ambient.rgb + command_sun_light.rgb * (wrap + through)), veil.rgb, veil.a);
#endif
	}
}

void fragment() {
#ifdef LITE
	ALBEDO = mix(root_colour, tip_colour, up);
	ROUGHNESS = 0.75;
#else
	ALBEDO = mix(mix(root_colour, tip_colour, up), flower.rgb, flower.a * smoothstep(0.56, 0.66, up) * near_by);
	NORMAL = FRONT_FACING ? NORMAL : -NORMAL; // lit from above, whichever side is seen
	ROUGHNESS = 0.75;
	SPECULAR = 0.2 * up;
#endif
}

#ifndef LITE

void light() {
	// blades stand up, so a low sun lights them more than the ground; and it shines through those between it and the eye
	float facing = dot(NORMAL, LIGHT);
	float wrap = mix(max(facing, 0.0), clamp((facing + 0.4) / 1.4, 0.0, 1.0), near_by);
	float through = pow(clamp(dot(VIEW, -LIGHT), 0.0, 1.0), 3.0) * 0.9 * up * near_by;
	DIFFUSE_LIGHT += (wrap + through) * ATTENUATION * LIGHT_COLOR / PI;
	vec3 half_way = normalize(LIGHT + VIEW);
	SPECULAR_LIGHT += pow(max(dot(NORMAL, half_way), 0.0), 24.0) * 0.04 * up * ATTENUATION * LIGHT_COLOR * max(facing, 0.0);
}
#endif
