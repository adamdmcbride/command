shader_type spatial;
// CROWD: many copies, posed and painted from number textures. PARTIAL: copies being built or fading (pixels are dropped).
#ifdef PARTIAL
render_mode cull_disabled;
#endif

group_uniforms surface;
uniform vec4 albedo : source_color = vec4(1.0);
uniform sampler2D albedo_map : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool vertex_colour = false;
uniform bool vertex_colour_srgb = false;
uniform float roughness = 1.0;
uniform float metallic = 0.0;
uniform sampler2D roughness_map : hint_default_white, filter_linear_mipmap, repeat_enable;
uniform vec4 roughness_channel = vec4(0.0, 1.0, 0.0, 0.0);
uniform sampler2D metallic_map : hint_default_white, filter_linear_mipmap, repeat_enable;
uniform vec4 metallic_channel = vec4(0.0, 0.0, 1.0, 0.0);
uniform sampler2D ao_map : hint_default_white, filter_linear_mipmap, repeat_enable;
uniform vec4 ao_channel = vec4(1.0, 0.0, 0.0, 0.0);
uniform sampler2D normal_map : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float normal_depth = 0.0;
uniform vec4 emission : source_color = vec4(0.0);
uniform sampler2D emission_map : source_color, hint_default_white, filter_linear_mipmap, repeat_enable;
uniform float cutout = 0.0;

group_uniforms team;
// where the team's colour goes: 0 nowhere, 1 a mask texture, 2 the vertices' alpha, 3 wherever the model is painted key_colour
uniform int mask_from = 0;
uniform sampler2D mask_map : hint_default_black, filter_linear_mipmap, repeat_enable;
uniform vec4 mask_channel = vec4(1.0, 0.0, 0.0, 0.0);
uniform vec4 key_colour : source_color = vec4(1.0, 0.0, 1.0, 1.0);
uniform float key_reach = 0.25;
uniform float team_floor = 0.0; // how brightly the team's colour shows with no light on it at all
uniform float far_tint = 0.35; // how much of the rest takes the team's colour when seen from very far

group_uniforms glow;
uniform sampler2D glow_map : hint_default_black, filter_linear_mipmap, repeat_enable;
uniform vec4 glow_channel = vec4(1.0, 0.0, 0.0, 0.0);
uniform vec4 glow_colour : source_color = vec4(0.4, 0.8, 1.0, 1.0);
uniform float glow_team = 1.0; // 1: glows in the team's colour
uniform float glow_strength = 3.0;

group_uniforms wear;
uniform sampler3D grime : hint_default_white, filter_linear_mipmap, repeat_enable;
uniform float wear = 0.25;
uniform float wear_size = 1.5; // metres
uniform vec4 bare_metal : source_color = vec4(0.5, 0.48, 0.46, 1.0);

group_uniforms build;
uniform vec4 build_colour : source_color = vec4(0.35, 0.8, 1.0, 1.0);
uniform float build_grid = 0.35; // metres between the lines
uniform vec2 build_span = vec2(0.0, 1.0); // the model's lowest and highest

varying flat vec4 team_damage;
varying flat vec4 states; // built, glow, flash, fade
varying vec3 rest_at;
varying vec3 rest_facing;

#ifdef CROWD
uniform sampler2D state_map : filter_nearest, repeat_disable;
uniform sampler2D live_map : filter_nearest, repeat_disable;
uniform sampler2D motion_map : filter_nearest, repeat_disable;
uniform float clock = 0.0;
uniform int parts = 1;
//POSING
#else
instance uniform vec4 team : source_color = vec4(0.1, 0.35, 0.9, 1.0);
instance uniform float damage = 0.0;
instance uniform float built = 1.0;
instance uniform float glow = 1.0;
instance uniform float flash = 0.0;
instance uniform float fade = 0.0;
instance uniform vec3 part_at = vec3(0.0);
#endif

