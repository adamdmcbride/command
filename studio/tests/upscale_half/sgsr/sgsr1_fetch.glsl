// Check build of studio/upscale/sgsr1.glsl for the gather build (R-0670): the twelve green
// reads as exact texelFetch (clamped to the edge) instead of filtered reads at texel centres.
// sgsr1_gather.glsl must give the same picture as this one.
// Snapdragon Game Super Resolution 1, one pass (sgsr/v1/include/glsl/sgsr1_shader_mobile.frag),
// as Command's canvas port godot/foundation/spatial_upscaler_v1.gd has it: gathers written as
// single reads. Copyright (c) 2023, Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause.
// Needs: vec3 sgsr_at(vec2 uv) (the picture in display-like units, 0..1) and sgsr_pixel (1 / input size).
float sgsr_lanczos(float x) {
	float a = x - 4.0;
	float b = x * a - a;
	return b * a * a;
}
vec2 sgsr_weigh(vec2 to, float c, float spread) {
	float w = sgsr_lanczos(dot(to, to) * 0.55 + clamp(abs(c) * spread, 0.0, 1.0));
	return vec2(w, w * c);
}
float sgsr_green(vec2 base, vec2 by) {
	ivec2 t = clamp(ivec2(floor(base + by)), ivec2(0), textureSize(picture, 0) - 1);
	return texelFetch(picture, t, 0).g;
}
// The colour at uv; `color` is sgsr_at(uv), `sharpness` 0..1 (Command uses 0.5).
vec3 sgsr1(vec2 uv, vec3 color, float sharpness) {
	vec2 place = uv / sgsr_pixel - 0.5;
	vec2 whole = floor(place);
	vec2 pl = place - whole;
	vec2 base = whole + 0.5;
	float f = sgsr_green(base, vec2(0.0, 0.0));
	float j = sgsr_green(base, vec2(0.0, 1.0));
	if (abs(f - j) + abs(color.g - j) + abs(color.g - f) > 8.0 / 255.0) {
		float g = sgsr_green(base, vec2(1.0, 0.0));
		float k = sgsr_green(base, vec2(1.0, 1.0));
		float b = sgsr_green(base, vec2(0.0, -1.0));
		float c = sgsr_green(base, vec2(1.0, -1.0));
		float e = sgsr_green(base, vec2(-1.0, 0.0));
		float h = sgsr_green(base, vec2(2.0, 0.0));
		float i = sgsr_green(base, vec2(-1.0, 1.0));
		float l = sgsr_green(base, vec2(2.0, 1.0));
		float n = sgsr_green(base, vec2(0.0, 2.0));
		float o = sgsr_green(base, vec2(1.0, 2.0));
		float mean = (f + j + g + k) * 0.25;
		float m = color.g - mean;
		f -= mean; j -= mean; g -= mean; k -= mean; b -= mean; c -= mean; e -= mean; h -= mean; i -= mean; l -= mean; n -= mean; o -= mean;
		float sum = abs(f) + abs(j) + abs(g) + abs(k) + abs(b) + abs(c) + abs(e) + abs(h) + abs(i) + abs(l) + abs(n) + abs(o);
		float spread = 2.181818 / max(sum, 0.0001);
		vec2 w = sgsr_weigh(pl - vec2(0.0, -1.0), b, spread) + sgsr_weigh(pl - vec2(1.0, -1.0), c, spread)
				+ sgsr_weigh(pl - vec2(-1.0, 0.0), e, spread) + sgsr_weigh(pl, f, spread) + sgsr_weigh(pl - vec2(1.0, 0.0), g, spread) + sgsr_weigh(pl - vec2(2.0, 0.0), h, spread)
				+ sgsr_weigh(pl - vec2(-1.0, 1.0), i, spread) + sgsr_weigh(pl - vec2(0.0, 1.0), j, spread) + sgsr_weigh(pl - vec2(1.0, 1.0), k, spread) + sgsr_weigh(pl - vec2(2.0, 1.0), l, spread)
				+ sgsr_weigh(pl - vec2(0.0, 2.0), n, spread) + sgsr_weigh(pl - vec2(1.0, 2.0), o, spread);
		float y = clamp((1.0 + 2.0 * sharpness) * w.y / w.x, min(min(f, j), min(g, k)), max(max(f, j), max(g, k)));
		color = clamp(color + clamp(y - m, -23.0 / 255.0, 23.0 / 255.0), 0.0, 1.0);
	}
	return color;
}
