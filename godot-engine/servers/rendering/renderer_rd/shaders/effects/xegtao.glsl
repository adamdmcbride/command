#[compute]

#version 450

#VERSION_DEFINES

///////////////////////////////////////////////////////////////////////////////////////////////////
// XeGTAO, ported from HLSL to Godot's RD GLSL.
//
// Original: https://github.com/GameTechDev/XeGTAO (XeGTAO.hlsli)
// Copyright (C) 2016-2021, Intel Corporation
// SPDX-License-Identifier: MIT
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
// associated documentation files (the "Software"), to deal in the Software without restriction,
// including without limitation the rights to use, copy, modify, merge, publish, distribute,
// sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or
// substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
// NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT
// OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//
// XeGTAO is based on GTAO/GTSO "Jimenez et al. / Practical Real-Time Strategies for Accurate
// Indirect Occlusion". Implementation: Filip Strugar, Steve Mccalla (Intel).
//
// Changes in this port: Godot's reversed-Z depth and view space (positions are turned into XeGTAO's
// +z-forward space); normals from Godot's normal-roughness buffer; the denoiser reads its 3x3
// neighbourhood with texel fetches instead of gathers (the same weights); one denoise pass, which
// writes Godot's SSAO texture. Off-centre projections are honoured.
///////////////////////////////////////////////////////////////////////////////////////////////////

#define XE_GTAO_PI 3.1415926535897932384626433832795
#define XE_GTAO_PI_HALF 1.5707963267948966192313216916398
#define XE_GTAO_DEPTH_MIP_LEVELS 5.0
#define XE_GTAO_OCCLUSION_TERM_SCALE 1.5

#ifdef MODE_PREFILTER
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
#else
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
#endif

layout(push_constant, std430) uniform Params {
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); z = noise index (0 without TAA); w = far plane.
	vec2 size; // Full-resolution size.
	vec2 pixel_size; // 1 / size.
	float effect_radius; // World units.
	float falloff_range; // Part of the radius.
	float sample_distribution_power;
	float thin_occluder_compensation;
	float final_value_power;
	float depth_mip_sampling_offset;
	float slice_count;
	float steps_per_slice;
	float denoise_blur_beta;
	float fade_from; // View depth where it starts fading out, as SSAO's fadeout (Godot).
	float fade_to; // View depth where it is gone.
	float pad0;
}
params;

#ifdef MODE_PREFILTER

layout(set = 0, binding = 0) uniform sampler2D depth_buffer;
layout(r32f, set = 0, binding = 1) uniform restrict writeonly image2D out_mip0;
layout(r32f, set = 0, binding = 2) uniform restrict writeonly image2D out_mip1;
layout(r32f, set = 0, binding = 3) uniform restrict writeonly image2D out_mip2;
layout(r32f, set = 0, binding = 4) uniform restrict writeonly image2D out_mip3;
layout(r32f, set = 0, binding = 5) uniform restrict writeonly image2D out_mip4;

shared float g_scratch_depths[8][8];

float viewspace_depth(ivec2 p_pixel) {
	ivec2 hi = ivec2(params.size) - 1;
	float d = texelFetch(depth_buffer, clamp(p_pixel, ivec2(0), hi), 0).r;
	return params.depth_ab.x / (d + params.depth_ab.y);
}

// XeGTAO_DepthMIPFilter: a weighted average that favours the nearer depths.
float depth_mip_filter(float p_d0, float p_d1, float p_d2, float p_d3) {
	float max_depth = max(max(p_d0, p_d1), max(p_d2, p_d3));
	const float depth_range_scale_factor = 0.75; // Found empirically (Intel).
	float effect_radius = depth_range_scale_factor * params.effect_radius;
	float falloff_range = params.falloff_range * effect_radius;
	float falloff_from = effect_radius * (1.0 - params.falloff_range);
	float falloff_mul = -1.0 / falloff_range;
	float falloff_add = falloff_from / falloff_range + 1.0;
	float w0 = clamp((max_depth - p_d0) * falloff_mul + falloff_add, 0.0, 1.0);
	float w1 = clamp((max_depth - p_d1) * falloff_mul + falloff_add, 0.0, 1.0);
	float w2 = clamp((max_depth - p_d2) * falloff_mul + falloff_add, 0.0, 1.0);
	float w3 = clamp((max_depth - p_d3) * falloff_mul + falloff_add, 0.0, 1.0);
	float sum = w0 + w1 + w2 + w3;
	return (w0 * p_d0 + w1 * p_d1 + w2 * p_d2 + w3 * p_d3) / sum;
}

