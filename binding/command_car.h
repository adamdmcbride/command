// A car: a box that stands on four springs, with tyres that grip so much and then slide. Wheels go where its body's shape says.
#pragma once
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>

class CommandCar : public godot::Node3D {
	GDCLASS(CommandCar, godot::Node3D);

	struct Wheel {
		godot::MeshInstance3D *node = nullptr;
		godot::Vector3 hub; // from the body's middle, on the level of its bottom
		double drop = 0, turned = 0;
		bool down = false;
	} wheels[4]; // front left, front right, back left, back right
	godot::Ref<godot::RefCounted> world;
	godot::Vector3 middle, half; // of the body's shape
	int64_t body = -1;
	double mass = 1000, radius = 0.35, long_ = 2.5;
	double gas = 0, wish = 0, brake = 0, steer = 0, hand = 0, slip = 0;
	double top_speed = 30, quick = 7, grip = 1;

	void *handle() const;
	bool read(godot::Transform3D &at, godot::Vector3 &velocity, godot::Vector3 &spin) const;

protected:
	static void _bind_methods();

public:
	CommandCar();
	~CommandCar();
	void _physics_process(double delta) override;
	void _process(double delta) override;
	void make(const godot::Ref<godot::RefCounted> &world, const godot::Ref<godot::Mesh> &mesh, const godot::Ref<godot::Mesh> &wheel, double mass);
	void drive(double gas, double steer, double brake, double handbrake);
	void upright();
	double get_speed() const;
	double get_slip() const { return slip; }
	int get_wheels_down() const;
	int64_t get_body() const { return body; }
	void set_top_speed(double to) { top_speed = godot::MAX(to, 1.0); }
	double get_top_speed() const { return top_speed; }
	void set_quick(double to) { quick = godot::MAX(to, 0.1); }
	double get_quick() const { return quick; }
	void set_grip(double to) { grip = godot::MAX(to, 0.01); }
	double get_grip() const { return grip; }
};
