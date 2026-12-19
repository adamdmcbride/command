// RT-BAKE: the lightmapper's trace_ray() on the device's ray tracer (Metal ray tracing on Apple
// GPUs, VK_KHR_ray_query elsewhere), with the results and conventions of the grid tracer in
// lm_compute.glsl. One bottom-level structure holds every triangle in the order of the
// `triangles` buffer, so a hit's primitive index is the triangle's index.

layout(set = 0, binding = 14) uniform accelerationStructureEXT bake_tlas;

uint trace_ray(vec3 p_from, vec3 p_to, bool p_any_hit, out float r_distance, out vec3 r_normal, out uint r_triangle, out vec3 r_barycentric) {
	vec3 rel = p_to - p_from;
	float rel_len = length(rel);
	if (!(rel_len > bake_params.bias)) {
		return RAY_MISS;
	}
	vec3 dir = rel / rel_len;

	rayQueryEXT rq;
	if (p_any_hit) {
		rayQueryInitializeEXT(rq, bake_tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, 0xFF, p_from, bake_params.bias, dir, rel_len);
		while (rayQueryProceedEXT(rq)) {
		}
		return rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT ? RAY_MISS : RAY_ANY;
	}

	rayQueryInitializeEXT(rq, bake_tlas, gl_RayFlagsOpaqueEXT, 0xFF, p_from, bake_params.bias, dir, rel_len);
	while (rayQueryProceedEXT(rq)) {
	}
	if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
		return RAY_MISS;
	}

	r_triangle = uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, true));
	vec2 uv = rayQueryGetIntersectionBarycentricsEXT(rq, true);
	r_distance = rayQueryGetIntersectionTEXT(rq, true);

	vec3 vtx0 = vertices.data[triangles.data[r_triangle].indices.x].position;
	vec3 vtx1 = vertices.data[triangles.data[r_triangle].indices.y].position;
	vec3 vtx2 = vertices.data[triangles.data[r_triangle].indices.z].position;
	r_normal = -normalize(cross(vtx0 - vtx1, vtx0 - vtx2));
	bool backface = dot(r_normal, dir) >= 0.0;

	if (backface) {
		// Where a front and a back face lie in one plane the front face must win (the grid tracer
		// biases it nearer): look for one within the bias of this hit, culling this hit's facing.
		bool ff = rayQueryGetIntersectionFrontFaceEXT(rq, true);
		rayQueryEXT fq;
		rayQueryInitializeEXT(fq, bake_tlas, gl_RayFlagsOpaqueEXT | (ff ? gl_RayFlagsCullFrontFacingTrianglesEXT : gl_RayFlagsCullBackFacingTrianglesEXT), 0xFF, p_from, bake_params.bias, dir, min(r_distance + bake_params.bias, rel_len));
		while (rayQueryProceedEXT(fq)) {
		}
		if (rayQueryGetIntersectionTypeEXT(fq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
			backface = false;
			r_triangle = uint(rayQueryGetIntersectionPrimitiveIndexEXT(fq, true));
			uv = rayQueryGetIntersectionBarycentricsEXT(fq, true);
			r_distance = rayQueryGetIntersectionTEXT(fq, true);
			vtx0 = vertices.data[triangles.data[r_triangle].indices.x].position;
			vtx1 = vertices.data[triangles.data[r_triangle].indices.y].position;
			vtx2 = vertices.data[triangles.data[r_triangle].indices.z].position;
			r_normal = -normalize(cross(vtx0 - vtx1, vtx0 - vtx2));
		}
	}

	r_barycentric = vec3(1.0 - uv.x - uv.y, uv);
	if (!backface) {
		r_distance = max(bake_params.bias, r_distance - bake_params.bias);
	}
	switch (triangles.data[r_triangle].cull_mode) {
		case CULL_DISABLED:
			backface = false;
			break;
		case CULL_FRONT:
			backface = !backface;
			break;
		default:
			break;
	}
	return backface ? RAY_BACK : RAY_FRONT;
}
