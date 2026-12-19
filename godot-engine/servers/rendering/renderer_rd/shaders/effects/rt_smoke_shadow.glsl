#[compute]

#version 460

#VERSION_DEFINES

// Command R-0466 #3, #6: the sun's shadow through what light passes: smoke, as it is drawn, and thin or clear
// casters (leaves, banners, stained glass: a material whose parameter rt_transmittance, or BaseMaterial3D's
// backlight, is a colour; rendering/raytracing/thin_transmission). A pass of its own:
// RTSunShadow::smoke_shadow(), which any caller may make between the sun's trace and its filter or denoiser.
//
//   Inputs:   the scene's depth; the smoke's quads (begin_smoke() / add_smoke(): each puff's place, size, turn, sprite
//             cell, colour) and their sheets (a premultiplied texture array); the thin casters (begin_thin() /
//             add_thin()), with the alpha-cut casters' records for those with holes; the camera and the way to the sun;
//             project settings rendering/raytracing/volume_shadows_floor and _scatter.
//   In/out:   the sun's traced visibility and hit distance (RG16F, one texel a pixel: not the denoiser's sparse
//             rays, whose texels are packed). Give it white (1, anything) to have the smoke's shadow alone.
//   Output:   a tint image (RGBA8, the same size): the sun's colour there (white: untouched), its brightest part 1.
//   Rays:     one query a pixel that the sun still reaches, toward the sun, through the smoke's own acceleration
//             structure (up to 1024 quads, and the thin casters) and no solid caster; a quad it crosses costs two
//             texture fetches, a thin caster none (one with holes, one).
//   Denoiser: none needed (no random numbers); it may go through the sun's, with the visibility.
//   Hardware: the caller's choice (Command's foundation/rt_choice_v1.gd); this pass asks nothing but ray queries.
//
// Each puff is a quad facing the sun with its sprite's cover, sampled at mip 2 (a soft shadow, and a cheaper fetch).
// The light through it is tinted by the smoke's colour: T *= (1 - a) + a * colour * scatter, after NVIDIA's
// ray_query_shadow_transmittance in their Godot path-tracing fork (MIT), by chance there, whole here; a floor keeps
// what stands in the smoke readable.

#extension GL_EXT_ray_query : require
#extension GL_EXT_nonuniform_qualifier : enable

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform accelerationStructureEXT smoke_tlas;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(rg16f, set = 0, binding = 2) uniform restrict image2D traced; // Visibility, hit distance (read and written).

struct Quad {
	vec4 cell; // Sheet layer, mix of the two frames, 1 / columns, 1 / rows.
	vec4 frames; // First frame's column and row, second's.
	vec4 tint; // The smoke's colour (the sprite's tint), and its cover's scale.
	vec4 shape; // x: 1 where the cell's edge is rounded off (as the drawn sprite's); yzw unused.
};

layout(set = 0, binding = 3, std430) restrict readonly buffer Quads {
	Quad data[];
}
quads;

layout(set = 0, binding = 4) uniform texture2DArray sheets;
layout(set = 0, binding = 5) uniform sampler sheet_sampler;
layout(rgba8, set = 0, binding = 6) uniform restrict writeonly image2D tint_out; // The light's colour.
// Thin casters: the colour of light that passes (linear), and the alpha-cut record (-1: no holes). An instance's
// custom index is 0 for the smoke, else its caster's number here plus one.
layout(set = 0, binding = 7, std430) restrict readonly buffer Thin {
	vec4 data[];
}
thin;
#define ALPHA_BINDING 8
#include "rt_alpha_cut_inc.glsl"


layout(push_constant, std430) uniform Params {
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected).
	vec4 depth_sun; // z_lin = x / (depth + y); z the darkest the light gets; w: 1 to leave `traced` alone (its
	// texels are not pixels: the denoiser's sparse rays) and put all of the light's loss in the tint.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 light_dir; // World direction toward the light; w: how much of the light the smoke's colour passes on.
}
params;

vec3 to_world(vec3 p_view, float p_w) {
	vec4 v = vec4(p_view, p_w);
	return vec3(dot(params.cam_row0, v), dot(params.cam_row1, v), dot(params.cam_row2, v));
}


