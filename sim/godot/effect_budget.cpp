// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Adam McBride. MIT: the terms are in LICENSE-MIT.txt beside this file.

#include "effect_budget.h"

#include <algorithm>
#include <cmath>

#include <godot_cpp/core/class_db.hpp>

namespace godot {

namespace {

constexpr int SLOT_BITS = 24;

int64_t id_of(int slot, uint32_t serial) { return int64_t(serial) << SLOT_BITS | slot; }

}  // namespace

void EffectBudget::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "on"), &EffectBudget::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &EffectBudget::is_enabled);
	ClassDB::bind_method(D_METHOD("set_limits", "kind", "limits"), &EffectBudget::set_limits);
	ClassDB::bind_method(D_METHOD("set_most", "weight", "usec"), &EffectBudget::set_most);
	ClassDB::bind_method(D_METHOD("set_area", "size"), &EffectBudget::set_area);
	ClassDB::bind_method(D_METHOD("set_view", "eye", "forward", "scale", "flat"), &EffectBudget::set_view);
	ClassDB::bind_method(D_METHOD("begin_frame", "now"), &EffectBudget::begin_frame);
	ClassDB::bind_method(D_METHOD("request", "kind", "at", "radius", "weight", "until", "evict"), &EffectBudget::request, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("extend", "id", "until", "weight"), &EffectBudget::extend);
	ClassDB::bind_method(D_METHOD("release", "id"), &EffectBudget::release);
	ClassDB::bind_method(D_METHOD("has", "id"), &EffectBudget::has);
	ClassDB::bind_method(D_METHOD("note_cost", "kind", "usec"), &EffectBudget::note_cost);
	ClassDB::bind_method(D_METHOD("take_evicted"), &EffectBudget::take_evicted);
	ClassDB::bind_method(D_METHOD("clear"), &EffectBudget::clear);
	ClassDB::bind_method(D_METHOD("counts"), &EffectBudget::counts);
}

void EffectBudget::set_enabled(bool on) {
	if (enabled_ == on) return;
	enabled_ = on;
	clear();
}

void EffectBudget::set_limits(int64_t kind, const Dictionary& d) {
	if (kind < 0 || kind >= CLASSES) return;
	Limits& l = limits_[kind];
	if (kind == KEPT) kept_ = !d.is_empty();
	l.total = int(int64_t(d.get("total", -1)));
	l.per_area = int(int64_t(d.get("per_area", -1)));
	l.usec = int(int64_t(d.get("usec", -1)));
	l.distance = float(double(d.get("distance", -1.0)));
	l.pixels = float(double(d.get("pixels", -1.0)));
}

void EffectBudget::set_most(double weight, int64_t usec) {
	weight_ = weight;
	usec_ = usec;
}

void EffectBudget::set_area(double size) {
	area_size_ = float(std::max(size, 1.0));
	for (int kind = 0; kind < CLASSES; ++kind) {
		areas_[kind].clear();
		for (const int slot : of_[kind]) {
			entries_[size_t(slot)].area = area_of(entries_[size_t(slot)].at);
			++areas_[kind][entries_[size_t(slot)].area];
		}
	}
}

void EffectBudget::set_view(const Vector3& eye, const Vector3& forward, double scale, bool flat) {
	eye_ = eye;
	forward_ = forward;
	scale_ = float(scale);
	flat_ = flat;
	viewed_ = true;
}

void EffectBudget::begin_frame(double now) {
	now_ = now;
	std::fill(spent_, spent_ + CLASSES, int64_t(0));
	spent_all_ = 0;
	for (auto& live : of_)
		for (size_t n = 0; n < live.size();)
			if (entries_[size_t(live[n])].until <= now) drop(live[n]);
			else ++n;
}

uint64_t EffectBudget::area_of(const Vector3& at) const {
	const int32_t x = int32_t(std::floor(at.x / area_size_)), z = int32_t(std::floor(at.z / area_size_));
	return uint64_t(uint32_t(x)) << 32 | uint32_t(z);
}

// How large it is on the screen; what is behind the camera has none.
float EffectBudget::pixels_of(const Vector3& at, float radius) const {
	if (!viewed_) return INFINITY;
	const float ahead = float((at - eye_).dot(forward_));
	if (ahead < -radius) return 0.0f;
	if (flat_) return 2.0f * radius * scale_;
	return 2.0f * radius * scale_ / std::max(float((at - eye_).length()), 1.0f);
}

