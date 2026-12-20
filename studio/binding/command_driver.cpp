// Runs inside the game, as its main loop, when ces starts it. The game's own files are untouched.
// The game only advances when asked: between requests it stands still, so a run is repeatable.
#include "command_map.h"
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/input_event_screen_drag.hpp>
#include <godot_cpp/classes/input_event_screen_touch.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/canvas_item.hpp>
#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/expression.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/gd_script.hpp>
#include <godot_cpp/classes/gltf_document.hpp>
#include <godot_cpp/classes/gltf_state.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_action.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_joypad_button.hpp>
#include <godot_cpp/classes/input_event_joypad_motion.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/input_map.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/performance.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/reg_ex.hpp>
#include <godot_cpp/classes/reg_ex_match.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/stream_peer_tcp.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/templates/hash_map.hpp>
#include <godot_cpp/variant/callable_custom.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include "command_steady.h"
#include "command_drawing.h"
#include "command_explore.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <thread>
#include <vector>
#ifdef __linux__
#include <cerrno>
#include <unistd.h>
#endif

using namespace godot;

bool command_files(const String &path);
Dictionary command_show(SceneTree *tree, const String &path);
String command_check_js(const String &path);
PackedStringArray command_audit(Node *top);
void command_audit_mark(Node *top);
String command_at(Node *top, Vector2 at);
std::vector<std::pair<uint64_t, String>> command_screen(SceneTree *tree, bool still, const Ref<Image> &picture);

// Hears a signal, with whatever it brings.
class Ear : public CallableCustom {
	std::function<void(const String &)> heard;
	ObjectID by;

public:
	Ear(ObjectID p_by, std::function<void(const String &)> p_heard) : heard(std::move(p_heard)), by(p_by) {}
	uint32_t hash() const override { return uint32_t(uintptr_t(this) >> 4); }
	String get_as_text() const override { return "ces watch"; }
	CompareEqualFunc get_compare_equal_func() const override { return [](const CallableCustom *a, const CallableCustom *b) { return a == b; }; }
	CompareLessFunc get_compare_less_func() const override { return [](const CallableCustom *a, const CallableCustom *b) { return a < b; }; }
	ObjectID get_object() const override { return by; }
	void call(const Variant **with, int count, Variant &, GDExtensionCallError &error) const override;
};

class CommandDriver : public SceneTree {
	friend class Ear;
	GDCLASS(CommandDriver, SceneTree);

	Ref<StreamPeerTCP> peer;
	PackedByteArray bytes;
	String main; // the scene still to start
	String shown; // the model still to show
	bool live = false;
	bool paced = false; // one of several: it keeps going between requests, as fast as it would be played
	uint64_t tick = 0;
	bool asked = false;
	int64_t answers = 0;
	int64_t frame = 0;
	int64_t budget = 2; // frames left before the next step
	Array steps; // of the running request
	Dictionary request;
	Dictionary about; // the model shown
	Array results;
	int64_t number = 0; // of the step
	Vector2 image_scale = Vector2(1, 1);
	std::vector<uint64_t> times;
	bool profiling = false;
	CommandFrame took; // all of them, meanwhile
	struct Freeze {
		int64_t frame;
		double ms;
		int64_t made; // of the graphics card's programs, while it was drawn
	};
	std::vector<Freeze> freezes; // the frames that a person would see stop
	int64_t made = 0;
	Ref<RegEx> dollar;
	HashMap<String, Ref<RefCounted>> engine_classes;
	TypedArray<Image> film;
	Ref<RandomNumberGenerator> chance;
	bool noting = false, note_key = false, note_away = false, note_paused = false; // a person tells the AI something
	// what plays sounds, and the last playing of each that was told of
	std::vector<std::pair<uint64_t, uint64_t>> players;
	Dictionary sounds; // name: how many times
	// what is watched: each expression's values, {frame, value}, when they changed
	PackedStringArray watched;
	std::vector<std::vector<std::pair<int64_t, String>>> seen;
	std::vector<Signal> signals; // and those that are signals, when they fired
	std::vector<Callable> ears;
	std::map<String, std::pair<int64_t, int64_t>> models; // the files of those in the game: when each was written, and at the last look
	std::unique_ptr<Explorer> explorer;
	std::map<uint64_t, bool> told_of; // what of the screen's text
	PackedStringArray odd; // and is still to be told
	Ref<CommandDrawing> drawing; // while it times
	int64_t step_frame = 0; // when the step began

public:
	void _initialize() override {
		OS *os = OS::get_singleton();
		peer.instantiate();
		if (os->has_environment("COMMAND_JOB")) {
			quit(command_files(os->get_environment("COMMAND_JOB")) ? 0 : 1);
			return;
		}
		connect("node_added", callable_mp(this, &CommandDriver::added));
		chance.instantiate();
		chance->set_seed(os->get_environment("COMMAND_SEED").to_int());
		dollar = RegEx::create_from_string("\\$([A-Za-z_][A-Za-z0-9_/]*)");
		UtilityFunctions::seed(os->get_environment("COMMAND_SEED").to_int());
		live = os->get_environment("COMMAND_LIVE") == "1";
		paced = os->get_environment("COMMAND_PACED") == "1";
		if (!live) {
			get_root()->set_flag(Window::FLAG_NO_FOCUS, true);
		}
		peer->connect_to_host("127.0.0.1", os->get_environment("COMMAND_PORT").to_int());
		while (peer->get_status() == StreamPeerTCP::STATUS_CONNECTING) {
			peer->poll();
			os->delay_msec(1);
		}
		if (peer->get_status() != StreamPeerTCP::STATUS_CONNECTED) {
			quit(3);
			return;
		}
		peer->set_no_delay(true);
		Dictionary hello;
		hello["token"] = os->get_environment("COMMAND_TOKEN");
		send(hello);
		if (os->get_environment("COMMAND_CHECK") == "1") {
			send(check());
			quit();
			return;
		}
		const String model = os->get_environment("COMMAND_SHOW");
		if (!model.is_empty()) {
			shown = model;
			return;
		}
		main = ProjectSettings::get_singleton()->get_setting("application/run/main_scene", "");
		if (main.is_empty()) {
			UtilityFunctions::printerr("ERROR: project.godot names no main scene (application/run/main_scene)");
		}
	}

	bool _process(double) override {
		if (!shown.is_empty()) {
			about = command_show(this, shown); // not before: the window has no size yet
			shown = "";
			return false;
		}
		if (peer->get_status() != StreamPeerTCP::STATUS_CONNECTED) {
			return true;
		}
		if (!main.is_empty()) {
			if (DisplayServer::get_singleton()->get_name() == "headless") {
				// as large as its window would be, or nothing is where it should be; before now it would not stay
				const ProjectSettings *settings = ProjectSettings::get_singleton();
				get_root()->set_size(Vector2i(settings->get_setting("display/window/size/viewport_width"), settings->get_setting("display/window/size/viewport_height")));
			}
			change_scene_to_file(main);
			main = "";
			return false;
		}
		frame++;
		if (paced) {
			const uint64_t now = Time::get_singleton()->get_ticks_usec();
			tick = MAX(tick + 16667, now > 100000 ? now - 100000 : 0);
			if (tick > now) {
				OS::get_singleton()->delay_usec(tick - now);
			}
		}
		if (live) {
			notes();
			if (frame % 30 == 0) {
				refresh();
			}
		}
		if (frame % 30 == 7 && get_current_scene()) {
			command_audit_mark(get_current_scene());
		}
		listen();
		watch();
		if (frame % 30 == 0) {
			screen(Ref<Image>());
			renew();
		}
		if (reached()) {
			steps = let_go();
			budget = 0;
			if (explorer) {
				explorer->let_go([this](const String &name, bool down) { press(name, down); });
				explorer.reset();
			}
		}
		if (profiling) {
			times.push_back(Time::get_singleton()->get_ticks_usec());
			const CommandFrame &one = command_last_frame();
			if (times.size() > 3) { // (the first took the time between two calls)
				took.physics += one.physics;
				took.scripts += one.scripts;
				took.drawing += one.drawing;
				took.gpu += one.gpu;
			}
			const int64_t made_now = pipelines();
			const double ms = (times[times.size() - 1] - times[times.size() - 2]) / 1000.0;
			if (times.size() > 2 && ms > 50) {
				freezes.push_back({ frame, ms, made_now - made });
			}
			made = made_now;
		}
		if (--budget > 0) {
			return false;
		}
		while (true) {
			if (!steps.is_empty()) {
				const Dictionary next = steps[0].get_type() == Variant::DICTIONARY ? Dictionary(steps[0]) : Dictionary();
				const String first = next.is_empty() ? String("?") : String(next.keys()[0]);
				if (!first.begins_with("_") && !next.has("_more")) {
					number++;
					step_frame = frame;
				}
				step(steps.pop_front());
				if (budget > 0) {
					return false;
				}
				continue;
			}
			if (asked) {
				reply();
			}
			if (!receive()) {
				if ((live || paced) && peer->get_status() == StreamPeerTCP::STATUS_CONNECTED) {
					budget = 1;
					return false;
				}
				return true; // ces is gone
			}
		}
	}

protected:
	static void _bind_methods() {}

private:
	// --- the link ---

