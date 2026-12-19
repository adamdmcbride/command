#[compute]

#version 460

#VERSION_DEFINES

// RT-VOL (Command R-0427/R-0433): traced effects of see-through things for Forward+, against the sun shadow's TLAS.
//
// MODE_REFRACT (after the opaque pass and the sky, before the transparent pass): the opaque colour seen through
// the water (a plane at the game's water level, with its waves' normals) and through refractive spheres (shields,
// glass-like bubbles) is replaced by what the bent ray hits. The ray is traced; its colour is this frame's opaque
// colour where the hit is on screen and not hidden, else the hit is shaded where it is (rt_hit_inc.glsl). The water itself is drawn over it afterwards by its own material, unchanged. From a camera under the
// water the surface bends the world above into Snell's window, and outside it reflects the water below (total
// internal reflection).
//
// MODE_GLASS (after MODE_REFRACT): the same through glass meshes, traced into their own acceleration structure.
//
// Inputs: the scene's depth and opaque colour, the sun shadow's TLAS, the Data block (the game's global shader
// parameters rt_water*, rt_lens*), glass meshes. Output: the colour, in place. Rays a pixel: two with water (refracted,
// and mirrored with water_reflection), up to three for a lens, up to seven for glass (one where there is none), and a shadow ray for each hit that is not on screen.
// Denoiser: none needed (no random numbers). Hardware: ray queries; whether to run is the caller's choice.
//
// MODE_CAUSTICS (after the sun shadow's filter, before the opaque pass): the sun's light on ground under the water
// gathers into caustics. Per pixel, backward: the light that reaches a point under water entered the surface
// above it, and the ratio of a patch of surface to the patch of ground its refracted rays light is the caustic's
// brightness (the area-ratio caustics of Evan Wallace's WebGL Water, MIT, and of "Rendering Water Caustics",
// Guardado and Sanchez-Crespo, GPU Gems ch. 2, done per pixel). It multiplies the traced sun visibility (which
// already says whether the sun reaches the point), so only the sun's light is focused, units under water too.

#if defined(MODE_REFRACT) || defined(MODE_GLASS)
#extension GL_EXT_ray_query : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_ARB_gpu_shader_int64 : require
#extension GL_EXT_nonuniform_qualifier : require
#endif

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

#if defined(MODE_REFRACT) || defined(MODE_GLASS)
layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
#endif
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(set = 0, binding = 2) uniform sampler2D detail_map; // The ocean's ripple normal map (repeat, mipmapped).
#if defined(MODE_REFRACT) || defined(MODE_GLASS)
layout(set = 0, binding = 3) uniform sampler2D color_copy; // This frame's opaque colour (linear, clamp).
layout(rgba16f, set = 0, binding = 4) uniform restrict writeonly image2D color_out;
#ifdef MODE_REFRACT
// R-0448, shields alone (no water this frame): the 8x8 tiles their spheres cover on screen (x | y << 16), a
// workgroup each; the other pixels are not touched.
layout(set = 0, binding = 6, std430) restrict readonly buffer Tiles {
	uint tiles[];
};
// What stands in the way of the sky the water mirrors (the game's water shader takes it in the sky's place): its
// colour, w: how much of it (0: the sky, or no water).
layout(rgba16f, set = 0, binding = 14) uniform restrict writeonly image2D mirror_out;
#endif
#else
layout(set = 0, binding = 3) uniform sampler2D shadow_in; // The filtered sun visibility (R8).
layout(r16f, set = 0, binding = 4) uniform restrict writeonly image2D shadow_out; // Visibility times caustic.
#endif

