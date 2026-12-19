shader_type spatial;
#ifdef LITE
render_mode cull_back, unshaded; // a weak GPU: the light is worked out below (sunlit.gdshaderinc), by the sun and the ambient light only
#else
render_mode cull_back, diffuse_lambert, specular_schlick_ggx;
#endif
//LAND
//KINDS
//FOG
uniform vec3 eye;
uniform bool tiled = false;
uniform mat4 world_to_ground;
varying vec3 tile_world;
uniform sampler2DArray layer_bumps : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D land_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_disable;
uniform float land_normal_depth = 0.0;
uniform sampler2D baked : filter_linear_mipmap, repeat_disable;
uniform bool baked_on = false;
uniform vec4 flat_colour : source_color = vec4(0.0);
uniform sampler2D glow : filter_linear_mipmap, repeat_disable; // how much of it shines by itself: lava
uniform float glow_strength = 0.0;
uniform float picture_detail = 0.6;
uniform float picture_rock = 0.0; // how broken the painting's steep sides are: painted from above, it only runs down them
uniform float grass_reach = 0.0; // how far off there is grass: the ground is darker between its blades
// without textures: how high each kind's grain stands, from fine and middling grain, soft and sharp; and how deep it looks
const vec4 TALL[5] = { vec4(1.0, 0.0, 0.0, 0.0), vec4(0.6, 0.4, 0.0, 0.0), vec4(0.0, 0.0, 0.5, 0.5), vec4(0.0, 1.0, 0.0, 0.0), vec4(0.0, 1.0, 0.0, 0.0) };
const float DEEP[5] = { 0.7, 0.9, 1.1, 0.5, 0.5 };

uniform float sea_line = -1e9; // up to here the sea wets it
uniform sampler2D flow_map : filter_nearest, repeat_disable; // the water that flows over it: flow.cpp
uniform vec4 flow_fit = vec4(0.0); // how many cells along x and z, how wide one is, and 1 if there are any

varying vec3 at;

// how wet the ground is, between dry and under water
float wetness(float ragged) {
	float wet = (1.0 - smoothstep(sea_line - 0.35 * METRE, sea_line, at.y + ragged * 0.5 * METRE)) * smoothstep(sea_line - 1.2 * METRE, sea_line - 0.5 * METRE, at.y);
	if (flow_fit.w > 0.0) {
		vec2 t = clamp(at.xz / flow_fit.z, vec2(0.0), flow_fit.xy - 1.001);
		ivec2 i = ivec2(t);
		t -= vec2(i);
		vec4 d = max(vec4(texelFetch(flow_map, i, 0).g, texelFetch(flow_map, i + ivec2(1, 0), 0).g, texelFetch(flow_map, i + ivec2(0, 1), 0).g, texelFetch(flow_map, i + ivec2(1, 1), 0).g), vec4(-1.0));
		float deep = mix(mix(d.x, d.y, t.x), mix(d.z, d.w, t.x), t.y) / METRE;
		wet = max(wet, smoothstep(-0.4, -0.08, deep + ragged * 0.3) * (1.0 - smoothstep(0.2, 0.8, deep)));
	}
	return wet;
}

void vertex() {
	if (tiled) {
		tile_world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
		at = (world_to_ground * vec4(tile_world, 1.0)).xyz;
	} else {
		vec2 corner = INSTANCE_CUSTOM.zw;
		vec2 spot = clamp(corner + VERTEX.xz * COLOR.r, vec2(0.0), (land.xy - 1.0) * land.z);
		vec2 grid = slid(VERTEX.xz, INSTANCE_CUSTOM.xy, distance(vec3(spot.x, height(spot), spot.y), eye));
		spot = clamp(corner + grid * COLOR.r, vec2(0.0), (land.xy - 1.0) * land.z);
		at = vec3(spot.x, height(spot), spot.y);
		VERTEX = at;
		tile_world = vec3(0.0);
	}
	NORMAL = vec3(0.0, 1.0, 0.0);
	TANGENT = vec3(1.0, 0.0, 0.0);
	BINORMAL = vec3(0.0, 0.0, 1.0);
}

// a texture laid on from above and from the two sides, each as much as the land faces that way
vec4 laid(sampler2D map, vec3 p, vec3 w, vec3 dx, vec3 dy) {
	vec4 c = vec4(0.0);
	if (w.y > 0.01) {
		c += textureGrad(map, p.xz, dx.xz, dy.xz) * w.y;
	}
	if (w.x > 0.01) {
		c += textureGrad(map, p.zy + 0.31, dx.zy, dy.zy) * w.x;
	}
	if (w.z > 0.01) {
		c += textureGrad(map, p.xy + 0.67, dx.xy, dy.xy) * w.z;
	}
	return c;
}

