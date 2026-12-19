#[compute]

#version 460

#VERSION_DEFINES

// ReSTIR DI for the shadows of Forward+'s local (omni and spot) lights (Command Engine RT-RESTIR).
//
// Forward+ keeps shading every local light analytically and unshadowed; this pass estimates the share of
// that light which reaches each pixel, as Heitz, Hill and McGuire's ratio (2018):
//     ratio = sum_i w_i V_i / sum_i w_i,   w_i = light i's unshadowed diffuse weight here.
// With one light y drawn by reservoir resampling in proportion to w (ReSTIR DI: Bitterli, Wyman, Pharr,
// Shirley, Novak and Jarosz 2020, "Spatiotemporal reservoir resampling for real-time ray tracing with
// dynamic direct lighting"), the same reservoir estimates the numerator and the denominator, and the
// ratio is V(y): one shadow ray per pixel, whatever the number of lights. Written from the paper; no
// code taken from RTXDI or any other implementation.
//
//   MODE_TEMPORAL (half size): initial candidates from the pixel's Forward+ cluster (every light there
//     when it holds at most `candidates`, else that many drawn stratified: the cost does not follow the
//     light count), then the pixel's reservoir from last frame (reprojected, its light renumbered to
//     this frame's buffers), combined with confidence weights (M capped). Also writes the half-size
//     depth the shadow denoiser reads.
//   MODE_SPATIAL (half size): a few neighbours' reservoirs (similar depth and normal) joined in; the
//     result is next frame's history; then one shadow ray to a point on the chosen light (a sphere of
//     the light's size, or a share of its range: soft penumbras), written as (visibility, hit distance)
//     for the shadow denoiser.
//   MODE_UPSAMPLE (full size): the (denoised) half-size visibility to the full-size R8 ratio the scene
//     shader multiplies the local lights by; without the denoiser a small depth-aware blur first.
// Reuse is the biased kind (no visibility in the reuse weights; Bitterli et al. section 4.3).

#if defined(MODE_SPATIAL)
#extension GL_EXT_ray_query : require
#endif

#include "../light_data_inc.glsl"

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0, std140) uniform Frame {
	mat4 prev_world_to_clip; // Last frame's corrected projection times view.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); z = z_far; w = frame.
	vec4 size; // xy = full size; zw = half size.
	uvec4 cluster; // x = shift; y = width (clusters); z = max elements / 32; w = type size.
	uvec4 counts; // x = omni lights; y = spot lights; z = last frame's lights (remap size); w = history valid.
	vec4 settings; // x = candidates; y = temporal M cap; z = spatial neighbours; w = spatial radius (half px).
	vec4 settings2; // x = soft radius as a share of the range; y = depth tolerance; z = normal cos; w = 1: denoised.
}
frame;

layout(set = 0, binding = 1) uniform sampler2D depth_buffer; // Full size.

#if defined(MODE_TEMPORAL) || defined(MODE_SPATIAL)
layout(set = 0, binding = 3, std430) restrict readonly buffer OmniLights {
	LightData data[];
}
omni_lights;
layout(set = 0, binding = 4, std430) restrict readonly buffer SpotLights {
	LightData data[];
}
spot_lights;
layout(set = 0, binding = 7) uniform usampler2D reservoirs_in; // Half size.
layout(rgba32ui, set = 0, binding = 8) uniform restrict writeonly uimage2D reservoirs_out;
#endif

#ifdef MODE_TEMPORAL
layout(set = 0, binding = 5, std430) restrict readonly buffer Cluster {
	uint data[];
}
cluster_buffer;
layout(set = 0, binding = 6, std430) restrict readonly buffer Remap {
	uint data[]; // Last frame's light index (omni, then spot) to this frame's; ~0u: gone.
}
remap;
layout(r32f, set = 0, binding = 9) uniform restrict writeonly image2D half_depth;
#endif

#ifdef MODE_SPATIAL
layout(set = 0, binding = 10) uniform accelerationStructureEXT tlas;
layout(rg16f, set = 0, binding = 9) uniform restrict writeonly image2D traced; // Visibility, hit distance.
#endif

#ifdef MODE_UPSAMPLE
layout(set = 0, binding = 11) uniform sampler2D visibility; // Half size.
layout(r8, set = 0, binding = 12) uniform restrict writeonly image2D output_ratio;
#endif

#define NO_LIGHT 0xFFFFu

float linear_depth_raw(float p_depth) {
	return frame.depth_ab.x / (p_depth + frame.depth_ab.y);
}

