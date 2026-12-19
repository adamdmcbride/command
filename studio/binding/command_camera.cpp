// A camera that follows, keeps out of walls, shakes, and plays shots. It goes where it should be by the time it takes, not by the frame,
// so it is the same at any speed.
#include "command_camera.h"

#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/math.hpp>

using namespace godot;

// how much of the way to go in dt, when half of it takes so long
static double toward(double half, double dt) { return 1.0 - Math::pow(0.5, dt / half); }
static Vector3 ahead(double yaw, double pitch) {
	return Vector3(-Math::sin(yaw) * Math::cos(pitch), Math::sin(pitch), -Math::cos(yaw) * Math::cos(pitch));
}
static double ease(double t) { return t * t * (3 - 2 * t); }

CommandCamera::CommandCamera() { set_process_priority(1000); } // after everything has moved

void CommandCamera::_ready() {
	if (!Engine::get_singleton()->is_editor_hint()) {
		make_current();
	}
}

void CommandCamera::_exit_tree() {
	RenderingServer::get_singleton()->global_shader_parameter_set("command_hero", Vector4());
}

// how far what is drawn of it goes
static double reach(Node *node, const Vector3 &from) {
	double far = 0;
	if (VisualInstance3D *seen = Object::cast_to<VisualInstance3D>(node); seen && Object::cast_to<GeometryInstance3D>(node)) {
		const AABB box = seen->get_global_transform().xform(seen->get_aabb());
		far = MIN(box.get_center().distance_to(from) + box.size.length() * 0.5, 4.0);
	}
	for (int i = 0; i < node->get_child_count(); i++) {
		far = MAX(far, reach(node->get_child(i), from));
	}
	return far;
}

void CommandCamera::follow(Node3D *node, const String &name, double far, double seconds) {
	ERR_FAIL_NULL_MSG(node, "nothing to follow");
	const Kind to = name == "behind" ? BEHIND : name == "eyes" ? EYES : name == "top" ? TOP : name == "side" ? SIDE : NONE;
	ERR_FAIL_COND_MSG(to == NONE, "no view \"" + name + "\": there are behind, eyes, top and side");
	if (kind != NONE && seconds > 0) {
		ease_from_here(seconds);
	}
	if (to != kind) {
		if (to == TOP) {
			yaw = 0;
			pitch = Math::deg_to_rad(-60.0);
		} else if (to == SIDE) {
			yaw = 0;
			pitch = Math::deg_to_rad(-8.0);
		} else if (kind != BEHIND && kind != EYES) {
			const Vector3 way = node->get_global_basis().get_column(2);
			yaw = Math::atan2(way.x, way.z);
			pitch = to == EYES ? 0.0 : Math::deg_to_rad(-15.0);
		}
	}
	if (far > 0) {
		distance = far;
	}
	kind = to;
	target = node->get_instance_id();
	big = reach(node, node->get_global_position());
	fresh = true;
	since_turned = 9;
}

void CommandCamera::ease_from_here(double seconds) {
	from = pose;
	blend = blend_long = MAX(seconds, 0.001);
}

void CommandCamera::turn(const Vector2 &degrees) {
	if (kind != BEHIND && kind != EYES) {
		return;
	}
	yaw -= Math::deg_to_rad(double(degrees.x));
	pitch = CLAMP(pitch - Math::deg_to_rad(double(degrees.y)), Math::deg_to_rad(-85.0), Math::deg_to_rad(kind == EYES ? 85.0 : 50.0));
	since_turned = 0;
}
void CommandCamera::face(double y, double p) {
	yaw = Math::deg_to_rad(y);
	pitch = Math::deg_to_rad(CLAMP(p, -89.0, 85.0));
	since_turned = 0;
}

void CommandCamera::shake(double much) { shaking = MIN(shaking + MAX(much, 0.0), 1.0); }

void CommandCamera::set_walls(Object *world, int64_t body) {
	ERR_FAIL_COND_MSG(world != nullptr && !world->has_method("ray"), "walls are a CommandPhysics");
	walls = world ? ObjectID(world->get_instance_id()) : ObjectID();
	own = body;
}

