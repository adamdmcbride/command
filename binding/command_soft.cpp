#include "command_floats.h"
#include "command_soft.h"
#include "command_characters.h"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>

#include <algorithm>
#include <array>
#include <map>

using namespace godot;

struct World;
extern "C" {
void cp_wind(World *, bool weather, const float *wind);
uint32_t cp_add_cloth(World *, const float *points, size_t count, const uint32_t *corners, size_t corner_count, float weight, float stiff);
uint32_t cp_add_jelly(World *, const float *points, size_t count, const uint32_t *corners, size_t corner_count, float mass, float firm);
uint32_t cp_add_line(World *, const float *from, const float *to, float length, float radius, float stiff, uint32_t a, uint32_t b);
void cp_soft_remove(World *, uint32_t);
size_t cp_soft_count(const World *, uint32_t);
void cp_soft_read(const World *, uint32_t, float *out);
size_t cp_soft_torn(const World *, uint32_t, uint8_t *out);
uint32_t cp_soft_pin(World *, uint32_t, const float *at, float radius, uint32_t body, const float *frame);
void cp_soft_hold(World *, uint32_t, uint32_t pin, const float *frame);
void cp_soft_unpin(World *, uint32_t);
void cp_soft_cut(World *, uint32_t, float part);
void cp_soft_limb(World *, uint32_t, uint32_t limb, const float *from, const float *to, float radius);
void cp_soft_ignore(World *, uint32_t, uint32_t body);
void cp_soft_push(World *, uint32_t, const float *push, const float *at, float radius);
void cp_soft_tear(World *, uint32_t, float times);
}
namespace command {
Vector3 wind_now();
}
bool command_rays();

namespace {
struct Frame {
	float f[7];
	Frame(const Transform3D &at) {
		const Quaternion q = at.basis.get_rotation_quaternion();
		const real_t all[7] = { at.origin.x, at.origin.y, at.origin.z, q.x, q.y, q.z, q.w };
		std::copy(all, all + 7, f);
	}
	operator const float *() const { return f; }
};
const uint32_t NONE = UINT32_MAX;
const int CHAIN_ROUND = 12, CHAIN_THICK = 6; // points round a link, and round its wire
const int ROPE_ROUND = 12, CABLE_ROUND = 8;
const double LAY = 7.0; // a rope's strands go round once in so many of its radii
} // namespace

CommandSoft::CommandSoft() {
	set_physics_process_priority(-1000); // what holds it is told before the game's step
	set_process_priority(1000); // it is drawn when all is where it will be
}
CommandSoft::~CommandSoft() {
	if (id != NONE && world.is_valid()) {
		cp_soft_remove(in(), id);
	}
}
World *CommandSoft::in() const { return reinterpret_cast<World *>(int64_t(world->call("get_handle"))); }

bool CommandSoft::ready_for(const Ref<RefCounted> &to) {
	ERR_FAIL_COND_V_MSG(id != NONE, false, "a CommandSoft is made once");
	ERR_FAIL_COND_V_MSG(!is_inside_tree(), false, "add it to the scene first, where it is to be");
	ERR_FAIL_COND_V_MSG(to.is_null() || !to->has_method("get_handle"), false, "it is made in a CommandPhysics");
	world = to;
	return true;
}

