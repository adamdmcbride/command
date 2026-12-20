#[compute]

#version 460

#VERSION_DEFINES

// Dynamic diffuse global illumination for Forward+ with ray queries (Command Engine RT-GI2 prototype).
// Our own implementation of the method in Majercik, Guertin, Nowrouzezahrai and McGuire, "Dynamic
// Diffuse Global Illumination with Ray-Traced Irradiance Fields" (JCGT 8(2), 2019) and Majercik et al.,
// "Scaling Probe-Based Real-Time Dynamic Global Illumination for Production" (JCGT 10(2), 2021):
// probes on a grid keep irradiance and ray distance (mean and mean square) in octahedral maps; the
// distances give a Chebyshev visibility test against light leaking through walls.
//
// Made for a top-down strategy camera: the grid is n x n columns over the part of the map in view
// (spacing grows with the view, a power of two), scrolling toroidally (a slot keeps its probes while
// its cell stays in view), with a few layers that stand on the ground under each column (the ground
// found by rays straight down; probes are never under the terrain, so no relocation pass is needed).
//
//   MODE_CAPTURE (end of frame): the finished picture at half size (what rays see where it is on screen).
//   MODE_PLACE: per column, its cell and ground height; a probe whose cell or ground changed starts over.
//   MODE_TRACE: per probe, rays in a spherical Fibonacci set turned by a random rotation each frame,
//     against the sun shadow's TLAS. A hit on screen and not hidden takes its light from the last
//     picture (team colours, glows, lamps, explosions all included); elsewhere the sun (with a
//     shadow ray) and the probes' own irradiance (more bounces over frames) times a fixed albedo.
//     The sky is not added: Forward+'s ambient light already has it.
//   MODE_UPDATE: per probe texel, the rays' cosine-weighted light (8x8 irradiance) and power-weighted
//     distance (16x16), each with a one-texel octahedral border, blended with the last frames.
//   MODE_APPLY (half size): each pixel's eight surrounding probes, weighted trilinearly, by facing and
//     by the Chebyshev test; the scene shader adds the result times albedo. Optionally (sky_occlusion)
//     the probes' share of rays that reach the sky also darkens the ambient light: a large-scale
//     occlusion (valleys, under and between buildings) that screen-space AO is too small to see.

#if defined(MODE_PLACE) || defined(MODE_TRACE)
#extension GL_EXT_ray_query : require
#endif

#if defined(MODE_PLACE) || defined(MODE_TRACE)
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
#elif defined(MODE_UPDATE)
layout(local_size_x = 18, local_size_y = 18, local_size_z = 1) in; // One probe's distance tile a group.
#else
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
#endif

layout(set = 1, binding = 0, std140) uniform Frame {
	mat4 world_to_last_clip; // The captured picture's corrected projection and view.
	mat4 world_to_clip; // This frame's.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); zw = half size.
	vec4 grid; // x, y: the first column's cell (x, z); z: spacing (elmos); w: layer spacing.
	ivec4 counts; // x: columns a side; y: layers; z: rays per probe; w: frame.
	vec4 sun_dir; // xyz: toward the light; w: 1 when there is one.
	vec4 sun_color; // rgb: its light; w: the albedo of surfaces hit off screen.
	vec4 misc; // x: intensity; y: hysteresis; z: ray length; w: normal bias (elmos).
	vec4 misc2; // x: visibility test on; y: height the ground rays start from; z: last picture valid; w: distance cap.
	vec4 rot0; // A random rotation of the ray set, rows.
	vec4 rot1;
	vec4 rot2;
	vec4 misc3; // x: sky occlusion strength (0: the sky's ambient light is left alone); y: effects gain; z: effects threshold.
}
frame;

layout(push_constant, std430) uniform Params {
	ivec2 size; // Half size (apply, capture) or atlas size (update).
	uint probes;
	uint pad;
}
params;

#define IRR_N 8
#define DIST_N 16

struct Probe {
	vec4 pos; // xyz: where it stands; w: its column's ground height.
	ivec4 cell; // x, z: its column's cell; y: the spacing's bits; w: 1 when it starts over this frame.
};

#if defined(MODE_PLACE) || defined(MODE_TRACE) || defined(MODE_UPDATE) || defined(MODE_APPLY)
layout(set = 2, binding = 0, std430) restrict buffer Probes {
	Probe data[];
}
probes;
#endif
#if defined(MODE_TRACE) || defined(MODE_UPDATE)
layout(set = 2, binding = 1, std430) restrict buffer Rays {
	vec4 data[]; // rgb: the light the ray brings; a: hit distance, < 0 for a miss.
}
rays;
#endif

