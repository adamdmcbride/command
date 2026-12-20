#include "command_earth.h"

#include "command_paths.h"
#include "command_surface.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

using namespace godot;

extern "C" {
size_t cp_count(const World *);
bool cp_get(const World *, uint32_t, float *out13);
void cp_remove(World *, uint32_t);
uint32_t cp_add_mesh(World *, const float *points, size_t count, const uint32_t *corners, size_t corner_count, const float *at, const float *turn);
bool cp_set_mesh(World *, uint32_t, const float *points, size_t count, const uint32_t *corners, size_t corner_count);
void cp_add_flow(World *, const float *heights, size_t wide, size_t deep, float cell, const float *at);
void cp_flow_past(World *, uint32_t);
void cp_flow_dig(World *, const float *at, float radius, bool fill);
}
static const int PIECE = 16; // metres
static const uint32_t NO_BODY = UINT32_MAX;

// Grass on top, rock where it is steep, earth and then rock where it was dug. Pictures from three sides, as CommandSurface's are.
static const char *LOOK = R"(shader_type spatial;
uniform int u_transition_mask;
uniform sampler2D was : filter_linear, repeat_disable; // the land before digging
uniform vec2 was_size;
uniform vec3 times;
uniform sampler2D color_0 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D color_1 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D color_2 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D bump_0 : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D bump_1 : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D bump_2 : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D orm_0 : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D orm_1 : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D orm_2 : filter_linear_mipmap_anisotropic, repeat_enable;
// Mobile has one free varying on V3D. The triplanar material has no UV texture.
varying vec4 terrain_point;