layout(set = 0, binding = 5, std140) uniform Data {
	mat4 world_to_clip; // Corrected projection times view (this frame).
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_size; // z_lin = x / (depth + y); zw = output size.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 water; // Level, time (s), gravity, band count (0: no water).
	vec4 look; // Water's index of refraction, caustic strength, ripple layers (1 or 2), lens count.
	vec4 sun; // World direction toward the light, w: 1 when the sun is above the water.
	vec4 deep; // Deep water colour (what total internal reflection shows where nothing is hit), w: lens index of refraction.
	vec4 more; // x: how much of the water's refracted picture is shown (0..1, the game's fade by camera height; 0:
	// no refraction), y: 1 when only the lenses' tiles are dispatched (tiles[]), z: 1 with its reflection, w: 1
	// without its refraction.
	vec4 bands[8]; // Gerstner bands: k * direction (xy), height, steepness factor q * height.
	vec4 lenses[64]; // Refractive spheres: centre, radius.
	vec4 hit_sun; // What a hit off screen is lit by: the sun (linear, energy included); w: 1 to shade such hits.
	vec4 hit_ambient; // The ambient light; w: 1 where the sky's radiance is bound.
	vec4 hit_sky0; // World to sky, rows; w: its octahedral map's border,
	vec4 hit_sky1; // its exposure,
	vec4 hit_sky2; // unused.
	vec4 hit_background; // The background's colour (no sky).
	vec4 over; // x: how much of the water's reflection is shown; y: 1 where it goes into mirror_out and not the colour.
}
data;

#if defined(MODE_REFRACT) || defined(MODE_GLASS)
#ifdef USE_RADIANCE_OCTMAP_ARRAY
layout(set = 0, binding = 9) uniform texture2DArray sky_radiance;
#else
layout(set = 0, binding = 9) uniform texture2D sky_radiance;
#endif
layout(set = 0, binding = 10) uniform sampler sky_sampler;
#define HIT_BINDING 11
#include "rt_hit_inc.glsl"
#endif

const float FAR = 100000.0;

float linear_depth_at(ivec2 p_pixel) {
	return data.depth_size.x / (texelFetch(depth_buffer, p_pixel, 0).r + data.depth_size.y);
}

vec3 to_world(vec3 p_view, float p_w) {
	vec4 v = vec4(p_view, p_w);
	return vec3(dot(data.cam_row0, v), dot(data.cam_row1, v), dot(data.cam_row2, v));
}

vec3 camera_origin() {
	return vec3(data.cam_row0.w, data.cam_row1.w, data.cam_row2.w);
}

// The water's normal where the still water is at p (world xz): the ocean's own (command_ocean_v1.gd), its waves'
// bands flattened far from the camera, and the ripples of its detail map. p_footprint picks the detail map's mip.
vec3 water_normal(vec2 p_at, float p_camera_distance, float p_footprint) {
	float near = 1.0 - smoothstep(2500.0, 7000.0, p_camera_distance);
	vec3 n = vec3(0.0, 1.0, 0.0);
	int count = int(data.water.w);
	float t = data.water.y;
	for (int i = 0; i < 8; i++) {
		if (i >= count) {
			break;
		}
		vec4 b = data.bands[i];
		float k = length(b.xy);
		float a = b.z * near;
		float f = dot(b.xy, p_at) - sqrt(data.water.z * k) * t;
		float c = cos(f);
		float s = sin(f);
		n -= vec3(b.x * a * c, k * b.w * near * s, b.y * a * c);
	}
	n = normalize(n);
	vec2 drift = vec2(0.011, 0.006) * t;
	float size = float(textureSize(detail_map, 0).x);
	float lod1 = log2(max(p_footprint / 170.0 * size, 1.0));
	float lod2 = log2(max(p_footprint / 63.0 * size, 1.0));
	vec3 r1 = textureLod(detail_map, p_at / 170.0 + drift, lod1).xyz * 2.0 - 1.0;
	vec3 r2 = textureLod(detail_map, p_at / 63.0 - drift * 1.7, lod2).xyz * 2.0 - 1.0;
	vec2 ripple = r1.xy * 0.55 + r2.xy * 0.35 * step(1.5, data.look.z);
	float far = smoothstep(1500.0, 6000.0, p_camera_distance);
	return normalize(n + vec3(ripple.x, 0.0, ripple.y) * (1.0 - far * 0.8));
}

