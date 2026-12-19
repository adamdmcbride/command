#[compute]

#version 460

#VERSION_DEFINES

// PASS: traced local-light shadows. Stands alone: RTSunShadow::trace_local_shadows().
// In: depth, the omni and spot light buffers, the TLAS, the camera. Out: full-size R8, the share of the local lights'
// light that arrives (half-size RG16F between). Rays: K for each half-size pixel (p_rays, 1..8; the caller's choice,
// Command's is rt_choice_v1.gd). Denoiser: its own depth-aware blur; none other needed, noiseless up to K lights.

// Ray-traced shadows of the local (omni and spot) lights for Forward+, against the sun shadow's TLAS.
// Forward+ keeps shading every local light analytically (no shadow maps); this pass estimates which
// share of that light reaches each pixel, as a ratio (Heitz, Hill and McGuire 2018, "Combining
// analytic direct illumination and stochastic shadows"):
//   ratio = sum_i w_i * V_i / sum_i w_i,  w_i = the light's unshadowed diffuse contribution.
// MODE_TRACE, half resolution: a fixed budget of K rays (K slots): the K - 1 strongest lights at the
// point traced exactly, the rest sharing one ray to a light drawn in proportion to w_i. Writes the
// visible share and sum_i w_i. MODE_FILTER: a depth-aware blur weighted by sum_i w_i
// (numerator and denominator filtered together), upsampled into the full-resolution R8 ratio the scene
// shader multiplies the local lights by.

#ifdef MODE_TRACE
#extension GL_EXT_ray_query : require
#endif

#include "../light_data_inc.glsl"

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

#ifdef MODE_TRACE
layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(rg16f, set = 0, binding = 2) uniform restrict writeonly image2D traced; // Visible share, sum of weights.
layout(set = 0, binding = 3, std430) restrict readonly buffer OmniLights {
	LightData data[];
}
omni_lights;
layout(set = 0, binding = 4, std430) restrict readonly buffer SpotLights {
	LightData data[];
}
spot_lights;
#else
layout(set = 0, binding = 0) uniform sampler2D traced;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(r8, set = 0, binding = 2) uniform restrict writeonly image2D output_ratio;
#endif

layout(push_constant, std430) uniform Params {
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); z = rays per pixel (trace), strength 0 to 1 (filter); w = frame index.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 counts; // x = omni lights, y = spot lights, zw = full-resolution size.
}
params;

float linear_depth(ivec2 p_pixel) {
	return params.depth_ab.x / (texelFetch(depth_buffer, p_pixel, 0).r + params.depth_ab.y);
}

#ifdef MODE_TRACE

#define MAX_SLOTS 8
#define MAX_CANDIDATES 32

// One step of a PCG-style hash: a uniform number in [0, 1).
float random(inout uint p_seed) {
	p_seed = p_seed * 747796405u + 2891336453u;
	uint word = ((p_seed >> ((p_seed >> 28u) + 4u)) ^ p_seed) * 277803737u;
	return float((word >> 22u) ^ word) * (1.0 / 4294967296.0);
}

vec3 view_position(ivec2 p_pixel, vec2 p_size) {
	vec2 ndc = (vec2(p_pixel) + 0.5) / p_size * 2.0 - 1.0;
	float z_lin = linear_depth(p_pixel);
	return vec3((ndc + params.proj.zw) * params.proj.xy * z_lin, -z_lin);
}

