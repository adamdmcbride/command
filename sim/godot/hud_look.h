// What the HUD wants to know of all the units at once: one pass over the list the
// snapshot was made from (barsim_published.h), in place of a script's loop over
// every unit's row. For the battles of ten thousand (TEN-K). The scripts that ask:
// command_hud_v1.gd (units_look), command_world_tags_v1.gd, command_notifications_v1.gd,
// command_sensor_coverage_v1.gd. Reads only; the simulation knows nothing of it.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include "barsim_native.h"

namespace godot {

class CommandHudLook : public RefCounted {
	GDCLASS(CommandHudLook, RefCounted)

protected:
	static void _bind_methods();

public:
	// What a kind of unit is (Flag); known once set.
	enum Flag { MOBILE = 1, BUILDER = 2, COMMANDER = 4, FACTORY = 8, FIGHTER = 16, SEEN_SAID = 32, READY_SAID = 64, KNOWN = 128 };

	void set_source(const Ref<BarSimNative>& sim, int64_t ally_team, int64_t team);
	void set_kind(int64_t def, int64_t flags, double cost, double radar, double los, double jammer, double sonar);
	// Reads the units anew where they differ from the last time. Answers the kinds of
	// unit it has not been told of: tell it, and ask again.
	PackedInt32Array refresh();
	PackedInt32Array staff() const { return staff_; }       // own finished builders, factories, commanders
	PackedInt32Array army() const { return army_; }         // own finished fighters
	int64_t commanders() const { return commanders_; }      // our side's, finished
	// Own units hit since the last look, and every commander: [id, hit, commander] each.
	PackedInt32Array attacks();
	// The world's tags (command_world_tags_v1.gd says what is in it).
	Dictionary tags(const Dictionary& options);
	// [what, definition, place] each: "ready", "lost" (own), "seen" (theirs); and the enemy
	// commanders in sight: ["commander", id, place].
	Array notices();
	// The sensor coverage's discs, 12 numbers each, and how many of each kind.
	Dictionary discs(double tile, double texel, double edge) const;
	// A new match.
	void reset();

private:
	struct Kind {
		uint8_t flags = 0;
		float cost = 0;
		float reach[4] = {0, 0, 0, 0};
	};
	struct Health { int32_t generation = -1; uint32_t look = 0; float points = 0; };
	struct Noted { int32_t generation = -1; uint32_t look = 0; int def = -1; bool built = false, listed = false; Vector3 at; };

	const barsim_godot::UnitsView* view() const;
	const Kind& kind(int def) const;
	static Vector3 place(const barsim_godot::UnitView& v) { return Vector3(v.pos.x, v.pos.y, v.pos.z); }

	Ref<BarSimNative> sim_;
	int ally_ = -1, team_ = -1;
	std::vector<Kind> kinds_;
	bool fresh_ = false;
	uint32_t serial_ = 0;
	PackedInt32Array staff_, army_;
	int64_t commanders_ = 0;
	uint32_t look_ = 0;                     // counts the looks: what was not seen in the last one is gone
	std::vector<Health> attack_health_, tag_health_;   // by unit id
	uint32_t attack_look_ = 0, tag_look_ = 0, notice_look_ = 0;
	std::vector<Noted> own_;                // by unit id
	std::vector<int> own_ids_;
	std::vector<int32_t> seen_, told_;      // by unit id: the generation of it said, or told of, already
};

}  // namespace godot
