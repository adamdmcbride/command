// Half-precision build of studio/upscale/sgsr1.glsl (claude/upscale-temporal 37967744f), R-0670:
// the same code with the colour, weight and edge values mediump (as Qualcomm's
// sgsr1_shader_mobile.frag has them); the positions stay highp. Built with
// spirv-opt --convert-relaxed-to-half, the mediump arithmetic becomes 16-bit floats.
// Snapdragon Game Super Resolution 1, one pass (sgsr/v1/include/glsl/sgsr1_shader_mobile.frag),
// as Command's canvas port godot/foundation/spatial_upscaler_v1.gd has it: gathers written as
// single reads. Copyright (c) 2023, Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause.
// Needs: vec3 sgsr_at(vec2 uv) (the picture in display-like units, 0..1) and sgsr_pixel (1 / input size).
mediump float sgsr_lanczos(mediump float x) {
	mediump float a = x - 4.0;
	mediump float b = x * a - a;
	return b * a * a;
}
mediump vec2 sgsr_weigh(mediump vec2 to, mediump float c, mediump float spread) {
	mediump float w = sgsr_lanczos(dot(to, to) * 0.55 + clamp(abs(c) * spread, 0.0, 1.0));
	return vec2(w, w * c);
}
mediump float sgsr_green(highp vec2 base, highp vec2 by) { return sgsr_at((base + by) * sgsr_pixel).g; }
// The colour at uv; `color` is sgsr_at(uv), `sharpness` 0..1 (Command uses 0.5).
mediump vec3 sgsr1(highp vec2 uv, mediump vec3 color, mediump float sharpness) {
	highp vec2 place = uv / sgsr_pixel - 0.5;
	highp vec2 whole = floor(place);
	mediump vec2 pl = place - whole;
	highp vec2 base = whole + 0.5;
	mediump float f = sgsr_green(base, vec2(0.0, 0.0));
	mediump float j = sgsr_green(base, vec2(0.0, 1.0));
	if (abs(f - j) + abs(color.g - j) + abs(color.g - f) > 8.0 / 255.0) {
		mediump float g = sgsr_green(base, vec2(1.0, 0.0));
		mediump float k = sgsr_green(base, vec2(1.0, 1.0));
		mediump float b = sgsr_green(base, vec2(0.0, -1.0));
		mediump float c = sgsr_green(base, vec2(1.0, -1.0));
		mediump float e = sgsr_green(base, vec2(-1.0, 0.0));
		mediump float h = sgsr_green(base, vec2(2.0, 0.0));
		mediump float i = sgsr_green(base, vec2(-1.0, 1.0));
		mediump float l = sgsr_green(base, vec2(2.0, 1.0));
		mediump float n = sgsr_green(base, vec2(0.0, 2.0));
		mediump float o = sgsr_green(base, vec2(1.0, 2.0));
		mediump float mean = (f + j + g + k) * 0.25;
		mediump float m = color.g - mean;
		f -= mean; j -= mean; g -= mean; k -= mean; b -= mean; c -= mean; e -= mean; h -= mean; i -= mean; l -= mean; n -= mean; o -= mean;
		mediump float sum = abs(f) + abs(j) + abs(g) + abs(k) + abs(b) + abs(c) + abs(e) + abs(h) + abs(i) + abs(l) + abs(n) + abs(o);
		mediump float spread = 2.181818 / max(sum, 0.0001);
		mediump vec2 w = sgsr_weigh(pl - vec2(0.0, -1.0), b, spread) + sgsr_weigh(pl - vec2(1.0, -1.0), c, spread)
				+ sgsr_weigh(pl - vec2(-1.0, 0.0), e, spread) + sgsr_weigh(pl, f, spread) + sgsr_weigh(pl - vec2(1.0, 0.0), g, spread) + sgsr_weigh(pl - vec2(2.0, 0.0), h, spread)
				+ sgsr_weigh(pl - vec2(-1.0, 1.0), i, spread) + sgsr_weigh(pl - vec2(0.0, 1.0), j, spread) + sgsr_weigh(pl - vec2(1.0, 1.0), k, spread) + sgsr_weigh(pl - vec2(2.0, 1.0), l, spread)
				+ sgsr_weigh(pl - vec2(0.0, 2.0), n, spread) + sgsr_weigh(pl - vec2(1.0, 2.0), o, spread);
		mediump float y = clamp((1.0 + 2.0 * sharpness) * w.y / w.x, min(min(f, j), min(g, k)), max(max(f, j), max(g, k)));
		color = clamp(color + clamp(y - m, -23.0 / 255.0, 23.0 / 255.0), 0.0, 1.0);
	}
	return color;
}
