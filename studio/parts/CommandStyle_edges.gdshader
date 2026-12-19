shader_type spatial;
// Dark lines where the picture's depth bends: 1/depth is straight over any flat thing, at any slant.
render_mode unshaded, depth_test_disabled, depth_draw_never, cull_disabled, fog_disabled, shadows_disabled;
uniform sampler2D depths : hint_depth_texture, filter_nearest;
uniform float ink;
uniform vec2 size;

void vertex() {
	// not in a map or another small picture
	POSITION = size.x < 1.0 || abs(VIEWPORT_SIZE.x - size.x) < 3.0 ? vec4(VERTEX.xy, 1.0, 1.0) : vec4(2.0, 2.0, 2.0, 1.0);
}

float near(vec2 at, mat4 back) {
	float depth = textureLod(depths, at, 0.0).r;
	vec4 view = back * vec4(at * 2.0 - 1.0, CURRENT_RENDERER == RENDERER_COMPATIBILITY ? depth * 2.0 - 1.0 : depth, 1.0);
	return -view.w / view.z;
}

void fragment() {
	vec2 far = max(1.0, VIEWPORT_SIZE.y / 1080.0) / VIEWPORT_SIZE;
	float here = near(SCREEN_UV, INV_PROJECTION_MATRIX);
	float up = near(SCREEN_UV + vec2(0.0, far.y), INV_PROJECTION_MATRIX);
	float down = near(SCREEN_UV - vec2(0.0, far.y), INV_PROJECTION_MATRIX);
	float left = near(SCREEN_UV - vec2(far.x, 0.0), INV_PROJECTION_MATRIX);
	float right = near(SCREEN_UV + vec2(far.x, 0.0), INV_PROJECTION_MATRIX);
	float most = max(here, max(max(up, down), max(left, right)));
	float bend = (abs(up + down - 2.0 * here) + abs(left + right - 2.0 * here)) / most;
	ALBEDO = vec3(0.02, 0.015, 0.04);
	ALPHA = smoothstep(0.02, 0.08, bend) * ink * smoothstep(0.002, 0.012, most); // none past 500 m
}
