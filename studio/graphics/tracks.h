// An animation's keys for a model's parts, read in one way for characters and for crowds.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

#include <godot_cpp/classes/animation.hpp>

namespace command {
using namespace godot;

class Tracks {
	struct Track {
		int index, part, kind; // kind: 0 move, 1 turn, 2 scale, 3 euler turn, 4 all
	};
	Ref<Animation> from;
	std::vector<Track> tracks;

public:
	bool empty() const { return tracks.empty(); }

	// part_of(nodes, bone) -> the number of the part a path leads to, or -1; bone is empty for a node.
	template <class F>
	Tracks(const Ref<Animation> &p_from, F part_of) : from(p_from) {
		for (int t = 0; t < from->get_track_count(); t++) {
			if (!from->track_is_enabled(t)) {
				continue;
			}
			const NodePath path = from->track_get_path(t);
			const String nodes = path.get_concatenated_names(), sub = path.get_concatenated_subnames();
			const Animation::TrackType type = from->track_get_type(t);
			const bool value = type == Animation::TYPE_VALUE;
			int kind = -1;
			if (value) {
				kind = sub == "position" ? 0 : sub == "quaternion" ? 1 : sub == "scale" ? 2 : sub == "rotation" ? 3 : sub == "transform" ? 4 : -1;
			} else {
				kind = type == Animation::TYPE_POSITION_3D ? 0 : type == Animation::TYPE_ROTATION_3D ? 1 : type == Animation::TYPE_SCALE_3D ? 2 : -1;
			}
			const int part = kind < 0 ? -1 : part_of(nodes, value ? String() : sub);
			if (part >= 0) {
				tracks.push_back({ t, part, kind });
			}
		}
	}

	// Puts the parts it moves where they are at a time; the others stay. Each is told from its parent.
	void at(double seconds, std::vector<Transform3D> &local) const {
		const double when = std::min(seconds, double(from->get_length()));
		struct Part {
			bool touched = false;
			Vector3 move, size;
			Quaternion turn;
		};
		std::vector<Part> parts(local.size());
		for (const Track &k : tracks) {
			Part &p = parts[k.part];
			if (!p.touched) {
				const Transform3D &rest = local[k.part];
				p = { true, rest.origin, rest.basis.get_scale(), rest.basis.get_rotation_quaternion() };
			}
			const bool value = from->track_get_type(k.index) == Animation::TYPE_VALUE;
			const Variant v = value ? from->value_track_interpolate(k.index, when) : Variant();
			switch (k.kind) {
				case 0: p.move = value ? Vector3(v) : from->position_track_interpolate(k.index, when); break;
				case 1: p.turn = value ? Quaternion(v) : from->rotation_track_interpolate(k.index, when); break;
				case 2: p.size = value ? Vector3(v) : from->scale_track_interpolate(k.index, when); break;
				case 3: p.turn = Quaternion(Basis::from_euler(Vector3(v))); break;
				case 4: {
					const Transform3D x = v;
					p.turn = x.basis.get_rotation_quaternion();
					p.size = x.basis.get_scale();
					p.move = x.origin;
				} break;
			}
		}
		for (size_t i = 0; i < local.size(); i++) {
			const Part &p = parts[i];
			if (p.touched) { // a part shrunk to nothing must still be undone
				const Vector3 z(std::max(std::fabs(p.size.x), 1e-4f), std::max(std::fabs(p.size.y), 1e-4f), std::max(std::fabs(p.size.z), 1e-4f));
				local[i] = Transform3D(Basis(p.turn.normalized()) * Basis::from_scale(z), p.move);
			}
		}
	}
};
} // namespace command
