#[compute]

#version 460

#VERSION_DEFINES

// Ray-traced ambient occlusion for Forward+, in place of SSAO, against the sun shadow's TLAS.
// MODE_TRACE: at half resolution, N cosine-weighted rays per pixel no longer than the AO radius;
// writes the occlusion and the linear depth. MODE_TEMPORAL (R-0434): with fewer rays, they turn each
// frame and last frame's result is reprojected onto this frame's (a depth test drops what was not there),
// so N rays a frame add up to many. MODE_FILTER: a depth-aware blur that upsamples it into the
// full-resolution AO texture the scene shader reads (SSAO's).

#ifdef MODE_TRACE
#extension GL_EXT_ray_query : require
#endif

// RT-FAST: these rays are opaque-only, so Metal traces them with intersector (SPIRV-Cross lowers a
// query whose flags are a constant with Opaque set). RT_QUERY_LOOP adds a zero the compiler cannot
// fold (the dispatch is one group deep), which keeps intersection_query: the in-run A/B and fallback.
#ifdef RT_QUERY_LOOP
#define RT_OPAQUE_FLAGS(m_flags) ((m_flags) | (gl_NumWorkGroups.z - 1u))
#else
#define RT_OPAQUE_FLAGS(m_flags) (m_flags)
#endif

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

#ifdef MODE_TRACE
layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(rg16f, set = 0, binding = 2) uniform restrict writeonly image2D traced; // Occlusion, linear depth.
#elif defined(MODE_TEMPORAL)
layout(set = 0, binding = 0) uniform sampler2D traced; // This frame's.
layout(set = 0, binding = 1) uniform sampler2D history; // Last frame's: occlusion, linear depth, frames.
layout(rgba16f, set = 0, binding = 2) uniform restrict writeonly image2D history_out;
#else
layout(set = 0, binding = 0) uniform sampler2D traced;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(r8, set = 0, binding = 2) uniform restrict writeonly image2D output_ao;
#endif

#ifdef MODE_TEMPORAL
layout(push_constant, std430) uniform Params {
	mat4 reproject; // This frame's view to last frame's clip (corrected).
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); z = most frames accumulated; w = 1 when last frame's is valid.
	vec4 shape; // zw = full-resolution size.
}
params;
#else
layout(push_constant, std430) uniform Params {
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); z = radius; w = frame index.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 shape; // x = intensity, y = power, zw = full-resolution size.
	vec4 rays; // x = rays per pixel (1 to 8).
}
params;
#endif

#ifndef MODE_TEMPORAL
float linear_depth(ivec2 p_pixel) {
	return params.depth_ab.x / (texelFetch(depth_buffer, p_pixel, 0).r + params.depth_ab.y);
}
#endif

#ifdef MODE_TRACE

vec3 view_position(ivec2 p_pixel, vec2 p_size) {
	vec2 ndc = (vec2(p_pixel) + 0.5) / p_size * 2.0 - 1.0;
	float z_lin = linear_depth(p_pixel);
	return vec3((ndc + params.proj.zw) * params.proj.xy * z_lin, -z_lin);
}

vec3 to_world(vec3 p_view, float p_w) {
	vec4 v = vec4(p_view, p_w);
	return vec3(dot(params.cam_row0, v), dot(params.cam_row1, v), dot(params.cam_row2, v));
}

