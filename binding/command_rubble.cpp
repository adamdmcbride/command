#include "command_rubble.h"

#include <algorithm>
#include <array>
#include <set>

using namespace godot;

struct World;
extern "C" {
uint32_t cp_add_hull(World *, const float *points, size_t count, const float *at, const float *turn, float mass);
void cp_remove(World *, uint32_t);
bool cp_get(const World *, uint32_t, float *out13);
void cp_set_motion(World *, uint32_t, const float *velocity, const float *spin);
}

static const size_t MOST = 600; // pieces about at once
static const double GOING = 0.5; // seconds to be gone

void *CommandRubble::handle() const {
	return world.is_valid() ? reinterpret_cast<void *>(int64_t(world->call("get_handle"))) : nullptr;
}

void CommandRubble::make(const Ref<CommandModel> &model, const Ref<RefCounted> &in, int count, int seed) {
	ERR_FAIL_COND_MSG(model.is_null(), "what is to break is a CommandModel: preload(\"res://models/x.gd\").new()");
	ERR_FAIL_COND_MSG(in.is_null() || !in->has_method("get_handle"), "pieces fall in a CommandPhysics");
	clear();
	world = in;
	pieces = model->broken(count, seed);
	corners.clear();
	beside.clear();
	whole = 0;
	for (const auto &piece : pieces) {
		whole += piece.volume;
		std::set<std::array<int, 3>> known; // a corner is in the mesh once for each face
		std::vector<Vector3> own;
		for (const Vector3 &point : piece.mesh->get_faces()) {
			const Vector3 p = point - piece.middle;
			if (known.insert({ int(Math::round(p.x * 1000)), int(Math::round(p.y * 1000)), int(Math::round(p.z * 1000)) }).second) {
				own.push_back(p);
			}
		}
		corners.push_back(own);
	}
}

// The body of a piece, by its middle: a lump just its shape. Pieces were cut by flat planes, so their lumps never overlap.
int64_t CommandRubble::stand(size_t piece, const Transform3D &at, double scale, double mass) {
	std::vector<float> points;
	for (const Vector3 &corner : corners[piece]) {
		const Vector3 p = corner * (scale * 0.98); // a little smaller, so that none is stuck between its neighbours
		points.insert(points.end(), { float(p.x), float(p.y), float(p.z) });
	}
	const Quaternion q = at.basis.get_rotation_quaternion();
	const float p[3] = { float(at.origin.x), float(at.origin.y), float(at.origin.z) }, t[4] = { float(q.x), float(q.y), float(q.z), float(q.w) };
	return cp_add_hull(static_cast<World *>(handle()), points.data(), points.size() / 3, p, t, mass);
}

// How far a place is from a triangle.
static real_t apart(const Vector3 &p, const Vector3 *c) {
	const Vector3 u = c[1] - c[0], v = c[2] - c[0], n = u.cross(v), w = p - c[0];
	const real_t under = n.length_squared();
	if (under > 1e-12f) {
		const real_t y = w.cross(v).dot(n) / under, z = u.cross(w).dot(n) / under;
		if (y >= 0 && z >= 0 && y + z <= 1) {
			return std::abs(w.dot(n)) / std::sqrt(under);
		}
	}
	real_t best = 1e30f;
	for (int i = 0; i < 3; i++) {
		const Vector3 along = c[(i + 1) % 3] - c[i];
		const real_t much = along.length_squared() > 0 ? Math::clamp((p - c[i]).dot(along) / along.length_squared(), real_t(0), real_t(1)) : 0;
		best = MIN(best, p.distance_to(c[i] + along * much));
	}
	return best;
}

// Two pieces touch where three corners or more lie on the other, not all in a line.
void CommandRubble::find_beside() {
	beside.assign(pieces.size(), {});
	std::vector<PackedVector3Array> faces;
	std::vector<AABB> boxes;
	for (const auto &piece : pieces) {
		faces.push_back(piece.mesh->get_faces());
		boxes.push_back(piece.mesh->get_aabb());
	}
	for (size_t i = 0; i < pieces.size(); i++) {
		for (size_t j = 0; j < i; j++) {
			const real_t near = MIN(boxes[i].size.length(), boxes[j].size.length()) * 0.01f;
			if (!boxes[i].grow(near).intersects(boxes[j])) {
				continue;
			}
			std::vector<Vector3> shared;
			for (const auto &[one, other] : { std::pair(i, j), std::pair(j, i) }) {
				for (const Vector3 &corner : corners[one]) {
					const Vector3 p = corner + pieces[one].middle;
					bool on = false;
					for (int k = 0; k + 2 < faces[other].size() && !on; k += 3) {
						on = apart(p, faces[other].ptr() + k) < near;
					}
					if (on && std::none_of(shared.begin(), shared.end(), [&](const Vector3 &known) { return known.distance_to(p) < near; })) {
						shared.push_back(p);
					}
				}
			}
			bool touch = false;
			for (size_t k = 2; k < shared.size() && !touch; k++) {
				const Vector3 u = shared[1] - shared[0], v = shared[k] - shared[0];
				touch = u.cross(v).length() > 0.1f * u.length() * v.length();
			}
			if (touch) {
				beside[i].push_back(j);
				beside[j].push_back(i);
			}
		}
	}
}

