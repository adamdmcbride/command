#include "command_floats.h"
#include "command_car.h"
#include "command_model.h"

#include <godot_cpp/classes/mesh.hpp>

using namespace godot;

struct World;
extern "C" {
uint32_t cp_add(World *, const float *size, const float *at, const float *turn, float mass);
void cp_remove(World *, uint32_t);
bool cp_get(const World *, uint32_t, float *out13);
void cp_set_motion(World *, uint32_t, const float *velocity, const float *spin);
void cp_place(World *, uint32_t, const float *at, const float *turn);
void cp_push(World *, uint32_t, const float *push, const float *at);
uint32_t cp_ray(const World *, const float *from, const float *to, float *out6);
void cp_surface(World *, uint32_t, float friction, float bounce);
}

namespace {
const double G = 9.8;
World *in(void *handle) { return static_cast<World *>(handle); }
} // namespace

CommandCar::CommandCar() {
	set_physics_process_priority(-1000); // its tyres push before the game's step
	set_process_priority(-1000); // it is drawn where it is, before what follows it looks
}
CommandCar::~CommandCar() {
	if (body >= 0 && world.is_valid()) {
		cp_remove(in(handle()), body);
	}
}

void *CommandCar::handle() const { return world.is_valid() ? reinterpret_cast<void *>(int64_t(world->call("get_handle"))) : nullptr; }

bool CommandCar::read(Transform3D &at, Vector3 &velocity, Vector3 &spin) const {
	float f[13];
	if (body < 0 || !cp_get(in(handle()), body, f)) {
		return false;
	}
	at = Transform3D(Basis(Quaternion(f[3], f[4], f[5], f[6])), Vector3(f[0], f[1], f[2]));
	velocity = Vector3(f[7], f[8], f[9]);
	spin = Vector3(f[10], f[11], f[12]);
	return true;
}

void CommandCar::make(const Ref<RefCounted> &to, const Ref<Mesh> &mesh, const Ref<Mesh> &tyre, double weight) {
	ERR_FAIL_COND_MSG(body >= 0, "a car is made once");
	ERR_FAIL_COND_MSG(!is_inside_tree(), "add the car to the scene first, where it is to stand");
	ERR_FAIL_COND_MSG(to.is_null() || !to->has_method("get_handle"), "a car drives in a CommandPhysics");
	ERR_FAIL_COND_MSG(mesh.is_null() || weight <= 0, "a car needs the mesh of its body, without wheels, and a mass");
	world = to;
	mass = weight;
	const AABB box = mesh->get_aabb();
	middle = box.get_center();
	half = box.size * 0.5;
	Ref<Mesh> wheel = tyre;
	if (wheel.is_null()) {
		Ref<CommandModel> model;
		model.instantiate();
		model->paint(Color(0.05, 0.05, 0.05), 0.9, 0, 0);
		const double r = MIN(half.z * 0.17, half.x * 0.5);
		model->cylinder(r, r * 0.65, 24);
		model->bevel(r * 0.12, 2);
		model->paint(Color(0.7, 0.7, 0.72), 0.3, 0.9, 0);
		model->cylinder(r * 0.55, r * 0.67, 6);
		model->group();
		model->turn(Vector3(0, 0, 1), 90);
		wheel = model->mesh();
	}
	const Vector3 size = wheel->get_aabb().size;
	radius = size.y * 0.5;
	long_ = half.z * 1.24;
	MeshInstance3D *shell = memnew(MeshInstance3D);
	shell->set_mesh(mesh);
	add_child(shell);
	for (int i = 0; i < 4; i++) {
		const double x = half.x - size.x * 0.3, z = long_ * 0.5;
		wheels[i].hub = Vector3(i % 2 ? x : -x, -half.y, i < 2 ? -z : z);
		wheels[i].node = memnew(MeshInstance3D);
		wheels[i].node->set_mesh(wheel);
		add_child(wheels[i].node);
	}
	const Transform3D at = get_global_transform().orthonormalized().translated_local(middle);
	body = cp_add(in(handle()), F3(half), F3(at.origin), F4(at.basis.get_rotation_quaternion()), mass);
	cp_surface(in(handle()), body, 0.3, 0.1);
	world->call("show", body, this, Transform3D(Basis(), -middle));
}