// What holds it.
bool CommandSoft::where(const Held &one, Transform3D &out) const {
	Object *object = ObjectDB::get_instance(ObjectID(one.node));
	if (one.character >= 0) {
		CommandCharacters *all = Object::cast_to<CommandCharacters>(object);
		if (!all || !all->has(one.character)) {
			return false;
		}
		out = all->get_bone(one.character, "chest");
		return true;
	}
	Node3D *node = Object::cast_to<Node3D>(object);
	if (!node || !node->is_inside_tree()) {
		return false;
	}
	out = node->get_global_transform();
	return true;
}
uint32_t CommandSoft::hold(const Vector3 &at, double r, uint64_t node, int64_t character) {
	const Held one{ 0, node, character };
	Transform3D frame;
	const bool moves = node != 0 && where(one, frame);
	const uint32_t pin = cp_soft_pin(in(), id, F3(at), r, NONE, Frame(frame));
	if (moves && pin != NONE) {
		if (held.empty()) {
			told = frame;
		}
		held.push_back({ pin, node, character });
	}
	return pin;
}
void CommandSoft::tell() {
	for (size_t i = 0; i < held.size(); i++) {
		Transform3D frame;
		if (where(held[i], frame)) {
			cp_soft_hold(in(), id, held[i].pin, Frame(frame));
			told = i == 0 ? frame : told;
		}
	}
	CommandCharacters *all = Object::cast_to<CommandCharacters>(ObjectDB::get_instance(ObjectID(people)));
	if (all && all->has(wearer)) {
		for (size_t i = 0; i < limbs.size(); i++) {
			cp_soft_limb(in(), id, i, F3(all->get_bone(wearer, limbs[i].from).origin), F3(all->get_bone(wearer, limbs[i].to).origin), limbs[i].thick);
		}
	}
}
void CommandSoft::_physics_process(double) {
	if (id != NONE) {
		cp_wind(in(), true, F3(command::wind_now()));
		tell();
	}
}
void CommandSoft::_process(double) {
	if (id != NONE && is_visible_in_tree()) {
		draw();
	}
}

