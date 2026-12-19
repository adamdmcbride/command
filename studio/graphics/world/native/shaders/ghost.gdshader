shader_type spatial;
render_mode unshaded, blend_add, shadows_disabled, depth_draw_never, fog_disabled;
// What was last seen somewhere: a thin shell of light in its side's colour.
uniform float clock = 0.0;
varying flat vec4 colour;
varying vec3 world;
void vertex() {
	colour = INSTANCE_CUSTOM;
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
void fragment() {
	float rim = pow(1.0 - abs(dot(normalize(NORMAL), normalize(VIEW))), 1.5);
	float lines = 0.6 + 0.4 * sin(world.y * 9.0 / METRE - clock * 2.0);
	ALBEDO = (colour.rgb + 0.03) * (0.07 + 0.8 * rim) * lines;
	ALPHA = colour.a;
}