	void send(const Dictionary &message) {
		// so that ces knows it has read all that was printed before
		const String mark = "ces answers " + String::num_int64(++answers);
		UtilityFunctions::print(mark);
		UtilityFunctions::printerr(mark);
		peer->put_data((JSON::stringify(message) + "\n").to_utf8_buffer());
	}

	// One request, waiting for it unless live or paced. False: none, or the link is closed.
	bool receive() {
		while (true) {
			peer->poll();
			if (peer->get_status() != StreamPeerTCP::STATUS_CONNECTED) {
				quit();
				return false;
			}
			const int ready = peer->get_available_bytes();
			if (ready > 0) {
				bytes.append_array(peer->get_data(ready)[1]);
			}
			const int64_t end = bytes.find(10);
			if (end >= 0) {
				const Variant parsed = JSON::parse_string(bytes.slice(0, end).get_string_from_utf8());
				bytes = bytes.slice(end + 1);
				request = parsed.get_type() == Variant::DICTIONARY ? Dictionary(parsed) : Dictionary();
				steps = request.get("steps", Array());
				results = Array();
				number = 0;
				step_frame = frame;
				watched = request.get("watch", PackedStringArray());
				deafen();
				seen.assign(watched.size(), {});
				signals.assign(watched.size(), Signal());
				ears.assign(watched.size(), Callable());
				watch();
				asked = true;
				return true;
			}
			if (live || paced) {
				return false;
			}
			DisplayServer::get_singleton()->process_events();
			OS::get_singleton()->delay_msec(1);
		}
	}

	void reply() {
		Dictionary answer;
		answer["frame"] = frame;
		answer["results"] = results;
		PackedStringArray worlds;
		const TypedArray<Node> maps = get_nodes_in_group("_command_world_watchers");
		for (int64_t i = 0; i < maps.size(); ++i) {
			Object *node = maps[i];
			const auto *map = Object::cast_to<CommandMap>(node);
			if (map && !map->watched_folder().is_empty()) {
				worlds.push_back(ProjectSettings::get_singleton()->localize_path(map->watched_folder()).trim_suffix("/"));
			}
		}
		answer["worlds"] = worlds;
		if (request.has("state")) {
			answer["state"] = state(request["state"]);
		}
		if (request.has("stopped")) {
			answer["stopped"] = request["stopped"];
		}
		if (request.has("look")) {
			answer["look"] = look(request["look"]);
		}
		PackedStringArray rows; // (after the look, which may find more)
		const Array names = sounds.keys();
		for (int64_t i = 0; i < names.size(); i++) {
			const int64_t times = sounds[names[i]];
			rows.push_back(String(names[i]) + (times > 1 ? " x" + String::num_int64(times) : String()));
		}
		if (!rows.is_empty()) {
			answer["sounds"] = String(", ").join(rows);
		}
		sounds.clear();
		if (!odd.is_empty()) {
			answer["perhaps wrong"] = odd;
			odd.clear();
		}
		if (!watched.is_empty()) {
			answer["watch"] = watch_told();
		}
		if (!about.is_empty()) {
			answer["model"] = about;
		}
		asked = false;
		send(answer);
	}

	// --- what happened, for the reply ---

	void added(Node *node) {
		if (node->has_method("has_stream_playback")) {
			players.push_back({ node->get_instance_id(), 0 });
		}
		const String from = node->get_scene_file_path();
		if ((from.ends_with(".glb") || from.ends_with(".gltf")) && from.begins_with("res://") && !models.count(from)) {
			const int64_t written = FileAccess::get_modified_time(from);
			models[from] = { written, written };
		}
	}

	static std::vector<MeshInstance3D *> meshes(Node *from) {
		std::vector<MeshInstance3D *> out;
		std::vector<Node *> left = { from };
		while (!left.empty()) {
			Node *node = left.back();
			left.pop_back();
			if (MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(node)) {
				out.push_back(mesh);
			}
			for (int i = node->get_child_count(true) - 1; i >= 0; i--) {
				left.push_back(node->get_child(i, true));
			}
		}
		return out;
	}

	// A model file made anew while the game runs (by `make`, or a person) is seen in it at once.
	void renew() {
		for (auto &[file, when] : models) {
			const int64_t now = FileAccess::get_modified_time(file);
			const bool still = now == when.second; // since the last look, so whole
			when.second = now;
			if (now == 0 || now == when.first || !still) {
				continue;
			}
			when.first = now;
			Ref<GLTFDocument> document;
			Ref<GLTFState> state;
			document.instantiate();
			state.instantiate();
			Node *made = document->append_from_file(file, state) == OK ? document->generate_scene(state) : nullptr;
			if (made == nullptr) {
				UtilityFunctions::printerr("ERROR: could not read ", file);
				continue;
			}
			const std::vector<MeshInstance3D *> fresh = meshes(made);
			const TypedArray<Node> all = get_root()->find_children("*", "", true, false);
			for (int64_t i = 0; i < all.size(); i++) {
				Node *node = Object::cast_to<Node>(all[i]);
				if (node == nullptr || node->get_scene_file_path() != file) {
					continue;
				}
				const std::vector<MeshInstance3D *> old = meshes(node);
				for (size_t k = 0; k < std::min(old.size(), fresh.size()); k++) {
					old[k]->set_mesh(fresh[k]->get_mesh());
					Transform3D at = fresh[k]->get_transform(); // (in the model, whose top the game may have moved)
					for (Node *up = fresh[k]->get_parent(); up && up != made; up = up->get_parent()) {
						at = Object::cast_to<Node3D>(up) ? Object::cast_to<Node3D>(up)->get_transform() * at : at;
					}
					Transform3D over;
					for (Node *up = old[k]->get_parent(); up && up != node; up = up->get_parent()) {
						over = Object::cast_to<Node3D>(up) ? Object::cast_to<Node3D>(up)->get_transform() * over : over;
					}
					if (old[k] != node) {
						old[k]->set_transform(over.affine_inverse() * at);
					}
				}
			}
			memdelete(made);
		}
	}

