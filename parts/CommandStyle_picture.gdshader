shader_type canvas_item;
uniform sampler2D screen : hint_screen_texture, repeat_disable, filter_linear;
uniform int style;
uniform float strength = 1.0;
uniform float unit = 1.0;

float bright(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
float dice(vec2 at) { return fract(sin(dot(at, vec2(12.9898, 78.233))) * 43758.5453); }
vec3 vivid(vec3 c, float much) { return max(mix(vec3(bright(c)), c, much), 0.0); }

// Light in so many steps; each edge is as sharp as the picture allows.
vec3 steps(vec3 c, float count) {
	float light = max(bright(c), 0.001);
	float at = light * count;
	float soft = clamp(fwidth(at), 0.1, 0.5);
	float part = floor(at) + smoothstep(0.5 - soft, 0.5 + soft, fract(at));
	return c * mix(1.0, (part + 0.35) / count / light, 0.8);
}

float hatch(vec2 at, float turn, float dark) {
	float line = abs(fract((at.x * cos(turn) + at.y * sin(turn)) / 7.0 + 0.04 * sin(at.y / 23.0)) - 0.5) * 2.0;
	return 1.0 - smoothstep(dark - 0.15, dark + 0.15, line);
}

// The calmest of four corners round it (Kuwahara): brush strokes.
vec3 brush(vec2 at, vec2 pixel) {
	vec3 best = vec3(0.0);
	float least = 1e9;
	for (int corner = 0; corner < 4; corner++) {
		vec2 side = vec2(corner % 2 == 0 ? 1.0 : -1.0, corner < 2 ? 1.0 : -1.0);
		vec3 sum = vec3(0.0), squares = vec3(0.0);
		for (int i = 0; i < 16; i++) {
			vec3 c = textureLod(screen, at + side * vec2(float(i % 4), float(i / 4)) * pixel * 2.2, 0.0).rgb;
			sum += c;
			squares += c * c;
		}
		sum /= 16.0;
		vec3 spread = squares / 16.0 - sum * sum;
		float rough = spread.r + spread.g + spread.b;
		if (rough < least) { least = rough; best = sum; }
	}
	return best;
}

void fragment() {
	vec2 at = SCREEN_UV, pixel = SCREEN_PIXEL_SIZE * unit, place = at / SCREEN_PIXEL_SIZE / unit;
	vec3 was = textureLod(screen, at, 0.0).rgb, c = was;
	float middle = length(at - 0.5);
	if (style == 1) { // toon
		c = vivid(steps(c, 6.0), 1.35);
	} else if (style == 2) { // comic
		float light = bright(c);
		vec2 grid = mat2(vec2(0.707, 0.707), vec2(-0.707, 0.707)) * place / 6.0;
		float dot_ = length(fract(grid) - 0.5);
		float ink = smoothstep(0.06, -0.06, dot_ - (0.5 - light) * 1.1);
		c = vivid(steps(c * 1.15, 4.0), 1.6) * mix(1.0, 0.45, ink);
	} else if (style == 3) { // painting
		float turn = sin(place.x / 37.0) + sin(place.y / 29.0 + place.x / 61.0); // a hand's
		c = vivid(brush(at + vec2(cos(turn * 3.0), sin(turn * 3.0)) * pixel * 2.5, pixel), 1.35);
	} else if (style == 4) { // sketch
		float dark = 1.0 - sqrt(bright(c));
		float ink = hatch(place, 0.8, dark * 1.5 - 0.25) + hatch(place, 2.3, dark * 1.5 - 0.5) + hatch(place, 0.1, dark * 1.5 - 0.75);
		vec3 paper = vec3(0.95, 0.92, 0.85) - 0.03 * dice(floor(place / 2.0));
		c = mix(paper, vec3(0.16, 0.15, 0.19), clamp(ink, 0.0, 1.0) * 0.85) * mix(vec3(1.0), vivid(c, 1.2) / max(bright(c), 0.15), 0.12);
	} else if (style == 5) { // pixel
		float block = 4.0;
		vec2 cell = floor(place / block);
		c = textureLod(screen, (cell + 0.5) * block * pixel, 0.0).rgb;
		int x = int(cell.x) % 4, y = int(cell.y) % 4;
		const float ORDER[16] = { 0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0 };
		c = vivid(c, 1.2);
		c = floor(c * 9.0 + 0.25 + (ORDER[y * 4 + x] + 0.5) / 32.0) / 9.0;
	} else if (style == 6) { // noir
		float light = smoothstep(0.08, 0.8, bright(c));
		c = vec3(light) * (1.0 - middle * middle * 1.3) + (dice(place + fract(TIME)) - 0.5) * 0.06;
	} else if (style == 7) { // film
		float light = bright(c);
		c = mix(c, c * c * (3.0 - 2.0 * c), 0.5);
		c *= mix(vec3(0.88, 1.0, 1.1), vec3(1.08, 1.0, 0.9), smoothstep(0.1, 0.7, light));
		c = c * (1.0 - middle * middle * 0.6) + (dice(place + fract(TIME)) - 0.5) * 0.025;
	} else if (style == 8) { // retro: an old television
		vec2 bent = (at - 0.5) * (0.97 + 0.1 * middle * middle) + 0.5;
		vec2 apart = vec2(1.2, 0.0) * pixel;
		c = vec3(textureLod(screen, bent + apart, 0.0).r, textureLod(screen, bent, 0.0).g, textureLod(screen, bent - apart, 0.0).b);
		c *= 0.8 + 0.3 * sin(bent.y / pixel.y * 2.1);
		c *= 1.0 - 0.15 * mod(floor(place.x / 1.5), 2.0);
		c = vivid(c * 1.25, 1.15) * (1.0 - middle * middle * 0.9) * step(max(abs(bent.x - 0.5), abs(bent.y - 0.5)), 0.5);
	}
	COLOR = vec4(mix(was, c, strength), 1.0);
}
