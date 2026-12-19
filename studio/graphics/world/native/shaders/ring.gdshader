shader_type spatial;
render_mode unshaded, cull_disabled, shadows_disabled, depth_draw_never, fog_disabled;
// A ring on the ground round each chosen copy, never thinner than a few pixels, that follows the ground if given its heights.
uniform sampler2D ground : filter_linear, repeat_disable;
uniform vec4 ground_place = vec4(0.0); // the heights' corner x, z and metres a texel (0: none); w texels across
uniform float ground_base = 0.0;
uniform float clock = 0.0;
varying vec4 colour;
float ground_at(vec2 p) {
	vec2 t = (p - ground_place.xy) / ground_place.z;
	ivec2 size = textureSize(ground, 0);
	t = clamp(t, vec2(0.0), vec2(size - 1));
	ivec2 i = min(ivec2(t), size - 2);
	vec2 f = t - vec2(i);
	return ground_base + mix(mix(texelFetch(ground, i, 0).r, texelFetch(ground, i + ivec2(1, 0), 0).r, f.x),
			mix(texelFetch(ground, i + ivec2(0, 1), 0).r, texelFetch(ground, i + ivec2(1, 1), 0).r, f.x), f.y);
}
void vertex() {
	colour = INSTANCE_CUSTOM;
	vec3 middle = MODEL_MATRIX[3].xyz;
	float radius = length(MODEL_MATRIX[0].xyz);
	float away = distance(middle, CAMERA_POSITION_WORLD);
	float pixel = 2.0 * away / (PROJECTION_MATRIX[1][1] * VIEWPORT_SIZE.y);
	if (PROJECTION_MATRIX[3][3] == 1.0) {
		pixel = 2.0 / (abs(PROJECTION_MATRIX[1][1]) * VIEWPORT_SIZE.y);
	}
	float half_wide = max(radius * 0.11, pixel * 3.0);
	float r = radius + half_wide * UV.y;
	vec2 at = middle.xz + VERTEX.xz * r;
	float y = ground_place.z > 0.0 ? ground_at(at) : middle.y;
	vec3 world = vec3(at.x, y + 0.08 * METRE + pixel, at.y);
	VERTEX = world;
	POSITION = PROJECTION_MATRIX * VIEW_MATRIX * vec4(world, 1.0);
}
void fragment() {
	float from_line = abs(UV.y);
	float w = fwidth(UV.y);
	float line = 1.0 - smoothstep(0.35 - w, 0.35 + w, from_line);
	float soft = exp(-from_line * from_line * 5.0) * 0.45;
	float dash = 0.75 + 0.25 * smoothstep(-0.2, 0.2, sin(UV.x * 6.2831853 * 8.0 + clock * 1.5));
	ALBEDO = colour.rgb;
	ALPHA = max(line * dash, soft) * colour.a * smoothstep(1.0, 0.9, from_line);
}