float linear_depth(ivec2 p_pixel) {
	return linear_depth_raw(texelFetch(depth_buffer, p_pixel, 0).r);
}

uint pcg(uint v) {
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

float rand(inout uint r_seed) {
	r_seed = pcg(r_seed);
	return float(r_seed >> 8u) * (1.0 / 16777216.0);
}

vec2 oct_encode(vec3 n) {
	n /= abs(n.x) + abs(n.y) + abs(n.z);
	return n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
}

vec3 oct_decode(vec2 o) {
	vec3 n = vec3(o, 1.0 - abs(o.x) - abs(o.y));
	float t = max(-n.z, 0.0);
	n.xy += vec2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
	return normalize(n);
}

#if defined(MODE_TEMPORAL) || defined(MODE_SPATIAL)

vec3 view_position(ivec2 p_pixel) {
	vec2 ndc = (vec2(p_pixel) + 0.5) / frame.size.xy * 2.0 - 1.0;
	float z_lin = linear_depth(p_pixel);
	return vec3((ndc + frame.proj.zw) * frame.proj.xy * z_lin, -z_lin);
}

vec3 to_world(vec3 p_view, float p_w) {
	vec4 v = vec4(p_view, p_w);
	return vec3(dot(frame.cam_row0, v), dot(frame.cam_row1, v), dot(frame.cam_row2, v));
}

// The view-space normal from the depth around a pixel (the side with the smaller step).
vec3 view_normal(ivec2 p_pixel, vec3 p_vp) {
	ivec2 hi = ivec2(frame.size.xy) - 1;
	vec3 vx0 = view_position(min(p_pixel + ivec2(1, 0), hi)) - p_vp;
	vec3 vx1 = p_vp - view_position(max(p_pixel - ivec2(1, 0), ivec2(0)));
	vec3 vy0 = view_position(min(p_pixel + ivec2(0, 1), hi)) - p_vp;
	vec3 vy1 = p_vp - view_position(max(p_pixel - ivec2(0, 1), ivec2(0)));
	vec3 dx = abs(vx0.z) < abs(vx1.z) ? vx0 : vx1;
	vec3 dy = abs(vy0.z) < abs(vy1.z) ? vy0 : vy1;
	vec3 vn = normalize(cross(dy, dx));
	return dot(vn, p_vp) > 0.0 ? -vn : vn;
}

float attenuation(float p_distance, float p_inv_range, float p_decay) {
	float nd = p_distance * p_inv_range;
	nd *= nd;
	nd *= nd;
	nd = max(1.0 - nd, 0.0);
	nd *= nd;
	return nd * pow(max(p_distance, 0.0001), -p_decay);
}

float luminance(vec3 p_c) {
	return dot(max(p_c, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
}

// The target function: a light's unshadowed diffuse weight at a point (view space), as Forward+ shades it.
float target(uint p_light, vec3 p_vp, vec3 p_vn) {
	uint omni_count = frame.counts.x;
	bool spot = p_light >= omni_count;
	uint s = p_light - omni_count;
	vec3 position = spot ? spot_lights.data[s].position : omni_lights.data[p_light].position;
	float inv_radius = spot ? spot_lights.data[s].inv_radius : omni_lights.data[p_light].inv_radius;
	vec3 rel = position - p_vp;
	float d = length(rel);
	if (d * inv_radius >= 1.0) {
		return 0.0;
	}
	vec3 l = rel / max(d, 1e-4);
	float ndl = dot(p_vn, l);
	if (ndl <= 0.0) {
		return 0.0;
	}
	float decay = spot ? spot_lights.data[s].attenuation : omni_lights.data[p_light].attenuation;
	vec3 color = spot ? spot_lights.data[s].color : omni_lights.data[p_light].color;
	float w = attenuation(d, inv_radius, decay) * ndl * luminance(color);
	if (spot && w > 0.0) {
		float cone = spot_lights.data[s].cone_angle;
		float scos = max(dot(-l, spot_lights.data[s].direction), cone);
		float rim = max(1e-4, (1.0 - scos) / (1.0 - cone));
		w *= 1.0 - pow(rim, spot_lights.data[s].cone_attenuation);
	}
	return max(w, 0.0);
}

struct Reservoir {
	uint light;
	float w_sum;
	float m;
	float target; // Of the kept light, at this pixel.
};

Reservoir reservoir_empty() {
	Reservoir r;
	r.light = NO_LIGHT;
	r.w_sum = 0.0;
	r.m = 0.0;
	r.target = 0.0;
	return r;
}

void reservoir_add(inout Reservoir r, uint p_light, float p_weight, float p_target, inout uint r_seed) {
	if (p_weight <= 0.0) {
		return;
	}
	r.w_sum += p_weight;
	if (rand(r_seed) * r.w_sum < p_weight) {
		r.light = p_light;
		r.target = p_target;
	}
}

// x: light | M << 16; y: W (unbiased contribution weight); z: linear depth; w: world normal (octahedral).
uvec4 reservoir_pack(Reservoir r, float p_z, vec3 p_wn) {
	float big_w = (r.light != NO_LIGHT && r.target > 0.0 && r.m > 0.0) ? r.w_sum / (r.m * r.target) : 0.0;
	uint light = big_w > 0.0 ? r.light : NO_LIGHT;
	uint m = uint(clamp(r.m, 0.0, 65535.0));
	return uvec4((light & 0xFFFFu) | (m << 16u), floatBitsToUint(big_w), floatBitsToUint(p_z), packSnorm2x16(oct_encode(p_wn)));
}

#endif

#ifdef MODE_TEMPORAL

void cluster_get_item_range(uint p_offset, out uint item_min, out uint item_max, out uint item_from, out uint item_to) {
	uint item_min_max = cluster_buffer.data[p_offset];
	item_min = item_min_max & 0xFFFFu;
	item_max = item_min_max >> 16;
	item_from = item_min >> 5;
	item_to = (item_max == 0) ? 0 : ((item_max - 1) >> 5) + 1;
}

uint cluster_get_range_clip_mask(uint i, uint z_min, uint z_max) {
	int local_min = clamp(int(z_min) - int(i) * 32, 0, 31);
	int mask_width = min(int(z_max) - int(z_min), 32 - local_min);
	return bitfieldInsert(uint(0), uint(0xFFFFFFFF), local_min, mask_width);
}

void main() {
	ivec2 half_pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 half_size = ivec2(frame.size.zw);
	if (any(greaterThanEqual(half_pixel, half_size))) {
		return;
	}
	ivec2 size = ivec2(frame.size.xy);
	ivec2 pixel = min(half_pixel * 2, size - 1);
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	imageStore(half_depth, half_pixel, vec4(depth));
	if (depth <= 0.0) {
		imageStore(reservoirs_out, half_pixel, uvec4(NO_LIGHT, 0u, 0u, 0u));
		return;
	}
	vec3 vp = view_position(pixel);
	vec3 vn = view_normal(pixel, vp);
	vec3 wp = to_world(vp, 1.0);
	vec3 wn = normalize(to_world(vn, 0.0));
	uint seed = pcg(uint(half_pixel.x) + pcg(uint(half_pixel.y) + pcg(uint(frame.depth_ab.w))));

	// Initial candidates: the lights of this pixel's cluster (omni, then spot).
	uvec2 cluster_pos = uvec2(pixel) >> frame.cluster.x;
	uint cluster_offset = (frame.cluster.y * cluster_pos.y + cluster_pos.x) * (frame.cluster.z + 32u);
	uint cluster_z = uint(clamp((-vp.z / frame.depth_ab.z) * 32.0, 0.0, 31.0));
	uint offsets[2] = uint[2](cluster_offset, cluster_offset + frame.cluster.w);
	uint bases[2] = uint[2](0u, frame.counts.x);
	uint words = frame.cluster.z;
	// Each type's word range and z clip, read once (the loops below touch only the words that hold lights).
	uint item_min[2], item_max[2], item_from[2], item_to[2];
	uint total = 0u;
	for (uint t = 0u; t < 2u; t++) {
		cluster_get_item_range(offsets[t] + words + cluster_z, item_min[t], item_max[t], item_from[t], item_to[t]);
		item_to[t] = min(item_to[t], words);
		for (uint i = item_from[t]; i < item_to[t]; i++) {
			total += bitCount(cluster_buffer.data[offsets[t] + i] & cluster_get_range_clip_mask(i, item_min[t], item_max[t]));
		}
	}

	Reservoir r = reservoir_empty();
	uint candidates = uint(frame.settings.x);
	if (total > 0u) {
		// Every light when the cluster holds at most `candidates` (each once, weight its target); else
		// `candidates` drawn stratified over the cluster's lights (one random offset, ranks in order, so one walk
		// over the words: the cost follows the words, not lights x candidates), each weighing
		// target * total / candidates.
		bool all_lights = total <= candidates;
		uint count = all_lights ? total : candidates;
		float scale = all_lights ? 1.0 : float(total) / float(candidates);
		float offset = rand(seed);
		uint c = 0u;
		uint next = all_lights ? 0u : min(uint(offset * float(total) / float(candidates)), total - 1u);
		uint passed = 0u;
		for (uint t = 0u; t < 2u && c < count; t++) {
			for (uint i = item_from[t]; i < item_to[t] && c < count; i++) {
				uint mask = cluster_buffer.data[offsets[t] + i] & cluster_get_range_clip_mask(i, item_min[t], item_max[t]);
				uint n = bitCount(mask);
				while (c < count && next < passed + n) {
					uint m = mask;
					for (uint j = passed; j < next; j++) {
						m &= m - 1u;
					}
					uint light = bases[t] + i * 32u + findLSB(m);
					float p = target(light, vp, vn);
					reservoir_add(r, light, p * scale, p, seed);
					c++;
					next = all_lights ? c : min(uint((float(c) + offset) * float(total) / float(candidates)), total - 1u);
				}
				passed += n;
			}
		}
		r.m = 1.0;
	}

	// Temporal reuse: last frame's reservoir at this point, if it saw the same surface.
	if (frame.counts.w != 0u) {
		vec4 clip = frame.prev_world_to_clip * vec4(wp, 1.0);
		if (clip.w > 0.0) {
			vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
			ivec2 prev_pixel = ivec2(floor(uv * frame.size.zw));
			if (all(greaterThanEqual(prev_pixel, ivec2(0))) && all(lessThan(prev_pixel, half_size))) {
				uvec4 q = texelFetch(reservoirs_in, prev_pixel, 0);
				uint prev_light = q.x & 0xFFFFu;
				float prev_z = uintBitsToFloat(q.z);
				vec3 prev_n = oct_decode(unpackSnorm2x16(q.w));
				if (prev_light != NO_LIGHT && prev_light < frame.counts.z && abs(prev_z - clip.w) < frame.settings2.y * clip.w && dot(prev_n, wn) > frame.settings2.z) {
					uint light = remap.data[prev_light];
					if (light < frame.counts.x + frame.counts.y) {
						float prev_m = min(float(q.x >> 16u), frame.settings.y);
						float p = target(light, vp, vn);
						reservoir_add(r, light, p * uintBitsToFloat(q.y) * prev_m, p, seed);
						r.m += prev_m;
					}
				}
			}
		}
	}

	imageStore(reservoirs_out, half_pixel, reservoir_pack(r, -vp.z, wn));
}

#endif

#ifdef MODE_SPATIAL

void main() {
	ivec2 half_pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 half_size = ivec2(frame.size.zw);
	if (any(greaterThanEqual(half_pixel, half_size))) {
		return;
	}
	ivec2 size = ivec2(frame.size.xy);
	ivec2 pixel = min(half_pixel * 2, size - 1);
	uvec4 c = texelFetch(reservoirs_in, half_pixel, 0);
	float z = uintBitsToFloat(c.z);
	if (z <= 0.0) {
		imageStore(reservoirs_out, half_pixel, c);
		imageStore(traced, half_pixel, vec4(1.0, 0.0, 0.0, 0.0));
		return;
	}
	vec3 vp = view_position(pixel);
	vec3 vn = view_normal(pixel, vp);
	vec3 wn = oct_decode(unpackSnorm2x16(c.w));
	uint seed = pcg(uint(half_pixel.x) * 7u + pcg(uint(half_pixel.y) + pcg(uint(frame.depth_ab.w) ^ 0x5bd1e995u)));

	Reservoir r = reservoir_empty();
	uint light = c.x & 0xFFFFu;
	if (light != NO_LIGHT) {
		float m = float(c.x >> 16u);
		float p = target(light, vp, vn);
		reservoir_add(r, light, p * uintBitsToFloat(c.y) * m, p, seed);
		r.m += m;
	}
	int neighbours = int(frame.settings.z);
	float radius = frame.settings.w;
	float angle = rand(seed) * 6.28318530718;
	for (int k = 0; k < neighbours; k++) {
		// A spiral of offsets, rotated per pixel.
		float a = angle + float(k) * 2.39996323;
		float rr = radius * sqrt((float(k) + rand(seed)) / float(max(neighbours, 1)));
		ivec2 q = clamp(half_pixel + ivec2(round(vec2(cos(a), sin(a)) * max(rr, 1.0))), ivec2(0), half_size - 1);
		if (q == half_pixel) {
			continue;
		}
		uvec4 nq = texelFetch(reservoirs_in, q, 0);
		uint nl = nq.x & 0xFFFFu;
		float zq = uintBitsToFloat(nq.z);
		if (nl == NO_LIGHT || abs(zq - z) > frame.settings2.y * z || dot(oct_decode(unpackSnorm2x16(nq.w)), wn) < frame.settings2.z) {
			continue;
		}
		float m = float(nq.x >> 16u);
		float p = target(nl, vp, vn);
		reservoir_add(r, nl, p * uintBitsToFloat(nq.y) * m, p, seed);
		r.m += m;
	}
	// Next frame's history keeps at most the temporal cap.
	Reservoir kept = r;
	uvec4 packed_r = reservoir_pack(kept, z, wn);
	if (kept.m > frame.settings.y) {
		packed_r.x = (packed_r.x & 0xFFFFu) | (uint(frame.settings.y) << 16u);
	}
	imageStore(reservoirs_out, half_pixel, packed_r);

	if (r.light == NO_LIGHT || r.target <= 0.0) {
		imageStore(traced, half_pixel, vec4(1.0, 0.0, 0.0, 0.0));
		return;
	}

	// One shadow ray, to a point on the light (soft shadows).
	uint omni_count = frame.counts.x;
	bool spot = r.light >= omni_count;
	uint s = r.light - omni_count;
	vec3 light_view = spot ? spot_lights.data[s].position : omni_lights.data[r.light].position;
	float inv_radius = spot ? spot_lights.data[s].inv_radius : omni_lights.data[r.light].inv_radius;
	float light_size = spot ? spot_lights.data[s].size : omni_lights.data[r.light].size;
	float soft = max(light_size, frame.settings2.x / max(inv_radius, 1e-6));
	float u0 = rand(seed) * 2.0 - 1.0;
	float u1 = rand(seed) * 6.28318530718;
	float sr = sqrt(max(0.0, 1.0 - u0 * u0));
	vec3 on_light = to_world(light_view, 1.0) + vec3(sr * cos(u1), u0, sr * sin(u1)) * soft * pow(rand(seed), 1.0 / 3.0);

	vec3 wp = to_world(vp, 1.0);
	vec3 wn_view = normalize(to_world(vn, 0.0));
	float footprint = length(vp) * abs(frame.proj.y) * 2.0 / frame.size.y;
	vec3 origin = wp + wn_view * footprint * 3.0;
	vec3 to_light = on_light - origin;
	float d = length(to_light);
	// Stop short of the light: it usually sits on or in what makes it (a muzzle, a lamp, a wreck).
	float tmax = max(d * 0.9 - 2.0, 0.0);
	float v = 1.0;
	float hit_t = 0.0;
	if (tmax > 0.0) {
		rayQueryEXT rq;
		rayQueryInitializeEXT(rq, tlas, gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT, 0x13, origin, 0.0, to_light / d, tmax); // Every caster (RTSunShadow::MASK_*)
		while (rayQueryProceedEXT(rq)) {
		}
		if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
			v = 0.0;
			hit_t = rayQueryGetIntersectionTEXT(rq, true);
		}
	}
	imageStore(traced, half_pixel, vec4(v, hit_t, 0.0, 0.0));
}

#endif

#ifdef MODE_UPSAMPLE

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = ivec2(frame.size.xy);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	float d = texelFetch(depth_buffer, pixel, 0).r;
	if (d <= 0.0) {
		imageStore(output_ratio, pixel, vec4(1.0));
		return;
	}
	float zc = linear_depth_raw(d);
	ivec2 half_size = ivec2(frame.size.zw);
	ivec2 center = pixel / 2;
	// Denoised: the 3x3 half-size texels around (bilateral upsample). Raw rays: a 5x5 depth-aware blur.
	int reach = frame.settings2.w > 0.5 ? 1 : 2;
	float falloff = frame.settings2.w > 0.5 ? 1.0 : 0.3;
	float sum = 0.0;
	float weight = 0.0;
	for (int y = -reach; y <= reach; y++) {
		for (int x = -reach; x <= reach; x++) {
			ivec2 q = center + ivec2(x, y);
			if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, half_size))) {
				continue;
			}
			vec2 delta = vec2(q * 2) + 0.5 - (vec2(pixel) + 0.5) * 1.0;
			float zq = linear_depth(min(q * 2, size - 1));
			float w = exp(-dot(delta, delta) * 0.25 * falloff) * max(0.0, 1.0 - abs(zq - zc) / (zc * 0.03 + 0.05));
			sum += texelFetch(visibility, q, 0).r * w;
			weight += w;
		}
	}
	imageStore(output_ratio, pixel, vec4(weight > 1e-6 ? sum / weight : 1.0));
}

#endif
