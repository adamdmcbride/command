// id Tech 2 maps (IBSP 38 in a PACK archive) read from the player's own game files, as a mesh, its lights and a start.
#include "light_slice.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/rd_acceleration_structure_geometry.hpp>
#include <godot_cpp/classes/rd_acceleration_structure_instance.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

using namespace godot;

struct BspMap;
extern "C" {
BspMap *cbsp_open(const char *pak, const char *map, float scale);
void cbsp_free(BspMap *);
void cbsp_counts(const BspMap *, size_t *out);
void cbsp_vertices(const BspMap *, float *positions, float *normals, float *uvs);
size_t cbsp_starts(const BspMap *, float *out);
size_t cbsp_texels(const BspMap *, uint32_t *out);
void cbsp_lightmap_uvs(const BspMap *, float *out);
void cbsp_lightmap(const BspMap *, uint32_t *size, uint8_t *out);
void cbsp_indices(const BspMap *, uint32_t *out);
void cbsp_batch(const BspMap *, size_t i, int64_t *out, uint8_t *name, size_t room);
bool cbsp_texture(BspMap *, size_t i, uint32_t *size, uint8_t *out);
void cbsp_light(const BspMap *, size_t i, float *out);
size_t cbsp_sky(const BspMap *, float *out, int32_t *value);
size_t cbsp_visible_tiles(const BspMap *, float x, float y, float z, uint8_t *out, size_t count);
}

namespace {
const int64_t SURF_LIGHT = 0x1, SURF_WARP = 0x8, SURF_TRANS33 = 0x10, SURF_TRANS66 = 0x20;

/// Each thread re-lights one lightmap texel: for every lamp in reach and in front of the wall, one shadow ray, and
/// Quake II's own falloff (the lamp's number less the distance, in map units, times the cosine). On the first pass
/// round the map it keeps what the map's own lightmap holds beyond that (light from glowing surfaces, and bounces):
/// afterwards the texel is the traced lamps plus that rest, so an unchanged map looks as its maker lit it, and a lamp
/// that moves, dims or goes out is followed as the slice comes round.
/// With `path` set there is no calibration: the rest is path traced instead. Each visit sends `bounce_rays`
/// cosine-weighted rays from the texel; one that meets a glowing surface takes its light, one that meets a wall takes
/// that wall's colour times its own current light (so bounces add up over passes), and the texel keeps a running
/// average. Nothing of the map's own lightmap is kept once the passes have come round.
const char *TRACE = R"(
#version 460
#extension GL_EXT_ray_query : require
layout(local_size_x = 64) in;
layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1, std430) restrict readonly buffer Texels { vec4 texels[]; };
layout(set = 0, binding = 2, std430) restrict readonly buffer Lamps { vec4 lamps[]; };
layout(set = 0, binding = 3, rgba8) uniform restrict image2D light;
layout(set = 0, binding = 4, std430) restrict buffer Rest { vec4 rest[]; }; // per texel, full precision
// Per solid triangle (the acceleration structure's primitive order), 4 vec4: its corners' lightmap texel
// coordinates (3 x 2), its glow, its normal, its colour.
layout(set = 0, binding = 5, std430) restrict readonly buffer Triangles { vec4 triangles[]; };
// Counts of what bounce rays met: nothing, the back of a wall, a glowing surface, a wall (for checking).
layout(set = 0, binding = 6, std430) restrict buffer Seen { uint seen[]; };
// Glowing triangles, as lights to aim at, 4 vec4 each: corner 0 and area (metres), corner 1, corner 2, light
// (colour times Quake II's value).
layout(set = 0, binding = 7, std430) restrict readonly buffer Glows { vec4 glows[]; };
// This frame's texels near the camera (the first near_count of the slice), and per texel its kept glow sample.
// Path lighting stages one packed output per invocation in the second half.
layout(set = 0, binding = 8, std430) restrict buffer Order { uint order[]; };
layout(set = 0, binding = 9, std430) restrict buffer Reservoir { vec4 reservoir[]; };
// Per atlas texel, the traced texel there plus 1 (0: none), for filtering among neighbours.
layout(set = 0, binding = 10, std430) restrict readonly buffer Where { uint where[]; };
layout(push_constant, std430) uniform Params {
	uint first;
	uint count;
	uint texel_count;
	uint lamp_count;
	float units; // map units per metre
	uint calibrate; // 1 on the first pass round: keep the map's own light beyond the traced lamps
	uint frame;
	uint path; // 1: gather from previous history, 2: publish after the compute barrier
	uint bounce_rays;
	float glow_scale; // a glowing surface's light per unit of its map value
	float keep; // how much of the running average a new estimate leaves
	uint glow_count;
	uint flags; // 1: low-discrepancy, 2: kept glow, 4: bounce filter, 8: unchanged direct lighting
	uint near_count;
	uint candidates;
	uint atlas_size; // width | height << 16
} params;

uint pcg(uint v) {
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

// Three random numbers for sample `n` of texel `i` in stream `stream`: with flag 1, a rotated R2 / golden-ratio
// low-discrepancy sequence (successive visits fill the square evenly); otherwise PCG.
vec3 draw3(uint i, uint n, uint stream, inout uint seed) {
	if ((params.flags & 1u) != 0u) {
		uint h1 = pcg(i * 8u + stream * 2u + 1u), h2 = pcg(h1);
		vec3 rot = vec3(float(h1 & 0xffffu), float(h1 >> 16), float(h2 & 0xffffu)) / 65536.0;
		// R3 in fixed point, so it stays exact however many visits there have been.
		uvec3 q = n * uvec3(3518319155u, 2882110345u, 2360945575u);
		return fract(rot + vec3(q >> 8u) / 16777216.0);
	}
	seed = pcg(seed);
	uint s2 = pcg(seed);
	seed = s2;
	return vec3(float(s2 >> 8) / 16777216.0, float(pcg(s2 ^ 0x9e3779b9u) & 0xffffu) / 65536.0, float(pcg(s2 + 1u) >> 16) / 65536.0);
}

// A glowing triangle picked by power, from the running sums in each triangle's second corner.
uint pick_glow(float u) {
	uint lo = 0u, hi = params.glow_count - 1u;
	while (lo < hi) {
		uint mid = (lo + hi) / 2u;
		if (glows[mid * 4u + 1u].w <= u) {
			lo = mid + 1u;
		} else {
			hi = mid;
		}
	}
	return lo;
}

vec3 glow_point(uint g, vec2 st) {
	float s1 = st.x, s2 = st.y;
	if (s1 + s2 > 1.0) {
		s1 = 1.0 - s1;
		s2 = 1.0 - s2;
	}
	vec4 c0 = glows[g * 4u], c1 = glows[g * 4u + 1u], c2 = glows[g * 4u + 2u];
	return c0.xyz + (c1.xyz - c0.xyz) * s1 + (c2.xyz - c0.xyz) * s2;
}

// Light from point `st` of glowing triangle g at texel position p with normal n, before shadowing (rgb), and one
// over the chance density of having picked that point (w; 0 if it faces away). In map units, as Quake II's lighting
// tool counted: value x area x cosines / distance squared.
vec4 glow_light(uint g, vec2 st, vec3 p, vec3 n) {
	vec4 c0 = glows[g * 4u], c1 = glows[g * 4u + 1u], c2 = glows[g * 4u + 2u];
	vec3 to = glow_point(g, st) - p;
	float d2 = dot(to, to);
	float dist = sqrt(d2);
	vec3 dir = to / max(dist, 1e-4);
	vec3 nl = normalize(cross(c1.xyz - c0.xyz, c2.xyz - c0.xyz));
	float cos_t = dot(n, dir), cos_l = abs(dot(nl, dir));
	if (cos_t <= 0.0 || dist < 0.02) {
		return vec4(0.0);
	}
	float u2 = params.units * params.units;
	vec3 f = glows[g * 4u + 3u].rgb * (u2 * cos_t * cos_l / (3.14159265 * max(d2 * u2, 16.0) * 255.0)) * params.glow_scale;
	return vec4(f, c0.w / max(c2.w, 1e-12));
}

bool glow_visible(uint g, vec2 st, vec3 p) {
	vec3 to = glow_point(g, st) - p;
	float dist = length(to);
	if (dist < 0.04) {
		return false;
	}
	rayQueryEXT q;
	rayQueryInitializeEXT(q, tlas, gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT, 0xFFu, p, 0.0, to / dist, dist - 0.02);
	while (rayQueryProceedEXT(q)) {
	}
	return rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT;
}

vec3 direct_light(vec4 a, vec3 n) {
	vec3 sum = vec3(0.0);
	for (uint j = 0u; j < params.lamp_count; j++) {
		vec4 l = lamps[j * 2u];
		vec3 d = l.xyz - a.xyz;
		float dist = length(d);
		if (dist >= l.w || dist < 1e-4) {
			continue;
		}
		vec3 dir = d / dist;
		float ndl = dot(n, dir);
		if (ndl <= 0.0) {
			continue;
		}
		rayQueryEXT q;
		rayQueryInitializeEXT(q, tlas, gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT, 0xFFu, a.xyz, 0.0, dir, dist - 0.02);
		while (rayQueryProceedEXT(q)) {
		}
		if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
			sum += lamps[j * 2u + 1u].rgb * ((l.w - dist) * params.units * ndl);
		}
	}
	return sum / 255.0;
}

