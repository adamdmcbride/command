shader_type spatial;
render_mode depth_test_disabled, cull_disabled, shadows_disabled, fog_disabled, specular_disabled;
// Under water: what is far off goes dim, down to a colour.
#ifndef LITE
uniform sampler2D screen_depth : hint_depth_texture, filter_nearest;
#endif
uniform vec4 shallow : source_color;
uniform vec4 deep : source_color;
uniform float clear_to = 8.0;
uniform float top;
void vertex() {
	POSITION = vec4(VERTEX.xy, 0.5, 1.0);
}
void fragment() {
#ifdef LITE
	// a weak GPU: no depth read (it splits the tile pass), so how far one sees is taken to be the same everywhere but up
	vec4 v = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, 0.5, 1.0);
	vec3 way = normalize((INV_VIEW_MATRIX * vec4(normalize(v.xyz / v.w), 0.0)).xyz);
	float far = clear_to * 0.9;
	if (way.y > 0.001) {
		far = min(far, (top - CAMERA_POSITION_WORLD.y) / way.y);
	}
#else
	float d = texture(screen_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	d = d * 2.0 - 1.0;
#endif
	vec4 v = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, d, 1.0);
	float far = length(v.xyz / v.w);
	vec3 way = normalize((INV_VIEW_MATRIX * vec4(v.xyz / v.w, 0.0)).xyz);
	if (way.y > 0.001) {
		far = min(far, (top - CAMERA_POSITION_WORLD.y) / way.y);
	}
#endif
	ALBEDO = mix(deep.rgb, shallow.rgb, smoothstep(-0.7, 0.9, way.y)) * 1.5;
	ALPHA = clamp(1.0 - exp(-far * 2.5 / clear_to), 0.25, 1.0);
	NORMAL = (VIEW_MATRIX * vec4(0.0, 1.0, 0.0, 0.0)).xyz;
	ROUGHNESS = 1.0;
}
