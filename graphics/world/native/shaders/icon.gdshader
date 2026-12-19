shader_type spatial;
render_mode unshaded, cull_disabled, depth_test_disabled, depth_draw_never, shadows_disabled, fog_disabled;
// Flat marks of one size on the screen. A drawn shape is kept as distances to its edge (red the shape, green the mark on it), so
// it is sharp at any size; a game's own picture is used as it is.
uniform sampler2DArray icons : filter_linear_mipmap, repeat_disable;
uniform sampler2DArray pictures : source_color, filter_linear_mipmap, repeat_disable;
varying vec4 colour;
varying flat vec4 what; // layer, picture, chosen, pixels
void vertex() {
	colour = COLOR;
	what = INSTANCE_CUSTOM;
	vec4 at = VIEWPORT_SIZE.x > 0.0 ? PROJECTION_MATRIX * (VIEW_MATRIX * vec4(MODEL_MATRIX[3].xyz, 1.0)) : vec4(0.0);
	at.xy += VERTEX.xy * what.w * 2.0 / VIEWPORT_SIZE * at.w;
	POSITION = at;
}
void fragment() {
	if (what.y > 0.5) {
		vec4 p = texture(pictures, vec3(UV, what.x));
		ALBEDO = p.rgb * mix(vec3(1.0), colour.rgb, 0.0 + step(1.5, what.y));
		ALPHA = p.a * colour.a;
	} else {
		vec2 d = texture(icons, vec3(UV, what.x)).rg - 0.5; // above 0 inside; 1 is the picture's whole width
		vec2 soft = vec2(8.0 / 1.0 / what.w) * 0.5 * vec2(0.55);
		soft = max(soft * 0.25, fwidth(d) * 0.7);
		float rim = mix(0.14, 0.2, what.z);
		float all = smoothstep(-rim - soft.x, -rim + soft.x, d.x);
		float fill = smoothstep(-soft.x, soft.x, d.x);
		float mark = smoothstep(-soft.y, soft.y, d.y);
		float bright = dot(colour.rgb, vec3(0.2126, 0.7152, 0.0722));
		vec3 edge = mix(vec3(0.004, 0.005, 0.007), vec3(1.0), what.z);
		vec3 mark_colour = bright > 0.35 ? vec3(0.01) : vec3(0.9);
		ALBEDO = mix(edge, mix(colour.rgb, mark_colour, mark), fill);
		ALPHA = all * colour.a;
	}
}