void main() {
	uint k = gl_GlobalInvocationID.x;
	if (k >= params.count) {
		return;
	}
	uint i = k < params.near_count ? order[k] : (params.first + k - params.near_count) % params.texel_count;
	vec4 a = texels[i * 2u];
	vec3 n = texels[i * 2u + 1u].xyz;
	uint at = floatBitsToUint(a.w);
	ivec2 texel = ivec2(at & 0xffffu, at >> 16);
	uint pending = params.texel_count + k;
	if (params.path == 2u) {
		rest[i] = rest[pending];
		imageStore(light, texel, unpackUnorm4x8(order[pending]));
		return;
	}
	vec4 history = rest[i];
	// Geometry, normals and units are fixed for this trace. A black sample
	// is valid too. Only a committed visit can supply direct RGB.
	bool reuse = (params.flags & 8u) != 0u && history.w > 0.0;
	vec3 direct = reuse ? vec3(reservoir[i * 2u].x, reservoir[i * 2u + 1u].zw) : direct_light(a, n);
	if (params.calibrate != 0u) {
		history = vec4(max(imageLoad(light, texel).rgb - direct, vec3(0.0)), 1.0);
		rest[i] = history;
	} else if (params.path != 0u) {
		vec3 t = normalize(abs(n.y) < 0.9 ? cross(n, vec3(0.0, 1.0, 0.0)) : cross(n, vec3(1.0, 0.0, 0.0)));
		vec3 b = cross(n, t);
		uint seed = pcg(i ^ pcg(params.frame));
		vec4 before = history;
		// Visits so far, the sample index for the low-discrepancy sequence; past the average's cap it carries on by frame.
		uint visit = before.w < 65535.0 ? uint(before.w) : 65535u + params.frame;
		// Preserve the actual direct RGB in spare reservoir fields. A local
		// lighting change shortens bounce history without restarting sampling.
		vec4 r0 = reservoir[i * 2u], r1 = reservoir[i * 2u + 1u];
		vec3 previous_direct = vec3(r0.x, r1.zw);
		vec3 gathered = vec3(0.0);
		if (params.glow_count > 0u && (params.flags & 2u) != 0u) {
			// ReSTIR-style: several unshadowed glow candidates, resampled together with the texel's kept sample, then
			// one shadow ray for the winner. The kept sample carries over between visits.
			uint chosen = uint(r1.y);
			vec2 chosen_st = r0.yz;
			float chosen_p = 0.0, wsum = 0.0, m = 0.0;
			if (r1.x > 0.0 && chosen < params.glow_count) {
				vec3 f = glow_light(chosen, chosen_st, a.xyz, n).rgb;
				chosen_p = dot(f, vec3(1.0 / 3.0));
				m = min(r1.x, 20.0 * float(params.candidates));
				wsum = chosen_p * r0.w * m;
			}
			for (uint c = 0u; c < params.candidates; c++) {
				vec3 u = draw3(i, visit * params.candidates + c, 0u, seed);
				uint g = pick_glow(u.x);
				vec2 st = u.yz;
				vec4 f = glow_light(g, st, a.xyz, n);
				float p_hat = dot(f.rgb, vec3(1.0 / 3.0));
				float w = p_hat * f.w; // f.w: 1 / source chance density
				wsum += w;
				m += 1.0;
				seed = pcg(seed);
				if (w > 0.0 && float(seed & 0xffffffu) / 16777216.0 * wsum < w) {
					chosen = g;
					chosen_st = st;
					chosen_p = p_hat;
				}
			}
			float big_w = chosen_p > 0.0 ? wsum / (m * chosen_p) : 0.0;
			// The kept sample keeps its weight without the shadow test (so reuse stays unbiased); only what this visit
			// gathers is shadowed.
			if (big_w > 0.0 && glow_visible(chosen, chosen_st, a.xyz)) {
				atomicAdd(seen[2], 1u);
				gathered += glow_light(chosen, chosen_st, a.xyz, n).rgb * big_w * float(params.bounce_rays);
			}
			r0.yzw = vec3(chosen_st, big_w);
			r1.xy = vec2(m, float(chosen)); // a triangle number, exact as a float below 2^24
		}
		for (uint r = 0u; r < params.bounce_rays && params.glow_count > 0u && (params.flags & 2u) == 0u; r++) {
			// Light from a glowing surface, aimed at: a random point on a glowing triangle picked by power (area
			// times light), so a few huge sky triangles are not left to rare picks that each carry a huge weight.
			vec3 u = draw3(i, visit * params.bounce_rays + r, 0u, seed);
			uint g = pick_glow(u.x);
			vec4 f = glow_light(g, u.yz, a.xyz, n);
			if (f.w > 0.0 && glow_visible(g, u.yz, a.xyz)) {
				atomicAdd(seen[2], 1u);
				gathered += f.rgb * f.w;
			}
		}
		for (uint r = 0u; r < params.bounce_rays; r++) {
			vec3 u = draw3(i, visit * params.bounce_rays + r, 1u, seed);
			float u1 = u.x, u2 = u.y;
			float radius = sqrt(u1), phi = 6.2831853 * u2;
			vec3 dir = normalize(t * (radius * cos(phi)) + b * (radius * sin(phi)) + n * sqrt(max(1.0 - u1, 0.0)));
			rayQueryEXT q;
			rayQueryInitializeEXT(q, tlas, gl_RayFlagsOpaqueEXT, 0xFFu, a.xyz, 0.0, dir, 256.0);
			while (rayQueryProceedEXT(q)) {
			}
			if (rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionTriangleEXT) {
				atomicAdd(seen[0], 1u);
				continue;
			}
			uint tri = uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true));
			vec4 corners = triangles[tri * 4u], more = triangles[tri * 4u + 1u];
			if (dot(dir, triangles[tri * 4u + 2u].xyz) >= 0.0) {
				atomicAdd(seen[1], 1u);
				continue; // the back of a wall: outside the map
			}
			vec3 colour = triangles[tri * 4u + 3u].rgb;
			if (more.z != 0.0) {
				continue; // glowing (taken by the samples above), or a sky that gives no light
			}
			vec2 w = rayQueryGetIntersectionBarycentricsEXT(q, true);
			vec2 uv = corners.xy * (1.0 - w.x - w.y) + corners.zw * w.x + more.xy * w.y;
			atomicAdd(seen[3], 1u);
			// What leaves the wall: its colour times its light, doubled as the walls are drawn.
			gathered += colour * 2.0 * imageLoad(light, ivec2(uv)).rgb;
		}
		vec3 estimate = gathered / float(max(params.bounce_rays, 1u));
		// A running average: the first visits average evenly, later ones keep `keep` of what was there.
		float take = max(1.0 - params.keep, 1.0 / (before.w + 1.0));
		vec3 delta = abs(previous_direct - direct);
		float change = max(delta.r, max(delta.g, delta.b));
		take = max(take, 0.5 * smoothstep(0.03, 0.25, change));
		reservoir[i * 2u] = vec4(direct.r, r0.yzw);
		reservoir[i * 2u + 1u] = vec4(r1.xy, direct.gb);
		history = vec4(mix(before.rgb, estimate, take), min(before.w + 1.0, 65535.0));
		rest[pending] = history;
	}
	vec3 shown = history.rgb;
	if ((params.flags & 4u) != 0u) {
		// Edge-aware: the bounce light averaged with its neighbours on the same face, each weighted down as its light
		// differs (so shadow edges in the bounce light stay). Direct lamp light is never blurred.
		uint face = floatBitsToUint(texels[i * 2u + 1u].w);
		float l0 = dot(shown, vec3(1.0 / 3.0));
		vec3 sum = shown;
		float weight = 1.0;
		for (int y = -1; y <= 1; y++) {
			for (int x = -1; x <= 1; x++) {
				if (x == 0 && y == 0) continue;
				ivec2 o = texel + ivec2(x, y);
				int aw = int(params.atlas_size & 0xffffu), ah = int(params.atlas_size >> 16);
				if (o.x < 0 || o.y < 0 || o.x >= aw || o.y >= ah) continue;
				uint j = where[uint(o.y * aw + o.x)];
				if (j == 0u || j > params.texel_count || floatBitsToUint(texels[(j - 1u) * 2u + 1u].w) != face) continue;
				vec4 rj = rest[j - 1u];
				if (rj.w <= 0.0) continue; // never visited yet
				vec3 r = rj.rgb;
				float dl = (dot(r, vec3(1.0 / 3.0)) - l0) / max(l0, 0.02);
				float w = (x == 0 || y == 0 ? 0.5 : 0.25) * exp(-dl * dl * 4.0);
				sum += r * w;
				weight += w;
			}
		}
		shown = sum / weight;
	}
	vec4 result = vec4(min(direct + shown, vec3(1.0)), 1.0);
	if (params.path == 1u) order[pending] = packUnorm4x8(result);
	else imageStore(light, texel, result);
}
)";


