// What a ray hits, shaded where it is (Command R-0478): the hit triangle's normal and texture coordinates, read from
// its mesh by device address as the path tracer does (raytracing_hit_inc.glsl), its material's colour, texture and
// glow (RTSunShadow::hit_surface()), lit by the sun through a shadow ray, and by the ambient light. Not lit by
// omni and spot lights; a material's own shader code is not run (its first colour and texture are taken).
// The includer names the first of three bindings, HIT_BINDING, and has set 1; tlas is the casters' TLAS.

#include "../raytracing/raytracing_inc.glsl"
#include "../raytracing/raytracing_hit_inc.glsl"

struct HitSurface {
	GeometryData geom;
	vec4 albedo; // rgb; w: 1 where unshaded.
	vec4 emission; // rgb.
	vec4 uv; // Scale, offset.
	uvec4 textures; // x: albedo, y: emission: 1 + its place in hit_textures (0: none).
};

layout(set = 0, binding = HIT_BINDING, std430) restrict readonly buffer HitSurfaces {
	HitSurface data[];
}
hit_surfaces;
layout(set = 0, binding = HIT_BINDING + 1, std430) restrict readonly buffer HitInstances {
	uint data[]; // A TLAS instance's surface above (by its place in the TLAS).
}
hit_instances;
layout(set = 0, binding = HIT_BINDING + 2) uniform sampler hit_sampler;
layout(set = 1, binding = 0) uniform texture2D hit_textures[];

struct Hit {
	float t;
	uint surface;
	uint primitive;
	vec2 bary;
	mat4x3 to_world;
	mat4x3 to_object;
};

#define HIT_LOAD(m_rq, m_hit)                                                                 \
	m_hit.t = rayQueryGetIntersectionTEXT(m_rq, true);                                        \
	m_hit.primitive = uint(rayQueryGetIntersectionPrimitiveIndexEXT(m_rq, true));             \
	m_hit.bary = rayQueryGetIntersectionBarycentricsEXT(m_rq, true);                          \
	m_hit.to_world = mat4x3(rayQueryGetIntersectionObjectToWorldEXT(m_rq, true));             \
	m_hit.to_object = mat4x3(rayQueryGetIntersectionWorldToObjectEXT(m_rq, true));

// The surface's normal at a hit (its vertices' mixed: smooth), against the ray.
vec3 hit_normal(Hit p_hit, vec3 p_dir) {
	GeometryData geom = hit_surfaces.data[p_hit.surface].geom;
	if (geom.vertex_address == 0ul || geom.normal_byte_offset == OFFSET_NONE) {
		return -p_dir;
	}
	uint i0, i1, i2;
	get_triangle_indices_ex(geom, p_hit.primitive, i0, i1, i2);
	vec3 bary = vec3(1.0 - p_hit.bary.x - p_hit.bary.y, p_hit.bary);
	vec3 n = fetch_tbn(geom, i0, i1, i2, bary).normal;
	// (the instance's transform includes the stretch of a compressed mesh's positions, which its normals lack)
	n = normalize((n * vec3(geom.aabb_size_x, geom.aabb_size_y, geom.aabb_size_z)) * mat3(p_hit.to_object));
	return dot(n, p_dir) > 0.0 ? -n : n;
}

vec3 hit_vertex(GeometryData p_geom, uint p_index) {
	if ((p_geom.flags & FLAG_COMPRESSED) != 0u) {
		Uint32Buffer b = Uint32Buffer(p_geom.vertex_address);
		uint a = b.v[p_index * 2u];
		return vec3(float(a & 0xFFFFu), float(a >> 16), float(b.v[p_index * 2u + 1u] & 0xFFFFu)) / 65535.0;
	}
	FloatBuffer b = FloatBuffer(p_geom.vertex_address);
	return vec3(b.v[p_index * 3u], b.v[p_index * 3u + 1u], b.v[p_index * 3u + 2u]);
}

// The light a hit sends back along the ray. p_footprint: how wide the ray is there.
vec3 hit_shade(Hit p_hit, vec3 p_origin, vec3 p_dir, float p_footprint, vec3 p_to_light, vec3 p_sun, vec3 p_ambient) {
	HitSurface s = hit_surfaces.data[p_hit.surface];
	vec3 albedo = s.albedo.rgb;
	vec3 emission = s.emission.rgb;
	if ((s.textures.x | s.textures.y) != 0u && s.geom.vertex_address != 0ul) {
		uint i0, i1, i2;
		get_triangle_indices_ex(s.geom, p_hit.primitive, i0, i1, i2);
		vec2 uv0 = fetch_uv(s.geom, i0, i1, i2, vec3(1.0, 0.0, 0.0)) * s.uv.xy;
		vec2 du = fetch_uv(s.geom, i0, i1, i2, vec3(0.0, 1.0, 0.0)) * s.uv.xy - uv0;
		vec2 dv = fetch_uv(s.geom, i0, i1, i2, vec3(0.0, 0.0, 1.0)) * s.uv.xy - uv0;
		vec2 uv = uv0 + du * p_hit.bary.x + dv * p_hit.bary.y + s.uv.zw;
		// The texture's level: how much of it the ray's width covers.
		mat3 m = mat3(p_hit.to_world);
		vec3 v0 = m * hit_vertex(s.geom, i0);
		float area = length(cross(m * hit_vertex(s.geom, i1) - v0, m * hit_vertex(s.geom, i2) - v0));
		float covered = p_footprint * sqrt(abs(du.x * dv.y - du.y * dv.x) / max(area, 1e-12));
		if (s.textures.x != 0u) {
			vec2 size = vec2(textureSize(sampler2D(hit_textures[nonuniformEXT(s.textures.x - 1u)], hit_sampler), 0));
			albedo *= textureLod(sampler2D(hit_textures[nonuniformEXT(s.textures.x - 1u)], hit_sampler), uv, log2(max(covered * max(size.x, size.y), 1.0))).rgb;
		}
		if (s.textures.y != 0u) {
			vec2 size = vec2(textureSize(sampler2D(hit_textures[nonuniformEXT(s.textures.y - 1u)], hit_sampler), 0));
			emission += textureLod(sampler2D(hit_textures[nonuniformEXT(s.textures.y - 1u)], hit_sampler), uv, log2(max(covered * max(size.x, size.y), 1.0))).rgb;
		}
	}
	if (s.albedo.w > 0.5) {
		return albedo + emission;
	}
	vec3 n = hit_normal(p_hit, p_dir);
	float lit = max(dot(n, p_to_light), 0.0);
	if (lit > 0.0) {
		vec3 from = p_origin + p_dir * p_hit.t + n * max(p_footprint, p_hit.t * 1e-4);
		rayQueryEXT sq;
		rayQueryInitializeEXT(sq, tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, 0x37 /* RTSunShadow::MASK_HIT_SHADOW_RAYS */, from, 0.0, p_to_light, 100000.0);
		while (rayQueryProceedEXT(sq)) {
		}
		if (rayQueryGetIntersectionTypeEXT(sq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
			lit = 0.0;
		}
	}
	return albedo * (p_sun * lit + p_ambient) + emission;
}
