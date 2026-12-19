#[compute]

#version 460

#VERSION_DEFINES

// ReSTIR GI: one-bounce diffuse indirect light with reservoir reuse (Command Engine RT-RESTIR). Written
// from Ouyang, Liu, Kettunen, Pharr and Pantaleoni 2021, "ReSTIR GI: Path resampling for real-time path
// tracing"; no code taken from any implementation.
//
//   MODE_CAPTURE (end of frame): the finished picture at half size: the light a bounce ray sees next frame.
//   MODE_TEMPORAL (half size): one cosine-weighted ray per pixel against the sun shadow's TLAS. A hit takes
//     its outgoing light from the last picture where it is on screen and not hidden (so glowing effects,
//     lit ground and fires all count); a miss or a hidden hit contributes nothing (Forward+'s ambient light
//     already has the sky). The sample (hit point, its light) starts a reservoir (target: the light's
//     luminance), joined by last frame's reservoir at the reprojected point (M capped).
//   MODE_SPATIAL (half size): neighbours' reservoirs with similar depth and normal join in (their samples
//     re-aimed from this pixel: the cosine is this pixel's, with the reconnection Jacobian's distance
//     ratio, clamped); the result is next frame's history and this frame's irradiance estimate
//     E / pi = L cos(theta) W / pi.
//   MODE_RESOLVE (half size): a depth-aware 5x5 blur, then blended over frames with the reprojected
//     result (an exponential average); the scene shader adds the result times albedo.
// Reuse is the biased kind: no visibility ray in the reuse (Ouyang et al. section 4).

#if defined(MODE_TEMPORAL)
#extension GL_EXT_ray_query : require
#endif

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0, std140) uniform Frame {
	mat4 prev_world_to_clip; // Last frame's corrected projection times view (reservoir history).
	mat4 last_picture_world_to_clip; // The captured picture's.
	mat4 world_to_clip; // This frame's.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected projection).
	vec4 depth_ab; // z_lin = x / (depth + y); z = ray length; w = frame.
	vec4 size; // xy = full size; zw = half size.
	vec4 settings; // x = temporal M cap; y = spatial neighbours; z = spatial radius (half px); w = intensity.
	vec4 settings2; // x = depth tolerance; y = normal cos; z = history valid; w = last picture valid.
	vec4 settings3; // x = temporal blend (new share); y = resolve history valid; zw = unused.
}
frame;

#define LUMA vec3(0.2126, 0.7152, 0.0722)

float linear_depth_raw(float p_depth) {
	return frame.depth_ab.x / (p_depth + frame.depth_ab.y);
}

uint pcg(uint v) {
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

float rand(inout uint r_seed) {
	r_seed = pcg(r_seed);
	return float(r_seed >> 8u) * (1.0 / 16777216.0);
}

vec2 oct_encode(vec3 n) {
	n /= abs(n.x) + abs(n.y) + abs(n.z);
	return n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
}

vec3 oct_decode(vec2 o) {
	vec3 n = vec3(o, 1.0 - abs(o.x) - abs(o.y));
	float t = max(-n.z, 0.0);
	n.xy += vec2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
	return normalize(n);
}

vec3 view_from_uv(vec2 p_uv, float p_z_lin) {
	vec2 ndc = p_uv * 2.0 - 1.0;
	return vec3((ndc + frame.proj.zw) * frame.proj.xy * p_z_lin, -p_z_lin);
}

vec3 to_world(vec3 p_view, float p_w) {
	vec4 v = vec4(p_view, p_w);
	return vec3(dot(frame.cam_row0, v), dot(frame.cam_row1, v), dot(frame.cam_row2, v));
}

#ifdef MODE_CAPTURE

layout(set = 0, binding = 1) uniform sampler2D source_color;
layout(rgba16f, set = 0, binding = 2) uniform restrict writeonly image2D dest;

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, ivec2(frame.size.zw)))) {
		return;
	}
	ivec2 full = textureSize(source_color, 0) - 1;
	vec3 c = vec3(0.0);
	for (int i = 0; i < 4; i++) {
		c += texelFetch(source_color, min(p * 2 + ivec2(i & 1, i >> 1), full), 0).rgb;
	}
	imageStore(dest, p, vec4(min(c * 0.25, vec3(1024.0)), 1.0));
}

#endif

#if defined(MODE_TEMPORAL) || defined(MODE_SPATIAL)

