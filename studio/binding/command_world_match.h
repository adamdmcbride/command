#pragma once
#include "command_battle.h"
#include "command_map.h"
#include <array>
#include <map>

// A disposable playtest of the current world. Only CommandBattle moves units,
// resolves shots and applies damage. Leaving restores the editor's live map.
class CommandWorldMatch {
	struct Piece {
		godot::Node3D *node = nullptr, *turret = nullptr, *ring = nullptr, *bar = nullptr, *flash = nullptr;
		godot::Vector2 at;
		int team = 0;
		bool base = false;
	};
	struct Depot {
		godot::Vector2 at;
		godot::MeshInstance3D *beacon = nullptr;
		int owner = -1;
	};
	godot::Node3D *root = nullptr;
	CommandMap *world = nullptr;
	godot::Ref<CommandBattle> battle;
	std::map<int, Piece> pieces;
	std::vector<godot::Vector2> route;
	std::array<Depot, 3> depots;
	int hq[2] = {}, stock[2] = {}, units[2] = {}, winner = -1;
	double clock = 0;
	godot::PackedInt32Array squad;
	void draw();
	void tick();
	int spawn(int team, bool base, godot::Vector2 at);
	bool buy(int team);

public:
	bool active() const { return root != nullptr; }
	static bool connected(const godot::PackedFloat32Array &height);
	const auto &lane() const { return route; }
	bool start(CommandMap *map, const godot::PackedFloat32Array &height);
	void end();
	void advance(double seconds);
	void select(godot::Vector2 at);
	void all();
	bool order(godot::Vector2 at);
	bool recruit() { return active() && buy(0); }
	godot::Vector2 centre() const;
	double distance() const;
	godot::String outcome() const;
	godot::String score() const;
	godot::String hint() const;
	godot::Dictionary report() const;
};
