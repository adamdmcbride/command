// The jointed parts of any model (a tree of nodes, bones included) at rest.
#pragma once
#include "common.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>

namespace command {
struct Rig {
	std::vector<String> names; // path from the model's root; "path:bone" for a bone
	std::vector<int> parent; // always earlier in the list; -1 for the root's own
	std::vector<Transform3D> local, rest; // in its parent, and in the model
	std::vector<Pose> joint, joint_back; // rest as a turn and a move
	struct Piece {
		MeshInstance3D *node;
		int part;
	};
	std::vector<Piece> pieces;
	std::vector<std::pair<Skeleton3D *, int>> skeletons; // and the part number of its first bone

	int find(const String &name) const {
		for (size_t i = 0; i < names.size(); i++) {
			if (names[i] == name) {
				return int(i);
			}
		}
		return -1;
	}
	int add(const String &name, int up, const Transform3D &t) {
		names.push_back(name);
		parent.push_back(up);
		local.push_back(t);
		rest.push_back(up >= 0 ? rest[up] * t : t);
		joint.push_back(Pose::from(rest.back().orthonormalized()));
		joint_back.push_back(joint.back().inverse());
		return int(names.size()) - 1;
	}
	void read(Node3D *root) {
		MeshInstance3D *own = Object::cast_to<MeshInstance3D>(root);
		if (own) {
			int part = add(".", -1, Transform3D());
			if (own->get_mesh().is_valid()) {
				pieces.push_back({ own, part });
			}
		}
		walk(root, "", own ? 0 : -1);
		if (names.empty()) {
			add(".", -1, Transform3D());
		}
	}
	void walk(Node *node, const String &path, int up) {
		for (int i = 0; i < node->get_child_count(); i++) {
			Node3D *n = Object::cast_to<Node3D>(node->get_child(i));
			if (!n) {
				continue;
			}
			String name = path.is_empty() ? String(n->get_name()) : path + String("/") + String(n->get_name());
			int part = add(name, up, n->get_transform());
			MeshInstance3D *m = Object::cast_to<MeshInstance3D>(n);
			if (m && m->get_mesh().is_valid()) {
				pieces.push_back({ m, part });
			}
			Skeleton3D *s = Object::cast_to<Skeleton3D>(n);
			if (s) {
				bones(s, name, part);
			}
			walk(n, name, part);
		}
	}
	void bones(Skeleton3D *s, const String &name, int up) {
		int first = int(names.size()), n = s->get_bone_count();
		skeletons.push_back({ s, first });
		// Godot keeps parents before children except in odd rigs; those are read as if hung from the skeleton
		for (int b = 0; b < n; b++) {
			int p = s->get_bone_parent(b);
			bool in_order = p >= 0 && p < b;
			add(name + String(":") + String(s->get_bone_name(b)), in_order ? first + p : up, in_order || p < 0 ? s->get_bone_rest(b) : s->get_bone_global_rest(b));
		}
	}
};
} // namespace command