CommandRubble::Bit &CommandRubble::put(size_t i, const Transform3D &at, double mass, int wall) {
	const Vector3 scales = at.basis.get_scale();
	const double scale = (scales.x + scales.y + scales.z) / 3;
	const Basis turn(at.basis.get_rotation_quaternion());
	const Transform3D spot(turn, at.origin + turn.xform(pieces[i].middle * scale));
	const double share = mass * (whole > 0 ? MAX(pieces[i].volume / whole, 1e-3) : 1.0 / pieces.size());
	MeshInstance3D *node = memnew(MeshInstance3D);
	node->set_mesh(pieces[i].mesh);
	node->set_as_top_level(true);
	add_child(node);
	bits.push_back({ node, i, stand(i, spot, scale, wall ? 0 : share), scale, 0, spot, wall, share });
	place(bits.back());
	return bits.back();
}

// Away from the blow, and the nearer the faster.
void CommandRubble::fly(Bit &bit, const Vector3 &from, double speed, const Vector3 &motion) {
	const auto random = [this]() {
		chance ^= chance << 13;
		chance ^= chance >> 17;
		chance ^= chance << 5;
		return double(chance) / 4294967296.0 * 2 - 1;
	};
	const Vector3 off = bit.at.origin - from;
	const double size = pieces[bit.piece].size.length() * bit.scale;
	const double fast = speed / (1 + off.length() * 0.5);
	const Vector3 go = motion + (off.normalized() + Vector3(random(), random(), random()) * 0.3 + Vector3(0, 0.3, 0)) * fast;
	const Vector3 spin = Vector3(random(), random(), random()) * MIN(fast / MAX(size, 0.1), 12.0);
	const float v[3] = { float(go.x), float(go.y), float(go.z) }, s[3] = { float(spin.x), float(spin.y), float(spin.z) };
	cp_set_motion(static_cast<World *>(handle()), bit.body, v, s);
}

void CommandRubble::smash(const Transform3D &at, const Vector3 &from, double speed, double mass, const Vector3 &motion) {
	ERR_FAIL_COND_MSG(pieces.empty(), "make it first: rubble.make(model, world)");
	ERR_FAIL_COND_MSG(mass <= 0, "its pieces need a mass");
	chance = ++smashes * 2654435761u;
	for (size_t i = 0; i < pieces.size(); i++) {
		fly(put(i, at, mass, 0), from, speed, motion);
	}
}

int CommandRubble::stand_up(const Transform3D &at, double mass, const PackedVector3Array &held) {
	ERR_FAIL_COND_V_MSG(pieces.empty(), 0, "make it first: rubble.make(model, world)");
	ERR_FAIL_COND_V_MSG(mass <= 0, 0, "its pieces need a mass");
	if (beside.empty()) {
		find_beside();
	}
	AABB all = pieces[0].mesh->get_aabb();
	for (const auto &piece : pieces) {
		all = all.merge(piece.mesh->get_aabb());
	}
	std::vector<bool> ties(pieces.size());
	for (size_t i = 0; i < pieces.size(); i++) {
		const AABB box = pieces[i].mesh->get_aabb();
		ties[i] = held.is_empty() && box.position.y < all.position.y + all.size.y * 0.02f;
		for (const Vector3 &place : held) {
			ties[i] = ties[i] || box.grow(0.01f).has_point(place);
		}
	}
	ERR_FAIL_COND_V_MSG(std::none_of(ties.begin(), ties.end(), [](bool tie) { return tie; }), 0, "none of its pieces is where it is held: those places are the model's own");
	tied.push_back(ties);
	walls++;
	for (size_t i = 0; i < pieces.size(); i++) {
		put(i, at, mass, walls);
	}
	return walls;
}