// from godot_voxel's guide (MIT): how blocks of two finenesses meet
vec3 stitched(vec3 at, vec4 data) {
	int bits = floatBitsToInt(data.a);
	int mask = u_transition_mask & 0xff;
	float second = float((mask & bits & 63) != 0) * float((((bits >> 8) & 63) & ~mask) == 0);
	int seam = (bits >> 16) & 0xff;
	return mix(at, data.xyz, second) * float(seam == 0 || (seam & mask) != 0);
}
void vertex() {
	VERTEX = stitched(VERTEX, CUSTOM0);
	terrain_point = vec4(VERTEX + NODE_POSITION_WORLD, NORMAL.z);
	UV = NORMAL.xy;
}
// A picture laid in hexagons, each from another place in it, so that no square is seen again and again: Morten Mikkelsen's hex-tiling (MIT).
void hexed(sampler2D color, sampler2D orm, sampler2D bump, vec2 at, vec2 dx, vec2 dy, out vec3 c, out vec3 o, out vec2 b) {
	vec2 skewed = mat2(vec2(1.0, 0.0), vec2(-0.57735027, 1.15470054)) * (at * 1.5);
	vec2 base = floor(skewed), part = skewed - base;
	float third = 1.0 - part.x - part.y;
	vec3 w = third > 0.0 ? vec3(third, part.y, part.x) : vec3(-third, 1.0 - part.y, 1.0 - part.x);
	vec2 one = third > 0.0 ? base : base + vec2(1.0), two = base + (third > 0.0 ? vec2(0.0, 1.0) : vec2(1.0, 0.0)), three = base + (third > 0.0 ? vec2(1.0, 0.0) : vec2(0.0, 1.0));
	vec2 p[3] = { one, two, three };
	vec3 cs[3];
	for (int i = 0; i < 3; i++) {
		uvec2 q = uvec2(ivec2(p[i])) * uvec2(1597334673u, 3812015801u);
		uint h = (q.x ^ q.y) * 1597334673u;
		p[i] = at + vec2(float(h >> 16u), float(h & 65535u)) / 65536.0;
		cs[i] = textureGrad(color, p[i], dx, dy).rgb;
	}
	w = pow(w, vec3(7.0)) * mix(vec3(1.0), vec3(cs[0].g, cs[1].g, cs[2].g) + 0.05, 0.6);
	w /= w.x + w.y + w.z;
	c = cs[0] * w.x + cs[1] * w.y + cs[2] * w.z;
	o = vec3(0.0);
	b = vec2(0.0);
	for (int i = 0; i < 3; i++) {
		if (w[i] > 0.01) {
			o += textureGrad(orm, p[i], dx, dy).rgb * w[i];
			b += (textureGrad(bump, p[i], dx, dy).xy * 2.0 - 1.0) * w[i];
		}
	}
}
void laid(sampler2D of, sampler2D of_orm, sampler2D of_bump, vec3 p, vec3 dx, vec3 dy, vec3 w, float much, inout vec3 color, inout vec3 orm, inout vec3 bump) {
	vec2 at[3] = { p.zy, p.xz, p.xy }, dxs[3] = { dx.zy, dx.xz, dx.xy }, dys[3] = { dy.zy, dy.xz, dy.xy };
	for (int i = 0; i < 3; i++) {
		if (w[i] > 0.01) {
			vec3 c, o;
			vec2 b;
			hexed(of, of_orm, of_bump, at[i], dxs[i], dys[i], c, o, b);
			float share = w[i] * much;
			color += c * share;
			orm += o * share;
			bump += (i == 0 ? vec3(0.0, b.y, b.x) : i == 1 ? vec3(b.x, 0.0, b.y) : vec3(b, 0.0)) * share;
		}
	}
}
vec4 sides(sampler2D of, vec3 p, vec3 w) {
	return texture(of, p.zy) * w.x + texture(of, p.xz) * w.y + texture(of, p.xy) * w.z;
}
void fragment() {
	vec3 place = terrain_point.xyz;
	vec3 n = normalize(vec3(UV, terrain_point.w));
	vec3 w = pow(abs(n), vec3(6.0));
	w /= w.x + w.y + w.z;
	vec4 wave = sides(color_2, place * times.z * 0.13, w);
	float deep = texture(was, place.xz / was_size + 0.5).r - place.y + (wave.g - 0.5) * 0.8;
	float dug = smoothstep(0.5, 0.9, deep);
	float rock = max(smoothstep(3.0, 4.5, deep), smoothstep(0.72, 0.6, n.y + (wave.g - 0.5) * 0.3) * (1.0 - dug));
	vec3 share = vec3((1.0 - dug) * (1.0 - rock), dug * (1.0 - rock), rock);
	vec3 dx = dFdx(place), dy = dFdy(place);
	vec3 color = vec3(0.0), orm = vec3(0.0), bump = vec3(0.0);
	if (share.x > 0.01) { laid(color_0, orm_0, bump_0, place * times.x, dx * times.x, dy * times.x, w, share.x, color, orm, bump); }
	if (share.y > 0.01) { laid(color_1, orm_1, bump_1, place * times.y, dx * times.y, dy * times.y, w, share.y, color, orm, bump); }
	if (share.z > 0.01) { laid(color_2, orm_2, bump_2, place * times.z, dx * times.z, dy * times.z, w, share.z, color, orm, bump); }
	ALBEDO = color;
	AO = orm.r;
	ROUGHNESS = orm.g;
	METALLIC = orm.b;
	NORMAL = normalize((VIEW_MATRIX * vec4(normalize(n + bump), 0.0)).xyz);
}
)";

static Variant made(const char *kind) {
	return ClassDBSingleton::get_singleton()->instantiate(kind);
}

