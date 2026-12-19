shader_type spatial;
//RENDER
// What a see-through StandardMaterial3D does, for the common cases of smoke and glow, so that fog of war can be put into it.
uniform vec4 albedo : source_color = vec4(1.0);
uniform sampler2D map : source_color, hint_default_white, filter_linear_mipmap, repeat_enable;
uniform bool vertex_colour = false;
uniform vec4 glow : source_color = vec4(0.0);
uniform float roughness = 1.0;
uniform int face = 0; // 1: turned to the camera; 2: the same, but upright; 3: particles, turned to the camera
uniform bool keep_size = false;
uniform vec2 frames = vec2(1.0);
uniform bool frames_loop = false;
void vertex() {
	if (face > 0) {
		mat4 turned = mat4(normalize(INV_VIEW_MATRIX[0]), normalize(INV_VIEW_MATRIX[1]), normalize(INV_VIEW_MATRIX[2]), MODEL_MATRIX[3]);
		if (face == 2) {
			turned[0] = vec4(normalize(cross(vec3(0.0, 1.0, 0.0), INV_VIEW_MATRIX[2].xyz)), 0.0);
			turned[1] = vec4(0.0, 1.0, 0.0, 0.0);
			turned[2] = vec4(normalize(cross(INV_VIEW_MATRIX[0].xyz, vec3(0.0, 1.0, 0.0))), 0.0);
		}
		if (face == 3) {
			float s = sin(INSTANCE_CUSTOM.x);
			float c = cos(INSTANCE_CUSTOM.x);
			turned = turned * mat4(vec4(c, -s, 0.0, 0.0), vec4(s, c, 0.0, 0.0), vec4(0.0, 0.0, 1.0, 0.0), vec4(0.0, 0.0, 0.0, 1.0));
		}
		vec3 size = !keep_size ? vec3(1.0) : vec3(length(MODEL_MATRIX[0].xyz), length(MODEL_MATRIX[1].xyz), length(MODEL_MATRIX[2].xyz));
		MODELVIEW_MATRIX = VIEW_MATRIX * turned * mat4(vec4(size.x, 0.0, 0.0, 0.0), vec4(0.0, size.y, 0.0, 0.0), vec4(0.0, 0.0, size.z, 0.0), vec4(0.0, 0.0, 0.0, 1.0));
		MODELVIEW_NORMAL_MATRIX = mat3(MODELVIEW_MATRIX);
	}
	if (frames.x * frames.y > 1.0) {
		float all = frames.x * frames.y;
		float n = floor(INSTANCE_CUSTOM.z * all);
		n = frames_loop ? mod(n, all) : clamp(n, 0.0, all - 1.0);
		UV = (UV + vec2(mod(n, frames.x), floor(n / frames.x))) / frames;
	}
}
void fragment() {
	vec4 c = texture(map, UV) * albedo;
	if (vertex_colour) {
		c *= COLOR;
	}
	ALBEDO = c.rgb;
	EMISSION = glow.rgb;
	ROUGHNESS = roughness;
	ALPHA = c.a;
}
