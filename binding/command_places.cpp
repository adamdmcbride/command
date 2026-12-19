#include "command_places.h"

#include "../graphics/world/native/simplify.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>

using namespace godot;

static const double CELL = 256;
static const int EACH = 12; // numbers a point: place, normal, place on a picture, colour

int CommandPlaces::put(const String &scene, const Transform3D &at, double reach) {
	ERR_FAIL_COND_V_MSG(!ResourceLoader::get_singleton()->exists(scene), -1, "no scene " + scene);
	ERR_FAIL_COND_V_MSG(!(reach > 0), -1, "a reach above 0: how many metres off it comes");
	size_t kind = 0;
	while (kind < kinds.size() && kinds[kind].path != scene) {
		kind++;
	}
	if (kind == kinds.size()) {
		kinds.emplace_back();
		kinds.back().path = scene;
	}
	Place place;
	place.kind = int(kind);
	place.at = at;
	place.reach = reach;
	place.cell = { int(kind), int(Math::floor(at.origin.x / CELL)), int(Math::floor(at.origin.z / CELL)) };
	Cell &cell = cells[place.cell];
	place.slot = int(cell.places.size());
	cell.places.push_back(int(places.size()));
	changed.insert(place.cell);
	places.push_back(place);
	return int(places.size()) - 1;
}

void CommandPlaces::take(int id) {
	ERR_FAIL_INDEX(id, int(places.size()));
	if (!places[id].gone) {
		places[id].gone = true;
		go(id);
	}
}

Node3D *CommandPlaces::node(int id) const {
	ERR_FAIL_INDEX_V(id, int(places.size()), nullptr);
	return places[id].node ? Object::cast_to<Node3D>(ObjectDB::get_instance(places[id].node)) : nullptr;
}
int CommandPlaces::loaded() const {
	return int(std::count_if(places.begin(), places.end(), [](const Place &one) { return one.node != 0; }));
}

// Has it read from the disk, on another thread. Whether it is here.
bool CommandPlaces::ask(Kind &kind, bool wait) {
	if (kind.scene.is_valid()) {
		return true;
	}
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (!kind.asked) {
		kind.asked = loader->load_threaded_request(kind.path) == OK;
	}
	if (!wait && loader->load_threaded_get_status(kind.path) == ResourceLoader::THREAD_LOAD_IN_PROGRESS) {
		return false;
	}
	kind.asked = false;
	kind.scene = loader->load_threaded_get(kind.path);
	ERR_FAIL_COND_V_MSG(kind.scene.is_null(), false, "cannot read " + kind.path);
	return true;
}