#if defined(MODE_REFRACT) || defined(MODE_GLASS)

// The first thing a ray hits (every caster, shadows-only ones too: the coarse ground some levels trace with).
bool trace_hit(vec3 p_origin, vec3 p_dir, float p_max, out Hit r_hit) {
	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, tlas, gl_RayFlagsOpaqueEXT, 0xE0 /* RTSunShadow::MASK_HIT_RAYS */, p_origin, 0.0, p_dir, p_max);
	while (rayQueryProceedEXT(rq)) {
	}
	if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
		HIT_LOAD(rq, r_hit)
		r_hit.surface = hit_instances.data[rayQueryGetIntersectionInstanceIdEXT(rq, true)];
		return true;
	}
	return false;
}

// This frame's opaque colour at a world point, when the point is on screen and nothing nearer hides it there.
bool screen_color(vec3 p_world, float p_footprint, out vec3 r_color) {
	vec4 clip = data.world_to_clip * vec4(p_world, 1.0);
	if (clip.w <= 0.0) {
		return false;
	}
	vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
	if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
		return false;
	}
	ivec2 q = clamp(ivec2(uv * data.depth_size.zw), ivec2(0), ivec2(data.depth_size.zw) - 1);
	float d = texelFetch(depth_buffer, q, 0).r;
	if (d > 0.0) {
		float z_screen = data.depth_size.x / (d + data.depth_size.y);
		if (z_screen < clip.w * 0.985 - p_footprint * 6.0) {
			return false; // Something nearer stands there.
		}
	}
	r_color = textureLod(color_copy, uv, 0.0).rgb;
	return true;
}

// The sky (or whatever is far) the way a missed ray goes, when that way is on screen.
bool sky_color(vec3 p_from, vec3 p_dir, out vec3 r_color) {
	vec4 clip = data.world_to_clip * vec4(p_from + p_dir * FAR, 1.0);
	if (clip.w <= 0.0) {
		return false;
	}
	vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
	if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
		return false;
	}
	ivec2 q = clamp(ivec2(uv * data.depth_size.zw), ivec2(0), ivec2(data.depth_size.zw) - 1);
	if (texelFetch(depth_buffer, q, 0).r > 0.0) {
		return false; // Something stands in front of that sky on screen.
	}
	r_color = textureLod(color_copy, uv, 0.0).rgb;
	return true;
}

// The colour of what a ray hit: as drawn where it is on screen, else shaded there.
bool hit_color(Hit p_hit, vec3 p_origin, vec3 p_dir, float p_footprint, out vec3 r_color) {
	if (screen_color(p_origin + p_dir * p_hit.t, p_footprint, r_color)) {
		return true;
	}
	if (data.hit_sun.w < 0.5) {
		return false;
	}
	r_color = hit_shade(p_hit, p_origin, p_dir, p_footprint + p_hit.t * abs(data.proj.y) * 2.0 / data.depth_size.w, data.sun.xyz, data.hit_sun.rgb, data.hit_ambient.rgb);
	return true;
}

// The sky a missed ray sees: as drawn where that is on screen, else from its radiance map, or the background.
bool miss_color(vec3 p_origin, vec3 p_dir, out vec3 r_color) {
	if (sky_color(p_origin, p_dir, r_color)) {
		return true;
	}
	if (data.hit_sun.w < 0.5) {
		return false;
	}
	r_color = data.hit_background.rgb;
	if (data.hit_ambient.w > 0.5) {
		vec3 d = vec3(dot(data.hit_sky0.xyz, p_dir), dot(data.hit_sky1.xyz, p_dir), dot(data.hit_sky2.xyz, p_dir));
		vec2 uv = vec3_to_oct_with_border(d, vec2(data.hit_sky0.w, 1.0 - data.hit_sky0.w * 2.0));
#ifdef USE_RADIANCE_OCTMAP_ARRAY
		r_color = textureLod(sampler2DArray(sky_radiance, sky_sampler), vec3(uv, 0.0), 0.0).rgb * data.hit_sky1.w;
#else
		r_color = textureLod(sampler2D(sky_radiance, sky_sampler), uv, 0.0).rgb * data.hit_sky1.w;
#endif
	}
	return true;
}

