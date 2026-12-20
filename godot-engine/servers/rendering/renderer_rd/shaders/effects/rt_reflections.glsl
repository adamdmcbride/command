#[compute]

#version 460

#VERSION_DEFINES

// Ray-traced reflections for Forward+, in place of SSR, against the sun shadow's TLAS. Writes SSR's output
// (premultiplied colour, alpha the weight); where a ray finds nothing the scene's sky and probes stay.
//
// Two paths (data.size.w):
// - 1, full size (R-0408, rt-2): one mirror ray per pixel, its colour from the last frame where the hit was on
//   screen, blurred by the roughness from the last frame's mips.
// - 2, half size and roughness-aware (R-0434): MODE_TRACE traces one ray per 2x2 pixels (which of the four
//   turns each frame), sampled from the surface's GGX lobe (Heitz's visible normals), into a half-size
//   colour and depth; MODE_TEMPORAL reprojects last frame's accumulation onto it (by the surface's own
//   world position; a depth test drops what was not there, the current 3x3's colour range clips what
//   changed); MODE_RESOLVE upsamples it to full size with a depth- and normal-aware filter, wider the rougher
//   the surface. Only pixels whose roughness is below the cut-off are traced (the material mask: grass and
//   bare ground are left to the sky and probes, as SSR leaves them).
//
// Hit shading (R-0427, R-0434): where the hit was not on the last frame's screen, or the current depth shows
// something nearer in front of it, the hit is shaded where it is, as Apple's hybrid renderer does (WWDC21
// 10150), more cheaply: the instance's albedo (its first source_color colour times its albedo texture's
// average, by coverage for cut-out materials), lit by the sun through a shadow ray from the hit and by the
// scene's own ambient light (the sky's radiance map at its roughest level, as the scene shader takes it, or
// the ambient colour). R-0427 used a fixed pale blue for the ambient light and averaged cut-out textures with
// their empty texels, which darkened grass and matte plates; now it is on every surface the pass traces.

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

layout(set = 0, binding = 5, std140) uniform Data {
	mat4 view_to_world;
	mat4 world_to_view;
	mat4 world_to_last_clip; // The last frame's corrected projection and view.
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); z = longest ray; w = last frame's mip count.
	vec4 size; // Full size in xy; z = 1 to shade hits not on the last frame's screen; w = trace scale (1, 2).
	vec4 to_light; // World, xyz; w = frame index.
	vec4 sun_color; // Linear, energy included; w = the radiance map's roughest level (MAX_ROUGHNESS_LOD).
	vec4 ambient; // Linear fallback ambient (no scene data); w = 1 when the scene data's ambient is bound.
	vec4 params; // x = roughness cut-off; y = least history weight; z = 1 to keep a history; w = 1 on a camera cut.
	vec4 extra; // x = intensity (0 to 1, the fade of the drawing controller, RENDER-PLAN-1).
}
data;

float decode_roughness(float p_w) {
	float roughness = p_w;
	if (roughness > 0.5) {
		roughness = 1.0 - roughness;
	}
	return roughness / (127.0 / 255.0);
}

