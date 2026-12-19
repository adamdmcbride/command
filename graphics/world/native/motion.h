// Recorded motion: every part's pose at even steps, 16 bytes a part a step.
#pragma once
#include "rig.h"

#include <godot_cpp/classes/resource.hpp>

namespace command {
class CommandMotion : public Resource {
	GDCLASS(CommandMotion, Resource)
public:
	PackedStringArray parts;
	PackedByteArray data; // steps * parts * 8 half floats: turn, move, scale; from rest, in the model's space
	float rate = 30.0f;
	bool loop = true;

	// Records an animation of a model (its first AnimationPlayer's), straight from the keys. looped: play it
	// round and round even if it does not say so itself (a glTF file cannot).
	static Ref<CommandMotion> bake(Node3D *model, const StringName &animation, double rate, bool looped);
	// Records pose(seconds) -> Dictionary of part name -> Transform3D, each a turn/move of that part about its own joint.
	static Ref<CommandMotion> bake_poses(Node3D *model, double seconds, double rate, const Callable &pose);

	int get_steps() const { return parts.is_empty() ? 0 : int(data.size() / (16 * parts.size())); }
	double get_seconds() const { return get_steps() / std::max(0.001f, rate); }
	int get_bytes() const { return data.size(); }
	Transform3D part_at(double seconds, int part) const;
	Pose step(int at, int part) const;
	void put(int at, int part, Pose pose);

	void set_parts(const PackedStringArray &v) { parts = v; }
	PackedStringArray get_parts() const { return parts; }
	void set_data(const PackedByteArray &v) { data = v; }
	PackedByteArray get_data() const { return data; }
	void set_rate(double v) { rate = v; }
	double get_rate() const { return rate; }
	void set_loop(bool v) { loop = v; }
	bool get_loop() const { return loop; }

protected:
	static void _bind_methods();

private:
	void record(const Rig &rig, int at, const std::vector<Transform3D> &local);
};
} // namespace command