// XeGTAO_PrefilterDepths16x16: each group of 8x8 threads makes a 16x16 tile of mip 0 and its
// 8x8, 4x4, 2x2 and 1x1 tiles of mips 1 to 4.
void main() {
	uvec2 tid = gl_LocalInvocationID.xy;
	uvec2 group = gl_WorkGroupID.xy;
	ivec2 base = ivec2(group * 16u + tid * 2u);

	float d0 = viewspace_depth(base + ivec2(0, 0));
	float d1 = viewspace_depth(base + ivec2(1, 0));
	float d2 = viewspace_depth(base + ivec2(0, 1));
	float d3 = viewspace_depth(base + ivec2(1, 1));
	imageStore(out_mip0, base + ivec2(0, 0), vec4(d0));
	imageStore(out_mip0, base + ivec2(1, 0), vec4(d1));
	imageStore(out_mip0, base + ivec2(0, 1), vec4(d2));
	imageStore(out_mip0, base + ivec2(1, 1), vec4(d3));

	float dm1 = depth_mip_filter(d0, d1, d2, d3);
	imageStore(out_mip1, base / 2, vec4(dm1));
	g_scratch_depths[tid.x][tid.y] = dm1;

	barrier();

	if (all(equal(tid % 2u, uvec2(0)))) {
		float in_tl = g_scratch_depths[tid.x + 0u][tid.y + 0u];
		float in_tr = g_scratch_depths[tid.x + 1u][tid.y + 0u];
		float in_bl = g_scratch_depths[tid.x + 0u][tid.y + 1u];
		float in_br = g_scratch_depths[tid.x + 1u][tid.y + 1u];
		float dm2 = depth_mip_filter(in_tl, in_tr, in_bl, in_br);
		imageStore(out_mip2, ivec2(group * 4u + tid / 2u), vec4(dm2));
		g_scratch_depths[tid.x][tid.y] = dm2;
	}

	barrier();

	if (all(equal(tid % 4u, uvec2(0)))) {
		float in_tl = g_scratch_depths[tid.x + 0u][tid.y + 0u];
		float in_tr = g_scratch_depths[tid.x + 2u][tid.y + 0u];
		float in_bl = g_scratch_depths[tid.x + 0u][tid.y + 2u];
		float in_br = g_scratch_depths[tid.x + 2u][tid.y + 2u];
		float dm3 = depth_mip_filter(in_tl, in_tr, in_bl, in_br);
		imageStore(out_mip3, ivec2(group * 2u + tid / 4u), vec4(dm3));
		g_scratch_depths[tid.x][tid.y] = dm3;
	}

	barrier();

	if (all(equal(tid % 8u, uvec2(0)))) {
		float in_tl = g_scratch_depths[tid.x + 0u][tid.y + 0u];
		float in_tr = g_scratch_depths[tid.x + 4u][tid.y + 0u];
		float in_bl = g_scratch_depths[tid.x + 0u][tid.y + 4u];
		float in_br = g_scratch_depths[tid.x + 4u][tid.y + 4u];
		float dm4 = depth_mip_filter(in_tl, in_tr, in_bl, in_br);
		imageStore(out_mip4, ivec2(group + tid / 8u), vec4(dm4));
	}
}

#endif // MODE_PREFILTER

#ifdef MODE_MAIN

