// What looks wrong in a 3D scene, in words: what floats, is buried, or is drawn twice in one place. A picture hardly shows it.
#include "../graphics/world/native/ground.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/triangle_mesh.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <vector>

using namespace godot;

namespace {

const float NEAR = 0.05f; // metres: nearer is touching
const float LARGE = 12; // what is longer is land or a building: where its faces are matters, not its box

struct Thing {
	uint64_t id;
	String name;
	Ref<Material> paint;
	Ref<Mesh> mesh;
	Transform3D at;
	AABB box;
	Ref<TriangleMesh> faces;
	bool large;

	// How far along a line it is met; below 0: it is not.
	float meets(Vector3 from, Vector3 to) {
		if (!box.grow(NEAR).intersects_segment(from, to)) {
			return -1;
		}
		if (faces.is_null()) {
			faces = mesh->generate_triangle_mesh();
			if (faces.is_null()) {
				return -1;
			}
		}
		const Transform3D in = at.affine_inverse();
		const Dictionary hit = faces->intersect_segment(in.xform(from), in.xform(to));
		return hit.is_empty() ? -1 : at.xform(Vector3(hit["position"])).distance_to(from);
	}

	bool touches(Thing &other) {
		if (large && !other.large) {
			return other.touches(*this);
		}
		const AABB near = box.grow(NEAR);
		if (!near.intersects(other.box)) {
			return false;
		}
		if (!other.large || large) {
			return true;
		}
		const Vector3 low = near.position, size = near.size, middle = near.get_center();
		for (int i = 0; i < 9; i++) {
			const float x = low.x + size.x * (0.1f + 0.4f * (i % 3)), z = low.z + size.z * (0.1f + 0.4f * (i / 3));
			if (other.meets(Vector3(x, low.y + size.y, z), Vector3(x, low.y, z)) >= 0) {
				return true;
			}
		}
		return other.meets(Vector3(low.x, middle.y, middle.z), Vector3(low.x + size.x, middle.y, middle.z)) >= 0 ||
				other.meets(Vector3(middle.x, middle.y, low.z), Vector3(middle.x, middle.y, low.z + size.z)) >= 0;
	}
};

struct Scene {
	Node *top;
	std::vector<Thing> things;
	std::vector<Node3D *> grounds;

	// Its path, without names that the engine made up; its place if nothing is left.
	String called(Node *node) {
		String path = top->get_path_to(node);
		while (path.get_file().begins_with("@")) {
			path = path.get_base_dir();
		}
		if (path.contains("@") || path.is_empty() || path == ".") {
			const Vector3 at = Object::cast_to<Node3D>(node)->get_global_position();
			return node->get_class() + " at (" + String::num(at.x, 1) + ", " + String::num(at.y, 1) + ", " + String::num(at.z, 1) + ")";
		}
		return path;
	}

	void find(Node *node) {
		Node3D *solid = Object::cast_to<Node3D>(node);
		if (solid && !solid->is_visible()) {
			return;
		}
		if (node->is_class("CommandGround")) {
			grounds.push_back(solid);
		}
		MeshInstance3D *model = Object::cast_to<MeshInstance3D>(node);
		if (model && model->get_mesh().is_valid() && model->is_inside_tree() && things.size() < 500) {
			const Transform3D at = model->get_global_transform();
			const AABB box = at.xform(model->get_mesh()->get_aabb());
			things.push_back({ model->get_instance_id(), called(node), model->get_active_material(0), model->get_mesh(), at, box, {}, box.get_longest_axis_size() > LARGE });
		}
		for (int i = 0; i < node->get_child_count(); i++) {
			find(node->get_child(i));
		}
	}

	// The ground under a place; NAN: none.
	float ground(Vector3 at) {
		float high = NAN;
		for (Node3D *one : grounds) {
			const Vector3 in = one->to_local(at);
			// (a land's places are told from its middle)
			const command::CommandGround *ground = Object::cast_to<command::CommandGround>(one);
			const float y = one->call("height_at", Vector2(in.x, in.z) - (ground ? ground->get_middle() : Vector2()));
			high = std::fmax(high, one->to_global(Vector3(0, y, 0)).y);
		}
		return high;
	}
};

struct Face {
	size_t of;
	std::array<Vector3, 3> at;

