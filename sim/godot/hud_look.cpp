// See hud_look.h.
#include "hud_look.h"

#include <algorithm>
#include <cmath>

#include <godot_cpp/core/class_db.hpp>

using namespace godot;
using barsim_godot::UnitView;
using barsim_godot::UnitsView;

namespace {

// Places sorted into squares, to ask for those near one without looking at all of them.
class Squares {
public:
	Squares(const std::vector<Vector3>& places, float size) : size_(std::max(size, 1.0f)) {
		if (places.empty()) return;
		low_ = high_ = Vector2(places[0].x, places[0].z);
		for (const Vector3& p : places) {
			low_ = Vector2(std::min(low_.x, p.x), std::min(low_.y, p.z));
			high_ = Vector2(std::max(high_.x, p.x), std::max(high_.y, p.z));
		}
		// (a unit flung far off the map must not make a million squares)
		while ((high_.x - low_.x) / size_ > 512 || (high_.y - low_.y) / size_ > 512) size_ *= 2;
		wide_ = int((high_.x - low_.x) / size_) + 1;
		deep_ = int((high_.y - low_.y) / size_) + 1;
		squares_.resize(size_t(wide_) * size_t(deep_));
	}
	int at(const Vector3& p) const { return column(p.x) + row(p.z) * wide_; }
	std::vector<int>& square(int i) { return squares_[size_t(i)]; }
	// Calls f(entry) for what is in the squares round a place, until it answers true.
	template <class F>
	bool round(const Vector3& p, F f) const {
		if (squares_.empty()) return false;
		const int cx = int(std::floor((p.x - low_.x) / size_)), cz = int(std::floor((p.z - low_.y) / size_));
		for (int z = std::max(cz - 1, 0); z <= std::min(cz + 1, deep_ - 1); ++z)
			for (int x = std::max(cx - 1, 0); x <= std::min(cx + 1, wide_ - 1); ++x)
				for (const int entry : squares_[size_t(x + z * wide_)])
					if (f(entry)) return true;
		return false;
	}

private:
	int column(float x) const { return std::clamp(int(std::floor((x - low_.x) / size_)), 0, wide_ - 1); }
	int row(float z) const { return std::clamp(int(std::floor((z - low_.y) / size_)), 0, deep_ - 1); }
	float size_;
	Vector2 low_, high_;
	int wide_ = 0, deep_ = 0;
	std::vector<std::vector<int>> squares_;
};

struct Group {
	Vector3 at, sum;
	std::vector<int> members;               // places in the list grouped
};

// Units into groups: each joins the first group whose middle is within `reach`, the
// middle moving with it, else begins one (as the script grouped them).
std::vector<Group> groups_of(const std::vector<Vector3>& places, float reach) {
	std::vector<Group> groups;
	Squares squares(places, reach);
	for (size_t i = 0; i < places.size(); ++i) {
		int best = -1;
		squares.round(places[i], [&](int g) {
			if ((best < 0 || g < best) && groups[size_t(g)].at.distance_to(places[i]) <= reach) best = g;
			return false;
		});
		if (best < 0) {
			groups.push_back({places[i], places[i], {int(i)}});
			squares.square(squares.at(places[i])).push_back(int(groups.size()) - 1);
			continue;
		}
		Group& group = groups[size_t(best)];
		const int before = squares.at(group.at);
		group.sum += places[i];
		group.members.push_back(int(i));
		group.at = group.sum / float(group.members.size());
		const int after = squares.at(group.at);
		if (after != before) {
			std::vector<int>& left = squares.square(before);
			left.erase(std::find(left.begin(), left.end(), best));
			squares.square(after).push_back(best);
		}
	}
	return groups;
}

Squares sorted(const std::vector<Vector3>& places, float reach) {
	Squares squares(places, reach);
	for (size_t i = 0; i < places.size(); ++i) squares.square(squares.at(places[i])).push_back(int(i));
	return squares;
}

bool any_near(const Squares& squares, const std::vector<Vector3>& places, const Vector3& at, float reach) {
	return squares.round(at, [&](int i) { return places[size_t(i)].distance_to(at) <= reach; });
}

template <class T>
T& entry(std::vector<T>& list, int id, const T& none = T()) {
	if (size_t(id) >= list.size()) list.resize(std::max(size_t(id) + 1, list.size() * 2), none);
	return list[size_t(id)];
}

}  // namespace

