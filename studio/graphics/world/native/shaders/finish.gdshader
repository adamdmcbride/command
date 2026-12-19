shader_type spatial;
//SIDES
// What CommandFinish makes: many stuffs in one material, the wear of each edge, the shade of each corner.
uniform sampler2DArray colours : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2DArray bumps : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2DArray shines : filter_linear_mipmap_anisotropic, repeat_enable;
uniform float evening; // how bright windows are
uniform vec4 snow : source_color = vec4(0.9, 0.93, 1.0, 0.0);
#ifdef TWIG_CUTOUTS
uniform sampler2D twigs : filter_linear_mipmap, repeat_disable;
#endif
global uniform vec4 command_wind;
global uniform vec4 command_hero; // who the camera follows, and how wide
varying vec3 tint;
varying vec4 edge;
varying vec3 kind; // stuff, glow, how it faces up
varying float shade;

void vertex() {
	tint = pow(COLOR.rgb, vec3(2.2)) * 2.0;
	shade = COLOR.a;
	edge = CUSTOM0;
	vec3 at = MODEL_MATRIX[3].xyz;
	float own = fract(sin(dot(at.xz, vec2(12.9898, 78.233))) * 43758.5453) - 0.5;
	tint *= 1.0 + 0.1 * own;
	kind = vec3(UV2.x, max(-UV2.y, 0.0), normalize(MODEL_NORMAL_MATRIX * NORMAL).y);
	float sway = max(UV2.y, 0.0);
	if (sway > 0.0) {
		vec3 p = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
		vec2 wind = command_wind.xz + vec2(1.6, 0.8);
		float speed = length(wind);
		float gust = 0.5 + 0.5 * sin(dot(p.xz, wind / speed) * 0.25 - TIME * (0.8 + speed * 0.12));
		vec3 push = vec3(wind.x, 0.0, wind.y) / speed * (speed / (speed + 9.0)) * gust;
		push += 0.16 * vec3(sin(TIME * 2.3 + p.x * 2.1 + p.y * 1.7), 0.5 * sin(TIME * 2.9 + p.z * 2.3), sin(TIME * 2.1 + p.z * 1.9 + p.y));
		VERTEX += inverse(mat3(MODEL_MATRIX)) * push * sway * 0.22 * length(MODEL_MATRIX[0].xyz);
	}
}

void fragment() {
	// what stands between the camera and the hero is mostly holes
	if (command_hero.w > 0.0 && !IN_SHADOW_PASS) {
		vec3 hero = (VIEW_MATRIX * vec4(command_hero.xyz, 1.0)).xyz;
		float part = dot(VERTEX, hero) / dot(hero, hero);
		float clear = (1.0 - smoothstep(0.5, 1.0, length(VERTEX - hero * part) / (command_hero.w * max(part, 0.3) + 0.1))) * step(0.0, part) * step(length(hero) * part, length(hero) - command_hero.w * 1.1);
		clear = max(clear, 1.0 - smoothstep(0.8, 2.6, -VERTEX.z)) * step(command_hero.w, distance(VERTEX, hero)); // and what is in its face
		if (clear > fract(52.9829189 * fract(dot(floor(FRAGCOORD.xy), vec2(0.06711056, 0.00583715))))) {
			discard;
		}
	}
#ifdef TWIG_CUTOUTS
	// Old leaves and solid blades use (0.5, 0.5). Only twig cards carry the offset.
	// Both masks average below half. Stop clipping before the last mips erase the card.
	vec2 span = fwidth(UV) * vec2(2.0, 1.0);
	float cutoff = 0.5 * (1.0 - smoothstep(0.0625, 0.25, max(span.x, span.y)));
	float mask = texture(twigs, UV - vec2(2.0, 0.0)).r;
	if (UV.x > 1.5 && mask < cutoff) {
		discard;
	}
	vec3 uv = vec3(0.5, 0.5, 0.0);
#else
	vec3 uv = vec3(UV, floor(kind.x + 0.5));
#endif
	vec3 c = texture(colours, uv).rgb;
	vec3 shine = texture(shines, uv).rgb;
	float grain = dot(c, vec3(0.33)) * 3.2; // about 1
	vec3 all = c * 3.2 * tint;
	float worn = edge.w;
	float off = min(edge.x, min(edge.y, edge.z));
	float line = (1.0 - smoothstep(0.0, 0.022 + 0.05 * clamp(grain, 0.0, 1.4), off)) * worn;
	all = mix(all, all * 1.45 + 0.035, line);
	all *= mix(0.42, 1.0, shade);
	float white = snow.a * smoothstep(0.45, 0.7, kind.z + 0.25 * (grain - 1.0)) * smoothstep(0.1, 0.5, shade);
	all = mix(all, snow.rgb, white);
	ALBEDO = all;
	AO = mix(1.0, shade, 0.7) * shine.r;
	AO_LIGHT_AFFECT = 0.15;
	ROUGHNESS = mix(shine.g, 0.8, white);
	METALLIC = shine.b * (1.0 - white);
	NORMAL_MAP = texture(bumps, uv).rgb;
	NORMAL_MAP_DEPTH = 1.0 - white * 0.7;
	EMISSION = all * kind.y * evening * 3.0;
	if (!FRONT_FACING) {
		NORMAL = -NORMAL;
	}
}
