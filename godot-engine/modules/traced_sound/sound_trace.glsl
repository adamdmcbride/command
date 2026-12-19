#[versions]

reflect = "#define MODE_REFLECT";
direct = "#define MODE_DIRECT";
bend = "#define MODE_BEND";

#[compute]

#version 460

#VERSION_DEFINES

#extension GL_EXT_ray_query : require

// Traced sound (RT-SOUND). Sound is traced as energy in three bands (low, middle, high), from the
// listener. MODE_REFLECT: rays bounce about the room; each place they hit passes on what reaches it
// from every sound ("diffuse rain"), and from the listener itself, whose echo gives the room's decay.
// MODE_DIRECT: how much of each sound is in plain view, and what comes through the walls between.
// MODE_BEND: the shortest way round corners to each sound that is not.
// sound_tracer.cpp traces the same on the processor: keep the two alike.

#ifdef MODE_BEND
layout(local_size_x = 4, local_size_y = 1, local_size_z = 1) in;
#else
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
#endif

#define PI 3.14159265359
#define ENERGY_SCALE 1048576.0

struct Material {
	vec4 absorption; // Energy kept from the echo, three bands; w = scattering.
	vec4 transmission; // Amplitude let through a wall, three bands.
};

struct Result {
	uint energy[3]; // Reflected energy, against the direct sound's at 1 m, times ENERGY_SCALE.
	uint first_mm; // The first echo's way, in millimetres.
	float visible;
	float transmission[3];
	float path_length; // The shortest way round corners; 0 = none found.
	float bend[3]; // Where that way first turns, seen from the listener.
};

layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(set = 0, binding = 1, std430) restrict readonly buffer Triangles {
	vec4 data[]; // Normal, material.
}
triangles;
layout(set = 0, binding = 2, std430) restrict readonly buffer Materials {
	Material data[];
}
materials;
layout(set = 0, binding = 3, std430) restrict readonly buffer Sources {
	vec4 data[]; // Position, radius.
}
sources;
layout(set = 0, binding = 4, std430) restrict buffer Results {
	Result data[];
}
results;
layout(set = 0, binding = 5, std430) restrict buffer Histogram {
	uint data[]; // [0]: hits, [1]: their way in centimetres, then three bands of bins.
}
histogram;
layout(set = 0, binding = 6, std430) restrict readonly buffer Guesses {
	vec4 data[]; // Where each sound's way turned in the last trace; w = 1 if it did.
}
guesses;

layout(push_constant, std430) uniform Params {
	vec3 listener;
	uint source_count;

	uint ray_count;
	uint bounces;
	uint seed;
	uint shade_count;

	uint bin_count;
	float bin_meters;
	float max_meters;
	uint bend_count;

	vec4 air; // Energy lost to the air per metre, three bands.
}
params;

uint rng;

float rand() {
	rng = rng * 747796405u + 2891336453u;
	uint word = ((rng >> ((rng >> 28u) + 4u)) ^ rng) * 277803737u;
	return float(((word >> 22u) ^ word) >> 8u) / 16777216.0;
}

vec3 sphere_dir() {
	float z = 1.0 - 2.0 * rand();
	float a = 2.0 * PI * rand();
	return vec3(sqrt(max(0.0, 1.0 - z * z)) * vec2(cos(a), sin(a)), z);
}

bool clear_between(vec3 p_a, vec3 p_b) {
	vec3 rel = p_b - p_a;
	float len = length(rel);
	if (len < 0.004) {
		return true;
	}
	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, 0xFF, p_a, 0.001, rel / len, len - 0.002);
	while (rayQueryProceedEXT(rq)) {
	}
	return rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT;
}

bool closest(vec3 p_from, vec3 p_dir, float p_max, out float r_t, out uint r_triangle) {
	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, tlas, gl_RayFlagsOpaqueEXT, 0xFF, p_from, 0.001, p_dir, p_max);
	while (rayQueryProceedEXT(rq)) {
	}
	if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
		return false;
	}
	r_t = rayQueryGetIntersectionTEXT(rq, true);
	r_triangle = uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, true));
	return true;
}

