#include "command_floats.h"
#include "command_again.h"
#include "command_steady.h"
#include "command_camera.h"
#include "command_car.h"
#include "command_soft.h"
#include "command_characters.h"
#include "command_garage.h"
#include "command_model.h"
#include "command_detail.h"
#include "detail_hide.h"
#include "command_earth.h"
#include "command_map.h"
#include "command_world_builder.h"
#include "command_places.h"
#include "command_drawing.h"
#include "command_rubble.h"
#include "command_battle.h"
#include "command_powers.h"
#include "command_talk.h"
#include "command_voices.h"
#include "command_sound.h"
#include "command_finish.h"
#include "command_surface.h"
#include "../graphics/world/native/flow.h"

// Command Engine's physics as the class CommandPhysics, in every game the studio runs.
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/worker_thread_pool.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <algorithm>
#include <vector>

using namespace godot;

struct World;
extern "C" {
World *cp_new();
void cp_free(World *);
void cp_wind(World *, bool weather, const float *wind);
void cp_gravity(World *, const float *);
uint32_t cp_add(World *, const float *size, const float *at, const float *turn, float mass);
void cp_remove(World *, uint32_t);
void cp_surface(World *, uint32_t, float friction, float bounce);
void cp_step(World *, float);
bool cp_get(const World *, uint32_t, float *out13);
void cp_set_motion(World *, uint32_t, const float *velocity, const float *spin);
void cp_place(World *, uint32_t, const float *at, const float *turn);
void cp_push(World *, uint32_t, const float *push, const float *at);
uint32_t cp_ray(const World *, const float *from, const float *to, float *out6);
size_t cp_began(const World *, uint32_t *pairs, size_t most);
size_t cp_count(const World *);
size_t cp_awake(const World *);
uint64_t cp_hash(const World *);
uint32_t cp_add_land(World *, const float *heights, size_t wide, size_t deep, float cell, const float *at);
void cp_open(World *, uint32_t land);
uint32_t cp_add_walker(World *, float radius, float height, const float *at, float mass);
void cp_walk(World *, uint32_t, const float *speed, float jump);
bool cp_on_floor(const World *, uint32_t);
void cp_meets(World *, uint32_t, uint32_t kind, uint32_t meets, bool ghost);
uint32_t cp_tie(World *, uint32_t kind, uint32_t a, uint32_t b, const float *at_a, const float *at_b, const float *axis, float length);
void cp_untie(World *, uint32_t);
void cp_motor(World *, uint32_t, float speed, float twist);
uint32_t cp_add_hull(World *, const float *points, size_t count, const float *at, const float *turn, float mass);
uint32_t cp_add_mesh(World *, const float *points, size_t count, const uint32_t *corners, size_t corner_count, const float *at, const float *turn);
bool cp_set_mesh(World *, uint32_t, const float *points, size_t count, const uint32_t *corners, size_t corner_count);
void cp_fast(World *, uint32_t, bool);
uint32_t cp_sweep(const World *, const float *size, const float *from, const float *turn, const float *to, float *out7);
const uint8_t *cp_save(World *, size_t *size);
bool cp_load(World *, const uint8_t *, size_t);
struct Moment;
Moment *cp_moment(World *);
void cp_go_back(World *, const Moment *);
void cp_forget(Moment *);
void cp_sea(World *, float level, float high, float metre, float x, float z);
bool cp_fill(World *, const float *at);
bool cp_pour(World *, const float *at, float amount);
void cp_rain(World *, float deep);
bool cp_set_land(World *, uint32_t, const float *heights, size_t count);
bool cp_water(const World *, float x, float z, float *out5);
float cp_wet(const World *, uint32_t);
void cp_sail(World *, uint32_t, float gas, float steer, float speed);
void cp_pool(void *(*enqueue)(void (*task)(void *), void *with), void (*finish)(void *job));
}