void CommandHudLook::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_source", "sim", "ally_team", "team"), &CommandHudLook::set_source);
	ClassDB::bind_method(D_METHOD("set_kind", "def", "flags", "cost", "radar", "los", "jammer", "sonar"), &CommandHudLook::set_kind);
	ClassDB::bind_method(D_METHOD("refresh"), &CommandHudLook::refresh);
	ClassDB::bind_method(D_METHOD("staff"), &CommandHudLook::staff);
	ClassDB::bind_method(D_METHOD("army"), &CommandHudLook::army);
	ClassDB::bind_method(D_METHOD("commanders"), &CommandHudLook::commanders);
	ClassDB::bind_method(D_METHOD("attacks"), &CommandHudLook::attacks);
	ClassDB::bind_method(D_METHOD("tags", "options"), &CommandHudLook::tags);
	ClassDB::bind_method(D_METHOD("notices"), &CommandHudLook::notices);
	ClassDB::bind_method(D_METHOD("discs", "tile", "texel", "edge"), &CommandHudLook::discs);
	ClassDB::bind_method(D_METHOD("reset"), &CommandHudLook::reset);
}

const UnitsView* CommandHudLook::view() const { return sim_.is_valid() ? &sim_->told_units() : nullptr; }

const CommandHudLook::Kind& CommandHudLook::kind(int def) const {
	static const Kind none;
	return def >= 0 && size_t(def) < kinds_.size() ? kinds_[size_t(def)] : none;
}

void CommandHudLook::set_source(const Ref<BarSimNative>& sim, int64_t ally_team, int64_t team) {
	if (sim == sim_ && int(ally_team) == ally_ && int(team) == team_) return;
	if (sim != sim_) kinds_.clear();        // (another game's units, perhaps)
	sim_ = sim;
	ally_ = int(ally_team);
	team_ = int(team);
	reset();
}

void CommandHudLook::set_kind(int64_t def, int64_t flags, double cost, double radar, double los, double jammer, double sonar) {
	if (def < 0 || def > 1000000) return;
	if (size_t(def) >= kinds_.size()) kinds_.resize(size_t(def) + 1);
	Kind& k = kinds_[size_t(def)];
	k.flags = uint8_t(flags | KNOWN);
	k.cost = float(cost);
	const double reach[] = {radar, los, jammer, sonar};
	for (int i = 0; i < 4; ++i) k.reach[i] = float(reach[i]);
	fresh_ = false;
}

void CommandHudLook::reset() {
	fresh_ = false;
	attack_health_.clear();
	tag_health_.clear();
	own_.clear();
	own_ids_.clear();
	seen_.clear();
	told_.clear();
}

PackedInt32Array CommandHudLook::refresh() {
	PackedInt32Array unknown;
	const UnitsView* units = view();
	if (units == nullptr || (fresh_ && serial_ == units->serial)) return unknown;
	serial_ = units->serial;
	fresh_ = true;
	std::vector<int> staff, army;
	commanders_ = 0;
	for (const UnitView& v : units->units) {
		if (v.def < 0) continue;
		const Kind& k = kind(v.def);
		if (!(k.flags & KNOWN)) {
			if (!unknown.has(v.def)) unknown.push_back(v.def);
			continue;
		}
		if (v.ally_team != ally_ || (v.bits & (UnitView::DEAD | UnitView::BEING_BUILT))) continue;
		if (k.flags & COMMANDER) ++commanders_;
		if (v.team != team_ || v.sight != 1) continue;
		if (k.flags & (BUILDER | FACTORY | COMMANDER)) staff.push_back(v.id);
		if (k.flags & FIGHTER) army.push_back(v.id);
	}
	const auto packed = [](const std::vector<int>& ids) {
		PackedInt32Array a;
		a.resize(int64_t(ids.size()));
		std::copy(ids.begin(), ids.end(), a.ptrw());
		return a;
	};
	staff_ = packed(staff);
	army_ = packed(army);
	if (!unknown.is_empty()) fresh_ = false;
	return unknown;
}

PackedInt32Array CommandHudLook::attacks() {
	PackedInt32Array found;
	const UnitsView* units = view();
	if (units == nullptr) return found;
	const uint32_t before = attack_look_++;
	for (const UnitView& v : units->units) {
		if (v.sight != 1 || v.team != team_ || (v.bits & UnitView::DEAD)) continue;
		Health& h = entry(attack_health_, v.id);
		const bool known = h.generation == v.generation && h.look == before;
		const bool hit = known && v.health <= h.points - 1.0f && !(v.bits & UnitView::BEING_BUILT) && v.self_d == 0;
		h = {v.generation, attack_look_, v.health};
		const bool commander = (kind(v.def).flags & COMMANDER) != 0;
		if (!hit && !commander) continue;
		found.push_back(v.id);
		found.push_back(hit ? 1 : 0);
		found.push_back(commander ? 1 : 0);
	}
	return found;
}

