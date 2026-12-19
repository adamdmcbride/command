#[compute]

#version 450

#VERSION_DEFINES

// Screen-space radiance cascades for Forward+ (Command Engine RT-GI prototype).
//
// Our own implementation of the method in A. Sannikov, "Radiance Cascades: A Novel Approach to
// Calculating Global Illumination" (2023), and Osborne & Sannikov, arXiv 2408.14425 (CC-BY): the
// screen is a 2D "flatland" field of emission and occluders; probes of cascade i sit every
// spacing * 2^i half-size pixels and cast 4^(i+1) rays over the distance interval
// [L0 (4^i - 1) / 3, L0 (4^(i+1) - 1) / 3]; cascades merge from the top down (bilinear in space,
// four child directions averaged per parent direction), so cascade 0 holds the radiance arriving from
// the whole screen, and the cost does not grow with the number of lights.
//
// The field is 2.5D for a top-down strategy camera:
//   emission = the light the transparent pass added over the solid picture (blasts, muzzle flashes,
//              plasma, lamp glows: the frame's emissive effects), plus the solid picture's own light
//              reflected by steep surfaces (unit sides, cliffs: one bounce; flat ground does not light
//              flat ground);
//   occluders = what stands above a ray that runs a little above the ground (world height from the
//              depth buffer), rising slowly with distance so that terrain does not block it all.
// The emission comes from the previous frame, reprojected through the world; heights and normals are
// this frame's (the pass runs after the depth prepass, like SSIL). The scene shader adds
// irradiance * albedo to the ambient light.
//
// Modes:
//   MODE_CAPTURE_OPAQUE(_MSAA): end of the opaque pass, the solid picture at half size.
//   MODE_CAPTURE_FINAL: end of the transparent pass, the emission at half size (kept for next frame).
//   MODE_FIELD: next frame, after the depth prepass: emission reprojected + world height, mip 0.
//   MODE_MIP: field mips (average), one per cascade.
//   MODE_CASCADE: one cascade, merged with the one above.
//   MODE_GATHER: per half-size pixel, cascade 0 interpolated and weighted by the normal.

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 1, binding = 0, std140) uniform Frame {
	mat4 world_to_prev_clip; // Corrected projection of the frame the emission was captured in.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); zw = half size.
	vec4 view_up; // World up in view space; w = elevation of the light that arrives (tan).
	vec4 fx; // x, y = luminance knee of the effects' light; z = effects gain; w = bounce.
	vec4 march; // x = emission per elmo; y = falloff distance (elmos); z = ray lift (elmos); w = soft height (elmos).
	vec4 misc; // x = ray rise per elmo; y = intensity; z = probe spacing (half-size pixels); w = cascade count.
	vec4 temporal; // x = of this frame's gather in the irradiance (1: nothing kept from frame to frame); y = 1: rises only.
}
frame;

layout(push_constant, std430) uniform Params {
	ivec2 size; // Output size.
	int cascade; // MODE_CASCADE: this cascade; MODE_MIP: the mip written.
	int prev_valid; // MODE_FIELD: the emission texture holds a previous frame; MODE_GATHER: the history holds one; MODE_CAPTURE_FINAL: the source is the transparents alone, premultiplied.
}
params;

float luminance(vec3 c) {
	return dot(max(c, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
}

#if defined(MODE_CAPTURE_OPAQUE) || defined(MODE_CAPTURE_OPAQUE_MSAA)

#ifdef MODE_CAPTURE_OPAQUE_MSAA
layout(set = 0, binding = 0) uniform sampler2DMS source_color;
#else
layout(set = 0, binding = 0) uniform sampler2D source_color;
#endif
layout(rgba16f, set = 0, binding = 1) uniform restrict writeonly image2D dest;

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, params.size))) {
		return;
	}
#ifdef MODE_CAPTURE_OPAQUE_MSAA
	ivec2 full = textureSize(source_color) - 1;
