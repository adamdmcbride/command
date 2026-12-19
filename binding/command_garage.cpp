// A model's parts taken off, put on and changed, and its versions. Its painting: command_paint.cpp.
#include "command_garage.h"
#include "command_model.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/gd_script.hpp>
#include <godot_cpp/classes/gltf_document.hpp>
#include <godot_cpp/classes/gltf_state.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/triangle_mesh.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/object.hpp>

#include <array>
#include <functional>
#include <map>
#include <set>

using namespace godot;

static const char *KEPT = "res://models/parts";
static const int KINDS[] = { Mesh::ARRAY_VERTEX, Mesh::ARRAY_NORMAL, Mesh::ARRAY_TANGENT, Mesh::ARRAY_COLOR, Mesh::ARRAY_TEX_UV, Mesh::ARRAY_TEX_UV2, Mesh::ARRAY_BONES, Mesh::ARRAY_WEIGHTS };

// --- meshes ---

Flats command_flats(MeshInstance3D *mesh) {
	Flats all;
	const Ref<Mesh> from = mesh->get_mesh();
	for (int s = 0; from.is_valid() && s < from->get_surface_count(); s++) {
		Flat flat;
		flat.material = mesh->get_active_material(s);
		const Array arrays = from->surface_get_arrays(s);
		const int points = PackedVector3Array(arrays[Mesh::ARRAY_VERTEX]).size();
		std::vector<PackedFloat32Array> lists;
		for (const int kind : KINDS) {
			PackedFloat32Array list;
			const auto add = [&](const auto &from, int each) {
				list.resize(from.size() * each);
				const float *in = reinterpret_cast<const float *>(from.ptr());
				std::copy(in, in + list.size(), list.ptrw());
			};
			switch (arrays[kind].get_type()) {
				case Variant::PACKED_VECTOR3_ARRAY: add(PackedVector3Array(arrays[kind]), 3); break;
				case Variant::PACKED_VECTOR2_ARRAY: add(PackedVector2Array(arrays[kind]), 2); break;
				case Variant::PACKED_COLOR_ARRAY: add(PackedColorArray(arrays[kind]), 4); break;
				case Variant::PACKED_FLOAT32_ARRAY: list = arrays[kind]; break;
				case Variant::PACKED_INT32_ARRAY:
					for (const int32_t one : PackedInt32Array(arrays[kind])) {
						list.push_back(one);
					}
					break;
				default: break;
			}
			flat.many[kind] = points ? list.size() / points : 0;
			flat.at[kind] = flat.many[kind] ? flat.wide : -1;
			flat.wide += flat.many[kind];
			lists.push_back(list);
		}
		flat.rows.resize(size_t(points) * flat.wide);
		for (size_t k = 0; k < lists.size(); k++) {
			const int kind = KINDS[k], many = flat.many[kind];
			for (int i = 0; i < points * many; i++) {
				flat.rows[size_t(i / many) * flat.wide + flat.at[kind] + i % many] = lists[k][i];
			}
		}
		const PackedInt32Array order = arrays[Mesh::ARRAY_INDEX];
		for (int i = 0; i < (order.is_empty() ? points : order.size()) / 3 * 3; i++) {
			flat.corners.push_back(order.is_empty() ? i : order[i]);
		}
		all.push_back(flat);
	}
	return all;
}

Ref<ArrayMesh> command_mesh(const Flats &all) {
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	for (const Flat &flat : all) {
		if (flat.corners.empty()) {
			continue;
		}
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		for (const int kind : KINDS) {
			const int many = flat.at[kind] < 0 ? 0 : flat.many[kind];
			if (many == 0) {
				continue;
			}
			std::vector<float> list;
			for (int i = 0; i < flat.points(); i++) {
				const float *row = &flat.rows[size_t(i) * flat.wide + flat.at[kind]];
				list.insert(list.end(), row, row + many);
			}
			const auto into = [&](auto made, int each) {
				made.resize(list.size() / each);
				std::copy(list.begin(), list.end(), reinterpret_cast<float *>(made.ptrw()));
				arrays[kind] = made;
			};
			switch (kind) {
				case Mesh::ARRAY_VERTEX: case Mesh::ARRAY_NORMAL: into(PackedVector3Array(), 3); break;
				case Mesh::ARRAY_TEX_UV: case Mesh::ARRAY_TEX_UV2: into(PackedVector2Array(), 2); break;
				case Mesh::ARRAY_COLOR: into(PackedColorArray(), 4); break;
				case Mesh::ARRAY_BONES: {
					PackedInt32Array bones;
					for (const float one : list) {
						bones.push_back(one);
					}
					arrays[kind] = bones;
				} break;
				default: into(PackedFloat32Array(), 1);
			}
		}
		PackedInt32Array order;
		order.resize(flat.corners.size());
		std::copy(flat.corners.begin(), flat.corners.end(), order.ptrw());
		arrays[Mesh::ARRAY_INDEX] = order;
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, TypedArray<Array>(), Dictionary(), flat.many[Mesh::ARRAY_BONES] == 8 ? Mesh::ARRAY_FLAG_USE_8_BONE_WEIGHTS : 0);
		mesh->surface_set_material(mesh->get_surface_count() - 1, flat.material);
	}
	return mesh;
}

void command_wear_mesh(MeshInstance3D *on, const Ref<ArrayMesh> &mesh) {
	for (int s = 0; s < on->get_surface_override_material_count(); s++) {
		on->set_surface_override_material(s, Ref<Material>());
	}
	on->set_mesh(mesh);
}

Flat Flat::some(const std::vector<char> &faces) const {
	Flat made = *this;
	made.rows.clear();
	made.corners.clear();
	std::vector<int> to(points(), -1);
	for (size_t i = 0; i < corners.size(); i++) {
		if (faces[i / 3]) {
			int &now = to[corners[i]];
			if (now < 0) {
				now = made.points();
				made.rows.insert(made.rows.end(), rows.begin() + size_t(corners[i]) * wide, rows.begin() + size_t(corners[i] + 1) * wide);
			}
			made.corners.push_back(now);
		}
	}
	return made;
}

void Flat::move(const Transform3D &by) {
	const bool over = by.basis.determinant() < 0;
	const Basis facing = by.basis.inverse().transposed();
	for (int i = 0; i < points(); i++) {
		const auto change = [&](int kind, const auto &how) {
			if (at[kind] >= 0) {
				float *to = &rows[size_t(i) * wide + at[kind]];
				const Vector3 p = how(Vector3(to[0], to[1], to[2]));
				to[0] = p.x, to[1] = p.y, to[2] = p.z;
			}
		};
		change(Mesh::ARRAY_VERTEX, [&](const Vector3 &p) { return by.xform(p); });
		change(Mesh::ARRAY_NORMAL, [&](const Vector3 &p) { return facing.xform(p).normalized(); });
		change(Mesh::ARRAY_TANGENT, [&](const Vector3 &p) { return by.basis.xform(p).normalized(); });
		if (over && at[Mesh::ARRAY_TANGENT] >= 0) {
			rows[size_t(i) * wide + at[Mesh::ARRAY_TANGENT] + 3] *= -1;
		}
	}
	for (size_t i = 0; over && i < corners.size(); i += 3) {
		std::swap(corners[i], corners[i + 1]);
	}
}

