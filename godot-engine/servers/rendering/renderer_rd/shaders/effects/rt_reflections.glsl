#[compute]

#version 460

#VERSION_DEFINES

// Ray-traced reflections for Forward+, in place of SSR, against the sun shadow's TLAS. One mirror ray
// per pixel finds what is reflected; its colour comes from the last frame where that point was on
// screen (as SSR's does), blurred by the roughness. Elsewhere the reflection is left to the sky and
// probes, as with SSR. Writes SSR's output (premultiplied colour, alpha the weight).
//
// Off-screen hits (R-0427), on smooth surfaces (roughness under 0.3, fading out by 0.45: water, the
// shallows' bed, polished metal): where the reflected point was not on the last frame's screen, or the
// current depth shows something nearer in front of it, the hit is shaded where it is, as Apple's
// hybrid renderer does (WWDC21 10150; its "Rendering reflections in real time using ray tracing"
// sample shades the hit from its full material). Here more cheaply: the instance's albedo (its first
// source_color colour times its albedo texture's average), lit by the sun through a shadow ray from
// the hit (a face turned from the sun is shadowed by its own mesh) and by the ambient light.

#extension GL_EXT_ray_query : require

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
layout(set = 0, binding = 2) uniform sampler2D normal_roughness_buffer;
layout(set = 0, binding = 3) uniform sampler2D last_frame;
layout(rgba16f, set = 0, binding = 4) uniform restrict writeonly image2D output_color;

layout(set = 0, binding = 5, std140) uniform Data {
	mat4 view_to_world;
	mat4 world_to_view;
	mat4 world_to_last_clip; // The last frame's corrected projection and view.
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); z = longest ray; w = last frame's mip count.
	vec4 size; // Output size in xy; z = 1 to shade hits that were not on the last frame's screen; w: intensity (0 to 1, the fade of the drawing controller, RENDER-PLAN-1).
	vec4 to_light; // World, xyz.
	vec4 sun_color; // Linear, energy included.
	vec4 ambient; // Linear.
}
data;

layout(set = 0, binding = 6, std430) restrict readonly buffer InstanceAlbedo {
	vec4 data[]; // Per material index (a TLAS instance's custom index >> 12); rgb: colour; a: texture average slot (-1: none).
}
instance_albedo;

layout(set = 0, binding = 7, std430) restrict readonly buffer MaterialAverages {
	vec4 data[];
}
material_averages;

vec3 shade_hit(uint p_instance, vec3 p_hit, vec3 p_dir, float p_t) {
	vec4 a = instance_albedo.data[p_instance];
	vec3 albedo = a.rgb;
	if (a.a >= 0.0) {
		albedo *= material_averages.data[int(a.a)].rgb;
	}
	// Back off the hit along the ray, so the shadow ray starts on the side the reflection sees.
	vec3 from = p_hit - p_dir * max(0.05, p_t * 0.002);
	rayQueryEXT sq;
	rayQueryInitializeEXT(sq, tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, 0x9F /* not RTSunShadow::MASK_HIT_* */, from, 0.0, data.to_light.xyz, data.depth_ab.z);
	while (rayQueryProceedEXT(sq)) {
	}
	float lit = rayQueryGetIntersectionTypeEXT(sq, true) == gl_RayQueryCommittedIntersectionNoneEXT ? 1.0 : 0.0;
	// No normal at the hit (Metal's ray queries give no triangle data): a lit face's N.L taken as 0.7.
	return albedo * (data.sun_color.rgb * (lit * 0.7) + data.ambient.rgb);
}

float linear_depth(ivec2 p_pixel) {
	return data.depth_ab.x / (texelFetch(depth_buffer, p_pixel, 0).r + data.depth_ab.y);
}

vec3 view_position(ivec2 p_pixel, vec2 p_size) {
	vec2 ndc = (vec2(p_pixel) + 0.5) / p_size * 2.0 - 1.0;
	float z_lin = linear_depth(p_pixel);
	return vec3((ndc + data.proj.zw) * data.proj.xy * z_lin, -z_lin);
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = ivec2(data.size.xy);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	if (texelFetch(depth_buffer, pixel, 0).r <= 0.0) {
		imageStore(output_color, pixel, vec4(0.0));
		return;
	}
	vec4 nr = texelFetch(normal_roughness_buffer, pixel, 0);
	float roughness = nr.w;
	if (roughness > 0.5) {
		roughness = 1.0 - roughness;
	}
	roughness /= (127.0 / 255.0);
	if (roughness >= 0.7) {
		imageStore(output_color, pixel, vec4(0.0));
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
	vec3 geom_view = normalize(cross(dy, dx));
	if (dot(geom_view, vp) > 0.0) {
		geom_view = -geom_view;
	}
	vec3 n_view = normalize(nr.xyz * 2.0 - 1.0);
	vec3 r_view = reflect(normalize(vp), n_view);
	if (dot(r_view, geom_view) <= 0.0) {
		imageStore(output_color, pixel, vec4(0.0)); // Into the surface itself.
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
				// Rougher and farther: a blurrier mip of the last frame.
				float spread = roughness * t / max(length(vp), 1e-3) * 4.0;
				float lod = clamp(log2(1.0 + spread * fsize.y * 0.25), 0.0, data.depth_ab.w - 1.0);
				screen_color = textureLod(last_frame, uv, lod).rgb;
			}
		}
		// Before R-0427 (and on rough surfaces still): only what the last frame showed, else the sky
		// and probes (alpha 0).
		color = vec4(screen_color, 1.0) * weight;
		// Hit shading on smooth surfaces only (water, polished metal), where an object off the screen can
		// be told in the reflection; rough ones keep the look they had (a dim shaded hit in place of the
		// sky's light only darkened grass and matte plates).
		float hit_k = data.size.z * (1.0 - smoothstep(0.3, 0.45, roughness));
		if (hit_k > 0.0) {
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
			color = mix(color, vec4(mix(shaded, screen_color, seen), 1.0), hit_k);
		}
	}
	imageStore(output_color, pixel, color * data.size.w);
}
