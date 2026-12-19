// Command Engine's pathfinding and crowds as the class CommandPaths.
#include "command_floats.h"
#include "command_paths.h"

#include <godot_cpp/core/math.hpp>

using namespace godot;

extern "C" {
Ways *cn_new(const float *at, size_t wide, size_t deep, float cell, size_t layers);
void cn_free(Ways *);
Ways *cn_copy(const Ways *);
void cn_become(Ways *, const Ways *);
bool cn_heights(Ways *, const float *, size_t);
uint32_t cn_add_size(Ways *, float radius, float height, float slope, float step);
void cn_add_world(Ways *, const World *);
uint32_t cn_add_box(Ways *, const float *half, const float *at, const float *turn);
void cn_remove(Ways *, uint32_t);
void cn_set_wall(Ways *, const float *, const float *, bool);
void cn_set_cost(Ways *, const float *, const float *, uint32_t);
uint32_t cn_add_link(Ways *, const float *, const float *, bool both, uint32_t kind);
void cn_remove_link(Ways *, uint32_t);
size_t cn_find(Ways *, uint32_t size, const float *from, const float *to, bool *whole);
void cn_found(const Ways *, size_t, float *out3);
bool cn_clear(Ways *, uint32_t size, const float *from, const float *to);
uint32_t cn_add_agent(Ways *, uint32_t size, const float *at, float speed);
void cn_remove_agent(Ways *, uint32_t);
void cn_set_agent(Ways *, uint32_t, float speed, uint32_t walker);
void cn_go(Ways *, const uint32_t *, size_t, const float *to);
void cn_stop(Ways *, uint32_t);
void cn_step(Ways *, World *, float);
void cn_budget(Ways *, size_t);
int32_t cn_agent(const Ways *, uint32_t, float *out6, uint32_t *link);
size_t cn_arrived(const Ways *, uint32_t *, size_t most);
size_t cn_count(const Ways *);
uint64_t cn_hash(const Ways *);
}

namespace {
Vector3 three(const float *f) { return Vector3(f[0], f[1], f[2]); }
int64_t number(uint32_t id) { return id == UINT32_MAX ? -1 : int64_t(id); }
} // namespace

#define READY(...) ERR_FAIL_NULL_V_MSG(ways, __VA_ARGS__, "call setup first")
#define READY_VOID ERR_FAIL_NULL_MSG(ways, "call setup first")

CommandPaths::~CommandPaths() { cn_free(ways); }
std::shared_ptr<void> CommandPaths::keep() const {
	return ways ? std::shared_ptr<void>(cn_copy(ways), [](void *copy) { cn_free(static_cast<Ways *>(copy)); }) : nullptr;
}
void CommandPaths::go_back(const void *to) {
	if (ways && to) {
		cn_become(ways, static_cast<const Ways *>(to));
	}
}