void main() {
	ivec2 half_pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 half_size = imageSize(traced);
	if (any(greaterThanEqual(half_pixel, half_size))) {
		return;
	}
	ivec2 size = ivec2(params.shape.zw);
	ivec2 pixel = min(half_pixel * 2, size - 1);
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	if (depth <= 0.0) {
		imageStore(traced, half_pixel, vec4(0.0, 1e6, 0.0, 0.0));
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
	vec3 n_view = normalize(cross(dy, dx));
	if (dot(n_view, vp) > 0.0) {
		n_view = -n_view;
	}
	vec3 wp = to_world(vp, 1.0);
	vec3 wn = normalize(to_world(n_view, 0.0));

	float radius = params.depth_ab.z;
	// The position comes from the depth buffer: start a few of its footprints off the surface.
	float footprint = length(vp) * abs(params.proj.y) * 2.0 / fsize.y;
	vec3 origin = wp + wn * (footprint * 3.0 + radius * 0.01);
	vec3 bx = normalize(abs(wn.y) < 0.99 ? cross(wn, vec3(0.0, 1.0, 0.0)) : cross(wn, vec3(1.0, 0.0, 0.0)));
	vec3 by = cross(wn, bx);

	float frame = params.depth_ab.w;
	float n0 = fract(52.9829189 * fract(dot(vec2(half_pixel) + frame * 5.588238, vec2(0.06711056, 0.00583715))));
	float occlusion = 0.0;
	const int rays = clamp(int(params.rays.x), 1, 8);
	const float stratum = 1.0 / float(rays);
	for (int i = 0; i < rays; i++) {
		// Strata of the hemisphere, turned per pixel and (with the temporal pass) per frame.
		float u0 = fract(n0 + float(i) * stratum);
		float u1 = fract(n0 * 1.61803398875 + float(i) * 0.38196601125 + frame * 0.7548776662);
		float r = sqrt(u0);
		float a = u1 * 6.28318530718;
		vec3 dir = normalize(bx * (r * cos(a)) + by * (r * sin(a)) + wn * sqrt(max(0.0, 1.0 - u0)));
		rayQueryEXT rq;
		rayQueryInitializeEXT(rq, tlas, RT_OPAQUE_FLAGS(gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT), 0x09, // Visible casters, alpha-cut ones as solid (RTSunShadow::MASK_*)
				 origin, 0.0, dir, radius);
		while (rayQueryProceedEXT(rq)) {
		}
		if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
			float t = rayQueryGetIntersectionTEXT(rq, true) / radius;
			occlusion += 1.0 - t * t;
		}
	}
	imageStore(traced, half_pixel, vec4(occlusion * stratum, -vp.z, 0.0, 0.0));
}

#elif defined(MODE_TEMPORAL)

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 half_size = textureSize(traced, 0);
	if (any(greaterThanEqual(pixel, half_size))) {
		return;
	}
	vec2 t = texelFetch(traced, pixel, 0).rg;
	if (t.y >= 1e5) {
		imageStore(history_out, pixel, vec4(0.0, t.y, 0.0, 0.0));
		return;
	}
	// This frame's 3x3 range at the same depth (what the history may still be, with some slack).
	float lo = t.x;
	float hi = t.x;
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			vec2 q = texelFetch(traced, clamp(pixel + ivec2(x, y), ivec2(0), half_size - 1), 0).rg;
			if (abs(q.y - t.y) < t.y * 0.04 + 0.5) {
				lo = min(lo, q.x);
				hi = max(hi, q.x);
			}
		}
	}
	float result = t.x;
	float frames = 1.0;
	if (params.depth_ab.w > 0.5) {
		ivec2 size = ivec2(params.shape.zw);
		vec2 ndc = (vec2(pixel * 2) + 0.5) / vec2(size) * 2.0 - 1.0;
		vec3 vp = vec3((ndc + params.proj.zw) * params.proj.xy * t.y, -t.y);
		vec4 last = params.reproject * vec4(vp, 1.0);
		if (last.w > 0.0) {
			vec2 uv = last.xy / last.w * 0.5 + 0.5;
			if (all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)))) {
				vec3 h = texture(history, uv).rgb;
				if (abs(h.y - last.w) < last.w * 0.03 + 0.5) {
					float slack = (hi - lo) * 0.5 + 0.05;
					float hx = clamp(h.x, lo - slack, hi + slack);
					frames = min(h.z + 1.0, params.depth_ab.z);
					result = mix(hx, t.x, 1.0 / frames);
				}
			}
		}
	}
	imageStore(history_out, pixel, vec4(result, t.y, frames, 0.0));
}

#else

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = ivec2(params.shape.zw);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	if (texelFetch(depth_buffer, pixel, 0).r <= 0.0) {
		imageStore(output_ao, pixel, vec4(1.0));
		return;
	}
	float zc = linear_depth(pixel);
	ivec2 half_size = textureSize(traced, 0);
	ivec2 center = pixel / 2;
	float sum = 0.0;
	float weight = 0.0;
	for (int y = -2; y <= 2; y++) {
		for (int x = -2; x <= 2; x++) {
			ivec2 q = center + ivec2(x, y);
			if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, half_size))) {
				continue;
			}
			vec2 t = texelFetch(traced, q, 0).rg;
			float w = exp(-float(x * x + y * y) * 0.18) * max(0.0, 1.0 - abs(t.y - zc) / (zc * 0.03 + 0.05));
			sum += t.x * w;
			weight += w;
		}
	}
	float occlusion = weight > 0.0 ? sum / weight : 0.0;
	float ao = pow(clamp(1.0 - occlusion * params.shape.x * 0.5, 0.0, 1.0), params.shape.y);
	imageStore(output_ao, pixel, vec4(ao));
}

#endif
