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
//
// Additions (Command, R-0434):
// - Flag 1: the visibility-bitmask variant ("Screen Space Indirect Lighting with Visibility Bitmask",
//   Therrien, Levesque, Gilet 2023): each sample is an occluder of a set thickness, marking the 32 sectors of
//   the slice's half-disc it covers, instead of raising a horizon behind which all is dark. Thin things (masts,
//   legs, trunks) shade only what they hide. The visibility sums the free sectors by the same cosine weight as
//   GTAO's integral, so an open surface comes out as with GTAO.
// - SPECULAR_OCCLUSION: XeGTAO's bent normals (Intel's per-slice formula; with the bitmask, the free
//   sectors' mean direction), and from them the specular occlusion of the cone-cone intersection Godot's
//   scene shader uses for bent normal maps (Activision, "Practical Real-Time Strategies...", 2016), in a
//   second channel the scene shader multiplies its reflected light by.
// - MODE_BLUR (R-0412/R-0439 item 11, after O3DE Atom's SSAO blur): a separable depth-aware Gaussian before
//   Intel's denoise, horizontal then vertical, of half-width extra.z pixels; a neighbour counts less the
//   further its view depth is from the centre's, so the shade does not bleed over edges.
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
	vec4 extra; // x = flags (1: visibility bitmask); y = the bitmask's occluder thickness (world units);
	// z = the blur's half-width (pixels); w = the blur's direction (0 across, 1 down).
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
#ifdef SPECULAR_OCCLUSION
layout(rg8, set = 0, binding = 2) uniform restrict writeonly image2D out_working_ao; // AO, specular occlusion.
#else
layout(r8, set = 0, binding = 2) uniform restrict writeonly image2D out_working_ao;
#endif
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
	const bool bitmask = (uint(params.extra.x) & 1u) != 0u;
	const float thickness = params.extra.y;
	vec3 bent_normal = vec3(0.0);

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
		uint occluded = 0u; // Bitmask: the sectors of the half-disc around the normal, from n - pi/2 up.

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

			if (bitmask) {
				// Front and back of each sample (the back a thickness behind it, away from the camera), as signed
				// angles from the view vector (side 0 positive), then as parts of the half-disc around n.
				vec3 back0 = sample_delta0 - view_vec * thickness;
				vec3 back1 = sample_delta1 - view_vec * thickness;
				vec2 a0 = vec2(fast_acos(clamp(dot(sample_horizon_vec0, view_vec), -1.0, 1.0)), fast_acos(clamp(dot(normalize(back0), view_vec), -1.0, 1.0)));
				vec2 a1 = -vec2(fast_acos(clamp(dot(sample_horizon_vec1, view_vec), -1.0, 1.0)), fast_acos(clamp(dot(normalize(back1), view_vec), -1.0, 1.0)));
				vec2 u0 = clamp((a0 - n + XE_GTAO_PI_HALF) / XE_GTAO_PI, 0.0, 1.0);
				vec2 u1 = clamp((a1 - n + XE_GTAO_PI_HALF) / XE_GTAO_PI, 0.0, 1.0);
				if (weight0 > 0.0) {
					uint first = uint(min(u0.x, u0.y) * 32.0);
					uint count = uint(ceil(abs(u0.y - u0.x) * 32.0));
					occluded |= (count >= 32u ? 0xFFFFFFFFu : ((1u << count) - 1u)) << min(first, 31u);
				}
				if (weight1 > 0.0) {
					uint first = uint(min(u1.x, u1.y) * 32.0);
					uint count = uint(ceil(abs(u1.y - u1.x) * 32.0));
					occluded |= (count >= 32u ? 0xFFFFFFFFu : ((1u << count) - 1u)) << min(first, 31u);
				}
			} else {
				float shc0 = dot(sample_horizon_vec0, view_vec);
				float shc1 = dot(sample_horizon_vec1, view_vec);
				shc0 = mix(low_horizon_cos0, shc0, weight0);
				shc1 = mix(low_horizon_cos1, shc1, weight1);

				horizon_cos0 = max(horizon_cos0, shc0);
				horizon_cos1 = max(horizon_cos1, shc1);
			}
		}

		// Intel's fudge for slight over-darkening on high slopes.
		projected_normal_vec_length = mix(projected_normal_vec_length, 1.0, 0.05);

		if (bitmask) {
			// The free sectors by GTAO's weight, cos(theta - n) |sin(theta)| (theta from the view vector), so
			// a free half-disc gives what GTAO gives with its horizons at the half-disc's ends.
			const float sin_n = sin(n);
			const float cos_n = cos(n);
			const vec3 ortho = normalize(ortho_direction_vec);
			float free_w = 0.0;
			vec3 free_dir = vec3(0.0);
			// theta - n of sector i is (i + 0.5) pi/32 - pi/2: its cosine and sine by turning one step at a time
			// (no sine or cosine in the loop).
			const float step_c = 0.99518472667; // cos(pi/32)
			const float step_s = 0.09801714033; // sin(pi/32)
			float c = 0.04906767433; // cos(pi/64 - pi/2)
			float sn = -0.99879545621; // sin(pi/64 - pi/2)
			for (uint i = 0u; i < 32u; i++) {
				if (i > 0u) {
					float c_next = c * step_c - sn * step_s;
					sn = sn * step_c + c * step_s;
					c = c_next;
				}
				if ((occluded & (1u << i)) != 0u) {
					continue;
				}
				float sin_t = sin_n * c + cos_n * sn;
				float w = c * abs(sin_t);
				free_w += w;
#ifdef SPECULAR_OCCLUSION
				float cos_t = cos_n * c - sin_n * sn;
				free_dir += w * (cos_t * view_vec + sin_t * ortho);
#endif
			}
			visibility += projected_normal_vec_length * free_w * (XE_GTAO_PI / 32.0);
#ifdef SPECULAR_OCCLUSION
			bent_normal += free_dir * projected_normal_vec_length;
#endif
		} else {
			float h0 = -fast_acos(horizon_cos1);
			float h1 = fast_acos(horizon_cos0);
			float iarc0 = (cos_norm + 2.0 * h0 * sin(n) - cos(2.0 * h0 - n)) / 4.0;
			float iarc1 = (cos_norm + 2.0 * h1 * sin(n) - cos(2.0 * h1 - n)) / 4.0;
			float local_visibility = projected_normal_vec_length * (iarc0 + iarc1);
			visibility += local_visibility;
#ifdef SPECULAR_OCCLUSION
			// Intel's bent normal of the slice (XeGTAO.hlsli, XE_GTAO_COMPUTE_BENT_NORMALS).
			float t0 = (6.0 * sin(h0 - n) - sin(3.0 * h0 - n) + 6.0 * sin(h1 - n) - sin(3.0 * h1 - n) + 16.0 * sin(n) - 3.0 * sin(n + h0) - 3.0 * sin(n + h1)) / 12.0;
			float t1 = (-cos(3.0 * h0 - n) - cos(3.0 * h1 - n) + 8.0 * cos(n) - 3.0 * cos(n + h0) - 3.0 * cos(n + h1)) / 12.0;
			vec3 local_bent = vec3(direction_vec.x * t0, direction_vec.y * t0, -t1);
			// Rotated from (0, 0, -1) to the view vector (XeGTAO_RotFromToMatrix).
			vec3 from = vec3(0.0, 0.0, -1.0);
			vec3 v = cross(from, view_vec);
			float e = dot(from, view_vec);
			float h = 1.0 / (1.0 + e);
			mat3 rot = mat3(
					vec3(e + h * v.x * v.x, h * v.x * v.y + v.z, h * v.x * v.z - v.y),
					vec3(h * v.x * v.y - v.z, e + h * v.y * v.y, h * v.y * v.z + v.x),
					vec3(h * v.x * v.z + v.y, h * v.y * v.z - v.x, e + h * v.z * v.z));
			bent_normal += rot * local_bent * projected_normal_vec_length;
#endif
		}
	}
	visibility /= slice_count;
	visibility = pow(visibility, params.final_value_power);
	visibility = max(0.03, visibility);
	// Godot: SSAO's fadeout by view depth.
	const float fade = clamp((viewspace_z - params.fade_from) / max(params.fade_to - params.fade_from, 1e-4), 0.0, 1.0);
	visibility = mix(visibility, 1.0, fade);

