#pragma once
#include "command_again.h"

#include <godot_cpp/classes/animation.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <vector>

namespace command {
class CommandCrowd;
}
struct Anim;
struct World;

class CommandCharacters : public godot::Node3D, public CommandKept {
	GDCLASS(CommandCharacters, godot::Node3D);

	// What a character is drawn with: the mesh of all, bent by its own bones; or a model's own nodes.
	struct Shown {
		godot::RID instance, bones;
		uint64_t node = 0, skeleton = 0;
		int64_t walker = -1;
		int gone = 0; // removed in a step that may be played again: so many steps ago
		// far off: a copy in the crowd, what it plays and how fast
		int copy = -1, clip = -1;
		double pace = 0;
	};

	// The bones of a model: where its skeleton is in it, how big each bone's parent is, and how it rests.
	struct Bones {
		godot::Transform3D base;
		std::vector<int> parents;
		std::vector<double> sizes;
		std::vector<godot::Transform3D> rest;
		godot::Transform3D put(size_t bone, const godot::Transform3D &at) const;
		godot::Transform3D back(size_t bone, const godot::Transform3D &at) const;
	};

	Anim *anim;
	Bones own;
	godot::Ref<godot::ArrayMesh> mesh;
	godot::Ref<godot::RefCounted> physics;
	const World *world = nullptr;
	std::vector<Shown> shown;
	command::CommandCrowd *far = nullptr; // draws those far off, many at once
	bool far_tried = false;
	bool rooted = false; // some are moved by their animation
	double near = 25;
	std::vector<float> numbers;
	std::vector<float> spots; // where the bones given to `add_bone` are
	std::vector<int> order;

	bool fine(bool ok) const;
	static godot::Ref<godot::ArrayMesh> join_paints(const godot::Ref<godot::Mesh> &mesh);
	void show_mesh(const godot::Ref<godot::ArrayMesh> &skinned);
	bool known(int64_t id) const;
	void hide_one(Shown &);
	void show_one(int64_t id);
	void draw_one(int64_t id);
	void make_far();
	void end_far();
	bool draw_far(int64_t id, const godot::Transform3D &place, double away);
	void come_near(Shown &);
	void over();
	Bones take_bones(const godot::Skeleton3D *skeleton);

protected:
	static void _bind_methods();
	void _notification(int what);

public:
	// Only who there is: how they stand is drawing, and each player sees his own.
	std::shared_ptr<void> keep() const override;
	void go_back(const void *to) override;
	CommandCharacters();
	~CommandCharacters();
	bool make_person(double height);
	int64_t add_bone(const godot::String &name, int64_t parent, const godot::Vector3 &position, double thickness);
	bool make_skeleton(const godot::Vector3 &front);
	bool use_skeleton(godot::Skeleton3D *skeleton, const godot::Vector3 &front);
	godot::Ref<godot::ArrayMesh> fit_person(const godot::Ref<godot::Mesh> &mesh, double height, const godot::Vector3 &front);
	bool make_moves(double walk, double run);
	bool add_animation(const godot::String &name, const godot::Ref<godot::Animation> &animation, const godot::String &root, godot::Skeleton3D *made_for);
	bool add_event(const godot::String &clip, double at, const godot::String &name);
	bool add_move(const godot::String &name, const godot::String &poses);
	bool play(int64_t id, const godot::String &name, double speed);
	godot::String get_playing(int64_t id) const;
	bool set_states(const godot::String &text);
	void set_mesh(const godot::Ref<godot::ArrayMesh> &mesh);
	godot::Ref<godot::ArrayMesh> skin_mesh(const godot::Ref<godot::ArrayMesh> &mesh) const;
	void set_physics(const godot::Ref<godot::RefCounted> &physics);
	void set_detail(double near, int64_t threads);
	int64_t add(int64_t walker, const godot::Vector3 &position);
	void remove(int64_t id);
	bool has(int64_t id) const;
	int64_t get_walker(int64_t id) const { return shown[id].walker; }
	void drive(int64_t id, const godot::Vector3 &position, const godot::Vector3 &velocity, bool floor);
	void set_rooted(int64_t id, bool on);
	void aim(int64_t id, uint32_t what, const godot::Vector3 *at);
	void face(int64_t id, const godot::Vector3 &way);
	void stop_facing(int64_t id);
	void look(int64_t id, const godot::Vector3 &at);
	void stop_looking(int64_t id);
	void reach(int64_t id, int64_t hand, const godot::Vector3 &at);
	void stop_reaching(int64_t id, int64_t hand);
	void set_value(int64_t id, const godot::String &name, double value);
	double get_value(int64_t id, const godot::String &name) const;
	void step(double seconds, const godot::Vector3 &eye);
	godot::String get_state(int64_t id) const;
	godot::String get_trace(int64_t id) const;
	godot::Array take_events();
	godot::Transform3D get_place(int64_t id) const;
	godot::Transform3D get_bone(int64_t id, const godot::String &bone) const;
	godot::Vector3 get_rest(const godot::String &bone) const;
	godot::Transform3D get_root_motion(int64_t id) const;
	godot::PackedStringArray get_clips() const;
	int64_t get_hash() const;
	void wear(int64_t id, godot::Node3D *node);
};
