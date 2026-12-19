#[compute]

#version 450

#VERSION_DEFINES

// Ray-traced sun shadow denoiser: a GLSL port of AMD FidelityFX Shadow Denoiser (FidelityFX SDK v1.1.4,
// sdk/include/FidelityFX/gpu/denoiser/ffx_denoiser_shadows_*.h) for Godot's RD compute shaders.
//
// This file is part of the FidelityFX SDK.
//
// Copyright (C) 2024 Advanced Micro Devices, Inc.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files(the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and /or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions :
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
//
// Passes, as AMD's:
//  MODE_PREPARE   packs the one-ray-per-pixel visibility into 32-bit masks of 8 x 4 pixels (bit set: lit),
//                 and writes the linear depth and a normal from the depth buffer (Godot has no normal
//                 buffer at this point of the frame; the trace pass makes its normal the same way).
//  MODE_CLASSIFY  tile classification and temporal reprojection: tiles whose 24 x 24 neighbourhood is all
//                 lit or all shadowed are cleared and skipped; elsewhere a 17 x 17 spatial mean and variance
//                 of the mask, a Welford temporal moment, the history clamped to mean +- 0.5 std, damped on
//                 discontinuities, blended with alpha = lerp(0.05, 1, sqrt(max(8 - n, 0) / 8)).
//  MODE_FILTER    three edge-avoiding a-trous passes (3 x 3, steps 1, 2, 4) weighted by shadow difference
//                 over the pre-blurred standard deviation, depth and normal (power 32). Pass 0's output is
//  MODE_FILTER_FINAL  the next frame's history; the last pass writes pow(mean, max(1.2 - variance, 1)).
// Changes for Godot and Command (measured in Command's docs/RT_1_PLAN.md, section 21):
//  - Reprojection from the camera (no motion-vector buffer at this point of the frame): the receiver's
//    previous view position from the depth and both cameras. Shadows moving over still ground are found
//    by the clamp, as in AMD's; moving receivers (units) fail the depth test and restart.
//  - Reverse-Z depth; sky is depth 0.
//  - The filter's depth term uses the distance from the centre's tangent plane relative to its depth
//    (AMD's uses an absolute linear-depth difference in metres; Command's camera is 300 to 2000 elmos up).
//  - The sample count is kept below 1024 (moments are stored as half floats).
//  - Contact shadows: where the ray's hit distance makes a penumbra under a pixel (units' shadows from the
//    strategy camera), there is no noise to remove, and AMD's clamp to the neighbourhood's mean would fade
//    those few-pixel shadows while they move: the current ray is trusted there (alpha 1, variance 0).
//  - No wave intrinsics: group-wide votes use shared memory (AMD's own fallback for non-64-lane waves).

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

#define TILE_META_DATA_CLEAR_MASK 1u
#define TILE_META_DATA_LIGHT_MASK 2u