// New edges where the plane goes through.
void Flat::slice(const Plane &plane) {
	std::map<std::pair<int, int>, int> made;
	const float near = 1e-5f;
	const auto side = [&](int i) {
		const float far = plane.distance_to(point(i));
		return std::abs(far) < near ? 0.0f : far;
	};
	const auto between = [&](int a, int b) {
		if (a > b) {
			std::swap(a, b);
		}
		const auto [at, fresh] = made.insert({ { a, b }, points() });
		if (fresh) {
			const float t = side(a) / (side(a) - side(b));
			for (int k = 0; k < wide; k++) {
				const float x = rows[size_t(a) * wide + k], y = rows[size_t(b) * wide + k];
				rows.push_back(this->at[Mesh::ARRAY_BONES] >= 0 && k >= this->at[Mesh::ARRAY_BONES] ? x : x + (y - x) * t);
			}
		}
		return at->second;
	};
	std::vector<int> all;
	for (size_t f = 0; f < corners.size(); f += 3) {
		std::vector<int> parts[2];
		float most = 0, least = 0;
		for (int k = 0; k < 3; k++) {
			const int a = corners[f + k], b = corners[f + (k + 1) % 3];
			const float s = side(a), t = side(b);
			most = MAX(most, s), least = MIN(least, s);
			if (s >= 0) {
				parts[0].push_back(a);
			}
			if (s <= 0) {
				parts[1].push_back(a);
			}
			if (s * t < 0) {
				const int c = between(a, b);
				parts[0].push_back(c);
				parts[1].push_back(c);
			}
		}
		if (most == 0 || least == 0) {
			all.insert(all.end(), corners.begin() + f, corners.begin() + f + 3);
			continue;
		}
		for (const std::vector<int> &part : parts) {
			for (size_t k = 2; k < part.size(); k++) {
				all.insert(all.end(), { part[0], part[k - 1], part[k] });
			}
		}
	}
	corners = all;
}

using Place = std::array<int64_t, 3>;

static Place rounded(const Vector3 &p, double one) { return { int64_t(Math::round(p.x / one)), int64_t(Math::round(p.y / one)), int64_t(Math::round(p.z / one)) }; }

// Sets that become one.
struct Sets {
	std::vector<int> up;
	int add() { return up.emplace_back(up.size()); }
	int of(int i) {
		while (up[i] != i) {
			i = up[i] = up[up[i]];
		}
		return i;
	}
	void join(int a, int b) { up[of(a)] = of(b); }
};

static double size_of(const Flats &all) {
	AABB box;
	bool any = false;
	for (const Flat &flat : all) {
		for (int i = 0; i < flat.points(); i++) {
			any ? box.expand_to(flat.point(i)) : void(box.position = flat.point(i));
			any = true;
		}
	}
	return MAX(box.size.length(), 1e-6);
}

// Which connected piece each face is of, 0 the biggest. Crumbs go with the piece they are nearest to.
static std::vector<std::vector<int>> pieces(const Flats &all) {
	Sets sets;
	std::map<Place, int> known;
	const double one = size_of(all) * 1e-5;
	std::vector<std::vector<int>> of;
	for (const Flat &flat : all) {
		std::vector<int> at;
		for (int i = 0; i < flat.points(); i++) {
			const auto [place, fresh] = known.insert({ rounded(flat.point(i), one), int(sets.up.size()) });
			if (fresh) {
				sets.add();
			}
			at.push_back(place->second);
		}
		std::vector<int> faces;
		for (size_t i = 0; i < flat.corners.size(); i += 3) {
			sets.join(at[flat.corners[i]], at[flat.corners[i + 1]]);
			sets.join(at[flat.corners[i]], at[flat.corners[i + 2]]);
			faces.push_back(at[flat.corners[i]]);
		}
		of.push_back(faces);
	}
	struct One {
		int id, faces = 0;
		AABB box;
	};
	std::map<int, One> found;
	int count = 0;
	for (size_t s = 0; s < all.size(); s++) {
		for (size_t f = 0; f < of[s].size(); f++) {
			of[s][f] = sets.of(of[s][f]);
			One &it = found[of[s][f]];
			for (int k = 0; k < 3; k++) {
				const Vector3 p = all[s].point(all[s].corners[f * 3 + k]);
				it.faces || k ? it.box.expand_to(p) : void(it.box.position = p);
			}
			it.id = of[s][f];
			it.faces++;
			count++;
		}
	}
	std::vector<One> order;
	for (const auto &[id, it] : found) {
		order.push_back(it);
	}
	std::stable_sort(order.begin(), order.end(), [](const One &a, const One &b) { return a.faces > b.faces; });
	std::map<int, int> number;
	const size_t kept = std::count_if(order.begin(), order.end(), [&](const One &it) { return it.faces * 200 >= count; });
	for (size_t i = 0; i < order.size(); i++) {
		size_t to = i;
		if (i > 0 && (i >= kept || i >= 64)) {
			double best = INFINITY;
			for (size_t k = 0; k < MAX(size_t(1), MIN(kept, size_t(64))); k++) {
				const Vector3 p = order[i].box.get_center();
				const double far = p.distance_to(p.clamp(order[k].box.position, order[k].box.get_end()));
				if (far < best) {
					best = far, to = k;
				}
			}
		}
		number[order[i].id] = to;
	}
	for (std::vector<int> &faces : of) {
		for (int &face : faces) {
			face = number[face];
		}
	}
	return of;
}

// Closes the open edges that lie on a plane.
static void close(Flats &all, const Plane &plane) {
	const double one = size_of(all) * 1e-5;
	struct Edge {
		size_t surface;
		int a, b;
	};
	std::map<std::pair<Place, Place>, Edge> open;
	for (size_t s = 0; s < all.size(); s++) {
		const Flat &flat = all[s];
		for (size_t i = 0; i < flat.corners.size(); i++) {
			const int a = flat.corners[i], b = flat.corners[i / 3 * 3 + (i + 1) % 3];
			if (std::abs(plane.distance_to(flat.point(a))) > one * 5 || std::abs(plane.distance_to(flat.point(b))) > one * 5) {
				continue;
			}
			const Place p = rounded(flat.point(a), one), q = rounded(flat.point(b), one);
			if (p != q && !open.erase({ q, p })) {
				open[{ p, q }] = { s, a, b };
			}
		}
	}
	Sets sets;
	std::map<Place, int> known;
	const auto number = [&](const Place &p) {
		const auto [at, fresh] = known.insert({ p, int(sets.up.size()) });
		if (fresh) {
			sets.add();
		}
		return at->second;
	};
	for (const auto &[at, edge] : open) {
		sets.join(number(at.first), number(at.second));
	}
	struct Rim {
		std::vector<Edge> edges;
		Vector3 sum;
	};
	std::map<int, Rim> rims;
	for (const auto &[at, edge] : open) {
		Rim &rim = rims[sets.of(number(at.first))];
		rim.edges.push_back(edge);
		rim.sum += all[edge.surface].point(edge.a);
	}
	for (const auto &[id, rim] : rims) {
		if (rim.edges.size() < 3) {
			continue;
		}
		Flat &flat = all[rim.edges[0].surface];
		const std::vector<float> like(flat.rows.begin() + size_t(rim.edges[0].a) * flat.wide, flat.rows.begin() + size_t(rim.edges[0].a + 1) * flat.wide);
		const auto add = [&](const Vector3 &p) {
			std::vector<float> row = like;
			const Vector3 out = -plane.normal; // (of what is above it)
			for (int k = 0; k < 3; k++) {
				row[k] = p[k];
				if (flat.at[Mesh::ARRAY_NORMAL] >= 0) {
					row[flat.at[Mesh::ARRAY_NORMAL] + k] = out[k];
				}
			}
			flat.rows.insert(flat.rows.end(), row.begin(), row.end());
			return flat.points() - 1;
		};
		const int middle = add(rim.sum / rim.edges.size());
		for (const Edge &edge : rim.edges) {
			const Vector3 p = all[edge.surface].point(edge.a), q = all[edge.surface].point(edge.b);
			const int a = add(p), b = add(q);
			flat.corners.insert(flat.corners.end(), { b, a, middle });
		}
	}
}

