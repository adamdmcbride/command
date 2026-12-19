#include "command_explore.h"

#include <algorithm>

using namespace godot;

static double score(const Vector3 &v) { return Math::sqrt(double(v.x) * v.x + double(v.y) * v.y + double(v.z) * v.z); }

void Explorer::gather(Node *node, int depth) {
	Vector3 at;
	if (probes.size() < 200 && Object::cast_to<Camera3D>(node) == nullptr && place(node, at)) {
		probes.push_back({ node->get_instance_id(), { at, Vector3() } });
	}
	for (int i = 0; depth > 0 && i < node->get_child_count(); i++) {
		gather(node->get_child(i), depth - 1);
	}
}

// The first step of the shortest known way to the aim, as a try; -1: there is none. With `returning` at 0, it first finds an aim.
int Explorer::back(const Cell &from) {
	std::map<Cell, std::pair<int, int>> seen{ { from, { -1, 0 } } }; // the first step to there, and how many
	std::vector<Cell> next{ from };
	double best = 1e18;
	for (size_t i = 0; i < next.size(); i++) {
		const Cell here = next[i];
		const auto [first, far] = seen[here];
		if (returning > 0 && here == aim) {
			return first;
		}
		if (returning == 0 && first >= 0) {
			int open = 0;
			for (int way = 0; way < 4; way++) {
				Cell beside = here;
				beside[way & 1 ? 0 : flat ? 1 : 2] += way & 2 ? 1 : -1;
				open += been.count(beside) == 0;
			}
			const double cost = been[here] * 4.0 + far * 0.5;
			if (open > 0 && cost < best) {
				best = cost;
				aim = here;
			}
		}
		for (const auto &[to, by] : roads[here]) {
			if (seen.insert({ to, { first < 0 ? by : first, far + 1 } }).second) {
				next.push_back(to);
			}
		}
	}
	if (returning == 0 && best < 1e18) {
		returning = seen[aim].second * 3 + 10;
		return seen[aim].first;
	}
	return -1;
}

bool Explorer::where(Vector3 &at, const Eval &eval) {
	if (!asked.is_empty()) {
		const Variant value = eval(asked);
		if (value.get_type() == Variant::VECTOR3) {
			at = value;
		} else if (value.get_type() == Variant::VECTOR2) {
			const Vector2 p = value;
			at = Vector3(p.x, p.y, 0);
			flat = true;
		} else {
			return place(value.get_validated_object(), at);
		}
		return true;
	}
	Object *one = ObjectDB::get_instance(who);
	return one != nullptr && place(one, at);
}

void Explorer::count(Node *scene) {
	const Ref<Script> script = scene->get_script();
	if (script.is_null()) {
		return;
	}
	const TypedArray<Dictionary> list = scene->get_property_list();
	for (int i = 0; i < list.size(); i++) {
		const Dictionary property = list[i];
		if (!(int64_t(property["usage"]) & PROPERTY_USAGE_SCRIPT_VARIABLE)) {
			continue;
		}
		const String name = property["name"];
		const Variant value = scene->get(name);
		double x = 0;
		switch (value.get_type()) {
			case Variant::BOOL:
			case Variant::INT:
			case Variant::FLOAT:
				x = value;
				break;
			case Variant::ARRAY:
				x = Array(value).size();
				break;
			default:
				continue;
		}
		const String key = value.get_type() == Variant::ARRAY ? name + String(".size()") : name;
		bool known = false;
		for (auto &one : numbers) {
			if (one.first == key) {
				one.second[1] = MIN(one.second[1], x);
				one.second[2] = MAX(one.second[2], x);
				known = true;
			}
		}
		if (!known) {
			numbers.push_back({ key, { x, x, x } });
		}
	}
}