	bool over(Vector3 point, Vector3 normal) const {
		for (int i = 0; i < 3; i++) {
			const Vector3 side = at[(i + 1) % 3] - at[i];
			if (side.cross(point - at[i]).dot(normal) < 0.001f) {
				return false;
			}
		}
		return true;
	}
};

String metres(float far) {
	return String::num(far, far < 1 ? 2 : 1) + " m";
}

} // namespace

// Where things were a little before: what moves may well float.
static std::map<uint64_t, Transform3D> before;

void command_audit_mark(Node *top) {
	Scene scene{ top, {}, {} };
	scene.find(top);
	before.clear();
	for (const Thing &thing : scene.things) {
		before[thing.id] = thing.at;
	}
}

static bool same_paint(const Thing &one, const Thing &two) {
	const Ref<BaseMaterial3D> a = one.paint, b = two.paint;
	return one.paint == two.paint || (a.is_valid() && b.is_valid() && a->get_albedo() == b->get_albedo() &&
			a->get_texture(BaseMaterial3D::TEXTURE_ALBEDO) == b->get_texture(BaseMaterial3D::TEXTURE_ALBEDO));
}

PackedStringArray command_audit(Node *top) {
	PackedStringArray said;
	Scene scene{ top, {}, {} };
	scene.find(top);
	auto &things = scene.things;
	const size_t count = things.size();

	// what touches what
	std::vector<size_t> group(count);
	std::iota(group.begin(), group.end(), 0);
	const auto root = [&](size_t i) {
		while (group[i] != i) {
			i = group[i] = group[group[i]];
		}
		return i;
	};
	std::vector<bool> stands(count);
	for (size_t i = 0; i < count; i++) {
		for (size_t k = 0; k < i; k++) {
			if (things[i].mesh == things[k].mesh && things[i].at.is_equal_approx(things[k].at)) {
				said.push_back(things[k].name + " and " + things[i].name + " are the same, in the same place");
			} else if (root(i) != root(k) && things[i].touches(things[k])) {
				group[root(i)] = root(k);
			}
		}
	}
	for (size_t i = 0; i < count; i++) {
		const Vector3 middle = things[i].box.get_center();
		const float ground = scene.ground(middle), low = things[i].box.position.y, high = low + things[i].box.size.y;
		const auto was = before.find(things[i].id);
		const bool moves = was != before.end() && !was->second.is_equal_approx(things[i].at);
		if (moves || things[i].large || low < ground + NEAR * 2) {
			stands[root(i)] = true;
		}
		if (high < ground - NEAR) {
			said.push_back(things[i].name + " is under the ground, by " + metres(ground - high));
		}
	}

	// of what floats, the lowest of each group
	std::map<size_t, size_t> lowest;
	for (size_t i = 0; i < count; i++) {
		const size_t of = root(i);
		if (!stands[of] && (!lowest.count(of) || things[i].box.position.y < things[lowest[of]].box.position.y)) {
			lowest[of] = i;
		}
	}
	std::vector<std::pair<String, PackedStringArray>> floats; // by how far above what
	for (const auto &[of, i] : lowest) {
		Vector3 from = things[i].box.get_center();
		from.y = things[i].box.position.y;
		const float ground = scene.ground(from);
		float gap = std::isnan(ground) ? 50 : from.y - ground;
		String what = "the ground";
		for (size_t k = 0; k < count; k++) {
			const float far = root(k) == of ? -1 : things[k].meets(from, from - Vector3(0, gap, 0));
			if (far >= 0 && far < gap) {
				gap = far;
				what = things[k].name;
			}
		}
		if (gap < 50) {
			const String how = metres(gap) + " above " + what;
			auto same = std::find_if(floats.begin(), floats.end(), [&](const auto &one) { return one.first == how; });
			same = same == floats.end() ? floats.insert(same, { how, {} }) : same;
			same->second.push_back(things[i].name);
		}
	}
	for (auto &[how, names] : floats) {
		const int64_t more = names.size() - 3;
		if (more > 0) {
			names.resize(3);
		}
		said.push_back(String(", ").join(names) + (more > 0 ? " and " + String::num_int64(more) + " more" : String()) + (names.size() > 1 ? " float " : " floats ") + how);
	}

	// faces in one plane, over each other, flicker
	std::map<std::array<int, 4>, std::vector<Face>> planes;
	size_t faces = 0;
	for (size_t i = 0; i < count && faces < 100000; i++) {
		const PackedVector3Array points = things[i].mesh->get_faces();
		if (points.size() > 3 * 2000) {
			continue;
		}
		faces += points.size() / 3;
		for (int64_t p = 0; p + 2 < points.size(); p += 3) {
			const Face face{ i, { things[i].at.xform(points[p]), things[i].at.xform(points[p + 1]), things[i].at.xform(points[p + 2]) } };
			const Vector3 across = (face.at[1] - face.at[0]).cross(face.at[2] - face.at[0]);
			if (across.length() > 0.04f) {
				const Vector3 n = across.normalized();
				planes[{ int(std::lround(n.x * 500)), int(std::lround(n.y * 500)), int(std::lround(n.z * 500)), int(std::lround(n.dot(face.at[0]) * 250)) }].push_back(face);
			}
		}
	}
	std::map<std::pair<size_t, size_t>, bool> told;
	for (const auto &[plane, all] : planes) {
		const Vector3 n = Vector3(plane[0], plane[1], plane[2]).normalized();
		for (size_t a = 0; a < all.size() && a < 300; a++) {
			for (size_t b = 0; b < all.size() && b < 300; b++) {
				const size_t one = all[a].of, two = all[b].of;
				const Vector3 middle = (all[a].at[0] + all[a].at[1] + all[a].at[2]) / 3;
				if (one == two || same_paint(things[one], things[two]) || told.count({ std::min(one, two), std::max(one, two) }) || !all[b].over(middle, n)) {
					continue;
				}
				told[{ std::min(one, two), std::max(one, two) }] = true;
				if (things[one].mesh != things[two].mesh || !things[one].at.is_equal_approx(things[two].at)) {
					said.push_back(things[one].name + " and " + things[two].name + " have faces in the same place, which flicker");
				}
			}
		}
	}
	if (said.size() > 12) {
		const int64_t more = said.size() - 12;
		said.resize(12);
		said.push_back("... and " + String::num_int64(more) + " more");
	}
	return said;
}

