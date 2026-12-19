#pragma once

// WSI has already checked for an unscaled, single-layer BGRA8 presentation.
// Binding zero contains the Metal resource ID of the source texture.
inline constexpr char command_present_shader[] = R"metal(
#include <metal_stdlib>
using namespace metal;

struct Source {
	texture2d<float, access::read> pixels [[id(0)]];
};

vertex float4 present_vertex(uint i [[vertex_id]]) {
	return float4(i == 1 ? 3.0 : -1.0, i == 2 ? 3.0 : -1.0, 0.0, 1.0);
}

fragment float4 present_opaque(float4 position [[position]], constant Source &src [[buffer(0)]]) {
	return float4(src.pixels.read(uint2(position.xy)).rgb, 1.0);
}

fragment float4 present_rgba(float4 position [[position]], constant Source &src [[buffer(0)]]) {
	return src.pixels.read(uint2(position.xy));
}
)metal";
