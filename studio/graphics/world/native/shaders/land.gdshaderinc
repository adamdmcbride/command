// The land's heights, and how patches of ground and water join: for the ground, the grass and the water.
uniform sampler2D heights : filter_nearest, repeat_disable;
uniform vec4 land = vec4(2.0, 2.0, 1.0, 0.0); // heights across, heights down, metres between

// on the two triangles of each square that physics has
float height(vec2 p) {
	vec2 t = clamp(p / land.z, vec2(0.0), land.xy - 1.0);
	ivec2 i = min(ivec2(t), ivec2(land.xy) - 2);
	vec2 f = t - vec2(i);
	float a = texelFetch(heights, i, 0).r;
	float d = texelFetch(heights, i + ivec2(1, 1), 0).r;
	if (f.y > f.x) {
		float c = texelFetch(heights, i + ivec2(0, 1), 0).r;
		return a + (c - a) * f.y + (d - c) * f.x;
	}
	float b = texelFetch(heights, i + ivec2(1, 0), 0).r;
	return a + (b - a) * f.x + (d - b) * f.y;
}

// a patch's points slide onto the next coarser grid, and then the one after that, as they near its reach; so patches of
// different sizes meet with no gap
vec2 slid(vec2 grid, vec2 span, float away) {
	float one = clamp((away - span.x) / (span.y - span.x), 0.0, 1.0);
	float two = clamp((away * 0.5 - span.x) / (span.y - span.x), 0.0, 1.0);
	vec2 even = grid - mod(grid, 2.0);
	return mix(grid, even, one) - mod(even, 4.0) * two;
}