layout(set = 0, binding = 0) uniform sampler2D viewspace_depths; // Mips 0 to 4, point sampled.
layout(set = 0, binding = 1) uniform sampler2D normal_roughness_buffer;
layout(r8, set = 0, binding = 2) uniform restrict writeonly image2D out_working_ao;
layout(r8, set = 0, binding = 3) uniform restrict writeonly image2D out_working_edges;

// XeGTAO's view space: x right, y up, z forward (positive). Godot's corrected projection maps pixel
// rows downwards with a negative 1/P11, so (x, y) come out as Godot's view space (y up).
vec3 compute_viewspace_position(vec2 p_screen_pos, float p_viewspace_depth) {
	vec2 ndc = p_screen_pos * 2.0 - 1.0;
	return vec3((ndc + params.proj.zw) * params.proj.xy * p_viewspace_depth, p_viewspace_depth);
}

float fast_acos(float p_in) {
	float x = abs(p_in);
	float res = -0.156583 * x + XE_GTAO_PI_HALF;
	res *= sqrt(max(1.0 - x, 0.0));
	return (p_in >= 0.0) ? res : XE_GTAO_PI - res;
}

vec4 calculate_edges(float p_center_z, float p_left_z, float p_right_z, float p_top_z, float p_bottom_z) {
	vec4 edges_lrtb = vec4(p_left_z, p_right_z, p_top_z, p_bottom_z) - p_center_z;
	float slope_lr = (edges_lrtb.y - edges_lrtb.x) * 0.5;
	float slope_tb = (edges_lrtb.w - edges_lrtb.z) * 0.5;
	vec4 edges_lrtb_slope_adjusted = edges_lrtb + vec4(slope_lr, -slope_lr, slope_tb, -slope_tb);
	edges_lrtb = min(abs(edges_lrtb), abs(edges_lrtb_slope_adjusted));
	return clamp(1.25 - edges_lrtb / (p_center_z * 0.011), 0.0, 1.0);
}

float pack_edges(vec4 p_edges_lrtb) {
	p_edges_lrtb = round(clamp(p_edges_lrtb, 0.0, 1.0) * 2.9);
	return dot(p_edges_lrtb, vec4(64.0 / 255.0, 16.0 / 255.0, 4.0 / 255.0, 1.0 / 255.0));
}

// Hilbert curve index driving the R2 sequence (XeGTAO's SpatioTemporalNoise).
#define XE_HILBERT_LEVEL 6u
#define XE_HILBERT_WIDTH (1u << XE_HILBERT_LEVEL)
uint hilbert_index(uint p_x, uint p_y) {
	uint index = 0u;
	for (uint cur_level = XE_HILBERT_WIDTH / 2u; cur_level > 0u; cur_level /= 2u) {
		uint region_x = (p_x & cur_level) > 0u ? 1u : 0u;
		uint region_y = (p_y & cur_level) > 0u ? 1u : 0u;
		index += cur_level * cur_level * ((3u * region_x) ^ region_y);
		if (region_y == 0u) {
			if (region_x == 1u) {
				p_x = (XE_HILBERT_WIDTH - 1u) - p_x;
				p_y = (XE_HILBERT_WIDTH - 1u) - p_y;
			}
			uint temp = p_x;
			p_x = p_y;
			p_y = temp;
		}
	}
	return index;
}

vec2 spatio_temporal_noise(uvec2 p_pixel, uint p_temporal_index) {
	uint index = hilbert_index(p_pixel.x % 64u, p_pixel.y % 64u);
	index += 288u * (p_temporal_index % 64u);
	return fract(0.5 + float(index) * vec2(0.75487766624669276005, 0.5698402909980532659114));
}

