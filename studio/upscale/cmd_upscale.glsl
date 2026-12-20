#version 450
#extension GL_GOOGLE_include_directive : require
// Command's own upscaler (R-0695, docs/render-plan/one-frame/CMD_UPSCALE.md): one source, the
// version chosen with -D switches, so each hardware class gets the mix that measures best.
//   KERNEL_CATMULL | KERNEL_EDGE | KERNEL_SGSR1   reconstruction (default bilinear)
//   SHARPEN        clamped adaptive sharpen inside this pass (bilinear and Catmull-Rom; the edge
//                  filter and SGSR 1 sharpen on their own)
//   GATHER         SHARPEN reads its 2 x 2 neighbourhood with one textureGather (else 4 reads)
//   HALF           the sharpen and kernel-weight maths in 16-bit floats
//   FUSED          the input is the HDR scene; the post pass runs on the output's pixels, so the
//                  1080p picture is written once (else the input is post's display-encoded output)
//   FRAGMENT       a fragment shader (else compute, 8 x 8)
// Interface as spatial.glsl: binding 0 picture, [1 glow when FUSED], then the output image
// (compute); push {out_size, pixel = 1 / input size, sharpness, exposure, glow_strength}.
#ifdef HALF
#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require
#define H float16_t
#define H2 f16vec2
#define H3 f16vec3
#else
#define H float
#define H2 vec2
#define H3 vec3
#endif
layout(push_constant, std430) uniform P {
	vec2 out_size;
	vec2 pixel;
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

// Reconstruction works on display-like values. With FUSED the HDR scene goes through the cheap
// reversible curve spatial.glsl uses, and back to HDR before the one real tonemap.
#ifdef FUSED
vec3 to_proxy(vec3 c) { c = max(c * pc.exposure, vec3(0.0)); return sqrt(c / (1.0 + max(c.r, max(c.g, c.b)))); }
vec3 from_proxy(vec3 p) { vec3 x = p * p; return x / max(1.0 - max(x.r, max(x.g, x.b)), 1e-4) / pc.exposure; }
float green_proxy(float g) { g = max(g * pc.exposure, 0.0); return sqrt(g / (1.0 + g)); }
#else
vec3 to_proxy(vec3 c) { return c; }
vec3 from_proxy(vec3 p) { return p; }
float green_proxy(float g) { return g; }
#endif
vec3 at(vec2 uv) { return to_proxy(textureLod(picture, uv, 0.0).rgb); }

#ifdef KERNEL_SGSR1
vec3 sgsr_at(vec2 uv) { return at(uv); }
#define sgsr_pixel pc.pixel
#include "sgsr1.glsl"
#endif

#if defined(KERNEL_CATMULL)
// Catmull-Rom in five reads (the corners, which weigh least, are left out); Command's canvas maths.
vec3 kernel(vec2 uv) {
	vec2 place = uv / pc.pixel;
	vec2 c = floor(place - 0.5) + 0.5;
	H2 f = H2(place - c);
	H2 w0 = f * (H(-0.5) + f * (H(1.0) - H(0.5) * f));
	H2 w1 = H(1.0) + f * f * (H(-2.5) + H(1.5) * f);
	H2 w2 = f * (H(0.5) + f * (H(2.0) - H(1.5) * f));
	H2 w3 = f * f * (H(-0.5) + H(0.5) * f);
	H2 w12 = w1 + w2;
	vec2 m = (c + vec2(w2 / w12)) * pc.pixel;
	vec2 l = (c - 1.0) * pc.pixel;
	vec2 r = (c + 2.0) * pc.pixel;
	vec3 sum = at(m) * float(w12.x * w12.y) + at(vec2(l.x, m.y)) * float(w0.x * w12.y) + at(vec2(r.x, m.y)) * float(w3.x * w12.y)
			+ at(vec2(m.x, l.y)) * float(w12.x * w0.y) + at(vec2(m.x, r.y)) * float(w12.x * w3.y);
	float all_ = float(w12.x * w12.y + w0.x * w12.y + w3.x * w12.y + w12.x * w0.y + w12.x * w3.y);
	return clamp(sum / all_, 0.0, 1.0);
}
#elif defined(KERNEL_EDGE)
// Command's edge filter: blend along the edge, not across it, then a clamped sharpen.
float bright(vec3 c) { return dot(c, vec3(0.3, 0.6, 0.1)); }
vec3 kernel(vec2 uv) {
	vec2 pixel = pc.pixel;
	vec3 c = at(uv);
	float l = bright(at(uv - vec2(pixel.x, 0.0)));
	float r = bright(at(uv + vec2(pixel.x, 0.0)));
	float u = bright(at(uv - vec2(0.0, pixel.y)));
	float d = bright(at(uv + vec2(0.0, pixel.y)));
	vec2 along = vec2(u - d, r - l);
	if (abs(along.x) + abs(along.y) > 0.06) {
		along = along / max(abs(along.x), abs(along.y)) * pixel * 0.6;
		c = mix(c, (at(uv + along) + at(uv - along)) * 0.5, 0.7);
	}
	float middle = (l + r + u + d) * 0.25;
	float b = bright(c);
	float low = min(min(l, r), min(u, d));
	float high = max(max(l, r), max(u, d));
	c += clamp((b - middle) * pc.sharpness, min(low - b, 0.0), max(high - b, 0.0));
	return clamp(c, 0.0, 1.0);
}
#elif defined(KERNEL_SGSR1)
vec3 kernel(vec2 uv) { return sgsr1(uv, at(uv), pc.sharpness); }
#else
vec3 kernel(vec2 uv) { return at(uv); }
#endif

#if defined(SHARPEN) && !defined(KERNEL_EDGE) && !defined(KERNEL_SGSR1)
// Clamped adaptive sharpen on the green of the 2 x 2 input texels around uv: push the pixel away
// from their mean, never past their range, less where contrast is already high (CAS-like).
vec3 sharpen(vec2 uv, vec3 c) {
#ifdef GATHER
	vec4 g4 = textureGather(picture, uv, 1);
#else
	// the same four texel centres textureGather returns, in its order (i0j1, i1j1, i1j0, i0j0)
	vec2 t0 = (floor(uv / pc.pixel - 0.5) + 0.5) * pc.pixel;
	vec2 t1 = t0 + pc.pixel;
	vec4 g4 = vec4(textureLod(picture, vec2(t0.x, t1.y), 0.0).g, textureLod(picture, t1, 0.0).g,
			textureLod(picture, vec2(t1.x, t0.y), 0.0).g, textureLod(picture, t0, 0.0).g);
#endif
	H a = H(green_proxy(g4.x)), b = H(green_proxy(g4.y)), d = H(green_proxy(g4.z)), e = H(green_proxy(g4.w));
	H lo = min(min(a, b), min(d, e));
	H hi = max(max(a, b), max(d, e));
	H mean = (a + b + d + e) * H(0.25);
	H g = H(c.g);
	H amount = H(pc.sharpness) * clamp(H(1.0) - (hi - lo) * H(2.0), H(0.0), H(1.0));
	H change = clamp((g - mean) * amount, lo - g, hi - g);
	return clamp(c + vec3(float(change)), 0.0, 1.0);
}
#else
vec3 sharpen(vec2 uv, vec3 c) { return c; }
#endif

vec3 shade(vec2 uv, vec2 at_) {
	vec3 c = sharpen(uv, kernel(uv));
#ifdef FUSED
	c = post(from_proxy(c), textureLod(glow, uv, 0.0).rgb, pc.exposure, pc.glow_strength, at_);
#endif
	return c;
}

void main() {
#ifdef FRAGMENT
	shown = vec4(shade(uv_in, gl_FragCoord.xy), 1.0);
#else
	uvec2 g = gl_GlobalInvocationID.xy;
	if (any(greaterThanEqual(g, uvec2(pc.out_size)))) return;
	vec2 at_ = vec2(g) + 0.5;
	imageStore(shown_image, ivec2(g), vec4(shade(at_ / pc.out_size, at_), 1.0));
#endif
}