void CommandEarth::make(const PackedFloat32Array &heights, int wide, double cell, double caves, int seed) {
	ERR_FAIL_COND_MSG(wide < 2 || cell <= 0 || heights.size() < wide * 2 || heights.size() % wide != 0, "heights are rows of `wide` numbers, at least two");
	ERR_FAIL_COND_MSG(!ClassDBSingleton::get_singleton()->class_exists("VoxelLodTerrain"), "this engine was built without godot_voxel (engine/kit.sh)");
	const int deep = heights.size() / wide;
	const Vector2 size((wide - 1) * cell, (deep - 1) * cell);
	float low = heights[0], high = low;
	for (const float h : heights) {
		low = MIN(low, h);
		high = MAX(high, h);
	}
	if (land) {
		land->queue_free();
		eye->queue_free();
	}
	let_go();
	done.clear();
	first = heights;
	across = wide;
	apart = cell;
	tool.unref();

	const Ref<Image> image = Image::create_from_data(wide, deep, false, Image::FORMAT_RF, heights.to_byte_array());
	// how far above the land, or inside it: under 0 is solid
	const Variant shape = made("VoxelGeneratorGraph");
	Object *graph = shape;
	Object *f = graph->call("get_main_function");
	const auto node = [&](const char *kind) -> int64_t {
		return f->call("create_node", ClassDBSingleton::get_singleton()->class_get_integer_constant("VoxelGraphFunction", kind), Vector2(), 0);
	};
	const auto link = [&](int64_t from, int64_t to, int port) { f->call("add_connection", from, 0, to, port); };
	const auto sum = [&](const char *text, std::initializer_list<std::pair<const char *, int64_t>> of) {
		const int64_t at = node("NODE_EXPRESSION");
		f->call("set_node_param", at, 0, text);
		PackedStringArray names;
		for (const auto &one : of) {
			names.push_back(one.first);
		}
		f->call("set_expression_node_inputs", at, names);
		int port = 0;
		for (const auto &one : of) {
			link(one.second, at, port++);
		}
		return at;
	};
	const int64_t x = node("NODE_INPUT_X"), y = node("NODE_INPUT_Y"), z = node("NODE_INPUT_Z");
	const auto inside = [&](int64_t along, double half, int most) {
		const int64_t at = sum(String("a * {0} + {1}").format(Array::make(String::num(1.0 / cell), String::num(half / cell))).utf8().get_data(), { { "a", along } });
		const int64_t kept = node("NODE_CLAMP");
		link(at, kept, 0);
		f->call("set_node_default_input", kept, 1, 0.0);
		f->call("set_node_default_input", kept, 2, most - 1.001);
		return kept;
	};
	const int64_t ground = node("NODE_IMAGE_2D");
	f->call("set_node_param", ground, 0, image);
	f->call("set_node_param", ground, 1, 1); // smooth between points
	link(inside(x, size.x * 0.5, wide), ground, 0);
	link(inside(z, size.y * 0.5, deep), ground, 1);
	int64_t out;
	if (caves > 0) {
		int64_t noises[2];
		for (int i = 0; i < 2; i++) {
			const Variant held = made("ZN_FastNoiseLite");
			Object *noise = held;
			noise->set("seed", seed + i * 101);
			noise->set("period", 64.0);
			noise->set("fractal_octaves", 2);
			noises[i] = node("NODE_FAST_NOISE_3D");
			f->call("set_node_param", noises[i], 0, held);
			link(x, noises[i], 0);
			link(y, noises[i], 1);
			link(z, noises[i], 2);
		}
		const String text = String("max(y - h, ({0} - sqrt(a * a + b * b)) * 32.0)").format(Array::make(String::num(0.16 * CLAMP(caves, 0.0, 1.0))));
		out = sum(text.utf8().get_data(), { { "y", y }, { "h", ground }, { "a", noises[0] }, { "b", noises[1] } });
	} else {
		out = sum("y - h", { { "y", y }, { "h", ground } });
	}
	link(out, node("NODE_OUTPUT_SDF"), 0);
	const Dictionary wrong = graph->call("compile");
	ERR_FAIL_COND_MSG(!bool(wrong.get("success", false)), "the land's rule is wrong: " + String(wrong.get("message", "")));

	const Variant mesher = made("VoxelMesherTransvoxel");
	land = Object::cast_to<Node3D>(made("VoxelLodTerrain"));
	land->set("generator", shape);
	land->set("mesher", mesher);
	const double under = 96, most = MAX(size.x, size.y);
	bounds = AABB(Vector3(-size.x * 0.5, low - under, -size.y * 0.5), Vector3(size.x, high - low + under + 96, size.y));
	land->set("voxel_bounds", bounds);
	int coarser = 1;
	while (coarser < 7 && 64 << coarser < most) {
		coarser++;
	}
	land->set("lod_count", coarser + 1);
	land->set("lod_distance", 64.0);
	land->set("view_distance", int(most) + 256);
	land->set("full_load_mode_enabled", true); // dug anywhere, not only near the camera
	land->set("generate_collisions", true);
	land->set("collision_lod_count", 1);
	if (look.is_null()) {
		look.instantiate();
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(LOOK);
		look->set_shader(shader);
		set_surfaces(CommandSurface::make("grass", Color(0, 0, 0, 0), 0.3, seed), CommandSurface::make("dirt", Color(0, 0, 0, 0), 0.3, seed), CommandSurface::make("stone", Color(0, 0, 0, 0), 0.5, seed));
	}
	look->set_shader_parameter("was", ImageTexture::create_from_image(image));
	look->set_shader_parameter("was_size", size);
	land->set("material", look);
	add_child(land, false, INTERNAL_MODE_BACK);
	eye = Object::cast_to<Node3D>(made("VoxelViewer"));
	eye->set("view_distance", int(most) + 256);
	add_child(eye, false, INTERNAL_MODE_BACK);
	tool = land->call("get_voxel_tool");
	tool->set("channel", ClassDBSingleton::get_singleton()->class_get_integer_constant("VoxelBuffer", "CHANNEL_SDF"));
	tool->call("set_raycast_binary_search_iterations", 6);
	this->mesher = mesher;
	piece = made("VoxelBuffer");
	set_process(true);
}

