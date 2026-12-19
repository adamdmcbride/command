#[compute]

#version 460

#VERSION_DEFINES

// World-space radiance cache on a hash grid, for Forward+ with hardware ray queries (Command Engine
// RT-GI prototype). In the manner of AMD Capsaicin GI-1.x's hash-grid cache and Bevy Solari's world
// cache (both MIT; ideas, our own code): surfaces are binned into cells whose size grows with the
// distance to the camera (so a cell spans about the same number of pixels anywhere), keyed by a
// hash of the cell, its size and the normal's main axis, in a fixed open-addressed table (32-bit
// atomics only).
//
//   MODE_CAPTURE (end of frame): the finished picture at half size, the light that rays will see.
//   MODE_UPDATE (next frame, one thread per slot): each live cell traces a few cosine-weighted rays
//     from the surface it stands for. A hit takes its light from the last picture where the hit is
//     on screen and not hidden; elsewhere from the cache at the hit (more bounces over time).
//     Results average over frames (up to a cap); a cell nobody asked for in a while is freed.
//   MODE_QUERY (half size): each pixel finds (or makes) its cells, at four positions jittered within a
//     cell, and reads their light.
//   MODE_RESOLVE (half size): a depth-aware blur; the scene shader adds the result times albedo.
// No ray per pixel: the rays are per cell, so the cost follows the number of cells on screen.

#if defined(MODE_UPDATE)
#extension GL_EXT_ray_query : require
#endif

#ifndef MODE_UPDATE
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
	vec4 cell; // x = smallest cell (elmos); y = pixels a cell spans; z = ray length; w = rays per cell.
	vec4 misc; // x = frame; y = intensity; z = most samples averaged; w = frames a cell lives unasked.
}
frame;

layout(push_constant, std430) uniform Params {
	ivec2 size;
	uint capacity; // Slots (a power of two).
	uint last_valid; // The captured picture exists.
}
params;

#if defined(MODE_UPDATE) || defined(MODE_QUERY)
layout(set = 2, binding = 0, std430) restrict buffer Keys {
	uint data[];
}
keys;
layout(set = 2, binding = 1, std430) restrict buffer Radiance {
	vec4 data[]; // rgb: light (radiance averaged over the hemisphere); a: samples.
}
radiance;
layout(set = 2, binding = 2, std430) restrict buffer Cells {
	vec4 data[]; // xyz: the surface point the cell traces from; w: its normal (octahedral, 2 x 16 snorm).
}
cells;
layout(set = 2, binding = 3, std430) restrict buffer Life {
	uint data[]; // Frames since a pixel last asked for the cell.
}
life;