void CommandCar::drive(double to_gas, double to_steer, double to_brake, double handbrake) {
	gas = CLAMP(to_gas, -1.0, 1.0);
	wish = CLAMP(to_steer, -1.0, 1.0);
	brake = CLAMP(to_brake, 0.0, 1.0);
	hand = CLAMP(handbrake, 0.0, 1.0);
}

void CommandCar::_physics_process(double dt) {
	Transform3D at;
	Vector3 velocity, spin;
	if (!read(at, velocity, spin)) {
		return;
	}
	World *to = in(handle());
	const Vector3 up = at.basis.get_column(1), ahead = -at.basis.get_column(2);
	const double speed = velocity.dot(ahead);
	// the faster, the less the wheels turn: what the tyres can hold
	const double most = MIN(0.56, 1.4 * Math::atan(long_ * grip * G / MAX(speed * speed, 0.01)));
	steer += CLAMP(wish * most - steer, -2.5 * dt, 2.5 * dt);

	// springs that carry it when the hubs are on the level of its bottom
	const double sag = radius * 0.5, reach = radius + sag;
	const double stiff = mass * G * 0.25 / sag, calm = 2 * 0.4 * Math::sqrt(stiff * mass * 0.25);
	const bool backing = gas != 0 && speed * gas < -0.5;
	double slides = 0;
	for (int i = 0; i < 4; i++) {
		Wheel &wheel = wheels[i];
		const Vector3 hub = at.xform(wheel.hub);
		float f[6];
		const Vector3 from = hub - up * 0.01, down = hub - up * reach;
		const uint32_t hit = cp_ray(to, F3(from), F3(down), f);
		wheel.down = hit != UINT32_MAX && hit != uint32_t(body);
		const Vector3 ground(f[0], f[1], f[2]), n(f[3], f[4], f[5]);
		const double far = wheel.down ? (hub - ground).dot(up) : reach;
		wheel.drop += (far - radius - wheel.drop) * MIN(1.0, wheel.down ? 1.0 : 10 * dt);
		double fast = speed;
		if (wheel.down && n.dot(up) > 0.2) {
			const Vector3 moves = velocity + spin.cross(ground - at.origin);
			const double pressed = reach - far;
			const double load = MAX(0.0, stiff * pressed * (1 + MAX(0.0, pressed / sag - 1.4) * 2) - calm * moves.dot(up));
			Vector3 push = n * (load * dt);
			Vector3 face = ahead;
			if (i < 2) {
				face = face.rotated(up, -steer);
			}
			face = (face - n * face.dot(n)).normalized();
			const Vector3 side = face.cross(n);
			fast = moves.dot(face);
			const double own = mass * 0.25;
			// along: it stops for the brake, or drives; left alone it slows
			double along;
			if (brake > 0 || backing) {
				const double hard = MAX(brake, backing ? 0.8 : 0.0) * own * G * dt;
				along = -CLAMP(fast * own, -hard, hard);
			} else if (gas != 0) {
				const double limit = gas > 0 ? top_speed : top_speed * 0.4;
				along = own * quick * gas * MAX(0.0, 1 - Math::abs(fast) / limit) * dt;
			} else {
				along = -CLAMP(fast * own, -own * dt, own * dt);
			}
			double across = -moves.dot(side) * own * 0.8;
			// so much and no more; past it the tyre slides, and a tyre that slides holds less
			double hold = grip * 1.1 * load * dt;
			const double skew = Math::abs(moves.dot(side)) / (Math::abs(fast) + 2);
			hold *= 1 - 0.22 * Math::smoothstep(0.2, 0.7, skew);
			if (i >= 2 && hand > 0) { // locked: it only drags
				along = -fast * own * hand;
				hold *= 1 - 0.4 * hand;
				fast *= 1 - hand;
			}
			const double wants = Math::sqrt(along * along + across * across);
			if (wants > hold) {
				slides = MAX(slides, MIN(1.0, moves.slide(n).length() / 6) * (1 - hold / wants));
				along *= hold / wants;
				across *= hold / wants;
			}
			push += face * along + side * across;
			// pushed higher than the ground, or every corner would turn it over
			const Vector3 where = ground + up * ((at.origin - ground).dot(up) * 0.75);
			cp_push(to, body, F3(push), F3(where));
			cp_push(to, hit, F3(-push), F3(ground));
		}
		wheel.turned = Math::fposmod(wheel.turned + fast / radius * dt, godot::Math::TAU);
	}
	slip += (slides - slip) * MIN(1.0, 12 * dt);
	if (get_wheels_down() == 0 && up.y > 0) {
		// in the air it comes level, to land on its wheels
		spin += up.cross(Vector3(0, 1, 0)) * (6 * dt) - spin * (2.5 * dt);
		cp_set_motion(to, body, F3(velocity), F3(spin));
	}
}