/// Light for things that move (they have no lightmap): a grid of probes through the map, a slice re-lit each frame.
/// Each probe keeps its incoming light as order-1 spherical harmonics (four RGB coefficients, one image each, the
/// grid's z slices side by side along x):
/// every lamp in reach that it sees (a shadow ray), and `rays` rays round it that take what the walls they meet
/// show (their colour times their traced light) or what glowing surfaces give. A running average, as the lightmap.
const char *PROBES = R"(
#version 460
#extension GL_EXT_ray_query : require
layout(local_size_x = 64) in;
layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1, std430) restrict readonly buffer Lamps { vec4 lamps[]; };
layout(set = 0, binding = 2, rgba8) uniform restrict readonly image2D light;
layout(set = 0, binding = 3, std430) restrict readonly buffer Triangles { vec4 triangles[]; };
layout(set = 0, binding = 4, rgba16f) uniform restrict image2D sh0;
layout(set = 0, binding = 5, rgba16f) uniform restrict image2D sh1;
layout(set = 0, binding = 6, rgba16f) uniform restrict image2D sh2;
layout(set = 0, binding = 7, rgba16f) uniform restrict image2D sh3;
layout(push_constant, std430) uniform Params {
	vec4 origin; // w: spacing (metres)
	uvec4 dims; // w: first probe of this slice
	uint count, lamp_count, rays, frame;
	float units, keep, glow_scale, pad;
} p;

uint pcg(uint v) {
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

void main() {
	uint k = gl_GlobalInvocationID.x;
	uint total = p.dims.x * p.dims.y * p.dims.z;
	if (k >= p.count) {
		return;
	}
	uint idx = (p.dims.w + k) % total;
	ivec3 at = ivec3(idx % p.dims.x, (idx / p.dims.x) % p.dims.y, idx / (p.dims.x * p.dims.y));
	vec3 pos = p.origin.xyz + (vec3(at) + 0.5) * p.origin.w;
	vec3 c0 = vec3(0.0), cx = vec3(0.0), cy = vec3(0.0), cz = vec3(0.0);
	const float Y0 = 0.282095, Y1 = 0.488603, PI = 3.14159265;
	// Lamps, as deltas: what a wall facing the lamp would get (Quake II's falloff), times pi (see the walls below).
	for (uint j = 0u; j < p.lamp_count; j++) {
		vec4 l = lamps[j * 2u];
		vec3 d = l.xyz - pos;
		float dist = length(d);
		if (dist >= l.w || dist < 1e-3) {
			continue;
		}
		vec3 dir = d / dist;
		rayQueryEXT q;
		rayQueryInitializeEXT(q, tlas, gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT, 0xFFu, pos, 0.0, dir, dist - 0.02);
		while (rayQueryProceedEXT(q)) {
		}
		if (rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
			continue;
		}
		vec3 v = lamps[j * 2u + 1u].rgb * ((l.w - dist) * p.units / 255.0) * PI;
		c0 += v * Y0;
		cx += v * (Y1 * dir.x);
		cy += v * (Y1 * dir.y);
		cz += v * (Y1 * dir.z);
	}
	// Rays round the probe (a spherical Fibonacci set, turned differently each visit). A wall shows its colour times
	// twice its light, as the walls are drawn; a glowing surface its colour times its value.
	uint seed = pcg(idx ^ pcg(p.frame));
	float turn = float(seed & 0xffffu) / 65536.0;
	uint back = 0u, miss = 0u;
	float w = 4.0 * PI / float(max(p.rays, 1u));
	for (uint r = 0u; r < p.rays; r++) {
		float z = 1.0 - (float(r) + fract(turn * 7.0 + 0.5)) * 2.0 / float(p.rays);
		float phi = 2.39996323 * float(r) + 6.2831853 * turn;
		float s = sqrt(max(1.0 - z * z, 0.0));
		vec3 dir = vec3(s * cos(phi), z, s * sin(phi));
		rayQueryEXT q;
		rayQueryInitializeEXT(q, tlas, gl_RayFlagsOpaqueEXT, 0xFFu, pos, 0.0, dir, 256.0);
		while (rayQueryProceedEXT(q)) {
		}
		if (rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionTriangleEXT) {
			miss++; // the sky is in the scene, so inside a sealed map nothing misses: this probe is outside it
			continue;
		}
		uint tri = uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true));
		if (dot(dir, triangles[tri * 4u + 2u].xyz) >= 0.0) {
			back++;
			continue;
		}
		vec4 corners = triangles[tri * 4u], more = triangles[tri * 4u + 1u];
		vec3 colour = triangles[tri * 4u + 3u].rgb;
		vec3 radiance;
		if (more.z > 0.0) {
			radiance = colour * (more.z * 10000.0 * p.glow_scale / 255.0);
		} else if (more.z < 0.0) {
			continue; // a sky that gives no light
		} else {
			vec2 b = rayQueryGetIntersectionBarycentricsEXT(q, true);
			vec2 uv = corners.xy * (1.0 - b.x - b.y) + corners.zw * b.x + more.xy * b.y;
			radiance = colour * 2.0 * imageLoad(light, ivec2(uv)).rgb;
		}
		c0 += radiance * (Y0 * w);
		cx += radiance * (Y1 * dir.x * w);
		cy += radiance * (Y1 * dir.y * w);
		cz += radiance * (Y1 * dir.z * w);
	}
	// A probe that sees mostly the backs of walls, or nothing, is inside a wall or outside the map: it keeps nothing
	// (alpha and light 0), so what samples it can leave it out.
	float inside = (back + miss) * 2u > p.rays ? 0.0 : 1.0;
	c0 *= inside;
	cx *= inside;
	cy *= inside;
	cz *= inside;
	ivec2 at2 = ivec2(at.x + at.z * int(p.dims.x), at.y);
	vec4 o0 = imageLoad(sh0, at2);
	float take = o0.a > 0.0 && inside > 0.0 ? 1.0 - p.keep : 1.0;
	imageStore(sh0, at2, vec4(mix(o0.rgb, c0, take), inside));
	imageStore(sh1, at2, vec4(mix(imageLoad(sh1, at2).rgb, cx, take), inside));
	imageStore(sh2, at2, vec4(mix(imageLoad(sh2, at2).rgb, cy, take), inside));
	imageStore(sh3, at2, vec4(mix(imageLoad(sh3, at2).rgb, cz, take), inside));
}
)";
} // namespace

