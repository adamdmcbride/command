uniform sampler2D fw_sight : filter_linear, repeat_disable; // red: seen now, green: seen ever, blue: detected now
uniform sampler2D fw_cloud : filter_linear_mipmap, repeat_enable;
uniform vec4 fw_place; // corner x, z, width, depth in metres
uniform vec2 fw_cells = vec2(1.0);
uniform float fw_ragged = 0.6; // how much the edges wander, in cells
#ifdef LITE
uniform float fw_on = 0.0; // (the ground, grass and water have no fog until there is one that tells them)
#else
uniform float fw_on = 1.0;
#endif
#ifndef LITE
// the grid, rounded off (a cubic B-spline in four reads)
vec3 fw_soft(vec2 uv) {
	vec2 p = uv * fw_cells - 0.5;
	vec2 f = fract(p);
	p -= f;
	vec2 f2 = f * f;
	vec2 f3 = f2 * f;
	vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0;
	vec2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
	vec2 w3 = f3 / 6.0;
	vec2 w2 = 1.0 - w0 - w1 - w3;
	vec2 a = w0 + w1;
	vec2 b = w2 + w3;
	vec2 pa = (p - 1.0 + w1 / a + 0.5) / fw_cells;
	vec2 pb = (p + 1.0 + w3 / b + 0.5) / fw_cells;
	return (texture(fw_sight, pa).rgb * a.x + texture(fw_sight, vec2(pb.x, pa.y)).rgb * b.x) * a.y
			+ (texture(fw_sight, vec2(pa.x, pb.y)).rgb * a.x + texture(fw_sight, pb).rgb * b.x) * b.y;
}

#endif

#ifdef LITE
// A weak GPU: one bilinear read and no wandering edge (the shape of a cell shows a little more, rounded by the smoothstep).
vec3 fw_seen(vec3 at) {
	vec2 uv = (at.xz - fw_place.xy) / fw_place.zw;
	vec2 inside = step(vec2(0.0), uv) * step(uv, vec2(1.0));
	return mix(vec3(1.0, 1.0, 0.0), smoothstep(0.12, 0.88, textureLod(fw_sight, clamp(uv, 0.0, 1.0), 0.0).rgb) * inside.x * inside.y, fw_on);
}
#else
vec3 fw_seen(vec3 at) {
	vec2 cell = fw_place.zw / fw_cells;
	float big = max(cell.x, cell.y);
	float n1 = textureLod(fw_cloud, at.xz / (big * 26.0), 1.0).r;
	float n2 = textureLod(fw_cloud, at.xz / (big * 9.0), 1.0).r;
	vec2 uv = (at.xz + (vec2(n1, n2) - 0.5) * fw_ragged * 2.0 * cell - fw_place.xy) / fw_place.zw;
	vec2 inside = step(vec2(0.0), uv) * step(uv, vec2(1.0));
	return mix(vec3(1.0, 1.0, 0.0), smoothstep(0.12, 0.88, fw_soft(clamp(uv, 0.0, 1.0)) * inside.x * inside.y), fw_on);
}
#endif