Dictionary CommandHudLook::tags(const Dictionary& options) {
	Dictionary result;
	const UnitsView* units = view();
	if (units == nullptr) return result;
	const bool stalling = options.get("stalling", false);
	const float group_reach = float(double(options["group_reach"])), near = float(double(options["near"]));
	const float base_reach = float(double(options["base_reach"])), hit_cell = float(double(options["hit_cell"]));
	const double selfd_steps = options["selfd_steps"];
	const int least = int(options["least"]);
	const PackedFloat32Array ranks = options["ranks"];
	const PackedVector3Array their_buildings = options["enemy_buildings"];
	const PackedVector3Array hits_before = options["hits"];
	const uint32_t before = tag_look_++;

	double strength = 0;
	Dictionary statuses, hits;
	PackedInt32Array known_ids, building_ids, building_defs;
	PackedFloat32Array known_costs;
	PackedVector3Array building_ats;
	std::vector<Vector3> own_at, own_buildings, army_at, enemy_at;
	std::vector<Vector3> hit_at(hits_before.ptr(), hits_before.ptr() + hits_before.size());
	std::vector<int> army_ids, enemy_defs;
	std::vector<float> army_costs;
	own_at.reserve(units->units.size());
	enemy_at.reserve(units->units.size());

	for (const UnitView& v : units->units) {
		if ((v.bits & UnitView::DEAD) || v.sight != 1) continue;
		const Vector3 at = place(v);
		const Kind& k = kind(v.def);
		const bool built = !(v.bits & UnitView::BEING_BUILT);
		if (v.ally_team == ally_) {
			own_at.push_back(at);
			Health& h = entry(tag_health_, v.id);
			// (hit: lost health since the last look, not while going up)
			if (built && h.generation == v.generation && h.look == before && v.health <= h.points - 1.0f)
				hits[Vector2i(int(std::floor(at.x / hit_cell)), int(std::floor(at.z / hit_cell)))] = at;
			h = {v.generation, tag_look_, v.health};
			if (v.team != team_) continue;
			int rank = 0;
			for (int64_t i = 0; i < ranks.size(); ++i) rank += v.experience >= ranks[i] ? 1 : 0;
			if (v.self_d > 0 || rank > 0 || (stalling && !built)) {
				Dictionary signs;
				if (v.self_d > 0) signs["selfd"] = int64_t(std::ceil(double(v.self_d) / selfd_steps));
				if (rank > 0) signs["rank"] = rank;
				if (stalling && !built) signs["power"] = true;
				statuses[v.id] = signs;
			}
			if (!built || !(k.flags & KNOWN)) continue;
			// (a fighting unit: it moves, does not build, is not the commander)
			if ((k.flags & (MOBILE | BUILDER | COMMANDER)) == MOBILE) {
				army_at.push_back(at);
				army_ids.push_back(v.id);
				army_costs.push_back(k.cost);
				strength += k.cost;
			} else if (!(k.flags & MOBILE)) {
				own_buildings.push_back(at);
			}
			continue;
		}
		enemy_at.push_back(at);
		enemy_defs.push_back(v.def);
		if (!(k.flags & KNOWN)) continue;
		int32_t& told = entry(told_, v.id, int32_t(-1));
		if (told == v.generation) continue;
		told = v.generation;
		if ((k.flags & (MOBILE | BUILDER)) == MOBILE) {
			known_ids.push_back(v.id);
			known_costs.push_back(k.cost);
		} else if (!(k.flags & MOBILE)) {
			building_ids.push_back(v.id);
			building_defs.push_back(v.def);
			building_ats.push_back(at);
		}
	}
	result["strength"] = strength;
	result["statuses"] = statuses;
	result["hits"] = hits;
	result["known_ids"] = known_ids;
	result["known_costs"] = known_costs;
	result["building_ids"] = building_ids;
	result["building_defs"] = building_defs;
	result["building_ats"] = building_ats;

	const auto larger = [](const Group& a, const Group& b) { return a.members.size() > b.members.size(); };
	Array armies;
	std::vector<Group> groups = groups_of(army_at, group_reach);
	std::stable_sort(groups.begin(), groups.end(), larger);
	for (const Group& group : groups) {
		if (int(group.members.size()) < least) break;
		Dictionary one;
		Array ids;
		double cost = 0;
		for (const int m : group.members) {
			ids.push_back(army_ids[size_t(m)]);
			cost += army_costs[size_t(m)];
		}
		one["at"] = group.at;
		one["count"] = int64_t(group.members.size());
		one["cost"] = cost;
		one["ids"] = ids;
		armies.push_back(one);
	}
	result["armies"] = armies;

	Array enemies;
	const Array fresh_hits = hits.values();
	for (int64_t i = 0; i < fresh_hits.size(); ++i) hit_at.push_back(fresh_hits[i]);
	const Squares own_squares = sorted(own_at, near), hit_squares = sorted(hit_at, near);
	groups = groups_of(enemy_at, group_reach);
	std::stable_sort(groups.begin(), groups.end(), larger);
	for (const Group& group : groups) {
		Dictionary one;
		PackedInt32Array defs;
		for (const int m : group.members)
			if (!defs.has(enemy_defs[size_t(m)])) defs.push_back(enemy_defs[size_t(m)]);
		one["at"] = group.at;
		one["count"] = int64_t(group.members.size());
		one["defs"] = defs;
		one["near"] = any_near(own_squares, own_at, group.at, near);
		one["attacking"] = any_near(hit_squares, hit_at, group.at, near);
		enemies.push_back(one);
	}
	result["enemies"] = enemies;

	// the bases: ours with whether enemies are in it, theirs with whether our army is
	Array bases;
	std::vector<Vector3> theirs(their_buildings.ptr(), their_buildings.ptr() + their_buildings.size());
	theirs.insert(theirs.end(), building_ats.ptr(), building_ats.ptr() + building_ats.size());
	const Squares enemy_squares = sorted(enemy_at, base_reach), army_squares = sorted(army_at, base_reach);
	for (const bool ours : {true, false})
		for (const Group& group : groups_of(ours ? own_buildings : theirs, base_reach)) {
			Dictionary one;
			const bool inside = ours ? any_near(enemy_squares, enemy_at, group.at, base_reach) : any_near(army_squares, army_at, group.at, base_reach);
			one["at"] = group.at;
			one["side"] = ours ? "ours" : "theirs";
			one["count"] = int64_t(group.members.size());
			one["state"] = !inside ? "" : (ours ? "contested" : "assault");
			bases.push_back(one);
		}
	result["bases"] = bases;
	return result;
}