#else
	ivec2 full = textureSize(source_color, 0) - 1;
#endif
	vec3 c = vec3(0.0);
	for (int i = 0; i < 4; i++) {
		ivec2 q = min(p * 2 + ivec2(i & 1, i >> 1), full);
		c += texelFetch(source_color, q, 0).rgb; // (MSAA: the first sample)
	}
	imageStore(dest, p, vec4(c * 0.25, frame.misc.w)); // (alpha unused; reading frame keeps set 1 in every mode)
}

#endif

#ifdef MODE_CAPTURE_FINAL

layout(set = 0, binding = 0) uniform sampler2D source_color; // Resolved, after the transparent pass.
layout(set = 0, binding = 1) uniform sampler2D opaque; // MODE_CAPTURE_OPAQUE's.
layout(set = 0, binding = 2) uniform sampler2D normal_roughness;
layout(set = 0, binding = 3) uniform sampler2D depth_buffer;
layout(rgba16f, set = 0, binding = 4) uniform restrict writeonly image2D dest;

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, params.size))) {
		return;
	}
	ivec2 full = textureSize(source_color, 0) - 1;
	vec4 c = vec4(0.0);
	for (int i = 0; i < 4; i++) {
		c += texelFetch(source_color, min(p * 2 + ivec2(i & 1, i >> 1), full), 0);
	}
	c *= 0.25;
	ivec2 centre = min(p * 2, full);
	if (texelFetch(depth_buffer, centre, 0).r <= 0.0) { // The sky lights nothing here.
		imageStore(dest, p, vec4(0.0));
		return;
	}
	vec3 solid = texelFetch(opaque, p, 0).rgb;
	// The effects' light: what the transparent pass added. A knee on its brightness keeps the
	// unlit markers (health bars, rings) from lighting the ground; smoke only darkens, so adds none.
	vec3 added = max(c.rgb - solid * (params.prev_valid != 0 ? c.a : 1.0), vec3(0.0));
	float knee = smoothstep(frame.fx.x, frame.fx.y, luminance(added));
	vec3 emission = added * knee * frame.fx.z;
	// One bounce from steep surfaces only.
	vec3 n = normalize(texelFetch(normal_roughness, centre, 0).xyz * 2.0 - 1.0);
	vec3 n_world = vec3(dot(frame.cam_row0.xyz, n), dot(frame.cam_row1.xyz, n), dot(frame.cam_row2.xyz, n));
	float steep = clamp(1.0 - abs(n_world.y), 0.0, 1.0);
	emission += solid * steep * frame.fx.w;
	imageStore(dest, p, vec4(min(emission, vec3(1024.0)), 1.0));
}

#endif

#if defined(MODE_FIELD) || defined(MODE_CASCADE) || defined(MODE_GATHER)
float linear_depth(float d) {
	return frame.depth_ab.x / (d + frame.depth_ab.y);
}
vec3 view_from(vec2 uv, float z_lin) {
	vec2 ndc = uv * 2.0 - 1.0;
	return vec3((ndc + frame.proj.zw) * frame.proj.xy * z_lin, -z_lin);
}
vec3 to_world(vec3 v, float w) {
	vec4 h = vec4(v, w);
	return vec3(dot(frame.cam_row0, h), dot(frame.cam_row1, h), dot(frame.cam_row2, h));
}
// Elmos a half-size pixel spans at this distance.
float elmos_per_pixel(float z_lin) {
	return 2.0 * z_lin * abs(frame.proj.x) / frame.depth_ab.z;
}
#endif

#ifdef MODE_FIELD