// What a bent ray from p_origin sees: its traced hit's colour, else (p_floor_depth > 0) the ground at that depth
// under the water's plane (where the ground is not in the TLAS), else the sky that way.
bool ray_color(vec3 p_origin, vec3 p_dir, float p_footprint, float p_floor_depth, out vec3 r_color) {
	Hit hit;
	if (trace_hit(p_origin, p_dir, FAR, hit)) {
		return hit_color(hit, p_origin, p_dir, p_footprint, r_color);
	}
	if (p_floor_depth > 0.0 && p_dir.y < -0.01) {
		return screen_color(p_origin + p_dir * (p_floor_depth / -p_dir.y), p_footprint, r_color);
	}
	return miss_color(p_origin, p_dir, r_color);
}

#ifdef MODE_GLASS

layout(set = 0, binding = 7) uniform accelerationStructureEXT glass_tlas;
layout(set = 0, binding = 8, std430) restrict readonly buffer Glass {
	vec4 data[]; // Two an instance: the colour light takes through it and its index of refraction; x: its surface.
}
glass;

bool glass_hit(vec3 p_origin, vec3 p_dir, float p_min, float p_max, out Hit r_hit, out uint r_glass) {
	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, glass_tlas, gl_RayFlagsOpaqueEXT, 0xFF, p_origin, p_min, p_dir, p_max);
	while (rayQueryProceedEXT(rq)) {
	}
	if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
		return false;
	}
	HIT_LOAD(rq, r_hit)
	r_glass = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true));
	r_hit.surface = uint(glass.data[r_glass * 2u + 1u].x);
	return true;
}

// Glass meshes (rendering/raytracing/glass_refraction; a material whose parameter rt_glass_ior is over 1): what is
// behind one is seen along the ray bent on its way in and out, taking its colour (rt_transmittance), under what its
// near side mirrors (Fresnel's share, Schlick). The mesh's own material then draws over it.
void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = ivec2(data.depth_size.zw);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	vec2 ndc = (vec2(pixel) + 0.5) / vec2(size) * 2.0 - 1.0;
	vec3 view_dir = normalize(vec3((ndc + data.proj.zw) * data.proj.xy, -1.0));
	vec3 v = normalize(to_world(view_dir, 0.0));
	float dist = depth > 0.0 ? data.depth_size.x / (depth + data.depth_size.y) / max(-view_dir.z, 1e-4) : FAR;
	float px = abs(data.proj.y) * 2.0 / data.depth_size.w;
	Hit hit;
	uint which;
	if (!glass_hit(camera_origin(), v, 0.0, dist, hit, which)) {
		return;
	}
	float footprint = hit.t * px;
	vec4 g = glass.data[which * 2u];
	vec3 n = hit_normal(hit, v);
	vec3 entry = camera_origin() + v * hit.t;
	vec3 at = entry;
	vec3 dir = refract(v, n, 1.0 / g.w);
	vec3 color = vec3(0.0);
	bool found = false;
	bool out_of_it = false;
	for (int i = 0; i < 4; i++) {
		Hit far_side;
		uint other;
		if (!glass_hit(at, dir, footprint * 0.5, FAR, far_side, other)) {
			dir = i == 0 ? v : dir; // (a single sheet: nothing is bent)
			out_of_it = true;
			break;
		}
		Hit inside;
		vec3 from = at + dir * footprint * 0.5;
		if (trace_hit(from, dir, max(far_side.t - footprint, 0.0), inside)) {
			found = hit_color(inside, from, dir, footprint, color); // Something in the glass.
			break;
		}
		vec3 far_normal = hit_normal(far_side, dir);
		at += dir * far_side.t;
		vec3 leaves = refract(dir, far_normal, g.w);
		if (dot(leaves, leaves) > 0.5) {
			dir = leaves;
			out_of_it = true;
			break;
		}
		dir = reflect(dir, far_normal); // Total internal reflection.
	}
	if (out_of_it) {
		found = ray_color(at + dir * footprint * 0.5, dir, footprint, 0.0, color);
	}
	vec4 drawn = textureLod(color_copy, (vec2(pixel) + 0.5) / vec2(size), 0.0);
	color = (found ? color : drawn.rgb) * g.rgb;
	vec3 mirror = reflect(v, n);
	vec3 mirrored;
	if (ray_color(entry + mirror * footprint, mirror, footprint, 0.0, mirrored)) {
		float f0 = (g.w - 1.0) / (g.w + 1.0);
		f0 *= f0;
		color = mix(color, mirrored, f0 + (1.0 - f0) * pow(1.0 - clamp(dot(-v, n), 0.0, 1.0), 5.0));
	}
	imageStore(color_out, pixel, vec4(color, drawn.a));
}