// Every mesh in it as one, with a tenth of the triangles.
void CommandPlaces::look(Kind &kind, const Ref<PackedScene> &scene) {
	struct Look {
		Ref<Material> material;
		std::vector<float> points;
		std::vector<unsigned int> index;
	};
	std::vector<Look> looks;
	Node *root = scene->instantiate();
	std::vector<std::pair<Node *, Transform3D>> todo = { { root, Transform3D() } };
	while (!todo.empty()) {
		const auto [node, above] = todo.back();
		todo.pop_back();
		const Node3D *solid = Object::cast_to<Node3D>(node);
		if (solid && !solid->is_visible()) {
			continue;
		}
		const Transform3D at = solid && node != root ? above * solid->get_transform() : above;
		for (int i = 0; i < node->get_child_count(); i++) {
			todo.push_back({ node->get_child(i), at });
		}
		const MeshInstance3D *drawn = Object::cast_to<MeshInstance3D>(node);
		if (drawn == nullptr || drawn->get_mesh().is_null()) {
			continue;
		}
		const Basis turn = at.basis.inverse().transposed();
		for (int s = 0; s < drawn->get_mesh()->get_surface_count(); s++) {
			const Array arrays = drawn->get_mesh()->surface_get_arrays(s);
			if (arrays.size() != Mesh::ARRAY_MAX) {
				continue;
			}
			const PackedVector3Array place = arrays[Mesh::ARRAY_VERTEX], normal = arrays[Mesh::ARRAY_NORMAL];
			const PackedVector2Array picture = arrays[Mesh::ARRAY_TEX_UV];
			const PackedColorArray colour = arrays[Mesh::ARRAY_COLOR];
			const PackedInt32Array index = arrays[Mesh::ARRAY_INDEX];
			Ref<Material> material = drawn->get_material_override();
			if (material.is_null()) {
				material = drawn->get_surface_override_material(s);
			}
			if (material.is_null()) {
				material = drawn->get_mesh()->surface_get_material(s);
			}
			auto look = std::find_if(looks.begin(), looks.end(), [&](const Look &one) { return one.material == material; });
			if (look == looks.end()) {
				looks.push_back({ material, {}, {} });
				look = looks.end() - 1;
			}
			const unsigned int first = look->points.size() / EACH;
			for (int i = 0; i < place.size(); i++) {
				const Vector3 p = at.xform(place[i]), n = normal.size() > i ? turn.xform(normal[i]).normalized() : Vector3(0, 1, 0);
				const Vector2 t = picture.size() > i ? picture[i] : Vector2();
				const Color c = colour.size() > i ? colour[i] : Color(1, 1, 1);
				for (const double one : { double(p.x), double(p.y), double(p.z), double(n.x), double(n.y), double(n.z), double(t.x), double(t.y), double(c.r), double(c.g), double(c.b), double(c.a) }) {
					look->points.push_back(float(one));
				}
			}
			for (int i = 0; i < (index.is_empty() ? place.size() : index.size()); i++) {
				look->index.push_back(first + (index.is_empty() ? i : index[i]));
			}
		}
	}
	root->queue_free();
	kind.drawn = true;
	for (Look &look : looks) {
		const size_t count = command::weld(look.points, EACH, look.index);
		std::vector<float> at(count * 3), shape(count * 9);
		for (size_t i = 0; i < count; i++) {
			std::copy_n(&look.points[i * EACH], 3, &at[i * 3]);
			std::copy_n(&look.points[i * EACH + 3], 9, &shape[i * 9]);
		}
		std::vector<int> index(look.index.begin(), look.index.end());
		if (index.size() > 600) {
			const float weigh[9] = { 0.5f, 0.5f, 0.5f, 0.2f, 0.2f, 0.5f, 0.5f, 0.5f, 0.5f };
			index = command::simplify(index, at, shape, weigh, 9, std::vector<int>(count, 0), 0.1f, 0.05f);
		}
		if (index.empty()) {
			continue;
		}
		PackedVector3Array place, normal;
		PackedVector2Array picture;
		PackedColorArray colour;
		PackedInt32Array corners;
		std::vector<int> kept(count, -1);
		for (const int i : index) {
			if (kept[i] < 0) {
				kept[i] = int(place.size());
				const float *p = &look.points[size_t(i) * EACH];
				place.push_back(Vector3(p[0], p[1], p[2]));
				normal.push_back(Vector3(p[3], p[4], p[5]));
				picture.push_back(Vector2(p[6], p[7]));
				colour.push_back(Color(p[8], p[9], p[10], p[11]));
			}
			corners.push_back(kept[i]);
		}
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = place;
		arrays[Mesh::ARRAY_NORMAL] = normal;
		arrays[Mesh::ARRAY_TEX_UV] = picture;
		arrays[Mesh::ARRAY_COLOR] = colour;
		arrays[Mesh::ARRAY_INDEX] = corners;
		if (kind.far.is_null()) {
			kind.far.instantiate();
		}
		kind.far->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		kind.far->surface_set_material(kind.far->get_surface_count() - 1, look.material);
	}
}

// A cell's far copies, anew.
void CommandPlaces::lay(const std::tuple<int, int, int> &which) {
	const Kind &kind = kinds[std::get<0>(which)];
	if (kind.far.is_null()) {
		return;
	}
	Cell &cell = cells[which];
	const Vector3 middle((std::get<1>(which) + 0.5) * CELL, 0, (std::get<2>(which) + 0.5) * CELL);
	if (cell.copies.is_null()) {
		cell.copies.instantiate();
		cell.copies->set_transform_format(MultiMesh::TRANSFORM_3D);
		cell.copies->set_mesh(kind.far);
		MultiMeshInstance3D *drawn = memnew(MultiMeshInstance3D);
		drawn->set_multimesh(cell.copies);
		drawn->set_position(middle);
		add_child(drawn, false, INTERNAL_MODE_BACK);
	}
	if (cell.copies->get_instance_count() != int(cell.places.size())) {
		cell.copies->set_instance_count(int(cell.places.size()));
	}
	for (const int id : cell.places) {
		show(id, places[id].node == 0 && !places[id].gone);
	}
}
void CommandPlaces::show(int id, bool far) {
	const Place &place = places[id];
	const Cell &cell = cells[place.cell];
	if (cell.copies.is_null() || place.slot >= cell.copies->get_instance_count()) {
		return;
	}
	const Vector3 middle((std::get<1>(place.cell) + 0.5) * CELL, 0, (std::get<2>(place.cell) + 0.5) * CELL);
	// hidden is nothing in size, where it stands: the box about them all stays right
	const Transform3D at(far ? place.at.basis : Basis().scaled(Vector3()), place.at.origin - middle);
	cell.copies->set_instance_transform(place.slot, at);
}