// --- nodes ---

static void each(Node *node, const std::function<void(Node *)> &does) {
	for (int i = 0; i < node->get_child_count(); i++) {
		each(node->get_child(i), does);
	}
	does(node); // after those under it: it may go
}

static std::vector<MeshInstance3D *> meshes(Node *under) {
	std::vector<MeshInstance3D *> all;
	each(under, [&](Node *node) {
		MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(node);
		if (mesh && mesh->get_mesh().is_valid() && mesh->get_mesh()->get_surface_count() > 0) {
			all.push_back(mesh);
		}
	});
	return all;
}

static Transform3D between(const Node *node, const Node *top) {
	Transform3D all;
	for (; node && node != top; node = node->get_parent()) {
		if (const Node3D *one = Object::cast_to<Node3D>(node)) {
			all = one->get_transform() * all;
		}
	}
	return all;
}

// Its looks first: the drawing of a node outlives its materials by a moment, and would miss them.
static void forget(Node *node) {
	for (MeshInstance3D *mesh : meshes(node)) {
		command_wear_mesh(mesh, Ref<ArrayMesh>());
	}
	memdelete(node);
}

static void throw_away(Node *node) {
	const bool in_game = node->is_inside_tree();
	if (node->get_parent()) {
		node->get_parent()->remove_child(node);
	}
	in_game ? node->queue_free() : forget(node);
}

static void belong(Node *node, Node *top) {
	each(node, [&](Node *one) {
		if (one != top) {
			one->set_owner(top);
		}
	});
}

static Node *copy_of(Node *node) { return node->duplicate(Node::DUPLICATE_GROUPS); }

// Makes `a` as `b` is, what is the same staying, so that those who hold it still do.
static void match(Node *a, Node *b, Node *top) {
	TypedArray<Node> old = a->get_children();
	for (int i = 0; i < old.size(); i++) {
		Node *one = Object::cast_to<Node>(old[i]);
		Node *as = b->get_node_or_null(NodePath(String(one->get_name())));
		if (one->get_owner() == top && (as == nullptr || as->get_class() != one->get_class())) {
			throw_away(one);
		}
	}
	for (int i = 0; i < b->get_child_count(); i++) {
		Node *as = b->get_child(i), *one = a->get_node_or_null(NodePath(String(as->get_name())));
		if (one == nullptr) {
			one = copy_of(as);
			a->add_child(one);
			belong(one, top);
		} else {
			match(one, as, top);
		}
		a->move_child(one, MIN(i, a->get_child_count() - 1));
		if (Node3D *place = Object::cast_to<Node3D>(one)) {
			place->set_transform(Object::cast_to<Node3D>(as)->get_transform());
		}
		MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(one), *like = Object::cast_to<MeshInstance3D>(as);
		if (mesh && like) {
			command_wear_mesh(mesh, Ref<ArrayMesh>());
			mesh->set_mesh(like->get_mesh());
			for (int s = 0; s < like->get_surface_override_material_count(); s++) {
				mesh->set_surface_override_material(s, like->get_surface_override_material(s));
			}
		}
		for (const StringName &name : one->get_meta_list()) {
			one->remove_meta(name);
		}
		for (const StringName &name : as->get_meta_list()) {
			one->set_meta(name, as->get_meta(name));
		}
	}
}

static Node3D *load_model(const String &path) {
	const String kind = path.get_extension().to_lower();
	if ((kind == "glb" || kind == "gltf") && FileAccess::file_exists(path)) { // itself: what it was made into for the game may be less
		Ref<GLTFDocument> document;
		Ref<GLTFState> state;
		document.instantiate();
		state.instantiate();
		state->set_handle_binary_image(GLTFState::HANDLE_BINARY_EMBED_AS_UNCOMPRESSED);
		return document->append_from_file(path, state) == OK ? Object::cast_to<Node3D>(document->generate_scene(state)) : nullptr;
	}
	const Ref<Resource> loaded = ResourceLoader::get_singleton()->exists(path) ? ResourceLoader::get_singleton()->load(path) : Ref<Resource>();
	const Ref<PackedScene> scene = loaded;
	const Ref<GDScript> script = loaded;
	if (scene.is_valid()) {
		Node *made = scene->instantiate();
		Node3D *model = Object::cast_to<Node3D>(made);
		if (model == nullptr && made) {
			forget(made);
		}
		return model;
	}
	if (script.is_valid() && script->get_instance_base_type() == StringName("CommandModel")) {
		const Ref<CommandModel> made = const_cast<GDScript *>(*script)->call("new");
		Node3D *model = memnew(Node3D);
		MeshInstance3D *mesh = memnew(MeshInstance3D);
		mesh->set_mesh(made->mesh());
		mesh->set_name(path.get_file().get_basename());
		model->add_child(mesh);
		mesh->set_owner(model);
		return model;
	}
	return nullptr;
}

static bool write_model(Node3D *model, const String &path) {
	Ref<GLTFDocument> document;
	Ref<GLTFState> state;
	document.instantiate();
	state.instantiate();
	const Transform3D at = model->get_transform();
	model->set_transform(Transform3D());
	DirAccess::make_dir_recursive_absolute(path.get_base_dir());
	const bool good = document->append_from_scene(model, state) == OK && document->write_to_filesystem(state, path) == OK;
	model->set_transform(at);
	ERR_FAIL_COND_V_MSG(!good, false, "could not save " + path + (path.begins_with("res://") ? ": a game given to people saves to user://" : ""));
	return true;
}

static bool colour(const Variant &from, Color &to) {
	if (from.get_type() == Variant::COLOR) {
		to = from;
		return true;
	}
	const Color wrong(-1, -1, -1);
	to = Color::from_string(String(from), wrong);
	ERR_FAIL_COND_V_MSG(to == wrong, false, "no colour \"" + String(from) + "\": give a Color, a name such as \"dark red\", or \"#c02010\"");
	return true;
}

// --- the garage ---

CommandGarage::CommandGarage() {
	const char *plain[][2] = { { "wheel", "wheel tyre tire" }, { "track", "track tread" }, { "gun", "gun barrel cannon launcher" }, { "turret", "turret" }, { "door", "door gate hatch" },
		{ "window", "window glass" }, { "lamp", "lamp light" }, { "head", "head helmet skull" }, { "arm", "arm hand" }, { "leg", "leg foot thigh shin" }, { "wing", "wing" },
		{ "lid", "lid cover" }, { "body", "body hull chassis torso base" } };
	for (const auto &one : plain) {
		roles[one[0]] = one[1];
	}
}

CommandGarage::~CommandGarage() { drop(); }

Node3D *CommandGarage::top() const { return Object::cast_to<Node3D>(ObjectDB::get_instance(root)); }

void CommandGarage::drop() {
	for (Node3D *one : before) {
		forget(one);
	}
	before.clear();
	Node3D *model = top();
	if (model && model->get_parent() == nullptr && !model->is_inside_tree()) {
		forget(model);
	}
	root = ObjectID();
	dirty = false;
}