namespace {
Vector3 three(const float *f) { return Vector3(f[0], f[1], f[2]); }
Transform3D placed(const float *f) { return Transform3D(Basis(Quaternion(f[3], f[4], f[5], f[6])), three(f)); }
PackedFloat32Array flat(const PackedVector3Array &points, Vector3 scale) {
	PackedFloat32Array numbers;
	numbers.resize(points.size() * 3);
	float *out = numbers.ptrw();
	for (int64_t i = 0; i < points.size(); i++, out += 3) {
		const Vector3 p = points[i] * scale;
		out[0] = p.x;
		out[1] = p.y;
		out[2] = p.z;
	}
	return numbers;
}

// The corners of so many points' triangles, going round to the left; a triangle's front goes round to the right in Godot.
PackedInt32Array left(int64_t count) {
	PackedInt32Array corners;
	corners.resize(count);
	for (int64_t i = 0; i < count; i++) {
		corners.set(i, i - i % 3 + (3 - i % 3) % 3);
	}
	return corners;
}

// Physics steps on Godot's threads: there is one pool.
void *pool_start(void (*task)(void *), void *with) {
	return reinterpret_cast<void *>(intptr_t(WorkerThreadPool::get_singleton()->add_native_task(task, with, true)) + 1);
}
void pool_finish(void *job) { WorkerThreadPool::get_singleton()->wait_for_task_completion(reinterpret_cast<intptr_t>(job) - 1); }
} // namespace

class CommandPhysics : public RefCounted, public CommandKept {
	GDCLASS(CommandPhysics, RefCounted)
	World *world = cp_new();
	struct Shown {
		uint32_t body;
		ObjectID node;
		Transform3D before, now; // its last two steps
		Transform3D in; // where the node is in the body
		bool turns;
	};
	std::vector<Shown> shown;
	std::vector<uint32_t> walkers;
	CommandGlide glide; // by body
	bool listening = false, live = true;
	command::Water water;

	// Drawn between its last two steps, as a screen may be faster than 60 pictures a second; what a tool plays has a picture for each step.
	// In the physics frames themselves the nodes are where the bodies are: a game must not go by how fast its screen is.
	void set_nodes(bool smooth) {
		for (size_t i = 0; i < shown.size();) {
			Node3D *node = Object::cast_to<Node3D>(ObjectDB::get_instance(shown[i].node));
			float f[13];
			if (node == nullptr || !cp_get(world, shown[i].body, f)) {
				shown.erase(shown.begin() + i);
				continue;
			}
			if (node->is_inside_tree()) {
				const Shown &one = shown[i];
				Transform3D at = (smooth ? one.before.interpolate_with(one.now, Engine::get_singleton()->get_physics_interpolation_fraction()) : one.now);
				at = glide.of(one.body, at) * one.in;
				const Transform3D old = node->get_global_transform();
				at.basis = shown[i].turns ? at.basis.scaled_local(old.basis.get_scale()) : old.basis;
				node->set_global_transform(at);
			}
			i++;
		}
	}
	void draw() { set_nodes(live); }
	void physics() { set_nodes(false); }

public:
	~CommandPhysics() { cp_free(world); }
	// From now on the node goes where the body goes, smoothly. A walker's only moves: which way it faces is the game's.
	void show(int64_t body, Node3D *node, Transform3D in) {
		ERR_FAIL_COND_MSG(node == nullptr, "no node");
		float f[13];
		ERR_FAIL_COND_MSG(!cp_get(world, body, f), "no such body");
		const Transform3D at = placed(f);
		hide(node);
		command_drawn.insert(node->get_instance_id());
		shown.push_back({ uint32_t(body), ObjectID(node->get_instance_id()), at, at, in, std::find(walkers.begin(), walkers.end(), uint32_t(body)) == walkers.end() });
		if (!listening) {
			SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
			ERR_FAIL_COND(tree == nullptr);
			tree->connect("process_frame", callable_mp(this, &CommandPhysics::draw));
			tree->connect("physics_frame", callable_mp(this, &CommandPhysics::physics));
			listening = true;
			live = !OS::get_singleton()->has_environment("COMMAND_PORT") || OS::get_singleton()->get_environment("COMMAND_LIVE") == "1";
		}
		physics();
	}
	void hide(Node3D *node) {
		for (size_t i = 0; node != nullptr && i < shown.size(); i++) {
			if (shown[i].node == ObjectID(node->get_instance_id())) {
				shown.erase(shown.begin() + i--);
				command_drawn.erase(node->get_instance_id());
			}
		}
	}
	World *get_world() const { return world; }

