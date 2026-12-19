shader_type spatial;
// Rain and snow: streaks and flakes in three boxes about the eye, 16, 64 and 256 metres wide, so there is always some near and some far. The
// copies never change: where each is comes from how far all have fallen, worked out here.
// A = place in the box 0..1, which box; B = numbers by chance
render_mode unshaded, blend_premul_alpha, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled, skip_vertex_transform;
//use unit
//use pixel
//use cover
uniform vec3 rain_moved; // how far, less a multiple of 256
uniform vec3 snow_moved;
uniform vec3 rain_way = vec3(0.0, -11.0, 0.0); // metres a second
uniform vec3 rain_color = vec3(0.5);
uniform vec3 snow_color = vec3(0.9);
uniform float rain = 0.0;
uniform float snow = 0.0;
uniform float now = 0.0;
varying flat vec4 tint;
varying flat float flake;
varying vec2 q;

void vertex() {
	mat4 d = transpose(MODEL_MATRIX);
	q = VERTEX.xy;
	float wide = d[0].w < 0.5 ? 16.0 : d[0].w < 1.5 ? 64.0 : 256.0;
	float big = sqrt(wide / 16.0);
	flake = step(rain, d[1].x * max(rain + snow, 1e-4));
	vec3 eye = (CAMERA_POSITION_WORLD / unit);
	vec3 moved = mix(rain_moved, snow_moved, flake);
	vec3 from = (fract(d[0].xyz + moved / wide - eye / wide) - 0.5) * wide;
	vec3 at = eye + from;
	float edge = max(abs(from.x), max(abs(from.y), abs(from.z))) / wide;
	float far = length(from);
	float px = pixel_size(far, PROJECTION_MATRIX, VIEWPORT_SIZE);
	float a = (1.0 - smoothstep(0.36, 0.5, edge)) * smoothstep(0.4, 1.6, far);
	vec3 world;
	if (flake > 0.5) {
		at += 0.12 * big * vec3(sin(now * (1.0 + d[1].z) + d[1].w * 40.0), 0.0, cos(now * (1.3 + d[1].w) + d[1].z * 40.0));
		float size = (0.018 + 0.02 * d[1].z) * big;
		float w = max(size, px * 0.9);
		world = at + (INV_VIEW_MATRIX[0].xyz * q.x + INV_VIEW_MATRIX[1].xyz * q.y) * w;
		tint = vec4(snow_color, a * 0.85 * mix(1.0, size / w, 0.6));
	} else {
		vec3 way = normalize(rain_way);
		float size = 0.006 * big;
		float w = max(size, px * 0.7);
		vec3 side = cross(way, eye - at);
		float sl = length(side);
		side = sl > 1e-4 ? side / sl : INV_VIEW_MATRIX[0].xyz;
		world = at + way * (length(rain_way) * 0.016 * big * (0.7 + 0.6 * d[1].z)) * q.y + side * w * q.x;
		tint = vec4(rain_color, a * 0.24 * mix(1.0, size / w, 0.45));
	}
	if (tint.a < 0.004) {
		world = vec3(0.0) + eye; // takes no pixels
	}
	VERTEX = (VIEW_MATRIX * vec4(world * unit, 1.0)).xyz;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

void fragment() {
	float a = flake > 0.5 ? 1.0 - smoothstep(0.35, 1.0, length(q)) : (1.0 - smoothstep(0.3, 1.0, abs(q.x))) * (1.0 - q.y * q.y);
	a *= tint.a;
	vec4 o = cover(tint.rgb * a, a);
	ALBEDO = o.rgb;
	ALPHA = o.a;
}
