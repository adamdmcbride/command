#[compute]

#version 460

#VERSION_DEFINES

// Ray-traced sun shadow: one shadow ray per pixel from the depth pre-pass toward the
// directional light, against a TLAS of the light's shadow casters. Writes visibility
// (1 lit, 0 shadowed) that the Forward+ scene shader uses instead of the shadow cascades.
// RT_HEATMAP (debug): counts every triangle the ray passes through, to its full length, and writes
// count / 255 for the scene shader to paint (rendering/raytracing/debug_traversal_heatmap).

#extension GL_EXT_ray_query : require
#extension GL_EXT_nonuniform_qualifier : enable

// RT-FAST: these rays are opaque-only, so Metal traces them with intersector (SPIRV-Cross lowers a
// query whose flags are a constant with Opaque set). RT_QUERY_LOOP adds a zero the compiler cannot
// fold (the dispatch is one group deep), which keeps intersection_query: the in-run A/B and fallback.
#ifdef RT_QUERY_LOOP
#define RT_OPAQUE_FLAGS(m_flags) ((m_flags) | (gl_NumWorkGroups.z - 1u))
#else
#define RT_OPAQUE_FLAGS(m_flags) (m_flags)
#endif

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
#ifdef RT_HEATMAP
layout(r8, set = 0, binding = 2) uniform restrict writeonly image2D output_shadow; // Triangles crossed / 255.
#else
layout(rg16f, set = 0, binding = 2) uniform restrict writeonly image2D output_shadow; // Visibility, hit distance.
#endif

// RT-FAST alpha cut: casters whose material cuts out (leaves) are traced in a second query, only for rays the
// opaque casters did not stop: a candidate is kept where the cut-out texture's alpha reaches the threshold.
// Each alpha-cut surface's UVs (float2 per vertex) and indices (uint per index) sit in `alpha_geometry`;
// an instance's custom index names its record (bits 0-11: the record plus one; GODOT-28).
#define ALPHA_BINDING 3
#include "rt_alpha_cut_inc.glsl"
// Cloud shadows (R-0434): the clouds' cover over the ground (red), as seen along the light from height 0.
layout(set = 0, binding = 7) uniform sampler2D cloud_cover;

layout(push_constant, std430) uniform Params {
	vec4 proj; // Perspective (corrected): 1/P00, 1/P11, P20, P21; view.xy = z_lin * (ndc.xy + proj.zw) * proj.xy.
	vec4 depth_sun; // z_lin = x / (depth + y); z = tan of the sun's half angle; w = frame index.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 light_dir_bias; // World direction toward the light in xyz, normal offset in w (negative: the old start, for comparisons).
	vec4 cloud_rect; // The cloud cover's corner (world x, z) and 1 / its size (x, z).
	vec4 cloud_strength; // x: 0 (none) to 1.
}
params;

vec3 view_position(ivec2 p_pixel, vec2 p_size) {
	float depth = texelFetch(depth_buffer, p_pixel, 0).r;
	vec2 ndc = (vec2(p_pixel) + 0.5) / p_size * 2.0 - 1.0;
	float z_lin = params.depth_sun.x / (depth + params.depth_sun.y);
	return vec3((ndc + params.proj.zw) * params.proj.xy * z_lin, -z_lin);
}

vec3 to_world(vec3 p_view, float p_w) {
	vec4 v = vec4(p_view, p_w);
	return vec3(dot(params.cam_row0, v), dot(params.cam_row1, v), dot(params.cam_row2, v));
}