float linear_depth_of(float p_depth) {
	return data.depth_ab.x / (p_depth + data.depth_ab.y);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////
#ifdef MODE_TRACE

#define MAX_VIEWS 2
#include "../scene_data_inc.glsl"
#include "../oct_inc.glsl"

layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(set = 0, binding = 2) uniform sampler2D normal_roughness_buffer;
layout(set = 0, binding = 3) uniform sampler2D last_frame;
layout(rgba16f, set = 0, binding = 4) uniform restrict writeonly image2D output_color;

layout(set = 0, binding = 6, std430) restrict readonly buffer InstanceAlbedo {
	vec4 data[]; // Per material index (a TLAS instance's custom index >> 12); rgb: colour; a: texture average slot (-1: none).
}
instance_albedo;

layout(set = 0, binding = 7, std430) restrict readonly buffer MaterialAverages {
	vec4 data[];
}
material_averages;

layout(set = 0, binding = 8, std140) uniform SceneDataBlock {
	SceneData data;
	SceneData prev_data;
}
scene_data_block;

#ifdef USE_RADIANCE_OCTMAP_ARRAY
layout(set = 0, binding = 9) uniform sampler2DArray radiance_octmap;
#else
layout(set = 0, binding = 9) uniform sampler2D radiance_octmap;
#endif

layout(rg32f, set = 0, binding = 10) uniform restrict writeonly image2D output_aux; // Linear depth, hit distance.

// The scene's ambient light in a world direction, as the scene shader takes it for a surface facing that way.
vec3 ambient_light(vec3 p_world_dir) {
	if (data.ambient.w < 0.5) {
		return data.ambient.rgb;
	}
	SceneData sd = scene_data_block.data;
	if (!bool(sd.flags & SCENE_DATA_FLAGS_USE_AMBIENT_LIGHT)) {
		return vec3(0.0);
	}
	vec3 light = sd.ambient_light_color_energy.rgb;
	if (bool(sd.flags & SCENE_DATA_FLAGS_USE_AMBIENT_CUBEMAP)) {
		vec3 dir = sd.radiance_inverse_xform * (data.world_to_view * vec4(p_world_dir, 0.0)).xyz;
		vec2 uv = vec3_to_oct_with_border(dir, vec2(sd.radiance_border_size, 1.0 - sd.radiance_border_size * 2.0));
#ifdef USE_RADIANCE_OCTMAP_ARRAY
		vec3 sky = textureLod(radiance_octmap, vec3(uv, data.sun_color.w), 0.0).rgb;
#else
		vec3 sky = textureLod(radiance_octmap, uv, data.sun_color.w).rgb;
#endif
		sky *= sd.IBL_exposure_normalization * sd.ambient_light_color_energy.a;
		light = mix(light, sky, sd.ambient_color_sky_mix);
	}
	return light;
}

vec3 shade_hit(uint p_instance, vec3 p_hit, vec3 p_dir, float p_t) {
	vec4 a = instance_albedo.data[p_instance];
	vec3 albedo = a.rgb;
	if (a.a >= 0.0) {
		albedo *= material_averages.data[int(a.a)].rgb;
	}
	// Back off the hit along the ray, so the shadow ray starts on the side the reflection sees.
	vec3 from = p_hit - p_dir * max(0.05, p_t * 0.002);
	rayQueryEXT sq;
	rayQueryInitializeEXT(sq, tlas, RT_OPAQUE_FLAGS(gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT), 0x9F, // Not RTSunShadow::MASK_HIT_* (the pin's)
			from, 0.0, data.to_light.xyz, data.depth_ab.z);
	while (rayQueryProceedEXT(sq)) {
	}
	float lit = rayQueryGetIntersectionTypeEXT(sq, true) == gl_RayQueryCommittedIntersectionNoneEXT ? 1.0 : 0.0;
	// No normal at the hit (Metal's ray queries give no triangle data). The face the ray sees turns towards
	// it: its sun term is the share of the light that face could take (half-Lambert of the ray's reverse,
	// mean 0.7 as before), its ambient light the mean of the sky's light from above and from the ray's side.
	float n_dot_l = clamp(0.45 + 0.5 * dot(-p_dir, data.to_light.xyz), 0.2, 0.95);
	vec3 ambient = 0.5 * (ambient_light(vec3(0.0, 1.0, 0.0)) + ambient_light(-p_dir));
	return albedo * (data.sun_color.rgb * (lit * n_dot_l) + ambient);
}

float linear_depth(ivec2 p_pixel) {
	return linear_depth_of(texelFetch(depth_buffer, p_pixel, 0).r);
}

vec3 view_position(ivec2 p_pixel, vec2 p_size) {
	vec2 ndc = (vec2(p_pixel) + 0.5) / p_size * 2.0 - 1.0;
	float z_lin = linear_depth(p_pixel);
	return vec3((ndc + data.proj.zw) * data.proj.xy * z_lin, -z_lin);
}

// A direction from the GGX lobe's visible normals (Heitz 2018), in the frame where the normal is +z.
vec3 sample_ggx_vndf(vec3 p_view, float p_alpha, vec2 p_u) {
	vec3 vh = normalize(vec3(p_alpha * p_view.x, p_alpha * p_view.y, p_view.z));
	float lensq = vh.x * vh.x + vh.y * vh.y;
	vec3 t1 = lensq > 0.0 ? vec3(-vh.y, vh.x, 0.0) * inversesqrt(lensq) : vec3(1.0, 0.0, 0.0);
	vec3 t2 = cross(vh, t1);
	float r = sqrt(p_u.x);
	float phi = 6.28318530718 * p_u.y;
	float s1 = r * cos(phi);
	float s2 = r * sin(phi);
	float s = 0.5 * (1.0 + vh.z);
	s2 = (1.0 - s) * sqrt(max(0.0, 1.0 - s1 * s1)) + s * s2;
	vec3 nh = s1 * t1 + s2 * t2 + sqrt(max(0.0, 1.0 - s1 * s1 - s2 * s2)) * vh;
	return normalize(vec3(p_alpha * nh.x, p_alpha * nh.y, max(0.0, nh.z)));
}

void main() {
	ivec2 trace_pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 trace_size = imageSize(output_color);
	if (any(greaterThanEqual(trace_pixel, trace_size))) {
		return;
	}
	ivec2 size = ivec2(data.size.xy);
	const bool half_size = data.size.w > 1.5;
	const uint frame = uint(data.to_light.w);
	// At half size, which of the 2x2 full-size pixels this one traces turns each frame.
	const ivec2 turn[4] = ivec2[](ivec2(0, 0), ivec2(1, 1), ivec2(1, 0), ivec2(0, 1));
	ivec2 pixel = half_size ? min(trace_pixel * 2 + turn[frame % 4u], size - 1) : trace_pixel;

	float depth = texelFetch(depth_buffer, pixel, 0).r;
	if (depth <= 0.0) {
		imageStore(output_color, trace_pixel, vec4(0.0));
		if (half_size) {
			imageStore(output_aux, trace_pixel, vec4(1e7, 0.0, 0.0, 0.0));
		}
		return;
	}
	vec4 nr = texelFetch(normal_roughness_buffer, pixel, 0);
	float roughness = decode_roughness(nr.w);
	vec2 fsize = vec2(size);
	vec3 vp = view_position(pixel, fsize);
	if (half_size) {
		imageStore(output_aux, trace_pixel, vec4(-vp.z, 0.0, 0.0, 0.0));
	}
	// The material mask: rough surfaces keep the sky and probes (SSR's cut-off).
	if (roughness >= data.params.x) {
		imageStore(output_color, trace_pixel, vec4(0.0));
		return;
	}
	ivec2 hi = size - 1;
	vec3 vx0 = view_position(min(pixel + ivec2(1, 0), hi), fsize) - vp;
	vec3 vx1 = vp - view_position(max(pixel - ivec2(1, 0), ivec2(0)), fsize);
	vec3 vy0 = view_position(min(pixel + ivec2(0, 1), hi), fsize) - vp;
	vec3 vy1 = vp - view_position(max(pixel - ivec2(0, 1), ivec2(0)), fsize);
	vec3 dx = abs(vx0.z) < abs(vx1.z) ? vx0 : vx1;
	vec3 dy = abs(vy0.z) < abs(vy1.z) ? vy0 : vy1;
	vec3 geom_view = normalize(cross(dy, dx));
	if (dot(geom_view, vp) > 0.0) {
		geom_view = -geom_view;
	}
	vec3 n_view = normalize(nr.xyz * 2.0 - 1.0);
	vec3 to_eye = -normalize(vp);
	vec3 r_view;
	if (half_size && roughness > 0.04) {
		// One direction from the lobe, by a low-discrepancy pair turned per pixel and per frame.
		float alpha = roughness * roughness;
		vec3 t = normalize(abs(n_view.z) < 0.999 ? cross(n_view, vec3(0.0, 0.0, 1.0)) : cross(n_view, vec3(1.0, 0.0, 0.0)));
		vec3 b = cross(n_view, t);
		vec3 v_local = vec3(dot(to_eye, t), dot(to_eye, b), dot(to_eye, n_view));
		float ign = fract(52.9829189 * fract(dot(vec2(trace_pixel) + float(frame % 64u) * 5.588238, vec2(0.06711056, 0.00583715))));
		vec2 u = fract(vec2(ign, ign * 1.61803398875 + 0.5) + float(frame % 64u) * vec2(0.7548776662, 0.5698402910));
		vec3 h_local = sample_ggx_vndf(v_local, alpha, u);
		vec3 h = t * h_local.x + b * h_local.y + n_view * h_local.z;
		r_view = reflect(-to_eye, h);
	} else {
		r_view = reflect(-to_eye, n_view);
	}
	if (dot(r_view, geom_view) <= 0.0) {
		imageStore(output_color, trace_pixel, vec4(0.0)); // Into the surface itself: the sky and probes.
		return;
	}
	vec3 wp = (data.view_to_world * vec4(vp, 1.0)).xyz;
	vec3 wn = normalize((data.view_to_world * vec4(geom_view, 0.0)).xyz);
	vec3 dir = normalize((data.view_to_world * vec4(r_view, 0.0)).xyz);
	float footprint = length(vp) * abs(data.proj.y) * 2.0 / fsize.y;
	vec3 origin = wp + wn * (footprint * 3.0);

	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, tlas, RT_OPAQUE_FLAGS(gl_RayFlagsOpaqueEXT), 0x09, // Visible casters, alpha-cut ones as solid, not shadows-only ones (RTSunShadow::MASK_*)
			 origin, 0.0, dir, data.depth_ab.z);
	while (rayQueryProceedEXT(rq)) {
	}
	vec4 color = vec4(0.0);
	if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
		float t = rayQueryGetIntersectionTEXT(rq, true);
		vec3 hit = origin + dir * t;
		uint instance = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true)) >> 12u; // Bits 12-23: the albedo index (GODOT-28).
		float weight = 0.0;
		vec3 screen_color = vec3(0.0);
		vec4 last = data.world_to_last_clip * vec4(hit, 1.0);
		if (last.w > 0.0) {
			vec2 uv = last.xy / last.w * 0.5 + 0.5;
			if (all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)))) {
				// Fade towards the edges of the last frame, as SSR does.
				vec2 edge = min(uv, 1.0 - uv) / 0.05;
				weight = clamp(min(edge.x, edge.y), 0.0, 1.0);
				// Full size: the roughness blurs by the last frame's mips. Half size: the lobe and the filters blur.
				float spread = half_size ? 0.0 : roughness * t / max(length(vp), 1e-3) * 4.0;
				float lod = clamp(log2(1.0 + spread * fsize.y * 0.25), 0.0, data.depth_ab.w - 1.0);
				screen_color = textureLod(last_frame, uv, lod).rgb;
			}
		}
		color = vec4(screen_color, 1.0) * weight;
		if (data.size.z > 0.5) {
			// Hidden behind something nearer on screen (this frame's depth stands in for the last's):
			// the last frame shows the thing in front, not the hit.
			float seen = weight;
			if (seen > 0.0) {
				vec3 hv = (data.world_to_view * vec4(hit, 1.0)).xyz;
				if (hv.z < 0.0) {
					vec2 ndc = hv.xy / (-hv.z) / data.proj.xy - data.proj.zw;
					ivec2 sp = ivec2((ndc * 0.5 + 0.5) * fsize);
					if (all(greaterThanEqual(sp, ivec2(0))) && all(lessThan(sp, size))) {
						float screen_z = linear_depth(sp);
						if (-hv.z > screen_z * 1.03 + 2.0) {
							seen = 0.0;
						}
					}
				}
			}
			vec3 shaded = seen < 1.0 ? shade_hit(instance, hit, dir, t) : vec3(0.0);
			color = vec4(mix(shaded, screen_color, seen), 1.0);
		}
		if (half_size) {
			imageStore(output_aux, trace_pixel, vec4(-vp.z, t, 0.0, 0.0));
		}
	}
	imageStore(output_color, trace_pixel, half_size ? color : color * data.extra.x); // (half size: the resolve fades)
}