void CommandCar::_process(double) {
	if (body < 0) {
		return;
	}
	for (int i = 0; i < 4; i++) {
		const Basis turn = Basis(Vector3(0, 1, 0), i < 2 ? -steer : 0) * Basis(Vector3(1, 0, 0), -wheels[i].turned);
		wheels[i].node->set_transform(Transform3D(turn, middle + wheels[i].hub - Vector3(0, wheels[i].drop, 0)));
	}
}

// Back on its wheels, where it is.
void CommandCar::upright() {
	Transform3D at;
	Vector3 velocity, spin;
	if (read(at, velocity, spin)) {
		const Vector3 ahead = -at.basis.get_column(2);
		const Quaternion turn(Vector3(0, 1, 0), Math::atan2(-ahead.x, -ahead.z));
		cp_place(in(handle()), body, F3(at.origin + Vector3(0, half.y + radius, 0)), F4(turn));
		cp_set_motion(in(handle()), body, F3(Vector3()), F3(Vector3()));
	}
}

double CommandCar::get_speed() const {
	Transform3D at;
	Vector3 velocity, spin;
	return read(at, velocity, spin) ? -velocity.dot(at.basis.get_column(2)) : 0.0;
}

int CommandCar::get_wheels_down() const {
	int count = 0;
	for (const Wheel &wheel : wheels) {
		count += wheel.down;
	}
	return count;
}

void CommandCar::_bind_methods() {
	ClassDB::bind_method(D_METHOD("make", "world", "body", "wheel", "mass"), &CommandCar::make, DEFVAL(Ref<Mesh>()), DEFVAL(1000.0));
	ClassDB::bind_method(D_METHOD("drive", "gas", "steer", "brake", "handbrake"), &CommandCar::drive, DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_slip"), &CommandCar::get_slip);
	ClassDB::bind_method(D_METHOD("upright"), &CommandCar::upright);
	ClassDB::bind_method(D_METHOD("get_speed"), &CommandCar::get_speed);
	ClassDB::bind_method(D_METHOD("get_wheels_down"), &CommandCar::get_wheels_down);
	ClassDB::bind_method(D_METHOD("get_body"), &CommandCar::get_body);
	ClassDB::bind_method(D_METHOD("set_top_speed", "speed"), &CommandCar::set_top_speed);
	ClassDB::bind_method(D_METHOD("get_top_speed"), &CommandCar::get_top_speed);
	ClassDB::bind_method(D_METHOD("set_quick", "quick"), &CommandCar::set_quick);
	ClassDB::bind_method(D_METHOD("get_quick"), &CommandCar::get_quick);
	ClassDB::bind_method(D_METHOD("set_grip", "grip"), &CommandCar::set_grip);
	ClassDB::bind_method(D_METHOD("get_grip"), &CommandCar::get_grip);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "top_speed"), "set_top_speed", "get_top_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "quick"), "set_quick", "get_quick");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "grip"), "set_grip", "get_grip");
}