// The pieces that a box, so far each way from a place, is in.
template <typename F> static void pieces_in(const Vector3 &from, const Vector3 &to, F each) {
	const Vector3i low = (from / PIECE).floor(), high = (to / PIECE).floor();
	for (int x = low.x; x <= high.x; x++) {
		for (int y = low.y; y <= high.y; y++) {
			for (int z = low.z; z <= high.z; z++) {
				each(Vector3i(x, y, z));
			}
		}
	}
}

void CommandEarth::set_physics(const Ref<RefCounted> &to) {
	ERR_FAIL_COND_MSG(to.is_valid() && command_world(to.ptr()) == nullptr, "a CommandPhysics, or null");
	let_go();
	physics = to;
	if (World *world = command_world(to.ptr()); world && !first.is_empty()) { // water flows over it too
		const float place[3] = { 0, 0, 0 };
		cp_add_flow(world, first.ptr(), across, first.size() / across, apart, place);
		for (int i = 0; i + 4 < done.size(); i += 5) {
			const float dug[3] = { done[i + 1], done[i + 2], done[i + 3] };
			cp_flow_dig(world, dug, done[i + 4], done[i] != 0);
		}
	}
	set_physics_process_priority(-1000); // before the game steps the physics
	set_physics_process(to.is_valid());
	_physics_process(0);
}
void CommandEarth::let_go() {
	World *world = command_world(physics.ptr());
	for (const KeyValue<Vector3i, uint32_t> &one : pieces) {
		if (world && one.value != NO_BODY) {
			cp_remove(world, one.value);
		}
	}
	pieces.clear();
}
void CommandEarth::_physics_process(double) {
	World *world = command_world(physics.ptr());
	if (world == nullptr || tool.is_null()) {
		return;
	}
	for (uint32_t id = 0; id < cp_count(world); id++) {
		float b[13];
		if (!cp_get(world, id, b)) {
			continue;
		}
		const Vector3 at(b[0], b[1], b[2]), next = at + Vector3(b[7], b[8], b[9]) * 0.25, room(6, 6, 6);
		const Vector3i own = (at / PIECE).floor();
		if (pieces.has(own) && pieces[own] == id) {
			continue; // a piece of the land itself
		}
		pieces_in(at.min(next) - room, at.max(next) + room, [&](const Vector3i &of) {
			if (!pieces.has(of) && bounds.intersects(AABB(Vector3(of) * PIECE, Vector3(PIECE, PIECE, PIECE)))) {
				touch(of);
			}
		});
	}
}
// Makes a piece's surface from the land as it is now.
void CommandEarth::touch(const Vector3i &at) {
	World *world = command_world(physics.ptr());
	const int from = mesher->call("get_minimum_padding"), side = PIECE + from + int(mesher->call("get_maximum_padding"));
	const int sdf = ClassDBSingleton::get_singleton()->class_get_integer_constant("VoxelBuffer", "CHANNEL_SDF");
	piece->call("create", side, side, side);
	tool->call("copy", at * PIECE - Vector3i(from, from, from), piece, 1 << sdf);
	const Ref<Mesh> mesh = mesher->call("build_mesh", piece, Array(), Dictionary());
	uint32_t &body = pieces.insert(at, pieces.has(at) ? pieces[at] : NO_BODY)->value;
	const PackedVector3Array faces = mesh.is_valid() ? mesh->get_faces() : PackedVector3Array();
	PackedFloat32Array points;
	PackedInt32Array corners;
	for (int i = 0; i < faces.size(); i++) {
		const Vector3 p = faces[i];
		for (const float x : { float(p.x), float(p.y), float(p.z) }) {
			points.push_back(x);
		}
		corners.push_back(i - i % 3 + 2 - i % 3); // the other way round than Godot's
	}
	const uint32_t *list = reinterpret_cast<const uint32_t *>(corners.ptr());
	if (body != NO_BODY && (faces.is_empty() || !cp_set_mesh(world, body, points.ptr(), faces.size(), list, corners.size()))) {
		cp_remove(world, body);
		body = NO_BODY;
	}
	if (body == NO_BODY && !faces.is_empty()) {
		const float place[3] = { float(at.x * PIECE), float(at.y * PIECE), float(at.z * PIECE) }, turn[4] = { 0, 0, 0, 1 };
		body = cp_add_mesh(world, points.ptr(), faces.size(), list, corners.size(), place, turn);
		cp_flow_past(world, body);
	}
}

