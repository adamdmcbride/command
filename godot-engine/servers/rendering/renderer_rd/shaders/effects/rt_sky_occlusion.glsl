#[compute]

#version 460

#VERSION_DEFINES

// PASS: traced sky occlusion (R-0478 #5). Stands alone: RTSkyOcclusion::process().
// In: depth, this and the last frame's camera, a TLAS (the sun shadow's), its own history (RGBA16F: share, linear
// depth, frames kept). Out: full-size R8, the share of the sky's light that reaches each pixel; the new history.
// Rays: `rays` (2) a half-size pixel, so half a ray a pixel at 2. Denoiser: its own (below); no other after it.
// Not screen space: what hides the sky may be out of the picture, and as far off as the rays go.
//
// Learned from Microsoft's D3D12 real-time denoised ambient occlusion sample (DirectX-Graphics-Samples): few cosine rays,
// a history as long as each pixel has earned and clamped to the neighbourhood's mean and deviation, and a wider blur
// where the history is young. Written anew for half-size rays and no motion vectors (the camera's reprojection).

#ifdef MODE_TRACE
#extension GL_EXT_ray_query : require
#endif

// (opaque rays: Metal's intersector; as rt_ao.glsl)
#ifdef RT_QUERY_LOOP
#define RT_OPAQUE_FLAGS(m_flags) ((m_flags) | (gl_NumWorkGroups.z - 1u))
#else
#define RT_OPAQUE_FLAGS(m_flags) (m_flags)
#endif

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

#ifdef MODE_TRACE
layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(rg16f, set = 0, binding = 2) uniform restrict writeonly image2D output_traced; // Share, linear depth.
#endif
#ifdef MODE_ACCUMULATE
layout(set = 0, binding = 0) uniform sampler2D traced;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(set = 0, binding = 2) uniform sampler2D history;
layout(rgba16f, set = 0, binding = 3) uniform restrict writeonly image2D output_history;
#endif
#ifdef MODE_FILTER
layout(set = 0, binding = 0) uniform sampler2D kept;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(r8, set = 0, binding = 2) uniform restrict writeonly image2D output_sky;
#endif

layout(push_constant, std430) uniform Params {
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 prev_proj; // The last frame's (ACCUMULATE).
	vec4 row0; // Camera to world (TRACE); camera to the last frame's camera (ACCUMULATE): rows, origin in w.
	vec4 row1;
	vec4 row2;
	vec4 shape; // xy: z_lin = x / (depth + y). z, w: TRACE distance, frame; ACCUMULATE frames, history valid; FILTER floor.
	ivec4 size_rays; // xy: the depth buffer's size; z: rays; w: TRACE light off the ground, of 255.
}
params;

vec3 view_position(ivec2 p_pixel) {
	vec2 ndc = (vec2(p_pixel) + 0.5) / vec2(params.size_rays.xy) * 2.0 - 1.0;
	float z = params.shape.x / (texelFetch(depth_buffer, p_pixel, 0).r + params.shape.y);
	return vec3((ndc + params.proj.zw) * params.proj.xy * z, -z);
}

vec3 rotate(vec3 p_v, float p_w) {
	vec4 v = vec4(p_v, p_w);
	return vec3(dot(params.row0, v), dot(params.row1, v), dot(params.row2, v));
}

// The surface's normal from depth, facing the camera.
vec3 view_normal(ivec2 p_pixel, vec3 p_vp) {
	ivec2 hi = params.size_rays.xy - 1;
	vec3 vx0 = view_position(min(p_pixel + ivec2(1, 0), hi)) - p_vp;
	vec3 vx1 = p_vp - view_position(max(p_pixel - ivec2(1, 0), ivec2(0)));
	vec3 vy0 = view_position(min(p_pixel + ivec2(0, 1), hi)) - p_vp;
	vec3 vy1 = p_vp - view_position(max(p_pixel - ivec2(0, 1), ivec2(0)));
	vec3 n = normalize(cross(abs(vy0.z) < abs(vy1.z) ? vy0 : vy1, abs(vx0.z) < abs(vx1.z) ? vx0 : vx1));
	return dot(n, p_vp) > 0.0 ? -n : n;
}

ivec2 full_pixel(ivec2 p_half) {
	return min(p_half * 2, params.size_rays.xy - 1);
}

#ifdef MODE_TRACE

