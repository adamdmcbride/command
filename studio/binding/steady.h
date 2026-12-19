// Decides how to keep a game's frame rate steady; knows no engine, so tests/steady.cpp tries it on made-up machines. After Command's
// godot/foundation/quality_governor_v1.gd: by what a fifth of the frames miss, for the part that is the limit; each step down has to show
// that it helps, or is undone; what had to be lowered again soon after it was raised waits longer each time.
#pragma once
#include <algorithm>
#include <cstddef>
#include <vector>

struct Steady {
	struct Frame {
		double at = 0, whole = 0, cpu = 0, gpu = 0; // at: seconds; the rest milliseconds; gpu 0: not known
		double game_cpu_during_compile = -1; // physics + scripts when a pipeline was compiled while drawing
	};
	struct Step { // in the order a person notices least
		int kind = 0; // what does not help in one step does not in the others of its kind
		bool cpu = false; // helps the processor too
		bool down = false;
		double gain = 0, useless_until = 0, useless_for = 30;
		bool available = true;
	};
	std::vector<Step> steps;
	std::vector<double> rates{ 1000 / 60.0, 1000 / 30.0 }; // a frame's time at each even rate of the screen, shortest first
	size_t most_looks = 0; // the last rate that is taken before anything is lowered: 60 a second, or about
	size_t rate = 0;
	bool hot = false; // or saving its battery
	bool isolate_steps = false; // measure a single rendering change before crediting it

	bool testing_quality() const { return !group.empty(); }
	bool testing(int kind) const {
		return std::any_of(group.begin(), group.end(), [&](size_t i) { return steps[i].kind == kind; });
	}

	// Once a frame. True: `rate`, or which steps are down, changed.
	bool frame(Frame f, bool applied = true) {
		if (f.whole <= 0 || f.whole > 250) { // loading
			return false;
		}
		if (f.at < changed + 0.35) {
			return false;
		}
		if (!group.empty() && !applied) {
			// Let the render thread catch up. Never accept a gain from
			// another path or a view that declined the request.
			if (f.at < proving + 0.6) return false;
			return judge(f.at, false);
		}
		if (hot && rate < most_looks) {
			return pace(f.at, most_looks);
		}
		const double target = rates[rate];
		if (f.whole <= target * 1.02) {
			// A pair of on-time frames in the observation window shows that steady rendering is possible.
			if (f.at - on_time <= 0.45) {
				compiling_since = -1;
			}
			on_time = f.at;
		} else if (f.game_cpu_during_compile >= 0) {
			const double work = std::max(f.game_cpu_during_compile, f.gpu);
			if (work > target) { // the game or GPU misses budget even without draw submission
				f.cpu = f.game_cpu_during_compile;
				f.whole = std::min(f.whole, work);
			} else {
				if (compiling_since < 0) {
					compiling_since = f.at;
				}
				// The counter cannot tell how long compilation took. Resume using measured submission time on persistent misses.
				if (f.at - compiling_since < 1.5) {
					return false;
				}
			}
		}
		kept.push_back(f);
		if (f.at - kept.front().at > 12) {
			kept.erase(kept.begin(), kept.begin() + kept.size() / 4);
		}
		if (f.at < decided + 0.1) {
			return false;
		}
		decided = f.at;
		const Seen now = look(f.at - 0.45);
		if (!now.many) {
			return false;
		}
		// (frames come a little early and late by themselves: that alone is no reason)
		const bool late = now.late > target * 1.1 || (now.late > target * 1.02 && std::max(now.cpu, now.gpu) > target * 0.97);
		late_since = late ? (late_since < 0 ? f.at : late_since) : -1;
		if (!group.empty() && f.at > proving + 1.5) {
			return judge(f.at);
		}
		if (raised_at > 0 && f.at > raised_at + 9) { // it held
			raised_at = -1;
			fails = 0;
		}
		if (late && !(isolate_steps && spare(now))) return lower(f.at, now);
		return raise(f.at, late);
	}
	// What was seen no longer counts: another scene, a menu.
	void forget(double at) {
		kept.clear();
		group.clear();
		changed = std::max(at, changed);
		late_since = compiling_since = -1;
		on_time = -100;
	}

	// A change in writers ends the experiment. Keep earlier, proven savings.
	void cancel_trial(double at) {
		for (size_t i : group) {
			steps[i].down = false;
		}
		forget(at);
	}

private:
	struct Seen {
		bool many = false;
		double late = 0, cpu = 0, gpu = 0, middle = 0, cpu_most = 0, gpu_most = 0;
	};
	std::vector<Frame> kept;
	double changed = -100, decided = -100, lowered = -100, late_since = -1, raised_at = -1, wait_until = 0;
	double compiling_since = -1, on_time = -100;
	int fails = 0;
	std::vector<size_t> group; // the steps last lowered, that are still to show they help
	double proving = 0, before = 0;
	bool for_gpu = false;

