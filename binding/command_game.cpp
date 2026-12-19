// A game written in JavaScript (../script): this runs its rules sixty times a second, shows what they show, and gives them the keys.
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/capsule_mesh.hpp>
#include <godot_cpp/classes/cylinder_mesh.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_map.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include "command_again.h"
#include "command_surface.h"

#include <map>
#include <vector>

using namespace godot;

struct Held;
struct Kept;
struct Shown {
	const char *what;
	size_t length;
	const float *points;
	size_t point_numbers;
	const uint32_t *corners;
	size_t corner_count;
};
extern "C" {
Held *cg_new();
void cg_free(Held *);
void cg_file(Held *, const char *name, size_t name_length, const char *text, size_t length);
bool cg_start(Held *);
Kept *cg_keep(const Held *);
void cg_go_back(const Held *, const Kept *);
void cg_forget(Kept *);
bool cg_step(Held *, double seconds, const char *held, size_t held_length, const char *pressed, size_t pressed_length);
bool cg_eval(Held *, const char *code, size_t length);
bool cg_check(Held *, const char *name, size_t name_length, const char *text, size_t length);
const char *cg_said(const Held *, size_t *length);
bool cg_next(Held *, Shown *out);
float *cg_places(const Held *, size_t *count);
}

static String said(const Held *held) {
	size_t length;
	const char *text = cg_said(held, &length);
	return String::utf8(text, length);
}

String command_check_js(const String &path) {
	Held *held = cg_new();
	const CharString name = path.trim_prefix("res://").utf8(), text = FileAccess::get_file_as_string(path).utf8();
	const bool good = cg_check(held, name.get_data(), name.length(), text.get_data(), text.length());
	const String wrong = good ? String() : said(held);
	cg_free(held);
	return wrong;
}

class CommandGame : public Node3D, public CommandKept {
	GDCLASS(CommandGame, Node3D);

	Held *game = cg_new();
	bool running = false;
	std::vector<Node3D *> nodes;
	std::vector<Transform3D> places; // the nodes'
	CommandGlide glide; // by node
	Camera3D *camera = nullptr;
	DirectionalLight3D *sun = nullptr;
	WorldEnvironment *air = nullptr;
	std::map<int, std::pair<RID, int>> skeletons; // by node: the bones it is posed by, and how many
	Dictionary surfaces, sounds, going; // by name: materials, sounds, and what plays on and on
	Node *blasts = nullptr;
	Label *words = nullptr;
	Label *message = nullptr;
	String told; // the last thing that went wrong
	Node *online = nullptr; // a CommandOnline, when others play too
	String looking; // who looks for a game to join
	Dictionary gave; // the keys the others were told of last

	static Vector3 three(const Variant &value, const Vector3 &other) {
		const Array list = value.get_type() == Variant::ARRAY ? Array(value) : Array();
		return list.size() < 3 ? other : Vector3(list[0], list[1], list[2]);
	}
	static Color colour(const Variant &value, const Color &other) {
		const Array list = value.get_type() == Variant::ARRAY ? Array(value) : Array();
		return list.size() < 3 ? other : Color(list[0], list[1], list[2], list.size() > 3 ? float(list[3]) : 1.0f);
	}
	// A number, or another where there is none.
	static double number(const Dictionary &of, const char *name, double other) {
		const Variant value = of.get(name, Variant());
		return value.get_type() == Variant::FLOAT || value.get_type() == Variant::INT ? double(value) : other;
	}

	void hand(const String &name, const String &text) {
		const CharString n = name.utf8(), t = text.utf8();
		cg_file(game, n.get_data(), n.length(), t.get_data(), t.length());
	}
	void hand_folder(const String &folder) {
		for (const String &name : DirAccess::get_directories_at(folder)) {
			if (!name.begins_with(".") && name != "build" && name != "tests") {
				hand_folder(folder.path_join(name));
			}
		}
		for (const String &name : DirAccess::get_files_at(folder)) {
			if (name.get_extension() == "js" || name == "scene.json") {
				const String path = folder.path_join(name);
				hand(path.trim_prefix("res://"), FileAccess::get_file_as_string(path));
			}
		}
	}

