// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Adam McBride. MIT: the terms are in LICENSE-MIT.txt beside this file.
//
// How many effects of a class may be drawn at once, and which give way. It knows no
// game and no renderer: who draws asks before making one (request), says what it
// cost (note_cost) and takes away what it is told to (take_evicted). A class is
// critical (what a player must see: always admitted, never evicted), feedback,
// ambience or kept: a small share of its own (wreck smoke at the smallest levels,
// owner 2026-11-26) that the others neither take nor are refused for; while it has
// no limits of its own it is ambience. The levels' numbers are the client's
// (foundation/effect_budget_v1.gd).
// Presentation only, and it measures wall time: nothing in the simulation may read it.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/vector3.hpp>

namespace godot {

class EffectBudget : public RefCounted {
	GDCLASS(EffectBudget, RefCounted)

protected:
	static void _bind_methods();

public:
	enum Class { CRITICAL, FEEDBACK, AMBIENCE, KEPT, CLASSES };

	// Off (as made): everything is admitted and nothing is remembered.
	void set_enabled(bool on);
	bool is_enabled() const { return enabled_; }
	// {"total", "per_area" (effects at once), "distance" (farther is not made),
	// "pixels" (smaller on the screen is not made), "usec" (main thread time a
	// frame)}; what is left out or negative is without limit. Of CRITICAL only
	// counted, never applied. KEPT with limits (any) is a share of its own: held to
	// them alone, not to set_most, and put out only for one of its own; without
	// (an empty dictionary) what is asked of it is asked of AMBIENCE.
	void set_limits(int64_t kind, const Dictionary& limits);
	// Over all classes: `weight` at once (particles, say), `usec` a frame. Critical
	// ones count and are not held to it: the others make room.
	void set_most(double weight, int64_t usec);
	void set_area(double size);            // of the squares per_area counts in
	// `scale`: pixels a unit is high at distance 1 (at any distance, if flat)
	void set_view(const Vector3& eye, const Vector3& forward, double scale, bool flat);
	// Once a drawn frame, with the effects' own clock (any unit; `until` is on it).
	void begin_frame(double now);
	// An id to draw it under, or 0: not to be drawn. `evict`: others may be put out
	// for it (they are in the next take_evicted); without, it has to fit.
	int64_t request(int64_t kind, const Vector3& at, double radius, double weight, double until, bool evict);
	void extend(int64_t id, double until, double weight);
	void release(int64_t id);
	bool has(int64_t id) const;
	void note_cost(int64_t kind, int64_t usec);
	PackedInt64Array take_evicted();
	void clear();
	// For each class {"live", "admitted", "refused", "evicted", "usec", "mean_usec"}, "weight".
	Dictionary counts() const;

private:
	struct Limits { int total = -1, per_area = -1, usec = -1; float distance = -1.0f, pixels = -1.0f; };
	struct Entry { Vector3 at; float radius = 0, weight = 0; double born = 0, until = 0; int kind = -1, place = 0; uint32_t serial = 0; uint64_t area = 0; };
	struct Count { int64_t admitted = 0, refused = 0, evicted = 0, usec = 0, costed = 0; };

	float pixels_of(const Vector3& at, float radius) const;
	float importance(const Entry& e) const;
	uint64_t area_of(const Vector3& at) const;
	int weakest(int kind, bool in_area, uint64_t area, float* how) const;
	void drop(int slot);
	void evict(int slot);
	const Entry* find(int64_t id) const;

	int class_of(int64_t kind) const { return kind == KEPT && !kept_ ? int(AMBIENCE) : int(kind); }
	// what all weigh together counts it, and only these make room for others
	static bool gives_way(int kind) { return kind != CRITICAL && kind != KEPT; }

	bool enabled_ = false, flat_ = false, viewed_ = false, kept_ = false;
	Limits limits_[CLASSES];
	Count counts_[CLASSES];
	int64_t spent_[CLASSES] = {}, spent_all_ = 0, usec_ = -1;
	double mean_[CLASSES] = {}, weight_ = -1, live_weight_ = 0, now_ = 0;
	float area_size_ = 512.0f, scale_ = 1.0f;
	Vector3 eye_, forward_ = Vector3(0, 0, -1);
	std::vector<Entry> entries_;
	std::vector<int> free_, of_[CLASSES];  // of_: the live ones of a class
	std::unordered_map<uint64_t, int> areas_[CLASSES];
	PackedInt64Array evicted_;
	uint32_t serial_ = 0;
};

}  // namespace godot