// What it is made of.
void CommandSoft::add_part(const PackedVector3Array &all, const PackedVector2Array &uv, const PackedInt32Array &corners, const Ref<Material> &material) {
	Part part;
	part.first = parts.empty() ? 0 : parts.back().first + parts.back().count;
	part.count = all.size();
	part.arrays.resize(Mesh::ARRAY_MAX);
	PackedVector3Array up;
	up.resize(all.size());
	up.fill(Vector3(0, 1, 0));
	part.arrays[Mesh::ARRAY_VERTEX] = all;
	part.arrays[Mesh::ARRAY_NORMAL] = up;
	if (uv.size() == all.size()) {
		PackedFloat32Array along;
		for (int i = 0; i < all.size(); i++) {
			along.append_array({ 1, 0, 0, 1 });
		}
		part.arrays[Mesh::ARRAY_TANGENT] = along;
		part.arrays[Mesh::ARRAY_TEX_UV] = uv;
	}
	part.corners = corners;
	part.material = material;
	parts.push_back(part);
}
// Puts points within triangles, until none has a side longer than that: a mesh's large faces must bend.
static void split(PackedVector3Array &all, PackedVector3Array &normal, PackedVector2Array &uv, PackedColorArray &color, PackedInt32Array &corners, double longest) {
	std::map<std::pair<int, int>, int> middles;
	const auto middle = [&](int a, int b) {
		const auto [it, fresh] = middles.emplace(std::minmax(a, b), int(all.size()));
		if (fresh) {
			all.push_back((all[a] + all[b]) * 0.5);
			if (a < normal.size()) {
				normal.push_back((normal[a] + normal[b]).normalized());
			}
			if (a < uv.size()) {
				uv.push_back((uv[a] + uv[b]) * 0.5);
			}
			if (a < color.size()) {
				color.push_back(color[a].lerp(color[b], 0.5));
			}
		}
		return it->second;
	};
	for (int i = 0; i + 2 < corners.size() && corners.size() < 60000;) {
		int most = 0;
		const auto side = [&](int k) { return all[corners[i + k]].distance_squared_to(all[corners[i + (k + 1) % 3]]); };
		for (int k = 1; k < 3; k++) {
			// of two as long, the same one whichever triangle asks
			most = side(k) > side(most) * 1.0001 ? k : most;
		}
		if (side(most) <= longest * longest) {
			i += 3;
			continue;
		}
		const int a = corners[i + most], b = corners[i + (most + 1) % 3], c = corners[i + (most + 2) % 3], m = middle(a, b);
		corners.set(i, a), corners.set(i + 1, m), corners.set(i + 2, c);
		corners.append_array({ m, b, c });
	}
}
bool CommandSoft::take_mesh(const Ref<Mesh> &mesh, PackedVector3Array &all, PackedInt32Array &corners) {
	ERR_FAIL_COND_V_MSG(mesh.is_null(), false, "it needs a mesh");
	const Transform3D at = get_global_transform();
	normals.clear();
	for (int s = 0; s < mesh->get_surface_count(); s++) {
		const Array arrays = mesh->surface_get_arrays(s);
		PackedVector3Array some = arrays[Mesh::ARRAY_VERTEX], normal = arrays[Mesh::ARRAY_NORMAL];
		PackedVector2Array uv = arrays[Mesh::ARRAY_TEX_UV];
		PackedColorArray color = arrays[Mesh::ARRAY_COLOR];
		PackedInt32Array index = arrays[Mesh::ARRAY_INDEX];
		if (index.is_empty()) {
			for (int i = 0; i < some.size() / 3 * 3; i++) {
				index.push_back(i);
			}
		}
		if (index.is_empty()) {
			continue;
		}
		for (Vector3 &p : some) {
			p = at.xform(p);
		}
		double area = 0;
		for (int i = 0; i + 2 < index.size(); i += 3) {
			area += (some[index[i + 1]] - some[index[i]]).cross(some[index[i + 2]] - some[index[i]]).length() * 0.5;
		}
		split(some, normal, uv, color, index, Math::sqrt(area) * 0.06);
		const int first = all.size();
		all.append_array(some);
		for (int i = 0; i < some.size(); i++) {
			normals.push_back(i < normal.size() ? normal[i] : Vector3());
		}
		for (const int i : index) {
			corners.push_back(first + i);
		}
		add_part(some, uv, index, mesh->surface_get_material(s));
		if (!color.is_empty()) {
			parts.back().arrays[Mesh::ARRAY_COLOR] = color;
		}
	}
	ERR_FAIL_COND_V_MSG(all.is_empty(), false, "the mesh is empty");
	return true;
}
// Points at one place are lit as one; but not across an edge the mesh's own normals make.
void CommandSoft::find_twins() {
	std::map<std::array<int, 6>, uint32_t> seen;
	twin.resize(drawn.size());
	for (size_t i = 0; i < drawn.size(); i++) {
		const Vector3 p = drawn[i] * 2000.0, n = i < normals.size() ? normals[i] * 20.0 : Vector3();
		twin[i] = seen.emplace(std::array<int, 6>{ int(Math::round(p.x)), int(Math::round(p.y)), int(Math::round(p.z)), int(Math::round(n.x)), int(Math::round(n.y)), int(Math::round(n.z)) }, i).first->second;
	}
}
void CommandSoft::build() {
	size_t triangles = 0;
	for (const Part &part : parts) {
		triangles += part.corners.size() / 3;
	}
	gone.assign(look == CLOTH ? triangles : look == JELLY ? 0 : cp_soft_count(in(), id) - 1, 0);
	if (!gone.empty()) {
		torn = cp_soft_torn(in(), id, gone.data());
	}
	if (shape.is_null()) {
		shape.instantiate();
		set_mesh(shape);
	}
	shape->clear_surfaces();
	RenderingServer *draw = RenderingServer::get_singleton();
	size_t triangle = 0;
	for (Part &part : parts) {
		PackedInt32Array left;
		for (int i = 0; i + 2 < part.corners.size(); i += 3, triangle++) {
			// a cloth's are its triangles; a rope's go along it
			if (gone.empty() || !gone[triangle * gone.size() / triangles]) {
				left.append_array({ part.corners[i], part.corners[i + 1], part.corners[i + 2] });
			}
		}
		if (left.is_empty()) {
			left.append_array({ 0, 0, 0 });
		}
		part.arrays[Mesh::ARRAY_INDEX] = left;
		shape->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, part.arrays, Array(), Dictionary(), Mesh::ARRAY_FLAG_USE_DYNAMIC_UPDATE);
		const int s = shape->get_surface_count() - 1;
		shape->surface_set_material(s, part.material);
		const BitField<RenderingServer::ArrayFormat> format(int64_t(shape->surface_get_format(s)));
		part.rest = draw->mesh_surface_get_format_offset(format, part.count, RenderingServer::ARRAY_NORMAL);
		part.stride = draw->mesh_surface_get_format_normal_tangent_stride(format, part.count);
		part.made = draw->mesh_get_surface(shape->get_rid(), s);
		part.bytes = part.made["vertex_data"];
	}
}
void CommandSoft::draw() {
	static_assert(sizeof(Vector3) == 12, "points are read as they are");
	World *physics = in();
	const bool line = look != CLOTH && look != JELLY;
	auto &positions = line ? points : drawn;
	positions.resize(cp_soft_count(physics, id));
	if (positions.empty()) {
		return;
	}
	cp_soft_read(physics, id, &positions[0].x);
	// what holds it has gone on since the physics' step, by a little: along with it
	Transform3D now;
	if (!held.empty() && where(held[0], now) && now != told) {
		const Transform3D since = now.orthonormalized() * told.orthonormalized().affine_inverse();
		if (since.origin.length_squared() < 1e6) {
			for (Vector3 &p : positions) {
				p = since.xform(p);
			}
		}
	}
	if (!gone.empty() && cp_soft_torn(physics, id, nullptr) != torn) {
		build();
	}
	if (line) {
		draw_line();
	}
	normals.assign(drawn.size(), Vector3());
	tangents.assign(drawn.size(), Vector3());
	AABB box(drawn[0], Vector3());
	for (const Vector3 &p : drawn) {
		box.expand_to(p);
	}
	for (const Part &part : parts) {
		const PackedInt32Array corners = part.arrays[Mesh::ARRAY_INDEX];
		const PackedVector2Array uv = part.arrays[Mesh::ARRAY_TEX_UV];
		const int *c = corners.ptr();
		for (int i = 0; i < corners.size(); i += 3) {
			const uint32_t a = part.first + c[i], b = part.first + c[i + 1], d = part.first + c[i + 2];
			const Vector3 e = drawn[b] - drawn[a], f = drawn[d] - drawn[a], up = f.cross(e);
			for (const uint32_t k : { a, b, d }) {
				normals[twin[k]] += up;
			}
			if (!uv.is_empty()) {
				const Vector2 s = uv[c[i + 1]] - uv[c[i]], t = uv[c[i + 2]] - uv[c[i]];
				const double turn = s.cross(t);
				const Vector3 along = (e * t.y - f * s.y) * (turn < 0 ? -1.0 : 1.0);
				for (const uint32_t k : { a, b, d }) {
					tangents[k] += along;
				}
			}
		}
	}
	RenderingServer *draw = RenderingServer::get_singleton();
	// rays meet a surface as it was when it was added: for them it is added again
	const bool again = command_rays();
	if (again) {
		draw->mesh_clear(shape->get_rid());
	}
	for (size_t s = 0; s < parts.size(); s++) {
		Part &part = parts[s];
		uint8_t *bytes = part.bytes.ptrw();
		if (size_t(part.bytes.size()) < part.count * size_t(12) + part.count * size_t(part.stride)) {
			continue;
		}
		memcpy(bytes, &drawn[part.first], part.count * 12);
		const auto packed = [](const Vector2 &v) { return uint32_t(CLAMP(v.x * 65535, 0.0, 65535.0)) | uint32_t(CLAMP(v.y * 65535, 0.0, 65535.0)) << 16; };
		for (uint32_t i = 0; i < part.count; i++) {
			Vector3 n = normals[twin[part.first + i]].normalized();
			n = n == Vector3() ? Vector3(0, 1, 0) : n;
			const uint32_t up = packed(n.octahedron_encode());
			memcpy(bytes + part.rest + i * part.stride, &up, 4);
			if (part.stride >= 8) {
				Vector3 t = tangents[part.first + i];
				t -= n * n.dot(t);
				t = t.length_squared() < 1e-12 ? n.get_any_perpendicular() : t.normalized();
				const uint32_t along = packed(t.octahedron_tangent_encode(1));
				memcpy(bytes + part.rest + i * part.stride + 4, &along, 4);
			}
		}
		if (again) {
			part.made["vertex_data"] = part.bytes;
			part.made["aabb"] = box;
			draw->mesh_add_surface(shape->get_rid(), part.made);
			draw->mesh_surface_set_material(shape->get_rid(), s, part.material->get_rid());
		} else {
			draw->mesh_surface_update_vertex_region(shape->get_rid(), s, 0, part.bytes);
		}
	}
	set_custom_aabb(box.grow(0.1));
}