vec3 to_world(vec3 p_view, float p_w) {
	vec4 v = vec4(p_view, p_w);
	return vec3(dot(params.cam_row0, v), dot(params.cam_row1, v), dot(params.cam_row2, v));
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

// The unshadowed diffuse weight of a light at a point (view space), as Forward+ shades it.
float light_weight(vec3 p_position, float p_inv_radius, float p_decay, vec3 p_color, vec3 p_vp, vec3 p_vn, out vec3 r_l) {
	vec3 rel = p_position - p_vp;
	float d = length(rel);
	r_l = rel / max(d, 1e-4);
	if (d * p_inv_radius >= 1.0) {
		return 0.0;
	}
	float ndl = dot(p_vn, r_l);
	if (ndl <= 0.0) {
		return 0.0;
	}
	return max(attenuation(d, p_inv_radius, p_decay) * ndl * luminance(p_color), 0.0);
}

float weight_of(uint p_index, uint p_omni_count, vec3 p_vp, vec3 p_vn) {
	vec3 l;
	if (p_index < p_omni_count) {
		return light_weight(omni_lights.data[p_index].position, omni_lights.data[p_index].inv_radius, omni_lights.data[p_index].attenuation, omni_lights.data[p_index].color, p_vp, p_vn, l);
	}
	uint s = p_index - p_omni_count;
	float w = light_weight(spot_lights.data[s].position, spot_lights.data[s].inv_radius, spot_lights.data[s].attenuation, spot_lights.data[s].color, p_vp, p_vn, l);
	if (w > 0.0) {
		float cone = spot_lights.data[s].cone_angle;
		float scos = max(dot(-l, spot_lights.data[s].direction), cone);
		float rim = max(1e-4, (1.0 - scos) / (1.0 - cone));
		w *= 1.0 - pow(rim, spot_lights.data[s].cone_attenuation);
	}
	return max(w, 0.0);
}

// One shadow ray from a point (world space) toward a light: 1 when nothing is in the way.
float visibility(uint p_index, uint p_omni_count, vec3 p_origin) {
	vec3 light_view = p_index >= p_omni_count ? spot_lights.data[p_index - p_omni_count].position : omni_lights.data[p_index].position;
	vec3 to_light = to_world(light_view, 1.0) - p_origin;
	float d = length(to_light);
	// Stop short of the light: it usually sits on or in what makes it (a muzzle, a lamp, a wreck).
	float tmax = max(d * 0.9 - 2.0, 0.0);
	if (tmax <= 0.0) {
		return 1.0;
	}
	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, tlas, gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT, 0x9F /* not RTSunShadow::MASK_HIT_* */, p_origin, 0.0, to_light / d, tmax);
	while (rayQueryProceedEXT(rq)) {
	}
	return rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT ? 0.0 : 1.0;
}