vec2 oct_encode(vec3 n) {
	n /= abs(n.x) + abs(n.y) + abs(n.z);
	vec2 o = n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
	return o;
}
vec3 oct_decode(vec2 o) {
	vec3 n = vec3(o, 1.0 - abs(o.x) - abs(o.y));
	float t = max(-n.z, 0.0);
	n.xy += vec2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
	return normalize(n);
}

vec3 ray_direction(int i, int n) {
	float phi = 6.28318530718 * fract(float(i) * 0.61803398875);
	float c = 1.0 - (2.0 * float(i) + 1.0) / float(n);
	float s = sqrt(max(0.0, 1.0 - c * c));
	vec3 d = vec3(cos(phi) * s, sin(phi) * s, c);
	return vec3(dot(frame.rot0.xyz, d), dot(frame.rot1.xyz, d), dot(frame.rot2.xyz, d));
}

int wrap(int v, int n) {
	return ((v % n) + n) % n;
}

// The probe slot of column (gx, gz) counted from the first column in view, and layer l.
int probe_index(int gx, int gz, int l) {
	int n = frame.counts.x;
	int sx = wrap(int(frame.grid.x) + gx, n);
	int sz = wrap(int(frame.grid.y) + gz, n);
	return sx + sz * n + l * n * n;
}

// Atlas tile of a probe slot: (column x + layer * n, column z).
ivec2 probe_tile(int p) {
	int n = frame.counts.x;
	int l = p / (n * n);
	int c = p - l * n * n;
	return ivec2(c % n + l * n, c / n);
}

#if defined(MODE_TRACE) || defined(MODE_APPLY)
layout(set = 0, binding = 8) uniform sampler2D irradiance_atlas;
#endif
#ifdef MODE_APPLY
layout(set = 0, binding = 9) uniform sampler2D distance_atlas;
#endif

#if defined(MODE_TRACE) || defined(MODE_APPLY)
vec2 atlas_uv(int p, vec3 dir, int texels, vec2 atlas_size) {
	vec2 o = oct_encode(dir) * 0.5 + 0.5;
	vec2 at = vec2(probe_tile(p) * (texels + 2)) + 1.0 + o * float(texels);
	return at / atlas_size;
}

// The probes' irradiance at a world point facing n; with p_visibility the Chebyshev test (APPLY only).
vec4 probe_irradiance(vec3 world, vec3 n, bool p_visibility, out float r_inside) {
	int cols = frame.counts.x;
	int layers = frame.counts.y;
	float spacing = frame.grid.z;
	float ls = frame.grid.w;
	vec2 g = (world.xz / spacing - 0.5) - frame.grid.xy;
	// Fades out over the last column at the grid's edge.
	vec2 edge = min(g + 1.0, float(cols) - g);
	r_inside = clamp(min(edge.x, edge.y), 0.0, 1.0);
	if (r_inside <= 0.0) {
		return vec4(0.0, 0.0, 0.0, 1.0);
	}
	ivec2 base = ivec2(floor(g));
	vec2 t = clamp(g - vec2(base), 0.0, 1.0);
	vec2 irr_size = vec2(textureSize(irradiance_atlas, 0));
#ifdef MODE_APPLY
	vec2 dist_size = vec2(textureSize(distance_atlas, 0));
#endif
	vec4 sum = vec4(0.0);
	float wsum = 0.0;
	for (int c = 0; c < 4; c++) {
		ivec2 off = ivec2(c & 1, c >> 1);
		ivec2 col = clamp(base + off, ivec2(0), ivec2(cols - 1));
		float wxz = (off.x == 1 ? t.x : 1.0 - t.x) * (off.y == 1 ? t.y : 1.0 - t.y);
		float ground = probes.data[probe_index(col.x, col.y, 0)].pos.w;
		float fy = (world.y - ground) / ls - 0.5;
		int l0 = clamp(int(floor(fy)), 0, layers - 1);
		int l1 = min(l0 + 1, layers - 1);
		float ty = clamp(fy - float(l0), 0.0, 1.0);
		for (int k = 0; k < 2; k++) {
			int p = probe_index(col.x, col.y, k == 0 ? l0 : l1);
			float w = wxz * (k == 0 ? 1.0 - ty : ty);
			if (w <= 0.0) {
				continue;
			}
			vec3 pp = probes.data[p].pos.xyz;
			vec3 to_probe = normalize(pp - world);
			float facing = (dot(to_probe, n) + 1.0) * 0.5;
			w *= facing * facing + 0.2;
#ifdef MODE_APPLY
			if (p_visibility) {
				vec3 biased = world + n * frame.misc.w;
				vec3 from_probe = biased - pp;
				float r = length(from_probe);
				vec2 m = textureLod(distance_atlas, atlas_uv(p, from_probe / max(r, 1e-4), DIST_N, dist_size), 0.0).rg;
				if (r > m.x) {
					float variance = abs(m.x * m.x - m.y);
					float d = r - m.x;
					float cheb = variance / (variance + d * d);
					w *= max(cheb * cheb * cheb, 0.0);
				}
			}
#endif
			w = max(w, 1e-6);
			if (w < 0.2) {
				w *= w * w / 0.04; // Crushes small weights (fewer leaks from probes that see nothing).
			}
			sum += textureLod(irradiance_atlas, atlas_uv(p, n, IRR_N, irr_size), 0.0) * w;
			wsum += w;
		}
	}
	return wsum > 0.0 ? sum / wsum : vec4(0.0, 0.0, 0.0, 1.0);
}
#endif