#if defined(MODE_PREPARE)
layout(set = 0, binding = 0) uniform sampler2D traced; // Visibility, hit distance (the trace pass's output).
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(r32f, set = 0, binding = 2) uniform restrict writeonly image2D out_linear_depth;
layout(rgba8_snorm, set = 0, binding = 3) uniform restrict writeonly image2D out_normal;
layout(r32ui, set = 0, binding = 4) uniform restrict writeonly uimage2D out_mask;
#define DATA_BINDING 5
#elif defined(MODE_CLASSIFY)
layout(r32ui, set = 0, binding = 0) uniform restrict readonly uimage2D mask;
layout(set = 0, binding = 1) uniform sampler2D linear_depth;
layout(set = 0, binding = 2) uniform sampler2D normals;
layout(set = 0, binding = 3) uniform sampler2D prev_linear_depth;
layout(set = 0, binding = 4) uniform sampler2D prev_history; // Linear filtering.
layout(set = 0, binding = 5) uniform sampler2D prev_moments;
layout(rg16f, set = 0, binding = 6) uniform restrict writeonly image2D out_reprojection;
layout(rgba16f, set = 0, binding = 7) uniform restrict writeonly image2D out_moments;
layout(r32ui, set = 0, binding = 8) uniform restrict writeonly uimage2D out_tile_meta;
layout(set = 0, binding = 10) uniform sampler2D traced; // Visibility, hit distance.
#define DATA_BINDING 9
#else // MODE_FILTER, MODE_FILTER_FINAL
layout(set = 0, binding = 0) uniform sampler2D filter_input; // Shadow, variance.
layout(set = 0, binding = 1) uniform sampler2D linear_depth;
layout(set = 0, binding = 2) uniform sampler2D normals;
layout(r32ui, set = 0, binding = 3) uniform restrict readonly uimage2D tile_meta;
#if defined(MODE_FILTER_FINAL)
layout(r8, set = 0, binding = 4) uniform restrict writeonly image2D out_shadow;
layout(set = 0, binding = 6) uniform sampler2D traced; // Visibility; a lit ray's second channel: the clouds' light.
#else
layout(rg16f, set = 0, binding = 4) uniform restrict writeonly image2D out_filtered;
#endif
#define DATA_BINDING 5
#endif

layout(set = 0, binding = DATA_BINDING, std140) uniform Data {
	vec4 proj; // This frame: 1/P00, 1/P11, P20, P21 (corrected); view.xy = z_lin * (ndc.xy + proj.zw) * proj.xy.
	vec4 prev_proj; // The last frame's, the same way.
	vec4 reproj_row0; // This frame's view to the last frame's view (rows of an affine transform).
	vec4 reproj_row1;
	vec4 reproj_row2;
	vec4 depth; // z_lin = x / (depth + y); z: 1 on the first frame (no history); w: depth similarity (relative).
	vec4 size; // Width, height, 1 / width, 1 / height.
	vec4 sun; // x: tan of the sun's half angle (0: hard shadows); y: penumbra in pixels below which the ray is trusted.
}
data;

layout(push_constant, std430) uniform Params {
	int pass_index; // Filter: 0, 1, 2.
	int step_size; // Filter: 1, 2, 4.
	int pad0;
	int pad1;
}
params;

ivec2 image_size() {
	return ivec2(data.size.xy);
}

vec3 view_position(vec2 p_pixel, float p_z_lin) {
	vec2 ndc = (p_pixel + 0.5) * data.size.zw * 2.0 - 1.0;
	return vec3((ndc + data.proj.zw) * data.proj.xy * p_z_lin, -p_z_lin);
}

#if defined(MODE_PREPARE)

shared uint s_mask[2];

float linearize(float p_depth) {
	return data.depth.x / (p_depth + data.depth.y);
}

vec3 view_position_at(ivec2 p_pixel) {
	ivec2 q = clamp(p_pixel, ivec2(0), image_size() - 1);
	return view_position(vec2(q), linearize(texelFetch(depth_buffer, q, 0).r));
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	uint index = gl_LocalInvocationIndex;
	if (index < 2u) {
		s_mask[index] = 0u;
	}
	barrier();

	ivec2 size = image_size();
	bool inside = all(lessThan(pixel, size));
	if (inside) {
		float depth = texelFetch(depth_buffer, pixel, 0).r;
		bool receiver = depth > 0.0; // Reverse-Z: 0 is the sky.
		float z_lin = receiver ? linearize(depth) : 0.0;
		vec3 n_view = vec3(0.0, 0.0, 1.0);
		if (receiver) {
			// The geometric normal from the neighbours that differ least in depth (as the trace pass).
			vec3 vp = view_position(vec2(pixel), z_lin);
			vec3 vx0 = view_position_at(pixel + ivec2(1, 0)) - vp;
			vec3 vx1 = vp - view_position_at(pixel - ivec2(1, 0));
			vec3 vy0 = view_position_at(pixel + ivec2(0, 1)) - vp;
			vec3 vy1 = vp - view_position_at(pixel - ivec2(0, 1));
			vec3 dx = abs(vx0.z) < abs(vx1.z) ? vx0 : vx1;
			vec3 dy = abs(vy0.z) < abs(vy1.z) ? vy0 : vy1;
			n_view = normalize(cross(dy, dx));
			if (dot(n_view, vp) > 0.0) {
				n_view = -n_view;
			}
		}
		imageStore(out_linear_depth, pixel, vec4(z_lin));
		imageStore(out_normal, pixel, vec4(n_view, 0.0));

		bool lit = texelFetch(traced, pixel, 0).r > 0.5;
		if (lit) {
			uvec2 local = gl_LocalInvocationID.xy;
			atomicOr(s_mask[local.y / 4u], 1u << ((local.y % 4u) * 8u + local.x));
		}
	}
	barrier();

	if (index < 2u) {
		ivec2 tile = ivec2(gl_WorkGroupID.x, gl_WorkGroupID.y * 2u + index);
		ivec2 tiles = ivec2((size.x + 7) / 8, (size.y + 3) / 4);
		if (all(lessThan(tile, tiles))) {
			imageStore(out_mask, tile, uvec4(s_mask[index]));
		}
	}
}

