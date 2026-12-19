// The fog of war on a weak GPU: not one sheet over the whole picture (which reads the depth and splits the tile pass) but each of the
// ground, the grass and the water working out from where it is what its side knows of it. Needs sight.gdshaderinc before it.
uniform vec4 unseen : source_color = vec4(0.018, 0.022, 0.032, 1.0);
uniform vec4 known : source_color = vec4(0.04, 0.055, 0.085, 0.8);
uniform vec4 detected : source_color = vec4(0.03, 0.05, 0.075, 0.62);

// the colour to lay over a place, and how much (what veil.gdshader makes of the same sight)
vec4 fw_veil(vec3 at) {
	vec3 s = fw_seen(at);
	vec4 c = mix(mix(unseen, known, s.g), detected, s.b);
	return vec4(c.rgb, c.a * (1.0 - s.r));
}