// What a player would miss: its size, less as it burns out.
float EffectBudget::importance(const Entry& e) const {
	const double life = e.until - e.born;
	const float left = life > 0.0 ? float(std::clamp((e.until - now_) / life, 0.0, 1.0)) : 0.0f;
	return (viewed_ ? pixels_of(e.at, e.radius) : e.radius) * left;
}

// The least important one of a class; of equals the one that came first.
int EffectBudget::weakest(int kind, bool in_area, uint64_t area, float* how) const {
	int found = -1;
	float least = INFINITY;
	uint32_t serial = 0;
	for (const int slot : of_[kind]) {
		const Entry& e = entries_[size_t(slot)];
		if (in_area && e.area != area) continue;
		const float value = importance(e);
		if (found < 0 || value < least || (value == least && int32_t(e.serial - serial) < 0)) {
			found = slot;
			least = value;
			serial = e.serial;
		}
	}
	*how = least;
	return found;
}

void EffectBudget::drop(int slot) {
	Entry& e = entries_[size_t(slot)];
	std::vector<int>& live = of_[e.kind];
	live[size_t(e.place)] = live.back();
	entries_[size_t(live.back())].place = e.place;
	live.pop_back();
	const auto area = areas_[e.kind].find(e.area);
	if (area != areas_[e.kind].end() && --area->second <= 0) areas_[e.kind].erase(area);
	live_weight_ -= e.weight;
	e.kind = -1;
	free_.push_back(slot);
}

void EffectBudget::evict(int slot) {
	evicted_.push_back(id_of(slot, entries_[size_t(slot)].serial));
	++counts_[entries_[size_t(slot)].kind].evicted;
	drop(slot);
}

int64_t EffectBudget::request(int64_t wanted, const Vector3& at, double radius, double weight, double until, bool may_evict) {
	if (!enabled_ || wanted < 0 || wanted >= CLASSES) return 1;
	const int kind = class_of(wanted);
	const Limits& l = limits_[kind];
	Count& count = counts_[kind];
	const uint64_t area = area_of(at);
	Entry fresh;
	fresh.at = at;
	fresh.radius = float(radius);
	fresh.weight = float(std::max(weight, 0.0));
	fresh.born = now_;
	fresh.until = std::max(until, now_);
	const float value = viewed_ ? pixels_of(at, fresh.radius) : fresh.radius;
	const auto refused = [&]() -> int64_t {
		++count.refused;
		return 0;
	};
	if (kind != CRITICAL) {
		if (l.total == 0 || l.per_area == 0) return refused();
		if (viewed_ && l.distance >= 0.0f && at.distance_to(eye_) > l.distance + fresh.radius) return refused();
		if (l.pixels >= 0.0f && value < l.pixels) return refused();
		if (l.usec >= 0 && double(spent_[kind]) + mean_[kind] > double(l.usec)) return refused();
		if (kind != KEPT && usec_ >= 0 && double(spent_all_) + mean_[kind] > double(usec_)) return refused();
		// its own kind's places: the least important one gives way, if less so.
		// Both places are found before either is taken.
		int victims[2] = {-1, -1};
		float least = 0.0f;
		if (l.per_area > 0) {
			const auto there = areas_[kind].find(area);
			if (there != areas_[kind].end() && there->second >= l.per_area) {
				victims[0] = weakest(kind, true, area, &least);
				if (!may_evict || victims[0] < 0 || least >= value) return refused();
			}
		}
		if (victims[0] < 0 && l.total > 0 && int(of_[kind].size()) >= l.total) {
			victims[1] = weakest(kind, false, 0, &least);
			if (!may_evict || victims[1] < 0 || least >= value) return refused();
		}
		const int victim = std::max(victims[0], victims[1]);
		// what all weigh together: the classes below make room first, then its own
		// (a kept share is held to its own limits only)
		if (weight_ >= 0.0 && kind != KEPT) {
			const double room = weight_ - live_weight_ + (victim >= 0 ? double(entries_[size_t(victim)].weight) : 0.0);
			if (double(fresh.weight) > room) {
				double below = room;
				for (int other = kind + 1; other < CLASSES; ++other)
					if (gives_way(other))
						for (const int slot : of_[other]) below += double(entries_[size_t(slot)].weight);
				for (const int slot : of_[kind])
					if (slot != victim && importance(entries_[size_t(slot)]) < value) below += double(entries_[size_t(slot)].weight);
				if (!may_evict || double(fresh.weight) > below) return refused();
			}
		}
		if (victim >= 0) evict(victim);
	}
	if (weight_ >= 0.0 && may_evict && kind != KEPT) {
		for (int other = CLASSES - 1; other > CRITICAL && other >= kind; --other)
			while (gives_way(other) && live_weight_ + double(fresh.weight) > weight_) {
				float least = 0.0f;
				const int slot = weakest(other, false, 0, &least);
				if (slot < 0 || (other == kind && least >= value)) break;
				evict(slot);
			}
	}
	int slot;
	if (!free_.empty()) {
		slot = free_.back();
		free_.pop_back();
	} else {
		if (entries_.size() >= size_t(1) << SLOT_BITS) return kind == CRITICAL ? 1 : refused();
		slot = int(entries_.size());
		entries_.emplace_back();
	}
	fresh.kind = kind;
	fresh.area = area;
	fresh.place = int(of_[kind].size());
	if (++serial_ == 0) ++serial_;
	fresh.serial = serial_;
	entries_[size_t(slot)] = fresh;
	of_[kind].push_back(slot);
	++areas_[kind][area];
	live_weight_ += double(fresh.weight);
	++count.admitted;
	return id_of(slot, fresh.serial);
}