#ifdef MODE_REFLECT

uint fixed_point(float p_energy) {
	return uint(min(p_energy, 64.0) * ENERGY_SCALE + rand());
}

void main() {
	uint ray = gl_GlobalInvocationID.x;
	if (ray >= params.ray_count) {
		return;
	}
	rng = ray * 1664525u + params.seed * 22695477u;
	rand();
	// The directions: a spiral over the sphere, turned a little each trace.
	float z = 1.0 - (2.0 * float(ray) + 2.0 * rand()) / float(params.ray_count);
	float a = float(ray) * 2.39996323 + float(params.seed % 1024u) * 0.61803399;
	vec3 dir = vec3(sqrt(max(0.0, 1.0 - z * z)) * vec2(cos(a), sin(a)), z);
	vec3 pos = params.listener;
	vec3 kept = vec3(1.0);
	float way = 0.0;
	float ray_share = 4.0 / float(params.ray_count);

	for (uint b = 0u; b < params.bounces; b++) {
		float t;
		uint tri;
		if (!closest(pos, dir, params.max_meters, t, tri)) {
			break;
		}
		way += t;
		if (way > params.max_meters) {
			break;
		}
		if (b > 0u) { // (between two walls)
			atomicAdd(histogram.data[0], 1u);
			atomicAdd(histogram.data[1], uint(t * 100.0 + rand()));
		}
		vec4 triangle = triangles.data[tri];
		vec3 normal = dot(triangle.xyz, dir) > 0.0 ? -triangle.xyz : triangle.xyz;
		pos += dir * t + normal * 0.002;
		Material material = materials.data[uint(triangle.w)];
		kept *= 1.0 - material.absorption.xyz;

		{ // The listener's own echo.
			vec3 to = params.listener - pos;
			float r = max(length(to), 0.1);
			float cosine = dot(normal, to) / r;
			uint bin = uint((way + r) / params.bin_meters);
			if (cosine > 0.0 && bin < params.bin_count && (b == 0u || clear_between(pos, params.listener))) {
				vec3 e = ray_share * kept * cosine / (r * r) * exp(-params.air.xyz * (way + r));
				for (uint k = 0u; k < 3u; k++) {
					atomicAdd(histogram.data[2u + k * params.bin_count + bin], fixed_point(e[k]));
				}
			}
		}

		uint shade = min(params.source_count, params.shade_count);
		float share = float(params.source_count) / float(max(shade, 1u));
		for (uint i = 0u; i < shade; i++) {
			uint s = shade == params.source_count ? i : min(uint(rand() * float(params.source_count)), params.source_count - 1u);
			vec3 to = sources.data[s].xyz - pos;
			float r = max(length(to), 0.1);
			float cosine = dot(normal, to) / r;
			if (cosine <= 0.0 || way + r > params.max_meters || !clear_between(pos, sources.data[s].xyz)) {
				continue;
			}
			vec3 e = ray_share * share * kept * cosine / (r * r) * exp(-params.air.xyz * (way + r));
			for (uint k = 0u; k < 3u; k++) {
				atomicAdd(results.data[s].energy[k], fixed_point(e[k]));
			}
			atomicMin(results.data[s].first_mm, uint((way + r) * 1000.0));
		}

		if (rand() < material.absorption.w) {
			dir = normalize(normal + sphere_dir() * 0.9999);
		} else {
			dir = reflect(dir, normal);
		}
	}
}

#endif

#ifdef MODE_DIRECT

