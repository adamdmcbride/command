#version 450
#extension GL_GOOGLE_include_directive : require
// Spatial upscale passes and the post pass, for upchain (one source, chosen with -D):
//   SGSR1        Snapdragon GSR 1 (else bilinear)
//   FUSED        the input is the HDR scene: the post pass (tonemap) is applied here, on the
//                output's pixels, so 1080p is written once (else the input is post's output)
//   FRAGMENT     a fragment shader (else compute, 8 x 8)
// Bindings: 0 picture, [1 glow when FUSED], then the output image (compute).
layout(push_constant, std430) uniform P {
	vec2 out_size;
	vec2 pixel;        // 1 / input size
	float sharpness;
	float exposure;
	float glow_strength;
} pc;
layout(binding = 0) uniform sampler2D picture;
#ifdef FUSED
layout(binding = 1) uniform sampler2D glow;
#include "post.glsl"
#endif
#ifdef FRAGMENT
layout(location = 0) in vec2 uv_in;
layout(location = 0) out vec4 shown;
#else
layout(local_size_x = 8, local_size_y = 8) in;
#ifdef FUSED
layout(binding = 2, rgba8) uniform writeonly image2D shown_image;
#else
layout(binding = 1, rgba8) uniform writeonly image2D shown_image;
#endif
#endif

#ifdef FUSED
// SGSR1 decides its edges on display-like values. The HDR scene goes through a cheap
// reversible curve (c / (1 + max), then a square root, about sRGB) for the decision and the
// change, and back to HDR for the one real tonemap of the result.
vec3 to_proxy(vec3 c) { c = max(c * pc.exposure, vec3(0.0)); return sqrt(c / (1.0 + max(c.r, max(c.g, c.b)))); }
vec3 from_proxy(vec3 p) { vec3 x = p * p; return x / max(1.0 - max(x.r, max(x.g, x.b)), 1e-4) / pc.exposure; }
vec3 sgsr_at(vec2 uv) { return to_proxy(textureLod(picture, uv, 0.0).rgb); }
#else
vec3 sgsr_at(vec2 uv) { return textureLod(picture, uv, 0.0).rgb; }
#endif
#define sgsr_pixel pc.pixel
#ifdef SGSR1
#include "sgsr1.glsl"
#endif

vec3 shade(vec2 uv, vec2 at) {
#ifdef SGSR1
	vec3 c = sgsr1(uv, sgsr_at(uv), pc.sharpness);
#ifdef FUSED
	c = from_proxy(c);
#endif
#else
	vec3 c = textureLod(picture, uv, 0.0).rgb;
#endif
#ifdef FUSED
	c = post(c, textureLod(glow, uv, 0.0).rgb, pc.exposure, pc.glow_strength, at);
#endif
	return c;
}

void main() {
#ifdef FRAGMENT
	shown = vec4(shade(uv_in, gl_FragCoord.xy), 1.0);
#else
	uvec2 g = gl_GlobalInvocationID.xy;
	if (any(greaterThanEqual(g, uvec2(pc.out_size)))) return;
	vec2 at = vec2(g) + 0.5;
	imageStore(shown_image, ivec2(g), vec4(shade(at / pc.out_size, at), 1.0));
#endif
}
