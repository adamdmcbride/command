// The alpha-cut casters' records (RTSunShadow::get_alpha_record()): whether a candidate hit is solid there.
// The includer names the first of four bindings, ALPHA_BINDING.

struct AlphaRecord {
	uint uv_base; // In words.
	uint index_base;
	uint texture_index;
	float threshold;
	vec2 uv_mul; // The material's UV scale and offset (uv1_scale, uv1_offset).
	vec2 uv_add;
};
layout(set = 0, binding = ALPHA_BINDING, std430) restrict readonly buffer AlphaRecords {
	AlphaRecord data[];
}
alpha_records;
layout(set = 0, binding = ALPHA_BINDING + 1, std430) restrict readonly buffer AlphaGeometry {
	uint data[];
}
alpha_geometry;
#define ALPHA_TEXTURES 16
layout(set = 0, binding = ALPHA_BINDING + 2) uniform texture2D alpha_textures[ALPHA_TEXTURES];
layout(set = 0, binding = ALPHA_BINDING + 3) uniform sampler alpha_sampler;

// Whether an alpha-cut candidate hit is solid there.
bool alpha_solid(uint p_record, uint p_primitive, vec2 p_bary) {
	AlphaRecord r = alpha_records.data[p_record];
	uint i = r.index_base + p_primitive * 3u;
	uint i0 = alpha_geometry.data[i], i1 = alpha_geometry.data[i + 1u], i2 = alpha_geometry.data[i + 2u];
	vec2 uv0 = uintBitsToFloat(uvec2(alpha_geometry.data[r.uv_base + i0 * 2u], alpha_geometry.data[r.uv_base + i0 * 2u + 1u]));
	vec2 uv1 = uintBitsToFloat(uvec2(alpha_geometry.data[r.uv_base + i1 * 2u], alpha_geometry.data[r.uv_base + i1 * 2u + 1u]));
	vec2 uv2 = uintBitsToFloat(uvec2(alpha_geometry.data[r.uv_base + i2 * 2u], alpha_geometry.data[r.uv_base + i2 * 2u + 1u]));
	vec2 uv = uv0 * (1.0 - p_bary.x - p_bary.y) + uv1 * p_bary.x + uv2 * p_bary.y;
	uv = uv * r.uv_mul + r.uv_add;
	float a = textureLod(sampler2D(alpha_textures[nonuniformEXT(r.texture_index)], alpha_sampler), uv, 0.0).a;
	return a >= r.threshold;
}