Ref<CommandGarage> CommandGarage::open(const Variant &what) {
	Node3D *model = Object::cast_to<Node3D>(what);
	String path;
	if (model == nullptr) {
		path = what;
		model = path.is_empty() ? memnew(Node3D) : load_model(path);
		ERR_FAIL_NULL_V_MSG(model, this, "no model " + path + ": give a .glb, .gltf, .fbx, .tscn, a script that extends CommandModel, a node, or \"\" for an empty one");
		if (path.is_empty()) {
			model->set_name("Model");
		}
	}
	drop();
	root = model->get_instance_id();
	file = path.is_empty() || path.get_extension().to_lower() == "glb" ? path : path.get_basename() + String(".glb");
	return this;
}

// Before a change: as it is now.
void CommandGarage::step() {
	before.push_back(Object::cast_to<Node3D>(copy_of(top())));
	if (before.size() > 12) {
		forget(before.front());
		before.erase(before.begin());
	}
	dirty = true;
}

std::vector<CommandGarage::Part> CommandGarage::all() const {
	std::vector<Part> found;
	Node3D *model = top();
	ERR_FAIL_NULL_V_MSG(model, found, "open a model first");
	for (MeshInstance3D *mesh : meshes(model)) {
		// a plain node with one mesh under it is that part's pivot
		Node3D *up = mesh == model ? nullptr : Object::cast_to<Node3D>(mesh->get_parent());
		if (up == model || (up && (up->get_class() != "Node3D" || Dictionary(up->get_meta("extras", Dictionary())).has("socket")))) {
			up = nullptr;
		}
		for (int i = 0; up && i < up->get_child_count(); i++) {
			if (up->get_child(i) != mesh && Object::cast_to<MeshInstance3D>(up->get_child(i))) {
				up = nullptr;
			}
		}
		found.push_back({ up ? up : mesh, mesh });
	}
	return found;
}

String CommandGarage::role(const String &name) const {
	const Array all = roles.keys();
	for (int i = 0; i < all.size(); i++) {
		for (const String &word : String(roles[all[i]]).to_lower().split(" ", false)) {
			if (name.to_lower().contains(word)) {
				return all[i];
			}
		}
	}
	return "";
}

Transform3D CommandGarage::over(const Node *node) const { return between(node, top()); }

AABB CommandGarage::box(const std::vector<Part> &some) const {
	AABB all;
	for (size_t i = 0; i < some.size(); i++) {
		const AABB one = over(some[i].mesh).xform(some[i].mesh->get_mesh()->get_aabb());
		all = i ? all.merge(one) : one;
	}
	return all;
}

static bool says(const String &text, const String &word) {
	return text.contains(word) || (word.ends_with("s") && word.length() > 2 && text.contains(word.left(-1)));
}

std::vector<CommandGarage::Part> CommandGarage::find(const String &words, bool needed) const {
	const std::vector<Part> parts = all();
	if (words.is_empty() || words == "all") {
		return parts;
	}
	std::vector<Part> found;
	const auto add = [&](const Part &part) {
		for (const Part &one : found) {
			if (one.mesh == part.mesh) {
				return;
			}
		}
		found.push_back(part);
	};
	const AABB whole = box(parts);
	const struct {
		const char *word;
		Vector3 way;
	} sides[] = { { "left", Vector3(-1, 0, 0) }, { "right", Vector3(1, 0, 0) }, { "front", Vector3(0, 0, -1) }, { "back", Vector3(0, 0, 1) }, { "top", Vector3(0, 1, 0) }, { "bottom", Vector3(0, -1, 0) } };
	for (const String &one : words.to_lower().split(",", false)) {
		const String wanted = one.strip_edges();
		const size_t had = found.size();
		for (const Part &part : parts) {
			if (String(part.node->get_name()).to_lower() == wanted) {
				add(part);
			}
		}
		// by its name; else a side is where it is
		for (int pass = 0; pass < 2 && found.size() == had; pass++) {
			for (const Part &part : parts) {
				const String name = String(part.node->get_name()).to_lower();
				const String text = name + String(" ") + role(name);
				bool good = true;
				for (const String &word : wanted.replace("_", " ").split(" ", false)) {
					bool fits = says(text, word);
					for (const auto &side : sides) {
						if (pass > 0 && word == side.word) {
							fits = (box({ part }).get_center() - whole.get_center()).dot(side.way) > 0.02 * whole.get_longest_axis_size();
						}
					}
					good = good && fits;
				}
				if (good) {
					add(part);
				}
			}
		}
		if (needed && found.size() == had) {
			String names;
			for (size_t i = 0; i < MIN(parts.size(), size_t(40)); i++) {
				names += (i ? ", " : "") + String(parts[i].node->get_name());
			}
			ERR_PRINT("no part \"" + wanted + "\": there are " + names);
		}
	}
	return found;
}

// What is under another of them goes with that one.
static void only_tops(auto &parts) {
	const auto all = parts;
	parts.erase(std::remove_if(parts.begin(), parts.end(), [&](const auto &part) {
		for (const auto &one : all) {
			if (one.node != part.node && one.node->is_ancestor_of(part.node)) {
				return true;
			}
		}
		return false;
	}), parts.end());
}

std::vector<Chosen> CommandGarage::choose(const Variant &what) const {
	std::vector<Chosen> chosen;
	if (what.get_type() == Variant::AABB) {
		const AABB in = AABB(what).abs().grow(0.001);
		for (const Part &part : all()) {
			const Transform3D place = over(part.mesh);
			Chosen one{ part.mesh, {} };
			bool any = false;
			for (const Flat &flat : command_flats(part.mesh)) {
				std::vector<char> faces;
				for (size_t f = 0; f < flat.corners.size() / 3; f++) {
					faces.push_back(in.has_point(place.xform(flat.middle(f))));
					any = any || faces.back();
				}
				one.faces.push_back(faces);
			}
			if (any) {
				chosen.push_back(one);
			}
		}
		ERR_FAIL_COND_V_MSG(chosen.empty(), chosen, "no face of the model has its middle in that box");
	} else if (what.get_type() == Variant::VECTOR3) {
		double best = INFINITY;
		MeshInstance3D *found = nullptr;
		for (const Part &part : all()) {
			const Transform3D place = over(part.mesh);
			for (const Flat &flat : command_flats(part.mesh)) {
				for (size_t f = 0; f < flat.corners.size() / 3; f++) {
					const double far = place.xform(flat.middle(f)).distance_to(what);
					if (far < best) {
						best = far, found = part.mesh;
					}
				}
			}
		}
		if (found) {
			chosen.push_back({ found, {} });
		}
	} else {
		for (const Part &part : find(String(what))) {
			chosen.push_back({ part.mesh, {} });
		}
	}
	return chosen;
}

Array CommandGarage::parts(const String &words) const {
	Array rows;
	const std::vector<Part> everything = all();
	for (const Part &part : find(words, false)) {
		const auto round = [](const Vector3 &p) { return p.snapped(Vector3(0.001, 0.001, 0.001)); };
		Dictionary row;
		row["name"] = part.node->get_name();
		if (!role(part.node->get_name()).is_empty()) {
			row["role"] = role(part.node->get_name());
		}
		const Part *on = nullptr; // what it is on
		for (const Part &one : everything) {
			if (one.node != part.node && one.node->is_ancestor_of(part.node) && (!on || on->node->is_ancestor_of(one.node))) {
				on = &one;
			}
		}
		if (on) {
			row["on"] = on->node->get_name();
		}
		row["pivot"] = round(over(part.node).origin);
		const AABB where = box({ part });
		row["box"] = AABB(round(where.position), round(where.size));
		row["faces"] = part.mesh->get_mesh()->get_faces().size() / 3;
		rows.push_back(row);
	}
	return rows;
}