#elif defined(MODE_CLASSIFY)

shared float s_rows[8][24]; // [x][y]: the horizontal kernel's sum for 24 rows round the group.
shared uint s_or;
shared uint s_and;
shared uint s_receivers;

const int KERNEL_RADIUS = 8;

// exp(-3 i^2 / (R + 1)^2) for i = 0..8, normalised over -R..R (R = 8).
const float KERNEL_WEIGHTS[9] = { 0.110829288, 0.106799584, 0.095568467, 0.079412655, 0.061276627, 0.043906622, 0.029214283, 0.018050552, 0.010356566 };

float kernel_weight(int p_i) {
	return KERNEL_WEIGHTS[p_i];
}

ivec2 mask_tiles() {
	ivec2 size = image_size();
	return ivec2((size.x + 7) / 8, (size.y + 3) / 4);
}

uint load_mask(ivec2 p_tile) {
	ivec2 tiles = mask_tiles();
	if (any(lessThan(p_tile, ivec2(0))) || any(greaterThanEqual(p_tile, tiles))) {
		return 0u;
	}
	return imageLoad(mask, p_tile).r;
}

bool lit_at(ivec2 p_pixel) {
	uint m = load_mask(ivec2(p_pixel.x / 8, p_pixel.y / 4));
	return ((m >> uint((p_pixel.y % 4) * 8 + (p_pixel.x % 8))) & 1u) != 0u;
}

// The horizontal 17-tap sum of row y at column x (the group's columns share one mask tile).
float horizontal_sum(int p_x, int p_y) {
	if (p_y < 0 || p_y >= image_size().y) {
		return 0.0;
	}
	int tile_x = p_x / 8;
	int tile_y = p_y / 4;
	uint shift = uint((p_y % 4) * 8);
	uint left = (load_mask(ivec2(tile_x - 1, tile_y)) >> shift) & 0xFFu;
	uint center = (load_mask(ivec2(tile_x, tile_y)) >> shift) & 0xFFu;
	uint right = (load_mask(ivec2(tile_x + 1, tile_y)) >> shift) & 0xFFu;
	uint packed = (left | (center << 8u) | (right << 16u)) >> uint(p_x % 8);
	float sum = 0.0;
	for (int i = 0; i <= 16; i++) {
		if (((packed >> uint(i)) & 1u) != 0u) {
			sum += kernel_weight(abs(i - 8));
		}
	}
	return sum;
}