// A rope's points as a curve, and what is drawn along it.
void CommandSoft::draw_line() {
	const int last = int(points.size()) - 1;
	const auto curve = [&](double part) {
		const double at = CLAMP(part, 0.0, 1.0) * last;
		const int i = MIN(int(at), last - 1);
		const Vector3 a = points[i], b = points[i + 1];
		const Vector3 before = i > 0 && !gone[i - 1] ? points[i - 1] : a * 2 - b, after = i + 2 <= last && !gone[i + 1] ? points[i + 2] : b * 2 - a;
		return a.cubic_interpolate(b, before, after, at - i);
	};
	const int count = drawn.size();
	const auto frame = [&](double part, Vector3 &side, Vector3 &up, Vector3 &way) {
		way = (curve(part + 0.004) - curve(part - 0.004)).normalized();
		side = (side - way * side.dot(way)).normalized();
		up = way.cross(side);
	};
	Vector3 way = (points[1] - points[0]).normalized(), side = way.get_any_perpendicular(), up;
	if (look == CHAIN) {
		const int each = CHAIN_ROUND * CHAIN_THICK, links = count / each;
		const double pitch = length / links;
		for (int l = 0; l < links; l++) {
			const double part = (l + 0.5) / links;
			frame(part, side, up, way);
			const Vector3 at = curve(part), across = l % 2 ? side : up, out = l % 2 ? up : -side;
			for (int i = 0; i < CHAIN_ROUND; i++) {
				// a ring pulled long
				const double turn = i * godot::Math::TAU / CHAIN_ROUND;
				const Vector3 from = across * Math::cos(turn) + way * Math::sin(turn);
				const Vector3 spine = at + from * (radius * 1.5) + way * ((Math::sin(turn) > 0 ? 1 : -1) * (Math::abs(Math::sin(turn)) > 0.01) * MAX(pitch * 0.5 - radius * 0.8, 0.0));
				for (int k = 0; k < CHAIN_THICK; k++) {
					const double roll = k * godot::Math::TAU / CHAIN_THICK;
					drawn[l * each + i * CHAIN_THICK + k] = spine + (from * Math::cos(roll) + out * Math::sin(roll)) * (radius * 0.5);
				}
			}
		}
		return;
	}
	const int around = look == ROPE ? ROPE_ROUND : CABLE_ROUND, rings = count / around;
	for (int r = 0; r < rings; r++) {
		const double part = CLAMP((r - 1.0) / (rings - 3.0), 0.0, 1.0);
		frame(part, side, up, way);
		const Vector3 at = curve(part);
		const double wide = r == 0 || r == rings - 1 ? 0.0 : radius; // its ends are closed
		for (int i = 0; i < around; i++) {
			const double turn = i * godot::Math::TAU / around;
			// a rope is three strands laid round each other
			const double lobe = look == ROPE ? 1.0 - 0.22 * Math::abs(Math::sin(1.5 * (turn - part * length / (radius * LAY) * godot::Math::TAU))) : 1.0;
			drawn[r * around + i] = at + (side * Math::cos(turn) + up * Math::sin(turn)) * (wide * lobe);
		}
	}
}

