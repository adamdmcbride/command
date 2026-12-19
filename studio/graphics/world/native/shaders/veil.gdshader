shader_type spatial;
render_mode unshaded, cull_disabled, depth_test_disabled, depth_draw_never, shadows_disabled, fog_disabled;
// One sheet over the whole picture: from how far away each pixel is, where in the world it is, and so what the side knows of it.
uniform sampler2D depths : hint_depth_texture, filter_nearest, repeat_disable;
uniform vec4 unseen : source_color = vec4(0.018, 0.022, 0.032, 1.0);
uniform vec4 known : source_color = vec4(0.04, 0.055, 0.085, 0.8);
uniform vec4 detected : source_color = vec4(0.03, 0.05, 0.075, 0.62);
uniform float drift = 0.0;
//SIGHT

void vertex() {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	POSITION = vec4(VERTEX.xy, -1.0, 1.0);
#else
	POSITION = vec4(VERTEX.xy, 1.0, 1.0);
#endif
}

void fragment() {
	float d = textureLod(depths, SCREEN_UV, 0.0).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	vec4 v = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
#else
	vec4 v = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, d, 1.0);
#endif
	if (d <= 0.0) { // nothing there: far is 0 on every renderer
		discard;
	}
	vec3 at = (INV_VIEW_MATRIX * vec4(v.xyz / v.w, 1.0)).xyz;
	float big = max(fw_place.z / fw_cells.x, fw_place.w / fw_cells.y);
	float n1 = texture(fw_cloud, at.xz / (big * 26.0) + vec2(drift * 0.010, drift * 0.004)).r;
	float n2 = texture(fw_cloud, at.xz / (big * 9.0) - vec2(drift * 0.007, drift * 0.012)).r;
	vec3 s = fw_seen(at);
	vec3 dark = unseen.rgb * (0.55 + n1 * 0.9 + n2 * 0.45);
	vec4 c = mix(mix(vec4(dark, unseen.a), known, s.g), detected, s.b);
	ALBEDO = c.rgb;
	ALPHA = c.a * (1.0 - s.r);
}