void main() {
	ivec2 pix_coord = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pix_coord, ivec2(params.size)))) {
		return;
	}
	ivec2 hi = ivec2(params.size) - 1;
	vec2 normalized_screen_pos = (vec2(pix_coord) + 0.5) * params.pixel_size;

	float viewspace_z = texelFetch(viewspace_depths, pix_coord, 0).r;
	float pix_lz = texelFetch(viewspace_depths, clamp(pix_coord + ivec2(-1, 0), ivec2(0), hi), 0).r;
	float pix_rz = texelFetch(viewspace_depths, clamp(pix_coord + ivec2(1, 0), ivec2(0), hi), 0).r;
	float pix_tz = texelFetch(viewspace_depths, clamp(pix_coord + ivec2(0, -1), ivec2(0), hi), 0).r;
	float pix_bz = texelFetch(viewspace_depths, clamp(pix_coord + ivec2(0, 1), ivec2(0), hi), 0).r;

	vec4 edges_lrtb = calculate_edges(viewspace_z, pix_lz, pix_rz, pix_tz, pix_bz);
	imageStore(out_working_edges, pix_coord, vec4(pack_edges(edges_lrtb)));

	// The sky: nothing to occlude.
	if (viewspace_z >= params.depth_ab.w * 0.999) {
		imageStore(out_working_ao, pix_coord, vec4(1.0 / XE_GTAO_OCCLUSION_TERM_SCALE));
		return;
	}

	// Godot's view-space normal (y up, -z forward) into XeGTAO's space (z forward).
	vec3 n_godot = normalize(texelFetch(normal_roughness_buffer, pix_coord, 0).xyz * 2.0 - 1.0);
	vec3 viewspace_normal = vec3(n_godot.xy, -n_godot.z);

	// Move the centre slightly towards the camera (FP32 depths).
	viewspace_z *= 0.99999;

	const vec3 pix_center_pos = compute_viewspace_position(normalized_screen_pos, viewspace_z);
	const vec3 view_vec = normalize(-pix_center_pos);

	const float effect_radius = params.effect_radius;
	const float sample_distribution_power = params.sample_distribution_power;
	const float thin_occluder_compensation = params.thin_occluder_compensation;
	const float falloff_range = params.falloff_range * effect_radius;
	const float falloff_from = effect_radius * (1.0 - params.falloff_range);
	const float falloff_mul = -1.0 / falloff_range;
	const float falloff_add = falloff_from / falloff_range + 1.0;

	float visibility = 0.0;

	vec2 local_noise = spatio_temporal_noise(uvec2(pix_coord), uint(params.depth_ab.z));
	const float noise_slice = local_noise.x;
	const float noise_sample = local_noise.y;

	const float pixel_too_close_threshold = 1.3;
	// Approximate view-space size of a pixel at the centre's depth.
	const float pixel_dir_rb_viewspace_size_at_center_z = viewspace_z * 2.0 * abs(params.proj.x) * params.pixel_size.x;
	float screenspace_radius = effect_radius / pixel_dir_rb_viewspace_size_at_center_z;

	// Fade out for small screen radii.
	visibility += clamp((10.0 - screenspace_radius) / 100.0, 0.0, 1.0) * 0.5;

	const float min_s = pixel_too_close_threshold / screenspace_radius;
	const float slice_count = params.slice_count;
	const float steps_per_slice = params.steps_per_slice;

	for (float slice = 0.0; slice < slice_count; slice++) {
		float slice_k = (slice + noise_slice) / slice_count;
		float phi = slice_k * XE_GTAO_PI;
		float cos_phi = cos(phi);
		float sin_phi = sin(phi);
		// Screen direction (pixels, rows down); its view-space twin has y up.
		vec2 omega = vec2(cos_phi, -sin_phi);
		omega *= screenspace_radius;

		const vec3 direction_vec = vec3(cos_phi, sin_phi, 0.0);
		const vec3 ortho_direction_vec = direction_vec - (dot(direction_vec, view_vec) * view_vec);
		const vec3 axis_vec = normalize(cross(ortho_direction_vec, view_vec));
		vec3 projected_normal_vec = viewspace_normal - axis_vec * dot(viewspace_normal, axis_vec);
		float sign_norm = sign(dot(ortho_direction_vec, projected_normal_vec));
		float projected_normal_vec_length = length(projected_normal_vec);
		float cos_norm = clamp(dot(projected_normal_vec, view_vec) / projected_normal_vec_length, 0.0, 1.0);
		float n = sign_norm * fast_acos(cos_norm);

		const float low_horizon_cos0 = cos(n + XE_GTAO_PI_HALF);
		const float low_horizon_cos1 = cos(n - XE_GTAO_PI_HALF);
		float horizon_cos0 = low_horizon_cos0;
		float horizon_cos1 = low_horizon_cos1;

		for (float s_step = 0.0; s_step < steps_per_slice; s_step++) {
			// R1 sequence.
			const float step_base_noise = float(slice + s_step * steps_per_slice) * 0.6180339887498948482;
			float step_noise = fract(noise_sample + step_base_noise);
			float s = (s_step + step_noise) / steps_per_slice;
			s = pow(s, sample_distribution_power);
			s += min_s;

			vec2 sample_offset = s * omega;
			float sample_offset_length = length(sample_offset);
			const float mip_level = clamp(log2(sample_offset_length) - params.depth_mip_sampling_offset, 0.0, XE_GTAO_DEPTH_MIP_LEVELS - 1.0);

			// Snap to the pixel centre.
			sample_offset = round(sample_offset) * params.pixel_size;

			vec2 sample_screen_pos0 = normalized_screen_pos + sample_offset;
			float sz0 = textureLod(viewspace_depths, sample_screen_pos0, mip_level).r;
			vec3 sample_pos0 = compute_viewspace_position(sample_screen_pos0, sz0);

			vec2 sample_screen_pos1 = normalized_screen_pos - sample_offset;
			float sz1 = textureLod(viewspace_depths, sample_screen_pos1, mip_level).r;
			vec3 sample_pos1 = compute_viewspace_position(sample_screen_pos1, sz1);

			vec3 sample_delta0 = sample_pos0 - pix_center_pos;
			vec3 sample_delta1 = sample_pos1 - pix_center_pos;
			float sample_dist0 = length(sample_delta0);
			float sample_dist1 = length(sample_delta1);

			vec3 sample_horizon_vec0 = sample_delta0 / sample_dist0;
			vec3 sample_horizon_vec1 = sample_delta1 / sample_dist1;

			// Intel's thickness heuristic (with compensation 0 it is the plain fall-off).
			float falloff_base0 = length(vec3(sample_delta0.xy, sample_delta0.z * (1.0 + thin_occluder_compensation)));
			float falloff_base1 = length(vec3(sample_delta1.xy, sample_delta1.z * (1.0 + thin_occluder_compensation)));
			float weight0 = clamp(falloff_base0 * falloff_mul + falloff_add, 0.0, 1.0);
			float weight1 = clamp(falloff_base1 * falloff_mul + falloff_add, 0.0, 1.0);

			float shc0 = dot(sample_horizon_vec0, view_vec);
			float shc1 = dot(sample_horizon_vec1, view_vec);
			shc0 = mix(low_horizon_cos0, shc0, weight0);
			shc1 = mix(low_horizon_cos1, shc1, weight1);

			horizon_cos0 = max(horizon_cos0, shc0);
			horizon_cos1 = max(horizon_cos1, shc1);
		}

		// Intel's fudge for slight over-darkening on high slopes.
		projected_normal_vec_length = mix(projected_normal_vec_length, 1.0, 0.05);

		float h0 = -fast_acos(horizon_cos1);
		float h1 = fast_acos(horizon_cos0);
		float iarc0 = (cos_norm + 2.0 * h0 * sin(n) - cos(2.0 * h0 - n)) / 4.0;
		float iarc1 = (cos_norm + 2.0 * h1 * sin(n) - cos(2.0 * h1 - n)) / 4.0;
		float local_visibility = projected_normal_vec_length * (iarc0 + iarc1);
		visibility += local_visibility;
	}
	visibility /= slice_count;
	visibility = pow(visibility, params.final_value_power);
	visibility = max(0.03, visibility);
	// Godot: SSAO's fadeout by view depth.
	visibility = mix(visibility, 1.0, clamp((viewspace_z - params.fade_from) / max(params.fade_to - params.fade_from, 1e-4), 0.0, 1.0));

	imageStore(out_working_ao, pix_coord, vec4(clamp(visibility / XE_GTAO_OCCLUSION_TERM_SCALE, 0.0, 1.0)));
}