int Explorer::choose(const Vector3 &at) {
	if (dull > 40 && returning == 0) {
		dull = 20;
		back(in(at));
	}
	if (returning > 0) {
		if (in(at) == aim) { // there: on from here to what is next to it
			returning = 0;
			been[aim] += 5;
			for (int way = 0; way < 4; way++) {
				Cell beside = aim;
				beside[way & 1 ? 0 : flat ? 1 : 2] += way & 2 ? 1 : -1;
				if (been.count(beside) == 0) {
					goal = at + Vector3(beside[0] - aim[0], beside[1] - aim[1], beside[2] - aim[2]) * cell * 3;
					going = 15;
				}
			}
		} else {
			const int by = back(in(at));
			if (--returning == 0 || by < 0) {
				returning = 0;
				been[aim] += 5; // hard to get to
			} else if (chance->randf() > 0.15) { // what worked once need not again
				return by;
			}
		}
	}
	if (chance->randf() < 0.1) {
		return chance->randi() % tries.size();
	}
	for (size_t i = 0; i < tries.size(); i++) {
		if (tries[i].times < 2) {
			return i;
		}
	}
	// a goal: somewhere near that it has not been
	if (--going <= 0 || score(goal - at) < cell * 1.5) {
		double least = 1e18;
		for (const Wish &wish : wishes) {
			Vector3 p;
			if (wish.nearest > cell * 2 && chance->randf() < 0.3 && place(ObjectDB::get_instance(wish.id), p)) {
				goal = p;
				going = 40;
				break;
			}
		}
		if (going <= 0 || score(goal - at) < cell * 1.5) {
		for (int i = 0; i < 4; i++) {
			const Vector3 room = Vector3(cell, flat ? cell : 0, cell) * 8;
			const Vector3 p(chance->randf_range(low.x - room.x, high.x + room.x), chance->randf_range(low.y - room.y, high.y + room.y), chance->randf_range(low.z - room.z, high.z + room.z));
			if (been.count(in(p)) == 0 && score(p - at) < least) {
				least = score(p - at);
				goal = p;
			}
		}
		going = 30;
		}
	}
	const Vector3 way = (goal - at).normalized();
	int best = 0;
	double most = -1e9;
	for (size_t i = 0; i < tries.size(); i++) {
		double good = chance->randf() * 0.3 + (tries[i].moves.dot(way) / (score(tries[i].moves) + 1e-9)) * 0.8;
		for (const int k : tries[i].presses) { // what does not move it only now and then
			good -= useful[k] ? 0 : 1;
		}
		for (int far = 1; far <= 6; far++) {
			const auto found = been.find(in(at + tries[i].moves * far));
			good += 1.0 / (1 + (found == been.end() ? 0 : found->second)) / far;
		}
		if (score(tries[i].moves) < cell * 0.2) {
			good -= 2;
		}
		if (good > most) {
			most = good;
			best = i;
		}
	}
	return best;
}

