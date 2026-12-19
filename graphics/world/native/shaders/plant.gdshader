shader_type spatial;

// Trees and grass that sway: the foot stays put, the top leans and swings, gusts cross the land as bands of noise, and each plant
// has its own rhythm and stiffness from where it stands.
uniform vec4 albedo : source_color = vec4(1.0);
uniform sampler2D albedo_map : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D normal_map : hint_normal, filter_linear_mipmap, repeat_enable;
uniform float normal_depth = 0.0;
uniform bool vertex_colour = false;
uniform float roughness = 0.9;
uniform float cutout = 0.0;
uniform vec4 through_light : source_color = vec4(0.10, 0.14, 0.03, 1.0); // sun coming through leaves
uniform float variety = 0.15; // how much plants differ in colour

group_uniforms wind;
uniform vec2 wind_way = vec2(1.0, 0.0);
uniform float wind_strength = 0.5; // 0 none, 1 a gale
uniform float gust_size = 45.0; // metres from one gust to the next
uniform float gust_speed = 12.0; // metres a second
uniform float gust_amount = 0.7; // 0 steady, 1 all gusts
uniform float plant_height = 1.0;
uniform float stiffness = 1.0; // above 1 bends less
uniform float flutter = 0.3; // leaves and twigs
uniform sampler2D gusts : filter_linear, repeat_enable;
uniform float clock = -1.0; // below 0: the engine's own
uniform vec2 gone = vec2(0.0); // metres the gusts are ahead, so that a change of wind does not make them jump

varying flat float tint;
varying float up;

void vertex() {
	vec3 foot = MODEL_MATRIX[3].xyz;
	vec3 own = fract(sin(vec3(dot(foot.xz, vec2(12.9898, 78.233)), dot(foot.xz, vec2(39.346, 11.135)), dot(foot.xz, vec2(73.156, 52.235)))) * 43758.5453);
	tint = own.z - 0.5;
	up = clamp(VERTEX.y / plant_height, 0.0, 1.5);
#ifndef STILL
	float t = clock < 0.0 ? TIME : clock;
	mat3 m = mat3(MODEL_MATRIX);
	float grown = length(m[1]);
	vec3 at = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	vec2 way = length(wind_way) > 0.0 ? normalize(wind_way) : vec2(1.0, 0.0);
	vec2 side = vec2(-way.y, way.x);
	vec2 p = (foot.xz - (gone + way * gust_speed * t) * METRE) / METRE;
	// gusts: long fronts across the wind, shorter along it
	vec2 front = vec2(dot(p, way) / gust_size, dot(p, side) / (gust_size * 2.2));
	float gust = textureLod(gusts, front * 0.25, 0.0).r * 0.7 + textureLod(gusts, front * 0.61 + 0.37, 0.0).r * 0.3;
	gust = smoothstep(0.35, 0.7, gust);
	float push = wind_strength * mix(1.0, gust * 1.6, gust_amount) * mix(1.3, 0.7, own.y) / max(stiffness, 0.05);
	float rhythm = t * mix(1.5, 2.3, own.x) / sqrt(max(0.2, plant_height * grown / METRE)) * 2.0 + own.y * 6.2831853;
	float swing = sin(rhythm) * 0.28 + sin(rhythm * 2.17 + 1.3) * 0.1;
	float bend = up * up;
	vec2 lean = way * push * (0.45 + swing) * bend + side * push * 0.22 * sin(rhythm * 0.73 + own.z * 6.0) * bend;
	lean *= plant_height * grown * 0.6;
	vec3 wander = vec3(0.0);
	float out_far = length(VERTEX.xz) / plant_height; // twigs: further from the stem moves more
	vec3 phase = at / METRE * vec3(2.1, 1.7, 2.4) + t * vec3(6.1, 7.3, 5.2) * mix(0.9, 1.15, own.x);
	wander = sin(phase) * flutter * push * plant_height * grown * 0.09 * out_far * up;
	// back into the plant's own space; it bends like a rod, keeping its length
	vec3 off = (vec3(lean.x, 0.0, lean.y) + wander) * m / max(dot(m[1], m[1]), 1e-6);
	float long = length(VERTEX);
	vec3 bent = VERTEX + off;
	VERTEX = long > 1e-5 ? bent * (long / max(length(bent), 1e-5)) : VERTEX;
	NORMAL = normalize(NORMAL + off / plant_height * NORMAL.y * -0.5);
#endif
}

void fragment() {
	vec4 c = texture(albedo_map, UV) * albedo;
	if (vertex_colour) {
		c.rgb *= COLOR.rgb;
	}
	if (cutout > 0.0 && c.a < cutout) {
		discard;
	}
	c.rgb *= 1.0 + tint * variety * vec3(2.2, 1.2, 0.8);
	ALBEDO = c.rgb * mix(0.45, 1.0, clamp(up * 1.6, 0.0, 1.0));
	ROUGHNESS = roughness;
	SPECULAR = 0.2;
	NORMAL_MAP = texture(normal_map, UV).rgb;
	NORMAL_MAP_DEPTH = normal_depth;
	BACKLIGHT = through_light.rgb * clamp(up * 2.0, 0.0, 1.0);
}
