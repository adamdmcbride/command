#include "command_voices.h"

#include "command_again.h"

#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>

#include <algorithm>

using namespace godot;

static const size_t VOICES = 32; // as many as can be told apart, and cheap to mix
static const int ALIKE = 5; // of one sound
static const double SIZE = 10; // metres off at which a sound is as loud as it was made: an AudioStreamPlayer3D's own

int64_t CommandVoices::play(const Ref<AudioStream> &stream, const Vector3 &at, double loud, double pitch) {
	ERR_FAIL_COND_V_MSG(stream.is_null(), 0, "no sound to play");
	ERR_FAIL_COND_V_MSG(!(loud >= 0) || !(pitch > 0), 0, "a loudness of 0 or more and a pitch above 0");
	const String what = "voice " + String::num_int64(stream->get_instance_id());
	if (const int64_t was = command_before(what, at); was >= 0) {
		return was;
	}
	Sound sound;
	sound.stream = stream;
	sound.at = at;
	sound.loud = loud;
	sound.pitch = pitch;
	sound.length = stream->get_length();
	sound.round = int(stream->get("loop_mode")) != 0 || bool(stream->get("loop"));
	sound.long_one = sound.round || sound.length <= 0 || sound.length > 2;
	sounds[++last] = sound;
	return command_now(what, at, last);
}
void CommandVoices::move(int64_t id, const Vector3 &at) {
	if (const auto one = sounds.find(id); one != sounds.end()) {
		one->second.at = at;
	}
}
void CommandVoices::set_loud(int64_t id, double loud, double pitch) {
	ERR_FAIL_COND_MSG(!(loud >= 0) || !(pitch > 0), "a loudness of 0 or more and a pitch above 0");
	if (const auto one = sounds.find(id); one != sounds.end()) {
		one->second.loud = loud;
		one->second.pitch = pitch;
	}
}
void CommandVoices::quiet(Sound &sound) {
	if (sound.voice >= 0) {
		voices[sound.voice]->stop();
		held[sound.voice] = 0;
		sound.voice = -1;
	}
}
void CommandVoices::stop(int64_t id) {
	if (const auto one = sounds.find(id); one != sounds.end()) {
		quiet(one->second);
		sounds.erase(one);
	}
}
int CommandVoices::heard() const {
	return int(std::count_if(held.begin(), held.end(), [](int64_t id) { return id != 0; }));
}

// Behind a wall a sound is dull, round a corner it comes by the corner, and a hall rings: the engine's TracedSound, by rays.
void CommandVoices::set_walls(bool on) {
	walls = on;
	if (!on && traced != nullptr) {
		traced->queue_free();
		traced = nullptr;
	}
	nodes = 0;
}

// How much of it comes through what is between.
double CommandVoices::through(int64_t id) const {
	const auto one = sounds.find(id);
	if (traced == nullptr || one == sounds.end() || one->second.voice < 0) {
		return 1;
	}
	const Dictionary told = traced->call("get_heard", voices[one->second.voice]);
	const Vector3 gain = told.get("gain", Vector3(1, 1, 1)); // low, middle, high
	return CLAMP(double(gain.y), 0.0, 1.0);
}

// What sound goes through though it is drawn (a crowd, grass, smoke, fog), and the land, which is drawn as no mesh that it knows.
void CommandVoices::look(Node *under) {
	for (const char *name : { "CommandCrowd", "CommandEffect", "CommandFog", "CommandIcons", "CommandFlow", "CommandGround" }) {
		if (under->is_class(name)) {
			under->set_meta("sound_material", "none");
		}
	}
	if (MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(under); mesh != nullptr && mesh->get_aabb().get_longest_axis_size() > 1) {
		found.push_back({ mesh->get_instance_id(), mesh->get_global_transform(), mesh->is_visible_in_tree() });
	}
	if (under->is_class("CommandGround")) {
		const int wide = 129;
		const Vector2 size = under->call("get_size");
		if (size.x > 0 && size.y > 0) {
			const double apart = MAX(size.x, size.y) / (wide - 1);
			const int high = MAX(2, int(size.y / apart) + 1), across = MAX(2, int(size.x / apart) + 1);
			const Vector2 corner = -size / 2;
			PackedFloat32Array heights;
			heights.resize(int64_t(high) * across);
			float *to = heights.ptrw();
			for (int i = 0; i < high * across; i++) {
				to[i] = under->call("height_at", corner + Vector2(i % across, i / across) * apart);
			}
			traced->call("set_ground", heights, across, apart, Vector3(corner.x, 0, corner.y) + Object::cast_to<Node3D>(under)->get_global_position(), "gravel");
		}
	}
	for (int i = 0; i < under->get_child_count(); i++) {
		look(under->get_child(i));
	}
}