	void wrong(const String &text) {
		UtilityFunctions::printerr("SCRIPT ERROR: " + text);
	}

	Ref<BaseMaterial3D> paint(const Variant &given) {
		const Dictionary paint = given.get_type() == Variant::DICTIONARY ? Dictionary(given) : Dictionary();
		const Color color = colour(paint.get("color", Variant()), Color(1, 1, 1));
		const String surface = paint.get("surface", String());
		if (!surface.is_empty()) {
			const String key = JSON::stringify(Array::make(surface, paint.get("color", Variant()), paint.get("worn", Variant()), paint.get("seed", Variant())));
			if (!surfaces.has(key)) {
				surfaces[key] = CommandSurface::make(surface, colour(paint.get("color", Variant()), Color(0, 0, 0, 0)), number(paint, "worn", 0.3), number(paint, "seed", 1));
			}
			const Ref<BaseMaterial3D> made = surfaces[key];
			if (made.is_valid()) {
				return made->duplicate();
			}
		}
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_albedo(color);
		material->set_roughness(number(paint, "roughness", 0.8));
		material->set_metallic(number(paint, "metal", 0));
		if (color.a < 1) {
			material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		}
		const double glow = number(paint, "glow", 0);
		if (glow > 0) {
			material->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
			material->set_emission(color);
			material->set_emission_energy_multiplier(glow);
		}
		return material;
	}

	Node3D *node(int id, const String &name) {
		if (id >= int(nodes.size())) {
			nodes.resize(id + 1, nullptr);
			places.resize(id + 1);
		}
		if (nodes[id] == nullptr) {
			nodes[id] = memnew(Node3D);
			nodes[id]->set_name(name);
			add_child(nodes[id]);
		}
		return nodes[id];
	}
	MeshInstance3D *put(int id, const String &name, const Ref<Mesh> &mesh, const Ref<Material> &material) {
		MeshInstance3D *part = memnew(MeshInstance3D);
		part->set_mesh(mesh);
		part->set_material_override(material);
		node(id, name)->add_child(part);
		return part;
	}

	void show(const Dictionary &what) {
		const Variant lamp = what.get("lamp", Variant());
		if (lamp.get_type() == Variant::ARRAY && Array(lamp).size() == 2) {
			OmniLight3D *light = memnew(OmniLight3D);
			light->set_param(Light3D::PARAM_ENERGY, Array(lamp)[0]);
			light->set_param(Light3D::PARAM_RANGE, Array(lamp)[1]);
			const Variant given = what.get("paint", Variant());
			light->set_color(colour(given.get_type() == Variant::DICTIONARY ? Dictionary(given).get("color", Variant()) : Variant(), Color(1, 1, 1)));
			node(what["id"], what["name"])->add_child(light);
			return;
		}
		Ref<Mesh> mesh;
		const Variant box = what.get("box", Variant()), ball = what.get("ball", Variant()), pill = what.get("pill", Variant()), cone = what.get("cone", Variant());
		if (box.get_type() == Variant::ARRAY) {
			Ref<BoxMesh> made;
			made.instantiate();
			made->set_size(three(box, Vector3(1, 1, 1)));
			mesh = made;
		} else if (pill.get_type() == Variant::ARRAY && Array(pill).size() == 2) {
			Ref<CapsuleMesh> made;
			made.instantiate();
			made->set_radius(Array(pill)[0]);
			made->set_height(Array(pill)[1]);
			mesh = made;
		} else if (cone.get_type() == Variant::ARRAY && Array(cone).size() == 2) {
			Ref<CylinderMesh> made;
			made.instantiate();
			made->set_top_radius(0);
			made->set_bottom_radius(Array(cone)[0]);
			made->set_height(Array(cone)[1]);
			mesh = made;
		} else {
			const double radius = ball.get_type() == Variant::NIL ? 0.5 : double(ball);
			Ref<SphereMesh> made;
			made.instantiate();
			made->set_radius(radius);
			made->set_height(radius * 2);
			mesh = made;
		}
		put(what["id"], what["name"], mesh, paint(what.get("paint", Variant())));
	}