#ifdef SPECULAR_OCCLUSION
	// The specular cone (by roughness, around the reflection) against the visibility cone (around the bent
	// normal, its opening from the visibility), as Godot's scene shader does for bent normal maps.
	float specular = 1.0;
	if (dot(bent_normal, bent_normal) > 1e-8) {
		vec3 bent = normalize(bent_normal);
		float roughness = texelFetch(normal_roughness_buffer, pix_coord, 0).w;
		if (roughness > 0.5) {
			roughness = 1.0 - roughness;
		}
		roughness /= (127.0 / 255.0);
		vec3 refl = reflect(-view_vec, viewspace_normal);
		float cos_a_v = sqrt(clamp(1.0 - visibility, 0.0, 1.0));
		float limited_roughness = max(roughness, 0.01);
		float cos_a_s = exp2((-log(10.0) / log(2.0)) * limited_roughness * limited_roughness);
		float cos_b = dot(bent, refl);
		float r1 = fast_acos(cos_a_v);
		float r2 = fast_acos(cos_a_s);
		float d = fast_acos(clamp(cos_b, -1.0, 1.0));
		float area;
		if (d <= max(r1, r2) - min(r1, r2)) {
			area = 2.0 * XE_GTAO_PI - 2.0 * XE_GTAO_PI * max(cos_a_v, cos_a_s);
		} else if (d >= r1 + r2) {
			area = 0.0;
		} else {
			float delta = abs(r1 - r2);
			float x = 1.0 - clamp((d - delta) / (r1 + r2 - delta), 0.0, 1.0);
			area = smoothstep(0.0, 1.0, x) * (2.0 * XE_GTAO_PI - 2.0 * XE_GTAO_PI * max(cos_a_v, cos_a_s));
		}
		specular = clamp(area / (2.0 * XE_GTAO_PI * max(1.0 - cos_a_s, 1e-4)), 0.0, 1.0);
		specular = mix(specular, 1.0, fade);
	}
	imageStore(out_working_ao, pix_coord, vec4(clamp(visibility / XE_GTAO_OCCLUSION_TERM_SCALE, 0.0, 1.0), specular, 0.0, 0.0));
