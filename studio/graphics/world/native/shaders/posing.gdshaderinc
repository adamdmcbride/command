ivec2 spot(int i) {
	return ivec2(i & 1023, i >> 10);
}
vec4 number(sampler2D map, int i) {
	return texelFetch(map, spot(i), 0);
}
// where a copy's numbers start (in two parts, as OpenGL keeps these four numbers only roughly)
int texel_of(vec4 own) {
	return (int(own.x + 0.5) + int(own.z + 0.5) * 1024) * 6;
}
vec3 straight(vec3 v) {
	return v / max(length(v), 1e-12);
}
vec4 blend_turn(vec4 a, vec4 b, float t) {
	return normalize(mix(a, dot(a, b) < 0.0 ? -b : b, t));
}
// a recording: x first step's texel, y steps (below 0: plays once), z when it began, w steps a second
void played(vec4 how, int part, out vec4 turn, out vec4 move) {
	float steps = abs(how.y);
	float at = (clock - how.z) * how.w;
	at = how.y > 0.0 ? at - floor(at / steps) * steps : clamp(at, 0.0, steps - 1.0);
	int a = min(int(at), int(steps) - 1);
	int b = a + 1;
	if (b >= int(steps)) {
		b = how.y > 0.0 ? 0 : a;
	}
	float t = at - float(a);
	int ia = int(how.x) + (a * parts + part) * 2;
	int ib = int(how.x) + (b * parts + part) * 2;
	turn = blend_turn(number(motion_map, ia), number(motion_map, ib), t);
	move = mix(number(motion_map, ia + 1), number(motion_map, ib + 1), t);
}
mat3 turn_matrix(vec4 q) {
	vec3 d = q.xyz + q.xyz;
	vec3 x = q.x * d;
	vec3 y = vec3(q.y * d.y, q.y * d.z, q.z * d.z);
	vec3 w = q.w * d;
	return mat3(vec3(1.0 - y.x - y.z, x.y + w.z, x.z - w.y), vec3(x.y - w.z, 1.0 - x.x - y.z, y.y + w.x), vec3(x.z + w.y, y.y - w.x, 1.0 - x.x - y.x));
}
// where a part is: how it is turned and sized, how its faces turn, and how far it has moved
void part_pose(int part, vec4 now, vec4 before, vec4 how, out mat3 turn, out mat3 faces, out vec3 move) {
	if (how.z >= 0.0) { // posed by hand: worked out on the processor
		int i = int(how.z) + part * 3;
		vec4 a = number(live_map, i);
		vec4 b = number(live_map, i + 1);
		vec4 c = number(live_map, i + 2);
		turn = transpose(mat3(a.xyz, b.xyz, c.xyz));
		faces = mat3(cross(turn[1], turn[2]), cross(turn[2], turn[0]), cross(turn[0], turn[1]));
		move = vec3(a.w, b.w, c.w);
		return;
	}
	vec4 q;
	vec4 m;
	played(now, part, q, m);
	float t = (clock - how.x) * how.y; // changing from one recording to the next
	if (t < 1.0) {
		vec4 q_b;
		vec4 m_b;
		played(before, part, q_b, m_b);
		t = smoothstep(0.0, 1.0, t);
		q = blend_turn(q_b, q, t);
		m = mix(m_b, m, t);
	}
	faces = turn_matrix(q);
	turn = faces * m.w;
	move = m.xyz;
}
vec3 posed(vec3 v, vec4 which, vec4 weigh, int from, out mat3 faces) {
	vec4 now = number(state_map, from + 2);
	vec4 before = number(state_map, from + 3);
	vec4 how = number(state_map, from + 4);
	mat3 turn;
	vec3 move;
	part_pose(int(which.x + 0.5), now, before, how, turn, faces, move);
	vec3 at = turn * v + move;
	if (weigh.x < 0.999) { // several bones pull on this point
		at *= weigh.x;
		mat3 sum = faces * weigh.x;
		for (int i = 1; i < 4; i++) {
			if (weigh[i] > 0.0) {
				part_pose(int(which[i] + 0.5), now, before, how, turn, faces, move);
				at += (turn * v + move) * weigh[i];
				sum += faces * weigh[i];
			}
		}
		faces = sum;
	}
	return at;
}