namespace path_light {
float share = 1; // of its per-frame budget: less on a machine that is too slow (binding/command_steady.cpp)
bool active = false;
}

namespace {
PackedByteArray bytes_of(const void *data, size_t size) {
	PackedByteArray out;
	out.resize(int64_t(size));
	memcpy(out.ptrw(), data, size);
	return out;
}
}

class CommandBsp : public RefCounted {
	GDCLASS(CommandBsp, RefCounted);

	BspMap *map = nullptr;
	float scale = 1.0f / 32.0f;

	// The traced lightmap (see trace_start).
	RID vertices, indices, blas, tlas, texel_buffer, lamp_buffer, rest_buffer, triangle_buffer, seen_buffer, glow_buffer, light, shader, pipeline, uniforms, order_buffer, reservoir_buffer, where_buffer;
	uint32_t glow_count = 0, sky_triangles = 0;
	bool path = false;
	uint32_t frame = 0, bounce_rays = 2;
	float glow_scale = 1.0f, keep = 0.95f;
	uint32_t flags = 0, candidates = 8, atlas_size = 0;
	// Near-first: this share of each slice goes to texels near the camera, cycled from a pool rebuilt as it moves.
	float near_share = 0.0f;
	Vector3 view_at;
	bool view_set = false;
	std::vector<float> texel_at; // per texel, its position (metres)
	std::vector<uint32_t> texel_tile; // per texel, its lightmap tile (face)
	std::vector<uint8_t> tile_seen; // per tile, whether the map's own visibility data lets the camera see it
	std::vector<uint32_t> near_pool, near_order;
	Vector3 pool_at;
	uint32_t near_cursor = 0, pool_frame = 0;
	uint32_t texel_count = 0, lamp_count = 0, cursor = 0;
	uint64_t traced_total = 0; // texels re-lit since trace_start: the first texel_count calibrate
	path_light::LampEdits edits;
	std::vector<float> lamp_data; // staging: per lamp position, reach (metres); colour, 0
	Ref<Texture2DRD> traced;
	// The probe grid for things that move (probes_start).
	RID probe_shader, probe_pipeline, probe_uniforms, probe_images[4];
	Ref<Texture2DRD> probe_textures[4];
	Vector3 bound_lo, bound_hi, probe_at;
	float probe_spacing = 1.0f;
	uint32_t probe_dims[3] = { 0, 0, 0 }, probe_cursor = 0, probe_frame = 0, probe_rays = 32;

	void probes_free() {
		RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
		if (!rd) {
			return;
		}
		for (RID *r : { &probe_uniforms, &probe_pipeline, &probe_shader, &probe_images[0], &probe_images[1], &probe_images[2], &probe_images[3] }) {
			if (r->is_valid()) {
				rd->free_rid(*r);
				*r = RID();
			}
		}
		for (auto &t : probe_textures) {
			t.unref();
		}
		probe_dims[0] = probe_dims[1] = probe_dims[2] = 0;
	}

	void trace_free() {
		probes_free();
		RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
		if (!rd) {
			return;
		}
		// The uniform set first: freeing a buffer it uses frees it too.
		for (RID *r : { &uniforms, &where_buffer, &order_buffer, &reservoir_buffer, &pipeline, &shader, &light, &glow_buffer, &seen_buffer, &triangle_buffer, &rest_buffer, &lamp_buffer, &texel_buffer, &tlas, &blas, &indices, &vertices }) {
			if (r->is_valid()) {
				rd->free_rid(*r);
				*r = RID();
			}
		}
		traced.unref();
		path_light::active = false;
	}

public:
	~CommandBsp() {
		trace_free();
		if (map) {
			cbsp_free(map);
		}
	}

	/// `pak` is a path to a pak file the player owns; `name` a map in it, such as "maps/demo1.bsp".
	/// `metres` is metres per map unit.
	bool open(const String &pak, const String &name, double metres) {
		if (map) {
			cbsp_free(map);
		}
		scale = float(metres);
		map = cbsp_open(pak.utf8().get_data(), name.utf8().get_data(), scale);
		return map != nullptr;
	}