String Explorer::turn(Node *scene, int64_t frame, const Press &press, const Eval &eval) {
	if (scene == nullptr) {
		return "no scene is running";
	}
	if (wishes.empty() && actions.empty()) {
		std::vector<Node *> left{ scene };
		while (!left.empty() && wishes.size() < 100) {
			Node *one = left.back();
			left.pop_back();
			if (one->is_class("Area2D") || one->is_class("Area3D")) {
				wishes.push_back({ one->get_instance_id(), String(scene->get_path_to(one)), 1e18 });
			}
			for (int i = 0; i < one->get_child_count(); i++) {
				left.push_back(one->get_child(i));
			}
		}
	}
	if (actions.empty()) {
		const TypedArray<StringName> all = InputMap::get_singleton()->get_actions();
		for (const bool own : { true, false }) {
			for (int i = 0; i < all.size() && actions.size() < 8; i++) {
				const String name = all[i];
				if (own ? !name.begins_with("ui_") : (name == "ui_left" || name == "ui_right" || name == "ui_up" || name == "ui_down" || name == "ui_accept")) {
					actions.push_back(name);
				}
			}
			if (!actions.empty()) {
				break;
			}
		}
		tries.push_back({});
		for (int i = 0; i < int(actions.size()); i++) {
			tries.push_back({ { i } });
		}
		for (int i = 0; i < int(actions.size()); i++) {
			for (int j = i + 1; j < int(actions.size()); j++) {
				tries.push_back({ { i, j } });
			}
		}
		useful.assign(actions.size(), false);
		if (asked.is_empty()) {
			gather(scene, 5);
			idle.assign(probes.size(), 0);
			busy.assign(probes.size(), 0);
		}
		phase = asked.is_empty() ? 1 : -1;
	}
	count(scene);
	if (phase > 0) {
		// who is played? the one that moves more when something is pressed: nothing, two turns; then each in turn, twice
		for (size_t i = 0; i < probes.size(); i++) {
			Vector3 at;
			Object *one = ObjectDB::get_instance(probes[i].first);
			if (one != nullptr && place(one, at)) {
				if (phase > 1) {
					(phase <= 3 ? idle : busy)[i] += score(at - probes[i].second[0]) / (phase <= 3 ? 2 : 2 * actions.size());
				}
				probes[i].second[0] = at;
			}
		}
		let_go(press);
		if (phase >= 3 + 2 * int(actions.size())) {
			double most = 0;
			for (size_t i = 0; i < probes.size(); i++) {
				Node *one = Object::cast_to<Node>(ObjectDB::get_instance(probes[i].first));
				if (one == nullptr) {
					continue;
				}
				const String name = String(one->get_name()).to_lower();
				const double named = name.contains("player") || name.contains("hero") ? 3 : 1;
				const double good = (busy[i] - idle[i]) * named;
				if (good > most * 1.0001) { // of two that move alike, the outer
					most = good;
					who = probes[i].first;
				}
			}
			if (who == 0) {
				return "nothing moved when the actions were pressed; say who is played: {\"explore\":1800,\"who\":\"$Player\"}";
			}
			phase = -1;
		} else {
			if (phase >= 3) {
				press(actions[(phase - 3) % actions.size()], true);
			}
			phase++;
			return "";
		}
	}
	Vector3 at;
	if (!where(at, eval)) {
		let_go(press);
		return trail.empty() ? String("there is no place in ") + (asked.is_empty() ? String("the one played") : asked) : String("gone"); // it has been freed
	}
	if (trail.empty()) {
		start = last = low = high = at;
		flat = flat || Object::cast_to<Node2D>(ObjectDB::get_instance(who));
	}
	const Vector3 moved = at - last;
	low = low.min(at);
	high = high.max(at);
	if (now >= 0) {
		Try &one = tries[now];
		one.moves = one.times == 0 ? moved : one.moves.lerp(moved, 0.4);
		one.times++;
		const double far = score(moved);
		if (far > quick * 0.05 + 1e-4) {
			for (const int i : one.presses) {
				useful[i] = useful[i] || one.presses.size() == 1;
			}
		}
		moves.push_back(far);
		if (moves.size() > 80) {
			moves.erase(moves.begin());
		}
		std::vector<double> sorted = moves;
		std::sort(sorted.begin(), sorted.end());
		quick = sorted[sorted.size() * 8 / 10]; // not the longest: that may be a jump to somewhere else
	}
	for (Wish &wish : wishes) {
		Vector3 p;
		Node *one = Object::cast_to<Node>(ObjectDB::get_instance(wish.id));
		Node *played = Object::cast_to<Node>(ObjectDB::get_instance(who));
		if (one == nullptr || (played != nullptr && played->is_ancestor_of(one))) {
			wish.nearest = 0; // taken, or its own
		} else if (place(one, p)) {
			wish.nearest = MIN(wish.nearest, score(p - at));
		}
	}
	if (cell > 0) {
		dull = been.count(in(at)) ? dull + 1 : 0;
		if (now >= 0 && in(at) != in(last) && score(moved) < quick * 2) {
			roads[in(last)][in(at)] = now;
		}
	}
	trail.push_back(at);
	last = at;
	if (trail.size() > 20 && quick > 1e-4 && cell == 0) {
		cell = quick * 0.75;
		for (const Vector3 &p : trail) {
			been[in(p)]++;
		}
	}
	if (cell > 0) {
		been[in(at)]++;
		// stuck: fifteen turns, at all sorts of presses, and it has not left a spot
		Vector3 least = at, most = at;
		const size_t from = trail.size() > 15 ? trail.size() - 15 : 0;
		for (size_t i = from; i < trail.size(); i++) {
			least = least.min(trail[i]);
			most = most.max(trail[i]);
		}
		const Vector3 across = most - least;
		still = trail.size() > 25 && MAX(across.x, MAX(across.y, across.z)) < cell * 0.7 ? still + 1 : 0;
		if (still > 0) {
			if (stuck_at.insert(in(at)).second) {
				stuck.push_back({ at, frame - 15 * TURN, 15 });
			} else if (!stuck.empty()) {
				stuck.back().turns++;
			}
		}
		// falling out: the same way all the time, whatever it does
		away = score(at - start) > cell * 50 && score(moved) > quick * 0.7 && moved.normalized().dot((at - start).normalized()) > 0.9 && Math::abs(moved.y) > score(moved) * 0.9 ? away + 1 : 0;
		if (away > 12 && fell == 0) {
			fell = frame - 12 * TURN;
			fell_at = trail[trail.size() - 13];
			low = low.max(Vector3(low.x, fell_at.y, low.z));
			return "gone";
		}
	}
	if (--held <= 0) {
		now = cell == 0 ? (now + 1) % int(tries.size()) : (still > 0 ? int(chance->randi() % tries.size()) : choose(at));
		held = cell == 0 || returning > 0 ? 1 : chance->randi_range(1, 4);
		let_go(press);
		for (const int i : tries[now].presses) {
			press(actions[i], true);
		}
	}
	return "";
}