void CommandPlaces::come(int id) {
	Place &place = places[id];
	Kind &kind = kinds[place.kind];
	if (!ask(kind, true)) {
		place.gone = true;
		return;
	}
	Node *made = kind.scene->instantiate();
	Node3D *node = Object::cast_to<Node3D>(made);
	if (node == nullptr) {
		memdelete(made);
		place.gone = true;
		ERR_FAIL_MSG(kind.path + ": its first node is not a Node3D");
	}
	node->set_transform(place.at);
	place.node = node->get_instance_id();
	show(id, false);
	add_child(node, false, INTERNAL_MODE_BACK);
	emit_signal("came", id, node);
}
void CommandPlaces::go(int id) {
	if (Node3D *old = node(id)) {
		emit_signal("going", id, old);
		old->queue_free();
	}
	places[id].node = 0;
	show(id, !places[id].gone);
}

// Nearest first, no more than so many: what is here goes by where the camera is, never by how fast the disk is.
void CommandPlaces::turn(int most) {
	std::vector<std::pair<double, int>> due;
	for (Kind &kind : kinds) {
		kind.near = 0;
	}
	for (int id = 0; id < int(places.size()); id++) {
		Place &place = places[id];
		if (place.gone) {
			continue;
		}
		const double off = place.at.origin.distance_to(eye);
		if (off < place.reach * 1.5) {
			kinds[place.kind].near++;
		}
		if (place.node && off > place.reach * 1.2) {
			go(id); // callbacks may add places and invalidate place
		} else if (!place.node && off < place.reach) {
			due.push_back({ off, id });
		}
	}
	const size_t count = std::min(due.size(), size_t(most));
	if (count < due.size()) {
		std::partial_sort(due.begin(), due.begin() + count, due.end());
	} else {
		std::sort(due.begin(), due.end());
	}
	for (Kind &kind : kinds) {
		if (kind.near > 0) {
			ask(kind, false);
		}
	}
	for (size_t i = 0; i < count; i++) {
		const int id = due[i].second;
		if (!places[id].gone && !places[id].node) {
			come(id);
		}
	}
	// what each kind looks like from far off: one a frame
	for (size_t i = 0; i < kinds.size(); i++) {
		Kind &kind = kinds[i];
		if (!kind.drawn && ask(kind, false)) {
			look(kind, kind.scene);
			for (const auto &[which, cell] : cells) {
				if (std::get<0>(which) == int(i)) {
					changed.insert(which);
				}
			}
			break;
		}
	}
	for (Kind &kind : kinds) {
		if (kind.near == 0 && kind.drawn) {
			kind.scene.unref();
		}
	}
	for (const auto &which : changed) {
		lay(which);
	}
	changed.clear();
}

void CommandPlaces::wait() {
	ERR_FAIL_COND_MSG(!is_inside_tree(), "put it in the scene first");
	if (const Camera3D *camera = get_viewport()->get_camera_3d()) {
		eye = to_local(camera->get_global_position());
	}
	for (Kind &kind : kinds) {
		ask(kind, true);
	}
	for (size_t i = 0; i <= kinds.size(); i++) {
		turn(1 << 30);
	}
}
void CommandPlaces::_process(double) {
	const Viewport *view = get_viewport();
	if (const Camera3D *camera = view ? view->get_camera_3d() : nullptr) {
		eye = to_local(camera->get_global_position());
		turn(4);
	}
}

void CommandPlaces::_bind_methods() {
	ClassDB::bind_method(D_METHOD("put", "scene", "at", "reach"), &CommandPlaces::put, DEFVAL(150.0));
	ClassDB::bind_method(D_METHOD("take", "id"), &CommandPlaces::take);
	ClassDB::bind_method(D_METHOD("node", "id"), &CommandPlaces::node);
	ClassDB::bind_method(D_METHOD("loaded"), &CommandPlaces::loaded);
	ClassDB::bind_method(D_METHOD("wait"), &CommandPlaces::wait);
	ADD_SIGNAL(MethodInfo("came", PropertyInfo(Variant::INT, "id"), PropertyInfo(Variant::OBJECT, "node", PROPERTY_HINT_RESOURCE_TYPE, "Node3D")));
	ADD_SIGNAL(MethodInfo("going", PropertyInfo(Variant::INT, "id"), PropertyInfo(Variant::OBJECT, "node", PROPERTY_HINT_RESOURCE_TYPE, "Node3D")));
}