void main() {
	uint s = gl_GlobalInvocationID.x;
	if (s >= params.source_count) {
		return;
	}
	rng = s * 1664525u + 77u; // (the same points each trace: a still scene is still)
	vec3 source = sources.data[s].xyz;
	float radius = sources.data[s].w;
	float seen = 0.0;
	float tried = 0.0;
	for (uint i = 0u; i < 24u; i++) {
		vec3 p = i == 0u ? source : source + sphere_dir() * radius * pow(rand(), 1.0 / 3.0);
		if (i > 0u && !clear_between(source, p)) {
			continue;
		}
		tried += 1.0;
		if (clear_between(params.listener, p)) {
			seen += 1.0;
		}
	}
	results.data[s].visible = seen / max(tried, 1.0);

	// Through the walls: two faces make one wall.
	vec3 rel = source - params.listener;
	float len = length(rel);
	vec3 dir = rel / max(len, 1e-4);
	vec3 through = vec3(1.0);
	vec3 last = vec3(1.0);
	uint faces = 0u;
	float from = 0.0;
	for (uint i = 0u; i < 16u && from < len - 0.002; i++) {
		float t;
		uint tri;
		if (!closest(params.listener + dir * from, dir, len - from - 0.001, t, tri)) {
			break;
		}
		last = sqrt(materials.data[uint(triangles.data[tri].w)].transmission.xyz);
		through *= last;
		faces++;
		from += t + 0.002;
	}
	if ((faces & 1u) == 1u) {
		through *= last;
	}
	for (uint k = 0u; k < 3u; k++) {
		results.data[s].transmission[k] = through[k];
	}
}

#endif

#ifdef MODE_BEND

vec3 candidate(vec3 p_from) {
	vec3 dir = sphere_dir();
	float t;
	uint tri;
	if (!closest(p_from, dir, params.max_meters, t, tri)) {
		t = min(params.max_meters, 60.0);
	}
	return p_from + dir * max(t - 0.02, 0.0) * sqrt(rand());
}

void main() {
	uint s = gl_GlobalInvocationID.x;
	if (s >= params.source_count || results.data[s].visible > 0.999) {
		return;
	}
	rng = s * 1664525u + params.seed * 22695477u;
	rand();
	vec3 listener = params.listener;
	vec3 source = sources.data[s].xyz;
	float best = 1e9;
	vec3 p1 = listener;
	vec3 p2 = source; // The second turn; the sound itself where there is but one.
	bool two = false;

	if (guesses.data[s].w > 0.0 && clear_between(listener, guesses.data[s].xyz) && clear_between(guesses.data[s].xyz, source)) {
		p1 = guesses.data[s].xyz;
		best = distance(listener, p1) + distance(p1, source);
	}
	for (uint i = 0u; i < params.bend_count; i++) {
		bool near = (i & 1u) == 0u;
		vec3 p = candidate(near ? listener : source);
		float len = distance(listener, p) + distance(p, source);
		if (len < best && (near ? clear_between(p, source) : clear_between(listener, p))) {
			best = len;
			p1 = p;
		}
	}
	if (best > 1e8) {
		vec3 far[16];
		for (uint j = 0u; j < 16u; j++) {
			far[j] = candidate(source);
		}
		for (uint i = 0u; i < params.bend_count / 2u; i++) {
			vec3 p = candidate(listener);
			for (uint j = 0u; j < 16u; j++) {
				float len = distance(listener, p) + distance(p, far[j]) + distance(far[j], source);
				if (len < best && clear_between(p, far[j])) {
					best = len;
					p1 = p;
					p2 = far[j];
					two = true;
				}
			}
		}
	}
	if (best > 1e8) {
		return;
	}
	// Pull the way tight, as a string.
	float reach = best * (p1 == guesses.data[s].xyz ? 0.03 : 0.2); // (from the last way, a finer pull)
	for (uint i = 0u; i < 16u; i++) {
		for (uint j = 0u; j < 24u; j++) {
			vec3 q1 = p1 + sphere_dir() * reach * rand();
			vec3 q2 = two ? p2 + sphere_dir() * reach * rand() : source;
			float len = distance(listener, q1) + distance(q1, q2) + distance(q2, source);
			if (len < best && clear_between(listener, q1) && clear_between(q1, q2) && (!two || clear_between(q2, source))) {
				best = len;
				p1 = q1;
				p2 = q2;
			}
		}
		reach *= 0.65;
	}
	results.data[s].path_length = best;
	results.data[s].bend[0] = p1.x;
	results.data[s].bend[1] = p1.y;
	results.data[s].bend[2] = p1.z;
}

#endif
