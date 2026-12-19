shader_type sky;
render_mode use_half_res_pass;
uniform vec3 overhead;
uniform vec3 horizon;
uniform vec3 sunlight;
uniform vec3 sun_way;
uniform float clouds;
uniform float night;
uniform float drift;

#ifdef LITE
// A weak GPU: noise in the plane (the clouds' third axis drifts a few thousandths in an hour), four corners an octave, not eight; two octaves,
// not five; the light of a cloud from the first octave alone.
float hash(vec2 p) {
	vec3 q = fract(vec3(p.xyx) * 0.1031);
	q += dot(q, q.yzx + 31.32);
	return fract((q.x + q.y) * q.z);
}

float noise(vec2 p) {
	vec2 i = floor(p), f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1.0, 0.0)), f.x), mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), f.x), f.y);
}
#else
float hash(vec3 p) {
	p = fract(p * 0.1031);
	p += dot(p, p.zyx + 31.32);
	return fract((p.x + p.y) * p.z);
}

float noise(vec3 p) {
	vec3 i = floor(p), f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
			mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}

#endif

#ifdef LITE
float cloud(float first, vec2 p) { // (first: its noise(p), read by the caller too); about as far from the middle as five octaves are
	return clamp((first * 0.667 + noise(p * 2.07 + vec2(3.1, 7.7)) * 0.333 - 0.5) * 1.3 + 0.5, 0.0, 1.0);
}
#else
float cloud(vec3 p) {
	float all = 0.0, much = 0.5;
	for (int i = 0; i < 5; i++) {
		all += noise(p) * much;
		p = p * 2.07 + vec3(3.1, 7.7, 1.3);
		much *= 0.5;
	}
	return all;
}
#endif

vec3 air(vec3 way) {
	float up = max(way.y, 0.0);
	vec3 color = mix(horizon, overhead, 1.0 - pow(1.0 - up, 4.0));
	float toward = max(dot(way, sun_way), 0.0);
	// round the sun, and low along the horizon on its side
	color += sunlight * (pow(toward, 8.0) * 0.12 + pow(toward, 80.0) * 0.25) * smoothstep(-0.15, 0.05, sun_way.y);
	return color;
}

void sky() {
	if (AT_HALF_RES_PASS) { // the clouds: slow, so drawn small: how much there is, and how lit (Mobile keeps almost no alpha)
		COLOR = vec3(0.0);
		if (!AT_CUBEMAP_PASS && EYEDIR.y > 0.015 && clouds > 0.0) {
#ifdef LITE
			vec2 p = EYEDIR.xz / (EYEDIR.y + 0.12) * 1.5 + drift * vec2(0.006, 0.002);
			float edge = mix(0.66, 0.28, clouds);
			float first = noise(p);
			float here = cloud(first, p), much = smoothstep(edge, edge + 0.14, here);
			float lit = clamp((first - noise(p + sun_way.xz * 0.22)) * 4.0 + 0.6, 0.15, 1.0);
#else
			vec3 p = vec3(EYEDIR.xz / (EYEDIR.y + 0.12) * 1.5 + drift * vec2(0.006, 0.002), drift * 0.004);
			float edge = mix(0.66, 0.28, clouds);
			float here = cloud(p), much = smoothstep(edge, edge + 0.14, here);
			float lit = clamp((here - cloud(p + vec3(sun_way.xz * 0.22, 0.0))) * 3.0 + 0.6, 0.15, 1.0);
#endif
			COLOR = vec3(1.0, lit, 0.0) * much * smoothstep(0.015, 0.2, EYEDIR.y) * 0.92;
		}
	} else {
		vec3 color = air(EYEDIR);
		if (EYEDIR.y < 0.0) { // what is seen there is mist; what lights things from below is the land the sun shines on
			vec3 land = horizon * 0.25 + sunlight * vec3(0.4, 0.36, 0.24) * max(sun_way.y, 0.1) * (1.0 - night);
			color = mix(color, AT_CUBEMAP_PASS ? land : mix(horizon * 0.95, mix(horizon, overhead, 0.75), smoothstep(-0.05, -0.6, EYEDIR.y)), smoothstep(0.0, -0.15, EYEDIR.y));
		}
		if (night > 0.0 && EYEDIR.y > 0.0) {
			vec3 at = EYEDIR * 160.0, cell = floor(at);
#ifdef LITE
			float star = hash(cell.xz + cell.y * 17.0);
#else
			float star = hash(cell);
#endif
			float dot_ = smoothstep(0.5, 0.0, length(fract(at) - 0.5) * 1.4);
			color += step(0.986, star) * dot_ * night * smoothstep(0.999, 0.998, dot(EYEDIR, sun_way)) * (0.3 + 1.6 * fract(star * 917.0)) * smoothstep(0.0, 0.3, EYEDIR.y);
		}
		if (!AT_CUBEMAP_PASS) {
			float disk = smoothstep(0.99955, 0.9998, dot(EYEDIR, sun_way));
			vec3 beside = normalize(cross(vec3(0, 1, 0), sun_way));
			vec2 at = vec2(dot(EYEDIR, beside), dot(EYEDIR, cross(sun_way, beside))) / 0.032;
			float edge = dot(at, at);
#ifdef LITE
#define MOON_MARKS noise(ball.xy * 2.6 + 4.0)
#else
#define MOON_MARKS cloud(ball * 2.6 + 4.0)
#endif
			if (night > 0.0 && edge < 1.0 && dot(EYEDIR, sun_way) > 0.0) { // the moon
				vec3 ball = vec3(at, sqrt(1.0 - edge));
				float lit = smoothstep(-0.05, 0.35, dot(ball, normalize(vec3(0.75, 0.3, 0.6))));
				color = mix(color, vec3(1.0, 0.97, 0.9) * lit * (0.55 + 0.9 * MOON_MARKS), night * smoothstep(1.0, 0.9, edge));
			}
			color += disk * sunlight * 12.0 * (1.0 - night) * smoothstep(-0.02, 0.01, EYEDIR.y);
		}
		COLOR = color;
		if (!AT_CUBEMAP_PASS && HALF_RES_COLOR.r > 0.0) {
			float much = HALF_RES_COLOR.r, lit = HALF_RES_COLOR.g / much;
			float toward = pow(max(dot(EYEDIR, sun_way), 0.0), 6.0);
			float noon = smoothstep(0.1, 0.4, sun_way.y) * (1.0 - night);
			vec3 day = mix(mix(overhead, horizon, mix(0.4, 0.6, noon)), vec3(0.9), 0.35 * noon);
			COLOR = mix(color, mix(day * mix(0.95, 0.75, noon), day * 0.7 + sunlight * (0.8 + toward * 0.9), lit), much);
		}
	}
}