#endif // MODE_TRACE

/////////////////////////////////////////////////////////////////////////////////////////////////////////
#ifdef MODE_TEMPORAL

layout(set = 0, binding = 0) uniform sampler2D current_color; // Half size, this frame's rays.
layout(set = 0, binding = 1) uniform sampler2D current_aux;
layout(set = 0, binding = 2) uniform sampler2D history_color; // Half size, last frame's accumulation.
layout(set = 0, binding = 3) uniform sampler2D history_aux; // Linear depth, frames accumulated.
layout(rgba16f, set = 0, binding = 4) uniform restrict writeonly image2D out_color;
layout(rg32f, set = 0, binding = 6) uniform restrict writeonly image2D out_aux;
layout(set = 0, binding = 7) uniform sampler2D depth_buffer; // Full size.
layout(set = 0, binding = 8) uniform sampler2D normal_roughness_buffer; // Full size.

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 hsize = textureSize(current_color, 0);
	if (any(greaterThanEqual(pixel, hsize))) {
		return;
	}
	float z = texelFetch(current_aux, pixel, 0).x;
	ivec2 size = ivec2(data.size.xy);
	ivec2 full = min(pixel * 2, size - 1);
	float roughness = decode_roughness(texelFetch(normal_roughness_buffer, full, 0).w);
	// The sky, and (the material mask) rough surfaces: nothing traced, nothing to keep.
	if (z >= 1e6 || roughness >= data.params.x) {
		imageStore(out_color, pixel, vec4(0.0));
		imageStore(out_aux, pixel, vec4(z, 0.0, 0.0, 0.0));
		return;
	}
	vec4 c = texelFetch(current_color, pixel, 0);
	// The 3x3 colour range of this frame's rays at the same depth: what the history may still be.
	vec4 lo = c;
	vec4 hi = c;
	vec4 sum = c;
	float sum_w = 1.0;
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			if (x == 0 && y == 0) {
				continue;
			}
			ivec2 q = clamp(pixel + ivec2(x, y), ivec2(0), hsize - 1);
			float qz = texelFetch(current_aux, q, 0).x;
			if (abs(qz - z) > z * 0.04 + 0.5) {
				continue;
			}
			vec4 s = texelFetch(current_color, q, 0);
			lo = min(lo, s);
			hi = max(hi, s);
			sum += s;
			sum_w += 1.0;
		}
	}
	vec4 mean = sum / sum_w;

	// The surface's own point, last frame (not the reflected one: on rough surfaces that is close enough).
	vec2 ndc = (vec2(full) + 1.0) / vec2(size) * 2.0 - 1.0;
	vec3 vp = vec3((ndc + data.proj.zw) * data.proj.xy * z, -z);
	vec3 wp = (data.view_to_world * vec4(vp, 1.0)).xyz;
	vec4 last = data.world_to_last_clip * vec4(wp, 1.0);
	vec4 result = mean;
	float frames = 1.0;
	if (data.params.z > 0.5 && data.params.w < 0.5 && last.w > 0.0) {
		vec2 uv = last.xy / last.w * 0.5 + 0.5;
		if (all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)))) {
			vec2 ha = texture(history_aux, uv).xy;
			// The same surface: its depth last frame where it is now expected (last.w is its view depth then).
			if (abs(ha.x - last.w) < last.w * 0.03 + 0.5) {
				vec4 h = texture(history_color, uv);
				// Clip the history to the neighbourhood, more loosely on rough surfaces (one noisy ray a pixel).
				vec4 slack = (hi - lo) * (0.25 + roughness * 1.5) + 0.01;
				h = clamp(h, lo - slack, hi + slack);
				frames = min(ha.y + 1.0, mix(4.0, 24.0, clamp(roughness / max(data.params.x, 0.01), 0.0, 1.0)));
				float k = max(1.0 / frames, data.params.y);
				result = mix(h, c, k);
			}
		}
	}
	imageStore(out_color, pixel, result);
	imageStore(out_aux, pixel, vec4(z, frames, 0.0, 0.0));
}