bool CommandPaths::setup(const Vector3 &corner, const Vector2 &size, double cell, int64_t floors) {
	ERR_FAIL_COND_V_MSG(cell <= 0 || size.x < cell || size.y < cell || size.x * size.y / (cell * cell) > (1 << 24) || floors < 1 || floors > 8, false, "a ground needs a size, cells smaller than that, at most 16 million of them, and 1 to 8 floors");
	cn_free(ways);
	ways = cn_new(F3(corner), size_t(Math::ceil(size.x / cell)), size_t(Math::ceil(size.y / cell)), cell, floors);
	return ways != nullptr;
}
int64_t CommandPaths::add_size(double radius, double height, double slope, double step) {
	READY(-1);
	ERR_FAIL_COND_V_MSG(slope < 0 || slope >= 90, -1, "a slope is 0 to 89 degrees");
	const uint32_t id = cn_add_size(ways, radius, height, Math::tan(Math::deg_to_rad(slope)), step);
	ERR_FAIL_COND_V_MSG(id == UINT32_MAX, -1, "a size needs a radius above 0 and at most 17 cells, and a height above 0");
	return id;
}
bool CommandPaths::set_heights(const PackedFloat32Array &heights) {
	READY(false);
	ERR_FAIL_COND_V_MSG(!cn_heights(ways, heights.ptr(), heights.size()), false, "heights must be one number for each cell, rows along x");
	return true;
}
void CommandPaths::add_physics(const Ref<RefCounted> &physics) {
	READY_VOID;
	World *world = command_world(physics.ptr());
	ERR_FAIL_NULL_MSG(world, "that is no CommandPhysics");
	cn_add_world(ways, world);
}
int64_t CommandPaths::add_box(const Vector3 &size, const Transform3D &at) {
	READY(-1);
	const Quaternion q = at.basis.get_rotation_quaternion();
	const float turn[4] = { float(q.x), float(q.y), float(q.z), float(q.w) };
	return cn_add_box(ways, F3(size * 0.5), F3(at.origin), turn);
}
void CommandPaths::remove_box(int64_t box) {
	READY_VOID;
	cn_remove(ways, box);
}
void CommandPaths::set_wall(const Vector3 &from, const Vector3 &to, bool wall) {
	READY_VOID;
	cn_set_wall(ways, F3(from.min(to)), F3(from.max(to)), wall);
}
void CommandPaths::set_cost(const Vector3 &from, const Vector3 &to, int64_t cost) {
	READY_VOID;
	ERR_FAIL_COND_MSG(cost < 1 || cost > 255, "a cost is 1 to 255");
	cn_set_cost(ways, F3(from.min(to)), F3(from.max(to)), cost);
}
int64_t CommandPaths::add_link(const Vector3 &from, const Vector3 &to, bool both, int64_t kind) {
	READY(-1);
	return cn_add_link(ways, F3(from), F3(to), both, kind);
}
void CommandPaths::remove_link(int64_t link) {
	READY_VOID;
	cn_remove_link(ways, link);
}
PackedVector3Array CommandPaths::find(int64_t size, const Vector3 &from, const Vector3 &to, bool near) {
	PackedVector3Array way;
	READY(way);
	bool whole = false;
	const size_t count = cn_find(ways, size, F3(from), F3(to), &whole);
	if (whole || near) {
		for (size_t i = 0; i < count; i++) {
			float f[3];
			cn_found(ways, i, f);
			way.push_back(three(f));
		}
	}
	return way;
}
bool CommandPaths::is_clear(int64_t size, const Vector3 &from, const Vector3 &to) {
	READY(false);
	return cn_clear(ways, size, F3(from), F3(to));
}
int64_t CommandPaths::add_agent(int64_t size, const Vector3 &at, double speed) {
	READY(-1);
	const uint32_t id = cn_add_agent(ways, size, F3(at), speed);
	ERR_FAIL_COND_V_MSG(id == UINT32_MAX, -1, "there is no room for an agent there, or no such size");
	return id;
}
void CommandPaths::remove_agent(int64_t agent) {
	READY_VOID;
	cn_remove_agent(ways, agent);
}
void CommandPaths::set_walker(int64_t agent, int64_t walker) {
	READY_VOID;
	cn_set_agent(ways, agent, -1, walker);
}
void CommandPaths::set_speed(int64_t agent, double speed) {
	READY_VOID;
	cn_set_agent(ways, agent, MAX(speed, 0.0), UINT32_MAX);
}
void CommandPaths::go(const PackedInt32Array &agents, const Vector3 &to) {
	READY_VOID;
	cn_go(ways, reinterpret_cast<const uint32_t *>(agents.ptr()), agents.size(), F3(to));
}
void CommandPaths::stop(int64_t agent) {
	READY_VOID;
	cn_stop(ways, agent);
}
void CommandPaths::set_budget(int64_t places) {
	READY_VOID;
	cn_budget(ways, MAX(places, 1));
}
void CommandPaths::step(double seconds, const Ref<RefCounted> &physics) {
	READY_VOID;
	cn_step(ways, command_world(physics.ptr()), seconds);
}
Vector3 CommandPaths::get_position(int64_t agent) const {
	float f[6];
	uint32_t link;
	ERR_FAIL_COND_V_MSG(!ways || cn_agent(ways, agent, f, &link) < 0, Vector3(), "no such agent");
	return three(f);
}
Vector3 CommandPaths::get_velocity(int64_t agent) const {
	float f[6];
	uint32_t link;
	ERR_FAIL_COND_V_MSG(!ways || cn_agent(ways, agent, f, &link) < 0, Vector3(), "no such agent");
	return three(f + 3);
}
int64_t CommandPaths::get_state(int64_t agent) const {
	float f[6];
	uint32_t link;
	return ways ? cn_agent(ways, agent, f, &link) : -1;
}
int64_t CommandPaths::get_link(int64_t agent) const {
	float f[6];
	uint32_t link = UINT32_MAX;
	return ways && cn_agent(ways, agent, f, &link) >= 0 ? number(link) : -1;
}
PackedInt32Array CommandPaths::get_arrived() const {
	PackedInt32Array all;
	READY(all);
	all.resize(cn_arrived(ways, nullptr, 0));
	cn_arrived(ways, reinterpret_cast<uint32_t *>(all.ptrw()), all.size());
	return all;
}
// Twelve floats an agent, as MultiMesh.buffer takes them, facing the way it goes: thousands drawn with one call.
PackedFloat32Array CommandPaths::get_buffer(int64_t first, int64_t count, double up) const {
	PackedFloat32Array rows;
	READY(rows);
	ERR_FAIL_COND_V(first < 0 || count < 0 || size_t(first + count) > cn_count(ways), rows);
	rows.resize(count * 12);
	float *out = rows.ptrw();
	for (int64_t i = 0; i < count; i++, out += 12) {
		float f[6];
		uint32_t link;
		const bool there = cn_agent(ways, first + i, f, &link) >= 0;
		const float len = there ? Math::sqrt(f[3] * f[3] + f[5] * f[5]) : 0;
		const float x = len > 0.05f ? f[3] / len : 0, z = len > 0.05f ? f[5] / len : -1;
		const float size = there ? 1 : 0;
		const float row[12] = { -z * size, 0, -x * size, there ? f[0] : 0, 0, size, 0, there ? f[1] + float(up) : 0, x * size, 0, -z * size, there ? f[2] : 0 };
		memcpy(out, row, sizeof row);
	}
	return rows;
}
int64_t CommandPaths::get_count() const { return ways ? cn_count(ways) : 0; }
int64_t CommandPaths::get_hash() const { return ways ? int64_t(cn_hash(ways)) : 0; }