layout(set = 0, binding = 1) uniform sampler2D depth_buffer; // Full size.
layout(set = 0, binding = 2) uniform sampler2D normal_roughness; // Full size.
// Reservoirs (half size): A = sample point xyz, W; B = sample light rgb, M; C = receiver z, normal (oct), receiver
// world position packed is not needed (depth gives it).
layout(set = 0, binding = 3) uniform sampler2D res_a_in;
layout(set = 0, binding = 4) uniform sampler2D res_b_in;
layout(set = 0, binding = 5) uniform usampler2D res_c_in;
layout(rgba32f, set = 0, binding = 6) uniform restrict writeonly image2D res_a_out;
layout(rgba16f, set = 0, binding = 7) uniform restrict writeonly image2D res_b_out;
layout(rg32ui, set = 0, binding = 8) uniform restrict writeonly uimage2D res_c_out;

struct Sample {
	vec3 point;
	vec3 light;
};

struct Reservoir {
	Sample s;
	float w_sum;
	float m;
	float target;
};

void reservoir_add(inout Reservoir r, Sample p_s, float p_weight, float p_target, inout uint r_seed) {
	if (!(p_weight > 0.0)) {
		return;
	}
	r.w_sum += p_weight;
	if (rand(r_seed) * r.w_sum < p_weight) {
		r.s = p_s;
		r.target = p_target;
	}
}

float big_w(Reservoir r) {
	return (r.target > 0.0 && r.m > 0.0) ? r.w_sum / (r.m * r.target) : 0.0;
}

// The pixel's surface (full-size pixel of a half-size one): world position, world normal, linear depth.
bool surface(ivec2 p_half, out vec3 r_wp, out vec3 r_wn, out float r_z) {
	ivec2 full = ivec2(frame.size.xy) - 1;
	ivec2 pixel = min(p_half * 2, full);
	float d = texelFetch(depth_buffer, pixel, 0).r;
	if (d <= 0.0) {
		return false;
	}
	r_z = linear_depth_raw(d);
	vec2 uv = (vec2(pixel) + 0.5) / frame.size.xy;
	r_wp = to_world(view_from_uv(uv, r_z), 1.0);
	vec3 nv = normalize(texelFetch(normal_roughness, pixel, 0).xyz * 2.0 - 1.0);
	r_wn = normalize(to_world(nv, 0.0));
	return true;
}

#endif

#ifdef MODE_TEMPORAL

layout(set = 0, binding = 9) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 10) uniform sampler2D last_picture; // MODE_CAPTURE's.

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	ivec2 half_size = ivec2(frame.size.zw);
	if (any(greaterThanEqual(p, half_size))) {
		return;
	}
	vec3 wp, wn;
	float z;
	if (!surface(p, wp, wn, z)) {
		imageStore(res_a_out, p, vec4(0.0));
		imageStore(res_b_out, p, vec4(0.0));
		imageStore(res_c_out, p, uvec4(0u));
		return;
	}
	uint seed = pcg(uint(p.x) + pcg(uint(p.y) + pcg(uint(frame.depth_ab.w))));
	vec3 cam = vec3(frame.cam_row0.w, frame.cam_row1.w, frame.cam_row2.w);
	float footprint = length(wp - cam) * 2.0 * abs(frame.proj.y) / frame.size.w;
	vec3 origin = wp + wn * (footprint * 1.5 + 0.25);

	// The initial sample: one cosine-weighted ray (pdf cos / pi).
	vec3 bx = normalize(abs(wn.y) < 0.99 ? cross(wn, vec3(0.0, 1.0, 0.0)) : cross(wn, vec3(1.0, 0.0, 0.0)));
	vec3 by = cross(wn, bx);
	float u0 = rand(seed);
	float u1 = rand(seed) * 6.28318530718;
	float rr = sqrt(u0);
	vec3 dir = normalize(bx * (rr * cos(u1)) + by * (rr * sin(u1)) + wn * sqrt(max(0.0, 1.0 - u0)));
	float cos_theta = max(dot(dir, wn), 1e-4);

	Reservoir r;
	r.s.point = vec3(0.0);
	r.s.light = vec3(0.0);
	r.w_sum = 0.0;
	r.m = 0.0;
	r.target = 0.0;

	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, tlas, gl_RayFlagsOpaqueEXT, 0x01, origin, 0.0, dir, frame.depth_ab.z); // Visible casters (RTSunShadow::MASK_*)
	while (rayQueryProceedEXT(rq)) {
	}
	if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT && frame.settings2.w > 0.5) {
		vec3 hit = origin + dir * rayQueryGetIntersectionTEXT(rq, true);
		// On screen now and the nearest thing there: its light from the last picture.
		vec4 now = frame.world_to_clip * vec4(hit, 1.0);
		if (now.w > 0.0) {
			vec2 uv = now.xy / now.w * 0.5 + 0.5;
			if (all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)))) {
				float z_seen = linear_depth_raw(textureLod(depth_buffer, uv, 0.0).r);
				if (abs(z_seen - now.w) < 0.03 * now.w + 1.0) {
					vec4 last = frame.last_picture_world_to_clip * vec4(hit, 1.0);
					vec2 luv = last.xy / last.w * 0.5 + 0.5;
					if (last.w > 0.0 && all(greaterThan(luv, vec2(0.0))) && all(lessThan(luv, vec2(1.0)))) {
						Sample s;
						s.point = hit;
						s.light = textureLod(last_picture, luv, 0.0).rgb;
						float t = dot(s.light, LUMA);
						// RIS weight: target / source pdf (cos / pi); the cosine stays in the integrand.
						reservoir_add(r, s, t / (cos_theta / 3.14159265359), t, seed);
					}
				}
			}
		}
	}
	r.m = 1.0;

	// Temporal reuse.
	if (frame.settings2.z > 0.5) {
		vec4 clip = frame.prev_world_to_clip * vec4(wp, 1.0);
		if (clip.w > 0.0) {
			vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
			ivec2 q = ivec2(floor(uv * frame.size.zw));
			if (all(greaterThanEqual(q, ivec2(0))) && all(lessThan(q, half_size))) {
				uvec2 c = texelFetch(res_c_in, q, 0).xy;
				float zq = uintBitsToFloat(c.x);
				vec3 nq = oct_decode(unpackSnorm2x16(c.y));
				if (zq > 0.0 && abs(zq - clip.w) < frame.settings2.x * clip.w && dot(nq, wn) > frame.settings2.y) {
					vec4 a = texelFetch(res_a_in, q, 0);
					vec4 b = texelFetch(res_b_in, q, 0);
					float m = min(b.w, frame.settings.x);
					Sample s;
					s.point = a.xyz;
					s.light = b.rgb;
					// Below the surface from here: no light this way.
					if (dot(s.point - wp, wn) > 0.0) {
						float t = dot(s.light, LUMA);
						reservoir_add(r, s, t * a.w * m, t, seed);
					}
					r.m += m;
				}
			}
		}
	}

	imageStore(res_a_out, p, vec4(r.s.point, big_w(r)));
	imageStore(res_b_out, p, vec4(r.s.light, r.m));
	imageStore(res_c_out, p, uvec4(floatBitsToUint(z), packSnorm2x16(oct_encode(wn)), 0u, 0u));
}