	struct Was {
		Moment *moment;
		std::vector<Shown> shown;
		std::vector<uint32_t> walkers;
		~Was() { cp_forget(moment); }
	};
	std::shared_ptr<void> keep() const override { return std::shared_ptr<Was>(new Was{ cp_moment(world), shown, walkers }); }
	void go_back(const void *to) override {
		const Was &was = *static_cast<const Was *>(to);
		glide.begin();
		each_place([this](uint32_t body, const Transform3D &at) { glide.was(body, at); });
		cp_go_back(world, was.moment);
		shown = was.shown;
		walkers = was.walkers;
	}
	void settled() override {
		each_place([this](uint32_t body, const Transform3D &at) { glide.is(body, at); });
		physics();
	}
	Vector3 get_glide(int64_t body) const { return glide.of(body, Transform3D()).origin; }
	template <typename Call>
	void each_place(Call call) const {
		float f[13];
		for (uint32_t body = 0, count = uint32_t(get_count()); body < count; body++) {
			if (cp_get(world, body, f)) {
				call(body, placed(f));
			}
		}
	}
	int64_t hash_now() const override { return get_hash(); }
	void tell_now(Dictionary &all, const String &at) const override {
		for (int64_t body = 0; body < get_count() && all.size() < 4000; body++) {
			if (has(body)) {
				all[at + String(".get_transform(") + String::num_int64(body) + ")"] = Variant(get_transform(body)).stringify();
				all[at + String(".get_velocity(") + String::num_int64(body) + ")"] = Variant(get_velocity(body)).stringify();
			}
		}
		all[at] = String::num_int64(get_hash());
	}

