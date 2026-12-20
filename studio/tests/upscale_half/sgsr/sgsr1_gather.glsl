// Gather build of studio/upscale/sgsr1.glsl (claude/upscale-temporal 37967744f), R-0670:
// the same arithmetic, with the twelve green reads made as five textureGather calls (as
// Qualcomm's sgsr1_shader_mobile.frag has them). Separate (not FUSED) chain only: the gather
// reads the stored green, so it needs sgsr_at to be the plain texture. Needs `picture`.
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
// The colour at uv; `color` is sgsr_at(uv), `sharpness` 0..1 (Command uses 0.5).
vec3 sgsr1(vec2 uv, vec3 color, float sharpness) {
	vec2 place = uv / sgsr_pixel - 0.5;
	vec2 whole = floor(place);
	vec2 pl = place - whole;
	vec2 base = whole + 0.5;
	// textureGather order: x (u0,v1), y (u1,v1), z (u1,v0), w (u0,v0) around the corner given.
	vec4 fgjk = textureGather(picture, (whole + vec2(1.0, 1.0)) * sgsr_pixel, 1);
	float f = fgjk.w, g = fgjk.z, j = fgjk.x, k = fgjk.y;
	if (abs(f - j) + abs(color.g - j) + abs(color.g - f) > 8.0 / 255.0) {
		vec4 bc = textureGather(picture, (whole + vec2(1.0, 0.0)) * sgsr_pixel, 1);
		vec4 ei = textureGather(picture, (whole + vec2(0.0, 1.0)) * sgsr_pixel, 1);
		vec4 hl = textureGather(picture, (whole + vec2(2.0, 1.0)) * sgsr_pixel, 1);
		vec4 no = textureGather(picture, (whole + vec2(1.0, 2.0)) * sgsr_pixel, 1);
		float b = bc.w, c = bc.z, e = ei.w, i = ei.x, h = hl.z, l = hl.y, n = no.x, o = no.y;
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