void CommandPaths::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "corner", "size", "cell", "floors"), &CommandPaths::setup, DEFVAL(0.25), DEFVAL(2));
	ClassDB::bind_method(D_METHOD("add_size", "radius", "height", "slope", "step"), &CommandPaths::add_size, DEFVAL(45.0), DEFVAL(0.4));
	ClassDB::bind_method(D_METHOD("set_heights", "heights"), &CommandPaths::set_heights);
	ClassDB::bind_method(D_METHOD("add_physics", "physics"), &CommandPaths::add_physics);
	ClassDB::bind_method(D_METHOD("add_box", "size", "transform"), &CommandPaths::add_box);
	ClassDB::bind_method(D_METHOD("remove_box", "box"), &CommandPaths::remove_box);
	ClassDB::bind_method(D_METHOD("set_wall", "from", "to", "wall"), &CommandPaths::set_wall, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("set_cost", "from", "to", "cost"), &CommandPaths::set_cost);
	ClassDB::bind_method(D_METHOD("add_link", "from", "to", "both", "kind"), &CommandPaths::add_link, DEFVAL(true), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("remove_link", "link"), &CommandPaths::remove_link);
	ClassDB::bind_method(D_METHOD("find", "size", "from", "to", "near"), &CommandPaths::find, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("is_clear", "size", "from", "to"), &CommandPaths::is_clear);
	ClassDB::bind_method(D_METHOD("add_agent", "size", "position", "speed"), &CommandPaths::add_agent);
	ClassDB::bind_method(D_METHOD("remove_agent", "agent"), &CommandPaths::remove_agent);
	ClassDB::bind_method(D_METHOD("set_walker", "agent", "walker"), &CommandPaths::set_walker);
	ClassDB::bind_method(D_METHOD("set_speed", "agent", "speed"), &CommandPaths::set_speed);
	ClassDB::bind_method(D_METHOD("go", "agents", "to"), &CommandPaths::go);
	ClassDB::bind_method(D_METHOD("stop", "agent"), &CommandPaths::stop);
	ClassDB::bind_method(D_METHOD("set_budget", "places"), &CommandPaths::set_budget);
	ClassDB::bind_method(D_METHOD("step", "seconds", "physics"), &CommandPaths::step, DEFVAL(Ref<RefCounted>()));
	ClassDB::bind_method(D_METHOD("get_position", "agent"), &CommandPaths::get_position);
	ClassDB::bind_method(D_METHOD("get_velocity", "agent"), &CommandPaths::get_velocity);
	ClassDB::bind_method(D_METHOD("get_state", "agent"), &CommandPaths::get_state);
	ClassDB::bind_method(D_METHOD("get_link", "agent"), &CommandPaths::get_link);
	ClassDB::bind_method(D_METHOD("get_arrived"), &CommandPaths::get_arrived);
	ClassDB::bind_method(D_METHOD("get_buffer", "first", "count", "up"), &CommandPaths::get_buffer, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_count"), &CommandPaths::get_count);
	ClassDB::bind_method(D_METHOD("get_hash"), &CommandPaths::get_hash);
	const char *states[] = { "IDLE", "THINKING", "GOING", "QUEUEING", "CROSSING", "ARRIVED", "LOST" };
	for (int i = 0; i < 7; i++) {
		ClassDB::bind_integer_constant(get_class_static(), StringName(), states[i], i);
	}
}

void register_command_paths() { GDREGISTER_CLASS(CommandPaths); }