#else // MODE_REFRACT

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	if (data.more.y > 0.5) {
		uint tile = tiles[gl_WorkGroupID.x];
		pixel = ivec2(int(tile & 0xFFFFu), int(tile >> 16u)) * 8 + ivec2(gl_LocalInvocationID.xy);
	}
	ivec2 size = ivec2(data.depth_size.zw);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	if (data.over.y > 0.5) {
		imageStore(mirror_out, pixel, vec4(0.0));
	}
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	vec2 ndc = (vec2(pixel) + 0.5) / vec2(size) * 2.0 - 1.0;
	vec3 view_dir = normalize(vec3((ndc + data.proj.zw) * data.proj.xy, -1.0));
	vec3 cam = camera_origin();
	vec3 v = normalize(to_world(view_dir, 0.0));
	// How far the opaque surface is along the view ray (sky: as far as rays go).
	float z_lin = depth > 0.0 ? data.depth_size.x / (depth + data.depth_size.y) : FAR;
	float dist = depth > 0.0 ? z_lin / max(-view_dir.z, 1e-4) : FAR;
	vec3 wp = cam + v * dist;
	float px = abs(data.proj.y) * 2.0 / data.depth_size.w; // A pixel's footprint per unit of distance.

	vec3 color;
	bool changed = false;

	// Refractive spheres (shields): the nearest one the view ray enters before the opaque surface.
	int lens_count = int(data.look.w);
	float best = dist;
	int lens = -1;
	for (int i = 0; i < 64; i++) {
		if (i >= lens_count) {
			break;
		}
		vec3 oc = cam - data.lenses[i].xyz;
		float r = data.lenses[i].w;
		float b = dot(oc, v);
		float disc = b * b - (dot(oc, oc) - r * r);
		if (disc <= 0.0) {
			continue;
		}
		float t0 = -b - sqrt(disc);
		if (t0 > 0.0 && t0 < best) {
			best = t0;
			lens = i;
		}
	}
	if (lens >= 0) {
		vec3 c = data.lenses[lens].xyz;
		float eta = data.deep.w;
		vec3 p_in = cam + v * best;
		vec3 n_in = normalize(p_in - c);
		vec3 r1 = refract(v, n_in, 1.0 / eta);
		float chord = max(-2.0 * dot(p_in - c, r1), 0.0);
		float footprint = best * px;
		Hit hit;
		if (trace_hit(p_in + r1 * footprint, r1, chord, hit)) {
			changed = hit_color(hit, p_in + r1 * footprint, r1, footprint, color); // Something inside the sphere.
		} else {
			vec3 p_out = p_in + r1 * chord;
			vec3 n_out = normalize(p_out - c);
			vec3 r2 = refract(r1, -n_out, eta);
			if (dot(r2, r2) < 0.5) {
				r2 = r1; // (total internal reflection inside: leave it going on)
			}
			changed = ray_color(p_out + r2 * footprint, r2, footprint, 0.0, color);
		}
	} else if (data.water.w > 0.0 && (data.more.x > 0.0 || data.over.x > 0.0)) {
		float level = data.water.x;
		float eta = data.look.x;
		if (cam.y > level && wp.y < level - 0.25 && v.y < -1e-4) {
			// From above: the view ray enters the water; the ground and what stands in it are seen along the bent ray.
			float t_s = (level - cam.y) / v.y;
			vec3 p = cam + v * t_s;
			float footprint = t_s * px;
			vec3 n = water_normal(p.xz, length(p.xz - cam.xz), footprint);
			vec3 r = refract(v, n, 1.0 / eta);
			if (dot(r, r) > 0.5) {
				changed = data.more.w < 0.5 && data.more.x > 0.0 && ray_color(p + r * footprint, r, footprint, level - wp.y, color);
				if (changed) {
					color = mix(textureLod(color_copy, (vec2(pixel) + 0.5) / vec2(size), 0.0).rgb, color, data.more.x);
				}
			}
			// The water's reflection (rendering/raytracing/water_reflection; Command R-0466 #4): the mirrored ray's
			// colour, by Fresnel's share (Schlick).
			vec3 m = reflect(v, n);
			vec3 mirrored;
			if (data.over.y > 0.5) {
				Hit mirrored_hit;
				// (the far water is rough: it mirrors the sky)
				// The far water is rough: it mirrors the sky. A wave's face turned from the camera is mostly behind
				// the wave before it: its mirrored ray, lower than still water's, counts less.
				float shown = data.over.x * (1.0 - smoothstep(1200.0, 3500.0, t_s)) * smoothstep(0.0, -v.y, m.y);
				if (shown > 0.0 && m.y > 0.001 && trace_hit(p + m * footprint, m, FAR, mirrored_hit) && hit_color(mirrored_hit, p + m * footprint, m, footprint, mirrored)) {
					imageStore(mirror_out, pixel, vec4(mirrored, shown));
				}
			} else if (data.over.x > 0.0 && m.y > 0.001 && ray_color(p + m * footprint, m, footprint, 0.0, mirrored)) {
				float f0 = (eta - 1.0) / (eta + 1.0);
				f0 *= f0;
				float share = f0 + (1.0 - f0) * pow(1.0 - clamp(dot(-v, n), 0.0, 1.0), 5.0);
				share *= data.over.x;
				vec3 under = changed ? color : textureLod(color_copy, (vec2(pixel) + 0.5) / vec2(size), 0.0).rgb;
				color = mix(under, mirrored, share);
				changed = true;
			}
		} else if (data.more.x > 0.0 && cam.y < level && v.y > 1e-4 && (depth <= 0.0 || wp.y > level)) {
			// From under the water: the surface between the camera and what is seen.
			float t_s = (level - cam.y) / v.y;
			vec3 p = cam + v * t_s;
			float footprint = t_s * px;
			vec3 n = -water_normal(p.xz, length(p.xz - cam.xz), footprint);
			vec3 r = refract(v, n, eta);
			if (dot(r, r) < 0.5) {
				// Outside Snell's window: the surface mirrors the water below (where the mirrored ray finds nothing
				// on screen the pixel stays as drawn: a flat deep colour there showed as blocks on the hulls).
				r = reflect(v, n);
				changed = ray_color(p + r * footprint, r, footprint, 0.0, color);
			} else {
				changed = ray_color(p + r * footprint, r, footprint, 0.0, color);
			}
			if (changed) {
				color = mix(textureLod(color_copy, (vec2(pixel) + 0.5) / vec2(size), 0.0).rgb, color, data.more.x);
			}
		}
	}
	if (changed) {
		vec4 drawn = textureLod(color_copy, (vec2(pixel) + 0.5) / vec2(size), 0.0);
		imageStore(color_out, pixel, vec4(color, drawn.a));
	}
}