void main() {
	ivec2 half_pixel = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(half_pixel, imageSize(output_traced)))) {
		return;
	}
	ivec2 pixel = full_pixel(half_pixel);
	if (texelFetch(depth_buffer, pixel, 0).r <= 0.0) {
		imageStore(output_traced, half_pixel, vec4(1.0, 0.0, 0.0, 0.0)); // (depth 0: the sky itself)
		return;
	}
	vec3 vp = view_position(pixel);
	vec3 wn = normalize(rotate(view_normal(pixel, vp), 0.0));
	float footprint = length(vp) * abs(params.proj.y) * 2.0 / float(params.size_rays.y);
	vec3 origin = rotate(vp, 1.0) + wn * (footprint * 1.5);
	vec3 bx = normalize(abs(wn.y) < 0.99 ? cross(wn, vec3(0.0, 1.0, 0.0)) : cross(wn, vec3(1.0, 0.0, 0.0)));
	vec3 by = cross(wn, bx);
	float n0 = fract(52.9829189 * fract(dot(vec2(half_pixel) + params.shape.w * 5.588238, vec2(0.06711056, 0.00583715))));
	uvec3 h = uvec3(half_pixel, uint(params.shape.w)) * uvec3(1664525u, 22695477u, 1103515245u) + 1013904223u;
	h.x += h.y * h.z;
	h.y += h.z * h.x;
	h.z += h.x * h.y;
	float n1 = float((h.z ^ (h.z >> 16)) & 0xFFFFu) / 65536.0; // (pcg3d, Jarzynski and Olano: no stripes to share with n0)
	int rays = max(params.size_rays.z, 1);
	float ground = float(params.size_rays.w) / 255.0;
	float light = 0.0;
	for (int i = 0; i < rays; i++) {
		float u0 = (float(i) + n0) / float(rays);
		float a = fract(n1 + float(i) * 0.61803398875) * 6.28318530718;
		float r = sqrt(u0);
		vec3 dir = normalize(bx * (r * cos(a)) + by * (r * sin(a)) + wn * sqrt(max(0.0, 1.0 - u0)));
		rayQueryEXT rq;
		rayQueryInitializeEXT(rq, tlas, RT_OPAQUE_FLAGS(gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT), 0x09, // Visible casters, alpha-cut ones as solid (RTSunShadow::MASK_*)
				origin, 0.0, dir, params.shape.z);
		while (rayQueryProceedEXT(rq)) {
		}
		if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
			light += 1.0;
		} else if (dir.y < 0.0) {
			light += ground; // Below the skyline the ground lies, lit: a wall in the open is not half dark.
		}
	}
	imageStore(output_traced, half_pixel, vec4(light / float(rays), -vp.z, 0.0, 0.0));
}

#endif

#ifdef MODE_ACCUMULATE

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(output_history);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	vec2 now = texelFetch(traced, pixel, 0).rg;
	if (now.y <= 0.0) {
		imageStore(output_history, pixel, vec4(1.0, 0.0, 0.0, 0.0));
		return;
	}
	float result = now.x;
	float frames = 1.0;
	vec3 pp = rotate(view_position(full_pixel(pixel)), 1.0);
	float pz = -pp.z;
	if (params.shape.w > 0.5 && pz > 0.0) {
		vec2 prev_ndc = pp.xy / (params.prev_proj.xy * pz) - params.prev_proj.zw;
		vec2 at = ((prev_ndc * 0.5 + 0.5) * vec2(params.size_rays.xy) - 0.5) * 0.5;
		ivec2 base = ivec2(floor(at));
		vec2 f = at - vec2(base);
		vec2 sum = vec2(0.0);
		float weight = 0.0;
		for (int i = 0; i < 4; i++) {
			ivec2 o = ivec2(i & 1, i >> 1);
			ivec2 q = base + o;
			if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, size))) {
				continue;
			}
			vec3 h = texelFetch(history, q, 0).rgb;
			if (h.y <= 0.0 || abs(h.y - pz) > pz * 0.02) {
				continue;
			}
			vec2 wf = mix(1.0 - f, f, vec2(o));
			float w = wf.x * wf.y;
			sum += h.xz * w;
			weight += w;
		}
		if (weight > 0.01) {
			// What the neighbours see now bounds what may be kept: a caster that left leaves no trail.
			float m1 = 0.0;
			float m2 = 0.0;
			float n = 0.0;
			for (int y = -2; y <= 2; y++) {
				for (int x = -2; x <= 2; x++) {
					vec2 t = texelFetch(traced, clamp(pixel + ivec2(x, y), ivec2(0), size - 1), 0).rg;
					if (abs(t.y - now.y) < now.y * 0.02) {
						m1 += t.x;
						m2 += t.x * t.x;
						n += 1.0;
					}
				}
			}
			m1 /= n;
			float slack = sqrt(max(m2 / n - m1 * m1, 0.0)) + 0.05;
			frames = min(sum.y / weight + 1.0, params.shape.z);
			result = mix(clamp(sum.x / weight, m1 - slack, m1 + slack), now.x, 1.0 / frames);
		}
	}
	imageStore(output_history, pixel, vec4(result, now.y, frames, 0.0));
}

#endif

#ifdef MODE_FILTER

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pixel, params.size_rays.xy))) {
		return;
	}
	if (texelFetch(depth_buffer, pixel, 0).r <= 0.0) {
		imageStore(output_sky, pixel, vec4(1.0));
		return;
	}
	// Neighbours count by how near this pixel's plane they lie (a slope seen edge-on keeps its neighbours).
	vec3 vp = view_position(pixel);
	vec3 n = view_normal(pixel, vp);
	float reach = length(vp) * abs(params.proj.y) * 2.0 / float(params.size_rays.y) * 6.0;
	ivec2 half_size = textureSize(kept, 0);
	ivec2 center = min(pixel / 2, half_size - 1);
	int stride = texelFetch(kept, center, 0).b < 4.0 ? 2 : 1;
	float sum = 0.0;
	float weight = 0.0;
	for (int y = -2; y <= 2; y++) {
		for (int x = -2; x <= 2; x++) {
			ivec2 q = center + ivec2(x, y) * stride;
			if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, half_size))) {
				continue;
			}
			vec2 t = texelFetch(kept, q, 0).rg;
			if (t.y <= 0.0) {
				continue;
			}
			float w = exp(-float(x * x + y * y) * 0.18) * max(1.0 - abs(dot(n, view_position(full_pixel(q)) - vp)) / reach, 0.0);
			sum += t.x * w;
			weight += w;
		}
	}
	float share = weight > 1e-4 ? sum / weight : texelFetch(kept, center, 0).r;
	imageStore(output_sky, pixel, vec4(mix(params.shape.z, 1.0, clamp(share, 0.0, 1.0))));
}

#endif
