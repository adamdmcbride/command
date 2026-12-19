shader_type spatial;
render_mode unshaded, cull_disabled, depth_test_disabled, depth_draw_never, shadows_disabled, fog_disabled;
// Something is there, but not what: a dot with a ring going out from it, one size on the screen.
uniform float clock = 0.0;
varying vec4 colour;
varying flat vec2 own;
void vertex() {
	colour = INSTANCE_CUSTOM;
	vec3 foot = MODEL_MATRIX[3].xyz;
	float doubt = length(MODEL_MATRIX[0].xyz) - 1.0; // metres it may be out by
	own = fract(sin(vec2(dot(foot.xz, vec2(12.99, 78.23)), dot(foot.xz, vec2(39.35, 11.14)))) * 43758.5);
	foot.xz += doubt * vec2(sin(clock * 0.9 + own.x * 6.28) + sin(clock * 0.37 + own.y * 6.28), cos(clock * 0.8 + own.y * 6.28) + sin(clock * 0.51 + own.x * 9.0)) * 0.5;
	vec4 at = PROJECTION_MATRIX * (VIEW_MATRIX * vec4(foot, 1.0));
	at.xy += VERTEX.xy * colour.a * 2.0 / VIEWPORT_SIZE * at.w;
	POSITION = at;
}
void fragment() {
	float r = length(UV * 2.0 - 1.0);
	float w = fwidth(r);
	float dot_ = 1.0 - smoothstep(0.26 - w, 0.26 + w, r);
	float rim = (1.0 - smoothstep(0.4 - w, 0.4 + w, r)) * (1.0 - dot_);
	float out_ = fract(clock * 0.6 + own.x);
	float ring = (1.0 - smoothstep(0.0, 0.09 + w, abs(r - 0.3 - out_ * 0.6))) * (1.0 - out_);
	ALBEDO = mix(colour.rgb, vec3(0.0), rim * (1.0 - ring));
	ALPHA = clamp(dot_ + rim * 0.75 + ring * 0.8, 0.0, 1.0);
}
