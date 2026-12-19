#pragma once
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <vector>

// One surface of a mesh, every corner's numbers in a row, so that all of them are cut, moved and kept together.
struct Flat {
	int at[godot::Mesh::ARRAY_MAX]; // where in a row each kind is; -1: it has none
	int many[godot::Mesh::ARRAY_MAX];
	int wide = 0;
	std::vector<float> rows;
	std::vector<int> corners;
	godot::Ref<godot::Material> material;

	int points() const { return wide ? rows.size() / wide : 0; }
	godot::Vector3 point(int i) const { return godot::Vector3(rows[i * wide], rows[i * wide + 1], rows[i * wide + 2]); }
	godot::Vector3 middle(int face) const { return (point(corners[face * 3]) + point(corners[face * 3 + 1]) + point(corners[face * 3 + 2])) / 3; }
	godot::Vector2 uv(int i) const { return godot::Vector2(rows[i * wide + at[godot::Mesh::ARRAY_TEX_UV]], rows[i * wide + at[godot::Mesh::ARRAY_TEX_UV] + 1]); }
	Flat some(const std::vector<char> &faces) const;
	void move(const godot::Transform3D &by);
	void slice(const godot::Plane &plane);
};
using Flats = std::vector<Flat>;

// Some faces of one mesh of the model: of each surface, which.
struct Chosen {
	godot::MeshInstance3D *mesh;
	std::vector<std::vector<char>> faces; // none: all of them
	bool has(int surface, int face) const { return faces.empty() || faces[surface][face]; }
	bool any(int surface) const { return faces.empty() || std::count(faces[surface].begin(), faces[surface].end(), 1) > 0; }
	bool all(int surface) const { return faces.empty() || std::count(faces[surface].begin(), faces[surface].end(), 0) == 0; }
};

struct Coat {
	enum Kind { PAINT, SWAP, BRUSH, WEAR } kind;
	godot::Color to, from;
	godot::Vector3 place;
	double radius = 0, much = 0;
	godot::AABB box;
};

class CommandGarage : public godot::RefCounted {
	GDCLASS(CommandGarage, godot::RefCounted);

	godot::ObjectID root;
	godot::String file;
	godot::Dictionary roles;
	std::vector<godot::Node3D *> before; // as it was, the last change last
	bool dirty = false;

	struct Part {
		godot::Node3D *node; // its pivot
		godot::MeshInstance3D *mesh;
	};
	using Self = godot::Ref<CommandGarage>;
	godot::Node3D *top() const;
	void drop();
	void step();
	std::vector<Part> all() const;
	std::vector<Part> find(const godot::String &words, bool needed = true) const;
	std::vector<Chosen> choose(const godot::Variant &what) const;
	godot::String role(const godot::String &name) const;
	godot::Transform3D over(const godot::Node *node) const; // from the node to the model
	godot::AABB box(const std::vector<Part> &) const;
	godot::String free_name(const godot::String &) const;
	godot::Node3D *thing(const godot::Variant &) const;
	godot::Node3D *spot(const godot::String &) const;
	void coat(const Coat &, std::vector<Chosen>, bool again = true);
	godot::Ref<godot::BaseMaterial3D> own(godot::MeshInstance3D *, int surface);
	void apart(Chosen &, int surface);
	void shine(std::vector<Chosen>, double roughness, double metal, double glow);
	void note(const std::vector<Chosen> &, const godot::String &, const godot::Variant &);
	void repaint(const Part &);
	godot::String folder() const;
	int now(int set = -1) const;
	bool turn_to(int by);
	void into_game();

protected:
	static void _bind_methods();

public:
	CommandGarage();
	~CommandGarage();
	Self open(const godot::Variant &what);
	godot::Node3D *model() const { return top(); }
	godot::Array parts(const godot::String &words) const;
	godot::Dictionary hit(const godot::Vector3 &from, const godot::Vector3 &to) const;
	Self paint(const godot::Variant &what, const godot::Variant &color);
	Self recolor(const godot::Variant &from, const godot::Variant &to, const godot::Variant &what);
	Self team(const godot::Variant &what);
	Self finish(const godot::Variant &what, double roughness, double metal, double glow);
	Self wear(const godot::Variant &what, double much);
	Self brush(const godot::Vector3 &place, double radius, const godot::Variant &color);
	Self put(const godot::String &name, const godot::Variant &what, const godot::String &on, const godot::Variant &at);
	Self take_off(const godot::String &what);
	Self swap(const godot::String &what, const godot::Variant &with);
	Self resize(const godot::String &what, double times);
	Self mirror(const godot::String &what, const godot::Vector3 &axis);
	Self split(const godot::String &what, const godot::Variant &by, const godot::String &name);
	Self rename(const godot::String &what, const godot::String &name);
	Self pivot(const godot::String &what, const godot::Vector3 &place);
	Self keep(const godot::String &what, const godot::String &name, const godot::String &words);
	godot::PackedStringArray kept(const godot::String &words) const;
	void set_roles(const godot::Dictionary &to) { roles = to; }
	godot::Dictionary get_roles() const { return roles; }
	bool save(const godot::String &file);
	bool undo();
	bool redo();
	bool is_changed() const { return dirty; }
};

Flats command_flats(godot::MeshInstance3D *mesh);
godot::Ref<godot::ArrayMesh> command_mesh(const Flats &all);
void command_wear_mesh(godot::MeshInstance3D *on, const godot::Ref<godot::ArrayMesh> &mesh);