	// Sounds that began since the last frame.
	void listen() {
		for (size_t i = 0; i < players.size(); i++) {
			Object *player = ObjectDB::get_instance(players[i].first);
			if (player == nullptr) {
				players[i--] = players.back();
				players.pop_back();
				continue;
			}
			if (!bool(player->call("has_stream_playback"))) {
				continue;
			}
			const Ref<AudioStreamPlayback> playing = player->call("get_stream_playback");
			const uint64_t id = playing.is_valid() ? playing->get_instance_id() : 0;
			if (id == 0 || id == players[i].second) {
				continue;
			}
			players[i].second = id;
			const Ref<Resource> stream = player->get("stream");
			const Node *node = Object::cast_to<Node>(player);
			String name = stream.is_valid() && !stream->get_path().is_empty() && !stream->get_path().contains("::") ? stream->get_path().get_file() : String(node->get_name());
			if (name.begins_with("@") && stream.is_valid() && !stream->get_name().is_empty()) {
				name = stream->get_name();
			}
			if (double(player->get("volume_db")) < -50) {
				name += " (too quiet to hear)";
			}
			sounds[name] = int64_t(sounds.get(name, 0)) + 1;
		}
	}

	// What perhaps is wrong with the text there is: each once.
	void screen(const Ref<Image> &picture) {
		for (const auto &[which, what] : command_screen(this, true, picture)) {
			if (told_of.insert({ which, true }).second && told_of.size() < 20) {
				odd.push_back(what);
			}
		}
	}

	void deafen() {
		for (size_t i = 0; i < ears.size(); i++) {
			if (signals[i].get_object() != nullptr && signals[i].is_connected(ears[i])) {
				signals[i].disconnect(ears[i]);
			}
		}
		ears.clear();
	}

	void watch() {
		for (int64_t i = 0; i < watched.size(); i++) {
			const Variant now = eval(watched[i]);
			if (now.get_type() == Variant::SIGNAL) {
				const Signal one = now;
				if (one.get_object() != nullptr && one != signals[i]) { // (of another thing, once the scene began anew)
					signals[i] = one;
					ears[i] = Callable(memnew(Ear(ObjectID(get_instance_id()), [this, i](const String &with) { seen[i].push_back({ frame, with }); })));
					signals[i].connect(ears[i]);
				}
				continue;
			}
			if (!signals[i].is_null()) {
				continue; // its thing is gone
			}
			const String value = brief(now);
			if (seen[i].empty() || seen[i].back().second != value) {
				seen[i].push_back({ frame, value });
			}
		}
	}
	// A line for each: its value at frames, a dozen of them at most.
	Array watch_told() {
		Array lines;
		for (int64_t i = 0; i < watched.size(); i++) {
			const bool fires = !signals[i].is_null();
			const size_t all = seen[i].size(), shown = MIN(all, size_t(12));
			String line = watched[i] + String(": ");
			for (size_t k = 0; k < shown; k++) {
				const auto &one = seen[i][shown < 2 ? 0 : k * (all - 1) / (shown - 1)];
				line += (k > 0 ? ", " : "") + String("frame ") + String::num_int64(one.first) + " " + one.second;
			}
			if (fires) {
				lines.push_back(line + (all == 0 ? String("it did not fire") : all > shown ? " (it fired " + String::num_int64(all) + " times)" : String()));
				continue;
			}
			lines.push_back(line + (all > shown ? " (it changed " + String::num_int64(all - 1) + " times)" : all == 1 ? " (it did not change)" : String()));
		}
		return lines;
	}

	// Is this the moment to stop at?
	bool reached() {
		if (!asked) {
			return false;
		}
		Dictionary stop;
		if (request.has("stop_at")) {
			if (frame < int64_t(request["stop_at"])) {
				return false;
			}
		} else if (request.has("when")) {
			const Variant value = eval(request["when"]);
			if (value.get_type() == Variant::STRING && String(value).begins_with("ERROR")) {
				stop["error"] = value;
			} else if (!value.booleanize()) {
				return false;
			}
		} else {
			return false;
		}
		stop["frame"] = frame;
		stop["step"] = number;
		stop["into"] = frame - step_frame;
		request.erase("when");
		request.erase("stop_at");
		request["stopped"] = stop;
		return true;
	}

	// Only the steps that let go of what is held.
	Array let_go() const {
		Array kept;
		for (int64_t i = 0; i < steps.size(); i++) {
			if (steps[i].get_type() == Variant::DICTIONARY) {
				const Dictionary one = steps[i];
				if (one.has("_up") || (one.has("release") && one.has("_more"))) {
					kept.push_back(one);
				}
			}
		}
		return kept;
	}

	// --- steps ---

	static int64_t frames(const Dictionary &step) {
		return MAX(int64_t(1), int64_t(step.get("frames", 1)));
	}

	bool does(const String &what) {
		const Variant did = eval(what);
		if (did.get_type() == Variant::STRING && String(did).begins_with("ERROR")) {
			fail(did);
			return false;
		}
		return true;
	}

