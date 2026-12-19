#include "motion.h"

#include "../../tracks.h"

#include <godot_cpp/classes/animation_player.hpp>

using namespace command;

void CommandMotion::record(const Rig &rig, int at, const std::vector<Transform3D> &local) {
	int n = int(rig.names.size());
	std::vector<Transform3D> now(n);
	for (int i = 0; i < n; i++) {
		now[i] = rig.parent[i] >= 0 ? now[rig.parent[i]] * local[i] : local[i];
		put(at, i, Pose::from(now[i] * rig.rest[i].affine_inverse()));
	}
}

void CommandMotion::put(int at, int part, Pose p) {
	if (at > 0 && p.turn.dot(step(at - 1, part).turn) < 0.0f) { // the short way between steps
		p.turn = -p.turn;
	}
	write_half((uint16_t *)data.ptrw() + (size_t(at) * parts.size() + part) * 8, p);
}

Pose CommandMotion::step(int at, int part) const {
	const uint16_t *h = (const uint16_t *)data.ptr() + (size_t(at) * parts.size() + part) * 8;
	return { Quaternion(from_half(h[0]), from_half(h[1]), from_half(h[2]), from_half(h[3])).normalized(),
		Vector3(from_half(h[4]), from_half(h[5]), from_half(h[6])), from_half(h[7]) };
}

Transform3D CommandMotion::part_at(double seconds, int part) const {
	int n = get_steps();
	ERR_FAIL_COND_V(n == 0 || part < 0 || part >= parts.size(), Transform3D());
	double f = seconds * rate;
	f = loop ? Math::fposmod(f, double(n)) : Math::clamp(f, 0.0, double(n - 1));
	int a = std::min(int(f), n - 1), b = loop ? (a + 1) % n : std::min(a + 1, n - 1);
	return mix(step(a, part), step(b, part), float(f - a)).transform();
}

static Ref<CommandMotion> blank(const Rig &rig, double seconds, double rate, bool loop, int &steps) {
	Ref<CommandMotion> m;
	m.instantiate();
	for (const String &s : rig.names) {
		m->parts.push_back(s);
	}
	m->loop = loop;
	// a loop's last step leads back to its first; anything else ends exactly on its last
	steps = std::max(1, int(std::lround(seconds * rate)) + (loop ? 0 : 1));
	m->rate = steps > (loop ? 0 : 1) && seconds > 0.0 ? (steps - (loop ? 0 : 1)) / seconds : rate;
	m->data.resize(int64_t(steps) * m->parts.size() * 16);
	return m;
}

static AnimationPlayer *player_in(Node *node) {
	if (AnimationPlayer *p = Object::cast_to<AnimationPlayer>(node)) {
		return p;
	}
	for (int i = 0; i < node->get_child_count(); i++) {
		if (AnimationPlayer *p = player_in(node->get_child(i))) {
			return p;
		}
	}
	return nullptr;
}

Ref<CommandMotion> CommandMotion::bake(Node3D *model, const StringName &name, double rate, bool looped) {
	ERR_FAIL_NULL_V(model, Ref<CommandMotion>());
	AnimationPlayer *player = player_in(model);
	ERR_FAIL_NULL_V_MSG(player, Ref<CommandMotion>(), "the model has no AnimationPlayer");
	ERR_FAIL_COND_V_MSG(!player->has_animation(name), Ref<CommandMotion>(), "the model has no animation called " + String(name));
	Ref<Animation> a = player->get_animation(name);
	Rig rig;
	rig.read(model);
	Node *base = player->get_node_or_null(player->get_root_node());
	const Tracks tracks(a, [&](const String &nodes, const String &bone) {
		Node *node = !base ? nullptr : nodes.is_empty() ? base : base->get_node_or_null(NodePath(nodes));
		if (!node) {
			return -1;
		}
		const String key = node == model ? String(".") : String(model->get_path_to(node));
		return rig.find(bone.is_empty() ? key : key + String(":") + bone);
	});
	bool loop = looped || a->get_loop_mode() != Animation::LOOP_NONE;
	int steps;
	Ref<CommandMotion> m = blank(rig, a->get_length(), rate, loop, steps);
	for (int s = 0; s < steps; s++) {
		std::vector<Transform3D> local = rig.local;
		tracks.at(s / double(m->rate), local);
		m->record(rig, s, local);
	}
	return m;
}

Ref<CommandMotion> CommandMotion::bake_poses(Node3D *model, double seconds, double rate, const Callable &pose) {
	ERR_FAIL_NULL_V(model, Ref<CommandMotion>());
	Rig rig;
	rig.read(model);
	int steps;
	Ref<CommandMotion> m = blank(rig, seconds, rate, true, steps);
	for (int s = 0; s < steps; s++) {
		Dictionary d = pose.call(s / double(m->rate));
		std::vector<Transform3D> local = rig.local;
		Array keys = d.keys();
		for (int k = 0; k < keys.size(); k++) {
			int part = rig.find(String(keys[k]));
			ERR_FAIL_COND_V_MSG(part < 0, Ref<CommandMotion>(), "no part called " + String(keys[k]));
			local[part] = local[part] * Transform3D(d[keys[k]]);
		}
		m->record(rig, s, local);
	}
	return m;
}

void CommandMotion::_bind_methods() {
	ClassDB::bind_static_method("CommandMotion", D_METHOD("bake", "model", "animation", "rate", "looped"), &CommandMotion::bake, DEFVAL(30.0), DEFVAL(false));
	ClassDB::bind_static_method("CommandMotion", D_METHOD("bake_poses", "model", "seconds", "rate", "pose"), &CommandMotion::bake_poses);
	ClassDB::bind_method(D_METHOD("get_steps"), &CommandMotion::get_steps);
	ClassDB::bind_method(D_METHOD("get_seconds"), &CommandMotion::get_seconds);
	ClassDB::bind_method(D_METHOD("get_bytes"), &CommandMotion::get_bytes);
	ClassDB::bind_method(D_METHOD("part_at", "seconds", "part"), &CommandMotion::part_at);
	ClassDB::bind_method(D_METHOD("set_parts", "parts"), &CommandMotion::set_parts);
	ClassDB::bind_method(D_METHOD("get_parts"), &CommandMotion::get_parts);
	ClassDB::bind_method(D_METHOD("set_data", "data"), &CommandMotion::set_data);
	ClassDB::bind_method(D_METHOD("get_data"), &CommandMotion::get_data);
	ClassDB::bind_method(D_METHOD("set_rate", "rate"), &CommandMotion::set_rate);
	ClassDB::bind_method(D_METHOD("get_rate"), &CommandMotion::get_rate);
	ClassDB::bind_method(D_METHOD("set_loop", "loop"), &CommandMotion::set_loop);
	ClassDB::bind_method(D_METHOD("get_loop"), &CommandMotion::get_loop);
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "parts"), "set_parts", "get_parts");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_BYTE_ARRAY, "data"), "set_data", "get_data");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rate"), "set_rate", "get_rate");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "loop"), "set_loop", "get_loop");
}