	void set_gravity(Vector3 g) { cp_gravity(world, F3(g)); }
	void set_wind(Vector3 wind) { cp_wind(world, false, F3(wind)); }
	int64_t add_box(Vector3 size, Transform3D at, double mass) {
		ERR_FAIL_COND_V_MSG(size.x <= 0 || size.y <= 0 || size.z <= 0, -1, "a box needs a size above 0 each way");
		return cp_add(world, F3(size * 0.5), F3(at.origin), F4(at.basis.get_rotation_quaternion()), mass);
	}
	int64_t add_sphere(double radius, Vector3 at, double mass) {
		ERR_FAIL_COND_V_MSG(radius <= 0, -1, "a sphere needs a radius above 0");
		return cp_add(world, F3(Vector3(radius, 0, 0)), F3(at), F4(Quaternion()), mass);
	}
	int64_t add_capsule(double radius, double height, Transform3D at, double mass) {
		ERR_FAIL_COND_V_MSG(radius <= 0 || height <= radius * 2, -1, "a capsule needs a radius above 0 and a height above twice that");
		return cp_add(world, F3(Vector3(radius, 0, height * 0.5 - radius)), F3(at.origin), F4(at.basis.get_rotation_quaternion()), mass);
	}
	int64_t add_hull(PackedVector3Array points, Transform3D at, double mass) {
		const uint32_t id = cp_add_hull(world, flat(points, at.basis.get_scale()).ptr(), points.size(), F3(at.origin), F4(at.basis.get_rotation_quaternion()), mass);
		ERR_FAIL_COND_V_MSG(id == UINT32_MAX, -1, "a hull needs points that are numbers");
		return id;
	}
	int64_t add_mesh(Ref<Mesh> mesh, Transform3D at) {
		ERR_FAIL_COND_V_MSG(mesh.is_null(), -1, "no mesh");
		const PackedFloat32Array points = flat(mesh->get_faces(), at.basis.get_scale());
		const PackedInt32Array corners = left(points.size() / 3);
		const uint32_t id = cp_add_mesh(world, points.ptr(), corners.size(), reinterpret_cast<const uint32_t *>(corners.ptr()), corners.size(), F3(at.origin), F4(at.basis.get_rotation_quaternion()));
		ERR_FAIL_COND_V_MSG(id == UINT32_MAX, -1, "a mesh needs triangles");
		return id;
	}
	bool set_mesh(int64_t id, Ref<Mesh> mesh) {
		ERR_FAIL_COND_V_MSG(mesh.is_null(), false, "no mesh");
		const PackedFloat32Array points = flat(mesh->get_faces(), Vector3(1, 1, 1));
		const PackedInt32Array corners = left(points.size() / 3);
		return cp_set_mesh(world, id, points.ptr(), corners.size(), reinterpret_cast<const uint32_t *>(corners.ptr()), corners.size());
	}
	int64_t add_ground(PackedFloat32Array heights, int64_t wide, double cell, Vector3 at, bool edge) {
		ERR_FAIL_COND_V_MSG(wide < 2 || heights.size() % wide != 0 || heights.size() / wide < 2 || cell <= 0, -1, "ground needs rows of `wide` heights, at least 2 by 2");
		const uint32_t id = cp_add_land(world, heights.ptr(), wide, heights.size() / wide, cell, F3(at));
		ERR_FAIL_COND_V_MSG(id == UINT32_MAX, -1, "ground needs heights that are numbers");
		if (!edge) {
			cp_open(world, id);
		}
		return id;
	}
	bool is_walker(int64_t id) const { return std::find(walkers.begin(), walkers.end(), uint32_t(id)) != walkers.end(); }
	int64_t add_walker(double radius, double height, Vector3 at, double mass) {
		ERR_FAIL_COND_V_MSG(radius <= 0 || height <= radius * 2 || mass <= 0, -1, "a walker needs a radius and a mass above 0 and a height above twice the radius");
		walkers.push_back(cp_add_walker(world, radius, height, F3(at), mass));
		return walkers.back();
	}
	void walk(int64_t id, Vector3 velocity, double jump) { cp_walk(world, id, F3(velocity), jump); }
	bool on_floor(int64_t id) const { return cp_on_floor(world, id); }
	void set_layers(int64_t id, int64_t layer, int64_t mask, bool ghost) { cp_meets(world, id, layer, mask, ghost); }
	int64_t tie(uint32_t kind, int64_t a, int64_t b, Vector3 at_a, Vector3 at_b, Vector3 axis, double length) {
		const uint32_t joint = cp_tie(world, kind, a, b, F3(at_a), F3(at_b), F3(axis), length);
		ERR_FAIL_COND_V_MSG(joint == UINT32_MAX, -1, "a joint needs two different bodies");
		return joint;
	}
	int64_t add_ball_joint(int64_t a, int64_t b, Vector3 at) { return tie(0, a, b, at, at, Vector3(), 0); }
	int64_t add_hinge(int64_t a, int64_t b, Vector3 at, Vector3 axis) { return tie(1, a, b, at, at, axis, 0); }
	int64_t add_weld(int64_t a, int64_t b, Vector3 at) { return tie(2, a, b, at, at, Vector3(), 0); }
	int64_t add_rope(int64_t a, int64_t b, Vector3 at_a, Vector3 at_b, double length) { return tie(3, a, b, at_a, at_b, Vector3(), length); }
	int64_t add_rod(int64_t a, int64_t b, Vector3 at_a, Vector3 at_b, double length) { return tie(4, a, b, at_a, at_b, Vector3(), length); }
	void set_motor(int64_t joint, double speed, double twist) { cp_motor(world, joint, speed, twist); }
	void remove_joint(int64_t joint) { cp_untie(world, joint); }
	void remove(int64_t id) {
		cp_remove(world, id);
		walkers.erase(std::remove(walkers.begin(), walkers.end(), uint32_t(id)), walkers.end());
		shown.erase(std::remove_if(shown.begin(), shown.end(), [id](const Shown &one) { return one.body == id; }), shown.end());
	}
	void set_surface(int64_t id, double friction, double bounce) { cp_surface(world, id, friction, bounce); }
	void step(double dt) {
		if (!command_in_step_again()) {
			glide.fade();
		}
		water.before(world);
		cp_step(world, dt);
		water.after(world, this);
		for (Shown &one : shown) {
			float f[13];
			if (cp_get(world, one.body, f)) {
				one.before = one.now;
				one.now = placed(f);
			}
		}
		physics();
	}
	// what was put somewhere else does not glide there
	void jumped(int64_t id) {
		for (Shown &one : shown) {
			float f[13];
			if ((id < 0 || one.body == id) && cp_get(world, one.body, f)) {
				one.before = one.now = placed(f);
			}
		}
	}
	bool has(int64_t id) const {
		float f[13];
		return cp_get(world, id, f);
	}
	Transform3D get_transform(int64_t id) const {
		float f[13];
		ERR_FAIL_COND_V_MSG(!cp_get(world, id, f), Transform3D(), "no such body");
		return placed(f);
	}
	Vector3 get_velocity(int64_t id) const {
		float f[13];
		ERR_FAIL_COND_V_MSG(!cp_get(world, id, f), Vector3(), "no such body");
		return three(f + 7);
	}
	Vector3 get_spin(int64_t id) const {
		float f[13];
		ERR_FAIL_COND_V_MSG(!cp_get(world, id, f), Vector3(), "no such body");
		return three(f + 10);
	}
	void set_motion(int64_t id, Vector3 velocity, Vector3 spin) { cp_set_motion(world, id, F3(velocity), F3(spin)); }
	void set_transform(int64_t id, Transform3D at) {
		cp_place(world, id, F3(at.origin), F4(at.basis.get_rotation_quaternion()));
		jumped(id);
	}
	void push(int64_t id, Vector3 push, Vector3 at) { cp_push(world, id, F3(push), F3(at)); }
	Dictionary ray(Vector3 from, Vector3 to) const {
		float f[6];
		const uint32_t id = cp_ray(world, F3(from), F3(to), f);
		Dictionary hit;
		if (id != UINT32_MAX) {
			hit["body"] = int64_t(id);
			hit["position"] = three(f);
			hit["normal"] = three(f + 3);
		}
		return hit;
	}
	Dictionary sweep(Vector3 size, Vector3 from, Quaternion turn, Vector3 to) const {
		float f[7];
		const uint32_t id = cp_sweep(world, F3(size), F3(from), F4(turn), F3(to), f);
		Dictionary hit;
		if (id != UINT32_MAX) {
			hit["body"] = int64_t(id);
			hit["position"] = three(f);
			hit["normal"] = three(f + 3);
			hit["part"] = f[6];
		}
		return hit;
	}
	Dictionary sweep_box(Vector3 size, Transform3D from, Vector3 to) const { return sweep(size * 0.5, from.origin, from.basis.get_rotation_quaternion(), to); }
	Dictionary sweep_sphere(double radius, Vector3 from, Vector3 to) const { return sweep(Vector3(radius, 0, 0), from, Quaternion(), to); }
	Dictionary sweep_capsule(double radius, double height, Vector3 from, Vector3 to) const { return sweep(Vector3(radius, 0, MAX(height * 0.5 - radius, 0.0)), from, Quaternion(), to); }
	void set_fast(int64_t id, bool fast) { cp_fast(world, id, fast); }
	PackedByteArray save() {
		size_t size = 0;
		const uint8_t *bytes = cp_save(world, &size);
		PackedByteArray saved;
		saved.resize(size);
		memcpy(saved.ptrw(), bytes, size);
		return saved;
	}
	bool load(PackedByteArray saved) {
		const bool good = cp_load(world, saved.ptr(), saved.size());
		jumped(-1);
		return good;
	}
	PackedInt32Array get_began() const {
		PackedInt32Array pairs;
		const size_t count = cp_began(world, nullptr, 0);
		pairs.resize(count * 2);
		cp_began(world, reinterpret_cast<uint32_t *>(pairs.ptrw()), count);
		return pairs;
	}
	// Twelve floats a body, as MultiMesh.buffer takes them: thousands of bodies drawn with one call.
	PackedFloat32Array get_buffer(int64_t first, int64_t count) const {
		PackedFloat32Array rows;
		ERR_FAIL_COND_V(first < 0 || count < 0 || size_t(first + count) > cp_count(world), rows);
		rows.resize(count * 12);
		float *out = rows.ptrw();
		for (int64_t i = 0; i < count; i++, out += 12) {
			float f[13];
			const Transform3D t = cp_get(world, first + i, f) ? placed(f) : Transform3D(Basis().scaled(Vector3()), Vector3());
			for (int r = 0; r < 3; r++) {
				for (int c = 0; c < 3; c++) {
					out[r * 4 + c] = t.basis.rows[r][c];
				}
				out[r * 4 + 3] = t.origin[r];
			}
		}
		return rows;
	}
	void set_sea(double level, double waves) { cp_sea(world, level, waves, command::metre, 0, 0); }
	bool fill(Vector3 at) { return cp_fill(world, F3(at)); }
	bool pour(Vector3 at, double amount) { return cp_pour(world, F3(at), amount); }
	void rain(double deep) { cp_rain(world, deep); }
	bool set_ground(int64_t id, PackedFloat32Array heights) {
		const bool good = cp_set_land(world, id, heights.ptr(), heights.size());
		ERR_FAIL_COND_V_MSG(!good, false, "set_ground changes the heights of an add_ground, and needs as many");
		return true;
	}
	Dictionary water_at(Vector3 at) const {
		float f[5];
		Dictionary found;
		if (cp_water(world, at.x, at.z, f)) {
			found["top"] = f[0];
			found["depth"] = f[1];
			found["flow"] = three(f + 2);
		}
		return found;
	}
	double in_water(int64_t id) const { return cp_wet(world, id); }
	void sail(int64_t id, double gas, double steer, double speed) { cp_sail(world, id, gas, steer, speed); }
	int64_t get_count() const { return cp_count(world); }
	int64_t get_awake() const { return cp_awake(world); }
	int64_t get_handle() const { return int64_t(world); } // for CommandCharacters
	int64_t get_hash() const { return int64_t(cp_hash(world)); }

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("set_gravity", "gravity"), &CommandPhysics::set_gravity);
		ClassDB::bind_method(D_METHOD("set_wind", "wind"), &CommandPhysics::set_wind);
		ClassDB::bind_method(D_METHOD("add_box", "size", "transform", "mass"), &CommandPhysics::add_box);
		ClassDB::bind_method(D_METHOD("add_sphere", "radius", "position", "mass"), &CommandPhysics::add_sphere);
		ClassDB::bind_method(D_METHOD("add_capsule", "radius", "height", "transform", "mass"), &CommandPhysics::add_capsule);
		ClassDB::bind_method(D_METHOD("add_hull", "points", "transform", "mass"), &CommandPhysics::add_hull);
		ClassDB::bind_method(D_METHOD("add_mesh", "mesh", "transform"), &CommandPhysics::add_mesh);
		ClassDB::bind_method(D_METHOD("set_mesh", "body", "mesh"), &CommandPhysics::set_mesh);
		ClassDB::bind_method(D_METHOD("sweep_box", "size", "from", "to"), &CommandPhysics::sweep_box);
		ClassDB::bind_method(D_METHOD("sweep_sphere", "radius", "from", "to"), &CommandPhysics::sweep_sphere);
		ClassDB::bind_method(D_METHOD("sweep_capsule", "radius", "height", "from", "to"), &CommandPhysics::sweep_capsule);
		ClassDB::bind_method(D_METHOD("set_fast", "body", "fast"), &CommandPhysics::set_fast, DEFVAL(true));
		ClassDB::bind_method(D_METHOD("save"), &CommandPhysics::save);
		ClassDB::bind_method(D_METHOD("load", "saved"), &CommandPhysics::load);
		ClassDB::bind_method(D_METHOD("add_ground", "heights", "wide", "cell", "position", "edge"), &CommandPhysics::add_ground, DEFVAL(true));
		ClassDB::bind_method(D_METHOD("add_walker", "radius", "height", "position", "mass"), &CommandPhysics::add_walker);
		ClassDB::bind_method(D_METHOD("is_walker", "body"), &CommandPhysics::is_walker);
		ClassDB::bind_method(D_METHOD("walk", "walker", "velocity", "jump"), &CommandPhysics::walk, DEFVAL(0.0));
		ClassDB::bind_method(D_METHOD("on_floor", "walker"), &CommandPhysics::on_floor);
		ClassDB::bind_method(D_METHOD("set_layers", "body", "layer", "mask", "ghost"), &CommandPhysics::set_layers, DEFVAL(false));
		ClassDB::bind_method(D_METHOD("add_ball_joint", "a", "b", "at"), &CommandPhysics::add_ball_joint);
		ClassDB::bind_method(D_METHOD("add_hinge", "a", "b", "at", "axis"), &CommandPhysics::add_hinge);
		ClassDB::bind_method(D_METHOD("add_weld", "a", "b", "at"), &CommandPhysics::add_weld);
		ClassDB::bind_method(D_METHOD("add_rope", "a", "b", "at_a", "at_b", "length"), &CommandPhysics::add_rope);
		ClassDB::bind_method(D_METHOD("add_rod", "a", "b", "at_a", "at_b", "length"), &CommandPhysics::add_rod);
		ClassDB::bind_method(D_METHOD("set_motor", "joint", "speed", "twist"), &CommandPhysics::set_motor);
		ClassDB::bind_method(D_METHOD("remove_joint", "joint"), &CommandPhysics::remove_joint);
		ClassDB::bind_method(D_METHOD("remove", "body"), &CommandPhysics::remove);
		ClassDB::bind_method(D_METHOD("set_surface", "body", "friction", "bounce"), &CommandPhysics::set_surface);
		ClassDB::bind_method(D_METHOD("step", "seconds"), &CommandPhysics::step);
		ClassDB::bind_method(D_METHOD("has", "body"), &CommandPhysics::has);
		ClassDB::bind_method(D_METHOD("show", "body", "node", "place"), &CommandPhysics::show, DEFVAL(Transform3D()));
		ClassDB::bind_method(D_METHOD("hide", "node"), &CommandPhysics::hide);
		ClassDB::bind_method(D_METHOD("get_transform", "body"), &CommandPhysics::get_transform);
		ClassDB::bind_method(D_METHOD("get_velocity", "body"), &CommandPhysics::get_velocity);
		ClassDB::bind_method(D_METHOD("get_spin", "body"), &CommandPhysics::get_spin);
		ClassDB::bind_method(D_METHOD("set_motion", "body", "velocity", "spin"), &CommandPhysics::set_motion);
		ClassDB::bind_method(D_METHOD("set_transform", "body", "transform"), &CommandPhysics::set_transform);
		ClassDB::bind_method(D_METHOD("push", "body", "push", "at"), &CommandPhysics::push);
		ClassDB::bind_method(D_METHOD("ray", "from", "to"), &CommandPhysics::ray);
		ClassDB::bind_method(D_METHOD("get_began"), &CommandPhysics::get_began);
		ClassDB::bind_method(D_METHOD("get_buffer", "first", "count"), &CommandPhysics::get_buffer);
		ClassDB::bind_method(D_METHOD("set_sea", "level", "waves"), &CommandPhysics::set_sea, DEFVAL(0.0));
		ClassDB::bind_method(D_METHOD("fill", "at"), &CommandPhysics::fill);
		ClassDB::bind_method(D_METHOD("pour", "at", "amount"), &CommandPhysics::pour);
		ClassDB::bind_method(D_METHOD("rain", "deep"), &CommandPhysics::rain);
		ClassDB::bind_method(D_METHOD("set_ground", "ground", "heights"), &CommandPhysics::set_ground);
		ClassDB::bind_method(D_METHOD("water_at", "at"), &CommandPhysics::water_at);
		ClassDB::bind_method(D_METHOD("in_water", "body"), &CommandPhysics::in_water);
		ClassDB::bind_method(D_METHOD("sail", "body", "gas", "steer", "speed"), &CommandPhysics::sail, DEFVAL(0.0), DEFVAL(8.0));
		ClassDB::bind_method(D_METHOD("get_count"), &CommandPhysics::get_count);
		ClassDB::bind_method(D_METHOD("get_awake"), &CommandPhysics::get_awake);
		ClassDB::bind_method(D_METHOD("get_handle"), &CommandPhysics::get_handle);
		ClassDB::bind_method(D_METHOD("get_hash"), &CommandPhysics::get_hash);
	}
};