Dictionary CommandGarage::hit(const Vector3 &from, const Vector3 &to) const {
	Dictionary found;
	Node3D *model = top();
	ERR_FAIL_NULL_V_MSG(model, found, "open a model first");
	const Transform3D in = model->is_inside_tree() ? model->get_global_transform().affine_inverse() : Transform3D();
	const Vector3 start = in.xform(from), end = in.xform(to);
	double best = INFINITY;
	for (const Part &part : all()) {
		const Transform3D place = over(part.mesh), back = place.affine_inverse();
		const Ref<TriangleMesh> triangles = part.mesh->get_mesh()->generate_triangle_mesh();
		const Dictionary met = triangles.is_valid() ? triangles->intersect_segment(back.xform(start), back.xform(end)) : Dictionary();
		if (met.is_empty()) {
			continue;
		}
		const Vector3 local = met["position"], p = place.xform(local);
		if (p.distance_to(start) >= best) {
			continue;
		}
		best = p.distance_to(start);
		found["part"] = part.node->get_name();
		found["place"] = p;
		found["normal"] = place.basis.inverse().transposed().xform(met["normal"]).normalized();
		int face = met["face_index"];
		for (const Flat &flat : command_flats(part.mesh)) {
			if (face >= int(flat.corners.size() / 3)) {
				face -= flat.corners.size() / 3;
				continue;
			}
			const Ref<BaseMaterial3D> is = flat.material;
			Color seen = is.is_valid() ? is->get_albedo() : Color(1, 1, 1);
			const Ref<Texture2D> picture = is.is_valid() ? is->get_texture(BaseMaterial3D::TEXTURE_ALBEDO) : Ref<Texture2D>();
			Ref<Image> image = picture.is_valid() && flat.at[Mesh::ARRAY_TEX_UV] >= 0 ? picture->get_image() : Ref<Image>();
			if (image.is_valid() && !image->is_empty()) {
				if (image->is_compressed()) {
					image = image->duplicate();
					image->decompress();
				}
				const int *c = &flat.corners[face * 3];
				const Vector3 a = flat.point(c[0]), u = flat.point(c[1]) - a, w = flat.point(c[2]) - a, q = local - a, n = u.cross(w);
				const double y = q.cross(w).dot(n) / n.length_squared(), z = u.cross(q).dot(n) / n.length_squared();
				const Vector2 uv = flat.uv(c[0]) * (1 - y - z) + flat.uv(c[1]) * y + flat.uv(c[2]) * z;
				seen *= image->get_pixel(Math::posmod(int(Math::floor(uv.x * image->get_width())), image->get_width()), Math::posmod(int(Math::floor(uv.y * image->get_height())), image->get_height()));
			}
			found["color"] = seen;
			break;
		}
	}
	return found;
}

// --- painting ---

static void remember(Node *node, const String &what, const Variant &value) {
	Dictionary all = Dictionary(node->get_meta("extras", Dictionary())).duplicate(); // (what a .glb keeps)
	all[what] = value;
	node->set_meta("extras", all);
}

// On each part chosen whole, what was done to it: what is swapped for it gets the same.
void CommandGarage::note(const std::vector<Chosen> &chosen, const String &what, const Variant &value) {
	for (const Part &part : all()) {
		for (const Chosen &one : chosen) {
			if (one.mesh == part.mesh && one.faces.empty()) {
				remember(part.node, what, value);
			}
		}
	}
}

Ref<CommandGarage> CommandGarage::paint(const Variant &what, const Variant &color) {
	Coat with{ Coat::PAINT };
	const std::vector<Chosen> chosen = choose(what);
	if (chosen.empty() || !colour(color, with.to)) {
		return this;
	}
	step();
	coat(with, chosen);
	note(chosen, "paint", with.to.to_html(false));
	return this;
}

Ref<CommandGarage> CommandGarage::recolor(const Variant &from, const Variant &to, const Variant &what) {
	Coat with{ Coat::SWAP };
	const std::vector<Chosen> chosen = choose(what);
	if (chosen.empty() || !colour(from, with.from) || !colour(to, with.to)) {
		return this;
	}
	step();
	coat(with, chosen);
	if (String(what).is_empty()) {
		Array all = Array(Dictionary(top()->get_meta("extras", Dictionary())).get("recolor", Array())).duplicate();
		all.push_back(Array::make(with.from.to_html(false), with.to.to_html(false)));
		remember(top(), "recolor", all);
	}
	return this;
}

Ref<CommandGarage> CommandGarage::team(const Variant &what) { return paint(what, Color(1, 0, 1)); }

void CommandGarage::shine(std::vector<Chosen> chosen, double roughness, double metal, double glow) {
	for (Chosen &one : chosen) {
		for (int s = 0; s < one.mesh->get_mesh()->get_surface_count(); s++) {
			if (!one.any(s)) {
				continue;
			}
			if (!one.all(s)) {
				apart(one, s);
				continue; // and then that
			}
			const Ref<BaseMaterial3D> is = own(one.mesh, s);
			if (roughness >= 0 || metal >= 0) {
				is->set_texture(BaseMaterial3D::TEXTURE_ORM, Ref<Texture2D>());
			}
			if (roughness >= 0) {
				is->set_texture(BaseMaterial3D::TEXTURE_ROUGHNESS, Ref<Texture2D>());
				is->set_roughness(roughness);
			}
			if (metal >= 0) {
				is->set_texture(BaseMaterial3D::TEXTURE_METALLIC, Ref<Texture2D>());
				is->set_metallic(metal);
			}
			if (glow >= 0) {
				const Ref<Texture2D> picture = is->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
				is->set_feature(BaseMaterial3D::FEATURE_EMISSION, glow > 0);
				is->set_emission(is->get_albedo());
				is->set_emission_operator(BaseMaterial3D::EMISSION_OP_MULTIPLY);
				is->set_texture(BaseMaterial3D::TEXTURE_EMISSION, picture);
				is->set_emission_energy_multiplier(glow);
			}
		}
	}
}

Ref<CommandGarage> CommandGarage::finish(const Variant &what, double roughness, double metal, double glow) {
	const std::vector<Chosen> chosen = choose(what);
	if (chosen.empty()) {
		return this;
	}
	step();
	shine(chosen, roughness, metal, glow);
	note(chosen, "finish", Array::make(roughness, metal, glow));
	return this;
}

Ref<CommandGarage> CommandGarage::wear(const Variant &what, double much) {
	const std::vector<Chosen> chosen = choose(what);
	if (!chosen.empty()) {
		step();
		Coat with{ Coat::WEAR, Color(0.2, 0.15, 0.1) };
		with.much = Math::clamp(much, 0.0, 1.0);
		with.box = box(all());
		coat(with, chosen);
	}
	return this;
}

Ref<CommandGarage> CommandGarage::brush(const Vector3 &place, double radius, const Variant &color) {
	Coat with{ Coat::BRUSH };
	with.place = place;
	with.radius = radius;
	std::vector<Chosen> chosen;
	for (const Part &part : all()) {
		if (box({ part }).grow(radius).has_point(place)) {
			chosen.push_back({ part.mesh, {} });
		}
	}
	ERR_FAIL_COND_V_MSG(chosen.empty(), this, "nothing of the model is so near to that place");
	if (colour(color, with.to)) {
		step();
		coat(with, chosen);
	}
	return this;
}