void clear_targets(ivec2 p_pixel, float p_value, bool p_receiver) {
	imageStore(out_reprojection, p_pixel, vec4(p_value, 0.0, 0.0, 0.0));
	imageStore(out_moments, p_pixel, vec4(p_value, 0.0, p_receiver ? 1.0 : 0.0, 0.0));
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 local = ivec2(gl_LocalInvocationID.xy);
	ivec2 group = ivec2(gl_WorkGroupID.xy);
	uint index = gl_LocalInvocationIndex;
	ivec2 size = image_size();
	bool inside = all(lessThan(pixel, size));

	if (index == 0u) {
		s_or = 0u;
		s_and = 0xFFFFFFFFu;
		s_receivers = 0u;
	}
	barrier();

	// The 24 x 24 neighbourhood of mask tiles: x -1..1, y -2..3 round the group's two tiles (clamped).
	if (index < 18u) {
		ivec2 tile = ivec2(group.x - 1 + int(index % 3u), group.y * 2 - 2 + int(index / 3u));
		uint m = imageLoad(mask, clamp(tile, ivec2(0), mask_tiles() - 1)).r;
		atomicOr(s_or, m);
		atomicAnd(s_and, m);
	}
	float z_lin = inside ? texelFetch(linear_depth, pixel, 0).r : 0.0;
	bool receiver = z_lin > 0.0;
	if (receiver) {
		atomicOr(s_receivers, 1u);
	}
	barrier();

	bool all_in_light = s_and == 0xFFFFFFFFu;
	bool all_in_shadow = s_or == 0u;
	if (s_receivers == 0u || all_in_light || all_in_shadow) {
		// (Sky is lit: the scene shader's bilinear read at the horizon then does not darken the ground.)
		bool light = s_receivers == 0u || all_in_light;
		if (inside) {
			clear_targets(pixel, light ? 1.0 : 0.0, receiver);
		}
		if (index == 0u) {
			imageStore(out_tile_meta, group, uvec4(TILE_META_DATA_CLEAR_MASK | (light ? TILE_META_DATA_LIGHT_MASK : 0u)));
		}
		return;
	}
	if (index == 0u) {
		imageStore(out_tile_meta, group, uvec4(0u));
	}

	// Spatial mean and variance of the binary mask: 17 x 17 separable Gaussian.
	int base_y = group.y * 8 - 8;
	s_rows[local.x][local.y] = horizontal_sum(pixel.x, base_y + local.y);
	s_rows[local.x][local.y + 8] = horizontal_sum(pixel.x, base_y + local.y + 8);
	s_rows[local.x][local.y + 16] = horizontal_sum(pixel.x, base_y + local.y + 16);
	barrier();
	if (!inside) {
		return;
	}
	float mean = 0.0;
	for (int i = -KERNEL_RADIUS; i <= KERNEL_RADIUS; i++) {
		mean += kernel_weight(abs(i)) * s_rows[local.x][local.y + 8 + i];
	}
	float variance_spatial = max(mean - mean * mean, 0.0);
	float std_dev = sqrt(variance_spatial);

	if (!receiver) {
		clear_targets(pixel, 1.0, false);
		return;
	}

	float shadow = lit_at(pixel) ? 1.0 : 0.0;

	// Reprojection by the cameras, and disocclusion by the last frame's linear depth.
	vec3 vp = view_position(vec2(pixel), z_lin);
	vec4 v4 = vec4(vp, 1.0);
	vec3 pv = vec3(dot(data.reproj_row0, v4), dot(data.reproj_row1, v4), dot(data.reproj_row2, v4));
	float prev_z = -pv.z;
	vec2 prev_uv = vec2(-1.0);
	if (prev_z > 0.0) {
		vec2 ndc = pv.xy / (prev_z * data.prev_proj.xy) - data.prev_proj.zw;
		prev_uv = ndc * 0.5 + 0.5;
	}
	bool first_frame = data.depth.z > 0.5;
	bool on_screen = all(greaterThan(prev_uv, vec2(0.0))) && all(lessThan(prev_uv, vec2(1.0)));
	bool disoccluded = true;
	ivec2 history_pixel = ivec2(prev_uv * data.size.xy);
	if (on_screen && !first_frame) {
		vec3 n = texelFetch(normals, pixel, 0).xyz;
		vec3 v = normalize(-vp);
		float z_alignment = pow(1.0 - clamp(dot(v, n), 0.0, 1.0), 8.0);
		float prev_linear = texelFetch(prev_linear_depth, history_pixel, 0).r;
		float difference = abs(prev_linear - prev_z) / prev_z;
		float tolerance = mix(1e-2, 1e-1, z_alignment);
		disoccluded = prev_linear <= 0.0 || difference >= tolerance;
	}

	vec3 previous_moments = disoccluded ? vec3(0.0) : texelFetch(prev_moments, history_pixel, 0).xyz;
	float old_m = previous_moments.x;
	float old_s = previous_moments.y;
	float count = min(previous_moments.z + 1.0, 1023.0);
	float new_m = old_m + (shadow - old_m) / count;
	float new_s = old_s + (shadow - old_m) * (shadow - new_m);
	float variance = count > 1.0 ? new_s / (count - 1.0) : 1.0;

	float prev_shadow = (!first_frame && on_screen) ? textureLod(prev_history, prev_uv, 0.0).r : shadow;
	float shadow_clamped = clamp(prev_shadow, mean - 0.5 * std_dev, mean + 0.5 * std_dev);

	// Temporal discontinuity: the history far outside the neighbourhood counts for less.
	float discontinuity = (prev_shadow - mean) / max(0.5 * std_dev, 0.001);
	count *= exp(-discontinuity * discontinuity / 20.0);

	// Few samples yet: trust the spatial variance, boosted.
	if (count < 16.0) {
		float boost = max(16.0 - count, 1.0);
		variance = max(variance, variance_spatial) * boost;
	}

	float history_weight = sqrt(max(8.0 - count, 0.0) / 8.0);
	float alpha = mix(0.05, 1.0, history_weight);

	// A shadowing ray whose penumbra here is under data.sun.y pixels: trusted as it is (see the top).
	if (shadow == 0.0 && data.sun.y > 0.0) {
		float hit = texelFetch(traced, pixel, 0).g;
		float footprint = z_lin * abs(data.proj.y) * 2.0 * data.size.w;
		float penumbra_px = hit * data.sun.x * 2.0 / max(footprint, 1e-6);
		float trust = clamp(data.sun.y + 0.5 - penumbra_px, 0.0, 1.0);
		alpha = max(alpha, trust);
		variance *= 1.0 - trust;
	}
	shadow_clamped = mix(shadow_clamped, shadow, alpha);

	imageStore(out_reprojection, pixel, vec4(shadow_clamped, variance, 0.0, 0.0));
	imageStore(out_moments, pixel, vec4(new_m, new_s, count, 0.0));
}