	/// One surface per texture, with the map's lightmap coordinates as UV2. Light-giving surfaces glow by their light
	/// value; see-through ones blend.
	Ref<ArrayMesh> mesh() {
		Ref<ArrayMesh> out;
		out.instantiate();
		if (!map) {
			return out;
		}
		size_t n[4];
		cbsp_counts(map, n);
		std::vector<float> p(n[0] * 3), nm(n[0] * 3), uv(n[0] * 2), uv2(n[0] * 2);
		std::vector<uint32_t> idx(n[1]);
		cbsp_vertices(map, p.data(), nm.data(), uv.data());
		cbsp_lightmap_uvs(map, uv2.data());
		cbsp_indices(map, idx.data());
		for (size_t b = 0; b < n[2]; ++b) {
			int64_t info[4];
			uint8_t name[64];
			cbsp_batch(map, b, info, name, sizeof name);
			const uint32_t first = uint32_t(info[0]), count = uint32_t(info[1]);
			// Each surface carries only the vertices its triangles use.
			std::vector<int32_t> remap(n[0], -1);
			PackedVector3Array pos, nor;
			PackedVector2Array tex, tex2;
			PackedInt32Array ind;
			ind.resize(count);
			for (uint32_t k = 0; k < count; ++k) {
				const uint32_t v = idx[first + k];
				if (remap[v] < 0) {
					remap[v] = int32_t(pos.size());
					pos.push_back(Vector3(p[v * 3], p[v * 3 + 1], p[v * 3 + 2]));
					nor.push_back(Vector3(nm[v * 3], nm[v * 3 + 1], nm[v * 3 + 2]));
					tex.push_back(Vector2(uv[v * 2], uv[v * 2 + 1]));
					tex2.push_back(Vector2(uv2[v * 2], uv2[v * 2 + 1]));
				}
				// Godot fronts wind clockwise. The map normal identifies the inside of the room.
				ind.set(k, remap[v]);
				if (k % 3 == 2) {
					const int32_t a = ind[k - 2], b = ind[k - 1], c = ind[k];
					if ((pos[b] - pos[a]).cross(pos[c] - pos[a]).dot(nor[a]) > 0) {
						ind.set(k - 1, c);
						ind.set(k, b);
					}
				}
			}
			Array arrays;
			arrays.resize(Mesh::ARRAY_MAX);
			arrays[Mesh::ARRAY_VERTEX] = pos;
			arrays[Mesh::ARRAY_NORMAL] = nor;
			arrays[Mesh::ARRAY_TEX_UV] = tex;
			arrays[Mesh::ARRAY_TEX_UV2] = tex2;
			arrays[Mesh::ARRAY_INDEX] = ind;
			out->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);

			Ref<StandardMaterial3D> material;
			material.instantiate();
			material->set_name(String((const char *)name));
			uint32_t size[2];
			if (cbsp_texture(map, b, size, nullptr)) {
				PackedByteArray rgba;
				rgba.resize(int64_t(size[0]) * size[1] * 4);
				cbsp_texture(map, b, size, rgba.ptrw());
				Ref<Image> image = Image::create_from_data(size[0], size[1], false, Image::FORMAT_RGBA8, rgba);
				// A palette-index cutout still needs depth on the covered pixels.
				if (image->detect_alpha() != Image::ALPHA_NONE) {
					material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR);
					material->set_alpha_scissor_threshold(0.5);
				}
				image->generate_mipmaps();
				Ref<ImageTexture> texture = ImageTexture::create_from_image(image);
				material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, texture);
				if (info[2] & SURF_LIGHT) {
					material->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
					material->set_texture(BaseMaterial3D::TEXTURE_EMISSION, texture);
					material->set_emission_energy_multiplier(1.0);
				}
			}
			material->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
			if (info[2] & (SURF_TRANS33 | SURF_TRANS66 | SURF_WARP)) {
				material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
				material->set_albedo(Color(1, 1, 1, (info[2] & SURF_TRANS33) ? 0.33 : 0.66));
			}
			out->surface_set_material(out->get_surface_count() - 1, material);
		}
		return out;
	}

	/// The map's baked light (all its lamps, shadows and bounces) as an RGB8 atlas for UV2. Grey 128 means lit as
	/// the texture is: the renderer doubles it.
	Ref<ImageTexture> lightmap() const {
		Ref<ImageTexture> out;
		if (!map) {
			return out;
		}
		uint32_t size[2];
		cbsp_lightmap(map, size, nullptr);
		PackedByteArray rgb;
		rgb.resize(int64_t(size[0]) * size[1] * 3);
		cbsp_lightmap(map, size, rgb.ptrw());
		return ImageTexture::create_from_image(Image::create_from_data(size[0], size[1], false, Image::FORMAT_RGB8, rgb));
	}

	/// Starts re-lighting the walls by ray tracing on the main rendering device: returns the lightmap to sample in
	/// place of lightmap() (it begins as the map's own), or null where ray queries are not offered. Solid surfaces
	/// cast shadows; see-through and water ones do not.
	Ref<Texture2DRD> trace_start(bool p_path) {
		trace_free();
		path = p_path;
		RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
		if (!map || !rd || !rd->has_feature(RenderingDevice::SUPPORTS_RAY_QUERY)) {
			return traced;
		}
		size_t n[4];
		cbsp_counts(map, n);
		std::vector<float> p(n[0] * 3), nm(n[0] * 3), uv(n[0] * 2);
		std::vector<uint32_t> idx(n[1]), solid;
		std::vector<float> uv2(n[0] * 2), tris, glows; // per solid triangle: 4 vec4; per glowing one: 4 vec4
		cbsp_vertices(map, p.data(), nm.data(), uv.data());
		cbsp_indices(map, idx.data());
		cbsp_lightmap_uvs(map, uv2.data());
		uint32_t atlas[2];
		cbsp_lightmap(map, atlas, nullptr);
		for (size_t b = 0; b < n[2]; ++b) {
			int64_t info[4];
			uint8_t name[64];
			cbsp_batch(map, b, info, name, sizeof name);
			if (info[2] & (SURF_TRANS33 | SURF_TRANS66 | SURF_WARP)) {
				continue;
			}
			solid.insert(solid.end(), idx.begin() + info[0], idx.begin() + info[0] + info[1]);
			// The texture's mean colour, and its glow (a light-giving surface's map value).
			float colour[3] = { 0.5f, 0.5f, 0.5f };
			uint32_t size[2];
			if (cbsp_texture(map, b, size, nullptr)) {
				std::vector<uint8_t> rgba(size_t(size[0]) * size[1] * 4);
				cbsp_texture(map, b, size, rgba.data());
				double sum[3] = { 0, 0, 0 };
				for (size_t k = 0; k < rgba.size(); k += 4) {
					for (int c = 0; c < 3; ++c) {
						sum[c] += rgba[k + c];
					}
				}
				const double count = double(rgba.size() / 4);
				for (int c = 0; c < 3; ++c) {
					colour[c] = float(sum[c] / count / 255.0);
				}
			}
			// Quake II's light value (typically 100 to 20,000) in tenths of a thousandth: 20,000 is 2.
			const float glow = (info[2] & SURF_LIGHT) ? float(std::max<int64_t>(info[3], 100)) / 10000.0f : 0.0f;
			for (int64_t k = info[0]; glow > 0.0f && k + 2 < info[0] + info[1]; k += 3) {
				const float *a = &p[idx[k] * 3], *b2 = &p[idx[k + 1] * 3], *c = &p[idx[k + 2] * 3];
				const Vector3 e1(b2[0] - a[0], b2[1] - a[1], b2[2] - a[2]), e2(c[0] - a[0], c[1] - a[1], c[2] - a[2]);
				const float area = 0.5f * float(e1.cross(e2).length());
				const float value = float(std::max<int64_t>(info[3], 100));
				glows.insert(glows.end(), { a[0], a[1], a[2], area, b2[0], b2[1], b2[2], 0.0f, c[0], c[1], c[2], 0.0f,
												  colour[0] * value, colour[1] * value, colour[2] * value, 0.0f });
			}
			for (int64_t k = info[0]; k + 2 < info[0] + info[1]; k += 3) {
				const uint32_t v0 = idx[k], v1 = idx[k + 1], v2 = idx[k + 2];
				tris.insert(tris.end(), { uv2[v0 * 2] * atlas[0], uv2[v0 * 2 + 1] * atlas[1], uv2[v1 * 2] * atlas[0], uv2[v1 * 2 + 1] * atlas[1],
												uv2[v2 * 2] * atlas[0], uv2[v2 * 2 + 1] * atlas[1], glow, 0.0f,
												nm[v0 * 3], nm[v0 * 3 + 1], nm[v0 * 3 + 2], 0.0f,
												colour[0], colour[1], colour[2], 0.0f });
			}
		}
		// The sky: not drawn, but in the walls' structure, and a glowing surface of its own when the map gives it a
		// light value (as Quake II's light compiler lit maps from it). Its colour is a pale daylight blue.
		int32_t sky_value = 0;
		std::vector<float> sky(cbsp_sky(map, nullptr, nullptr) * 12);
		cbsp_sky(map, sky.data(), &sky_value);
		const float sky_colour[3] = { 0.55f, 0.6f, 0.7f };
		const float sky_glow = sky_value > 0 ? float(sky_value) / 10000.0f : 0.0f;
		for (size_t k = 0; k + 11 < sky.size(); k += 12) {
			const float *a = &sky[k], *b2 = &sky[k + 3], *c = &sky[k + 6], *nn = &sky[k + 9];
			const uint32_t first = uint32_t(p.size() / 3);
			p.insert(p.end(), sky.begin() + k, sky.begin() + k + 9);
			solid.insert(solid.end(), { first, first + 1, first + 2 });
			tris.insert(tris.end(), { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, sky_glow > 0.0f ? sky_glow : -1.0f, 1.0f,
											nn[0], nn[1], nn[2], 0.0f, sky_colour[0], sky_colour[1], sky_colour[2], 0.0f });
			if (sky_glow > 0.0f) {
				const Vector3 e1(b2[0] - a[0], b2[1] - a[1], b2[2] - a[2]), e2(c[0] - a[0], c[1] - a[1], c[2] - a[2]);
				const float area = 0.5f * float(e1.cross(e2).length()), value = float(sky_value);
				glows.insert(glows.end(), { a[0], a[1], a[2], area, b2[0], b2[1], b2[2], 0.0f, c[0], c[1], c[2], 0.0f,
												  sky_colour[0] * value, sky_colour[1] * value, sky_colour[2] * value, 0.0f });
			}
		}
		sky_triangles = uint32_t(sky.size() / 12);
		const RenderingDevice::BufferCreationBits input = RenderingDevice::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT;
		bound_lo = Vector3(1e9, 1e9, 1e9);
		bound_hi = -bound_lo;
		for (size_t k = 0; k + 2 < p.size(); k += 3) {
			const Vector3 v(p[k], p[k + 1], p[k + 2]);
			bound_lo = bound_lo.min(v);
			bound_hi = bound_hi.max(v);
		}
		vertices = rd->vertex_buffer_create(p.size() * 4, bytes_of(p.data(), p.size() * 4), input);
		indices = rd->index_buffer_create(solid.size(), RenderingDevice::INDEX_BUFFER_FORMAT_UINT32, bytes_of(solid.data(), solid.size() * 4), false, input);
		Ref<RDAccelerationStructureGeometry> geometry;
		geometry.instantiate();
		geometry->set_flags(RenderingDevice::ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT);
		geometry->set_vertex_buffer(vertices);
		geometry->set_vertex_stride(12);
		geometry->set_vertex_count(uint32_t(p.size() / 3));
		geometry->set_vertex_format(RenderingDevice::DATA_FORMAT_R32G32B32_SFLOAT);
		geometry->set_index_buffer(indices);
		geometry->set_index_count(uint32_t(solid.size()));
		TypedArray<RDAccelerationStructureGeometry> geometries;
		geometries.push_back(geometry);
		blas = rd->blas_create(geometries, RenderingDevice::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
		if (!blas.is_valid() || rd->blas_build(blas) != OK) {
			UtilityFunctions::push_error("CommandBsp: the walls' acceleration structure was not built.");
			trace_free();
			return traced;
		}
		tlas = rd->tlas_create(1, RenderingDevice::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
		Ref<RDAccelerationStructureInstance> instance;
		instance.instantiate();
		instance->set_blas(blas);
		instance->set_mask(0xff);
		instance->set_flags(RenderingDevice::ACCELERATION_STRUCTURE_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT);
		// A card that also has ray tracing pipelines (the Pi 5's V3DV since kit v118) refuses an instance with no hit
		// shader binding table range. Ray queries never read it: offset 0, one group (count << 32 | offset).
		instance->set("hit_sbt_range", int64_t(1) << 32);
		TypedArray<RDAccelerationStructureInstance> instances;
		instances.push_back(instance);
		if (!tlas.is_valid() || rd->tlas_build(tlas, instances) != OK) {
			UtilityFunctions::push_error("CommandBsp: the scene's acceleration structure was not built.");
			trace_free();
			return traced;
		}

		texel_count = uint32_t(cbsp_texels(map, nullptr));
		std::vector<uint32_t> texels(size_t(texel_count) * 8);
		cbsp_texels(map, texels.data());
		texel_buffer = rd->storage_buffer_create(texels.size() * 4, bytes_of(texels.data(), texels.size() * 4));
		texel_at.resize(size_t(texel_count) * 3);
		texel_tile.resize(texel_count);
		for (size_t t = 0; t < texel_count; ++t) {
			memcpy(&texel_at[t * 3], &texels[t * 8], 12);
			texel_tile[t] = texels[t * 8 + 7] - 1;
		}
		tile_seen.assign(cbsp_visible_tiles(map, 0, 0, 0, nullptr, 0), 1);
		near_pool.clear();
		lamp_count = uint32_t(n[3]);
		std::vector<float> lamps(std::max<size_t>(lamp_count, 1) * 8, 0.0f);
		for (uint32_t i = 0; i < lamp_count; ++i) {
			float l[7];
			cbsp_light(map, i, l);
			float *o = &lamps[i * 8];
			o[0] = l[0] * scale;
			o[1] = l[2] * scale;
			o[2] = -l[1] * scale;
			o[3] = l[6] * scale; // reach in metres
			o[4] = l[3];
			o[5] = l[4];
			o[6] = l[5];
		}
		lamp_buffer = rd->storage_buffer_create(lamps.size() * 4, bytes_of(lamps.data(), lamps.size() * 4));
		lamp_data = lamps;
		edits = {};
		size_t glowing = 0;
		for (size_t k = 6; k < tris.size(); k += 16) {
			glowing += tris[k] > 0.0f;
		}
		UtilityFunctions::print("CommandBsp: ", int64_t(tris.size() / 16), " traced triangles, ", int64_t(glowing), " glowing; ", int64_t(solid.size() / 3), " in the walls' structure (", int64_t(sky_triangles), " of sky)");
		if (tris.empty()) {
			tris.resize(16, 0.0f);
		}
		glow_count = uint32_t(glows.size() / 16);
		// Each glowing triangle's chance of being picked (its third corner's w) and the running sum of chances (its
		// second corner's w), by power: area times light.
		double total = 0.0;
		for (size_t g = 0; g < glow_count; ++g) {
			total += double(glows[g * 16 + 3]) * double(glows[g * 16 + 12] + glows[g * 16 + 13] + glows[g * 16 + 14]);
		}
		double running = 0.0;
		for (size_t g = 0; g < glow_count && total > 0.0; ++g) {
			const double chance = double(glows[g * 16 + 3]) * double(glows[g * 16 + 12] + glows[g * 16 + 13] + glows[g * 16 + 14]) / total;
			running += chance;
			glows[g * 16 + 7] = g + 1 == glow_count ? 2.0f : float(running);
			glows[g * 16 + 11] = float(chance);
		}
		if (glows.empty()) {
			glows.resize(16, 0.0f);
		}
		glow_buffer = rd->storage_buffer_create(glows.size() * 4, bytes_of(glows.data(), glows.size() * 4));
		triangle_buffer = rd->storage_buffer_create(tris.size() * 4, bytes_of(tris.data(), tris.size() * 4));
		const uint32_t none[8] = {};
		seen_buffer = rd->storage_buffer_create(sizeof none, bytes_of(none, sizeof none));
		// Stage just the changed texels. No extra bindings or full atlas copies.
		const size_t slots = size_t(texel_count) * (path ? 2 : 1);
		std::vector<float> zero(slots * 4, 0.0f);
		rest_buffer = rd->storage_buffer_create(zero.size() * 4, bytes_of(zero.data(), zero.size() * 4));
		std::vector<float> none2(size_t(std::max<uint32_t>(texel_count, 1)) * 8, 0.0f);
		reservoir_buffer = rd->storage_buffer_create(none2.size() * 4, bytes_of(none2.data(), none2.size() * 4));
		{
			uint32_t at_size[2];
			cbsp_lightmap(map, at_size, nullptr);
			atlas_size = at_size[0] | at_size[1] << 16;
			std::vector<uint32_t> where(size_t(at_size[0]) * at_size[1], 0u);
			for (uint32_t t = 0; t < texel_count; ++t) {
				const uint32_t a = texels[size_t(t) * 8 + 3];
				const size_t x = a & 0xffffu, y = a >> 16;
				if (y < at_size[1]) where[y * at_size[0] + x] = t + 1;
			}
			where_buffer = rd->storage_buffer_create(where.size() * 4, bytes_of(where.data(), where.size() * 4));
		}
		std::vector<uint32_t> no_order(std::max<size_t>(slots, 1), 0u);
		order_buffer = rd->storage_buffer_create(no_order.size() * 4, bytes_of(no_order.data(), no_order.size() * 4));

		uint32_t size[2];
		cbsp_lightmap(map, size, nullptr);
		std::vector<uint8_t> rgb(size_t(size[0]) * size[1] * 3), rgba(size_t(size[0]) * size[1] * 4, 255);
		cbsp_lightmap(map, size, rgb.data());
		for (size_t i = 0; i < size_t(size[0]) * size[1]; ++i) {
			memcpy(&rgba[i * 4], &rgb[i * 3], 3);
		}
		Ref<RDTextureFormat> format;
		format.instantiate();
		format->set_format(RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM);
		format->set_width(size[0]);
		format->set_height(size[1]);
		format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
		Ref<RDTextureView> view;
		view.instantiate();
		TypedArray<PackedByteArray> data;
		data.push_back(bytes_of(rgba.data(), rgba.size()));
		light = rd->texture_create(format, view, data);

		Ref<RDShaderSource> source;
		source.instantiate();
		source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, TRACE);
		Ref<RDShaderSPIRV> spirv = rd->shader_compile_spirv_from_source(source);
		if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty()) {
			UtilityFunctions::push_error("CommandBsp: the tracing shader did not compile: ", spirv.is_valid() ? spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE) : String());
			trace_free();
			return traced;
		}
		shader = rd->shader_create_from_spirv(spirv, "Quake II traced lightmap");
		pipeline = rd->compute_pipeline_create(shader);
		TypedArray<RDUniform> list;
		auto add = [&](RenderingDevice::UniformType type, int binding, RID id) {
			Ref<RDUniform> u;
			u.instantiate();
			u->set_uniform_type(type);
			u->set_binding(binding);
			u->add_id(id);
			list.push_back(u);
		};
		add(RenderingDevice::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, tlas);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 1, texel_buffer);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 2, lamp_buffer);
		add(RenderingDevice::UNIFORM_TYPE_IMAGE, 3, light);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 4, rest_buffer);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 5, triangle_buffer);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 6, seen_buffer);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 7, glow_buffer);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 8, order_buffer);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 9, reservoir_buffer);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 10, where_buffer);
		uniforms = rd->uniform_set_create(list, shader, 0);
		if (!pipeline.is_valid() || !uniforms.is_valid()) {
			UtilityFunctions::push_error("CommandBsp: the tracing pipeline was not made.");
			trace_free();
			return traced;
		}
		cursor = 0;
		traced_total = 0;
		path_light::active = true;
		traced.instantiate();
		traced->set_texture_rd_rid(light);
		return traced;
	}

	/// Re-lights the next `count` texels (the slice wraps round the map). Returns the texels re-lit.
	int64_t trace_step(int64_t count) {
		RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
		if (!rd || !uniforms.is_valid() || texel_count == 0 || count <= 0 || !flush_lamps(rd)) {
			return 0;
		}
		// The calibrating pass must not wrap into texels it has already re-lit.
		const bool calibrate = !path && traced_total < texel_count;
		// The adaptive graph's share of the budget (the first pass round, which keeps the map's own light, is whole).
		if (!calibrate) {
			count = std::max<int64_t>(64, int64_t(double(count) * path_light::share));
		}
		uint32_t c = uint32_t(std::min<int64_t>(count, texel_count));
		if (calibrate) {
			c = std::min<uint32_t>(c, uint32_t(texel_count - traced_total));
		}
		// Near-first: part of the slice goes to texels near the camera; the rest carries on round the whole map.
		uint32_t near = 0;
		if (path && view_set && near_share > 0.0f && c < texel_count && float(c) * near_share >= 1.0f) {
			const uint32_t wanted = uint32_t(float(c) * near_share);
			const uint32_t pool_size = uint32_t(std::min<uint64_t>(texel_count, uint64_t(wanted) * 8));
			if (near_pool.empty() || (pool_frame++ % 30 == 0 && view_at.distance_to(pool_at) > 1.0f)) {
				// The nearest texels to the camera among those the map's visibility data (its PVS) lets it see, rebuilt
				// when it has moved a metre (checked every 30 frames).
				cbsp_visible_tiles(map, view_at.x, view_at.y, view_at.z, tile_seen.data(), tile_seen.size());
				near_pool.clear();
				for (uint32_t t = 0; t < texel_count; ++t) {
					if (texel_tile[t] >= tile_seen.size() || tile_seen[texel_tile[t]]) {
						near_pool.push_back(t);
					}
				}
				if (near_pool.empty()) {
					for (uint32_t t = 0; t < texel_count; ++t) {
						near_pool.push_back(t);
					}
				}
				auto d2 = [&](uint32_t t) {
					const float *q = &texel_at[size_t(t) * 3];
					const float x = q[0] - view_at.x, y = q[1] - view_at.y, z = q[2] - view_at.z;
					return x * x + y * y + z * z;
				};
				const size_t keep = std::min<size_t>(pool_size, near_pool.size());
				std::nth_element(near_pool.begin(), near_pool.begin() + (keep - 1), near_pool.end(), [&](uint32_t l, uint32_t r) { return d2(l) < d2(r); });
				near_pool.resize(keep);
				pool_at = view_at;
				near_cursor = 0;
			}
			path_light::select_near(near_pool, near_cursor, cursor, texel_count, c, wanted, near_order);
			near = uint32_t(near_order.size());
			if (near && rd->buffer_update(order_buffer, 0, near * 4, bytes_of(near_order.data(), near * 4)) != OK) near = 0;
		}
		struct {
			uint32_t first, count, texel_count, lamp_count;
			float units;
			uint32_t calibrate, frame, path, bounce_rays;
			float glow_scale, keep;
			uint32_t glow_count, flags, near_count, candidates, atlas_size;
		} params = { cursor, c, texel_count, lamp_count, 1.0f / scale, calibrate ? 1u : 0u, frame++, path ? 1u : 0u, bounce_rays, glow_scale, keep, glow_count,
			path ? (flags | (edits.can_reuse() ? 8u : 0u)) : 0u, near, candidates, atlas_size };
		const int64_t list = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(list, pipeline);
		rd->compute_list_bind_uniform_set(list, uniforms, 0);
		rd->compute_list_set_push_constant(list, bytes_of(&params, sizeof params), sizeof params);
		rd->compute_list_dispatch(list, (c + 63) / 64, 1, 1);
		if (path) {
			// Rays may read any lightmap texel. A workgroup barrier cannot protect other groups.
			rd->compute_list_add_barrier(list);
			params.path = 2;
			rd->compute_list_set_push_constant(list, bytes_of(&params, sizeof params), sizeof params);
			rd->compute_list_dispatch(list, (c + 63) / 64, 1, 1);
		}
		rd->compute_list_end();
		cursor = (cursor + c - near) % texel_count;
		if (path) edits.swept(c - near, texel_count);
		traced_total += c;
		return c;
	}

	/// What bounce rays have met so far: nothing, a wall's back, a glowing surface, a wall, triangle 0, the largest
	/// colour sum met (x1000), the largest light sum met (x1000).
	PackedInt32Array trace_seen() const {
		RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
		PackedInt32Array out;
		if (rd && seen_buffer.is_valid()) {
			PackedByteArray b = rd->buffer_get_data(seen_buffer);
			out.resize(b.size() / 4);
			memcpy(out.ptrw(), b.ptr(), size_t(b.size()));
		}
		return out;
	}

	/// Path tracing's settings: rays a texel visit, a glowing surface's light per unit of its map value, and how much
	/// of the running average each new estimate leaves (0 to 1).
	void trace_set_path(int64_t rays, double glow, double p_keep) {
		bounce_rays = uint32_t(std::clamp<int64_t>(rays, 1, 64));
		glow_scale = float(glow);
		keep = float(std::clamp(p_keep, 0.0, 0.99));
	}

	/// The traced lightmap as it stands, as an RGBA8 image (for checking).
	Ref<Image> trace_image() const {
		RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
		if (!rd || !light.is_valid()) {
			return Ref<Image>();
		}
		Ref<RDTextureFormat> f = rd->texture_get_format(light);
		return Image::create_from_data(f->get_width(), f->get_height(), false, Image::FORMAT_RGBA8, rd->texture_get_data(light, 0));
	}

	/// Path tracing's sampling: flags 1 low-discrepancy samples, 2 ReSTIR-style kept glow samples (`p_candidates`
	/// unshadowed candidates a visit), 4 an edge-aware filter on the bounce light;
	/// `p_near` of each slice spent again on texels near the camera (trace_set_view).
	void trace_set_sampling(int64_t p_flags, int64_t p_candidates, double p_near) {
		flags = uint32_t(p_flags) & 7u;
		candidates = uint32_t(std::clamp<int64_t>(p_candidates, 1, 64));
		near_share = float(std::clamp(p_near, 0.0, 1.0));
	}
	void trace_set_view(const Vector3 &at) {
		view_at = at;
		view_set = true;
	}

	/// Sets lamp `i`'s brightness to `scale` times the map's (0 puts it out), for the passes to come.
	void trace_set_lamp(int64_t i, double brightness, const Color &colour) {
		RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
		if (!rd || !lamp_buffer.is_valid() || i < 0 || i >= int64_t(lamp_count)) {
			return;
		}
		float c[4] = { float(colour.r * brightness), float(colour.g * brightness), float(colour.b * brightness), 0.0f };
		edits.set(lamp_data, size_t(i), c);
	}

	bool flush_lamps(RenderingDevice *rd) {
		return edits.flush([&](size_t at, size_t count) {
			return rd->buffer_update(lamp_buffer, at * sizeof(float), count * sizeof(float),
						   bytes_of(lamp_data.data() + at, count * sizeof(float))) == OK;
		});
	}

	/// The number of lightmap texels a full pass re-lights.
	/// A grid of light probes through the map, at least `spacing` metres apart and at most `most` probes, re-lit a
	/// slice at a time by probes_step (after trace_start). Returns the four spherical-harmonic textures, each the
	/// grid's z slices side by side along x: coefficient 0 then those along x, y and z, RGB each; alpha 0 marks a
	/// probe inside a wall. probe_dims gives the grid's size.
	Array probes_start(double spacing, int64_t most, int64_t rays) {
		Array out;
		RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
		probes_free();
		if (!rd || !tlas.is_valid() || !light.is_valid()) {
			return out;
		}
		const Vector3 size = bound_hi - bound_lo;
		float step = float(std::max(spacing, 0.25));
		auto count = [&](float s) { return int64_t(Math::ceil(size.x / s)) * int64_t(Math::ceil(size.y / s)) * int64_t(Math::ceil(size.z / s)); };
		while (count(step) > std::max<int64_t>(most, 8) || Math::ceil(size.x / step) * Math::ceil(size.z / step) > 16384) {
			step *= 1.1f;
		}
		probe_spacing = step;
		probe_dims[0] = uint32_t(std::max(1.0f, Math::ceil(size.x / step)));
		probe_dims[1] = uint32_t(std::max(1.0f, Math::ceil(size.y / step)));
		probe_dims[2] = uint32_t(std::max(1.0f, Math::ceil(size.z / step)));
		probe_at = bound_lo;
		probe_rays = uint32_t(std::clamp<int64_t>(rays, 4, 256));
		Ref<RDTextureFormat> format;
		format.instantiate();
		format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
		format->set_format(RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT);
		format->set_width(probe_dims[0] * probe_dims[2]);
		format->set_height(probe_dims[1]);
		format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT);
		Ref<RDTextureView> view;
		view.instantiate();
		std::vector<uint16_t> zero(size_t(probe_dims[0]) * probe_dims[1] * probe_dims[2] * 4, 0);
		TypedArray<PackedByteArray> data;
		data.push_back(bytes_of(zero.data(), zero.size() * 2));
		for (int c = 0; c < 4; ++c) {
			probe_images[c] = rd->texture_create(format, view, data);
		}
		Ref<RDShaderSource> source;
		source.instantiate();
		source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, PROBES);
		Ref<RDShaderSPIRV> spirv = rd->shader_compile_spirv_from_source(source);
		if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty()) {
			UtilityFunctions::push_error("CommandBsp: the probe shader did not compile: ", spirv.is_valid() ? spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE) : String());
			probes_free();
			return out;
		}
		probe_shader = rd->shader_create_from_spirv(spirv, "Quake II light probes");
		probe_pipeline = rd->compute_pipeline_create(probe_shader);
		TypedArray<RDUniform> list;
		auto add = [&](RenderingDevice::UniformType type, int binding, RID id) {
			Ref<RDUniform> u;
			u.instantiate();
			u->set_uniform_type(type);
			u->set_binding(binding);
			u->add_id(id);
			list.push_back(u);
		};
		add(RenderingDevice::UNIFORM_TYPE_ACCELERATION_STRUCTURE, 0, tlas);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 1, lamp_buffer);
		add(RenderingDevice::UNIFORM_TYPE_IMAGE, 2, light);
		add(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 3, triangle_buffer);
		for (int c = 0; c < 4; ++c) {
			add(RenderingDevice::UNIFORM_TYPE_IMAGE, 4 + c, probe_images[c]);
		}
		probe_uniforms = rd->uniform_set_create(list, probe_shader, 0);
		if (!probe_pipeline.is_valid() || !probe_uniforms.is_valid()) {
			UtilityFunctions::push_error("CommandBsp: the probe pipeline was not made.");
			probes_free();
			return out;
		}
		probe_cursor = 0;
		for (int c = 0; c < 4; ++c) {
			probe_textures[c].instantiate();
			probe_textures[c]->set_texture_rd_rid(probe_images[c]);
			out.push_back(probe_textures[c]);
		}
		UtilityFunctions::print("CommandBsp: light probes ", int64_t(probe_dims[0]), "x", int64_t(probe_dims[1]), "x", int64_t(probe_dims[2]), ", ", probe_spacing, " m apart, ", int64_t(probe_rays), " rays a visit");
		return out;
	}

	/// Re-lights the next `count` probes (scaled by the adaptive graph's share, as the lightmap is).
	int64_t probes_step(int64_t count) {
		RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
		const uint32_t total = probe_dims[0] * probe_dims[1] * probe_dims[2];
		if (!rd || !probe_uniforms.is_valid() || total == 0 || count <= 0 || !flush_lamps(rd)) {
			return 0;
		}
		count = std::max<int64_t>(64, int64_t(double(count) * path_light::share));
		const uint32_t c = uint32_t(std::min<int64_t>(count, total));
		struct {
			float origin[4];
			uint32_t dims[4];
			uint32_t count, lamp_count, rays, frame;
			float units, keep, glow_scale, pad;
		} params = { { probe_at.x, probe_at.y, probe_at.z, probe_spacing }, { probe_dims[0], probe_dims[1], probe_dims[2], probe_cursor },
			c, lamp_count, probe_rays, probe_frame++, 1.0f / scale, 0.9f, glow_scale, 0.0f };
		const int64_t list = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(list, probe_pipeline);
		rd->compute_list_bind_uniform_set(list, probe_uniforms, 0);
		rd->compute_list_set_push_constant(list, bytes_of(&params, sizeof params), sizeof params);
		rd->compute_list_dispatch(list, (c + 63) / 64, 1, 1);
		rd->compute_list_end();
		probe_cursor = (probe_cursor + c) % total;
		return c;
	}

	Vector3i probe_grid() const {
		return Vector3i(int32_t(probe_dims[0]), int32_t(probe_dims[1]), int32_t(probe_dims[2]));
	}

	/// Where the probe grid starts (its first probe's corner) and its size, in metres; zero before probes_start.
	AABB probe_box() const {
		return AABB(probe_at, Vector3(float(probe_dims[0]), float(probe_dims[1]), float(probe_dims[2])) * probe_spacing);
	}

	int64_t trace_texels() const {
		return map ? int64_t(cbsp_texels(map, nullptr)) : 0;
	}

	/// Each place a player may start: {position (metres, y up, at the player's middle), facing (degrees about y)}.
	Array starts() const {
		Array out;
		if (!map) {
			return out;
		}
		std::vector<float> s(cbsp_starts(map, nullptr) * 4);
		cbsp_starts(map, s.data());
		for (size_t i = 0; i + 3 < s.size(); i += 4) {
			Dictionary d;
			d["position"] = Vector3(s[i], s[i + 2], -s[i + 1]) * scale;
			d["facing"] = s[i + 3];
			out.push_back(d);
		}
		return out;
	}

	/// Each light: {position (metres, y up), colour, intensity (the map's own number)}.
	Array lights() const {
		Array out;
		if (!map) {
			return out;
		}
		size_t n[4];
		cbsp_counts(map, n);
		for (size_t i = 0; i < n[3]; ++i) {
			float l[7];
			cbsp_light(map, i, l);
			Dictionary d;
			d["position"] = Vector3(l[0], l[2], -l[1]) * scale;
			d["colour"] = Color(l[3], l[4], l[5]);
			d["intensity"] = l[6];
			out.push_back(d);
		}
		return out;
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("open", "pak", "name", "metres"), &CommandBsp::open, DEFVAL(1.0 / 32.0));
		ClassDB::bind_method(D_METHOD("mesh"), &CommandBsp::mesh);
		ClassDB::bind_method(D_METHOD("lights"), &CommandBsp::lights);
		ClassDB::bind_method(D_METHOD("lightmap"), &CommandBsp::lightmap);
		ClassDB::bind_method(D_METHOD("starts"), &CommandBsp::starts);
		ClassDB::bind_method(D_METHOD("trace_start", "path"), &CommandBsp::trace_start, DEFVAL(false));
		ClassDB::bind_method(D_METHOD("trace_set_path", "rays", "glow", "keep"), &CommandBsp::trace_set_path);
		ClassDB::bind_method(D_METHOD("trace_seen"), &CommandBsp::trace_seen);
		ClassDB::bind_method(D_METHOD("trace_set_sampling", "flags", "candidates", "near"), &CommandBsp::trace_set_sampling);
		ClassDB::bind_method(D_METHOD("trace_set_view", "at"), &CommandBsp::trace_set_view);
		ClassDB::bind_method(D_METHOD("trace_image"), &CommandBsp::trace_image);
		ClassDB::bind_method(D_METHOD("probes_start", "spacing", "most", "rays"), &CommandBsp::probes_start);
		ClassDB::bind_method(D_METHOD("probes_step", "count"), &CommandBsp::probes_step);
		ClassDB::bind_method(D_METHOD("probe_box"), &CommandBsp::probe_box);
		ClassDB::bind_method(D_METHOD("probe_grid"), &CommandBsp::probe_grid);
		ClassDB::bind_method(D_METHOD("trace_step", "count"), &CommandBsp::trace_step);
		ClassDB::bind_method(D_METHOD("trace_texels"), &CommandBsp::trace_texels);
		ClassDB::bind_method(D_METHOD("trace_set_lamp", "lamp", "brightness", "colour"), &CommandBsp::trace_set_lamp);
	}
};

void command_register_bsp() {
	ClassDB::register_class<CommandBsp>();
}