void CommandEarth::set_surfaces(const Ref<ORMMaterial3D> &top, const Ref<ORMMaterial3D> &earth, const Ref<ORMMaterial3D> &rock) {
	const Ref<ORMMaterial3D> all[3] = { top, earth, rock };
	Vector3 times;
	for (int i = 0; i < 3; i++) {
		ERR_FAIL_COND_MSG(all[i].is_null(), "three surfaces: CommandSurface.make(\"grass\") and so on");
	}
	if (look.is_null()) {
		look.instantiate();
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(LOOK);
		look->set_shader(shader);
	}
	for (int i = 0; i < 3; i++) {
		const String n = "_" + String::num_int64(i);
		look->set_shader_parameter("color" + n, all[i]->get_texture(BaseMaterial3D::TEXTURE_ALBEDO));
		look->set_shader_parameter("bump" + n, all[i]->get_texture(BaseMaterial3D::TEXTURE_NORMAL));
		look->set_shader_parameter("orm" + n, all[i]->get_texture(BaseMaterial3D::TEXTURE_ORM));
		times[i] = all[i]->get_uv1_scale().x;
	}
	look->set_shader_parameter("times", times);
}

void CommandEarth::_process(double) {
	const Viewport *view = eye && is_inside_tree() ? get_viewport() : nullptr;
	if (const Camera3D *camera = view ? view->get_camera_3d() : nullptr) {
		eye->set_global_position(camera->get_global_position());
	}
}