// a place, seen from the side: from x, from above, from z
vec2 side(vec3 p, int f) {
	return f == 1 ? p.xz : f == 0 ? p.zy : p.xy;
}

// One kind's textures on a flat place: its colour, and which way its bumps lean.
// They repeat nowhere one can see: the place is cut into patches that blend, and each turns and shifts the texture its own way.
void patchwork(vec3 page, vec2 p, vec2 dx, vec2 dy, float bumpy, out vec3 colour, out vec2 lean) {
	colour = vec3(0.0);
	lean = vec2(0.0);
#if defined(LITE) || CURRENT_RENDERER == RENDERER_COMPATIBILITY // weaker machines: one read
	colour = textureGrad(layer_maps, vec3(p, page.x), dx, dy).rgb;
	if (bumpy > 0.0) {
		lean = (textureGrad(layer_bumps, vec3(p, page.y), dx, dy).rg * 2.0 - 1.0) * vec2(1.0, -1.0);
	}
#else
	vec2 s = mat2(vec2(1.0, 0.0), vec2(-0.57735, 1.1547)) * p * 1.3;
	ivec2 cell = ivec2(floor(s));
	vec3 w = vec3(fract(s), 0.0);
	w.z = 1.0 - w.x - w.y;
	int up = w.z > 0.0 ? 0 : 1;
	w = up == 0 ? w.zyx : vec3(-w.z, 1.0 - w.y, 1.0 - w.x);
	ivec2 cells[3] = { cell + up, cell + ivec2(up, 1 - up), cell + ivec2(1 - up, up) };
	w *= w;
	w *= w;
	w *= w;
	w /= w.x + w.y + w.z;
	w *= step(0.1, w); // most places need one read, or two
	w /= w.x + w.y + w.z;
	// Far off a patch is a few pixels, whose seams do not show: the likeliest alone, as there reading them all costs the most.
	if (max(dot(dx, dx), dot(dy, dy)) > 0.0004) {
		cells[0] = w.y > w.x && w.y >= w.z ? cells[1] : w.z > w.x ? cells[2] : cells[0];
		w = vec3(1.0, 0.0, 0.0);
	}
	for (int i = 0; i < 3; i++) {
		if (w[i] <= 0.0) {
			continue;
		}
		vec3 r = chance(cells[i]);
		float c = cos(r.x * TAU * page.z), n = sin(r.x * TAU * page.z);
		mat2 turn = mat2(vec2(c, n), vec2(-n, c));
		vec2 q = turn * p + r.yz;
		vec2 qx = turn * dx, qy = turn * dy;
		colour += textureGrad(layer_maps, vec3(q, page.x), qx, qy).rgb * w[i];
		if (bumpy > 0.0) {
			lean += (((textureGrad(layer_bumps, vec3(q, page.y), qx, qy).rg * 2.0 - 1.0) * vec2(1.0, -1.0)) * turn) * w[i];
		}
	}
#endif
}