layout(set = 0, binding = 0) uniform sampler2D depth_buffer;
layout(set = 0, binding = 1) uniform sampler2D emission; // MODE_CAPTURE_FINAL's, last frame.
layout(rgba16f, set = 0, binding = 2) uniform restrict writeonly image2D field;

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, params.size))) {
		return;
	}
	ivec2 full = textureSize(depth_buffer, 0) - 1;
	float d = texelFetch(depth_buffer, min(p * 2, full), 0).r;
	if (d <= 0.0) {
		imageStore(field, p, vec4(0.0, 0.0, 0.0, -16384.0)); // The sky: no light, blocks nothing.
		return;
	}
	vec2 uv = (vec2(p) + 0.5) / vec2(params.size);
	vec3 world = to_world(view_from(uv, linear_depth(d)), 1.0);
	vec3 e = vec3(0.0);
	if (params.prev_valid != 0) {
		vec4 clip = frame.world_to_prev_clip * vec4(world, 1.0);
		if (clip.w > 0.0) {
			vec2 prev_uv = clip.xy / clip.w * 0.5 + 0.5;
			if (all(greaterThanEqual(prev_uv, vec2(0.0))) && all(lessThanEqual(prev_uv, vec2(1.0)))) {
				e = textureLod(emission, prev_uv, 0.0).rgb;
			}
		}
	}
	imageStore(field, p, vec4(e, world.y));
}

#endif

#ifdef MODE_MIP

layout(set = 0, binding = 0) uniform sampler2D source; // The mip above (nearest).
layout(rgba16f, set = 0, binding = 1) uniform restrict writeonly image2D dest;

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, params.size))) {
		return;
	}
	ivec2 last = textureSize(source, 0) - 1;
	vec4 s = vec4(0.0);
	float ground = 0.0;
	float n = 0.0;
	for (int i = 0; i < 4; i++) {
		vec4 t = texelFetch(source, min(p * 2 + ivec2(i & 1, i >> 1), last), 0);
		s.rgb += t.rgb;
		if (t.a > -16000.0) { // Heights of the ground only (the sky would pull them down).
			ground += t.a;
			n += 1.0;
		}
	}
	imageStore(dest, p, vec4(s.rgb * 0.25, n > 0.0 ? ground / n : -16384.0 + frame.misc.w * 0.0));
}

#endif

#if defined(MODE_CASCADE) || defined(MODE_GATHER)

// Probe tiles: cascade i keeps, for each probe, a (2^(i+1))^2 tile of directions; direction
// d = y * side + x has the angle 2 pi (d + 0.5) / side^2 (screen x right, y down).
int side_of(int i) {
	return 2 << i;
}
float spacing_of(int i) {
	return frame.misc.z * float(1 << i);
}
ivec2 probes_of(int i, ivec2 half_size) {
	return (half_size + ivec2(int(spacing_of(i))) - 1) / int(spacing_of(i));
}
#endif

#ifdef MODE_CASCADE

layout(set = 0, binding = 0) uniform sampler2D field; // Mipped (linear, mipmaps).
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(set = 0, binding = 2) uniform sampler2D upper; // The cascade above (nearest); unused for the top one.
layout(rgba16f, set = 0, binding = 3) uniform restrict writeonly image2D dest;

#define PI 3.14159265359

