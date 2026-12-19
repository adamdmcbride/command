#[compute]

#version 450

#VERSION_DEFINES

// PASS: sun shadow over frames. Stands alone: RTSunShadow::accumulate().
// In: a full-size R8 visibility (RTSunShadow::trace's, or any other), depth, this and the last frame's camera, its own
// last history (RG16F: visibility, linear depth). Out: full-size R8 visibility, the new history. Rays: none (the trace
// before it: one a pixel). Denoiser: this is it, in place of RTShadowDenoiser; never both.

// Ray-traced sun shadow, third pass (ray_traced_temporal): the filtered visibility kept from frame to frame, so one
// ray a pixel toward the sun's disc reads as a smooth penumbra. The pixel is put back where the last frame's camera
// saw it; the kept value counts only where the same surface was there (the depth it remembers, within 2%), and is
// clamped to what this frame sees around the pixel, so a moving caster or surface leaves no trail.

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D filtered; // This frame's visibility.
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(set = 0, binding = 2) uniform sampler2D history; // Last frame's: visibility, linear depth.
layout(rg16f, set = 0, binding = 3) uniform restrict writeonly image2D output_history;
layout(r8, set = 0, binding = 4) uniform restrict writeonly image2D output_shadow;

layout(push_constant, std430) uniform Params {
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 prev_proj;
	vec4 reproject_row0; // This frame's camera space to the last frame's, rows; origin in w.
	vec4 reproject_row1;
	vec4 reproject_row2;
	vec4 depth_blend; // z_lin = x / (depth + y); z = this frame's share; w = 1 if the history holds the last frame.
}
params;

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(output_shadow);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	if (depth <= 0.0) {
		imageStore(output_history, pixel, vec4(1.0, 0.0, 0.0, 0.0)); // (depth 0: no surface to keep)
		imageStore(output_shadow, pixel, vec4(1.0));
		return;
	}
	float z = params.depth_blend.x / (depth + params.depth_blend.y);
	float now = texelFetch(filtered, pixel, 0).r;
	float result = now;
	vec2 ndc = (vec2(pixel) + 0.5) / vec2(size) * 2.0 - 1.0;
	vec4 vp = vec4((ndc + params.proj.zw) * params.proj.xy * z, -z, 1.0);
	vec3 pp = vec3(dot(params.reproject_row0, vp), dot(params.reproject_row1, vp), dot(params.reproject_row2, vp));
	float pz = -pp.z;
	if (params.depth_blend.w > 0.5 && pz > 0.0) {
		vec2 prev_ndc = pp.xy / (params.prev_proj.xy * pz) - params.prev_proj.zw;
		vec2 at = (prev_ndc * 0.5 + 0.5) * vec2(size) - 0.5;
		// Bilinear, each of the four counted only where it remembers this surface.
		ivec2 base = ivec2(floor(at));
		vec2 f = at - vec2(base);
		float sum = 0.0;
		float weight = 0.0;
		for (int i = 0; i < 4; i++) {
			ivec2 o = ivec2(i & 1, i >> 1);
			ivec2 q = base + o;
			if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, size))) {
				continue;
			}
			vec2 h = texelFetch(history, q, 0).rg;
			if (h.y <= 0.0 || abs(h.y - pz) > pz * 0.02) {
				continue;
			}
			vec2 wf = mix(1.0 - f, f, vec2(o));
			sum += h.x * wf.x * wf.y;
			weight += wf.x * wf.y;
		}
		if (weight > 0.01) {
			float lo = now;
			float hi = now;
			for (int y = -2; y <= 2; y++) {
				for (int x = -2; x <= 2; x++) {
					float n = texelFetch(filtered, clamp(pixel + ivec2(x, y), ivec2(0), size - 1), 0).r;
					lo = min(lo, n);
					hi = max(hi, n);
				}
			}
			result = mix(clamp(sum / weight, lo, hi), now, params.depth_blend.z);
		}
	}
	imageStore(output_history, pixel, vec4(result, z, 0.0, 0.0));
	imageStore(output_shadow, pixel, vec4(result));
}