// how far there is nothing in the way
double CommandCamera::clear(const Vector3 &a, const Vector3 &way, double far) {
	const Vector3 b = a + way * far;
	double free = far;
	const Ref<World3D> world = get_world_3d();
	if (world.is_valid() && world->get_direct_space_state()) {
		Ref<PhysicsRayQueryParameters3D> query = PhysicsRayQueryParameters3D::create(a, b);
		CollisionObject3D *body = Object::cast_to<CollisionObject3D>(ObjectDB::get_instance(target));
		if (body) {
			TypedArray<RID> except;
			except.push_back(body->get_rid());
			query->set_exclude(except);
		}
		for (int i = 0; i < 8; i++) { // through people
			const Dictionary hit = world->get_direct_space_state()->intersect_ray(query);
			if (hit.is_empty()) {
				break;
			}
			const Object *collider = hit["collider"];
			if (collider == nullptr || !collider->is_class("CharacterBody3D")) {
				free = a.distance_to(hit["position"]);
				break;
			}
			TypedArray<RID> except = query->get_exclude();
			except.push_back(hit["rid"]);
			query->set_exclude(except);
		}
	}
	if (Object *ours = ObjectDB::get_instance(walls)) {
		Vector3 start = a;
		for (int i = 0; i < 8; i++) { // through people, and the one it follows
			const Dictionary hit = ours->call("ray", start, b);
			if (hit.is_empty()) {
				break;
			}
			const Vector3 at = hit["position"];
			if (int64_t(hit["body"]) != own && !bool(ours->call("is_walker", hit["body"]))) {
				free = MIN(free, double(a.distance_to(at)));
				break;
			}
			start = at + way * 0.1;
			if ((start - a).dot(way) >= far) {
				break;
			}
		}
	}
	return free;
}

CommandCamera::Pose CommandCamera::follow_pose(double dt) {
	Pose to = pose;
	to.wide = wide;
	Node3D *node = Object::cast_to<Node3D>(ObjectDB::get_instance(target));
	if (kind == NONE) {
		to.at = get_global_position();
		to.turn = get_global_basis().get_rotation_quaternion();
		to.wide = get_fov();
		return to;
	}
	if (node == nullptr || !node->is_inside_tree()) {
		return to; // it is gone: look where it was
	}
	const Vector3 up(0, 1, 0);
	const Vector3 now = node->get_global_position();
	if (!fresh && dt > 0 && now.distance_to(last) > MAX(distance * 2, 100 * dt)) {
		fresh = true; // it was put somewhere else
		blend = 0;
	}
	if (fresh) {
		middle = last = now;
		going = Vector3();
		near_by = distance;
		fresh = false;
	}
	if (dt > 0) {
		going = going.lerp((now - last) / dt, toward(0.12, dt));
		last = now;
	}
	if (kind == EYES) {
		middle = now;
	} else {
		const double side = toward(0.05, dt), rise = toward(0.1, dt);
		// what goes at a steady speed is not left behind
		const Vector3 want = now + (kind == BEHIND ? Vector3() : Vector3(going.x, 0, going.z) * 0.3);
		middle.x += (want.x - middle.x) * side;
		middle.z += (want.z - middle.z) * side;
		middle.y += (want.y - middle.y) * rise;
	}
	since_turned += dt;
	const double ground = Vector2(going.x, going.z).length();
	if (kind == BEHIND && ground > 0.5 && since_turned > 1.5) {
		// comes round behind, but not for one who walks toward it
		const double off = Math::wrapf(Math::atan2(-going.x, -going.z) - yaw, -godot::Math::PI, godot::Math::PI);
		if (Math::abs(off) < 2.6) {
			yaw += off * toward(0.5, dt) * MIN(ground / 4, 1.0);
		}
	}
	Vector3 pivot = middle + up * (kind == TOP ? 0.0 : height);
	double far = distance;
	if (kind != EYES && !also.is_empty()) {
		// stands back until all of them are seen
		AABB box(middle, Vector3());
		for (int64_t i = 0; i < also.size(); i++) {
			if (Node3D *other = Object::cast_to<Node3D>(also[i].get_validated_object())) {
				box.expand_to(other->get_global_position());
			}
		}
		pivot = box.get_center() + up * (kind == TOP ? 0.0 : height);
		far = MAX(distance, (box.size.length() * 0.5 + 1) / Math::sin(Math::deg_to_rad(wide * 0.5)));
	}
	const Vector3 way = ahead(yaw, pitch);
	to.turn = Basis::looking_at(way, up).get_rotation_quaternion();
	if (kind == EYES) {
		to.at = pivot;
		return to;
	}
	if (kind == BEHIND || kind == SIDE) {
		// five rays, so that a corner does not come through the edge of the picture
		const Basis basis(to.turn);
		double free = far;
		for (int i = 0; i < 5; i++) {
			const double x = i == 0 ? 0 : (i & 1 ? 0.25 : -0.25), y = i == 0 ? 0 : (i & 2 ? 0.2 : -0.2);
			const Vector3 end = pivot - way * far + basis.get_column(0) * x + basis.get_column(1) * y;
			const double long_ = pivot.distance_to(end);
			const double open = clear(pivot, (end - pivot) / long_, long_);
			if (open < long_) {
				free = MIN(free, open - 0.25);
			}
		}
		// and one from its middle: a low wall must not hide it from the waist down
		if (also.is_empty()) {
			const Vector3 waist = middle + up * (height * 0.1);
			const Vector3 end = pivot - way * far;
			const double long_ = waist.distance_to(end), open = clear(waist, (end - waist) / long_, long_);
			if (open < long_) {
				free = MIN(free, far * open / long_ - 0.25);
			}
		}
		free = MAX(free, 0.3);
		near_by = free < near_by ? free : near_by + (free - near_by) * toward(0.25, dt); // in at once, out slowly
		far = near_by;
	}
	to.at = pivot - way * far;
	return to;
}