uint pcg(uint v) {
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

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

// The cell of a world point seen from the camera: (size level, normal axis, coordinates) hashed into
// a slot and a fingerprint (never 0, which marks an empty slot).
void cell_key(vec3 p, vec3 n, out uint r_slot, out uint r_fingerprint) {
	vec3 cam = vec3(frame.cam_row0.w, frame.cam_row1.w, frame.cam_row2.w);
	float footprint = length(p - cam) * 2.0 * abs(frame.proj.y) / frame.depth_ab.w; // Elmos per half-size pixel.
	float level = max(0.0, ceil(log2(max(footprint * frame.cell.y / frame.cell.x, 1.0))));
	float size = frame.cell.x * exp2(level);
	ivec3 c = ivec3(floor(p / size));
	vec3 a = abs(n);
	uint axis = a.x > a.y && a.x > a.z ? (n.x > 0.0 ? 0u : 1u) : (a.y > a.z ? (n.y > 0.0 ? 2u : 3u) : (n.z > 0.0 ? 4u : 5u));
	uint h = pcg(uint(c.x) + pcg(uint(c.y) + pcg(uint(c.z) + pcg(uint(level) * 8u + axis))));
	r_slot = h & (params.capacity - 1u);
	r_fingerprint = max(pcg(h ^ 0x9e3779b9u), 1u);
}

#define PROBES 16u

// Finds the cell (and marks it asked for); with p_insert, makes it when missing. ~0u: not found / full.
uint cell_find(vec3 p, vec3 n, bool p_insert) {
	uint slot, fingerprint;
	cell_key(p, n, slot, fingerprint);
	for (uint i = 0u; i < PROBES; i++) {
		uint s = (slot + i) & (params.capacity - 1u);
		uint k = keys.data[s];
		if (k == fingerprint) {
			if (p_insert) {
				life.data[s] = 0u;
			}
			return s;
		}
		if (k == 0u) {
			if (!p_insert) {
				return ~0u;
			}
			uint prev = atomicCompSwap(keys.data[s], 0u, fingerprint);
			if (prev == 0u) {
				cells.data[s] = vec4(p, uintBitsToFloat(packSnorm2x16(oct_encode(n))));
				radiance.data[s] = vec4(0.0);
				life.data[s] = 0u;
				return s;
			}
			if (prev == fingerprint) {
				return s;
			}
		}
	}
	return ~0u;
}
#endif

float luminance(vec3 c) {
	return dot(max(c, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
}

#if defined(MODE_QUERY) || defined(MODE_RESOLVE) || defined(MODE_UPDATE)
float linear_depth(float d) {
	return frame.depth_ab.x / (d + frame.depth_ab.y);
}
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
	imageStore(dest, p, vec4(min(c * 0.25, vec3(frame.misc.y > -1.0 ? 1024.0 : 0.0)), 1.0));
}

#endif

#ifdef MODE_UPDATE

layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer; // This frame's (visibility of a hit).
layout(set = 0, binding = 2) uniform sampler2D last_picture; // MODE_CAPTURE's.

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

void main() {
	uint s = gl_GlobalInvocationID.x;
	if (s >= params.capacity || keys.data[s] == 0u) {
		return;
	}
	uint age = life.data[s] + 1u;
	if (age > uint(frame.misc.w)) {
		keys.data[s] = 0u; // Unasked for too long.
		return;
	}
	life.data[s] = age;

	vec4 cell = cells.data[s];
	vec3 n = oct_decode(unpackSnorm2x16(floatBitsToUint(cell.w)));
	vec3 cam = vec3(frame.cam_row0.w, frame.cam_row1.w, frame.cam_row2.w);
	float footprint = length(cell.xyz - cam) * 2.0 * abs(frame.proj.y) / frame.depth_ab.w;
	vec3 origin = cell.xyz + n * (footprint * 1.5 + 0.25);
	vec3 bx = normalize(abs(n.y) < 0.99 ? cross(n, vec3(0.0, 1.0, 0.0)) : cross(n, vec3(1.0, 0.0, 0.0)));
	vec3 by = cross(n, bx);

	int rays = int(frame.cell.w);
	uint seed = pcg(s ^ pcg(uint(frame.misc.x)));
	vec2 half_size = frame.depth_ab.zw;
	vec3 sum = vec3(0.0);
	for (int i = 0; i < rays; i++) {
		float u0 = float(pcg(seed + uint(i) * 2u)) / 4294967295.0;
		float u1 = float(pcg(seed + uint(i) * 2u + 1u)) / 4294967295.0;
		float r = sqrt(u0);
		float a = u1 * 6.28318530718;
		vec3 dir = normalize(bx * (r * cos(a)) + by * (r * sin(a)) + n * sqrt(max(0.0, 1.0 - u0)));
		rayQueryEXT rq;
		rayQueryInitializeEXT(rq, tlas, gl_RayFlagsOpaqueEXT, 0x9F /* not RTSunShadow::MASK_HIT_CASTER, MASK_HIT_SHADOWLESS */, origin, 0.0, dir, frame.cell.z);
		while (rayQueryProceedEXT(rq)) {
		}
		if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
			continue; // The sky: Forward+'s ambient light already has it.
		}
		vec3 hit = origin + dir * rayQueryGetIntersectionTEXT(rq, true);
		bool shaded = false;
		if (params.last_valid != 0u) {
			// On screen now, and the nearest thing there: its light from the last picture.
			vec4 now = frame.world_to_clip * vec4(hit, 1.0);
			if (now.w > 0.0) {
				vec2 uv = now.xy / now.w * 0.5 + 0.5;
				if (all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)))) {
					float z_hit = now.w;
					float z_seen = linear_depth(textureLod(depth_buffer, uv, 0.0).r);
					if (abs(z_seen - z_hit) < 0.03 * z_hit + 1.0) {
						vec4 last = frame.world_to_last_clip * vec4(hit, 1.0);
						vec2 luv = last.xy / last.w * 0.5 + 0.5;
						if (last.w > 0.0 && all(greaterThan(luv, vec2(0.0))) && all(lessThan(luv, vec2(1.0)))) {
							sum += textureLod(last_picture, luv, 0.0).rgb;
							shaded = true;
						}
					}
				}
			}
		}
		if (!shaded) {
			// Off screen or hidden: what the cache holds there (bounces gather over frames).
			uint h = cell_find(hit, -dir, false);
			if (h != ~0u && radiance.data[h].a > 0.0) {
				sum += radiance.data[h].rgb;
			}
		}
	}
	vec3 estimate = sum / float(max(rays, 1));
	vec4 old = radiance.data[s];
	float count = min(old.a + float(rays), frame.misc.z);
	radiance.data[s] = vec4(mix(old.rgb, estimate, float(rays) / count), count);
}