void Explorer::let_go(const Press &press) {
	for (const String &name : actions) {
		press(name, false);
	}
}

Dictionary Explorer::told(Node *scene) {
	const auto spot = [](const Vector3 &p) {
		return String("(") + String::num(p.x, 1) + ", " + String::num(p.y, 1) + (p.z != 0 ? ", " + String::num(p.z, 1) : String()) + String(")");
	};
	Dictionary out;
	Node *one = Object::cast_to<Node>(ObjectDB::get_instance(who));
	out["explored"] = String("as ") + (asked.is_empty() ? (one ? String(scene->get_path_to(one)) : String("one that is gone")) : asked) + ": " + String::num_int64(been.size()) + " places, from " + spot(low) + " to " + spot(high);
	PackedStringArray rows;
	for (size_t i = 0; i < stuck.size() && i < 6; i++) {
		rows.push_back(spot(stuck[i].at) + String(" from frame ") + String::num_int64(stuck[i].frame) + ", " + String::num(stuck[i].turns * TURN / 60.0, 0) + " s");
	}
	if (!rows.is_empty()) {
		out["stuck"] = String("; ").join(rows);
	}
	if (fell > 0) {
		out["fell"] = String("out of the world, from ") + spot(fell_at) + " at frame " + String::num_int64(fell);
	}
	rows.clear();
	for (size_t i = 0; i < actions.size(); i++) {
		if (!useful[i]) {
			rows.push_back(actions[i]);
		}
	}
	if (!rows.is_empty()) {
		out["moved nothing"] = String(", ").join(rows);
	}
	PackedStringArray changed, never;
	for (const auto &number : numbers) {
		if (number.second[1] == number.second[2]) {
			never.push_back(number.first);
		} else {
			changed.push_back(number.first + String(" ") + String::num(number.second[1], 2) + " to " + String::num(number.second[2], 2));
		}
	}
	if (!changed.is_empty()) {
		out["changed"] = String(", ").join(changed);
	}
	PackedStringArray missed;
	for (const Wish &wish : wishes) {
		if (wish.nearest > cell * 2 && missed.size() < 12) {
			missed.push_back(wish.name);
		}
	}
	if (!missed.is_empty()) {
		out["never got to"] = String(", ").join(missed);
	}
	if (!never.is_empty()) {
		out["never changed"] = String(", ").join(never);
	}
	return out;
}