	void show_mesh(const Dictionary &what, const Shown &given) {
		const int id = what["id"];
		node(id, what["name"]);
		const size_t count = int64_t(what["count"]);
		const bool normals = what["normals"], colours = what["colours"], skinned = what["skinned"];
		if (count == 0 || given.corner_count < 3 || given.point_numbers < count * (3 + normals * 3 + colours * 3 + skinned * 8)) {
			return;
		}
		const float *from = given.points;
		const auto threes = [&]() {
			PackedVector3Array list;
			list.resize(count);
			std::copy(from, from + count * 3, reinterpret_cast<float *>(list.ptrw()));
			from += count * 3;
			return list;
		};
		const PackedVector3Array points = threes();
		PackedVector3Array ways;
		PackedInt32Array corners;
		corners.resize(given.corner_count / 3 * 3);
		int32_t *corner = corners.ptrw();
		for (int64_t i = 0; i < corners.size(); i += 3) {
			const uint32_t a = given.corners[i], b = given.corners[i + 1], c = given.corners[i + 2];
			if (a >= count || b >= count || c >= count) {
				wrong(String("a mesh's corner is not one of its points: ") + String(what["name"]));
				return;
			}
			corner[i] = a; // the engine has them the other way round
			corner[i + 1] = c;
			corner[i + 2] = b;
		}
		if (normals) {
			ways = threes();
		} else {
			ways.resize(count);
			Vector3 *way = ways.ptrw();
			for (int64_t i = 0; i < corners.size(); i += 3) {
				const int32_t a = corner[i], b = corner[i + 2], c = corner[i + 1];
				const Vector3 out = (points[b] - points[a]).cross(points[c] - points[a]);
				way[a] += out;
				way[b] += out;
				way[c] += out;
			}
			for (size_t i = 0; i < count; i++) {
				way[i] = way[i].normalized();
			}
		}
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = points;
		arrays[Mesh::ARRAY_NORMAL] = ways;
		arrays[Mesh::ARRAY_INDEX] = corners;
		const Ref<BaseMaterial3D> material = paint(what.get("paint", Variant()));
		if (colours) {
			PackedColorArray tints;
			tints.resize(count);
			for (size_t i = 0; i < count; i++, from += 3) {
				tints[i] = Color(from[0], from[1], from[2]);
			}
			arrays[Mesh::ARRAY_COLOR] = tints;
			material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
			material->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
		}
		if (skinned) {
			PackedInt32Array bones;
			PackedFloat32Array weights;
			bones.resize(count * 4);
			weights.resize(count * 4);
			for (size_t i = 0; i < count * 4; i++) {
				bones[i] = int(from[i]);
				weights[i] = from[count * 4 + i];
			}
			arrays[Mesh::ARRAY_BONES] = bones;
			arrays[Mesh::ARRAY_WEIGHTS] = weights;
		}
		Ref<ArrayMesh> mesh;
		mesh.instantiate();
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		MeshInstance3D *part = put(id, what["name"], mesh, material);
		if (skinned) {
			part->set_extra_cull_margin(2); // its limbs reach out of its resting shape
			if (const auto found = skeletons.find(id); found != skeletons.end()) {
				RenderingServer::get_singleton()->instance_attach_skeleton(part->get_instance(), found->second.first);
			}
		}
	}