	void step(const Variant &given) {
		if (given.get_type() != Variant::DICTIONARY) {
			fail("a step is an object such as {\"wait\":30}, not " + JSON::stringify(given));
			return;
		}
		const Dictionary step = given;
		Input *input = Input::get_singleton();
		if (step.has("wait")) {
			budget = MAX(int64_t(1), int64_t(step["wait"]));
			if (step.has("do")) { // each frame
				if (!does(step["do"])) {
					return;
				}
				if (budget > 1) {
					Dictionary after = step.duplicate();
					after["wait"] = budget - 1;
					after["_more"] = true;
					steps.push_front(after);
					budget = 1;
				}
			}
		} else if (step.has("press") || (step.has("hold") && step.has("frames"))) {
			const Variant what = step.has("press") ? step["press"] : step["hold"];
			if (press(what, true)) {
				Dictionary after;
				after["release"] = what;
				after["_more"] = true;
				steps.push_front(after);
				budget = frames(step);
			}
		} else if (step.has("hold")) {
			press(step["hold"], true);
		} else if (step.has("release")) {
			press(step["release"], false);
			budget = 1;
		} else if (step.has("click")) {
			const String name = step.get("button", "left");
			const int button = name == "right" ? 2 : (name == "middle" ? 3 : 1);
			if (mouse(step["click"], button, true)) {
				Dictionary after;
				after["_up"] = step["click"];
				after["_button"] = button;
				steps.push_front(after);
				budget = frames(step);
			}
		} else if (step.has("_up")) {
			mouse(step["_up"], step["_button"], false);
			budget = 1;
		} else if (step.has("scroll")) { // up is above 0
			const int64_t turns = step["scroll"];
			for (int64_t i = 0; i < Math::abs(turns) * 2; i++) {
				Ref<InputEventMouseButton> wheel;
				wheel.instantiate();
				wheel->set_button_index(turns > 0 ? MOUSE_BUTTON_WHEEL_UP : MOUSE_BUTTON_WHEEL_DOWN);
				wheel->set_pressed(i % 2 == 0);
				wheel->set_factor(1);
				wheel->set_position(pointer);
				wheel->set_global_position(pointer);
				input->parse_input_event(wheel);
			}
			budget = 1;
		} else if (step.has("drag") || step.has("touch")) { // the mouse, or fingers: down, to another place, up
			const bool fingers = step.has("touch");
			Array from = step[fingers ? "touch" : "drag"], to = step.get("to", from);
			if (from.size() > 0 && from[0].get_type() != Variant::ARRAY) {
				from = Array::make(from);
				to = Array::make(to);
			}
			const int64_t last = MAX(int64_t(1), int64_t(step.get("frames", step.has("to") ? 20 : 1))), at = step.get("_at", 0);
			const String name = step.get("button", "left");
			const int button = name == "right" ? 2 : (name == "middle" ? 3 : 1);
			for (int64_t i = 0; i < from.size(); i++) {
				const Array a = from[i], b = i < to.size() ? to[i] : Variant(a);
				if (a.size() != 2 || b.size() != 2) {
					fail("a drag or touch is [x, y], to another [x, y]; touch may have several, [[x, y], [x, y]]");
					return;
				}
				const Vector2 start = Vector2(a[0], a[1]) * image_scale, end = Vector2(b[0], b[1]) * image_scale;
				const Vector2 here = start.lerp(end, double(MIN(at, last)) / last), before = start.lerp(end, double(MAX(at - 1, int64_t(0))) / last);
				if (!fingers) {
					mouse(Array::make(here.x / image_scale.x, here.y / image_scale.y), at == 0 || at > last ? button : 0, at == 0);
				} else if (at == 0 || at > last) {
					Ref<InputEventScreenTouch> touch;
					touch.instantiate();
					touch->set_index(i);
					touch->set_pressed(at == 0);
					touch->set_position(here);
					input->parse_input_event(touch);
				} else {
					Ref<InputEventScreenDrag> drag;
					drag.instantiate();
					drag->set_index(i);
					drag->set_position(here);
					drag->set_relative(here - before);
					drag->set_velocity((here - before) * 60);
					input->parse_input_event(drag);
				}
			}
			if (at <= last) {
				Dictionary after = step.duplicate();
				after["_at"] = at + 1;
				after["_more"] = true;
				steps.push_front(after);
			}
			budget = 1;
		} else if (step.has("at")) {
			const Array at = step["at"];
			if (at.size() != 2 || get_current_scene() == nullptr) {
				fail("at is [x, y], of the last picture");
				return;
			}
			Dictionary found;
			found["at"] = at;
			found["is"] = command_at(get_current_scene(), Vector2(at[0], at[1]) * image_scale);
			results.push_back(found);
		} else if (step.has("same")) {
			same(step);
		} else if (step.has("film")) {
			film.clear();
			const int64_t shots = CLAMP(int64_t(step.get("shots", 6)), int64_t(2), int64_t(12));
			for (int64_t i = 0; i < shots; i++) {
				Dictionary after, shot;
				after["wait"] = MAX(int64_t(1), int64_t(step["film"]) / shots);
				after["_more"] = true;
				shot["_shot"] = true;
				steps.push_front(shot);
				steps.push_front(after);
			}
		} else if (step.has("_shot")) {
			const Ref<Image> image = shot(480);
			if (image.is_valid()) {
				film.push_back(image);
			}
		} else if (step.has("poke")) {
			const int64_t left = step["poke"];
			poke(left > 0);
			if (left > 0) {
				Dictionary after;
				after["poke"] = left - 10;
				after["_more"] = true;
				steps.push_front(after);
				budget = MIN(left, int64_t(10));
			}
		} else if (step.has("explore")) {
			explore(step);
		} else if (step.has("move")) {
			mouse(step["move"], 0, false);
			budget = 1;
		} else if (step.has("type")) {
			const String text = step["type"];
			for (int i = 0; i < text.length(); i++) {
				for (const bool down : { true, false }) {
					Ref<InputEventKey> key;
					key.instantiate();
					key->set_unicode(text[i]);
					key->set_keycode(OS::get_singleton()->find_keycode_from_string(String::chr(text[i])));
					key->set_pressed(down);
					input->parse_input_event(key);
				}
			}
			input->flush_buffered_events();
			budget = 1;
		} else if (step.has("eval")) {
			Dictionary result;
			result["eval"] = step["eval"];
			result["value"] = plain(eval(step["eval"]));
			results.push_back(result);
		} else if (step.has("expect")) {
			const Variant value = told(step["expect"]);
			Dictionary result;
			result["expect"] = step["expect"];
			result["ok"] = !(value.get_type() == Variant::STRING && String(value).begins_with("ERROR")) && value.booleanize();
			result["value"] = plain(value);
			if (!result["ok"]) {
				result["step"] = number;
				result["frame"] = frame;
				const String had = found(step["expect"]);
				if (!had.is_empty() && value.get_type() == Variant::BOOL) {
					result["found"] = had;
				}
			}
			results.push_back(result);
		} else if (step.has("until")) {
			const Variant value = told(step["until"]);
			const int64_t left = step.get("most", 600);
			if (value.get_type() == Variant::STRING && String(value).begins_with("ERROR")) {
				fail(value);
			} else if (value.booleanize()) {
				Dictionary result;
				result["until"] = step["until"];
				result["frame"] = frame;
				results.push_back(result);
			} else if (left <= 0) {
				fail("step " + String::num_int64(number) + ": waited in vain for " + String(step["until"]) + ", till frame " + String::num_int64(frame) + (found(step["until"]).is_empty() ? String() : ", when " + found(step["until"])));
			} else {
				if (step.has("do") && !does(step["do"])) {
					return;
				}
				Dictionary after = step.duplicate();
				after["most"] = left - 1;
				after["_more"] = true;
				steps.push_front(after);
				budget = 1;
			}
		} else if (step.has("profile")) {
			times.assign(1, Time::get_singleton()->get_ticks_usec());
			profiling = true;
			took = CommandFrame();
			freezes.clear();
			made = pipelines();
			command_measure();
			Dictionary after;
			after["_profiled"] = true;
			steps.push_front(after);
			budget = MAX(int64_t(2), int64_t(step["profile"]));
		} else if (step.has("drawing")) {
			if (drawing.is_null()) {
				drawing.instantiate();
			}
			if (drawing->measure(get_root())) {
				steps.push_front(step);
				budget = 1;
			} else {
				Dictionary result;
				result["drawing"] = drawing->report().split("\n");
				results.push_back(result);
				drawing.unref();
			}
		} else if (step.has("_profiled")) {
			profiling = false;
			results.push_back(profile());
		} else {
			fail("unknown step " + JSON::stringify(step) + "; steps are wait, press (an action, a key, or \"pad a\"), hold, release, click, move, drag, touch, scroll, at, type, eval, expect, until, same, film, poke, explore, profile, drawing");
		}
	}

	void fail(const String &text) {
		Dictionary result;
		result["error"] = text;
		results.push_back(result);
	}

	bool press(const String &name, bool down) {
		InputMap *map = InputMap::get_singleton();
		Input *input = Input::get_singleton();
		if (map->has_action(name)) {
			Ref<InputEventAction> event;
			event.instantiate();
			event->set_action(name);
			event->set_strength(down ? 1.0f : 0.0f);
			event->set_pressed(down);
			input->parse_input_event(event);
		} else if (name.to_lower().begins_with("pad ")) {
			return pad(name.to_lower().trim_prefix("pad "), down);
		} else {
			const Key code = OS::get_singleton()->find_keycode_from_string(name);
			if (code == KEY_NONE) {
				PackedStringArray own;
				const TypedArray<StringName> actions = map->get_actions();
				for (int i = 0; i < actions.size(); i++) {
					if (!String(actions[i]).begins_with("ui_")) {
						own.push_back(actions[i]);
					}
				}
				fail("no action or key named '" + name + "'; the game's actions: " + String(", ").join(own));
				return false;
			}
			Ref<InputEventKey> event;
			event.instantiate();
			event->set_keycode(code);
			event->set_physical_keycode(code);
			event->set_pressed(down);
			input->parse_input_event(event);
		}
		input->flush_buffered_events();
		return true;
	}

	// A gamepad's button or stick, named as CommandControls names it.
	bool pad(const String &name, bool down) {
		const PackedStringArray buttons = String("a,b,x,y,back,guide,start,left stick,right stick,left shoulder,right shoulder,up,down,left,right").split(",");
		const PackedStringArray sticks = String("left stick left,left stick right,left stick up,left stick down,right stick left,right stick right,right stick up,right stick down,left trigger,right trigger").split(",");
		const int64_t button = buttons.find(name), stick = sticks.find(name);
		Ref<InputEvent> made;
		if (button >= 0) {
			Ref<InputEventJoypadButton> event;
			event.instantiate();
			event->set_button_index(JoyButton(button));
			event->set_pressed(down);
			event->set_pressure(down ? 1 : 0);
			made = event;
		} else if (stick >= 0) {
			Ref<InputEventJoypadMotion> event;
			event.instantiate();
			event->set_axis(stick < 8 ? JoyAxis(stick / 2) : JoyAxis(stick - 4));
			event->set_axis_value(!down ? 0 : stick < 8 && stick % 2 == 0 ? -1 : 1);
			made = event;
		} else {
			fail("a pad has: pad " + String(", pad ").join(buttons) + ", pad " + String(", pad ").join(sticks));
			return false;
		}
		Input::get_singleton()->parse_input_event(made);
		Input::get_singleton()->flush_buffered_events();
		return true;
	}