#else // MODE_FILTER, MODE_FILTER_FINAL

shared vec2 s_input[16][16];
shared vec4 s_point[16][16]; // View position, x y z; w: 1 for a receiver.
shared vec3 s_normal[16][16];

void load_shared(ivec2 p_shared, ivec2 p_pixel) {
	ivec2 q = clamp(p_pixel, ivec2(0), image_size() - 1);
	float z_lin = texelFetch(linear_depth, q, 0).r;
	s_input[p_shared.x][p_shared.y] = texelFetch(filter_input, q, 0).rg;
	s_point[p_shared.x][p_shared.y] = vec4(view_position(vec2(q), z_lin), z_lin > 0.0 ? 1.0 : 0.0);
	s_normal[p_shared.x][p_shared.y] = texelFetch(normals, q, 0).xyz;
}

#if defined(MODE_FILTER_FINAL)
// Cloud shadows (R-0434): the light the clouds let through, from this pixel's ray if it was lit, else from
// lit rays two pixels away (the clouds are smooth), else none.
float cloud_light(ivec2 p_pixel) {
	ivec2 last = image_size() - 1;
	vec2 t = texelFetch(traced, clamp(p_pixel, ivec2(0), last), 0).rg;
	if (t.x > 0.5) {
		return t.y;
	}
	float sum = 0.0;
	float count = 0.0;
	const ivec2 offsets[4] = { ivec2(2, 0), ivec2(-2, 0), ivec2(0, 2), ivec2(0, -2) };
	for (int i = 0; i < 4; i++) {
		vec2 n = texelFetch(traced, clamp(p_pixel + offsets[i], ivec2(0), last), 0).rg;
		if (n.x > 0.5) {
			sum += n.y;
			count += 1.0;
		}
	}
	return count > 0.0 ? sum / count : 1.0;
}
#endif