#endif // MODE_GLASS

#else // MODE_CAUSTICS

// Small ripples for the caustics only (R-0434): the drawn water's waves are too long to focus the light a few elmos
// down. Four short wind ripples (wavelengths 3.1 to 7.9 elmos, deep-water speeds), their slopes added to the normal;
// each fades out where the pixel-sized step would alias it (the caustic is the average over the pixel there).
vec3 caustic_ripples(vec2 p_at, float p_step) {
	const vec4 waves[4] = vec4[](
			vec4(0.82, 0.57, 3.1, 0.10), // direction, wavelength (elmos), slope
			vec4(-0.45, 0.89, 4.3, 0.11),
			vec4(0.96, -0.28, 5.7, 0.12),
			vec4(-0.71, -0.70, 7.9, 0.12));
	vec2 slope = vec2(0.0);
	for (int i = 0; i < 4; i++) {
		vec4 w = waves[i];
		float k = 6.2831853 / w.z;
		float fade = 1.0 - smoothstep(0.2 * w.z, 0.45 * w.z, p_step);
		float f = k * dot(w.xy, p_at) - sqrt(data.water.z * k) * data.water.y;
		slope += w.xy * (w.w * fade * cos(f));
	}
	return vec3(-slope.x, 0.0, -slope.y);
}