static Control *pressed(Node *node, Vector2 at) { // the one in front
	const CanvasItem *item = Object::cast_to<CanvasItem>(node);
	if (item && !item->is_visible()) {
		return nullptr;
	}
	for (int i = node->get_child_count() - 1; i >= 0; i--) {
		if (Control *found = pressed(node->get_child(i), at)) {
			return found;
		}
	}
	Control *control = Object::cast_to<Control>(node);
	const bool box = control && (control->get_class() == "Control" || control->is_class("Container")) && !control->is_class("PanelContainer");
	return control && !box && (control->get_global_transform_with_canvas().xform(Rect2(Vector2(), control->get_size()))).has_point(at) ? control : nullptr;
}

// What is seen at a place in the window.
String command_at(Node *top, Vector2 at) {
	if (Control *control = pressed(top, at)) {
		return String(top->get_path_to(control)) + " (" + control->get_class() + ")";
	}
	Camera3D *camera = top->get_viewport()->get_camera_3d();
	if (camera == nullptr) {
		return "nothing";
	}
	Scene scene{ top, {}, {} };
	scene.find(top);
	const Vector3 from = camera->project_ray_origin(at), way = camera->project_ray_normal(at);
	float near = float(camera->get_far());
	String found = "nothing";
	for (Thing &thing : scene.things) {
		const float far = thing.meets(from, from + way * near);
		if (far >= 0 && far < near) {
			near = far;
			found = thing.name;
		}
	}
	if (found == "nothing") {
		return found;
	}
	const Vector3 place = from + way * near;
	return found + ", " + metres(near) + " off, at (" + String::num(place.x, 1) + ", " + String::num(place.y, 1) + ", " + String::num(place.z, 1) + ")";
}