Vector3 command_glide(Object *physics, int64_t body) {
	CommandPhysics *of = Object::cast_to<CommandPhysics>(physics);
	return of && body >= 0 ? of->get_glide(body) : Vector3();
}
World *command_world(Object *physics) {
	CommandPhysics *of = Object::cast_to<CommandPhysics>(physics);
	return of ? of->get_world() : nullptr;
}

void register_command_again();
void register_command_driver();
void register_command_paths();
void register_command_minds();
void register_command_world();
void unregister_command_world();
void register_command_effects();
void register_command_land();
void register_command_flight();
void command_register_bsp();
void register_command_game();
#ifdef COMMAND_STUDIO_CESIUM
void initialize_tiles(ModuleInitializationLevel);
#endif

static void start(ModuleInitializationLevel level) {
	if (level == MODULE_INITIALIZATION_LEVEL_SCENE) {
#ifdef COMMAND_STUDIO_CESIUM
		initialize_tiles(level);
#endif
		cp_pool(pool_start, pool_finish);
		GDREGISTER_CLASS(CommandPhysics);
		GDREGISTER_CLASS(CommandCamera);
		GDREGISTER_CLASS(CommandModel);
		GDREGISTER_CLASS(CommandGarage);
		GDREGISTER_CLASS(CommandEarth);
		GDREGISTER_CLASS(CommandPlaces);
		GDREGISTER_CLASS(CommandMap);
		GDREGISTER_CLASS(CommandWorldBuilder);
		GDREGISTER_CLASS(CommandRubble);
		GDREGISTER_CLASS(CommandTalk);
		GDREGISTER_CLASS(CommandBattle);
		GDREGISTER_CLASS(CommandPowers);
		GDREGISTER_CLASS(CommandVoices);
		GDREGISTER_CLASS(CommandDetail);
		GDREGISTER_INTERNAL_CLASS(CommandDetailHider);
		GDREGISTER_CLASS(CommandCar);
		GDREGISTER_INTERNAL_CLASS(command::CommandFlow);
		GDREGISTER_CLASS(CommandSoft);
		GDREGISTER_CLASS(CommandCharacters);
		GDREGISTER_CLASS(CommandSound);
		GDREGISTER_CLASS(CommandSurface);
		GDREGISTER_CLASS(CommandFinish);
		GDREGISTER_CLASS(CommandDrawing);
		register_command_land();
		register_command_flight();
		command_register_bsp();
		register_command_game();
		register_command_again();
		register_command_driver();
		register_command_paths();
		register_command_minds();
		register_command_world();
		register_command_effects();
	}
}
static void stop(ModuleInitializationLevel level) {
	if (level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		CommandFinish::forget();
		unregister_command_world();
	}
}

extern "C" GDExtensionBool GDE_EXPORT command_physics_init(GDExtensionInterfaceGetProcAddress get, GDExtensionClassLibraryPtr library, GDExtensionInitialization *out) {
	GDExtensionBinding::InitObject init(get, library, out);
	init.register_initializer(start);
	init.register_terminator(stop);
	init.register_frame_callback(command_frame);
	init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init.init();
}