// Making one.
void CommandSoft::start(const Color &color) {
	ERR_FAIL_COND_MSG(id == NONE, "it could not be made of that");
	Ref<StandardMaterial3D> plain;
	plain.instantiate();
	plain->set_albedo(color);
	plain->set_roughness(look == CHAIN || look == CABLE ? 0.5 : 0.9);
	plain->set_metallic(look == CHAIN ? 0.9 : 0.0);
	if (look == CLOTH) {
		plain->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
		plain->set_feature(BaseMaterial3D::FEATURE_BACKLIGHT, true); // some light comes through
		plain->set_backlight(Color(color.r * 0.3, color.g * 0.3, color.b * 0.3));
	}
	for (Part &part : parts) {
		if (part.material.is_null()) {
			part.material = plain;
		}
	}
	set_as_top_level(true);
	set_global_transform(Transform3D());
	cp_soft_tear(in(), id, tear);
	find_twins();
	build();
	draw();
}
bool CommandSoft::cloth(const PackedVector3Array &all, const PackedInt32Array &corners) {
	look = CLOTH;
	drawn.assign(all.ptr(), all.ptr() + all.size());
	id = cp_add_cloth(in(), &all[0].x, all.size(), reinterpret_cast<const uint32_t *>(corners.ptr()), corners.size(), weight, stiff);
	return id != NONE;
}
// Rows of points, from the top left, each `wide` + 1 long.
bool CommandSoft::sheet(const std::vector<Vector3> &all, int wide, int high, const Color &color) {
	PackedVector3Array spots;
	PackedVector2Array uv;
	PackedInt32Array corners;
	for (int j = 0; j <= high; j++) {
		for (int i = 0; i <= wide; i++) {
			spots.push_back(all[j * (wide + 1) + i]);
			uv.push_back(Vector2(real_t(i) / wide, real_t(j) / high));
		}
	}
	for (int j = 0; j < high; j++) {
		for (int i = 0; i < wide; i++) {
			const int a = j * (wide + 1) + i, b = a + 1, c = a + wide + 1, d = c + 1;
			if ((i + j) % 2) {
				corners.append_array({ a, b, d, a, d, c });
			} else {
				corners.append_array({ a, b, c, b, d, c });
			}
		}
	}
	add_part(spots, uv, corners, Ref<Material>());
	return cloth(spots, corners);
}
void CommandSoft::make_cloth(const Ref<RefCounted> &to, const Vector2 &size, const String &how, const Color &color) {
	ERR_FAIL_COND_MSG(!(size.x > 0 && size.y > 0), "its size is above 0 both ways");
	if (!ready_for(to)) {
		return;
	}
	const double cell = MAX(Math::sqrt(size.x * size.y / 800.0), MIN(size.x, size.y) / 20.0);
	const int wide = CLAMP(int(Math::round(size.x / cell)), 4, 60), high = CLAMP(int(Math::round(size.y / cell)), 4, 60);
	const Transform3D at = get_global_transform();
	std::vector<Vector3> all;
	for (int j = 0; j <= high; j++) {
		for (int i = 0; i <= wide; i++) {
			all.push_back(at.xform(Vector3((real_t(i) / wide - 0.5) * size.x, (0.5 - real_t(j) / high) * size.y, 0)));
		}
	}
	if (sheet(all, wide, high, color)) {
		// what holds it goes with what it is a child of
		Node3D *parent = Object::cast_to<Node3D>(get_parent());
		const uint64_t on = parent ? uint64_t(parent->get_instance_id()) : 0;
		for (int j = 0; j <= high; j++) {
			for (int i = 0; i <= wide; i++) {
				const bool top = j == 0, left = i == 0, right = i == wide, bottom = j == high;
				// rings along a rail or a pole, a few points apart
				const bool ring = (left || right) && (top || bottom), along = top || bottom ? i % 3 == 0 : j % 3 == 0;
				const bool yes = how == "top" ? top : how == "left" ? left && (ring || along) : how == "right" ? right && (ring || along) : how == "corners" ? top && (left || right) : how == "edges" ? (top || left || right || bottom) : false;
				if (yes) {
					hold(all[j * (wide + 1) + i], 0.001, on, -1);
				}
			}
		}
	}
	start(color);
}
void CommandSoft::make_cape(const Ref<RefCounted> &to, Node3D *on, int64_t character, double long_, const Color &color) {
	CommandCharacters *all = Object::cast_to<CommandCharacters>(on);
	ERR_FAIL_COND_MSG(!all || !all->has(character), "a cape is worn by one of a CommandCharacters");
	if (!ready_for(to)) {
		return;
	}
	const Transform3D place = all->get_place(character);
	const Vector3 left = all->get_bone(character, "upper_arm.L").origin, right = all->get_bone(character, "upper_arm.R").origin;
	const Vector3 up = place.basis.get_column(1).normalized(), back = place.basis.get_column(2).normalized(), across = (right - left).normalized();
	const double tall = all->get_rest("head").y / 0.87, half = left.distance_to(right) * 0.5;
	const double drop = long_ > 0 ? long_ : tall * 0.6;
	const int wide = 20, high = 32;
	std::vector<Vector3> spots;
	for (int j = 0; j <= high; j++) {
		for (int i = 0; i <= wide; i++) {
			// seen from behind: its left is the wearer's left
			const double u = i * 2.0 / wide - 1, v = double(j) / high;
			spots.push_back((left + right) * 0.5 + across * (u * half * (1.0 + 0.5 * v)) + up * (tall * 0.045 * (1 - 0.3 * u * u) - v * drop) + back * (tall * (0.075 - 0.07 * u * u) + v * drop * 0.15));
		}
	}
	if (sheet(spots, wide, high, color)) {
		for (int i = 0; i <= wide; i++) {
			hold(spots[i], 0.001, all->get_instance_id(), character);
		}
		const char *bones[][2] = { { "hips", "spine" }, { "spine", "chest" }, { "upper_arm.L", "upper_arm.R" }, { "chest", "neck" }, { "upper_arm.L", "forearm.L" }, { "upper_arm.R", "forearm.R" },
			{ "forearm.L", "hand.L" }, { "forearm.R", "hand.R" }, { "thigh.L", "shin.L" }, { "thigh.R", "shin.R" }, { "shin.L", "foot.L" }, { "shin.R", "foot.R" }, { "thigh.L", "thigh.R" } };
		const double thick[] = { 0.075, 0.085, 0.055, 0.06, 0.032, 0.032, 0.027, 0.027, 0.052, 0.052, 0.038, 0.038, 0.06 };
		for (int i = 0; i < 13; i++) {
			limbs.push_back({ bones[i][0], bones[i][1], thick[i] * tall });
		}
		people = all->get_instance_id();
		wearer = character;
		const int64_t walker = all->get_walker(character);
		if (walker >= 0) {
			cp_soft_ignore(in(), id, walker);
		}
		tell();
	}
	start(color);
}
void CommandSoft::make_from(const Ref<RefCounted> &to, const Ref<Mesh> &mesh) {
	PackedVector3Array all;
	PackedInt32Array corners;
	if (ready_for(to) && take_mesh(mesh, all, corners)) {
		cloth(all, corners);
		start(Color(0.8, 0.8, 0.8));
	}
}
void CommandSoft::make_jelly(const Ref<RefCounted> &to, const Ref<Mesh> &mesh, double mass, double firm) {
	PackedVector3Array all;
	PackedInt32Array corners;
	if (ready_for(to) && take_mesh(mesh, all, corners)) {
		look = JELLY;
		drawn.assign(all.ptr(), all.ptr() + all.size());
		id = cp_add_jelly(in(), &all[0].x, all.size(), reinterpret_cast<const uint32_t *>(corners.ptr()), corners.size(), mass, firm);
		start(Color(0.4, 0.8, 0.4));
	}
}
void CommandSoft::make_rope(const Ref<RefCounted> &to, const Vector3 &from, const Vector3 &end, int64_t a, int64_t b, double slack, double r, const String &kind) {
	ERR_FAIL_COND_MSG(!(r > 0), "a rope's radius is above 0");
	if (!ready_for(to)) {
		return;
	}
	look = kind == "chain" ? CHAIN : kind == "cable" ? CABLE : ROPE;
	radius = r;
	length = from.distance_to(end) * MAX(slack, 1.0);
	id = cp_add_line(in(), F3(from), F3(end), length, r, look == CABLE ? 0.5 : look == CHAIN ? 0.0 : 0.1, a < 0 ? NONE : uint32_t(a), b < 0 ? NONE : uint32_t(b));
	if (id == NONE) {
		return start(Color());
	}
	PackedInt32Array corners;
	const auto quads = [&](int first, int along, int around, bool ring) {
		for (int j = 0; j < along - (ring ? 0 : 1); j++) {
			for (int i = 0; i < around; i++) {
				const int o = first + j * around + i, p = first + (j + 1) % along * around + i;
				const int q = first + j * around + (i + 1) % around, s = first + (j + 1) % along * around + (i + 1) % around;
				corners.append_array({ o, p, q, q, p, s });
			}
		}
	};
	int count = 0;
	if (look == CHAIN) {
		const int links = CLAMP(int(Math::round(length / (r * 5.0))), 2, 400);
		for (int l = 0; l < links; l++) {
			quads(l * CHAIN_ROUND * CHAIN_THICK, CHAIN_ROUND, CHAIN_THICK, true);
		}
		count = links * CHAIN_ROUND * CHAIN_THICK;
	} else {
		const int around = look == ROPE ? ROPE_ROUND : CABLE_ROUND;
		const int rings = CLAMP(look == ROPE ? int(length / (r * LAY) * 10.0) : int(cp_soft_count(in(), id)) * 4, 24, 600);
		quads(0, rings, around, false);
		count = rings * around;
	}
	PackedVector3Array all;
	all.resize(count);
	drawn.assign(count, Vector3());
	add_part(all, PackedVector2Array(), corners, Ref<Material>());
	start(look == ROPE ? Color(0.62, 0.5, 0.33) : look == CABLE ? Color(0.06, 0.06, 0.07) : Color(0.3, 0.3, 0.32));
}