void main() {
#if defined(MODE_CHECKERBOARD)
	// Half the rays: one pixel of each pair a frame, alternating (for the denoiser, which reuses the rest).
	uint turn = uint(params.depth_sun.w);
	ivec2 pixel = ivec2(gl_GlobalInvocationID.x * 2u + ((gl_GlobalInvocationID.y + turn) & 1u), gl_GlobalInvocationID.y);
#elif defined(MODE_QUARTER)
	// A quarter of the rays: one pixel of each 2 x 2 a frame, in turn.
	uint turn = uint(params.depth_sun.w) & 3u;
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy) * 2 + ivec2(turn == 1u || turn == 2u ? 1 : 0, turn == 1u || turn == 3u ? 1 : 0);
#else
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
#endif
	ivec2 size = imageSize(output_shadow);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}

	float depth = texelFetch(depth_buffer, pixel, 0).r;
	if (depth <= 0.0) { // Reverse-Z: nothing drawn here (sky).
#ifdef RT_HEATMAP
		imageStore(output_shadow, pixel, vec4(0.0));
#else
		imageStore(output_shadow, pixel, vec4(1.0, 1.0, 0.0, 0.0)); // Lit, no cloud (see the end).
#endif
		return;
	}

	vec2 fsize = vec2(size);
	vec3 vp = view_position(pixel, fsize);
	// Geometric normal from the neighbours that differ least in depth.
	vec3 vx0 = view_position(pixel + ivec2(1, 0), fsize) - vp;
	vec3 vx1 = vp - view_position(pixel - ivec2(1, 0), fsize);
	vec3 vy0 = view_position(pixel + ivec2(0, 1), fsize) - vp;
	vec3 vy1 = vp - view_position(pixel - ivec2(0, 1), fsize);
	vec3 dx = abs(vx0.z) < abs(vx1.z) ? vx0 : vx1;
	vec3 dy = abs(vy0.z) < abs(vy1.z) ? vy0 : vy1;
	vec3 n_view = normalize(cross(dy, dx));
	if (dot(n_view, vp) > 0.0) {
		n_view = -n_view;
	}

	vec3 wp = to_world(vp, 1.0);
	vec3 wn = normalize(to_world(n_view, 0.0));
	vec3 l = params.light_dir_bias.xyz;

	float visibility = 1.0;
	float hit_distance = 0.0;
	// RT-VOL: depth_sun.w is the frame index (0..63), plus 64 with translucency on
	// (rendering/raytracing/translucency).
	bool translucency = params.depth_sun.w >= 64.0;
	// Facing away from the sun. Without translucency: self-shadowed, no ray needed. With it, a thin surface (a
	// leaf, a card, cloth) lit from behind lets light through: the ray starts on its far side, so where nothing
	// else blocks the sun its back light (a material's BACKLIGHT) shows; a solid's ray starts inside it and finds
	// its own sunlit side, so solids stay dark (and their diffuse light is zero there anyway).
	bool through = dot(wn, l) <= 0.0;
