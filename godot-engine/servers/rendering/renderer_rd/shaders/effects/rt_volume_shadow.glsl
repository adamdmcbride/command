#[compute]

#version 460

#VERSION_DEFINES

// RT-VOL (Command R-0427/R-0433): shadows of smoke, dust and explosion clouds (and of other see-through things
// the game gives proxies for). Between the sun shadow's trace and its filter: each pixel the sun still reaches
// sends one ray toward it through a TLAS of the clouds' proxies (a few-sided hull round each puff) and takes the
// light that gets through. Each puff is a sphere whose density falls off as 1 - (r / R)^2 from its centre; the
// optical depth along the ray through it is exact (closed form), so no marching: one candidate hit per puff
// the ray passes, counted at its way out of the hull. The visibility becomes visibility * exp(-optical depth):
// soft, partly see-through shadows on the ground and on units, filtered with the rest.
// MODE_GRID finds the puffs a pixel's sun ray passes without a TLAS: the sun's rays are parallel, so the CPU sorts
// the puffs into a grid across them (in the plane facing the sun) and each pixel takes those of its own cell.

#ifndef MODE_GRID
#extension GL_EXT_ray_query : require
#endif

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

#ifndef MODE_GRID
layout(set = 0, binding = 0) uniform accelerationStructureEXT volume_tlas;
#endif
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(rg16f, set = 0, binding = 2) uniform restrict image2D traced; // Visibility, hit distance (read and written).

struct Puff {
	vec4 center_radius;
	vec4 sigma; // x: density at the centre (optical depth per unit), yzw unused.
};

layout(set = 0, binding = 3, std430) restrict readonly buffer Puffs {
	Puff data[];
}
puffs;

#ifdef MODE_GRID
layout(set = 0, binding = 4, std430) restrict readonly buffer Grid {
	vec4 u; // Across the sun's rays: direction, and the grid's start along it.
	vec4 v;
	vec4 info; // 1 / cell size, cells along u, cells along v.
	uint cells[]; // Each cell's first entry (cells along u * along v + 1), then the entries (puff numbers).
}
grid;
#endif

layout(push_constant, std430) uniform Params {
	vec4 proj; // 1/P00, 1/P11, P20, P21 (corrected).
	vec4 depth_sun; // z_lin = x / (depth + y); z, w unused.
	vec4 cam_row0; // Camera to world, rows; origin in w.
	vec4 cam_row1;
	vec4 cam_row2;
	vec4 light_dir; // World direction toward the light; w unused.
}
params;

vec3 to_world(vec3 p_view, float p_w) {
	vec4 v = vec4(p_view, p_w);
	return vec3(dot(params.cam_row0, v), dot(params.cam_row1, v), dot(params.cam_row2, v));
}

// The optical depth of a puff along the sun ray from p_from (none when the ray misses it or it is behind).
void integrate(Puff p_puff, vec3 p_from, vec3 p_l, inout float r_tau, inout float r_tau_distance) {
	vec3 c = p_puff.center_radius.xyz;
	float r = p_puff.center_radius.w;
	vec3 oc = p_from - c;
	float b = dot(oc, p_l);
	float oo = dot(oc, oc);
	float disc = b * b - (oo - r * r);
	if (disc <= 0.0) {
		return;
	}
	float root = sqrt(disc);
	float s0 = max(-b - root, 0.0);
	float s1 = -b + root;
	if (s1 <= s0) {
		return;
	}
	// Integral of 1 - |oc + l s|^2 / r^2 over [s0, s1].
	float inv_r2 = 1.0 / (r * r);
	float len = s1 - s0;
	float depth_through = len - (oo * len + b * (s1 * s1 - s0 * s0) + (s1 * s1 * s1 - s0 * s0 * s0) / 3.0) * inv_r2;
	float add = p_puff.sigma.x * max(depth_through, 0.0);
	r_tau += add;
	r_tau_distance += add * (s0 + s1) * 0.5;
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(traced);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	float depth = texelFetch(depth_buffer, pixel, 0).r;
	if (depth <= 0.0) {
		return; // Sky.
	}
	vec2 t = imageLoad(traced, pixel).rg;
	if (t.x <= 0.0) {
		return; // Already in a solid shadow.
	}
	vec2 ndc = (vec2(pixel) + 0.5) / vec2(size) * 2.0 - 1.0;
	float z_lin = params.depth_sun.x / (depth + params.depth_sun.y);
	vec3 wp = to_world(vec3((ndc + params.proj.zw) * params.proj.xy * z_lin, -z_lin), 1.0);
	vec3 l = params.light_dir.xyz;

	float tau = 0.0;
	float tau_distance = 0.0;
#ifdef MODE_GRID
	ivec2 cell = ivec2(floor(vec2(dot(wp, grid.u.xyz) - grid.u.w, dot(wp, grid.v.xyz) - grid.v.w) * grid.info.x));
	ivec2 cells = ivec2(grid.info.yz);
	if (any(lessThan(cell, ivec2(0))) || any(greaterThanEqual(cell, cells))) {
		return;
	}
	uint at = uint(cell.y * cells.x + cell.x);
	uint first = grid.cells[at];
	uint last = grid.cells[at + 1u];
	uint entries = uint(cells.x * cells.y) + 1u;
	for (uint e = first; e < last; e++) {
		integrate(puffs.data[grid.cells[entries + e]], wp, l, tau, tau_distance);
	}
#else
	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, volume_tlas, gl_RayFlagsNoOpaqueEXT, 0xFF, wp, 0.0, l, 100000.0);
	while (rayQueryProceedEXT(rq)) {
		if (rayQueryGetIntersectionTypeEXT(rq, false) != gl_RayQueryCandidateIntersectionTriangleEXT) {
			continue;
		}
		Puff puff = puffs.data[rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false)];
		float t_hit = rayQueryGetIntersectionTEXT(rq, false);
		if (dot(wp + l * t_hit - puff.center_radius.xyz, l) < 0.0) {
			continue; // The way in: the puff is counted once, at its way out.
		}
		integrate(puff, wp, l, tau, tau_distance);
	}
#endif
	if (tau <= 1e-4) {
		return;
	}
	float transmittance = exp(-tau);
	float visibility = t.x * transmittance;
	// Where the cloud takes most of the light, the filter's penumbra search sees it as a blocker this far away.
	float hit_distance = visibility < 0.5 ? tau_distance / tau : t.y;
	imageStore(traced, pixel, vec4(visibility, hit_distance, 0.0, 0.0));
}