	// Many of a thing, at places: x, y, z, degrees round, size.
	void copy(int id, const Shown &given) {
		const size_t count = given.point_numbers / 5;
		if (size_t(id) >= nodes.size() || nodes[id] == nullptr) {
			return;
		}
		const TypedArray<Node> parts = nodes[id]->get_children();
		for (int64_t k = 0; k < parts.size(); k++) {
			MeshInstance3D *part = Object::cast_to<MeshInstance3D>(parts[k]);
			if (part == nullptr) {
				continue;
			}
			Ref<MultiMesh> many;
			many.instantiate();
			many->set_transform_format(MultiMesh::TRANSFORM_3D);
			many->set_mesh(part->get_mesh());
			many->set_instance_count(count);
			for (size_t i = 0; i < count; i++) {
				const float *p = given.points + i * 5;
				many->set_instance_transform(i, Transform3D(Basis(Vector3(0, 1, 0), Math::deg_to_rad(p[3])).scaled(Vector3(p[4], p[4], p[4])), Vector3(p[0], p[1], p[2])));
			}
			MultiMeshInstance3D *shown = memnew(MultiMeshInstance3D);
			shown->set_multimesh(many);
			shown->set_material_override(part->get_material_override());
			nodes[id]->add_child(shown);
			part->queue_free();
		}
	}

	void drop_bones(int id) {
		if (const auto found = skeletons.find(id); found != skeletons.end()) {
			RenderingServer::get_singleton()->free_rid(found->second.first);
			skeletons.erase(found);
		}
	}
	void drop(int id) {
		drop_bones(id);
		if (id >= 0 && id < int(nodes.size()) && nodes[id] != nullptr) {
			remove_child(nodes[id]); // its name is free at once
			nodes[id]->queue_free();
			nodes[id] = nullptr;
			glide.forget(id);
		}
	}
	void pose(int id, const Shown &given) {
		const auto found = skeletons.find(id);
		if (found == skeletons.end()) {
			return;
		}
		const int bones = MIN(found->second.second, int(given.point_numbers / 7));
		for (int b = 0; b < bones; b++) {
			const float *f = given.points + b * 7;
			RenderingServer::get_singleton()->skeleton_bone_set_transform(found->second.first, b,
					Transform3D(Basis(Quaternion(f[3], f[4], f[5], f[6]).normalized()), Vector3(f[0], f[1], f[2])));
		}
	}

	void hear(const Dictionary &what, const Shown &given) {
		PackedByteArray data;
		data.resize(given.point_numbers * 2);
		for (size_t i = 0; i < given.point_numbers; i++) {
			data.encode_s16(i * 2, int(Math::round(CLAMP(given.points[i], -1.0f, 1.0f) * 32767.0f)));
		}
		Ref<AudioStreamWAV> wav;
		wav.instantiate();
		wav->set_name(what["name"]);
		wav->set_format(AudioStreamWAV::FORMAT_16_BITS);
		wav->set_mix_rate(44100);
		wav->set_data(data);
		if (bool(what["again"])) {
			wav->set_loop_mode(AudioStreamWAV::LOOP_FORWARD);
			wav->set_loop_end(given.point_numbers);
		}
		sounds[what["name"]] = wav;
	}
	void play(const Dictionary &what) {
		const String name = what["name"];
		const Ref<AudioStreamWAV> wav = sounds.get(name, Variant());
		if (wav.is_null()) {
			return;
		}
		const bool again = wav->get_loop_mode() != AudioStreamWAV::LOOP_DISABLED;
		if (again && going.has(name)) {
			return; // it goes on already
		}
		const Variant at = what.get("at", Variant());
		const String sound = "sound " + name;
		if (command_before(sound, three(at, Vector3())) >= 0) {
			return;
		}
		command_now(sound, three(at, Vector3()), 1);
		const double loud = UtilityFunctions::linear_to_db(MAX(number(what, "volume", 1), 0.0001)), pitch = MAX(number(what, "pitch", 1), 0.01);
		Node *player;
		const auto start = [&](auto *one) {
			one->set_name(name);
			one->set_stream(wav);
			one->set_volume_db(loud);
			one->set_pitch_scale(pitch);
			add_child(one);
			one->connect("finished", Callable(one, "queue_free"));
			one->play();
			player = one;
		};
		if (at.get_type() == Variant::ARRAY) {
			AudioStreamPlayer3D *one = memnew(AudioStreamPlayer3D);
			one->set_position(three(at, Vector3()));
			one->set_unit_size(12);
			start(one);
		} else {
			start(memnew(AudioStreamPlayer));
		}
		if (again) {
			going[name] = player;
		}
	}
	void stop(const String &name) {
		if (going.has(name)) {
			Object::cast_to<Node>(going[name])->queue_free();
			going.erase(name);
		}
	}
	void burst(const Dictionary &what) {
		if (blasts == nullptr) {
			blasts = Object::cast_to<Node>(ClassDB::instantiate("CommandBlasts"));
			if (blasts == nullptr) {
				return;
			}
			add_child(blasts);
		}
		blasts->call("play", what["name"], three(what["at"], Vector3()), Vector3(0, 1, 0), number(what, "size", 1));
	}