#ifdef RT_HEATMAP
	if (false) {
#else
	if (through && !translucency) {
#endif
		visibility = 0.0; // Facing away from the sun: self-shadowed, no ray needed.
	} else {
		// The position comes from the depth buffer, so its error grows with distance (about a
		// pixel's footprint): the offset does too, or far surfaces shadow themselves.
		float footprint = length(vp) * abs(params.proj.y) * 2.0 / fsize.y;
		vec3 origin;
		float t_min = 0.0;
		if (through) {
			// RT-VOL translucency: two footprints behind the surface, toward the light from there.
			origin = wp - wn * (abs(params.light_dir_bias.w) + footprint * 2.0);
			t_min = footprint;
		} else if (params.light_dir_bias.w < 0.0) {
			// The old start (rendering/raytracing/sun_ray_start_legacy): four footprints off the surface along
			// the normal and again toward the light. Rays then start above low hills and miss their shadows.
			float offset = -params.light_dir_bias.w + footprint * 4.0;
			origin = wp + wn * offset + l * offset;
		} else {
			// RT-FAST: one footprint off the surface along its normal, then the first stretch of the ray is
			// skipped instead of lifting its start toward the light. A ray leaves the surface's plane at
			// dot(n, l) per unit, so the stretch it needs to clear the position's error grows as the sun
			// grazes (bounded: 16 footprints at most). Low hills keep their shadows; flat ground and hulls
			// still clear their own surface.
			origin = wp + wn * (params.light_dir_bias.w + footprint);
			t_min = min(footprint * 2.0 / max(dot(wn, l), 0.05), footprint * 16.0);
		}

		// One ray toward a point of the sun's disc; the point turns per pixel and per frame
		// (interleaved gradient noise), so the filter pass sees a penumbra, not a hard edge.
		vec3 dir = l;
		float tan_half = params.depth_sun.z;
		if (tan_half > 0.0) {
			float frame = mod(params.depth_sun.w, 64.0);
			vec3 bx = normalize(abs(l.x) < 0.9 ? cross(l, vec3(1.0, 0.0, 0.0)) : cross(l, vec3(0.0, 1.0, 0.0)));
			vec3 by = cross(l, bx);
			float n0 = fract(52.9829189 * fract(dot(vec2(pixel) + frame * 5.588238, vec2(0.06711056, 0.00583715))));
			float n1 = fract(n0 * 1.61803398875 + 0.5 + frame * 0.7548776662);
			float r = sqrt(n0) * tan_half;
			float a = n1 * 6.28318530718;
			dir = normalize(l + (bx * cos(a) + by * sin(a)) * r);
		}
		rayQueryEXT rq;
#ifdef RT_HEATMAP
		// Every hit a candidate (NoOpaque) and none committed: the query walks the whole ray. Metal
		// exposes no box-step counter, so this counts triangle intersections, which follow the cost.
		rayQueryInitializeEXT(rq, tlas, gl_RayFlagsNoOpaqueEXT, 0x07, origin, t_min, dir, 100000.0);
		uint crossed = 0u;
		while (rayQueryProceedEXT(rq)) {
			crossed++;
		}
		imageStore(output_shadow, pixel, vec4(float(min(crossed, 255u)) / 255.0));
		return;
#else
		rayQueryInitializeEXT(rq, tlas, RT_OPAQUE_FLAGS(gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT), 0x03, // Opaque casters (RTSunShadow::MASK_*)
				 origin, t_min, dir, 100000.0);
		while (rayQueryProceedEXT(rq)) {
		}
#endif
		if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
			visibility = 0.0;
			hit_distance = rayQueryGetIntersectionTEXT(rq, true);
		} else {
			// Alpha-cut casters (MASK_ALPHA_CASTER): their own query, non-opaque, each candidate tested.
			rayQueryEXT arq;
			rayQueryInitializeEXT(arq, tlas, gl_RayFlagsTerminateOnFirstHitEXT, 0x04, origin, t_min, dir, 100000.0);
			while (rayQueryProceedEXT(arq)) {
				if (rayQueryGetIntersectionTypeEXT(arq, false) == gl_RayQueryCandidateIntersectionTriangleEXT &&
						alpha_solid((uint(rayQueryGetIntersectionInstanceCustomIndexEXT(arq, false)) & 0xFFFu) - 1u, uint(rayQueryGetIntersectionPrimitiveIndexEXT(arq, false)), rayQueryGetIntersectionBarycentricsEXT(arq, false))) {
					rayQueryConfirmIntersectionEXT(arq);
				}
			}
			if (rayQueryGetIntersectionTypeEXT(arq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
				visibility = 0.0;
				hit_distance = rayQueryGetIntersectionTEXT(arq, true);
			}
		}
	}
#ifndef RT_HEATMAP
	// A lit pixel has no hit distance: its second channel carries the light the clouds let through (1: none
	// in the way), for the filter or the denoiser to multiply in after their blur.
	if (visibility > 0.5) {
		hit_distance = 1.0;
		if (params.cloud_strength.x > 0.0 && l.y > 0.02) {
			vec2 ground = wp.xz - l.xz * (wp.y / l.y);
			vec2 uv = (ground - params.cloud_rect.xy) * params.cloud_rect.zw;
			hit_distance = 1.0 - params.cloud_strength.x * textureLod(cloud_cover, uv, 0.0).r;
		}
	}
#endif
	imageStore(output_shadow, pixel, vec4(visibility, hit_distance, 0.0, 0.0));
}
