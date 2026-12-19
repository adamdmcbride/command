// Shared by the effects. embed.py puts the named parts in place of the lines "//use NAME".

//part data
// Every copy carries 20 floats: three rows (A, B, C) in place of a transform, then COLOR and INSTANCE_CUSTOM.
// Whole numbers that must stay exact go in the rows: the two colours are half floats in the Compatibility renderer.

//part unit
// how many of the world's units a metre is: all here is in metres, but for what the engine gives and takes
uniform float unit = 1.0;

//part noise
// red: clouds, green: billows, blue: cells, alpha: fine clouds. Repeats.
uniform sampler2D noise_map : filter_linear_mipmap, repeat_enable;

//part sun
uniform vec3 sun_direction = vec3(0.4, 0.8, 0.3);
uniform vec3 sun_color = vec3(1.0, 0.96, 0.9);
uniform vec3 sky_color = vec3(0.35, 0.4, 0.5);

//part depth
uniform sampler2D depth_map : hint_depth_texture, filter_nearest, repeat_disable;
// the solid scene's view-space position at a place on the screen, in metres
vec3 scene_at(vec2 uv, mat4 inv_projection) {
	float d = texture(depth_map, uv).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	d = d * 2.0 - 1.0;
#endif
	vec4 v = inv_projection * vec4(uv * 2.0 - 1.0, d, 1.0);
	return v.xyz / (abs(v.w) < 1e-7 ? 1e-7 : v.w) / unit;
}

//part sq
// pow() of something below 0 is not a number on some machines
float sq(float x) {
	return x * x;
}

//part pixel
// metres a pixel covers at a place: thin things are never thinner than a pixel or so, which keeps them crisp from far up
float pixel_size(float view_depth, mat4 projection, vec2 viewport) {
	float w = projection[3][3] == 0.0 ? max(view_depth, 0.01) : 1.0;
	return 2.0 * w / (abs(projection[1][1]) * viewport.y);
}

//part fire
// the colour of something burning: t 0 is out, 0.5 the colour asked for, 1 white hot
vec3 burning(float t, vec3 hot) {
	float strength = max(max(hot.r, hot.g), max(hot.b, 1e-4));
	vec3 c = hot / strength;
	vec3 o = c * c * 0.22 * smoothstep(0.0, 0.3, t);
	o = mix(o, c * 0.75, smoothstep(0.22, 0.6, t));
	o = mix(o, mix(c, vec3(1.0), 0.55) * 1.7, smoothstep(0.6, 1.0, t));
	return o * strength;
}

//part cover
// The Compatibility renderer blends colours after gamma, where dark smoke and soot cover far too much. This makes them cover about as much as elsewhere;
// what glows is left alone. Colour already multiplied by how much it covers, and that.
vec4 cover(vec3 rgb, float a) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	float bright = max(rgb.r, max(rgb.g, rgb.b)) / max(a, 1e-4);
	float dull = 1.0 - smoothstep(0.5, 2.0, bright);
	float b = mix(a, 1.0 - pow(clamp(1.0 - a, 0.0, 1.0), 0.4545), dull);
	return vec4(rgb, b);
#else
	return vec4(rgb, a);
#endif
}

//part unpack
// a direction in one whole number under 2^22 (octahedral, 11 bits each way)
vec3 unpack_direction(float n) {
	vec2 e = vec2(mod(n, 2048.0), floor(n / 2048.0)) / 2047.0 * 2.0 - 1.0;
	vec3 v = vec3(e, 1.0 - abs(e.x) - abs(e.y));
	if (v.z < 0.0) {
		v.xy = (1.0 - abs(v.yx)) * vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
	}
	return normalize(v);
}
//end