	void sky(const Dictionary &what) {
		const Ref<Environment> all = air->get_environment();
		all->set_background(Environment::BG_COLOR);
		all->set_bg_color(colour(what.get("back", Variant()), Color(0.62, 0.78, 0.92)));
		all->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
		all->set_ambient_light_color(colour(what.get("ambient", Variant()), Color(0.75, 0.82, 0.95)));
		all->set_ambient_light_energy(number(what, "ambientEnergy", 0.5));
		all->set_tonemapper(bool(what.get("filmed", false)) ? Environment::TONE_MAPPER_FILMIC : Environment::TONE_MAPPER_LINEAR);
		sun->set_color(colour(what.get("sun", Variant()), Color(1, 1, 1)));
		sun->set_param(Light3D::PARAM_ENERGY, number(what, "sunEnergy", 1));
		sun->set_shadow(true);
		sun->set_rotation_degrees(Vector3(number(what, "tip", -45), number(what, "round", 40), 0));
	}

	Label *label(CanvasLayer *over, int size) {
		Label *made = memnew(Label);
		made->add_theme_font_size_override("font_size", size);
		made->add_theme_constant_override("outline_size", size / 4);
		made->add_theme_color_override("font_outline_color", Color(0, 0, 0));
		over->add_child(made);
		return made;
	}

	void show_all() {
		Shown given;
		while (cg_next(game, &given)) {
			const Variant parsed = JSON::parse_string(String::utf8(given.what, given.length));
			if (parsed.get_type() != Variant::DICTIONARY) {
				continue;
			}
			const Dictionary what = parsed;
			const String act = what["do"];
			if (act == "show") {
				show(what);
			} else if (act == "mesh") {
				show_mesh(what, given);
			} else if (act == "copies") {
				copy(what["id"], given);
			} else if (act == "bones") {
				const RID bones = RenderingServer::get_singleton()->skeleton_create();
				RenderingServer::get_singleton()->skeleton_allocate_data(bones, what["bones"]);
				skeletons[what["id"]] = { bones, int(what["bones"]) };
			} else if (act == "pose") {
				pose(what["id"], given);
			} else if (act == "sound") {
				hear(what, given);
			} else if (act == "play") {
				play(what);
			} else if (act == "stop") {
				stop(what["name"]);
			} else if (act == "burst") {
				burst(what);
			} else if (act == "remove") {
				drop(what["id"]);
			} else if (act == "meet") {
				meet(what);
			} else if (act == "look") {
				const Vector3 from = three(what["from"], Vector3(0, 5, 10)), to = three(what["to"], Vector3());
				if (!from.is_equal_approx(to)) {
					const bool down = Math::abs((to - from).normalized().y) > 0.999f;
					camera->look_at_from_position(from, to, down ? Vector3(0, 0, -1) : Vector3(0, 1, 0));
				}
			} else if (act == "words") {
				words->set_text(what["text"]);
			} else if (act == "message") {
				message->set_text(what["text"]);
			} else if (act == "sky") {
				sky(what);
			} else if (act == "keep") {
				const Ref<FileAccess> file = FileAccess::open("user://" + String(what["name"]).validate_filename() + ".save.json", FileAccess::WRITE);
				if (file.is_null() || !file->store_string(what["text"])) {
					wrong("could not keep the save " + String(what["name"]));
				}
			}
		}
		size_t count;
		float *place = cg_places(game, &count);
		for (size_t i = 0; place != nullptr && i < nodes.size() && i < count; i++) {
			float *p = place + i * 8;
			if (p[7] != 0 && nodes[i] != nullptr) {
				places[i] = Transform3D(Basis(Quaternion(p[3], p[4], p[5], p[6]).normalized()), Vector3(p[0], p[1], p[2]));
				nodes[i]->set_transform(glide.of(i, places[i]));
				p[7] = 0;
			}
		}
		show_gliding(glide.gliding());
	}
	void show_gliding(const std::vector<uint64_t> &ids) {
		for (const uint64_t id : ids) {
			if (id < nodes.size() && nodes[id] != nullptr) {
				nodes[id]->set_transform(glide.of(id, places[id]));
			}
		}
	}