// What a game does with it.
void CommandSoft::pin(const Vector3 &at, double r, const Variant &to) {
	ERR_FAIL_COND_MSG(id == NONE, "make it first");
	Node3D *node = Object::cast_to<Node3D>(to);
	if (to.get_type() == Variant::INT || to.get_type() == Variant::FLOAT) {
		cp_soft_pin(in(), id, F3(at), r, uint32_t(int64_t(to)), Frame(Transform3D()));
	} else {
		hold(at, r, node ? uint64_t(node->get_instance_id()) : 0, -1);
	}
}
void CommandSoft::unpin() {
	if (id != NONE) {
		cp_soft_unpin(in(), id);
		held.clear();
	}
}
void CommandSoft::cut(double part) {
	if (id != NONE) {
		cp_soft_cut(in(), id, part);
	}
}
void CommandSoft::push(const Vector3 &push, const Vector3 &at, double r) {
	if (id != NONE) {
		cp_soft_push(in(), id, F3(push), F3(at), r);
	}
}
void CommandSoft::set_tear(double to) {
	tear = MAX(to, 0.0);
	if (id != NONE) {
		cp_soft_tear(in(), id, tear);
	}
}
PackedVector3Array CommandSoft::get_points() const {
	PackedVector3Array all;
	if (id != NONE) {
		all.resize(cp_soft_count(in(), id));
		cp_soft_read(in(), id, reinterpret_cast<float *>(all.ptrw()));
	}
	return all;
}

