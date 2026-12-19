// Any number of sounds at once; the ones that would be heard most are played.
#pragma once
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/node3d.hpp>

#include <cstdint>
#include <map>
#include <vector>

namespace godot {
class AudioStreamPlayer3D;
}

class CommandVoices : public godot::Node3D {
	GDCLASS(CommandVoices, godot::Node3D);

	struct Sound {
		godot::Ref<godot::AudioStream> stream;
		godot::Vector3 at;
		double loud, pitch, age = 0, length;
		bool round, long_one;
		int voice = -1; // -1: too quiet among the others to be played
	};
	std::map<int64_t, Sound> sounds;
	std::vector<godot::AudioStreamPlayer3D *> voices;
	std::vector<int64_t> held; // which sound each voice plays, or 0
	int64_t last = 0;

	bool walls = false;
	godot::Node *traced = nullptr; // the engine's TracedSound
	struct Wall {
		uint64_t id;
		godot::Transform3D at;
		bool seen;
	};
	std::vector<Wall> found; // the meshes big enough to stop a sound, as they were when last traced
	size_t next = 0;
	int nodes = 0; // in the game then
	bool moved = false;
	double since = 0;

	void quiet(Sound &sound);
	void look(godot::Node *under);
	void look_round(double delta);
	void begin();

protected:
	static void _bind_methods();

public:
	int64_t play(const godot::Ref<godot::AudioStream> &stream, const godot::Vector3 &at, double loud, double pitch);
	void move(int64_t id, const godot::Vector3 &at);
	void set_loud(int64_t id, double loud, double pitch);
	void stop(int64_t id);
	int count() const { return int(sounds.size()); }
	int heard() const;
	double through(int64_t id) const;
	void set_walls(bool on);
	void _process(double delta) override;
};