	// ---- with others ----

	void meet(const Dictionary &what) {
		if (online != nullptr && bool(online->call("is_playing"))) {
			return;
		}
		if (online == nullptr) {
			const Ref<Resource> script = ResourceLoader::get_singleton()->load("res://.godot/parts/CommandOnline.gd");
			online = script.is_valid() ? Object::cast_to<Node>(script->call("new")) : nullptr;
			if (online == nullptr) {
				wrong("game.host(...) must be written out somewhere in the game's rules, for others to come");
				return;
			}
			add_child(online);
			online->call("run", callable_mp(this, &CommandGame::begin), callable_mp(this, &CommandGame::step), callable_mp(this, &CommandGame::get_hash), 60);
			online->connect("ended", callable_mp(this, &CommandGame::ended));
		}
		String why;
		if (what.has("host")) {
			why = online->call("host", what["host"]);
			if (why.is_empty()) {
				online->call("start");
			}
		} else if (!String(what["address"]).is_empty()) {
			why = online->call("join", what["join"], what["address"]);
		} else {
			looking = what["join"];
			why = online->call("look");
		}
		message->set_text(why);
	}
	void restart(const String &match) {
		for (size_t id = 0; id < nodes.size(); id++) {
			drop(int(id));
		}
		for (const Variant &name : going.keys()) {
			stop(name);
		}
		message->set_text("");
		hand("match", match);
		running = cg_start(game);
		if (!running) {
			wrong(said(game));
		}
		show_all();
	}
	void begin(const Dictionary &setup) {
		Dictionary match = setup.duplicate();
		match["me"] = online->get("me");
		gave.clear();
		restart(JSON::stringify(match));
	}
	void step(const Array &orders) {
		if (!command_in_step_again()) {
			const std::vector<uint64_t> were = glide.gliding();
			glide.fade();
			show_gliding(were);
		}
		const CharString all = JSON::stringify(orders).utf8();
		if (running && !cg_step(game, 1.0 / 60, all.get_data(), all.length(), "", 0)) {
			wrong(said(game));
		}
		show_all();
	}
	int64_t get_hash() const {
		cg_eval(game, "whole()", 7);
		return said(game).hash();
	}
	void ended(const String &why) {
		online->queue_free();
		online = nullptr;
		restart("");
		message->set_text(why);
	}

public:
	std::shared_ptr<void> keep() const override { return std::shared_ptr<Kept>(cg_keep(game), cg_forget); }
	void go_back(const void *to) override {
		if (to != nullptr) {
			glide.begin();
			for (size_t id = 0; id < nodes.size(); id++) {
				if (nodes[id] != nullptr) {
					glide.was(id, places[id]);
				}
			}
			cg_go_back(game, static_cast<const Kept *>(to));
			show_all();
		}
	}
	void settled() override {
		for (size_t id = 0; id < nodes.size(); id++) {
			if (nodes[id] != nullptr) {
				glide.is(id, places[id]);
			}
		}
		show_gliding(glide.gliding());
	}
	int64_t hash_now() const override { return get_hash(); }
	void tell_now(Dictionary &all, const String &at) const override {
		cg_eval(game, "whole()", 7);
		const Variant found = JSON::parse_string(said(game));
		if (found.get_type() == Variant::DICTIONARY) {
			all.merge(found);
		}
	}

