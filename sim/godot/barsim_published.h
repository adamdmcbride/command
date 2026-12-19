// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
//
// What a snapshot says of the units and of what flies, as plain values: made from
// the simulation after a step, on the thread the step ran on, and compared there
// with what the last snapshot said. The main thread then only writes the
// differences into its rows (barsim_native.cpp, barsim_native_fx.cpp). No Godot
// in here: tests/test_published.cpp runs it headless, under ThreadSanitizer too.
//
// Two of each are kept (Published): one is what was told last and is read by
// nobody else, the other is made anew from the simulation and that one. Making it
// again, because something touched the simulation after the step, therefore does
// no harm.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "barsim/sim.h"

namespace barsim_godot {

// One unit as an ally team may be told of it.
struct UnitView {
	enum Field : uint32_t {
		POSITION = 1, VELOCITY = 2, HEADING = 4, HEALTH = 8, MAX_HEALTH = 16, BUILD = 32, SPEED = 64, PARALYZE = 128, BITS = 256, QUEUE = 512, MORE = 1024,
		SELF_D = 2048, FIRE = 4096, MOVE = 8192, EXPERIENCE = 16384, ALLY = 32768, AXES = 65536, AIR = 131072, CLOAKED = 262144,
	};
	enum Bit : uint8_t { BEING_BUILT = 1, DEAD = 2, STUNNED = 4, NEUTRAL = 8, CRASHING = 16, HIDDEN = 32, ACTIVATED = 64 };
	int id = -1;
	int32_t generation = 0;
	int8_t sight = 0;                   // 1 in sight, 2 a radar contact, 3 one whose kind is known
	bool allied = false, air = false, landed = false, autoland = false;
	bool known_before = false;          // (it was told of last time, as the same unit)
	bool row_kept = false;              // its row can be written into
	uint8_t bits = 0;
	uint16_t more = 0;                  // moving, repeating, waiting, carried (from bit 3)
	int def = -1, team = -1, ally_team = -1, queue = 0, self_d = 0, fire = 0, move = 0, heading = 0;
	float health = 0, max_health = 0, build = 0, paralyze = 0, experience = 0, speed = 0;
	barsim::Vec3 pos, velocity, front, right, up;
	uint32_t fields = 0;                // which differ from last time (row_kept only)
};

// A building as an ally team last saw it.
struct GhostView {
	int32_t generation = 0;
	int def = 0, team = 0;
	barsim::Vec3 pos;
	int16_t heading = 0;
	float build = 1.0f;
	bool shown = false;                 // (not in sight now)
	bool operator==(const GhostView& o) const {
		return generation == o.generation && def == o.def && team == o.team && pos.x == o.pos.x && pos.y == o.pos.y && pos.z == o.pos.z && heading == o.heading && build == o.build && shown == o.shown;
	}
};

struct UnitsView {
	int frame = -1, ally_team = -2;
	uint32_t serial = 0;
	bool los = false;
	bool same_members = false;          // the same units in the same order as last time
	std::vector<UnitView> units;        // in the simulation's order
	std::vector<int32_t> place;         // by unit id: where in `units`, -1 not told of
	std::vector<int32_t> changed;       // whose look changed (anything drawn but where it is)
	std::vector<int32_t> removed;       // told of last time, not now
	std::vector<int32_t> hurt;          // of those: whose health alone differs (the same unit, in sight, finished or not)
	std::vector<int32_t> rows;          // places in `units` whose row has anything to be written (the rest say what they said)
	std::vector<int32_t> contacts;      // places of radar contacts and of own hidden units
	std::vector<int32_t> self_d;        // whose self-destruct countdown runs
	bool same_contacts = false;         // the same rows as last time, in the same order
	bool same_sides = false;            // nobody came, went, changed hands or died: lists by side stay
	bool same_ghosts = false;           // the remembered buildings shown are the same ones, unchanged
	std::map<std::pair<int, int32_t>, GhostView> ghosts;   // by unit id and generation

	void Clear() {
		units.clear(); changed.clear(); removed.clear(); hurt.clear(); rows.clear(); contacts.clear(); self_d.clear();
	}
	const UnitView* Find(int id) const { return id >= 0 && size_t(id) < place.size() && place[size_t(id)] >= 0 ? &units[size_t(place[size_t(id)])] : nullptr; }
};

// `ally_team` as Sim's, -1: everything. `generations`: by unit id, how many units
// have had it.
void MakeUnits(const barsim::Sim& sim, int ally_team, const std::vector<int32_t>& generations, const UnitsView& before, UnitsView& out);

// What differs between two views of the same moment made in different ways, as text
// (at most `most`): the differences a follower took against one made from nothing.
void CompareUnits(const UnitsView& told, const UnitsView& anew, size_t most, std::vector<std::string>& out);

// Something in flight as an ally team may draw it.
struct FlyingView {
	int id = 0, def = -1, owner = -1, team = -1, owner_shown = -1, target_shown = -1, weapon_num = 0, piece = 0, model_piece = -1, explode_flags = 0, age = 0, ttl = 0;
	barsim::ProjectileType type = barsim::ProjectileType::Piece;
	float gravity = 0, cur_length = 0, spin_angle = 0;
	barsim::Vec3 pos, speed, dir, spin, start, target;   // dir: of the projectile, or of its speed
};

struct FlightView {
	int frame = -1, ally_team = -2;
	std::vector<FlyingView> all;        // in the simulation's order
};

void MakeFlight(barsim::Sim& sim, int ally_team, FlightView& out);

// What a feature's row said when it was last told, and what differs now.
struct FeatureSeen {
	int32_t told = -1;                  // the frame, -1: never
	float v[18] = {};                   // place, axes, radius, height; then health, what is left to reclaim, metal, energy
	int i[8] = {};
};
struct FeatureChange {
	int id = 0;
	bool placed = false;                // more than its health and what is in it
	FeatureSeen now;
};
struct FeaturesView {
	int frame = -1;
	std::vector<FeatureChange> changed; // in the simulation's order
	std::vector<int32_t> removed;       // ascending
	size_t count = 0;
};

// `told`: by feature id. `all`: every feature is a change.
void MakeFeatures(const barsim::Sim& sim, bool all, const std::vector<FeatureSeen>& told, FeaturesView& out);

template <class T>
struct Published {
	T told, next;
	bool fresh = false;                 // `next` is made and nothing has touched the simulation since
	void Take() {
		std::swap(told, next);
		fresh = false;
	}
};

}  // namespace barsim_godot
