shader_type spatial;
// Marks on the ground: each is a thin box, and whatever solid ground is seen inside it is darkened. Works on any ground, with one draw.
// A = middle, half size; B = the ground's up, turn; C = when made, seconds it lasts, seed, half thickness; COLOR = soot, opacity; CUSTOM = glow, cooling seconds
render_mode unshaded, blend_premul_alpha, depth_draw_never, depth_test_disabled, cull_front, shadows_disabled, fog_disabled, skip_vertex_transform;
//use unit
//use noise
//use sun
//use depth
//use cover
uniform float now = 0.0;
uniform sampler2D picture : source_color, hint_default_black, filter_linear_mipmap; // a game's own mark, if it has one
uniform float picture_used = 0.0;
//use sq
varying flat vec4 spot;
varying flat mat3 turn;
varying flat vec4 times;
varying flat vec4 soot;
varying flat vec4 glow;

void vertex() {
	mat4 d = transpose(MODEL_MATRIX);
	spot = d[0];
	vec3 n = normalize(d[1].xyz);
	vec3 x = normalize(abs(n.z) < 0.9 ? cross(n, vec3(0.0, 0.0, 1.0)) : cross(n, vec3(1.0, 0.0, 0.0)));
	vec3 z = cross(x, n);
	float c = cos(d[1].w), s = sin(d[1].w);
	turn = mat3(x * c + z * s, n, z * c - x * s);
	times = d[2];
	soot = COLOR;
	glow = INSTANCE_CUSTOM;
	float over = now >= d[2].x + d[2].y ? 0.0 : 1.0; // one that is done takes no pixels
	vec3 world = spot.xyz + turn * (VERTEX * vec3(spot.w, d[2].w, spot.w)) * over;
	VERTEX = (VIEW_MATRIX * vec4(world * unit, 1.0)).xyz;
	NORMAL = vec3(0.0, 0.0, 1.0);
}

void fragment() {
	vec3 view = scene_at(SCREEN_UV, INV_PROJECTION_MATRIX);
	vec3 ground = (INV_VIEW_MATRIX * vec4(view * unit, 1.0)).xyz / unit;
	vec3 p = (ground - spot.xyz) * turn; // into the box
	vec2 q = p.xz / spot.w;
	float r = length(q);
	if (r > 1.0 || abs(p.y) > times.w) {
		discard;
	}
	vec3 n = normalize(cross(dFdx(view), dFdy(view)));
	float flat_ = smoothstep(0.2, 0.5, abs(dot((INV_VIEW_MATRIX * vec4(n, 0.0)).xyz, turn[1])));
	float age = now - times.x;
	float left = 1.0 - smoothstep(0.5, 1.0, age / times.y);
	float cloud = textureLod(noise_map, q * 0.4 + times.z * 3.0, 0.0).r;
	float fine = textureLod(noise_map, q * 1.1 + times.z * 7.0, 0.0).a;
	float ray = textureLod(noise_map, vec2(atan(q.y, q.x) / TAU * 3.0 + times.z, times.z * 5.0 + r * 0.06), 0.0).g;
	float edge = r + (cloud - 0.5) * 0.45 + (fine - 0.5) * 0.12;
	float middle = 1.0 - smoothstep(0.12, 0.62, edge);
	float streaks = (1.0 - smoothstep(0.3, 1.0, edge - (ray - 0.45) * 0.9)) * 0.55;
	float a = max(middle * 0.92, streaks) * (1.0 - smoothstep(0.85, 1.0, r));
	vec3 c = soot.rgb * (sky_color + sun_color * 0.6);
	if (picture_used > 0.5) {
		vec4 t = textureLod(picture, q * 0.5 + 0.5, 0.0);
		a = t.a;
		c = t.rgb * soot.rgb * (sky_color + sun_color * 0.6);
	}
	a *= soot.a * left * flat_ * (1.0 - smoothstep(0.6, 1.0, abs(p.y) / times.w));
	float cool = exp(-age / max(glow.w, 0.01));
	float cracks = pow(clamp(1.0 - abs(cloud - 0.5) * 7.0 + (fine - 0.5) * 0.4, 0.0, 1.0), 3.0);
	vec3 hot = glow.rgb * cool * (cracks * middle + middle * middle * 0.25 * cool * cool) * left * flat_;
	vec4 o = cover(c * a, a);
	ALBEDO = o.rgb + hot;
	ALPHA = o.a;
}
