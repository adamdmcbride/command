#pragma once
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/core/class_db.hpp>

class CommandCamera : public godot::Camera3D {
	GDCLASS(CommandCamera, godot::Camera3D);

	struct Pose {
		godot::Vector3 at;
		godot::Quaternion turn;
		double wide = 70;
	};
	enum Kind { NONE, BEHIND, EYES, TOP, SIDE };

	Kind kind = NONE;
	godot::ObjectID target;
	godot::Array also;
	godot::ObjectID walls;
	int64_t own = -1; // the target's body in walls
	double distance = 6, height = 1.5, wide = 70;
	double yaw = 0, pitch = -0.25; // radians
	double since_turned = 9, shaking = 0, clock = 0;
	double big = 0; // how far what it follows reaches
	bool seeing = false; // it has holes made in what hides whom it follows
	double near_by = 0; // how far away the walls let it be
	godot::Vector3 middle, last, going; // what it follows, smoothed; where that was; how fast it goes
	Pose pose; // before the shake
	Pose from;
	double blend = 0, blend_long = 1;
	bool fresh = true;

	godot::Array list; // shots
	int shot = -1;
	double shot_time = 0;

	Pose follow_pose(double dt);
	Pose shot_pose();
	double clear(const godot::Vector3 &a, const godot::Vector3 &way, double far);
	void ease_from_here(double seconds);

protected:
	static void _bind_methods();

public:
	CommandCamera();
	void _ready() override;
	void _exit_tree() override;
	void _process(double delta) override;
	void follow(godot::Node3D *target, const godot::String &kind, double distance, double seconds);
	void turn(const godot::Vector2 &degrees);
	void face(double yaw, double pitch);
	void shake(double much);
	void shots(const godot::Array &list);
	void skip();
	bool in_shots() const { return shot >= 0; }
	void set_walls(godot::Object *world, int64_t body);
	void set_also(const godot::Array &nodes) { also = nodes; }
	godot::Array get_also() const { return also; }
	void set_distance(double x) { distance = godot::MAX(x, 0.1); }
	double get_distance() const { return distance; }
	void set_height(double x) { height = x; }
	double get_height() const { return height; }
	void set_wide(double x) { wide = godot::CLAMP(x, 10.0, 140.0); }
	double get_wide() const { return wide; }
	double get_yaw() const { return godot::Math::rad_to_deg(yaw); }
};
