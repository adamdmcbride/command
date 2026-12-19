// What playing a game's steps again needs (command_again.cpp).
#pragma once
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// One of our classes that a game's steps change, and that can be as it was again.
struct CommandKept {
	virtual std::shared_ptr<void> keep() const = 0;
	virtual void go_back(const void *to) = 0;
	virtual void settled() {} // the steps since have been played again
	virtual int64_t hash_now() const { return 0; } // 0: it need not be the same for all, and has nothing to tell
	// what it is like now: each value by its name, in words
	virtual void tell_now(godot::Dictionary &all, const godot::String &at) const {}
};

// Whether a step is being played that can be played again; and whether it was played already.
bool command_in_step();
bool command_in_step_again();
// What is only drawn, and not again when a step is: how long that takes is no cost of playing steps again.
struct CommandOnlyDrawn {
	uint64_t from;
	CommandOnlyDrawn();
	~CommandOnlyDrawn();
};
// Something a step did cannot be taken back: steps are not played again in this game.
void command_for_good(const char *what);

// A sound or a sight that a step wants, when that step was played before and it was heard or seen then: the number it got. Else -1:
// play it, and say what number it has.
int64_t command_before(const godot::String &what, const godot::Vector3 &at);
int64_t command_now(const godot::String &what, const godot::Vector3 &at, int64_t number);

// The nodes that something of ours puts where they are: not the game's to keep.
extern std::unordered_set<uint64_t> command_drawn;

// Things that others' orders have put elsewhere than was guessed are drawn gliding there.
class CommandGlide {
	struct Off {
		godot::Vector3 by;
		godot::Quaternion turn;
	};
	std::unordered_map<uint64_t, Off> offs;
	std::unordered_map<uint64_t, godot::Transform3D> before;

public:
	// Where each was before the steps were played again, and is after.
	void begin() { before.clear(); }
	void was(uint64_t thing, const godot::Transform3D &at) { before[thing] = at; }
	void is(uint64_t thing, const godot::Transform3D &at);
	const std::unordered_map<uint64_t, godot::Transform3D> &all_before() const { return before; }
	// A new step: they are nearer.
	void fade();
	std::vector<uint64_t> gliding() const {
		std::vector<uint64_t> all;
		for (const auto &[thing, off] : offs) {
			all.push_back(thing);
		}
		return all;
	}
	void forget(uint64_t thing) { offs.erase(thing); before.erase(thing); }
	// Where it is drawn.
	godot::Transform3D of(uint64_t thing, godot::Transform3D at) const;
};
// Where what goes with a CommandPhysics' body is drawn.
godot::Vector3 command_glide(godot::Object *physics, int64_t body);
