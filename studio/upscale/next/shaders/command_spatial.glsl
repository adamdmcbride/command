#version 450
// Command's own spatial upscalers, Catmull-Rom (CATMULL) and the edge filter (EDGE), for upchain.
// The maths is copied from Command's canvas shaders, godot/foundation/upscale_shaders_v1.gd in
// ~/Developer/Command (consts CATMULL and EDGE, game commit e46031da8), with `linear_picture`
// false (the input is the display-encoded rgba8 output of the post pass, as in the game).
// Interface as spatial.glsl (not FUSED): binding 0 the picture (linear sampler), push
// {out_size, pixel = 1 / input size, sharpness, exposure, glow_strength}; compute writes binding 1.
//   -DCATMULL or -DEDGE, -DFRAGMENT for a fragment shader (else compute, 8 x 8).
layout(push_constant, std430) uniform P {
	vec2 out_size;
	vec2 pixel;
	float sharpness;
	float exposure;
	float glow_strength;
} pc;
layout(binding = 0) uniform sampler2D picture;
#ifdef FRAGMENT
layout(location = 0) in vec2 uv_in;
layout(location = 0) out vec4 shown;
#else
layout(local_size_x = 8, local_size_y = 8) in;
layout(binding = 1, rgba8) uniform writeonly image2D shown_image;
#endif

vec3 at(vec2 uv) { return textureLod(picture, uv, 0.0).rgb; }

#ifdef CATMULL
// Catmull-Rom in five reads (the corners, which weigh least, are left out).
vec3 shade(vec2 uv) {
	vec2 pixel = pc.pixel;
	vec2 place = uv / pixel;
	vec2 c = floor(place - 0.5) + 0.5;
	vec2 f = place - c;
	vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
	vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
	vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
	vec2 w3 = f * f * (-0.5 + 0.5 * f);
	vec2 w12 = w1 + w2;
	vec2 m = (c + w2 / w12) * pixel;
	vec2 l = (c - 1.0) * pixel;
	vec2 r = (c + 2.0) * pixel;
	vec3 sum = at(m) * (w12.x * w12.y) + at(vec2(l.x, m.y)) * (w0.x * w12.y) + at(vec2(r.x, m.y)) * (w3.x * w12.y) + at(vec2(m.x, l.y)) * (w12.x * w0.y) + at(vec2(m.x, r.y)) * (w12.x * w3.y);
	float all_ = w12.x * w12.y + w0.x * w12.y + w3.x * w12.y + w12.x * w0.y + w12.x * w3.y;
	return clamp(sum / all_, 0.0, 1.0);
}
#endif

#ifdef EDGE
// Along the edge, not across it: the slope of four neighbours says which way, and two reads on
// either side along it are mixed in. Six or seven reads.
float bright(vec3 c) { return dot(c, vec3(0.3, 0.6, 0.1)); }
vec3 shade(vec2 uv) {
	vec2 pixel = pc.pixel;
	vec3 c = at(uv);
	float l = bright(at(uv - vec2(pixel.x, 0.0)));
	float r = bright(at(uv + vec2(pixel.x, 0.0)));
	float u = bright(at(uv - vec2(0.0, pixel.y)));
	float d = bright(at(uv + vec2(0.0, pixel.y)));
	vec2 along = vec2(u - d, r - l);
	float size = abs(along.x) + abs(along.y);
	if (size > 0.06) {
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
#endif

void main() {
#ifdef FRAGMENT
	shown = vec4(shade(uv_in), 1.0);
#else
	uvec2 g = gl_GlobalInvocationID.xy;
	if (any(greaterThanEqual(g, uvec2(pc.out_size)))) return;
	vec2 at_ = vec2(g) + 0.5;
	imageStore(shown_image, ivec2(g), vec4(shade(at_ / pc.out_size), 1.0));
#endif
}