// What a part that was swapped had on.
void CommandGarage::repaint(const Part &part) {
	Coat with{ Coat::SWAP };
	const Array all = Dictionary(top()->get_meta("extras", Dictionary())).get("recolor", Array());
	for (int i = 0; i < all.size(); i++) {
		const Array one = all[i];
		if (colour(one[0], with.from) && colour(one[1], with.to)) {
			coat(with, { { part.mesh, {} } });
		}
	}
	const Dictionary had = part.node->get_meta("extras", Dictionary());
	with.kind = Coat::PAINT;
	if (had.has("paint") && colour(had["paint"], with.to)) {
		coat(with, { { part.mesh, {} } });
	}
	if (const Array one = had.get("finish", Array()); one.size() == 3) {
		shine({ { part.mesh, {} } }, one[0], one[1], one[2]);
	}
}

// --- parts ---

String CommandGarage::free_name(const String &wanted) const {
	const String plain = wanted.validate_node_name();
	String name = plain;
	for (int i = 2; top()->find_child(name, true, false) != nullptr || top()->get_name() == StringName(name); i++) {
		name = plain + String("_") + itos(i);
	}
	return name;
}

Node3D *CommandGarage::spot(const String &words) const {
	if (words.is_empty()) {
		return top();
	}
	if (Node3D *named = Object::cast_to<Node3D>(top()->find_child(words, true, false))) {
		return named;
	}
	const std::vector<Part> found = find(words);
	return found.empty() ? nullptr : found[0].node;
}

// A model, or a part of one, to put on: for the one who asked to keep.
Node3D *CommandGarage::thing(const Variant &what) const {
	if (Node3D *node = Object::cast_to<Node3D>(what)) {
		return Object::cast_to<Node3D>(copy_of(node));
	}
	if (const Ref<Mesh> mesh = what; mesh.is_valid()) {
		MeshInstance3D *made = memnew(MeshInstance3D);
		made->set_mesh(mesh);
		return made;
	}
	if (const Ref<CommandModel> model = what; model.is_valid()) {
		return thing(model->mesh());
	}
	String path = what, part;
	const int colon = path.find(":", path.find("://") + 3);
	if (path.contains(".") && colon > 0) {
		part = path.substr(colon + 1);
		path = path.left(colon);
	}
	if (!path.contains(".")) {
		const PackedStringArray names = kept(path);
		ERR_FAIL_COND_V_MSG(names.is_empty(), nullptr, "no part \"" + path + "\" is kept: there are " + String(", ").join(kept("")) + ". Or give a model's file, or file:part");
		path = String(KEPT).path_join((names.has(path) ? path : names[0]) + String(".glb"));
	}
	if (part.is_empty()) {
		Node3D *model = load_model(path);
		ERR_FAIL_NULL_V_MSG(model, nullptr, "no model " + path);
		return model;
	}
	Ref<CommandGarage> other;
	other.instantiate();
	other->roles = roles;
	other->open(path);
	const std::vector<Part> found = other->top() ? other->find(part) : std::vector<Part>();
	if (found.empty()) {
		return nullptr;
	}
	Node3D *made = Object::cast_to<Node3D>(copy_of(found[0].node));
	made->set_transform(Transform3D(other->over(found[0].node).basis, Vector3()));
	return made;
}

Ref<CommandGarage> CommandGarage::put(const String &name, const Variant &what, const String &on, const Variant &at) {
	ERR_FAIL_NULL_V_MSG(top(), this, "open a model first (\"\": an empty one)");
	Node3D *under = spot(on);
	Node3D *made = under == nullptr ? nullptr : what.get_type() == Variant::NIL ? memnew(Node3D) : thing(what);
	if (made == nullptr) {
		return this;
	}
	step();
	const Transform3D place = at.get_type() == Variant::VECTOR3 ? Transform3D(Basis(), at) : at.get_type() == Variant::TRANSFORM3D ? Transform3D(at) : Transform3D();
	const Transform3D back(over(under).basis.inverse(), Vector3());
	made->set_transform(back * place * made->get_transform());
	// a file's outermost node, with only one mesh in it, adds nothing
	if (made->get_child_count() == 1 && made->get_class() == "Node3D" && Object::cast_to<Node3D>(made->get_child(0)) && made->get_child(0)->get_child_count() == 0) {
		Node3D *inner = Object::cast_to<Node3D>(made->get_child(0));
		inner->set_transform(made->get_transform() * inner->get_transform());
		inner->set_owner(nullptr);
		made->remove_child(inner);
		forget(made);
		made = inner;
	}
	if (what.get_type() == Variant::NIL) {
		Dictionary extras;
		extras["socket"] = true;
		made->set_meta("extras", extras);
	}
	made->set_name(free_name(name));
	under->add_child(made);
	belong(made, top());
	return this;
}

// A mesh's node goes, and a plain one is in its place, so that what moves or aims by it still does.
static void empty(MeshInstance3D *mesh) {
	Node3D *plain = memnew(Node3D);
	const String name = mesh->get_name();
	plain->set_transform(mesh->get_transform());
	for (const StringName &one : mesh->get_meta_list()) {
		plain->set_meta(one, mesh->get_meta(one));
	}
	mesh->replace_by(plain, true);
	plain->set_name(name);
	throw_away(mesh);
}

Ref<CommandGarage> CommandGarage::take_off(const String &what) {
	std::vector<Part> found = find(what);
	if (found.empty()) {
		return this;
	}
	step();
	only_tops(found);
	for (const Part &part : found) {
		for (MeshInstance3D *mesh : meshes(part.node)) {
			if (mesh != top()) {
				empty(mesh);
			}
		}
	}
	return this;
}

Ref<CommandGarage> CommandGarage::swap(const String &what, const Variant &with) {
	const std::vector<Part> found = find(what);
	Node3D *other = found.empty() ? nullptr : thing(with);
	if (other == nullptr) {
		return this;
	}
	Flats made;
	AABB theirs;
	for (MeshInstance3D *mesh : meshes(other)) {
		Transform3D place = between(mesh, other);
		place = Transform3D(other->get_transform().basis, Vector3()) * (mesh == other ? Transform3D() : place);
		const AABB one = place.xform(mesh->get_mesh()->get_aabb());
		theirs = made.empty() ? one : theirs.merge(one);
		for (Flat &flat : command_flats(mesh)) {
			flat.move(place);
			made.push_back(flat);
		}
	}
	forget(other);
	ERR_FAIL_COND_V_MSG(made.empty(), this, "that has nothing to see");
	step();
	for (const Part &part : found) {
		// as big as what was there, and in the same place
		const Transform3D way(over(part.mesh).basis, Vector3());
		const AABB ours = way.xform(part.mesh->get_mesh()->get_aabb());
		const double times = ours.size.length() / MAX(theirs.size.length(), 1e-6);
		const Transform3D fit = way.affine_inverse() * Transform3D(Basis().scaled(Vector3(times, times, times)), ours.get_center() - theirs.get_center() * times);
		Flats flats = made;
		for (Flat &flat : flats) {
			flat.move(fit);
		}
		command_wear_mesh(part.mesh, command_mesh(flats));
		repaint(part);
	}
	return this;
}