// Where the sun's ray that enters the water at p (world xz) reaches the ground p_depth below the water's plane.
vec2 lit_at(vec2 p_at, float p_depth, float p_camera_distance, float p_footprint) {
	vec3 n = normalize(water_normal(p_at, p_camera_distance, p_footprint) + caustic_ripples(p_at, p_footprint));
	vec3 t = refract(-data.sun.xyz, n, 1.0 / data.look.x);
	return p_at + t.xz * (p_depth / max(-t.y, 0.05));
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = ivec2(data.depth_size.zw);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	float visibility = texelFetch(shadow_in, pixel, 0).r;
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	float caustic = 1.0;
	if (depth > 0.0 && visibility > 0.0 && data.sun.w > 0.0 && data.water.w > 0.0) {
		vec2 ndc = (vec2(pixel) + 0.5) / vec2(size) * 2.0 - 1.0;
		float z_lin = data.depth_size.x / (depth + data.depth_size.y);
		vec3 wp = to_world(vec3((ndc + data.proj.zw) * data.proj.xy * z_lin, -z_lin), 1.0);
		float under = data.water.x - wp.y;
		if (under > 0.05) {
			vec3 cam = camera_origin();
			float footprint = length(wp - cam) * abs(data.proj.y) * 2.0 / data.depth_size.w;
			// The surface point above, along the still water's refracted sun ray.
			vec3 t0 = refract(-data.sun.xyz, vec3(0.0, 1.0, 0.0), 1.0 / data.look.x);
			vec2 p = wp.xz - t0.xz * (under / max(-t0.y, 0.05));
			float cam_distance = length(p - cam.xz);
			// The patch of a pixel's size there and the ground it lights: their areas' ratio. (A pixel-sized step
			// keeps a caustic line from sparkling: it is the caustic averaged over the pixel.)
			float h = max(footprint, 0.25);
			vec2 dx = (lit_at(p + vec2(h, 0.0), under, cam_distance, h) - lit_at(p - vec2(h, 0.0), under, cam_distance, h)) / (2.0 * h);
			vec2 dz = (lit_at(p + vec2(0.0, h), under, cam_distance, h) - lit_at(p - vec2(0.0, h), under, cam_distance, h)) / (2.0 * h);
			float area = abs(dx.x * dz.y - dx.y * dz.x);
			float focus = clamp(1.0 / max(area, 0.1), 0.0, 4.0);
			// None at the water's edge (the waves come and go there), full a few elmos in.
			float shore = smoothstep(0.25, 6.0, under);
			caustic = max(1.0 + (focus - 1.0) * data.look.y * shore, 0.0);
		}
	}
	imageStore(shadow_out, pixel, vec4(visibility * caustic));
}

#endif