Array CommandHudLook::notices() {
	Array said;
	const UnitsView* units = view();
	if (units == nullptr) return said;
	++notice_look_;
	const auto say = [&](const char* what, int number, const Vector3& at) {
		Array one;
		one.push_back(what);
		one.push_back(number);
		one.push_back(at);
		said.push_back(one);
	};
	for (const UnitView& v : units->units) {
		const Kind& k = kind(v.def);
		if (v.team == team_) {
			Noted& n = entry(own_, v.id);
			if (n.generation != v.generation) {
				// (another unit under the number of one that went between two looks: that one is lost)
				if (n.generation >= 0 && n.built) say("lost", n.def, n.at);
				const bool listed = n.listed;
				n = Noted();
				n.generation = v.generation;
				n.listed = listed;
			}
			if (!n.listed) {
				n.listed = true;
				own_ids_.push_back(v.id);
			}
			if (v.bits & UnitView::BEING_BUILT) {
				if (!n.built) n.def = -2;        // going up: it will be ready
				n.look = notice_look_;
				n.built = false;
				continue;
			}
			if (n.def == -2 && (k.flags & READY_SAID)) say("ready", v.def, place(v));
			n.def = v.def;
			n.built = true;
			n.at = place(v);
			if (!(v.bits & UnitView::DEAD)) n.look = notice_look_;
		} else if (v.ally_team != ally_ && v.sight == 1) {
			if (k.flags & COMMANDER) say("commander", v.id, place(v));
			int32_t& seen = entry(seen_, v.id, int32_t(-1));
			if (seen != v.generation) {
				seen = v.generation;
				if (k.flags & SEEN_SAID) say("seen", v.def, place(v));
			}
		}
	}
	// own units not seen this time: lost
	size_t kept = 0;
	for (const int id : own_ids_) {
		Noted& n = own_[size_t(id)];
		if (n.look == notice_look_) {
			own_ids_[kept++] = id;
			continue;
		}
		if (n.built) say("lost", n.def, n.at);
		n = Noted();
	}
	own_ids_.resize(kept);
	return said;
}

Dictionary CommandHudLook::discs(double tile, double texel, double edge) const {
	Dictionary result;
	PackedFloat32Array data;
	PackedInt32Array counts;
	counts.resize(4);
	counts.fill(0);
	const UnitsView* units = view();
	if (units != nullptr && texel > 0) {
		data.resize(int64_t(units->units.size()) * 4 * 12);
		float* out = data.ptrw();
		int64_t count = 0;
		for (const UnitView& v : units->units) {
			if (v.ally_team != ally_ || (v.bits & (UnitView::DEAD | UnitView::BEING_BUILT))) continue;
			const Kind& k = kind(v.def);
			for (int i = 0; i < 4; ++i) {
				if (k.reach[i] <= 0) continue;
				const double outer = k.reach[i] + edge * 0.5;
				const float size = float(2.0 * outer / texel);
				const float row[12] = {size, 0, 0, float(double(i % 2) * tile + v.pos.x / texel), 0, size, 0, float(double(i / 2) * tile + v.pos.z / texel), k.reach[i], float(outer), 0, 0};
				std::copy(row, row + 12, out + count * 12);
				counts.set(i, counts[i] + 1);
				++count;
			}
		}
		data.resize(count * 12);
	}
	result["data"] = data;
	result["counts"] = counts;
	return result;
}