	// Where a node is in the window; what hinders it, if anything.
	static String place(Node *node, Vector2 &where) {
		Viewport *view = node->get_viewport();
		if (Node3D *body = Object::cast_to<Node3D>(node)) {
			Camera3D *camera = view->get_camera_3d();
			if (camera == nullptr || !body->is_visible_in_tree()) {
				return camera == nullptr ? "not seen: there is no camera" : "hidden";
			}
			if (camera->is_position_behind(body->get_global_position())) {
				return "behind the camera";
			}
			where = camera->unproject_position(body->get_global_position());
		} else if (CanvasItem *item = Object::cast_to<CanvasItem>(node)) {
			if (!item->is_visible_in_tree()) {
				return "hidden";
			}
			const Control *control = Object::cast_to<Control>(node);
			where = item->get_global_transform_with_canvas().xform(control ? control->get_size() / 2 : Vector2());
		} else {
			return "nothing that is seen";
		}
		const bool inside = view->get_visible_rect().has_point(where);
		where = view->get_final_transform().xform(where);
		return inside ? "" : "off the screen";
	}

	// The first node seen that says or is named this.
	static Node *named(Node *node, const String &name) {
		Vector2 where;
		const bool says = node->get("text").get_type() == Variant::STRING && String(node->get("text")).strip_edges().nocasecmp_to(name) == 0;
		if ((says || String(node->get_name()) == name) && place(node, where).is_empty()) {
			return node;
		}
		for (int i = 0; i < node->get_child_count(); i++) {
			if (Node *found = named(node->get_child(i), name)) {
				return found;
			}
		}
		return nullptr;
	}

	void explore(const Dictionary &step) {
		const int64_t left = step["explore"];
		const auto press_it = [this](const String &name, bool down) { press(name, down); };
		if (!explorer) {
			explorer = std::make_unique<Explorer>(chance, step.get("who", ""));
		}
		String trouble;
		if (left > 0) {
			trouble = explorer->turn(get_current_scene(), frame, press_it, [this](const String &code) { return eval(code); });
		}
		if (left > 0 && trouble.is_empty()) {
			Dictionary after = step.duplicate();
			after["explore"] = left - Explorer::TURN;
			after["_more"] = true;
			steps.push_front(after);
			budget = MIN(left, int64_t(Explorer::TURN));
			return;
		}
		explorer->let_go(press_it);
		if (!trouble.is_empty() && trouble != String("gone")) {
			fail(trouble);
		} else if (get_current_scene() != nullptr) {
			results.push_back(explorer->told(get_current_scene()));
		}
		explorer.reset();
	}

	// Plays at random, as someone would who wants to break it; or lets go of everything.
	void poke(bool on) {
		const TypedArray<StringName> actions = InputMap::get_singleton()->get_actions();
		for (int i = 0; i < actions.size(); i++) {
			if (!String(actions[i]).begins_with("ui_")) {
				const bool down = on && chance->randf() < 0.4;
				if (down != Input::get_singleton()->is_action_pressed(actions[i])) {
					press(actions[i], down);
				}
			}
		}
		const Vector2 size = Vector2(get_root()->get_size()) / image_scale;
		Array at;
		at.push_back(chance->randf() * size.x);
		at.push_back(chance->randf() * size.y);
		Control *quit = Object::cast_to<Control>(named(get_root(), "Quit"));
		const bool ends = quit && quit->get_global_transform_with_canvas().xform(Rect2(Vector2(), quit->get_size())).grow(4).has_point(Vector2(at[0], at[1]) * image_scale);
		if (on && chance->randf() < 0.3 && !ends) {
			mouse(at, 1, true);
			mouse(at, 1, false);
		}
	}

	// x, y are pixels of the last picture ces showed (the window's own, before any).
	Vector2 pointer; // where the mouse is, and its buttons that are down
	int held = 0;

	bool mouse(const Variant &at, int button, bool down) {
		Vector2 where;
		if (at.get_type() == Variant::STRING) {
			Node *node = get_current_scene() == nullptr ? nullptr : get_current_scene()->get_node_or_null(String(at));
			if (node == nullptr) {
				node = named(get_root(), at);
			}
			const String trouble = node == nullptr ? String("nothing on the screen is named or says '") + String(at) + "'" : place(node, where);
			if (!trouble.is_empty()) {
				fail(node == nullptr ? trouble : String(at) + " is " + trouble);
				return false;
			}
		} else if (at.get_type() == Variant::ARRAY && Array(at).size() == 2) {
			where = Vector2(Array(at)[0], Array(at)[1]) * image_scale;
		} else {
			fail("a place is [x, y], or a node's path, name or text, not " + JSON::stringify(at));
			return false;
		}
		Input *input = Input::get_singleton();
		Ref<InputEventMouseMotion> move;
		move.instantiate();
		move->set_position(where);
		move->set_global_position(where);
		move->set_relative(where - pointer);
		move->set_button_mask(held);
		input->parse_input_event(move);
		pointer = where;
		if (button > 0) {
			held = down ? 1 << (button - 1) : 0;
			Ref<InputEventMouseButton> click;
			click.instantiate();
			click->set_button_index(MouseButton(button));
			click->set_pressed(down);
			click->set_button_mask(held);
			click->set_position(where);
			click->set_global_position(where);
			input->parse_input_event(click);
		}
		input->flush_buffered_events();
		return true;
	}

	Variant eval(const String &code) {
		if (get_current_scene() == nullptr) {
			return "ERROR: no scene is running";
		}
		if (get_current_scene()->has_method("eval_js")) {
			return get_current_scene()->call("eval_js", code);
		}
		Ref<Expression> expression;
		expression.instantiate();
		PackedStringArray names = Engine::get_singleton()->get_singleton_list();
		Array things;
		for (const String &name : names) {
			things.push_back(Engine::get_singleton()->get_singleton(name));
		}
		const TypedArray<RegExMatch> words = RegEx::create_from_string("(?<![.\\w])[A-Z]\\w*")->search_all(code);
		for (int64_t i = 0; i < words.size(); i++) {
			const String name = Ref<RegExMatch>(words[i])->get_string();
			const Ref<RefCounted> one = names.has(name) ? Ref<RefCounted>() : class_named(name);
			if (one.is_valid()) {
				names.push_back(name);
				things.push_back(one);
			}
		}
		String plainly = dollar->sub(code, "get_node(\"$1\")", true);
		plainly = RegEx::create_from_string("(?<![.\\w])load\\(")->sub(plainly, "ResourceLoader.load(", true);
		if (expression->parse(plainly, names) != OK) {
			return "ERROR: " + expression->get_error_text() + " (this takes one expression: no func, =, if or for. Put a function in the game's script and call it)";
		}
		const Variant value = expression->execute(things, get_current_scene(), false);
		return expression->has_execute_failed() ? Variant("ERROR: " + expression->get_error_text() + why(code, expression->get_error_text())) : value;
	}

