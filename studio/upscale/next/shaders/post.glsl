// The last full-screen pass of a Godot-like frame, what tonemap.glsl mostly spends its time on:
// exposure, glow added from a smaller picture, AgX, debanding. A measurement and picture
// stand-in for servers/rendering/renderer_rd/shaders/effects/tonemap.glsl, not a copy of it.
// The AgX curve is the minimal polynomial fit by Benjamin Wrensch (MIT licence,
// https://iolite-engine.com/blog_posts/minimal_agx_implementation); its output is display-encoded.
vec3 agx_curve(vec3 x) {
	vec3 x2 = x * x;
	vec3 x4 = x2 * x2;
	return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}
vec3 agx(vec3 c) {
	const mat3 inset = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051,
			0.0784335999999992, 0.878468636469772, 0.0784336,
			0.0792237451477643, 0.0791661274605434, 0.879142973793104);
	const mat3 outset = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438,
			-0.0980208811401368, 1.15190312990417, -0.0980434501171241,
			-0.0990297440797205, -0.0989611768448433, 1.15107367264116);
	c = inset * max(c, vec3(1e-10));
	c = clamp((log2(c) + 12.47393) / 16.5, 0.0, 1.0);
	return outset * agx_curve(c);
}
// Interleaved gradient noise of the output pixel, one step of 8 bits.
float deband(vec2 at) { return fract(52.9829189 * fract(dot(at, vec2(0.06711056, 0.00583715)))) - 0.5; }
vec3 post(vec3 hdr, vec3 glow, float exposure, float glow_strength, vec2 pixel) {
	vec3 c = max(hdr * exposure + glow * glow_strength, vec3(0.0));
	return clamp(agx(c) + deband(pixel) / 255.0, 0.0, 1.0);
}