Ref<CommandGarage> CommandGarage::resize(const String &what, double times) {
	ERR_FAIL_COND_V_MSG(times <= 0, this, "a size is over 0: 1.2 is a fifth bigger");
	std::vector<Part> found = find(what);
	if (found.empty()) {
		return this;
	}
	step();
	only_tops(found);
	for (const Part &part : found) {
		const Vector3 middle = over(part.node).origin;
		for (MeshInstance3D *mesh : meshes(part.node)) {
			const Transform3D place = over(mesh);
			const Transform3D by = place.affine_inverse() * Transform3D(Basis().scaled(Vector3(times, times, times)), middle - middle * times) * place;
			Flats flats = command_flats(mesh);
			for (Flat &flat : flats) {
				flat.move(by);
			}
			command_wear_mesh(mesh, command_mesh(flats));
		}
	}
	return this;
}

static String other_side(const String &name) {
	const char *pairs[][2] = { { "left", "right" }, { "Left", "Right" }, { "_l", "_r" }, { "_L", "_R" }, { ".L", ".R" } };
	for (const auto &pair : pairs) {
		for (int i = 0; i < 2; i++) {
			const String from = pair[i], to = pair[1 - i];
			if (from.length() > 2 ? name.contains(from) : name.ends_with(from)) {
				return from.length() > 2 ? name.replace(from, to) : name.left(-2) + to;
			}
		}
	}
	return name;
}

Ref<CommandGarage> CommandGarage::mirror(const String &what, const Vector3 &axis) {
	std::vector<Part> found = find(what);
	if (found.empty()) {
		return this;
	}
	step();
	only_tops(found);
	const Vector3 n = axis.normalized();
	const Transform3D over_it(Basis(Vector3(1, 0, 0) - n * (2 * n.x), Vector3(0, 1, 0) - n * (2 * n.y), Vector3(0, 0, 1) - n * (2 * n.z)), Vector3());
	for (const Part &part : found) {
		Node3D *made = Object::cast_to<Node3D>(copy_of(part.node));
		each(made, [&](Node *node) {
			if (Node3D *one = Object::cast_to<Node3D>(node)) {
				one->set_transform(over_it * one->get_transform() * over_it);
				const String name = one->get_name(), twin = other_side(name);
				if (twin != name) {
					one->set_name(twin);
				}
			}
		});
		for (MeshInstance3D *mesh : meshes(made)) {
			Flats flats = command_flats(mesh);
			for (Flat &flat : flats) {
				flat.move(over_it);
			}
			command_wear_mesh(mesh, command_mesh(flats));
		}
		made->set_transform(over(part.node->get_parent()).affine_inverse() * over_it * over(part.node) * over_it);
		const String name = part.node->get_name(), twin = other_side(name);
		Node *old = twin != name ? top()->find_child(twin, true, false) : nullptr;
		if (old && old != part.node && !old->is_ancestor_of(part.node)) {
			throw_away(old);
		}
		made->set_name(free_name(twin));
		part.node->get_parent()->add_child(made);
		belong(made, top());
	}
	return this;
}

Ref<CommandGarage> CommandGarage::split(const String &what, const Variant &by, const String &name) {
	const std::vector<Part> found = find(what);
	if (found.empty()) {
		return this;
	}
	const Part part = found[0];
	ERR_FAIL_COND_V_MSG(part.mesh->get_skin().is_valid(), this, "what moves with bones cannot be cut");
	const Transform3D place = over(part.mesh);
	Flats all = command_flats(part.mesh);
	std::vector<std::vector<int>> of;
	const bool cut = by.get_type() == Variant::PLANE;
	const Plane plane = cut ? place.affine_inverse().xform(Plane(by).normalized()) : Plane();
	if (by.get_type() == Variant::NIL) {
		of = pieces(all);
	} else {
		ERR_FAIL_COND_V_MSG(!cut && by.get_type() != Variant::AABB, this, "split by a Plane, by an AABB (the faces in it), or by nothing: its separate pieces");
		for (Flat &flat : all) {
			if (cut) {
				flat.slice(plane);
			}
			std::vector<int> faces;
			for (size_t f = 0; f < flat.corners.size() / 3; f++) {
				faces.push_back(cut ? plane.distance_to(flat.middle(f)) > 0 : AABB(by).abs().has_point(place.xform(flat.middle(f))));
			}
			of.push_back(faces);
		}
	}
	std::set<int> groups;
	for (const std::vector<int> &faces : of) {
		groups.insert(faces.begin(), faces.end());
	}
	ERR_FAIL_COND_V_MSG(groups.size() < 2, this, by.get_type() == Variant::NIL ? "it is all one piece: split it by a Plane or an AABB" : "that does not go through it");
	step();
	const String called = name.is_empty() ? String(part.node->get_name()) : name;
	for (const int group : groups) {
		Flats some;
		for (size_t s = 0; s < all.size(); s++) {
			std::vector<char> in;
			for (const int one : of[s]) {
				in.push_back(one == group);
			}
			some.push_back(all[s].some(in));
		}
		if (cut) {
			close(some, group ? plane : -plane);
		}
		if (group == 0) {
			command_wear_mesh(part.mesh, command_mesh(some));
			continue;
		}
		Ref<ArrayMesh> mesh = command_mesh(some);
		const Vector3 middle = mesh->get_aabb().get_center();
		for (Flat &flat : some) {
			flat.move(Transform3D(Basis(), -middle));
		}
		MeshInstance3D *piece = memnew(MeshInstance3D);
		piece->set_mesh(command_mesh(some));
		piece->set_transform(Transform3D(Basis(), middle));
		piece->set_name(free_name(called));
		part.mesh->add_child(piece);
		piece->set_owner(top());
	}
	return this;
}

Ref<CommandGarage> CommandGarage::rename(const String &what, const String &name) {
	const std::vector<Part> found = find(what);
	if (!found.empty()) {
		step();
		for (const Part &part : found) {
			part.node->set_name(free_name(name));
		}
	}
	return this;
}

Ref<CommandGarage> CommandGarage::pivot(const String &what, const Vector3 &where) {
	const std::vector<Part> found = find(what);
	if (found.empty() || found[0].node == top()) {
		return this;
	}
	step();
	const Part part = found[0];
	const Transform3D was = over(part.node), now(was.basis, where), by = now.affine_inverse() * was;
	part.node->set_transform(over(part.node->get_parent()).affine_inverse() * now);
	for (int i = 0; i < part.node->get_child_count(); i++) {
		if (Node3D *one = Object::cast_to<Node3D>(part.node->get_child(i))) {
			one->set_transform(by * one->get_transform());
		}
	}
	if (part.mesh == part.node) {
		Flats flats = command_flats(part.mesh);
		for (Flat &flat : flats) {
			flat.move(by);
		}
		command_wear_mesh(part.mesh, command_mesh(flats));
	}
	return this;
}

static Dictionary kept_list() {
	const String path = String(KEPT).path_join("parts.json");
	return FileAccess::file_exists(path) ? Dictionary(JSON::parse_string(FileAccess::get_file_as_string(path))) : Dictionary();
}

Ref<CommandGarage> CommandGarage::keep(const String &what, const String &name, const String &words) {
	const std::vector<Part> found = find(what);
	if (found.empty()) {
		return this;
	}
	const String called = (name.is_empty() ? String(found[0].node->get_name()) : name).validate_filename();
	Node3D *made = Object::cast_to<Node3D>(copy_of(found[0].node));
	Node3D *holder = memnew(Node3D);
	holder->set_name(called);
	made->set_transform(Transform3D(over(found[0].node).basis, Vector3()));
	holder->add_child(made);
	const bool good = write_model(holder, String(KEPT).path_join(called + String(".glb")));
	forget(holder);
	if (good) {
		Dictionary list = kept_list();
		list[called] = (String(found[0].node->get_name()) + " " + role(found[0].node->get_name()) + " " + words).strip_edges();
		const Ref<FileAccess> to = FileAccess::open(String(KEPT).path_join("parts.json"), FileAccess::WRITE);
		if (to.is_valid()) {
			to->store_string(JSON::stringify(list, "\t") + "\n");
		}
	}
	return this;
}