void store(ivec2 p_pixel, vec2 p_result) {
#if defined(MODE_FILTER_FINAL)
	// AMD's remap: low variance keeps the mean; high variance darkens the penumbra a little.
	float remap = max(1.2 - p_result.y, 1.0);
	float shadow = pow(abs(p_result.x), remap);
	imageStore(out_shadow, p_pixel, vec4(shadow > 0.0 ? shadow * cloud_light(p_pixel) : 0.0));
#else
	imageStore(out_filtered, p_pixel, vec4(p_result, 0.0, 0.0));
#endif
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 local = ivec2(gl_LocalInvocationID.xy);
	ivec2 group = ivec2(gl_WorkGroupID.xy);
	ivec2 size = image_size();

	uint meta = imageLoad(tile_meta, group).r;
	if ((meta & TILE_META_DATA_CLEAR_MASK) != 0u) {
		// Cleared by the classification: its value is already in pass 1's target (the reprojection).
		if (params.pass_index != 1 && all(lessThan(pixel, size))) {
			store(pixel, vec2((meta & TILE_META_DATA_LIGHT_MASK) != 0u ? 1.0 : 0.0, 0.0));
		}
		return;
	}

	// The group's 8 x 8 and an apron of 4 (enough for steps up to 4).
	ivec2 origin = group * 8 - 4;
	load_shared(local, origin + local);
	load_shared(local + ivec2(8, 0), origin + local + ivec2(8, 0));
	load_shared(local + ivec2(0, 8), origin + local + ivec2(0, 8));
	load_shared(local + ivec2(8, 8), origin + local + ivec2(8, 8));
	barrier();

	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	ivec2 c = local + 4;
	vec2 center = s_input[c.x][c.y];
	vec4 point_c = s_point[c.x][c.y];
	if (point_c.w == 0.0) {
		store(pixel, center);
		return;
	}
	vec3 normal_c = s_normal[c.x][c.y];

	// The variance, pre-blurred 3 x 3 (1/4, 1/8, 1/16).
	const float kernel_v[2][2] = { { 1.0 / 4.0, 1.0 / 8.0 }, { 1.0 / 8.0, 1.0 / 16.0 } };
	float variance = 0.0;
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			variance += kernel_v[abs(x)][abs(y)] * s_input[c.x + x][c.y + y].y;
		}
	}
	float std_dev = sqrt(max(variance + 1e-9, 0.0));

	const float kernel[3] = { 1.0, 2.0 / 3.0, 1.0 / 6.0 };
	float depth_sigma = max(data.depth.w * point_c.w * -point_c.z, 1e-4);
	float weight_sum = 1.0;
	vec2 shadow_sum = center;
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			if (x == 0 && y == 0) {
				continue;
			}
			ivec2 s = c + ivec2(x, y) * params.step_size;
			vec4 point_n = s_point[s.x][s.y];
			if (point_n.w == 0.0) {
				continue; // Sky.
			}
			vec2 input_n = s_input[s.x][s.y];
			float w = kernel[abs(x)] * kernel[abs(y)];
			w *= exp(-abs(center.x - input_n.x) / std_dev);
			w *= exp(-abs(dot(normal_c, point_n.xyz - point_c.xyz)) / depth_sigma);
			w *= pow(clamp(dot(normal_c, s_normal[s.x][s.y]), 0.0, 1.0), 32.0);
			shadow_sum += vec2(w, w * w) * input_n;
			weight_sum += w;
		}
	}
	store(pixel, vec2(shadow_sum.x / weight_sum, shadow_sum.y / (weight_sum * weight_sum)));
}

#endif