int CommandRubble::hit(const Vector3 &at, double radius, double speed) {
	int fell = 0;
	chance = ++smashes * 2654435761u;
	World *in = static_cast<World *>(handle());
	const auto loosen = [&](Bit &bit, double fast) {
		cp_remove(in, bit.body);
		bit.body = stand(bit.piece, bit.at, bit.scale, bit.mass);
		bit.wall = 0;
		bit.age = 0;
		fly(bit, at, fast, Vector3());
		fell++;
	};
	std::set<int> hurt;
	for (Bit &bit : bits) {
		if (bit.wall == 0) {
			continue;
		}
		const CommandModel::Piece &piece = pieces[bit.piece];
		const Vector3 local = bit.at.affine_inverse().xform(at) / bit.scale + piece.middle;
		const AABB box = piece.mesh->get_aabb();
		// as far as its middle is within reach, or it is right there
		if (bit.at.origin.distance_to(at) <= radius || box.grow(radius * 0.1 / bit.scale).has_point(local)) {
			hurt.insert(bit.wall);
			loosen(bit, speed);
		}
	}
	for (const int wall : hurt) { // what nothing holds any more falls too
		std::vector<Bit *> standing(pieces.size());
		for (Bit &bit : bits) {
			if (bit.wall == wall) {
				standing[bit.piece] = &bit;
			}
		}
		std::vector<bool> safe(pieces.size());
		std::vector<size_t> next;
		for (size_t i = 0; i < pieces.size(); i++) {
			if (standing[i] && tied[wall - 1][i]) {
				safe[i] = true;
				next.push_back(i);
			}
		}
		while (!next.empty()) {
			const size_t i = next.back();
			next.pop_back();
			for (const size_t k : beside[i]) {
				if (standing[k] && !safe[k]) {
					safe[k] = true;
					next.push_back(k);
				}
			}
		}
		for (size_t i = 0; i < pieces.size(); i++) {
			if (standing[i] && !safe[i]) {
				loosen(*standing[i], speed * 0.1);
			}
		}
	}
	return fell;
}

void CommandRubble::place(Bit &bit) {
	const double left = bit.body >= 0 ? 1.0 : CLAMP(1 - bit.age / GOING, 0.001, 1.0);
	Transform3D at = bit.at;
	at.basis = at.basis.scaled_local(Vector3(1, 1, 1) * (bit.scale * left));
	bit.node->set_global_transform(at.translated_local(-pieces[bit.piece].middle));
}

void CommandRubble::_ready() {
	set_physics_process_priority(1000); // after the game's own step
}

void CommandRubble::_physics_process(double delta) {
	World *in = static_cast<World *>(handle());
	const size_t loose = std::count_if(bits.begin(), bits.end(), [](const Bit &bit) { return bit.wall == 0; });
	size_t extra = loose > MOST ? loose - MOST : 0;
	for (Bit &bit : bits) {
		if (bit.wall != 0) {
			continue;
		}
		bit.age += delta;
		float f[13];
		const bool there = bit.body >= 0 && cp_get(in, bit.body, f);
		if (there) {
			const Transform3D at(Basis(Quaternion(f[3], f[4], f[5], f[6])), Vector3(f[0], f[1], f[2]));
			if (at != bit.at) {
				bit.at = at;
				place(bit);
			}
		}
		if (bit.body >= 0 && (!there || (seconds > 0 && bit.age > seconds) || extra > 0 || bit.at.origin.y < -1000)) {
			cp_remove(in, bit.body);
			bit.body = -1;
			bit.age = 0;
		}
		extra -= extra > 0 ? 1 : 0;
		if (bit.body < 0) {
			place(bit);
		}
	}
	std::erase_if(bits, [](const Bit &bit) {
		const bool gone = bit.body < 0 && bit.age >= GOING;
		if (gone) {
			bit.node->queue_free();
		}
		return gone;
	});
}

void CommandRubble::clear() {
	World *in = static_cast<World *>(handle());
	for (const Bit &bit : bits) {
		if (bit.body >= 0) {
			cp_remove(in, bit.body);
		}
		bit.node->queue_free();
	}
	bits.clear();
	tied.clear();
	walls = 0;
}

void CommandRubble::_bind_methods() {
	ClassDB::bind_method(D_METHOD("make", "model", "world", "count", "seed"), &CommandRubble::make, DEFVAL(12), DEFVAL(1));
	ClassDB::bind_method(D_METHOD("smash", "at", "from", "speed", "mass", "motion"), &CommandRubble::smash, DEFVAL(5.0), DEFVAL(20.0), DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("stand", "at", "mass", "held"), &CommandRubble::stand_up, DEFVAL(200.0), DEFVAL(PackedVector3Array()));
	ClassDB::bind_method(D_METHOD("hit", "at", "radius", "speed"), &CommandRubble::hit, DEFVAL(5.0));
	ClassDB::bind_method(D_METHOD("clear"), &CommandRubble::clear);
	ClassDB::bind_method(D_METHOD("get_count"), &CommandRubble::get_count);
	ClassDB::bind_method(D_METHOD("set_seconds", "seconds"), &CommandRubble::set_seconds);
	ClassDB::bind_method(D_METHOD("get_seconds"), &CommandRubble::get_seconds);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "seconds"), "set_seconds", "get_seconds");
}
