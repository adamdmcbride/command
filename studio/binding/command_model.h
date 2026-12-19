#pragma once
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <vector>

struct Model;

class CommandModel : public godot::RefCounted {
	GDCLASS(CommandModel, godot::RefCounted);

	Model *model;
	godot::Array paints;
	void shape(uint32_t kind, double a, double b, double c, double d);
	void change(uint32_t kind, const godot::Vector3 &p, double w = 0);
	void join(uint32_t how);
	void made();
	godot::Ref<godot::ArrayMesh> built(size_t count);

protected:
	static void _bind_methods();

public:
	CommandModel();
	~CommandModel();
	void box(const godot::Vector3 &size);
	void ball(double radius, int sides);
	void cylinder(double radius, double height, int sides);
	void cone(double low, double high, double height, int sides);
	void ring(double radius, double thickness, int sides);
	void sheet(const godot::Vector2 &size, int across, int along);
	void prism(const godot::PackedVector2Array &outline, double height);
	void lathe(const godot::PackedVector2Array &outline, int sides);
	void pipe(const godot::PackedVector4Array &path, int sides);
	bool take(const godot::Ref<godot::Mesh> &mesh);
	bool tidy(int faces);
	static godot::Ref<godot::ArrayMesh> bake(const godot::Ref<godot::Mesh> &detailed, const godot::Ref<godot::Mesh> &simple);
	void move(const godot::Vector3 &by);
	void turn(const godot::Vector3 &axis, double degrees);
	void scale(const godot::Vector3 &by);
	void mirror(const godot::Vector3 &axis);
	void repeat(int count, const godot::Vector3 &step, const godot::Vector3 &axis, double degrees);
	void bevel(double width, int steps);
	void smooth(int times);
	void bumps(double far, double size, int seed);
	void taper(double top);
	void twist(double degrees);
	void pull(const godot::Vector3 &way, double far, double size);
	int pick(const godot::AABB &box, const godot::Vector3 &way);
	void pick_all();
	void dye();
	void slice(const godot::Vector3 &way, double far);
	void cut();
	void add();
	void keep();
	void group();
	void blend(double radius, int count);
	void paint(const godot::Color &color, double roughness, double metal, double glow);
	void paint_with(const godot::Ref<godot::Material> &material);
	void set_sharp_angle(double degrees);
	godot::Ref<godot::ArrayMesh> mesh();

	// A part of it, broken: drawn where it was, with its middle by weight.
	struct Piece {
		godot::Ref<godot::ArrayMesh> mesh;
		godot::Vector3 middle, size;
		double volume;
	};
	std::vector<Piece> broken(int count, int seed);
};