#if defined(MODE_TRACE) || defined(MODE_APPLY)
float linear_depth(float d) {
	return frame.depth_ab.x / (d + frame.depth_ab.y);
}
#endif
#ifdef MODE_APPLY
vec3 view_from(vec2 uv, float z_lin) {
	vec2 ndc = uv * 2.0 - 1.0;
	return vec3((ndc + frame.proj.zw) * frame.proj.xy * z_lin, -z_lin);
}
vec3 to_world(vec3 v, float w) {
	vec4 h = vec4(v, w);
	return vec3(dot(frame.cam_row0, h), dot(frame.cam_row1, h), dot(frame.cam_row2, h));
}
#endif

#ifdef MODE_CAPTURE

layout(set = 0, binding = 0) uniform sampler2D source_color;
layout(rgba16f, set = 0, binding = 1) uniform restrict writeonly image2D dest;

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, params.size))) {
		return;
	}
	ivec2 full = textureSize(source_color, 0) - 1;
	vec3 c = vec3(0.0);
	for (int i = 0; i < 4; i++) {
		c += texelFetch(source_color, min(p * 2 + ivec2(i & 1, i >> 1), full), 0).rgb;
	}
	imageStore(dest, p, vec4(min(c * 0.25, vec3(1024.0)), 1.0));
}

#endif

#ifdef MODE_PLACE

layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;

void main() {
	int n = frame.counts.x;
	int s = int(gl_GlobalInvocationID.x);
	if (s >= n * n) {
		return;
	}
	int sx = s % n;
	int sz = s / n;
	// The cell this slot stands for now: the one in [first, first + n) that wraps onto it.
	ivec2 first = ivec2(frame.grid.xy);
	ivec2 cell = first + ivec2(wrap(sx - first.x, n), wrap(sz - first.y, n));
	float spacing = frame.grid.z;
	float ls = frame.grid.w;
	vec2 centre = (vec2(cell) + 0.5) * spacing;
	float top = frame.misc2.y;
	// The ground: the lowest of five rays straight down (a unit or a roof under one of them is skipped).
	float ground = 1e30;
	for (int i = 0; i < 5; i++) {
		vec2 o = i == 0 ? vec2(0.0) : vec2(i == 1 ? 0.35 : (i == 2 ? -0.35 : 0.0), i == 3 ? 0.35 : (i == 4 ? -0.35 : 0.0)) * spacing;
		rayQueryEXT rq;
		rayQueryInitializeEXT(rq, tlas, gl_RayFlagsOpaqueEXT, 0xFF, vec3(centre.x + o.x, top, centre.y + o.y), 0.0, vec3(0.0, -1.0, 0.0), top + 65536.0);
		while (rayQueryProceedEXT(rq)) {
		}
		if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
			ground = min(ground, top - rayQueryGetIntersectionTEXT(rq, true));
		}
	}
	int spacing_bits = floatBitsToInt(spacing);
	for (int l = 0; l < frame.counts.y; l++) {
		int p = s + l * n * n;
		Probe old = probes.data[p];
		float g = ground < 1e29 ? ground : old.pos.w;
		bool restart = old.cell.x != cell.x || old.cell.z != cell.y || old.cell.y != spacing_bits || abs(old.pos.w - g) > 0.5 * ls;
		Probe now;
		now.pos = vec4(centre.x, g + (float(l) + 0.5) * ls, centre.y, g);
		now.cell = ivec4(cell.x, spacing_bits, cell.y, restart ? 1 : 0);
		probes.data[p] = now;
	}
}

#endif

#ifdef MODE_TRACE

layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer; // This frame's (visibility of a hit).
layout(set = 0, binding = 2) uniform sampler2D last_picture; // MODE_CAPTURE's.

void main() {
	int r = frame.counts.z;
	uint id = gl_GlobalInvocationID.x;
	if (id >= params.probes * uint(r)) {
		return;
	}
	int p = int(id) / r;
	int i = int(id) - p * r;
	vec3 origin = probes.data[p].pos.xyz;
	vec3 dir = ray_direction(i, r);
	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, tlas, gl_RayFlagsOpaqueEXT, 0xFF, origin, 0.0, dir, frame.misc.z);
	while (rayQueryProceedEXT(rq)) {
	}
	if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
		rays.data[id] = vec4(0.0, 0.0, 0.0, -1.0);
		return;
	}
	float t = rayQueryGetIntersectionTEXT(rq, true);
	vec3 hit = origin + dir * t;
	vec3 light = vec3(0.0);
	bool shaded = false;
	if (frame.misc2.z > 0.5) {
		// On screen now, and the nearest thing there: its light from the last picture.
		vec4 now = frame.world_to_clip * vec4(hit, 1.0);
		if (now.w > 0.0) {
			vec2 uv = now.xy / now.w * 0.5 + 0.5;
			if (all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)))) {
				float z_seen = linear_depth(textureLod(depth_buffer, uv, 0.0).r);
				if (abs(z_seen - now.w) < 0.03 * now.w + 1.0) {
					vec4 last = frame.world_to_last_clip * vec4(hit, 1.0);
					vec2 luv = last.xy / last.w * 0.5 + 0.5;
					if (last.w > 0.0 && all(greaterThan(luv, vec2(0.0))) && all(lessThan(luv, vec2(1.0)))) {
						light = textureLod(last_picture, luv, 0.0).rgb;
						// Effects gain (as RT-GI's radiance cascades): what is brighter than the threshold (glowing
						// effects, unit lights' pools, explosions) is raised, so the probes carry them at RTS scale.
						light += max(light - vec3(frame.misc3.z), vec3(0.0)) * (frame.misc3.y - 1.0);
						shaded = true;
					}
				}
			}
		}
	}
	if (!shaded) {
		// Off screen or hidden: the sun and the probes' light there, times a fixed albedo. The hit's
		// normal is not known; it is taken as facing the ray.
		vec3 n = -dir;
		vec3 direct = vec3(0.0);
		float facing = dot(n, frame.sun_dir.xyz);
		if (frame.sun_dir.w > 0.5 && facing > 0.0) {
			rayQueryEXT sq;
			rayQueryInitializeEXT(sq, tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, 0xFF, hit + n * frame.misc.w, 0.0, frame.sun_dir.xyz, 65536.0);
			while (rayQueryProceedEXT(sq)) {
			}
			if (rayQueryGetIntersectionTypeEXT(sq, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
				direct = frame.sun_color.rgb * facing;
			}
		}
		float inside;
		vec3 bounce = probe_irradiance(hit + n * frame.misc.w, n, false, inside).rgb;
		light = frame.sun_color.w * (direct + bounce);
	}
	rays.data[id] = vec4(min(light, vec3(1024.0)), t);
}

#endif

#ifdef MODE_UPDATE

layout(rgba16f, set = 0, binding = 0) uniform restrict image2D irradiance_atlas;
layout(rgba16f, set = 0, binding = 1) uniform restrict image2D distance_atlas; // (rg used; rgba16f is read-write on every Metal tier)

// The direction of texel (x, y) of an n x n octahedral map with a one-texel border (the border
// mirrors the interior, so bilinear filtering wraps across the octahedron's edges).
vec3 texel_direction(ivec2 xy, int n) {
	ivec2 i = xy - 1;
	bool ox = i.x < 0 || i.x >= n;
	bool oy = i.y < 0 || i.y >= n;
	if (ox && oy) {
		i = ivec2(i.x < 0 ? n - 1 : 0, i.y < 0 ? n - 1 : 0);
	} else if (ox) {
		i = ivec2(clamp(i.x, 0, n - 1), n - 1 - i.y);
	} else if (oy) {
		i = ivec2(n - 1 - i.x, clamp(i.y, 0, n - 1));
	}
	return oct_decode((vec2(i) + 0.5) / float(n) * 2.0 - 1.0);
}

#define MAX_RAYS 256
shared vec4 s_ray[MAX_RAYS];
shared vec4 s_dir[MAX_RAYS];