// The cover and colour of quad p_quad where the ray crosses it (p_bary on triangle p_primitive & 1).
vec4 smoke_at(uint p_primitive, vec2 p_bary) {
	Quad q = quads.data[p_primitive >> 1u];
	// Corners (0, 0), (1, 0), (1, 1) and (0, 0), (1, 1), (0, 1): the drawn sprite's v_corner.
	vec2 corner = (p_primitive & 1u) == 0u ? vec2(p_bary.x + p_bary.y, p_bary.y) : vec2(p_bary.x, p_bary.x + p_bary.y);
	vec2 cell = vec2(corner.x, 1.0 - corner.y);
	vec4 c0 = textureLod(sampler2DArray(sheets, sheet_sampler), vec3((q.frames.xy + cell) * q.cell.zw, q.cell.x), 2.0);
	vec4 c1 = textureLod(sampler2DArray(sheets, sheet_sampler), vec3((q.frames.zw + cell) * q.cell.zw, q.cell.x), 2.0);
	vec4 c = mix(c0, c1, q.cell.y);
	float edge = q.shape.x > 0.5 ? 1.0 - smoothstep(0.32, 0.5, length(corner - 0.5)) : 1.0;
	float a = clamp(c.a * edge * q.tint.a, 0.0, 1.0);
	// (the sheets are premultiplied)
	return vec4(clamp(c.rgb / max(c.a, 0.02), 0.0, 1.0) * q.tint.rgb, a);
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(tint_out);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	imageStore(tint_out, pixel, vec4(1.0));
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	if (depth <= 0.0) {
		return; // Sky.
	}
	bool apart = params.depth_sun.w > 0.5;
	vec2 t = apart ? vec2(1.0) : imageLoad(traced, pixel).rg;
	if (t.x <= 0.0) {
		return; // Already in a solid shadow.
	}
	vec2 ndc = (vec2(pixel) + 0.5) / vec2(size) * 2.0 - 1.0;
	float z_lin = params.depth_sun.x / (depth + params.depth_sun.y);
	vec3 wp = to_world(vec3((ndc + params.proj.zw) * params.proj.xy * z_lin, -z_lin), 1.0);
	vec3 l = params.light_dir.xyz;

	vec3 light = vec3(1.0);
	vec3 passed = vec3(1.0); // (through the thin casters: no floor)
	float cover = 0.0;
	float cover_distance = 0.0;
	rayQueryEXT sq;
	// (a thin surface does not shade itself: the first few pixel footprints are skipped)
	float footprint = z_lin * abs(params.proj.y) * 2.0 / float(size.y);
	rayQueryInitializeEXT(sq, smoke_tlas, gl_RayFlagsNoOpaqueEXT, 0xFF, wp, footprint * 4.0, l, 100000.0);
	while (rayQueryProceedEXT(sq)) {
		if (rayQueryGetIntersectionTypeEXT(sq, false) != gl_RayQueryCandidateIntersectionTriangleEXT) {
			continue;
		}
		uint caster = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(sq, false));
		if (caster > 0u) {
			vec4 c = thin.data[caster - 1u];
			if (c.w >= 0.0 && !alpha_solid(uint(c.w), uint(rayQueryGetIntersectionPrimitiveIndexEXT(sq, false)), rayQueryGetIntersectionBarycentricsEXT(sq, false))) {
				continue;
			}
			passed *= c.rgb;
			float stopped = 1.0 - max(c.r, max(c.g, c.b));
			cover += stopped;
			cover_distance += stopped * rayQueryGetIntersectionTEXT(sq, false);
			continue;
		}
		vec4 smoke = smoke_at(uint(rayQueryGetIntersectionPrimitiveIndexEXT(sq, false)), rayQueryGetIntersectionBarycentricsEXT(sq, false));
		if (smoke.a <= 0.002) {
			continue;
		}
		light *= (1.0 - smoke.a) + smoke.a * smoke.rgb * params.light_dir.w;
		cover += smoke.a;
		cover_distance += smoke.a * rayQueryGetIntersectionTEXT(sq, false);
	}
	if (cover <= 0.0 && passed == vec3(1.0)) {
		return;
	}
	// (the visibility takes the brightest colour's share, the tint the colours against it)
	light = max(light, vec3(params.depth_sun.z)) * passed;
	if (apart) {
		imageStore(tint_out, pixel, vec4(light, 1.0));
		return;
	}
	float through = max(light.r, max(light.g, light.b));
	imageStore(tint_out, pixel, vec4(light / max(through, 1e-4), 1.0));
	float seen = t.x * through;
	// Where the smoke takes most of the light, the filter's penumbra search sees it as a blocker this far away.
	imageStore(traced, pixel, vec4(seen, seen < 0.5 && cover > 0.0 ? cover_distance / cover : t.y, 0.0, 0.0));
}