#endif // MODE_MAIN

#ifdef MODE_DENOISE

layout(set = 0, binding = 0) uniform sampler2D source_ao;
layout(set = 0, binding = 1) uniform sampler2D source_edges;
layout(r8, set = 0, binding = 2) uniform restrict writeonly image2D out_final_ao;

vec4 unpack_edges(float p_packed) {
	uint packed_val = uint(p_packed * 255.5);
	vec4 edges_lrtb;
	edges_lrtb.x = float((packed_val >> 6u) & 0x03u) / 3.0;
	edges_lrtb.y = float((packed_val >> 4u) & 0x03u) / 3.0;
	edges_lrtb.z = float((packed_val >> 2u) & 0x03u) / 3.0;
	edges_lrtb.w = float((packed_val >> 0u) & 0x03u) / 3.0;
	return clamp(edges_lrtb, 0.0, 1.0);
}

float ao_at(ivec2 p_pixel) {
	return texelFetch(source_ao, clamp(p_pixel, ivec2(0), ivec2(params.size) - 1), 0).r;
}

vec4 edges_at(ivec2 p_pixel) {
	return unpack_edges(texelFetch(source_edges, clamp(p_pixel, ivec2(0), ivec2(params.size) - 1), 0).r);
}

void add_sample(float p_ao, float p_edge, inout float r_sum, inout float r_sum_weight) {
	r_sum += p_edge * p_ao;
	r_sum_weight += p_edge;
}