void CommandSoft::_bind_methods() {
	ClassDB::bind_method(D_METHOD("make_cloth", "world", "size", "hold", "color"), &CommandSoft::make_cloth, DEFVAL("top"), DEFVAL(Color(0.8, 0.8, 0.8)));
	ClassDB::bind_method(D_METHOD("make_cape", "world", "people", "character", "length", "color"), &CommandSoft::make_cape, DEFVAL(0.0), DEFVAL(Color(0.5, 0.05, 0.05)));
	ClassDB::bind_method(D_METHOD("make_from", "world", "mesh"), &CommandSoft::make_from);
	ClassDB::bind_method(D_METHOD("make_rope", "world", "from", "to", "a", "b", "slack", "radius", "look"), &CommandSoft::make_rope, DEFVAL(-1), DEFVAL(-1), DEFVAL(1.0), DEFVAL(0.03), DEFVAL("rope"));
	ClassDB::bind_method(D_METHOD("make_jelly", "world", "mesh", "mass", "firm"), &CommandSoft::make_jelly, DEFVAL(0.5));
	ClassDB::bind_method(D_METHOD("pin", "at", "radius", "to"), &CommandSoft::pin, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("unpin"), &CommandSoft::unpin);
	ClassDB::bind_method(D_METHOD("cut", "part"), &CommandSoft::cut);
	ClassDB::bind_method(D_METHOD("push", "push", "at", "radius"), &CommandSoft::push);
	ClassDB::bind_method(D_METHOD("get_points"), &CommandSoft::get_points);
	ClassDB::bind_method(D_METHOD("set_stiff", "stiff"), &CommandSoft::set_stiff);
	ClassDB::bind_method(D_METHOD("get_stiff"), &CommandSoft::get_stiff);
	ClassDB::bind_method(D_METHOD("set_weight", "weight"), &CommandSoft::set_weight);
	ClassDB::bind_method(D_METHOD("get_weight"), &CommandSoft::get_weight);
	ClassDB::bind_method(D_METHOD("set_tear", "times"), &CommandSoft::set_tear);
	ClassDB::bind_method(D_METHOD("get_tear"), &CommandSoft::get_tear);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "stiff"), "set_stiff", "get_stiff");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "weight"), "set_weight", "get_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "tear"), "set_tear", "get_tear");
}
