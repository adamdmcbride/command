#[compute]

#version 450

#VERSION_DEFINES

// The average colour of a material's albedo texture, for shading traced reflection hits (one per
// material, once): 64 samples spread over a small mip, averaged into one slot of a buffer.

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D albedo_texture;
layout(set = 0, binding = 1, std430) restrict buffer MaterialAverages {
	vec4 data[];
}
averages;

layout(push_constant, std430) uniform Params {
	uint slot;
	uint pad0;
	uint pad1;
	uint pad2;
}
params;

shared vec4 sums[64];

void main() {
	uint i = gl_LocalInvocationIndex;
	vec2 uv = (vec2(float(i % 8u), float(i / 8u)) + 0.5) / 8.0;
	float lod = max(float(textureQueryLevels(albedo_texture)) - 5.0, 0.0);
	sums[i] = textureLod(albedo_texture, uv, lod);
	barrier();
	for (uint stride = 32u; stride > 0u; stride >>= 1u) {
		if (i < stride) {
			sums[i] += sums[i + stride];
		}
		barrier();
	}
	if (i == 0u) {
		averages.data[params.slot] = vec4(sums[0].rgb / 64.0, 1.0);
	}
}