#endif

#ifdef MODE_QUERY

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
		imageStore(dest, p, vec4(0.0));
		return;
	}
	vec2 uv = (vec2(p) + 0.5) / vec2(params.size);
	vec3 world = to_world(view_from(uv, linear_depth(d)), 1.0);
	vec3 nv = normalize(texelFetch(normal_roughness, centre, 0).xyz * 2.0 - 1.0);
	vec3 n = normalize(to_world(nv, 0.0));
	vec3 cam = vec3(frame.cam_row0.w, frame.cam_row1.w, frame.cam_row2.w);
	float footprint = length(world - cam) * 2.0 * abs(frame.proj.y) / frame.depth_ab.w;
	float jitter = footprint * frame.cell.y * 0.5; // About half a cell: neighbours blend over its edge.
	vec3 bx = normalize(abs(n.y) < 0.99 ? cross(n, vec3(0.0, 1.0, 0.0)) : cross(n, vec3(1.0, 0.0, 0.0)));
	vec3 by = cross(n, bx);
	uint seed = pcg(uint(p.x) + pcg(uint(p.y) + pcg(uint(frame.misc.x))));
	vec3 sum = vec3(0.0);
	float found = 0.0;
	for (int i = 0; i < 4; i++) {
		vec2 o = vec2(float(pcg(seed + uint(i) * 2u)), float(pcg(seed + uint(i) * 2u + 1u))) / 4294967295.0 * 2.0 - 1.0;
		vec3 q = world + (bx * o.x + by * o.y) * jitter;
		uint s = cell_find(i == 0 ? world : q, n, true);
		if (s != ~0u) {
			vec4 r = radiance.data[s];
			if (r.a > 0.0) {
				sum += r.rgb;
				found += 1.0;
			}
		}
	}
	imageStore(dest, p, found > 0.0 ? vec4(sum / found, 1.0) : vec4(0.0));
}

#endif

#ifdef MODE_RESOLVE

layout(set = 0, binding = 0) uniform sampler2D source; // MODE_QUERY's.
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(rgba16f, set = 0, binding = 2) uniform restrict writeonly image2D dest;

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, params.size))) {
		return;
	}
	ivec2 full = textureSize(depth_buffer, 0) - 1;
	float d = texelFetch(depth_buffer, min(p * 2, full), 0).r;
	if (d <= 0.0) {
		imageStore(dest, p, vec4(0.0));
		return;
	}
	float zc = linear_depth(d);
	vec4 sum = vec4(0.0);
	float weight = 0.0;
	for (int y = -2; y <= 2; y++) {
		for (int x = -2; x <= 2; x++) {
			ivec2 q = p + ivec2(x, y) * 2;
			if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, params.size))) {
				continue;
			}
			vec4 s = texelFetch(source, q, 0);
			float zq = linear_depth(texelFetch(depth_buffer, min(q * 2, full), 0).r);
			float w = exp(-float(x * x + y * y) * 0.25) * max(0.0, 1.0 - abs(zq - zc) / (zc * 0.03 + 0.05)) * s.a;
			sum += s * w;
			weight += w;
		}
	}
	vec3 gi = weight > 0.0 ? sum.rgb / weight : vec3(0.0);
	imageStore(dest, p, vec4(gi * frame.misc.y, 1.0));
}

#endif
