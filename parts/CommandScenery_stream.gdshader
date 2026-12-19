shader_type spatial;
// Water down a river's bed: UV is metres across from its middle, and metres along it.
#ifdef LITE
// A weak GPU: no read of the depth or of the picture behind (each ends the tile pass): it is see-through itself, its foam by how near the bank
// is, one picture of noise, not three, and lit here by the sun and the ambient light only (the engine's own light is thousands of instructions
// a pixel; the three globals are set by CommandGround).
render_mode cull_disabled, unshaded;
uniform float bank = 4.0; // metres from its middle to its edge
global uniform vec4 command_sun;
global uniform vec4 command_sun_light;
global uniform vec4 command_ambient;
#else
render_mode cull_disabled;
uniform sampler2D depth : hint_depth_texture, filter_nearest;
uniform sampler2D behind : hint_screen_texture, filter_linear_mipmap;
#endif
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5); }
float noise(vec2 p) {
	vec2 i = floor(p), f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}
float high(vec2 p) { return noise(p * vec2(0.9, 0.45) - vec2(0.0, TIME * 0.8)) + 0.5 * noise(p * vec2(2.3, 1.1) - vec2(TIME * 0.1, TIME * 1.7)); }
#ifdef LITE
void fragment() {
	float h = high(UV);
	float edge = abs(UV.x) / bank;
	float foam = clamp(smoothstep(0.78, 1.0, edge) * smoothstep(0.35, 0.8, h) + smoothstep(1.15, 1.35, h) * 0.5, 0.0, 1.0);
	vec3 colour = mix(mix(vec3(0.03, 0.22, 0.26), vec3(0.1, 0.42, 0.42), smoothstep(0.4, 1.2, h)), vec3(0.95), foam);
	vec3 lean = normalize(NORMAL);
	vec3 sun = (VIEW_MATRIX * vec4(command_sun.xyz, 0.0)).xyz;
	vec3 lit = colour * (command_ambient.rgb + command_sun_light.rgb * max(dot(lean, sun), 0.0) * 0.6);
	lit += command_sun_light.rgb * pow(max(dot(reflect(-normalize(VIEW), lean), sun), 0.0), 90.0) * 0.4 * (1.0 - foam);
	ALBEDO = lit;
	ALPHA = mix(0.8, 1.0, foam) * (1.0 - 0.7 * smoothstep(0.9, 1.0, edge) * (1.0 - foam));
}
#else
void fragment() {
	vec4 p = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, texture(depth, SCREEN_UV).r, 1.0);
	float deep = max(0.0, VERTEX.z - p.z / p.w);
	float h = high(UV);
	vec2 slope = vec2(high(UV + vec2(0.1, 0.0)) - h, high(UV + vec2(0.0, 0.1)) - h);
	NORMAL = normalize(NORMAL + (TANGENT * 0.0) + (VIEW_MATRIX * vec4(slope.x, 0.0, slope.y, 0.0)).xyz * 0.9);
	float foam = smoothstep(0.5, 0.1, deep) * smoothstep(0.5, 0.8, h) + smoothstep(1.15, 1.35, h) * 0.5;
	vec3 under = texture(behind, SCREEN_UV + slope * 0.03).rgb * vec3(0.55, 0.85, 0.85);
	float clear = exp(-deep * 0.9);
	ALBEDO = mix(mix(vec3(0.03, 0.22, 0.26), vec3(0.1, 0.42, 0.42), smoothstep(0.4, 1.2, h)), vec3(0.95), clamp(foam, 0.0, 1.0)) * (1.0 - clear * (1.0 - foam));
	EMISSION = under * clear * (1.0 - clamp(foam, 0.0, 1.0));
	ROUGHNESS = mix(0.08, 0.7, clamp(foam, 0.0, 1.0));
	SPECULAR = 0.5;
}
#endif
