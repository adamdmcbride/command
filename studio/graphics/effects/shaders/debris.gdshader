shader_type spatial;
// Flying bits: solid, lit like anything else, glowing while hot. COLOR = colour; CUSTOM = glow
varying flat vec3 tone;
varying flat vec3 glow;

void vertex() {
	tone = COLOR.rgb;
	glow = INSTANCE_CUSTOM.rgb;
}

void fragment() {
	ALBEDO = tone;
	ROUGHNESS = 0.75;
	METALLIC = 0.2;
	EMISSION = glow;
}
