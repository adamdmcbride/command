// Cloth, rope and jelly: draws a soft thing of a CommandPhysics where its points are, and tells it where what holds it goes.
#pragma once
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>

#include <vector>

class CommandSoft : public godot::MeshInstance3D {
	GDCLASS(CommandSoft, godot::MeshInstance3D);

	enum Look { CLOTH, ROPE, CABLE, CHAIN, JELLY };
	// One surface of the mesh.
	struct Part {
		uint32_t first = 0, count = 0;
		godot::Array arrays;
		godot::PackedInt32Array corners;
		godot::Ref<godot::Material> material;
		godot::Dictionary made; // as the renderer has it
		godot::PackedByteArray bytes;
		uint32_t rest = 0, stride = 0; // where the normals are, and how far apart
	};
	// What a pin is held to: a node, or a character's chest.
	struct Held {
		uint32_t pin;
		uint64_t node;
		int64_t character;
	};
	struct Limb {
		godot::String from, to;
		double thick;
	};
	godot::Ref<godot::RefCounted> world;
	uint32_t id = UINT32_MAX;
	Look look = CLOTH;
	godot::Ref<godot::ArrayMesh> shape;
	std::vector<Part> parts;
	std::vector<uint32_t> twin; // the first drawn point at the same place, with the same normal: they are lit as one
	std::vector<godot::Vector3> points, drawn, normals, tangents;
	std::vector<Held> held;
	std::vector<Limb> limbs;
	uint64_t people = 0;
	int64_t wearer = -1;
	godot::Transform3D told; // the first thing that holds it, as the physics last knew it
	std::vector<uint8_t> gone; // the triangles, or parts of a rope, that are torn
	size_t torn = 0;
	double radius = 0, length = 0; // a rope's
	double stiff = 0.1, weight = 0.2, tear = 0;

	struct World *in() const;
	bool ready_for(const godot::Ref<godot::RefCounted> &world);
	bool where(const Held &, godot::Transform3D &out) const;
	uint32_t hold(const godot::Vector3 &at, double radius, uint64_t node, int64_t character);
	void tell();
	bool cloth(const godot::PackedVector3Array &points, const godot::PackedInt32Array &corners);
	bool sheet(const std::vector<godot::Vector3> &points, int wide, int high, const godot::Color &color);
	bool take_mesh(const godot::Ref<godot::Mesh> &mesh, godot::PackedVector3Array &all, godot::PackedInt32Array &corners);
	void add_part(const godot::PackedVector3Array &points, const godot::PackedVector2Array &uv, const godot::PackedInt32Array &corners, const godot::Ref<godot::Material> &material);
	void find_twins();
	void start(const godot::Color &color);
	void build();
	void draw();
	void draw_line();

protected:
	static void _bind_methods();

public:
	CommandSoft();
	~CommandSoft();
	void _physics_process(double delta) override;
	void _process(double delta) override;
	void make_cloth(const godot::Ref<godot::RefCounted> &world, const godot::Vector2 &size, const godot::String &hold, const godot::Color &color);
	void make_cape(const godot::Ref<godot::RefCounted> &world, godot::Node3D *people, int64_t character, double length, const godot::Color &color);
	void make_from(const godot::Ref<godot::RefCounted> &world, const godot::Ref<godot::Mesh> &mesh);
	void make_rope(const godot::Ref<godot::RefCounted> &world, const godot::Vector3 &from, const godot::Vector3 &to, int64_t a, int64_t b, double slack, double radius, const godot::String &look);
	void make_jelly(const godot::Ref<godot::RefCounted> &world, const godot::Ref<godot::Mesh> &mesh, double mass, double firm);
	void pin(const godot::Vector3 &at, double radius, const godot::Variant &to);
	void unpin();
	void cut(double part);
	void push(const godot::Vector3 &push, const godot::Vector3 &at, double radius);
	godot::PackedVector3Array get_points() const;
	void set_stiff(double to) { stiff = godot::CLAMP(to, 0.0, 1.0); }
	double get_stiff() const { return stiff; }
	void set_weight(double to) { weight = godot::MAX(to, 0.01); }
	double get_weight() const { return weight; }
	void set_tear(double to);
	double get_tear() const { return tear; }
};
