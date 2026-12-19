// A player that goes everywhere it can, to find where one gets stuck, falls out, or cannot get to. It learns which way each press
// moves the one it plays, then heads for where it has been least. With nothing new for long, it goes back, by ways that it knows, to the edge of
// where it has been: as in Go-Explore (Ecoffet and others, 2021).
#pragma once
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/input_map.hpp>
#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/script.hpp>

#include <array>
#include <functional>
#include <map>
#include <set>
#include <vector>

class Explorer {
	using Cell = std::array<int, 3>;
	struct Try {
		std::vector<int> presses;
		godot::Vector3 moves; // a turn of this, lately
		int times = 0;
	};
	struct Trouble {
		godot::Vector3 at;
		int64_t frame;
		int turns;
	};

	godot::Ref<godot::RandomNumberGenerator> chance;
	std::vector<godot::String> actions;
	std::vector<Try> tries;
	std::vector<bool> useful; // an action that moved it
	std::vector<std::pair<uint64_t, std::array<godot::Vector3, 2>>> probes; // who may be the one: where it was, how it moved
	std::vector<double> idle, busy;
	std::vector<std::pair<godot::String, std::array<double, 3>>> numbers; // the scene's own: first, least, most
	std::map<Cell, int> been;
	std::map<Cell, std::map<Cell, int>> roads; // from each cell, the try that once led to another
	struct Wish {
		uint64_t id;
		godot::String name;
		double nearest;
	};
	std::vector<Wish> wishes; // areas: gems, doors, goals
	Cell aim{}; // a cell to go back to, by the roads
	int returning = 0; // turns left to get there
	int dull = 0; // turns since anywhere new
	std::vector<godot::Vector3> trail;
	std::vector<Trouble> stuck;
	std::set<Cell> stuck_at;
	godot::Vector3 low, high, start, last, goal;
	int64_t fell = 0;
	godot::Vector3 fell_at;
	std::vector<double> moves; // how far in each turn, lately
	double quick = 0; // a long one of those
	double cell = 0;
	int phase = 0; // of finding out who; then -1
	int now = -1; // the try being made
	int held = 0; // turns left of it
	int going = 0; // turns left to get to the goal
	int away = 0, still = 0;
	bool flat = false; // 2D
	uint64_t who = 0;
	godot::String asked; // an expression for where it is

	Cell in(const godot::Vector3 &at) const {
		return { int(godot::Math::floor(at.x / cell)), int(godot::Math::floor(at.y / cell / (flat ? 1 : 4))), int(godot::Math::floor(at.z / cell)) };
	}
	static bool place(godot::Object *thing, godot::Vector3 &at) {
		if (godot::Node3D *solid = godot::Object::cast_to<godot::Node3D>(thing)) {
			at = solid->get_global_position();
			return true;
		}
		if (godot::Node2D *flat = godot::Object::cast_to<godot::Node2D>(thing)) {
			const godot::Vector2 p = flat->get_global_position();
			at = godot::Vector3(p.x, p.y, 0);
			return true;
		}
		return false;
	}
	void gather(godot::Node *node, int depth);
	bool where(godot::Vector3 &at, const std::function<godot::Variant(const godot::String &)> &eval);
	int back(const Cell &from);
	int choose(const godot::Vector3 &at);
	void count(godot::Node *scene);

public:
	using Press = std::function<void(const godot::String &, bool)>;
	using Eval = std::function<godot::Variant(const godot::String &)>;

	static constexpr int TURN = 12; // frames
	Explorer(const godot::Ref<godot::RandomNumberGenerator> &chance, const godot::String &asked) : chance(chance), asked(asked) {}
	// One turn. False, and why, if it cannot play.
	godot::String turn(godot::Node *scene, int64_t frame, const Press &press, const Eval &eval);
	void let_go(const Press &press);
	godot::Dictionary told(godot::Node *scene);
};