	// What stands for a class in an expression, which knows none: the game's own is its script; for the engine's, one made with its functions
	// that need no object, its numbers, and new().
	Ref<RefCounted> class_named(const String &name) {
		const TypedArray<Dictionary> own = ProjectSettings::get_singleton()->get_global_class_list();
		for (int64_t i = 0; i < own.size(); i++) {
			const Dictionary one = own[i];
			if (String(one["class"]) == name) {
				return ResourceLoader::get_singleton()->load(one["path"]);
			}
		}
		ClassDBSingleton *classes = ClassDBSingleton::get_singleton();
		if (!classes->class_exists(name)) {
			return Ref<RefCounted>();
		}
		if (!engine_classes.has(name)) {
			String code = "extends RefCounted\nfunc new():\n\treturn ClassDB.instantiate(\"" + name + "\")\n";
			const TypedArray<Dictionary> calls = classes->class_get_method_list(name, true);
			for (int64_t i = 0; i < calls.size(); i++) {
				const Dictionary call = calls[i];
				if (int64_t(call["flags"]) & METHOD_FLAG_STATIC) {
					const String of = call["name"];
					code += "func " + of + "(...with):\n\treturn ClassDB.callv(\"class_call_static\", [\"" + name + "\", \"" + of + "\"] + with)\n";
				}
			}
			for (const String &number : classes->class_get_integer_constant_list(name, true)) {
				code += "const " + number + " = " + String::num_int64(classes->class_get_integer_constant(name, number)) + "\n";
			}
			Ref<GDScript> script;
			script.instantiate();
			script->set_source_code(code);
			Ref<RefCounted> one;
			if (script->reload() == OK) {
				one.instantiate();
				one->set_script(script);
			}
			engine_classes[name] = one;
		}
		return engine_classes[name];
	}

	// The engine says "On call to 'jump':" and no more.
	String why(const String &code, const String &error) {
		const String name = error.get_slice("'", 1);
		if (!error.begins_with("On call to") || name.is_empty()) {
			return "";
		}
		Node *scene = get_current_scene();
		if (RegEx::create_from_string("\\.\\s*" + name + "\\s*\\(")->search(code).is_valid()) {
			return " what is left of ." + name + " is nothing (null), or has no such function, or it takes other things";
		}
		if (scene->has_method(name)) {
			return " it takes " + String::num_int64(scene->get_method_argument_count(name)) + " things, of other kinds or number, or went wrong itself";
		}
		const TypedArray<Dictionary> list = scene->get_property_list();
		for (int64_t i = 0; i < list.size(); i++) {
			const String property = Dictionary(list[i])["name"];
			Object *one = scene->get(property);
			if (one != nullptr && one->has_method(name)) {
				return " the main scene's root has no such function; did you mean " + property + "." + name + "?";
			}
		}
		return " the main scene's root (" + String(scene->get_name()) + ") has no such function";
	}

	// Of "score == 3", what score is.
	String found(const String &code) {
		const Ref<RegExMatch> sides = RegEx::create_from_string("^(.*?[^=!<>\\s])\\s*(==|!=|<=|>=|<|>)")->search(code);
		return sides.is_valid() ? sides->get_string(1) + String(" = ") + eval(sides->get_string(1)).stringify() : String();
	}

	// Is it so? A function that is not called is neither, but would count as true.
	Variant told(const String &code) {
		const Variant value = eval(code);
		if (value.get_type() == Variant::CALLABLE) {
			return "ERROR: " + code + " is a function: call it, " + code + "()";
		}
		return value.get_type() == Variant::SIGNAL ? Variant("ERROR: " + code + " is a signal: `watch` tells when it fires") : value;
	}

	static Variant plain(const Variant &value) {
		switch (value.get_type()) {
			case Variant::NIL:
			case Variant::BOOL:
			case Variant::INT:
			case Variant::FLOAT:
			case Variant::STRING:
				return value;
			default:
				return value.stringify();
		}
	}

	// --- what the agent sees ---

	Ref<Image> shot(int widest) {
		if (DisplayServer::get_singleton()->get_name() == "headless") {
			return {};
		}
		if (!live) {
			RenderingServer::get_singleton()->force_draw(false);
		}
		const Ref<Image> image = get_root()->get_texture()->get_image();
		if (image.is_valid() && image->get_width() > widest) {
			image->resize(widest, MAX(1, image->get_height() * widest / image->get_width()), Image::INTERPOLATE_LANCZOS);
		}
		return image;
	}

	// Does the picture look as the one kept in tests/? How much two colours differ is pixelmatch's measure (ISC, Mapbox): as the eye sees
	// them. Both are shrunk first, so that an edge another machine draws a little otherwise is no difference.
	void same(const Dictionary &step) {
		const String name = step["same"], path = "res://tests/" + name + ".png";
		Ref<Image> now = shot(960);
		if (now.is_null()) {
			fail("a picture cannot be compared headless");
			return;
		}
		if (!name.is_valid_filename()) {
			fail("a picture's name is letters, digits, - and _, not " + name);
			return;
		}
		now->convert(Image::FORMAT_RGB8);
		Dictionary result;
		result["same"] = name;
		if (!FileAccess::file_exists(path)) {
			DirAccess::make_dir_recursive_absolute("res://tests");
			const Error error = now->save_png(path);
			if (error != OK) {
				fail(path + String(": ") + UtilityFunctions::error_string(error));
				return;
			}
			result["saved"] = path.trim_prefix("res://");
			results.push_back(result);
			return;
		}
		Ref<Image> then;
		then.instantiate();
		if (then->load_png_from_buffer(FileAccess::get_file_as_bytes(path)) != OK) {
			fail(path + String(" is not a png"));
			return;
		}
		then->convert(Image::FORMAT_RGB8);
		const Vector2i whole = now->get_size();
		if (Math::abs(whole.x * then->get_height() - whole.y * then->get_width()) > 2 * MAX(whole.x, whole.y)) {
			fail(vformat("the window is %d by %d, and %s was made in one of another shape", whole.x, whole.y, path.trim_prefix("res://")));
			return;
		}
		const int wide = MIN(320, whole.x), high = MAX(1, whole.y * wide / whole.x), cells = 16;
		now->resize(wide, high, Image::INTERPOLATE_LANCZOS);
		then->resize(wide, high, Image::INTERPOLATE_LANCZOS);
		const PackedByteArray p = then->get_data(), q = now->get_data();
		Ref<Image> where = Image::create_empty(wide, high, false, Image::FORMAT_RGB8);
		std::vector<int> much(cells * cells);
		int64_t count = 0;
		Rect2i box;
		for (int y = 0; y < high; y++) {
			for (int x = 0; x < wide; x++) {
				const int64_t i = (int64_t(y) * wide + x) * 3;
				const float r = float(p[i]) - q[i], g = float(p[i + 1]) - q[i + 1], b = float(p[i + 2]) - q[i + 2];
				const float bright = 0.299f * r + 0.587f * g + 0.114f * b, warm = 0.596f * r - 0.274f * g - 0.322f * b, green = 0.211f * r - 0.523f * g + 0.311f * b;
				const bool differs = 0.5053f * bright * bright + 0.299f * warm * warm + 0.1957f * green * green > 35215 * 0.1f * 0.1f;
				const float grey = (q[i] + q[i + 1] + q[i + 2]) / 765.0f * 0.3f;
				where->set_pixel(x, y, differs ? Color(1, 0, 0) : Color(grey, grey, grey));
				if (differs) {
					box = count++ == 0 ? Rect2i(x, y, 1, 1) : box.merge(Rect2i(x, y, 1, 1));
					much[y * cells / high * cells + x * cells / wide]++;
				}
			}
		}
		const double part = double(count) / (int64_t(wide) * high), most = step.get("far", 0.01);
		if (part <= most) {
			result["ok"] = true;
			result["differs"] = String::num(part * 100, 2) + "%";
			results.push_back(result);
			return;
		}
		Ref<Image> all = Image::create_empty(wide * 3 + 12, high, false, Image::FORMAT_RGB8);
		const Rect2i each(0, 0, wide, high);
		all->blit_rect(then, each, Vector2i());
		all->blit_rect(now, each, Vector2i(wide + 6, 0));
		all->blit_rect(where, each, Vector2i((wide + 6) * 2, 0));
		all->save_png("res://.command/differs.png");
		const int at = int(std::max_element(much.begin(), much.end()) - much.begin());
		const double up = 1.0 * whole.x / wide;
		fail(vformat("the picture is not as %s: %.1f%% of it differs (at most %.1f%%), all of it within [%d,%d] to [%d,%d] and most about [%d,%d]. Then, now and where: .command/differs.png. If it is right now, delete %s and play this again",
				path.trim_prefix("res://"), part * 100, most * 100, int(box.position.x * up), int(box.position.y * up), int(box.get_end().x * up), int(box.get_end().y * up),
				int((at % cells + 0.5) * whole.x / cells), int((at / cells + 0.5) * whole.y / cells), path.trim_prefix("res://")));
	}