#else
	imageStore(out_working_ao, pix_coord, vec4(clamp(visibility / XE_GTAO_OCCLUSION_TERM_SCALE, 0.0, 1.0)));
#endif
}

#endif // MODE_MAIN

#ifdef MODE_DENOISE

layout(set = 0, binding = 0) uniform sampler2D source_ao;
layout(set = 0, binding = 1) uniform sampler2D source_edges;
layout(r8, set = 0, binding = 2) uniform restrict writeonly image2D out_final_ao;
#ifdef SPECULAR_OCCLUSION
layout(rg8, set = 0, binding = 3) uniform restrict writeonly image2D out_final_ao_specular; // AO, specular occlusion.
#define AO_T vec2
#define AO_SWIZZLE rg
#else
#define AO_T float
#define AO_SWIZZLE r
#endif

vec4 unpack_edges(float p_packed) {
	uint packed_val = uint(p_packed * 255.5);
	vec4 edges_lrtb;
	edges_lrtb.x = float((packed_val >> 6u) & 0x03u) / 3.0;
	edges_lrtb.y = float((packed_val >> 4u) & 0x03u) / 3.0;
	edges_lrtb.z = float((packed_val >> 2u) & 0x03u) / 3.0;
	edges_lrtb.w = float((packed_val >> 0u) & 0x03u) / 3.0;
	return clamp(edges_lrtb, 0.0, 1.0);
}

