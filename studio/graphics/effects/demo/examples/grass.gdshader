shader_type spatial;
// How a plant goes by the one wind: these two come from CommandWeather, and are always there. (CommandPlantMaterial needs no shader.)
render_mode cull_disabled, skip_vertex_transform;
global uniform vec4 command_wind; // which way it blows, metres a second
global uniform vec4 command_blown; // how far it has gone: what moves with the wind

void vertex() {
	vec3 at = MODEL_MATRIX[3].xyz;
	vec2 p = (at.xz - command_blown.xz) * 0.35;
	float gust = 0.6 + 0.25 * sin(p.x + sin(p.y * 0.7)) + 0.15 * sin(p.y * 1.9 + p.x * 0.6);
	vec3 lean = command_wind.xyz * gust * 0.07;
	lean *= min(1.0, 0.9 / max(length(lean), 1e-4)); // not flat on the ground
	float k = VERTEX.y * VERTEX.y;
	VERTEX = (VIEW_MATRIX * vec4((MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz + (lean - vec3(0.0, 0.35 * dot(lean, lean), 0.0)) * k, 1.0)).xyz;
	NORMAL = (VIEW_MATRIX * vec4(0.0, 1.0, 0.0, 0.0)).xyz;
	COLOR.rgb = mix(vec3(0.05, 0.08, 0.02), vec3(0.3, 0.36, 0.1), UV.y + k * 0.8);
}
void fragment() {
	ALBEDO = COLOR.rgb;
}