void CommandEarth::change(int what, const Vector3 &at, double radius) {
	ERR_FAIL_COND_MSG(tool.is_null(), "make() the land first");
	ERR_FAIL_COND_MSG(!(radius > 0), "a radius above 0");
	tool->set("mode", what == 0 ? 1 : 0); // take away, or add
	tool->call("do_sphere", at, radius);
	if (World *world = command_world(physics.ptr())) {
		const float place[3] = { float(at.x), float(at.y), float(at.z) };
		cp_flow_dig(world, place, radius, what != 0);
		const Vector3 far = Vector3(1, 1, 1) * (radius + 2);
		pieces_in(at - far, at + far, [&](const Vector3i &of) {
			if (pieces.has(of)) {
				touch(of);
			}
		});
	}
	for (const double one : { double(what), double(at.x), double(at.y), double(at.z), radius }) {
		done.push_back(one);
	}
}
void CommandEarth::tunnel(const PackedVector3Array &places, double radius) {
	ERR_FAIL_COND_MSG(!(radius > 0), "a radius above 0");
	for (int i = 0; i < places.size(); i++) {
		const Vector3 from = places[MAX(i - 1, 0)], to = places[i];
		const int steps = MAX(1, int(Math::ceil(from.distance_to(to) / (radius * 0.5))));
		for (int step = 1; step <= steps; step++) {
			dig(from.lerp(to, float(step) / steps), radius);
		}
	}
}
void CommandEarth::load(const PackedFloat32Array &saved) {
	ERR_FAIL_COND_MSG(saved.size() % 5 != 0, "not what save() gave");
	for (int i = 0; i + 4 < saved.size(); i += 5) {
		change(int(saved[i]), Vector3(saved[i + 1], saved[i + 2], saved[i + 3]), saved[i + 4]);
	}
}

bool CommandEarth::solid(const Vector3 &at) const {
	ERR_FAIL_COND_V_MSG(tool.is_null(), false, "make() the land first");
	return double(const_cast<RefCounted *>(tool.ptr())->call("get_voxel_f_interpolated", at)) < 0;
}
Variant CommandEarth::hit(const Vector3 &from, const Vector3 &to) const {
	ERR_FAIL_COND_V_MSG(tool.is_null(), Variant(), "make() the land first");
	RefCounted *t = const_cast<RefCounted *>(tool.ptr());
	const Variant held = t->call("raycast", from, (to - from).normalized(), from.distance_to(to), 0xffffffffu);
	const Object *found = held;
	if (found == nullptr) {
		return Variant();
	}
	return from + (to - from).normalized() * double(found->get("distance"));
}
bool CommandEarth::is_drawn(const Vector3 &at) const {
	return land != nullptr && bool(land->call("is_area_meshed", AABB(at - Vector3(1, 1, 1), Vector3(2, 2, 2)), 0));
}

void CommandEarth::_bind_methods() {
	ClassDB::bind_method(D_METHOD("make", "heights", "wide", "cell", "caves", "seed"), &CommandEarth::make, DEFVAL(0.0), DEFVAL(1));
	ClassDB::bind_method(D_METHOD("dig", "at", "radius"), &CommandEarth::dig);
	ClassDB::bind_method(D_METHOD("fill", "at", "radius"), &CommandEarth::fill);
	ClassDB::bind_method(D_METHOD("tunnel", "places", "radius"), &CommandEarth::tunnel);
	ClassDB::bind_method(D_METHOD("set_physics", "physics"), &CommandEarth::set_physics);
	ClassDB::bind_method(D_METHOD("hit", "from", "to"), &CommandEarth::hit);
	ClassDB::bind_method(D_METHOD("solid", "at"), &CommandEarth::solid);
	ClassDB::bind_method(D_METHOD("is_drawn", "at"), &CommandEarth::is_drawn);
	ClassDB::bind_method(D_METHOD("set_surfaces", "top", "earth", "rock"), &CommandEarth::set_surfaces);
	ClassDB::bind_method(D_METHOD("save"), &CommandEarth::save);
	ClassDB::bind_method(D_METHOD("load", "saved"), &CommandEarth::load);
}