AO_T ao_at(ivec2 p_pixel) {
	return texelFetch(source_ao, clamp(p_pixel, ivec2(0), ivec2(params.size) - 1), 0).AO_SWIZZLE;
}

vec4 edges_at(ivec2 p_pixel) {
	return unpack_edges(texelFetch(source_edges, clamp(p_pixel, ivec2(0), ivec2(params.size) - 1), 0).r);
}

void add_sample(AO_T p_ao, float p_edge, inout AO_T r_sum, inout float r_sum_weight) {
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
	AO_T sum = ao_at(pix) * sum_weight;
	add_sample(ao_at(pix + ivec2(-1, 0)), edges_c.x, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(1, 0)), edges_c.y, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(0, -1)), edges_c.z, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(0, 1)), edges_c.w, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(-1, -1)), weight_tl, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(1, -1)), weight_tr, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(-1, 1)), weight_bl, sum, sum_weight);
	add_sample(ao_at(pix + ivec2(1, 1)), weight_br, sum, sum_weight);

#ifdef SPECULAR_OCCLUSION
	float visibility = sum.x / sum_weight * XE_GTAO_OCCLUSION_TERM_SCALE;
	imageStore(out_final_ao, pix, vec4(clamp(visibility, 0.0, 1.0)));
	imageStore(out_final_ao_specular, pix, vec4(clamp(visibility, 0.0, 1.0), clamp(sum.y / sum_weight, 0.0, 1.0), 0.0, 0.0));
#else
	float visibility = sum / sum_weight * XE_GTAO_OCCLUSION_TERM_SCALE;
	imageStore(out_final_ao, pix, vec4(clamp(visibility, 0.0, 1.0)));
#endif
}

#endif // MODE_DENOISE

#ifdef MODE_BLUR

layout(set = 0, binding = 0) uniform sampler2D source_ao;
layout(set = 0, binding = 1) uniform sampler2D viewspace_depth; // The pyramid's first level.
#ifdef SPECULAR_OCCLUSION
layout(rg8, set = 0, binding = 2) uniform restrict writeonly image2D out_ao;
#define BLUR_T vec2
#define BLUR_SWIZZLE rg
#else
layout(r8, set = 0, binding = 2) uniform restrict writeonly image2D out_ao;
#define BLUR_T float
#define BLUR_SWIZZLE r
#endif

void main() {
	ivec2 pix = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = ivec2(params.size);
	if (any(greaterThanEqual(pix, size))) {
		return;
	}
	const int radius = int(params.extra.z);
	const ivec2 step_dir = params.extra.w > 0.5 ? ivec2(0, 1) : ivec2(1, 0);
	const float z = texelFetch(viewspace_depth, pix, 0).r;
	// sigma = half the half-width (Atom's kernel); a depth 2% apart weighs e^-1 as much.
	const float inv_two_sigma2 = 1.0 / (2.0 * max(float(radius) * 0.5, 0.5) * max(float(radius) * 0.5, 0.5));
	const float inv_depth_scale = 1.0 / max(z * 0.02, 1e-4);
	BLUR_T sum = texelFetch(source_ao, pix, 0).BLUR_SWIZZLE;
	float sum_w = 1.0;
	for (int i = 1; i <= radius; i++) {
		float g = exp(-float(i * i) * inv_two_sigma2);
		for (int side = -1; side <= 1; side += 2) {
			ivec2 q = clamp(pix + step_dir * (i * side), ivec2(0), size - 1);
			float w = g * exp(-abs(texelFetch(viewspace_depth, q, 0).r - z) * inv_depth_scale);
			sum += texelFetch(source_ao, q, 0).BLUR_SWIZZLE * w;
			sum_w += w;
		}
	}
#ifdef SPECULAR_OCCLUSION
	imageStore(out_ao, pix, vec4(sum / sum_w, 0.0, 0.0));
#else
	imageStore(out_ao, pix, vec4(sum / sum_w));
#endif
}

#endif // MODE_BLUR