static Vector3 place(const Variant &from, const Vector3 &otherwise) {
	if (Node3D *node = Object::cast_to<Node3D>(from.get_validated_object())) {
		return node->get_global_position();
	}
	return from.get_type() == Variant::VECTOR3 ? Vector3(from) : otherwise;
}

void CommandCamera::shots(const Array &what) {
	for (int64_t i = 0; i < what.size(); i++) {
		const Dictionary one = what[i];
		ERR_FAIL_COND_MSG(!one.has("from") || !one.has("look"), "a shot has \"from\" (a place or node) and \"look\", and may have \"to\", \"seconds\", \"wide\" and \"ease\"");
	}
	list = what.duplicate();
	shot = list.is_empty() ? -1 : 0;
	shot_time = 0;
}
void CommandCamera::skip() {
	if (shot >= 0) {
		shot = -1;
		fresh = true;
		ease_from_here(0.8);
		emit_signal("shots_done");
	}
}

CommandCamera::Pose CommandCamera::shot_pose() {
	const Dictionary one = list[shot];
	const double seconds = MAX(double(one.get("seconds", 3.0)), 0.01);
	const double t = ease(CLAMP(shot_time / seconds, 0.0, 1.0));
	const Vector3 start = place(one["from"], pose.at);
	Pose to;
	to.at = start.lerp(place(one.get("to", one["from"]), start), t);
	const Vector3 look = place(one["look"], Vector3()) - to.at;
	const Vector3 up = Math::abs(look.normalized().y) > 0.999 ? Vector3(0, 0, -1) : Vector3(0, 1, 0);
	to.turn = look.length() > 0.001 ? Basis::looking_at(look, up).get_rotation_quaternion() : pose.turn;
	to.wide = one.get("wide", wide);
	return to;
}