void main() {
	ivec2 t = ivec2(gl_GlobalInvocationID.xy);
	int i = params.cascade;
	int side = side_of(i);
	ivec2 half_size = ivec2(frame.depth_ab.zw);
	ivec2 probes = probes_of(i, half_size);
	if (any(greaterThanEqual(t, probes * side))) {
		return;
	}
	ivec2 probe = t / side;
	ivec2 dir2 = t % side;
	int d = dir2.y * side + dir2.x;
	int count = side * side;
	float spacing = spacing_of(i);
	vec2 origin = (vec2(probe) + 0.5) * spacing; // Half-size pixels.
	vec2 inv_size = 1.0 / vec2(half_size);

	// The probe's ground: its height and the elmos a pixel spans there.
	vec4 here = textureLod(field, origin * inv_size, 0.0);
	float z_lin = linear_depth(textureLod(depth_buffer, origin * inv_size, 0.0).r);
	float epp = elmos_per_pixel(z_lin);
	float ground = here.a > -16000.0 ? here.a : -16384.0;

	float angle = 2.0 * PI * (float(d) + 0.5) / float(count);
	vec2 dir = vec2(cos(angle), sin(angle));
	float l0 = frame.misc.z;
	float start = l0 * (float(1 << (2 * i)) - 1.0) / 3.0;
	float len = l0 * float(1 << (2 * i));
	float mip = float(i);
	float step_px = float(1 << i);
	int steps = max(1, int(ceil(len / step_px)));
	step_px = len / float(steps);

	vec3 radiance = vec3(0.0);
	float transmit = 1.0;
	bool outside = false;
	for (int s = 0; s < steps; s++) {
		float r = start + (float(s) + 0.5) * step_px;
		vec2 x = origin + dir * r;
		if (any(lessThan(x, vec2(0.0))) || any(greaterThanEqual(x, vec2(half_size)))) {
			outside = true;
			break;
		}
		vec4 f = textureLod(field, x * inv_size, mip);
		float r_w = r * epp;
		float w = frame.march.x * step_px * epp / (1.0 + r_w / frame.march.y);
		radiance += transmit * f.rgb * min(w, 1.0);
		float ray_height = ground + frame.march.z + frame.misc.x * r_w;
		float block = clamp((f.a - ray_height) / frame.march.w, 0.0, 1.0);
		transmit *= 1.0 - block;
		if (transmit < 0.01) {
			transmit = 0.0;
			break;
		}
	}

	int top = int(frame.misc.w) - 1;
	if (i < top && transmit > 0.0 && !outside) {
		// Merge: the four child directions of the cascade above, bilinear over its probes.
		int up_side = side_of(i + 1);
		ivec2 up_probes = probes_of(i + 1, half_size);
		vec2 f = origin / spacing_of(i + 1) - 0.5;
		ivec2 base = ivec2(floor(f));
		vec2 w = f - vec2(base);
		vec4 merged = vec4(0.0);
		for (int k = 0; k < 4; k++) {
			ivec2 o = ivec2(k & 1, k >> 1);
			ivec2 q = clamp(base + o, ivec2(0), up_probes - 1);
			float bw = (o.x == 1 ? w.x : 1.0 - w.x) * (o.y == 1 ? w.y : 1.0 - w.y);
			vec4 sum = vec4(0.0);
			for (int c = 0; c < 4; c++) {
				int e = d * 4 + c;
				sum += texelFetch(upper, q * up_side + ivec2(e % up_side, e / up_side), 0);
			}
			merged += sum * 0.25 * bw;
		}
		radiance += transmit * merged.rgb;
		transmit *= merged.a;
	}
	imageStore(dest, t, vec4(radiance, transmit));
}

#endif

#ifdef MODE_GATHER

layout(set = 0, binding = 0) uniform sampler2D cascade0;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(set = 0, binding = 2) uniform sampler2D normal_roughness;
layout(rgba16f, set = 0, binding = 3) uniform restrict writeonly image2D dest;
layout(set = 0, binding = 4) uniform sampler2D history; // Last frame's irradiance; a = its linear depth.