const EffectBudget::Entry* EffectBudget::find(int64_t id) const {
	const int64_t slot = id & ((int64_t(1) << SLOT_BITS) - 1);
	if (id <= 1 || slot >= int64_t(entries_.size())) return nullptr;
	const Entry& e = entries_[size_t(slot)];
	return e.kind >= 0 && int64_t(e.serial) == id >> SLOT_BITS ? &e : nullptr;
}

void EffectBudget::extend(int64_t id, double until, double weight) {
	Entry* e = const_cast<Entry*>(find(id));
	if (e == nullptr) return;
	e->until = until;
	if (weight < 0.0) return;
	live_weight_ += weight - double(e->weight);
	e->weight = float(weight);
}

void EffectBudget::release(int64_t id) {
	if (find(id) != nullptr) drop(int(id & ((int64_t(1) << SLOT_BITS) - 1)));
}

bool EffectBudget::has(int64_t id) const { return find(id) != nullptr; }

void EffectBudget::note_cost(int64_t wanted, int64_t usec) {
	if (!enabled_ || wanted < 0 || wanted >= CLASSES || usec < 0) return;
	const int kind = class_of(wanted);
	spent_[kind] += usec;
	spent_all_ += usec;
	counts_[kind].usec += usec;
	++counts_[kind].costed;
	mean_[kind] += (double(usec) - mean_[kind]) * (counts_[kind].costed < 16 ? 1.0 / double(counts_[kind].costed) : 1.0 / 16.0);
}

PackedInt64Array EffectBudget::take_evicted() {
	const PackedInt64Array out = evicted_;
	evicted_ = PackedInt64Array();
	return out;
}

void EffectBudget::clear() {
	entries_.clear();
	free_.clear();
	for (auto& live : of_) live.clear();
	for (auto& areas : areas_) areas.clear();
	evicted_ = PackedInt64Array();
	live_weight_ = 0;
	std::fill(spent_, spent_ + CLASSES, int64_t(0));
	std::fill(mean_, mean_ + CLASSES, 0.0);
	spent_all_ = 0;
	for (Count& count : counts_) count = Count();
}

Dictionary EffectBudget::counts() const {
	static const char* const names[CLASSES] = {"critical", "feedback", "ambience", "kept"};
	Dictionary result;
	for (int kind = 0; kind < CLASSES; ++kind) {
		Dictionary d;
		d["live"] = int64_t(of_[kind].size());
		d["admitted"] = counts_[kind].admitted;
		d["refused"] = counts_[kind].refused;
		d["evicted"] = counts_[kind].evicted;
		d["usec"] = counts_[kind].usec;
		d["mean_usec"] = mean_[kind];
		result[String(names[kind])] = d;
	}
	result["weight"] = live_weight_;
	return result;
}

}  // namespace godot