void vertex() {
#ifdef CROWD
	int from = texel_of(INSTANCE_CUSTOM);
	team_damage = number(state_map, from);
	states = number(state_map, from + 1);
	states.w = INSTANCE_CUSTOM.y;
	rest_at = VERTEX;
	rest_facing = NORMAL;
	mat3 turn;
	vec3 v = posed(VERTEX, CUSTOM0, CUSTOM1, from, turn);
	VERTEX = v;
	NORMAL = straight(turn * NORMAL);
	TANGENT = straight(turn * TANGENT);
#else
	team_damage = vec4(team.rgb, damage);
	states = vec4(built, glow, flash, fade);
	rest_at = VERTEX + part_at;
	rest_facing = NORMAL;
#endif
}


void fragment() {
	vec3 team_colour = team_damage.rgb;
	float hurt = clamp(team_damage.a, 0.0, 1.0);
	float made = states.x;

#ifdef PARTIAL
	// a fixed grain on the screen; a fading copy loses pixels in its order
	float grain = fract(52.9829189 * fract(dot(FRAGCOORD.xy, vec2(0.06711056, 0.00583715))));
	if (grain < states.w) {
		discard;
	}
	vec3 cell = rest_at / (build_grid * METRE);
	float rough_line = texture(grime, rest_at * 0.31 / METRE).r - 0.5;
	float over = (rest_at.y - build_span.x) / max(0.01, build_span.y - build_span.x) + rough_line * 0.12 - made * 1.08 + 0.02;
	bool scaffold = made < 1.0 && over > 0.0;
	if (scaffold) {
		vec3 wide = fwidth(cell);
		vec3 near_line = abs(fract(cell + 0.5) - 0.5) / max(wide, vec3(1e-5));
		near_line += step(0.8, abs(normalize(rest_facing))) * 1e3; // a flat face has no lines along itself
		float line = min(near_line.x, min(near_line.y, near_line.z));
		// lines stay about 1.3 pixels wide up close; far away the grid thins into grain
		float cover = clamp(1.6 - line, 0.0, 1.0);
		cover = max(cover, smoothstep(0.15, 0.6, max(wide.x, max(wide.y, wide.z))) * 0.35);
		cover *= mix(1.0, 0.35, clamp(over * 1.3, 0.0, 1.0));
		if (cover <= fract(grain * 7.13 + 0.37)) {
			discard;
		}
	}
#endif

	vec4 paint = texture(albedo_map, UV) * albedo;
	if (vertex_colour) {
		vec3 c = COLOR.rgb;
		if (vertex_colour_srgb) {
			c = mix(pow((c + 0.055) / 1.055, vec3(2.4)), c / 12.92, lessThan(c, vec3(0.04045)));
		}
		paint.rgb *= c;
	}
	if (cutout > 0.0 && paint.a < cutout) {
		discard;
	}
	float team_here = 0.0;
	if (mask_from == 1) {
		team_here = dot(texture(mask_map, UV), mask_channel);
	} else if (mask_from == 2) {
		team_here = 1.0 - COLOR.a;
	} else if (mask_from == 3) {
		team_here = 1.0 - smoothstep(key_reach * 0.6, key_reach, distance(normalize(paint.rgb + 1e-4), normalize(key_colour.rgb + 1e-4)));
	}
	float light_here = dot(paint.rgb, vec3(0.2126, 0.7152, 0.0722));
	vec3 team_paint = team_colour * clamp(0.45 + light_here * 1.2, 0.3, 1.25);
	paint.rgb = mix(paint.rgb, team_paint, clamp(team_here, 0.0, 1.0));
	float across = length(fwidth(rest_at)) / METRE; // metres in a pixel
	float far = smoothstep(0.04, 0.5, across);
	paint.rgb = mix(paint.rgb, team_colour * (0.5 + light_here), far * far_tint);
	// in the dark the team's colour still shows: some of it is given out, and that much less thrown back, so by day it looks the
	// same; a dim colour gives out more, as blue would otherwise be lost first
	float team_share = mix(clamp(team_here, 0.0, 1.0), 1.0, far * far_tint) * team_floor;
	vec3 own_light = min(team_colour * clamp(0.18 / max(dot(team_colour, vec3(0.2126, 0.7152, 0.0722)), 0.01), 1.0, 4.0), vec3(1.0)) * team_share;
	paint.rgb *= 1.0 - team_share;

	float rough = roughness * dot(texture(roughness_map, UV), roughness_channel);
	float metal = metallic * dot(texture(metallic_map, UV), metallic_channel);

	// wear: grime in patches, then chips down to the metal; damage adds soot, and at the end embers in the cracks
	vec4 g = texture(grime, rest_at / (wear_size * METRE * 4.0));
	vec4 fine = texture(grime, rest_at / (wear_size * METRE));
	float worn = clamp(wear + hurt * 0.8, 0.0, 1.0);
	float close = 1.0 - smoothstep(0.1, 0.4, across);
	float dirt = smoothstep(0.35, 0.75, g.r + (fine.r - 0.5) * 0.5) * worn;
	paint.rgb *= 1.0 - dirt * 0.45;
	rough = mix(rough, 0.95, dirt * 0.7);
	float chips = smoothstep(0.0, 0.06, fine.r * 0.7 + g.g * 0.45 - (1.02 - worn * 0.42)) * close;
	paint.rgb = mix(paint.rgb, bare_metal.rgb * (0.6 + 0.6 * fine.b), chips);
	metal = mix(metal, 0.9, chips);
	rough = mix(rough, 0.42, chips);
	float soot = smoothstep(0.0, 0.3, g.r + (g.g - 0.5) * 0.4 - 1.0 + hurt * 0.85);
	paint.rgb = mix(paint.rgb, vec3(0.012, 0.011, 0.01), soot * 0.88);
	rough = mix(rough, 1.0, soot);
	metal *= 1.0 - soot;
	float crack = 1.0 - smoothstep(0.0, 0.035, abs(fine.r - 0.5));
	vec3 embers = vec3(1.0, 0.16, 0.02) * crack * soot * smoothstep(0.45, 0.9, hurt) * (0.4 + 2.2 * g.b * g.b);

	vec3 shine = emission.rgb * texture(emission_map, UV).rgb * states.y;
	float glow_here = dot(texture(glow_map, UV), glow_channel);
	if (mask_from == 2) {
		glow_here = max(glow_here, step(1.5, UV2.x)); // a model coloured by vertex marks its lamps with UV2.x = 2
	}
	shine += mix(glow_colour.rgb, team_colour, glow_team) * glow_here * glow_strength * states.y * (1.0 - soot);
	shine += embers + own_light * (1.0 - soot * 0.8);

	ALBEDO = paint.rgb;
	ROUGHNESS = clamp(rough, 0.04, 1.0);
	METALLIC = clamp(metal, 0.0, 1.0);
	SPECULAR = 0.5;
	AO = dot(texture(ao_map, UV), ao_channel);
	NORMAL_MAP = texture(normal_map, UV).rgb;
	NORMAL_MAP_DEPTH = normal_depth;

#ifdef PARTIAL
	if (made < 1.0) {
		vec3 hot = build_colour.rgb;
		if (scaffold) {
			ALBEDO = vec3(0.0);
			METALLIC = 0.0;
			ROUGHNESS = 1.0;
			SPECULAR = 0.0;
			shine = hot * 1.6 * mix(1.0, 0.3, clamp(over, 0.0, 1.0));
		} else {
			float below = -over;
			shine += hot * (6.0 * smoothstep(0.035, 0.0, below) + 0.5 * exp(-below * 9.0));
		}
	}
	if (!FRONT_FACING) {
		NORMAL = -NORMAL;
		ALBEDO *= 0.3;
	}
#endif
	EMISSION = shine + vec3(states.z);
}