#endif

#ifdef MODE_SPATIAL

layout(rgba16f, set = 0, binding = 9) uniform restrict writeonly image2D irradiance; // E / pi (half size).

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	ivec2 half_size = ivec2(frame.size.zw);
	if (any(greaterThanEqual(p, half_size))) {
		return;
	}
	vec3 wp, wn;
	float z;
	if (!surface(p, wp, wn, z)) {
		imageStore(res_a_out, p, vec4(0.0));
		imageStore(res_b_out, p, vec4(0.0));
		imageStore(res_c_out, p, uvec4(0u));
		imageStore(irradiance, p, vec4(0.0));
		return;
	}
	uint seed = pcg(uint(p.x) * 7u + pcg(uint(p.y) + pcg(uint(frame.depth_ab.w) ^ 0x5bd1e995u)));
	Reservoir r;
	r.s.point = vec3(0.0);
	r.s.light = vec3(0.0);
	r.w_sum = 0.0;
	r.m = 0.0;
	r.target = 0.0;
	{
		vec4 a = texelFetch(res_a_in, p, 0);
		vec4 b = texelFetch(res_b_in, p, 0);
		Sample s;
		s.point = a.xyz;
		s.light = b.rgb;
		float t = dot(s.light, LUMA);
		reservoir_add(r, s, t * a.w * b.w, t, seed);
		r.m += b.w;
	}
	int neighbours = int(frame.settings.y);
	float radius = frame.settings.z;
	float angle = rand(seed) * 6.28318530718;
	for (int k = 0; k < neighbours; k++) {
		float a_k = angle + float(k) * 2.39996323;
		float rk = radius * sqrt((float(k) + rand(seed)) / float(max(neighbours, 1)));
		ivec2 q = clamp(p + ivec2(round(vec2(cos(a_k), sin(a_k)) * max(rk, 1.0))), ivec2(0), half_size - 1);
		if (q == p) {
			continue;
		}
		uvec2 c = texelFetch(res_c_in, q, 0).xy;
		float zq = uintBitsToFloat(c.x);
		vec3 nq = oct_decode(unpackSnorm2x16(c.y));
		if (zq <= 0.0 || abs(zq - z) > frame.settings2.x * z || dot(nq, wn) < frame.settings2.y) {
			continue;
		}
		vec4 a = texelFetch(res_a_in, q, 0);
		vec4 b = texelFetch(res_b_in, q, 0);
		if (a.w <= 0.0) {
			r.m += b.w;
			continue;
		}
		Sample s;
		s.point = a.xyz;
		s.light = b.rgb;
		vec3 to_s = s.point - wp;
		if (dot(to_s, wn) <= 0.0) {
			r.m += b.w;
			continue;
		}
		// The reconnection Jacobian's distance ratio (the sample's own cosine is unknown: no hit normal).
		vec3 wq;
		vec3 wnq;
		float zq2;
		float jacobian = 1.0;
		if (surface(q, wq, wnq, zq2)) {
			float dq = length(s.point - wq);
			float dc = length(to_s);
			jacobian = clamp((dq * dq) / max(dc * dc, 1e-6), 0.1, 10.0);
		}
		float t = dot(s.light, LUMA);
		reservoir_add(r, s, t * a.w * b.w * jacobian, t, seed);
		r.m += b.w;
	}
	float w = big_w(r);
	imageStore(res_a_out, p, vec4(r.s.point, w));
	imageStore(res_b_out, p, vec4(r.s.light, min(r.m, frame.settings.x)));
	imageStore(res_c_out, p, uvec4(floatBitsToUint(z), packSnorm2x16(oct_encode(wn)), 0u, 0u));

	vec3 e = vec3(0.0);
	if (w > 0.0) {
		vec3 l = normalize(r.s.point - wp);
		e = r.s.light * max(dot(l, wn), 0.0) * w * (frame.settings.w / 3.14159265359);
	}
	imageStore(irradiance, p, vec4(min(e, vec3(256.0)), 1.0));
}