PackedStringArray CommandGarage::kept(const String &words) const {
	PackedStringArray found;
	const Dictionary list = kept_list();
	const Array names = list.keys();
	for (int i = 0; i < names.size(); i++) {
		const String text = (String(names[i]) + " " + String(list[names[i]])).to_lower().replace("_", " ");
		bool good = true;
		for (const String &word : words.to_lower().replace("_", " ").split(" ", false)) {
			good = good && says(text, word);
		}
		if (good) {
			found.push_back(names[i]);
		}
	}
	return found;
}

// --- versions: beside the file, in .versions/NAME, 1.glb and on; `now` says which of them the file is ---

String CommandGarage::folder() const { return file.get_base_dir().path_join(".versions").path_join(file.get_file().get_basename()); }

int CommandGarage::now(int set) const {
	const String path = folder().path_join("now");
	if (set >= 0) {
		DirAccess::make_dir_recursive_absolute(folder());
		const Ref<FileAccess> to = FileAccess::open(path, FileAccess::WRITE);
		if (to.is_valid()) {
			to->store_string(itos(set));
		}
		return set;
	}
	int at = FileAccess::file_exists(path) ? FileAccess::get_file_as_string(path).to_int() : 0;
	// the file as it is may be one that something else made since
	if (FileAccess::file_exists(file) && (at == 0 || FileAccess::get_md5(file) != FileAccess::get_md5(folder().path_join(itos(at) + ".glb")))) {
		now(++at);
		DirAccess::copy_absolute(file, folder().path_join(itos(at) + ".glb"));
	}
	return at;
}

// What of it is in the running game becomes as the file is.
void CommandGarage::into_game() {
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (tree == nullptr || tree->get_root() == nullptr) {
		return;
	}
	std::vector<Node *> here;
	each(tree->get_root(), [&](Node *node) {
		if (node->get_scene_file_path() == file) {
			here.push_back(node);
		}
	});
	const bool cached = ResourceLoader::get_singleton()->has_cached(file);
	Node3D *fresh = here.empty() && !cached ? nullptr : load_model(file);
	if (fresh == nullptr) {
		return;
	}
	for (Node *node : here) {
		match(node, fresh, node);
	}
	if (cached) { // and those still to be made
		const Ref<PackedScene> scene = ResourceLoader::get_singleton()->load(file);
		if (scene.is_valid()) {
			scene->pack(fresh);
		}
	}
	forget(fresh);
}

bool CommandGarage::save(const String &to) {
	ERR_FAIL_NULL_V_MSG(top(), false, "open a model first");
	if (!to.is_empty()) {
		file = to;
	}
	ERR_FAIL_COND_V_MSG(file.get_extension().to_lower() != "glb", false, "say where: save(\"res://models/NAME.glb\")");
	const int next = now() + 1;
	const String path = folder().path_join(itos(next) + ".glb");
	if (!write_model(top(), path)) {
		return false;
	}
	for (int i = next + 1; FileAccess::file_exists(folder().path_join(itos(i) + ".glb")); i++) {
		DirAccess::remove_absolute(folder().path_join(itos(i) + ".glb"));
	}
	DirAccess::copy_absolute(path, file);
	now(next);
	for (Node3D *one : before) {
		forget(one);
	}
	before.clear();
	dirty = false;
	into_game();
	return true;
}

// The file becomes another of its versions, so many on.
bool CommandGarage::turn_to(int by) {
	const int to = file.is_empty() ? 0 : now() + by;
	const String path = folder().path_join(itos(to) + ".glb");
	if (to < 1 || !FileAccess::file_exists(path)) {
		return false;
	}
	DirAccess::copy_absolute(path, file);
	now(to);
	Node3D *was = load_model(file);
	ERR_FAIL_NULL_V(was, false);
	match(top(), was, top());
	forget(was);
	into_game();
	return true;
}

bool CommandGarage::undo() {
	ERR_FAIL_NULL_V_MSG(top(), false, "open a model first");
	if (before.empty()) {
		return turn_to(-1);
	}
	match(top(), before.back(), top());
	forget(before.back());
	before.pop_back();
	dirty = !before.empty();
	return true;
}

bool CommandGarage::redo() {
	ERR_FAIL_NULL_V_MSG(top(), false, "open a model first");
	return !dirty && turn_to(1);
}

void CommandGarage::_bind_methods() {
	ClassDB::bind_method(D_METHOD("open", "model"), &CommandGarage::open);
	ClassDB::bind_method(D_METHOD("model"), &CommandGarage::model);
	ClassDB::bind_method(D_METHOD("parts", "words"), &CommandGarage::parts, DEFVAL(""));
	ClassDB::bind_method(D_METHOD("hit", "from", "to"), &CommandGarage::hit);
	ClassDB::bind_method(D_METHOD("paint", "what", "color"), &CommandGarage::paint);
	ClassDB::bind_method(D_METHOD("recolor", "from", "to", "what"), &CommandGarage::recolor, DEFVAL(""));
	ClassDB::bind_method(D_METHOD("team", "what"), &CommandGarage::team);
	ClassDB::bind_method(D_METHOD("finish", "what", "roughness", "metal", "glow"), &CommandGarage::finish, DEFVAL(-1.0), DEFVAL(-1.0), DEFVAL(-1.0));
	ClassDB::bind_method(D_METHOD("wear", "what", "much"), &CommandGarage::wear, DEFVAL(0.5));
	ClassDB::bind_method(D_METHOD("brush", "place", "radius", "color"), &CommandGarage::brush);
	ClassDB::bind_method(D_METHOD("put", "name", "thing", "on", "at"), &CommandGarage::put, DEFVAL(""), DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("take_off", "what"), &CommandGarage::take_off);
	ClassDB::bind_method(D_METHOD("swap", "what", "thing"), &CommandGarage::swap);
	ClassDB::bind_method(D_METHOD("resize", "what", "times"), &CommandGarage::resize);
	ClassDB::bind_method(D_METHOD("mirror", "what", "axis"), &CommandGarage::mirror, DEFVAL(Vector3(1, 0, 0)));
	ClassDB::bind_method(D_METHOD("split", "what", "by", "name"), &CommandGarage::split, DEFVAL(Variant()), DEFVAL(""));
	ClassDB::bind_method(D_METHOD("rename", "what", "name"), &CommandGarage::rename);
	ClassDB::bind_method(D_METHOD("pivot", "what", "place"), &CommandGarage::pivot);
	ClassDB::bind_method(D_METHOD("keep", "what", "name", "words"), &CommandGarage::keep, DEFVAL(""), DEFVAL(""));
	ClassDB::bind_method(D_METHOD("kept", "words"), &CommandGarage::kept, DEFVAL(""));
	ClassDB::bind_method(D_METHOD("set_roles", "roles"), &CommandGarage::set_roles);
	ClassDB::bind_method(D_METHOD("get_roles"), &CommandGarage::get_roles);
	ClassDB::bind_method(D_METHOD("save", "file"), &CommandGarage::save, DEFVAL(""));
	ClassDB::bind_method(D_METHOD("undo"), &CommandGarage::undo);
	ClassDB::bind_method(D_METHOD("redo"), &CommandGarage::redo);
	ClassDB::bind_method(D_METHOD("is_changed"), &CommandGarage::is_changed);
}