void main() {
	// One group per probe (its 18 x 18 distance tile; the first 10 x 10 threads also its irradiance
	// tile): the probe's rays are read once into shared memory.
	ivec2 g = ivec2(gl_GlobalInvocationID.xy);
	ivec2 tile = ivec2(gl_WorkGroupID.xy);
	ivec2 texel = ivec2(gl_LocalInvocationID.xy);
	int n = frame.counts.x;
	int layer = tile.x / n;
	int p = (tile.x - layer * n) + tile.y * n + layer * n * n;
	int r = min(frame.counts.z, MAX_RAYS);
	for (int i = int(gl_LocalInvocationIndex); i < r; i += 18 * 18) {
		s_ray[i] = rays.data[p * frame.counts.z + i];
		s_dir[i] = vec4(ray_direction(i, frame.counts.z), 0.0);
	}
	memoryBarrierShared();
	barrier();
	if (any(greaterThanEqual(g, params.size))) {
		return; // params.size: the distance atlas's size.
	}
	bool restart = probes.data[p].cell.w != 0;
	float hysteresis = restart ? 0.0 : frame.misc.y;
	bool irr = texel.x < IRR_N + 2 && texel.y < IRR_N + 2;
	vec3 dir_d = texel_direction(texel, DIST_N);
	vec3 dir_i = irr ? texel_direction(texel, IRR_N) : vec3(0.0, 0.0, 1.0);
	float cap = frame.misc2.w;
	vec3 light = vec3(0.0);
	float sky = 0.0; // The share of the rays round the texel's direction that reach the sky.
	float wl = 0.0;
	vec2 dist = vec2(0.0);
	float wd = 0.0;
	for (int i = 0; i < r; i++) {
		vec4 ray = s_ray[i];
		vec3 d = s_dir[i].xyz;
		if (irr) {
			float w = max(dot(dir_i, d), 0.0);
			light += ray.rgb * w;
			sky += ray.a < 0.0 ? w : 0.0;
			wl += w;
		}
		float c = max(dot(dir_d, d), 0.0);
		float c4 = c * c;
		c4 *= c4;
		float c16 = c4 * c4;
		c16 *= c16;
		float w2 = c16 * c4; // cos^20
		float t = ray.a < 0.0 ? cap : min(ray.a, cap);
		dist += vec2(t, t * t) * w2;
		wd += w2;
	}
	if (wd > 1e-5) {
		vec2 m = dist / wd;
		vec2 old = imageLoad(distance_atlas, g).rg;
		imageStore(distance_atlas, g, vec4(mix(m, old, hysteresis), 0.0, 0.0));
	} else if (restart) {
		imageStore(distance_atlas, g, vec4(cap, cap * cap, 0.0, 0.0));
	}
	if (irr) {
		ivec2 gi = tile * (IRR_N + 2) + texel;
		vec4 e = wl > 1e-5 ? vec4(light / wl, sky / wl) : vec4(0.0, 0.0, 0.0, 1.0);
		vec4 old = imageLoad(irradiance_atlas, gi);
		imageStore(irradiance_atlas, gi, mix(e, old, hysteresis));
	}
}

#endif

#ifdef MODE_APPLY

layout(set = 0, binding = 0) uniform sampler2D depth_buffer;
layout(set = 0, binding = 1) uniform sampler2D normal_roughness;
layout(rgba16f, set = 0, binding = 2) uniform restrict writeonly image2D dest;

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, params.size))) {
		return;
	}
	ivec2 full = textureSize(depth_buffer, 0) - 1;
	ivec2 centre = min(p * 2, full);
	float d = texelFetch(depth_buffer, centre, 0).r;
	if (d <= 0.0) {
		// Sky: no light added, and the ambient multiplier stays 1 (linear filtering at half size blends this
		// texel into the edges of what stands against the sky).
		imageStore(dest, p, vec4(0.0, 0.0, 0.0, 1.0));
		return;
	}
	vec2 uv = (vec2(p) + 0.5) / vec2(params.size);
	vec3 world = to_world(view_from(uv, linear_depth(d)), 1.0);
	vec3 nv = normalize(texelFetch(normal_roughness, centre, 0).xyz * 2.0 - 1.0);
	vec3 n = normalize(to_world(nv, 0.0));
	float inside;
	vec4 e = probe_irradiance(world, n, frame.misc2.x > 0.5, inside);
	// a: what the sky's ambient light is multiplied by (its occlusion, faded in by the setting and at the grid's edge).
	float sky = mix(1.0, clamp(e.a, 0.0, 1.0), frame.misc3.x * inside);
	imageStore(dest, p, vec4(e.rgb * frame.misc.x * inside, sky));
}

#endif