#endif // MODE_TEMPORAL

/////////////////////////////////////////////////////////////////////////////////////////////////////////
#ifdef MODE_RESOLVE

layout(set = 0, binding = 0) uniform sampler2D accumulated; // Half size.
layout(set = 0, binding = 1) uniform sampler2D accumulated_aux;
layout(set = 0, binding = 2) uniform sampler2D depth_buffer;
layout(set = 0, binding = 3) uniform sampler2D normal_roughness_buffer;
layout(rgba16f, set = 0, binding = 4) uniform restrict writeonly image2D output_color;

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = ivec2(data.size.xy);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	vec4 nr = texelFetch(normal_roughness_buffer, pixel, 0);
	float roughness = decode_roughness(nr.w);
	if (depth <= 0.0 || roughness >= data.params.x) {
		imageStore(output_color, pixel, vec4(0.0));
		return;
	}
	float z = linear_depth_of(depth);
	vec3 n = normalize(nr.xyz * 2.0 - 1.0);
	ivec2 hsize = textureSize(accumulated, 0);
	vec2 center = (vec2(pixel) + 0.5) * 0.5 - 0.5;
	ivec2 base = ivec2(floor(center));
	// Rougher: a wider footprint (the lobe is wider; one ray per four pixels needs more neighbours).
	int r = roughness > 0.25 ? 2 : 1;
	float sigma2 = roughness > 0.25 ? 2.0 : 0.6;
	vec4 sum = vec4(0.0);
	float sum_w = 0.0;
	for (int y = -r + 1; y <= r; y++) {
		for (int x = -r + 1; x <= r; x++) {
			ivec2 q = clamp(base + ivec2(x, y), ivec2(0), hsize - 1);
			float qz = texelFetch(accumulated_aux, q, 0).x;
			vec2 d = vec2(q) - center;
			float w = exp(-dot(d, d) / sigma2);
			w *= max(0.0, 1.0 - abs(qz - z) / (z * 0.02 + 0.2));
			ivec2 qf = min(q * 2, size - 1);
			vec3 qn = normalize(texelFetch(normal_roughness_buffer, qf, 0).xyz * 2.0 - 1.0);
			w *= pow(max(dot(n, qn), 0.0), 8.0);
			sum += texelFetch(accumulated, q, 0) * w;
			sum_w += w;
		}
	}
	vec4 color = sum_w > 1e-4 ? sum / sum_w : texelFetch(accumulated, clamp(ivec2(center + 0.5), ivec2(0), hsize - 1), 0);
	imageStore(output_color, pixel, color * data.extra.x);
}

#endif // MODE_RESOLVE