	// A person playing presses F1 to tell the AI something: to ces itself, in a window that no game can write in. The game stands still
	// till they come back to it, or press F1 again.
	void notes() {
		const bool down = Input::get_singleton()->is_physical_key_pressed(KEY_F1);
		const bool pressed = down && !note_key;
		note_key = down;
		if (noting) {
			const bool here = get_root()->has_focus();
			note_away = note_away || !here;
			if (pressed || (here && note_away)) {
				noting = false;
				set_pause(note_paused);
			}
		} else if (pressed) {
			const Ref<Image> image = shot(960);
			if (image.is_valid()) {
				image->save_png("res://.command/note.png");
			}
			note_paused = is_paused();
			set_pause(true);
			noting = true;
			note_away = false;
			UtilityFunctions::print("ces hears a person");
		}
	}

	Dictionary look(const Dictionary &options) {
		Dictionary result;
		if (DisplayServer::get_singleton()->get_name() == "headless") {
			result["error"] = "no picture: the game runs headless";
			return result;
		}
		Ref<Image> image;
		if (film.is_empty()) {
			image = shot(options.get("width", 960));
			if (image.is_valid()) {
				screen(image);
			}
		} else {
			// side by side, three across
			const Ref<Image> first = film[0];
			const Vector2i one = first->get_size();
			const Vector2i pitch = one + Vector2i(6, 6);
			image = Image::create_empty(pitch.x * 3 - 6, pitch.y * ((film.size() + 2) / 3) - 6, false, first->get_format());
			image->fill(Color(1, 0, 1));
			for (int i = 0; i < film.size(); i++) {
				image->blit_rect(film[i], Rect2i(Vector2i(), one), Vector2i(i % 3 * pitch.x, i / 3 * pitch.y));
			}
		}
		if (image.is_null()) {
			result["error"] = "no picture yet";
			return result;
		}
		if (film.is_empty()) {
			image_scale = Vector2(get_root()->get_size()) / Vector2(image->get_size());
		}
		film.clear();
		const Error error = image->save_png(options["path"]);
		if (error != OK) {
			result["error"] = UtilityFunctions::error_string(error);
			return result;
		}
		Array size;
		size.push_back(image->get_width());
		size.push_back(image->get_height());
		result["size"] = size;
		return result;
	}

	String state(const Dictionary &options) {
		Node *start = get_current_scene();
		if (start == nullptr) {
			return "no scene is running";
		}
		const String path = options.get("path", "");
		whole = !path.is_empty();
		if (whole) {
			start = start->get_node_or_null(path);
			if (start == nullptr) {
				return "no node at " + path;
			}
		}
		PackedStringArray lines;
		describe(start, 0, options.get("depth", 6), lines);
		PackedStringArray wrong = command_audit(start);
		if (!whole) {
			for (const auto &[which, what] : command_screen(this, false, Ref<Image>())) {
				wrong.push_back(what);
			}
		}
		if (!wrong.is_empty()) {
			lines.push_back("perhaps wrong:");
			for (const String &one : wrong) {
				lines.push_back("  " + one);
			}
		}
		return String("\n").join(lines);
	}

	// A value in few words.
	static String brief(const Variant &value) {
		switch (value.get_type()) {
			case Variant::FLOAT:
				return String::num(value, 3);
			case Variant::VECTOR2:
				return Variant(Vector2(value).snappedf(0.001)).stringify();
			case Variant::VECTOR3:
				return Variant(Vector3(value).snappedf(0.001)).stringify();
			default:
				break;
		}
		if (value.get_type() == Variant::OBJECT) {
			const Object *thing = value;
			const Node *node = Object::cast_to<Node>(thing);
			return thing == nullptr ? String("none") : (node ? String(node->get_name()) : thing->get_class());
		}
		if (value.get_type() >= Variant::ARRAY || value.get_type() == Variant::DICTIONARY) {
			const int64_t size = const_cast<Variant &>(value).call("size");
			if (size > 4) {
				return "[" + String::num_int64(size) + " things]";
			}
		}
		const String text = value.stringify();
		return text.length() > 60 ? text.left(57) + "..." : text;
	}

	void describe(Node *node, int level, int depth, PackedStringArray &lines) {
		if (lines.size() >= 200) {
			if (lines.size() == 200) {
				lines.push_back("... more: ask for a path inside");
			}
			return;
		}
		const String name = node->get_name();
		String text = String("  ").repeat(level) + (name.begins_with("@") ? node->get_class() : name + String(" (") + node->get_class() + ")");
		const Ref<Script> script = node->get_script();
		const bool scripted = script.is_valid();
		const bool part = scripted && script->get_path().begins_with("res://.godot/parts/"); // one of the engine's
		if (scripted) {
			text += " " + (part ? script->get_path().get_file().get_basename() : script->get_path().trim_prefix("res://"));
		}
		const TypedArray<Dictionary> list = node->get_property_list();
		PackedStringArray names;
		for (int i = 0; i < list.size(); i++) {
			names.push_back(Dictionary(list[i])["name"]);
		}
		for (const char *property : { "position", "velocity", "linear_velocity", "text" }) {
			if (names.has(property) && (node->get(property).booleanize() || node->get(property).get_type() == Variant::STRING)) { // not (0, 0, 0)
				text += String(" ") + property + "=" + brief(node->get(property));
			}
		}
		if ((Object::cast_to<CanvasItem>(node) || Object::cast_to<Node3D>(node)) && !part && !Object::cast_to<Camera3D>(node)) {
			Vector2 where;
			const String trouble = place(node, where);
			where = (where / image_scale).round();
			text += trouble.is_empty() ? " at [" + String::num_int64(where.x) + "," + String::num_int64(where.y) + "]" : " " + trouble;
		}
		for (int i = 0; scripted && i < list.size(); i++) {
			const Dictionary property = list[i];
			if ((int64_t(property["usage"]) & PROPERTY_USAGE_SCRIPT_VARIABLE) && !(part && String(property["name"]).begins_with("_"))) {
				text += " " + String(property["name"]) + "=" + brief(node->get(property["name"]));
			}
		}
		lines.push_back(text);
		// of many alike (nothing asked for in them), two
		const auto kind = [](Node *one) {
			const String name = one->get_name();
			return Ref<Script>(one->get_script()).is_valid() ? String() : one->get_class() + (name.begins_with("@") ? String() : " " + name.rstrip("0123456789"));
		};
		HashMap<String, int> many, told;
		for (int i = 0; i < node->get_child_count(); i++) {
			many[kind(node->get_child(i))]++;
		}
		for (int i = 0; level < depth && !part && i < node->get_child_count(); i++) {
			Node *child = node->get_child(i);
			const String of = kind(child);
			const int which = told[of]++;
			if (whole || of.is_empty() || many[of] <= 4 || which < 2) {
				describe(child, level + 1, depth, lines);
			} else if (which == 2) {
				lines.push_back(String("  ").repeat(level + 1) + "... and " + String::num_int64(many[of] - 2) + " more like it (`path` " + (level == 0 ? String(".") : String(node->get_name())) + " for all)");
			}
		}
	}
	bool whole = false; // each of what is alike