#endif

#ifdef MODE_RESOLVE

layout(set = 0, binding = 1) uniform sampler2D depth_buffer; // Full size.
layout(set = 0, binding = 2) uniform sampler2D source; // MODE_SPATIAL's irradiance.
layout(set = 0, binding = 3) uniform sampler2D history; // Last frame's resolved light; a: its linear depth.
layout(set = 0, binding = 4) uniform usampler2D res_c; // This frame's receiver depth and normal.
layout(rgba16f, set = 0, binding = 6) uniform restrict writeonly image2D dest;

void main() {
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	ivec2 half_size = ivec2(frame.size.zw);
	if (any(greaterThanEqual(p, half_size))) {
		return;
	}
	uvec2 cc = texelFetch(res_c, p, 0).xy;
	float zc = uintBitsToFloat(cc.x);
	if (zc <= 0.0) {
		imageStore(dest, p, vec4(0.0));
		return;
	}
	vec3 nc = oct_decode(unpackSnorm2x16(cc.y));
	vec3 sum = vec3(0.0);
	float weight = 0.0;
	for (int y = -2; y <= 2; y++) {
		for (int x = -2; x <= 2; x++) {
			ivec2 q = p + ivec2(x, y);
			if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, half_size))) {
				continue;
			}
			uvec2 c = texelFetch(res_c, q, 0).xy;
			float zq = uintBitsToFloat(c.x);
			float wn = max(0.0, dot(oct_decode(unpackSnorm2x16(c.y)), nc));
			float w = exp(-float(x * x + y * y) * 0.2) * max(0.0, 1.0 - abs(zq - zc) / (zc * 0.03 + 0.05)) * wn * wn;
			sum += texelFetch(source, q, 0).rgb * w;
			weight += w;
		}
	}
	vec3 now = weight > 0.0 ? sum / weight : vec3(0.0);
	vec3 result = now;
	if (frame.settings3.y > 0.5) {
		ivec2 full = ivec2(frame.size.xy) - 1;
		vec2 uv = (vec2(min(p * 2, full)) + 0.5) / frame.size.xy;
		vec3 wp = to_world(view_from_uv(uv, zc), 1.0);
		vec4 clip = frame.prev_world_to_clip * vec4(wp, 1.0);
		if (clip.w > 0.0) {
			vec2 puv = clip.xy / clip.w * 0.5 + 0.5;
			ivec2 q = ivec2(floor(puv * frame.size.zw));
			if (all(greaterThanEqual(q, ivec2(0))) && all(lessThan(q, half_size))) {
				vec4 old = texelFetch(history, q, 0);
				if (old.a > 0.0 && abs(old.a - clip.w) < frame.settings2.x * clip.w) {
					result = mix(old.rgb, now, frame.settings3.x);
				}
			}
		}
	}
	imageStore(dest, p, vec4(result, zc));
}

#endif