void fragment() {
	vec2 uv = (at.xz / land.z + 0.5) / land.xy;
	vec2 lean = texture(normals, uv).rg * 2.0 - 1.0;
	vec3 n = normalize(vec3(lean.x, sqrt(max(0.02, 1.0 - dot(lean, lean))), lean.y));
	float slope = degrees(acos(clamp(n.y, 0.0, 1.0)));
	float across = length(fwidth(at.xz)) / METRE; // metres in a pixel
	float close = 1.0 - smoothstep(0.08, 0.6, across);
	vec3 faces = pow(abs(n) * vec3(1.0, 1.25, 1.0), vec3(6.0));
	faces /= faces.x + faces.y + faces.z;
	faces *= step(0.01, faces);
	faces /= faces.x + faces.y + faces.z;
#ifdef LITE
	faces = step(vec3(max(faces.x, max(faces.y, faces.z))), faces); // the way it mostly faces, alone: one read of each texture
	faces /= faces.x + faces.y + faces.z;
#endif
	vec3 dx = dFdx(at);
	vec3 dy = dFdy(at);
#ifdef LITE
	vec4 mid = laid(grain, at / (47.0 * METRE), faces, dx / (47.0 * METRE), dy / (47.0 * METRE)); // (a weak GPU: no finer grain, no bumps of the textures)
	vec4 fine = mid;
#else
	vec4 fine = laid(grain, at / (5.3 * METRE), faces, dx / (5.3 * METRE), dy / (5.3 * METRE));
	vec4 mid = laid(grain, at / (47.0 * METRE), faces, dx / (47.0 * METRE), dy / (47.0 * METRE));
#endif
	vec4 wide_grain = widely(at.xz);
	vec4 widest_grain = widest(at.xz);
	float blotch = smoothstep(0.2, 0.8, mid.r * 0.3 + wide_grain.r * 0.4 + widest_grain.r * 0.3);
	float bumps = (wide_grain.r - 0.5) * 1.6 + (mid.r - 0.5) * 0.8 + (fine.r - 0.5) * 0.25;
	vec2 bump = (fine.ba - 0.5) * close * 2.0 + (mid.ba - 0.5) * (1.0 - smoothstep(0.6, 4.0, across)) * 1.5;
	// a land's mask has one kind a point: its squares' edges are made ragged
	float pebbly = 1.0; // and up very close, grit
#ifndef LITE
	if (across < 0.03) {
		vec4 grit = laid(grain, at / (0.9 * METRE), faces, dx / (0.9 * METRE), dy / (0.9 * METRE));
		float sharp = 1.0 - smoothstep(0.005, 0.03, across);
		pebbly = 1.0 + (grit.r - 0.5) * 0.7 * sharp;
		bump += (grit.ba - 0.5) * sharp;
	}
#endif
	vec4 m = masked ? texture(mask, uv + (from_land ? (fine.ba - 0.5) * 2.5 / land.xy : vec2(0.0))) : vec4(0.0);
	// the two kinds there is most of
	float rest = 1.0;
	ivec2 kinds = ivec2(0);
	vec2 shares = vec2(0.0);
	for (int k = 4; k >= 0; k--) {
		float w = k > 0 ? rest * covers(k, m, slope, at.y, bumps) : rest;
		rest -= w;
		if (w > shares.x) {
			shares = vec2(w, shares.x);
			kinds = ivec2(k, kinds.x);
		} else if (w > shares.y) {
			shares.y = w;
			kinds.y = k;
		}
	}
	shares /= shares.x + shares.y;
	if (shares.y < 0.08) { // too little for its height to bring it out
		shares = vec2(1.0, 0.0);
	}
	float grassy = kinds.x == 0 ? shares.x : kinds.y == 0 ? shares.y : 0.0;
	float finest = sqrt(min(dot(dx, dx), dot(dy, dy))); // a pixel's shorter side
	vec3 colour = vec3(0.0);
	vec3 plain = vec3(0.0); // the same without its grain
	float rough = 0.0;
	vec3 bent = vec3(0.0);
	float all = 0.0;
	for (int i = 0; i < 2 && shares[i] > 0.0; i++) {
		int k = kinds[i];
		vec3 c = mix(layer_colour[k].rgb, layer_second[k].rgb, blotch);
		vec3 even = c * 0.95;
		vec3 b = -vec3(bump.x, 0.0, bump.y) * DEEP[k];
		float tall = dot(vec4(fine.r, mid.r, fine.g, mid.g), TALL[k]);
		float size = layer_feel[k].z * METRE;
		if (size > 0.0 && layer_page[k].x >= 0.0) {
			vec3 tex = vec3(0.0);
			vec3 own = textureLod(layer_maps, vec3(0.5, 0.5, layer_page[k].x), 16.0).rgb; // its colour from far off
			vec3 p = at / size, px = dx / size, py = dy / size, one;
			vec2 tip;
			// from so far off that a whole texture is a few pixels, it is one even colour: no reads, and no repeats to see
			float seen = 1.0 - smoothstep(0.04, 0.08, finest / size);
			float bumpy = layer_page[k].y >= 0.0 ? close * (1.0 - smoothstep(0.02, 0.05, finest / size)) : 0.0;
#ifdef LITE
			bumpy = 0.0;
#endif
			b = vec3(0.0);
#ifdef LITE
			if (seen > 0.0) { // one face (the way it mostly faces), so no loop
				int f = faces.x > 0.5 ? 0 : faces.z > 0.5 ? 2 : 1;
				patchwork(layer_page[k], side(p, f), side(px, f), side(py, f), bumpy, one, tip);
				tex = one;
				b = f == 1 ? vec3(tip.x, 0.0, tip.y) : f == 0 ? vec3(0.0, tip.y, tip.x) : vec3(tip, 0.0);
			}
#else
			for (int f = 0; f < 3 && seen > 0.0; f++) {
				if (faces[f] > 0.0) {
					patchwork(layer_page[k], side(p, f), side(px, f), side(py, f), bumpy, one, tip);
					tex += one * faces[f];
					b += (f == 1 ? vec3(tip.x, 0.0, tip.y) : f == 0 ? vec3(0.0, tip.y, tip.x) : vec3(tip, 0.0)) * faces[f];
				}
			}
#endif
			tex = mix(own, tex, seen);
			b = b * bumpy - vec3(bump.x, 0.0, bump.y) * 0.5 * layer_feel[k].w;
			vec3 light = tex / max(own, vec3(0.02));
			light *= mix(1.0, (0.7 + 0.6 * tall) * pebbly, layer_feel[k].w); // and its grain, which is broader
			light = min(light, vec3(1.5) + 0.2 * light);
			tall = clamp(dot(light, vec3(0.1667)), 0.0, 1.0);
			c = mix(tex * (0.85 + 0.3 * blotch), even * light, layer_feel[k].w);
			even = mix(own * (0.85 + 0.3 * blotch), even, layer_feel[k].w);
		} else {
			c *= mix(0.95, 0.35 + 1.2 * tall, 0.45 + 0.55 * close);
		}
		// the higher of two grounds shows first where they meet
		float w = shares[i] * exp2(9.0 * log2(shares[i] + tall));
		colour += c * w;
		plain += even * w;
		// not by height: before the picture, a pass works out only how the ground leans, and then need not read its colours
		rough += layer_feel[k].x * shares[i];
		bent += b * shares[i];
		all += w;
	}
	colour /= all;
	plain /= all;
	if (grass_reach > 0.0) {
		colour *= 1.0 - 0.3 * grassy * (1.0 - smoothstep(0.1, 0.7, distance(at, eye) / grass_reach));
	}
	if (land_normal_depth > 0.0) {
		vec2 g = texture(land_normal, uv).rg * 2.0 - 1.0;
		n = normalize(n + vec3(g.x, 0.0, g.y) * land_normal_depth);
	}
	n = normalize(n + bent * 0.8 * (pictured ? picture_detail : 1.0));
	ALBEDO = colour * (0.8 + 0.4 * wide_grain.g) * (0.85 + 0.3 * widest_grain.r);
	if (pictured) { // the painting's colours, with the grain of the ground kinds up close
		vec2 whole = (land.xy - 1.0) * land.z;
		vec4 paint = painted(at.xz / whole, dx.xz / whole, dy.xz / whole);
		ALBEDO = mix(ALBEDO, paint.rgb * mix(vec3(1.0), clamp(colour / max(plain, vec3(0.02)), 0.25, 3.0), close * picture_detail), paint.a);
	}
#ifndef LITE
	if (pictured && picture_rock > 0.0) {
		float wall = picture_rock * smoothstep(34.0, 52.0, slope);
		if (wall > 0.0) {
			vec3 r = at / (13.0 * METRE);
			vec4 face = laid(grain, r, faces, dx / (13.0 * METRE), dy / (13.0 * METRE));
			// beds: thin flat layers, each a little its own
			vec4 bed = laid(grain, r * vec3(0.25, 1.6, 0.25), faces, dx * vec3(0.25, 1.6, 0.25) / (13.0 * METRE), dy * vec3(0.25, 1.6, 0.25) / (13.0 * METRE));
			ALBEDO *= mix(1.0, 0.78 + 0.42 * smoothstep(0.25, 0.75, face.r) + 0.16 * smoothstep(0.3, 0.7, bed.r), wall);
			n = normalize(n + (vec3(face.b, bed.a, face.a) - 0.5) * wall * 1.2);
		}
	}
#endif
	if (glow_strength > 0.0) {
		EMISSION = ALBEDO * texture(glow, uv).r * glow_strength;
	}
	if (flat_colour.a > 0.5) {
		ALBEDO = vec3(0.0);
		EMISSION = flat_colour.rgb;
	}
	float wet = wetness(fine.r - 0.5);
	ALBEDO *= 1.0 - 0.4 * wet;
	ROUGHNESS = mix(rough, 0.5, wet);
	SPECULAR = 0.25;
	NORMAL = normalize((VIEW_MATRIX * vec4(n, 0.0)).xyz);
#ifdef LITE
	vec2 sun_sky = baked_on ? textureLod(baked, uv, 0.0).rg : vec2(1.0);
	vec4 veil = fw_veil(tiled ? tile_world : at + NODE_POSITION_WORLD);
	ALBEDO = mix(sunlit(ALBEDO, n, sun_sky.r, sun_sky.g) + EMISSION, veil.rgb, veil.a);
#else
	vec2 sun_sky = baked_on ? texture(baked, uv).rg : vec2(1.0);
	AO = sun_sky.g;
#endif
}

#ifndef LITE
void light() {
	float facing = max(dot(NORMAL, LIGHT), 0.0);
	float shade = ATTENUATION;
	if (baked_on && LIGHT_IS_DIRECTIONAL) {
		shade = min(shade, textureLod(baked, (at.xz / land.z + 0.5) / land.xy, 0.0).r);
	}
	DIFFUSE_LIGHT += facing * shade * LIGHT_COLOR / PI;
	vec3 half_way = normalize(LIGHT + VIEW);
	float a = ROUGHNESS * ROUGHNESS;
	float nh = max(dot(NORMAL, half_way), 0.0);
	float d = nh * nh * (a * a - 1.0) + 1.0;
	SPECULAR_LIGHT += facing * shade * LIGHT_COLOR * a * a / (PI * d * d) * 0.04 / PI;
}
#endif
