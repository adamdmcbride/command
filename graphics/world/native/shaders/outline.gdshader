shader_type spatial;
render_mode unshaded, cull_front, shadows_disabled, fog_disabled;
// The model's shape grown by an even number of pixels, seen from inside: a line round each copy drawn this way.
uniform sampler2D state_map : filter_nearest, repeat_disable;
uniform sampler2D live_map : filter_nearest, repeat_disable;
uniform sampler2D motion_map : filter_nearest, repeat_disable;
uniform float clock = 0.0;
uniform int parts = 1;
uniform float thick = 2.5;
uniform float most = 1.0; // metres: from far off the line thins, so it does not swallow what it goes round
varying flat vec3 colour;
//POSING
void vertex() {
	mat3 turn;
	int from = texel_of(INSTANCE_CUSTOM);
	vec3 v = posed(VERTEX, CUSTOM0, CUSTOM1, from, turn);
	float mark = number(state_map, from + 1).w; // red, green and blue in one number
	colour = pow(mod(floor(mark / vec3(1.0, 256.0, 65536.0)), 256.0) / 255.0, vec3(2.2));
	vec4 at = PROJECTION_MATRIX * MODELVIEW_MATRIX * vec4(v, 1.0);
	vec3 facing = MODELVIEW_NORMAL_MATRIX * (turn * CUSTOM2.xyz);
	vec2 out_way = (PROJECTION_MATRIX * vec4(facing, 0.0)).xy * VIEWPORT_SIZE;
	float metre = PROJECTION_MATRIX[1][1] * VIEWPORT_SIZE.y * 0.5 / max(at.w, 1e-3) * length(MODEL_MATRIX[1].xyz); // in pixels
	float wide = min(thick, max(0.8, most * metre));
	at.xy += out_way / max(length(out_way), 1e-5) * wide * 2.0 / VIEWPORT_SIZE * at.w;
	POSITION = at;
}
void fragment() {
	ALBEDO = colour;
}