	static double part(std::vector<double> &all, double at) {
		auto here = all.begin() + std::min(all.size() - 1, size_t(all.size() * at));
		std::nth_element(all.begin(), here, all.end());
		return *here;
	}
	Seen look(double since) const {
		size_t from = kept.size();
		while (from > 0 && kept[from - 1].at >= since) {
			from--;
		}
		from = std::min(from, kept.size() - std::min(kept.size(), size_t(10)));
		std::vector<double> whole, cpu, gpu;
		for (size_t i = from; i < kept.size(); i++) {
			whole.push_back(kept[i].whole);
			cpu.push_back(kept[i].cpu);
			gpu.push_back(kept[i].gpu);
		}
		Seen s;
		s.many = whole.size() >= 10;
		if (s.many) {
			s.late = part(whole, 0.8), s.middle = part(whole, 0.5);
			s.cpu = part(cpu, 0.5), s.gpu = part(gpu, 0.5);
			s.cpu_most = part(cpu, 0.9), s.gpu_most = part(gpu, 0.9);
		}
		return s;
	}
	void change(double at) {
		kept.clear();
		changed = at;
		late_since = -1;
	}
	bool pace(double at, size_t to) {
		rate = to;
		group.clear();
		change(at);
		return true;
	}
	void failed(double at) {
		if (raised_at > 0) {
			raised_at = -1;
			wait_until = at + std::min(300.0, 10.0 * (1 << std::min(++fails, 5)));
		}
	}

	bool lower(double at, const Seen &now) {
		const double target = rates[rate];
		// (what is late though neither works: something else on the machine, or loading)
		const bool unknown = now.gpu <= 0 && now.cpu < target * 0.8;
		if (!unknown && std::max(now.cpu, now.gpu) < target * 0.85) {
			return false;
		}
		if (rate < most_looks) { // before anything looks worse
			if (at < late_since + 1) {
				return false;
			}
			failed(at);
			return pace(at, rate + 1);
		}
		if (at < lowered + 0.6 || at < late_since + 0.3) {
			return false;
		}
		const bool gpu = unknown || now.gpu >= now.cpu;
		if (!group.empty() && (isolate_steps || (for_gpu == gpu && now.middle < target * 1.15))) {
			return false; // what was lowered shows first what it does
		}
		const size_t some = isolate_steps || !gpu || now.middle < target * 1.15 ? 1 : now.middle < target * 1.45 ? 2 : 4;
		std::vector<size_t> fresh;
		for (size_t i = 0; i < steps.size() && fresh.size() < some; i++) {
			if (steps[i].available && !steps[i].down && at >= steps[i].useless_until && (gpu || steps[i].cpu)) {
				steps[i].down = true;
				fresh.push_back(i);
			}
		}
		if (fresh.empty()) {
			if (at > late_since + 3 && rate + 1 < rates.size() && group.empty()) {
				failed(at);
				return pace(at, rate + 1);
			}
			return false;
		}
		failed(at);
		if (group.empty() || for_gpu != gpu) {
			group = fresh;
			before = unknown ? now.middle : gpu ? now.gpu : now.cpu;
			for_gpu = gpu;
			by_whole = unknown;
		} else {
			group.insert(group.end(), fresh.begin(), fresh.end());
		}
		proving = lowered = at;
		change(at);
		return true;
	}
	bool by_whole = false;

	bool judge(double at, bool applied = true) {
		const Seen now = look(at - 1.1);
		const double gain = before - (by_whole ? now.middle : for_gpu ? now.gpu : now.cpu);
		std::vector<size_t> these;
		these.swap(group);
		if (applied && gain > std::max(0.2, before * 0.03)) {
			for (size_t i : these) {
				steps[i].gain = gain / these.size();
			}
			return false;
		}
		// (seen, and for nothing)
		for (size_t i : these) {
			const int kind = steps[i].kind;
			steps[i].down = false;
			for (Step &s : steps) {
				if (s.kind == kind && !s.down) {
					s.useless_until = at + s.useless_for;
					s.useless_for = std::min(600.0, s.useless_for * 2);
				}
			}
		}
		change(at);
		return true;
	}

	bool spare(const Seen &s) const {
		return s.gpu > 0 && std::max(s.cpu_most, s.gpu_most) < rates[rate] * 0.5;
	}

	bool raise(double at, bool late) {
		const double calm = at - std::max(changed, lowered);
		if (hot || !group.empty() || calm < 2 || at < wait_until) {
			return false;
		}
		const Seen now = look(at - 4.5);
		if (late || now.late > rates[rate] * 1.1) {
			// A capped view can alternate early and late frames. Only
			// restore detail if the pairings really sustain the target.
			if (!isolate_steps || calm < 5 || !spare(now)) return false;
			double sum = 0;
			size_t count = 0;
			for (auto it = kept.rbegin(); it != kept.rend() && it->at >= at - 4.5; ++it) {
				if (it->whole > rates[rate] * 1.6 || it->gpu <= 0) return false;
				sum += it->whole;
				++count;
			}
			if (sum < 4400 || sum > count * rates[rate] * 1.01) return false;
		}
		const double work = std::max(now.cpu_most, now.gpu_most);
		if (calm < 5 && work > rates[rate] * 0.5) {
			return false;
		}
		// (a graphics chip with time to spare runs slower, and seems to need it all: tried anyway, after a while of calm)
		const bool calm_long = calm > 30 * (1 << std::min(fails, 4));
		const bool any = std::any_of(steps.begin(), steps.end(), [](const Step &s) { return s.down; });
		if (rate > 0 && (rate > most_looks || !any) &&
				((now.gpu > 0 && work < rates[rate - 1] * 0.8) || (calm_long && !any && now.cpu_most < rates[rate - 1] * 0.8))) {
			raised_at = at;
			return pace(at, rate - 1);
		}
		for (size_t i = steps.size(); i-- > 0;) {
			if (steps[i].down) {
				if ((now.gpu > 0 && (work < rates[rate] * 0.5 || work + steps[i].gain * 1.2 < rates[rate] * 0.84)) || (calm_long && now.cpu_most < rates[rate] * 0.84)) {
					steps[i].down = false;
					raised_at = at;
					change(at);
					return true;
				}
				return false;
			}
		}
		return false;
	}
};