void CommandVoices::look_round(double delta) {
	if (!walls) {
		return;
	}
	since += delta;
	if (traced == nullptr) {
		if (DisplayServer::get_singleton()->get_name() == "headless" || !ClassDBSingleton::get_singleton()->class_exists("TracedSound")) {
			walls = false; // (nothing is heard, or an engine without it)
			return;
		}
		traced = Object::cast_to<Node>(ClassDBSingleton::get_singleton()->instantiate("TracedSound"));
		begin();
		add_child(traced, false, INTERNAL_MODE_BACK);
		return;
	}
	for (size_t i = 0; i < 50 && i < found.size() && !moved; i++) { // a door that opens, a wall that falls: a few of them looked at a frame
		next = (next + 1) % found.size();
		const Wall &was = found[next];
		MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(was.id));
		moved = mesh == nullptr || !mesh->is_inside_tree() || mesh->is_visible_in_tree() != was.seen || !mesh->get_global_transform().is_equal_approx(was.at);
	}
	if (since > 2) {
		moved = moved || get_tree()->get_node_count() != nodes;
		if (moved && !bool(traced->call("is_rebuilding"))) {
			begin();
			traced->call("rebuild");
		}
	}
}

void CommandVoices::begin() {
	found.clear();
	moved = false;
	since = 0;
	nodes = get_tree()->get_node_count();
	look(get_tree()->get_root());
}

// SoLoud's way (by Jari Komppa, zlib licence): every sound goes on in time, and each frame the loudest where one listens get the voices.
void CommandVoices::_process(double delta) {
	look_round(delta);
	const Viewport *view = get_viewport();
	const Camera3D *camera = view ? view->get_camera_3d() : nullptr;
	const Vector3 ear = camera ? camera->get_global_position() : get_global_position();
	if (voices.empty()) {
		for (size_t i = 0; i < VOICES; i++) {
			AudioStreamPlayer3D *voice = memnew(AudioStreamPlayer3D);
			voice->set_unit_size(SIZE);
			add_child(voice, false, INTERNAL_MODE_BACK);
			voice->set_as_top_level(true);
			voices.push_back(voice);
		}
		held.assign(VOICES, 0);
	}
	struct Due {
		double heard;
		int64_t id;
	};
	std::vector<Due> due;
	for (auto one = sounds.begin(); one != sounds.end();) {
		Sound &sound = one->second;
		const bool fresh = sound.age == 0;
		sound.age += delta * sound.pitch;
		if (!sound.round && sound.length > 0 && sound.age > sound.length) {
			quiet(sound);
			one = sounds.erase(one);
			continue;
		}
		const double heard = sound.loud * MIN(1.0, SIZE / MAX(0.01, sound.at.distance_to(ear)));
		// a short one that was not played when it began is over; one that is playing keeps its voice from one a little louder
		if (heard > 0.002 && (fresh || sound.voice >= 0 || sound.long_one)) {
			due.push_back({ sound.voice >= 0 ? heard * 1.25 : heard, one->first });
		} else {
			quiet(sound);
		}
		++one;
	}
	std::sort(due.begin(), due.end(), [](const Due &a, const Due &b) { return a.heard != b.heard ? a.heard > b.heard : a.id < b.id; });
	std::map<const AudioStream *, int> alike;
	std::vector<int64_t> chosen;
	for (const Due &one : due) {
		Sound &sound = sounds[one.id];
		if (chosen.size() < VOICES && alike[sound.stream.ptr()]++ < ALIKE) {
			chosen.push_back(one.id);
		} else {
			quiet(sound);
		}
	}
	for (const int64_t id : chosen) {
		Sound &sound = sounds[id];
		const bool start = sound.voice < 0;
		if (start) {
			sound.voice = int(std::find(held.begin(), held.end(), 0) - held.begin());
			held[sound.voice] = id;
		}
		AudioStreamPlayer3D *voice = voices[sound.voice];
		voice->set_global_position(sound.at);
		voice->set_volume_linear(sound.loud);
		voice->set_pitch_scale(sound.pitch);
		if (start) {
			voice->set_stream(sound.stream);
			const double from = sound.age - delta * sound.pitch;
			voice->play(sound.length > 0 ? Math::fmod(from, sound.length) : 0.0);
		}
	}
}

void CommandVoices::_bind_methods() {
	ClassDB::bind_method(D_METHOD("play", "stream", "at", "loud", "pitch"), &CommandVoices::play, DEFVAL(1.0), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("move", "id", "at"), &CommandVoices::move);
	ClassDB::bind_method(D_METHOD("set_loud", "id", "loud", "pitch"), &CommandVoices::set_loud, DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("stop", "id"), &CommandVoices::stop);
	ClassDB::bind_method(D_METHOD("count"), &CommandVoices::count);
	ClassDB::bind_method(D_METHOD("heard"), &CommandVoices::heard);
	ClassDB::bind_method(D_METHOD("through", "id"), &CommandVoices::through);
	ClassDB::bind_method(D_METHOD("set_walls", "on"), &CommandVoices::set_walls);
}