	// What most of a frame's time goes to, and what to do about it.
	String limit(double whole, size_t frames) const {
		const double physics = took.physics / frames, scripts = took.scripts / frames, drawing = took.drawing / frames, gpu = took.gpu / frames;
		const double most = MAX(MAX(physics, scripts), MAX(drawing, gpu));
		if (most <= 0) {
			return "not known";
		}
		String text = most == gpu ? "the picture (GPU): fewer pixels covered by see-through things, fewer lights with shadows, simpler shaders" :
				most == physics ? "physics and _physics_process" :
				most == scripts ? "scripts, in _process" :
				"telling the GPU what to draw: many copies of one model belong in a CommandCrowd or MultiMesh";
		text += vformat(" (ms: physics %.1f, scripts %.1f, draw calls %.1f, GPU %.1f)", physics, scripts, drawing, gpu);
		return (whole < 8.0 ? "nothing: it holds 120 frames a second here. Most time goes to " : whole < 16.0 ? "it holds 60 frames a second here, not 120: " : "too slow for 60 frames a second here: ") + text;
	}

	// The graphics card's programs made in the middle of a frame, so far.
	static int64_t pipelines() {
		Performance *of = Performance::get_singleton();
		return command_draw_pipelines() + int64_t(of->get_monitor(Performance::PIPELINE_COMPILATIONS_SURFACE)) + int64_t(of->get_monitor(Performance::PIPELINE_COMPILATIONS_MESH));
	}

	// After Command's scripts/check-battle-freezes.sh: no average shows a game that stops now and then.
	String frozen() const {
		String text = String::num_int64(freezes.size()) + " frames took over 50 ms, which a person sees as a stop:";
		for (size_t i = 0; i < freezes.size() && i < 3; i++) {
			const Freeze &one = freezes[i];
			text += " frame " + String::num_int64(one.frame) + " " + String::num(one.ms, 0) + " ms" + (one.made > 0 ? " (something was seen for the first time)" : "") + (i + 1 < freezes.size() && i < 2 ? "," : "");
		}
		return text + ". Make what is costly before play begins, or a little each frame";
	}

	Dictionary profile() {
		std::vector<double> each;
		double sum = 0;
		for (size_t i = 1; i < times.size(); i++) {
			each.push_back((times[i] - times[i - 1]) / 1000.0);
			sum += each.back();
		}
		std::sort(each.begin(), each.end());
		const auto round = [](double value, double to) { return UtilityFunctions::snappedf(value, to); };
		Performance *performance = Performance::get_singleton();
		Dictionary found;
		found["frames"] = int64_t(each.size());
		found["graph"] = CommandDrawing::graph();
		found["mean_ms"] = round(sum / each.size(), 0.01);
		found["p99_ms"] = round(each[size_t(each.size() * 0.99)], 0.01);
		found["worst_ms"] = round(each.back(), 0.01);
		if (!freezes.empty()) {
			found["freezes"] = frozen();
		}
		found["draw_calls"] = performance->get_monitor(Performance::RENDER_TOTAL_DRAW_CALLS_IN_FRAME);
		found["limit"] = limit(sum / each.size(), MAX(size_t(1), each.size() - 2));
		found["nodes"] = performance->get_monitor(Performance::OBJECT_NODE_COUNT);
		found["memory_mb"] = round(performance->get_monitor(Performance::MEMORY_STATIC) / 1048576.0, 0.1);
		Dictionary result;
		result["profile"] = found;
		return result;
	}

	// While a person plays: a script that changed, changes in the game, which goes on.
	HashMap<String, uint64_t> saved;

	void refresh(const String &folder = "res://") {
		for (const String &name : DirAccess::get_directories_at(folder)) {
			if (!name.begins_with(".")) {
				refresh(folder.path_join(name));
			}
		}
		for (const String &name : DirAccess::get_files_at(folder)) {
			const String path = folder.path_join(name);
			if (name.get_extension() != "gd" || !ResourceLoader::get_singleton()->has_cached(path)) {
				continue;
			}
			const uint64_t time = FileAccess::get_modified_time(path);
			if (saved.has(path) && saved[path] != time) {
				const Ref<GDScript> script = ResourceLoader::get_singleton()->load(path);
				script->set_source_code(FileAccess::get_file_as_string(path));
				if (script->reload(true) == OK) {
					UtilityFunctions::print("changed while it ran: ", path);
				}
			}
			saved[path] = time;
		}
	}

	// What a scene's own lines get wrong: kinds of nodes that are not (the engine tells), signals and functions that are not.
	static void look_over(const Ref<PackedScene> &scene, const String &path) {
		Node *top = scene->instantiate();
		if (top == nullptr) {
			UtilityFunctions::printerr("ERROR: " + path + " cannot be made");
			return;
		}
		Object *state = scene->call("get_state");
		const int64_t count = state->call("get_connection_count");
		for (int64_t i = 0; i < count; i++) {
			Node *from = top->get_node_or_null(state->call("get_connection_source", i)), *to = top->get_node_or_null(state->call("get_connection_target", i));
			const String signal = state->call("get_connection_signal", i), method = state->call("get_connection_method", i);
			if (from != nullptr && !from->has_signal(signal)) {
				UtilityFunctions::printerr("ERROR: " + path + ": " + String(from->get_name()) + " has no signal " + signal);
			}
			if (to != nullptr && !to->has_method(method)) {
				UtilityFunctions::printerr("ERROR: " + path + ": " + String(to->get_name()) + " has no function " + method + ", which the signal " + signal + " is to call");
			}
		}
		memdelete(top);
	}

	// Loads every script, scene, resource and shader; what is wrong is printed by the engine.
	static Dictionary check() {
		int64_t count = 0;
		Array bad;
		PackedStringArray folders;
		folders.push_back("res://");
		const PackedStringArray kinds = String("gd,tscn,scn,tres,res,gdshader,js").split(",");
		while (!folders.is_empty()) {
			const String folder = folders[folders.size() - 1];
			folders.remove_at(folders.size() - 1);
			for (const String &name : DirAccess::get_directories_at(folder)) {
				if (!name.begins_with(".")) {
					folders.push_back(folder.path_join(name));
				}
			}
			for (const String &name : DirAccess::get_files_at(folder)) {
				if (!kinds.has(name.get_extension())) {
					continue;
				}
				count++;
				const String path = folder.path_join(name);
				if (name.get_extension() == "js") {
					const String wrong = command_check_js(path);
					if (!wrong.is_empty()) {
						UtilityFunctions::printerr("SCRIPT ERROR: " + wrong);
						bad.push_back(path);
					}
					continue;
				}
				const Ref<Resource> loaded = ResourceLoader::get_singleton()->load(path);
				const Ref<GDScript> script = loaded;
				const Ref<Shader> shader = loaded;
				if (shader.is_valid()) {
					UtilityFunctions::printerr("ces looks at ", path);
					shader->get_rid(); // (compiles it)
				}
				const Ref<PackedScene> scene = loaded;
				if (scene.is_valid()) {
					look_over(scene, path);
				}
				if (loaded.is_null() || (script.is_valid() && !script->can_instantiate() && !script->is_abstract())) {
					bad.push_back(path);
				}
			}
		}
		Dictionary result;
		result["files"] = count;
		result["bad"] = bad;
		return result;
	}
};

void Ear::call(const Variant **with, int count, Variant &, GDExtensionCallError &error) const {
	error.error = GDEXTENSION_CALL_OK;
	PackedStringArray said;
	for (int i = 0; i < count; i++) {
		said.push_back(CommandDriver::brief(*with[i]));
	}
	heard(said.is_empty() ? String("fired") : "(" + String(", ").join(said) + ")");
}

void register_command_driver() {
	// the engine ends when ces does, or lets go of it, however stuck the game is: ces holds the other end of its stdin
	if (std::getenv("COMMAND_PORT") != nullptr || std::getenv("COMMAND_JOB") != nullptr) {
		std::thread([] {
#ifdef __linux__
			// A blocked fgetc holds the stream lock that glibc takes on exit.
			char byte;
			ssize_t count;
			do {
				count = ::read(STDIN_FILENO, &byte, 1);
			} while (count > 0 || (count < 0 && errno == EINTR));
#else
			while (std::fgetc(stdin) != EOF) {
			}
#endif
			std::_Exit(1);
		}).detach();
	}
	GDREGISTER_CLASS(CommandDriver);
}