// XeGTAO_Denoise, the final (and only) pass.
void main() {
	ivec2 pix = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pix, ivec2(params.size)))) {
		return;
	}
	const float blur_amount = params.denoise_blur_beta;
	const float diag_weight = 0.85 * 0.5;

	vec4 edges_l = edges_at(pix + ivec2(-1, 0));
	vec4 edges_t = edges_at(pix + ivec2(0, -1));
	vec4 edges_r = edges_at(pix + ivec2(1, 0));
	vec4 edges_b = edges_at(pix + ivec2(0, 1));
	vec4 edges_c = edges_at(pix);

	// Edges are not perfectly symmetrical: enforce it (a slightly sharper blur).
	edges_c *= vec4(edges_l.y, edges_r.x, edges_t.w, edges_b.z);

	// A little leaking from neighbours where there are 3 or 4 edges (less aliasing).
	const float leak_threshold = 2.5;
	const float leak_strength = 0.5;
	float edginess = (clamp(4.0 - leak_threshold - dot(edges_c, vec4(1.0)), 0.0, 1.0) / (4.0 - leak_threshold)) * leak_strength;
	edges_c = clamp(edges_c + edginess, 0.0, 1.0);

	float weight_tl = diag_weight * (edges_c.x * edges_l.z + edges_c.z * edges_t.x);
	float weight_tr = diag_weight * (edges_c.z * edges_t.y + edges_c.y * edges_r.z);
	float weight_bl = diag_weight * (edges_c.w * edges_b.x + edges_c.x * edges_l.w);
	float weight_br = diag_weight * (edges_c.y * edges_r.w + edges_c.w * edges_b.y);

	float sum_weight = blur_amount;
	float sum = ao_at(pix) * sum_weight;
	add_sample(ao_at(pix + ivec2(-1, 0)), edges_c.x, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(1, 0)), edges_c.y, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(0, -1)), edges_c.z, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(0, 1)), edges_c.w, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(-1, -1)), weight_tl, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(1, -1)), weight_tr, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(-1, 1)), weight_bl, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(1, 1)), weight_br, sum, sum_weight);

	float visibility = sum / sum_weight * XE_GTAO_OCCLUSION_TERM_SCALE;
	imageStore(out_final_ao, pix, vec4(clamp(visibility, 0.0, 1.0)));
}

#endif // MODE_DENOISE