void CommandCamera::_process(double dt) {
	if (Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	clock += dt;
	if (shot >= 0) {
		shot_time += dt;
		const Dictionary one = list[shot];
		const double seconds = MAX(double(one.get("seconds", 3.0)), 0.01);
		if (shot_time >= seconds) {
			shot_time -= seconds;
			if (++shot >= list.size()) {
				shot = -1;
				fresh = true;
				ease_from_here(0.8);
				emit_signal("shots_done");
			} else if (double(Dictionary(list[shot]).get("ease", 0.0)) > 0) {
				ease_from_here(Dictionary(list[shot])["ease"]);
			}
		}
	}
	Pose to = shot >= 0 ? shot_pose() : follow_pose(dt);
	if (is_current()) { // what is between them is seen through
		const bool sees = shot < 0 && kind != NONE && kind != EYES;
		RenderingServer::get_singleton()->global_shader_parameter_set("command_hero", Vector4(middle.x, middle.y + height * 0.6, middle.z, sees ? MAX(MAX(height, 0.8), big) : 0.0));
		seeing = sees;
	} else if (seeing) { // another camera draws now: nothing of it is seen through
		RenderingServer::get_singleton()->global_shader_parameter_set("command_hero", Vector4());
		seeing = false;
	}
	if (shot < 0 && kind == NONE && blend <= 0) {
		pose = to; // it is moved by others
		if (shaking <= 0) {
			return;
		}
	}
	if (blend > 0) {
		blend = MAX(blend - dt, 0.0);
		const double t = ease(1 - blend / blend_long);
		to.at = from.at.lerp(to.at, t);
		to.turn = from.turn.slerp(to.turn, t);
		to.wide = Math::lerp(from.wide, to.wide, t);
	}
	pose = to;
	Vector3 at = to.at;
	Quaternion turned = to.turn;
	if (shaking > 0) {
		const double much = shaking * shaking;
		auto sway = [&](double a, double b, double c) { return (Math::sin(clock * a + c) + Math::sin(clock * b + c * 2)) * 0.5 * much; };
		turned = turned * Quaternion::from_euler(Vector3(sway(61, 97, 1), sway(53, 89, 2), sway(47, 79, 3)) * 0.07);
		at += Basis(to.turn).xform(Vector3(sway(57, 83, 4), sway(67, 101, 5), 0)) * 0.15;
		shaking = MAX(shaking - dt * 1.2, 0.0);
	}
	if (kind != NONE || in_shots() || blend > 0) {
		set_fov(to.wide);
	}
	set_global_transform(Transform3D(Basis(turned), at));
}

void CommandCamera::_bind_methods() {
	ClassDB::bind_method(D_METHOD("follow", "target", "view", "distance", "seconds"), &CommandCamera::follow, DEFVAL("behind"), DEFVAL(0.0), DEFVAL(0.6));
	ClassDB::bind_method(D_METHOD("turn", "degrees"), &CommandCamera::turn);
	ClassDB::bind_method(D_METHOD("face", "yaw", "pitch"), &CommandCamera::face);
	ClassDB::bind_method(D_METHOD("shake", "much"), &CommandCamera::shake, DEFVAL(0.4));
	ClassDB::bind_method(D_METHOD("shots", "list"), &CommandCamera::shots);
	ClassDB::bind_method(D_METHOD("skip"), &CommandCamera::skip);
	ClassDB::bind_method(D_METHOD("in_shots"), &CommandCamera::in_shots);
	ClassDB::bind_method(D_METHOD("set_walls", "world", "body"), &CommandCamera::set_walls, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("set_also", "nodes"), &CommandCamera::set_also);
	ClassDB::bind_method(D_METHOD("get_also"), &CommandCamera::get_also);
	ClassDB::bind_method(D_METHOD("set_distance", "metres"), &CommandCamera::set_distance);
	ClassDB::bind_method(D_METHOD("get_distance"), &CommandCamera::get_distance);
	ClassDB::bind_method(D_METHOD("set_height", "metres"), &CommandCamera::set_height);
	ClassDB::bind_method(D_METHOD("get_height"), &CommandCamera::get_height);
	ClassDB::bind_method(D_METHOD("set_wide", "degrees"), &CommandCamera::set_wide);
	ClassDB::bind_method(D_METHOD("get_wide"), &CommandCamera::get_wide);
	ClassDB::bind_method(D_METHOD("get_yaw"), &CommandCamera::get_yaw);
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "also"), "set_also", "get_also");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "distance"), "set_distance", "get_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height"), "set_height", "get_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wide"), "set_wide", "get_wide");
	ADD_SIGNAL(MethodInfo("shots_done"));
}