#define PI 3.14159265359

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, params.size))) {
		return;
	}
	ivec2 half_size = params.size;
	ivec2 full = textureSize(depth_buffer, 0) - 1;
	ivec2 centre = min(p * 2, full);
	float d = texelFetch(depth_buffer, centre, 0).r;
	if (d <= 0.0) {
		imageStore(dest, p, vec4(0.0));
		return;
	}
	vec2 inv_size = 1.0 / vec2(half_size);
	float z = linear_depth(d);
	vec3 n = normalize(texelFetch(normal_roughness, centre, 0).xyz * 2.0 - 1.0);
	vec3 up = frame.view_up.xyz;
	float e = frame.view_up.w;

	// The directions of cascade 0 as they arrive here: along the ground towards the screen direction,
	// raised by the light's elevation; a surface facing the camera's ground takes their average.
	vec3 omega[4];
	float norm = 0.0;
	for (int k = 0; k < 4; k++) {
		float a = 2.0 * PI * (float(k) + 0.5) / 4.0;
		vec3 s = vec3(cos(a), -sin(a), 0.0);
		vec3 h = s - up * dot(s, up);
		h = length(h) > 1e-4 ? normalize(h) : s;
		omega[k] = normalize(h + up * e);
		norm += max(dot(up, omega[k]), 0.0);
	}

	vec2 f = (vec2(p) + 0.5) / spacing_of(0) - 0.5;
	ivec2 base = ivec2(floor(f));
	vec2 w = f - vec2(base);
	ivec2 probes = probes_of(0, half_size);
	vec3 irradiance = vec3(0.0);
	float total = 0.0;
	for (int k = 0; k < 4; k++) {
		ivec2 o = ivec2(k & 1, k >> 1);
		ivec2 q = clamp(base + o, ivec2(0), probes - 1);
		float bw = (o.x == 1 ? w.x : 1.0 - w.x) * (o.y == 1 ? w.y : 1.0 - w.y);
		// No light across an edge: probes at another depth count little.
		vec2 quv = (vec2(q) + 0.5) * spacing_of(0) * inv_size;
		float zq = linear_depth(textureLod(depth_buffer, quv, 0.0).r);
		bw *= exp(-abs(zq - z) / (0.05 * z)) + 1e-4;
		vec3 sum = vec3(0.0);
		for (int c = 0; c < 4; c++) {
			vec3 l = texelFetch(cascade0, q * 2 + ivec2(c & 1, c >> 1), 0).rgb;
			sum += l * max(dot(n, omega[c]), 0.0);
		}
		irradiance += sum * bw;
		total += bw;
	}
	irradiance = min(irradiance / max(total, 1e-4) / max(norm, 1e-4) * frame.misc.y, vec3(64.0));

	// Kept from frame to frame (RENDER-PLAN-1, R-0464): the emission comes from a jittered, half-size picture and
	// the effects' light is strongly gained, so a still scene's gather moved from frame to frame (night shimmer).
	// The last frames' irradiance, reprojected through the world, where the same surface was there (its depth
	// within 5%); a large change, a blast's light coming or going, is taken at once.
	float blend = frame.temporal.x;
	if (params.prev_valid != 0 && blend < 1.0) {
		vec2 uv = (vec2(p) + 0.5) * inv_size;
		vec4 clip = frame.world_to_prev_clip * vec4(to_world(view_from(uv, z), 1.0), 1.0);
		if (clip.w > 0.0) {
			vec2 prev_uv = clip.xy / clip.w * 0.5 + 0.5;
			if (all(greaterThanEqual(prev_uv, vec2(0.0))) && all(lessThanEqual(prev_uv, vec2(1.0)))) {
				vec4 kept = textureLod(history, prev_uv, 0.0);
				if (kept.a > 0.0 && abs(kept.a - clip.w) < 0.05 * clip.w) {
					float now_l = luminance(irradiance);
					float kept_l = luminance(kept.rgb);
					float change = abs(now_l - kept_l) / (max(now_l, kept_l) + 1e-3);
					// (temporal.y: only a rise of the light gives the history up, a blast at once; a flicker either way
					// is averaged: R-0464s night shimmer, where the effects small lights come and go a frame at a time)
					float give_up = frame.temporal.y > 0.5 ? smoothstep(1.5, 3.0, now_l / (kept_l + 1e-3)) : smoothstep(0.5, 0.9, change);
					irradiance = mix(kept.rgb, irradiance, mix(blend, 1.0, give_up));
				}
			}
		}
	}
	imageStore(dest, p, vec4(irradiance, z));
}

#endif