void main() {
	ivec2 half_pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 half_size = imageSize(traced);
	if (any(greaterThanEqual(half_pixel, half_size))) {
		return;
	}
	ivec2 size = ivec2(params.counts.zw);
	ivec2 pixel = min(half_pixel * 2, size - 1);
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	if (depth <= 0.0) {
		imageStore(traced, half_pixel, vec4(1.0, 0.0, 0.0, 0.0));
		return;
	}
	vec2 fsize = vec2(size);
	vec3 vp = view_position(pixel, fsize);
	ivec2 hi = size - 1;
	vec3 vx0 = view_position(min(pixel + ivec2(1, 0), hi), fsize) - vp;
	vec3 vx1 = vp - view_position(max(pixel - ivec2(1, 0), ivec2(0)), fsize);
	vec3 vy0 = view_position(min(pixel + ivec2(0, 1), hi), fsize) - vp;
	vec3 vy1 = vp - view_position(max(pixel - ivec2(0, 1), ivec2(0)), fsize);
	vec3 dx = abs(vx0.z) < abs(vx1.z) ? vx0 : vx1;
	vec3 dy = abs(vy0.z) < abs(vy1.z) ? vy0 : vy1;
	vec3 vn = normalize(cross(dy, dx));
	if (dot(vn, vp) > 0.0) {
		vn = -vn;
	}

	// At K = 1 there is no slot to own: one light drawn in proportion to its weight, by noise that is even across the
	// picture (which the blur below takes out far better than plain random numbers).
	// Above that, a fixed budget of K shadow rays per pixel (K = the rays setting, 1..MAX_SLOTS), in K slots
	// (NVIDIA's RTX Godot fork, fog_shadows_add_positional/_slot_add/_resolve, as a budget; here the
	// slots are dealt by strength, not round-robin): the K - 1 strongest lights at this point each own
	// a slot and are traced exactly; every other light shares the last slot, one of them drawn in
	// proportion to its weight by a one-pass weighted reservoir. So up to K lights at a point give a
	// noiseless answer, and more lights cost no more rays and no candidate arrays:
	//   share = (sum_own w_i * V_i + W_rest * V_pick) / sum_i w_i.
	uint omni_count = uint(params.counts.x);
	uint spot_count = uint(params.counts.y);
	int slots = clamp(int(params.depth_ab.z), 1, MAX_SLOTS);
	int owned_max = slots - 1;
	float own_w[MAX_SLOTS];
	uint own_id[MAX_SLOTS];
	int owned = 0;
	float weights[MAX_CANDIDATES];
	uint ids[MAX_CANDIDATES];
	uint n = 0u;
	float total = 0.0;
	float rest_w = 0.0;
	uint rest_id = 0xFFFFFFFFu;
	float frame = params.depth_ab.w;
	uint seed = (uint(half_pixel.x) * 1973u + uint(half_pixel.y) * 9277u + uint(frame) * 26699u) | 1u;
	for (uint i = 0u; i < omni_count + spot_count; i++) {
		float w = weight_of(i, omni_count, vp, vn);
		if (w <= 0.0) {
			continue;
		}
		total += w;
		if (slots == 1) {
			if (n < MAX_CANDIDATES) {
				weights[n] = w;
				ids[n] = i;
				n++;
			} else {
				// Full: replace the weakest (its weight still counts in the total).
				uint weakest = 0u;
				for (uint k = 1u; k < MAX_CANDIDATES; k++) {
					weakest = weights[k] < weights[weakest] ? k : weakest;
				}
				if (w > weights[weakest]) {
					weights[weakest] = w;
					ids[weakest] = i;
				}
			}
			continue;
		}
		// Own a slot if there is room or this beats the weakest owner; whoever loses goes to the rest.
		uint out_id = i;
		float out_w = w;
		if (owned < owned_max) {
			own_w[owned] = w;
			own_id[owned] = i;
			owned++;
			continue;
		}
		if (owned_max > 0) {
			int weakest = 0;
			for (int k = 1; k < owned_max; k++) {
				weakest = own_w[k] < own_w[weakest] ? k : weakest;
			}
			if (w > own_w[weakest]) {
				out_id = own_id[weakest];
				out_w = own_w[weakest];
				own_w[weakest] = w;
				own_id[weakest] = i;
			}
		}
		rest_w += out_w;
		if (random(seed) * rest_w < out_w) {
			rest_id = out_id;
		}
	}
	if (total <= 1e-6) {
		imageStore(traced, half_pixel, vec4(1.0, 0.0, 0.0, 0.0));
		return;
	}

	vec3 wp = to_world(vp, 1.0);
	vec3 wn = normalize(to_world(vn, 0.0));
	float footprint = length(vp) * abs(params.proj.y) * 2.0 / fsize.y;
	vec3 origin = wp + wn * footprint * 3.0;

	if (slots == 1) {
		float kept = 0.0;
		for (uint k = 0u; k < n; k++) {
			kept += weights[k];
		}
		float noise = fract(52.9829189 * fract(dot(vec2(half_pixel) + frame * 5.588238, vec2(0.06711056, 0.00583715))));
		float u = fract(noise) * kept;
		uint pick = n - 1u;
		float acc = 0.0;
		for (uint k = 0u; k < n; k++) {
			acc += weights[k];
			if (u < acc) {
				pick = k;
				break;
			}
		}
		// (lights dropped from the candidates count as visible)
		float one = (visibility(ids[pick], omni_count, origin) * kept + (total - kept)) / total;
		imageStore(traced, half_pixel, vec4(one, min(total, 60000.0), 0.0, 0.0));
		return;
	}

	float lit = 0.0;
	for (int k = 0; k < owned; k++) {
		lit += own_w[k] * visibility(own_id[k], omni_count, origin);
	}
	if (rest_id != 0xFFFFFFFFu) {
		lit += rest_w * visibility(rest_id, omni_count, origin);
	}
	float share = clamp(lit / total, 0.0, 1.0);
	imageStore(traced, half_pixel, vec4(share, min(total, 60000.0), 0.0, 0.0));
}

#else

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = ivec2(params.counts.zw);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	if (texelFetch(depth_buffer, pixel, 0).r <= 0.0) {
		imageStore(output_ratio, pixel, vec4(1.0));
		return;
	}
	float zc = linear_depth(pixel);
	ivec2 half_size = textureSize(traced, 0);
	ivec2 center = pixel / 2;
	float sum = 0.0;
	float weight = 0.0;
	for (int y = -3; y <= 3; y++) {
		for (int x = -3; x <= 3; x++) {
			ivec2 q = center + ivec2(x, y);
			if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, half_size))) {
				continue;
			}
			vec2 t = texelFetch(traced, q, 0).rg;
			float zq = linear_depth(min(q * 2, size - 1));
			float w = exp(-float(x * x + y * y) * 0.12) * max(0.0, 1.0 - abs(zq - zc) / (zc * 0.03 + 0.05)) * t.y;
			sum += t.x * w;
			weight += w;
		}
	}
	float ratio = weight > 1e-6 ? sum / weight : 1.0;
	imageStore(output_ratio, pixel, vec4(mix(1.0, ratio, params.depth_ab.z))); // z: strength, in the filter.
}

#endif