	~CommandGame() {
		while (!skeletons.empty()) {
			drop_bones(skeletons.begin()->first);
		}
		cg_free(game);
	}

	void _ready() override {
		if (Engine::get_singleton()->is_editor_hint()) {
			return;
		}
		camera = memnew(Camera3D);
		sun = memnew(DirectionalLight3D);
		air = memnew(WorldEnvironment);
		Ref<Environment> all;
		all.instantiate();
		air->set_environment(all);
		CanvasLayer *over = memnew(CanvasLayer);
		for (Node *part : { static_cast<Node *>(camera), static_cast<Node *>(sun), static_cast<Node *>(air), static_cast<Node *>(over) }) {
			add_child(part);
		}
		camera->make_current();
		words = label(over, 24);
		words->set_position(Vector2(20, 14));
		message = label(over, 52);
		message->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
		message->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
		message->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
		hand_folder("res://");
		for (const String &name : DirAccess::get_files_at("user://")) {
			if (name.ends_with(".save.json")) {
				hand("save " + name.trim_suffix(".save.json"), FileAccess::get_file_as_string("user://" + name));
			}
		}
		running = cg_start(game);
		if (!running) {
			wrong(said(game));
			return;
		}
		show_all();
	}

	void _physics_process(double seconds) override {
		if (!running) {
			return;
		}
		Input *input = Input::get_singleton();
		const TypedArray<StringName> actions = InputMap::get_singleton()->get_actions();
		PackedStringArray held, pressed;
		for (int i = 0; i < actions.size(); i++) {
			const String name = actions[i];
			if (!name.begins_with("ui_")) {
				if (input->is_action_pressed(name)) {
					held.push_back(name);
				}
				if (input->is_action_just_pressed(name)) {
					pressed.push_back(name);
				}
			}
		}
		if (!looking.is_empty()) {
			const Array games = online->get("games");
			if (!games.is_empty()) {
				const Dictionary one = games[0];
				online->call("join", looking, one["address"], one["port"]);
				looking = String();
			}
		}
		if (online != nullptr && bool(online->call("is_playing"))) {
			Dictionary give;
			give["held"] = String(",").join(held);
			give["just"] = String(",").join(pressed);
			if (!pressed.is_empty() || give["held"] != gave.get("held", "")) {
				online->call("give", give);
				gave = give;
			}
			return;
		}
		const CharString keys = String(",").join(held).utf8(), just = String(",").join(pressed).utf8();
		if (!cg_step(game, seconds, keys.get_data(), keys.length(), just.get_data(), just.length())) {
			wrong(said(game));
		}
		show_all();
	}

	Variant eval_js(const String &code) {
		const CharString text = code.utf8();
		const bool good = cg_eval(game, text.get_data(), text.length());
		const String found = said(game);
		if (!good) {
			return "ERROR: " + found;
		}
		show_all();
		const Variant value = JSON::parse_string(found);
		return value.get_type() == Variant::ARRAY || value.get_type() == Variant::DICTIONARY ? Variant(found) : value;
	}

protected:
	static void _bind_methods() { ClassDB::bind_method(D_METHOD("eval_js", "code"), &CommandGame::eval_js); }
};

void register_command_game() {
	GDREGISTER_CLASS(CommandGame);
}
