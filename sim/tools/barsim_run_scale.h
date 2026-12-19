// BAR native simulation: the runner's battle of thousands (--scale), in three forms.
//
//   barsim_run scenario.json /dev/null --lua=all --scale=COUNT,idle|march|battle|fight[,FRAMES[,WARMUP]]
//
// The scenario gives the match (map, teams 0 and 1, Lua); COUNT units of the twenty
// kinds of the game's own battle bench are made here, 200 a frame, and get their order
// 60 frames later. idle: two armies, out of each other's reach, that stand. march: one
// team's whole army, across the map. fight: two armies face to face, all with FIGHT orders. orders: the same two, all told to
// MOVE elsewhere every second.
// battle: the same, but only the front quarter of each army is sent; the rest stands
// behind and shoots at what comes. In both the dead are put back, so the count stays. FRAMES (600)
// are measured from WARMUP (300) frames after the orders. No trace is written.
//
// tools/ten_k/scale.sh runs it; the last lines say what a step took (wall clock), by
// system, and the state hash, which is the same with any number of threads.
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <numeric>
#include <string>
#include <vector>

#if defined(__APPLE__) || defined(__linux__)
#include <sys/resource.h>
#endif
#if defined(__APPLE__)
#include <libproc.h>
#include <unistd.h>
#endif

#include "barsim/sim.h"

namespace barsim {

class ScaleBench {
public:
	bool on = false;

	bool Parse(const char* text) {
		char name[16] = {};
		const int got = std::sscanf(text, "%d,%15[a-z],%d,%d", &count_, name, &frames_, &warmup_);
		mode_ = name;
		on = got >= 2 && count_ > 0 && (mode_ == "idle" || mode_ == "march" || mode_ == "battle" || mode_ == "fight" || mode_ == "orders");
		return on;
	}

	int Frames() const { return From() + frames_; }

	// Before the frame.
	void Before(Sim& sim) {
		if (defs_.empty()) {
			static const char* const kinds[] = {"armpw", "corak", "armham", "corthud", "armrock", "corstorm", "corpyro", "armzeus", "armwar", "armstump",
				"corraid", "armflash", "corgator", "armfav", "armsam", "cormist", "armart", "armfido", "cormart", "correap"};
			for (const char* kind : kinds) defs_.push_back(sim.Defs().FindByName(kind)->id);
			if (cores_ > 0) { pool_ = &sim.Workers(); pool_->SetClock(Cycles); }
			sim.SetSystemDone([](void* self, size_t system) { static_cast<ScaleBench*>(self)->SystemDone(system); }, this);
		}
		const auto since = Now();
		for (int k = 0; k < 200 && int(slots_.size()) < count_; ++k) {
			slots_.push_back({-1, 0});
			Place(sim, int(slots_.size()) - 1);
		}
		if (frame_ == Ordered() || (mode_ == "orders" && frame_ > Ordered() && (frame_ - Ordered()) % 30 == 0)) {
			for (size_t i = 0; i < slots_.size(); ++i) Order(sim, int(i));
		}
		if (Fighting() && frame_ > Ordered()) {
			// (twenty a frame at most, two seconds after they fell)
			int fresh = 0;
			for (size_t i = 0; i < slots_.size() && fresh < 20; ++i) {
				const Unit* u = slots_[i].id >= 0 ? sim.GetUnit(slots_[i].id) : nullptr;
				if (u != nullptr && !u->isDead) continue;
				if (slots_[i].back == 0) { slots_[i].back = frame_ + 60; if (frame_ >= From()) ++deaths_; }
				if (frame_ < slots_[i].back) continue;
				slots_[i].back = 0;
				Place(sim, int(i));
				Order(sim, int(i));
				++fresh;
			}
		}
		madeSeconds_ += Now() - since;
		sums_.fill(0.0);
		if (pool_ != nullptr) lastShared_ = pool_->Shared();
		if (frame_ == From()) sharesFrom_ = shares_;
		last_ = begun_ = Now();
	}

	// After the frame.
	void After(Sim& sim) {
		const double took = Now() - begun_;
		sim.TakeCombatEvents();
		sim.TakeScriptFx();
		sim.TakeLosEvents();
		sim.TakeFactoryEvents();
		if (frame_ == Ordered()) orderFrame_ = took;
		if (frame_ >= Ordered() && (frame_ - Ordered()) % (mode_ == "orders" ? 30 : 100000) < 3) {
			std::fprintf(stderr, "BARSIM_SCALE_ORDER frame +%d %.2f ms:", int((frame_ - Ordered()) % (mode_ == "orders" ? 30 : 100000)), 1000.0 * took);
			for (size_t i = 0; i < sums_.size(); ++i) {
				if (sums_[i] > 0.0005) std::fprintf(stderr, " %s %.2f", Sim::SystemAt(i).name, 1000.0 * sums_[i]);
			}
			std::fprintf(stderr, "\n");
		}
		if (frame_ >= From()) {
			steps_.push_back(took);
			for (size_t i = 0; i < sums_.size(); ++i) systems_[i].push_back(sums_[i]);
			projectiles_ += double(sim.Projectiles().size());
			alive_ += double(sim.ActiveUnits().size());
		}
		++frame_;
	}

	void Report(const Sim& sim) {
		if (!on || steps_.empty()) return;
		// BARSIM_SCALE_TIMES=FILE: every measured frame's times (ms), a column a system (tools/ten_k/best.py)
		if (const char* path = std::getenv("BARSIM_SCALE_TIMES")) {
			if (std::FILE* f = std::fopen(path, "w")) {
				std::fprintf(f, "step");
				for (size_t i = 0; i < systems_.size(); ++i) std::fprintf(f, " %s", Sim::SystemAt(i).name);
				for (size_t n = 0; n < steps_.size(); ++n) {
					std::fprintf(f, "\n%.4f", 1000.0 * steps_[n]);
					for (const std::vector<double>& system : systems_) std::fprintf(f, " %.4f", 1000.0 * system[n]);
				}
				std::fprintf(f, "\n");
				std::fclose(f);
			}
		}
		double memory = 0.0;
#if defined(__APPLE__) || defined(__linux__)
		rusage use{};
		getrusage(RUSAGE_SELF, &use);
#if defined(__APPLE__)
		memory = double(use.ru_maxrss) / 1048576.0;
#else
		memory = double(use.ru_maxrss) / 1024.0;
#endif
#endif
		const double n = double(steps_.size());
		std::fprintf(stderr, "BARSIM_SCALE mode=%s asked=%d units=%.0f threads=%d frames=%d step_ms p50=%.2f p90=%.2f p95=%.2f p99=%.2f max=%.2f over_33=%d deaths_per_s=%.1f projectiles=%.0f features=%zu order_frame_ms=%.1f memory_mb=%.0f hash=%016llx\n",
		             mode_.c_str(), count_, alive_ / n, sim.Threads(), int(n), At(steps_, 0.5), At(steps_, 0.9), At(steps_, 0.95), At(steps_, 0.99), At(steps_, 1.0),
		             int(std::count_if(steps_.begin(), steps_.end(), [](double t) { return t > 1.0 / 30.0; })), deaths_ * 30.0 / n, projectiles_ / n, sim.FeatureIds().size(),
		             1000.0 * orderFrame_, memory, static_cast<unsigned long long>(sim.StateHash()));
		std::vector<std::pair<double, size_t>> order;
		for (size_t i = 0; i < systems_.size(); ++i) {
			double sum = 0.0;
			for (const double t : systems_[i]) sum += t;
			order.push_back({sum / n, i});
		}
		std::sort(order.rbegin(), order.rend());
		for (const auto& [mean, i] : order) {
			if (mean < 0.00002) break;
			std::fprintf(stderr, "BARSIM_SCALE_SYSTEM %-18s mean=%.3f p50=%.3f p99=%.3f max=%.3f ms alone=%.3f\n", Sim::SystemAt(i).name, 1000.0 * mean, At(systems_[i], 0.5), At(systems_[i], 0.99), At(systems_[i], 1.0),
			             1000.0 * (mean - ((cores_ > 0) ? (shares_[i] - sharesFrom_[i]) / double(cores_) / n : 0.0)));
		}
	}

private:
	// Seconds; with BARSIM_SCALE_CYCLES=1 (a Mac) this process's processor cycles, at 4.4 GHz:
	// what one thread's work costs, whatever else the machine does.
	// BARSIM_SCALE_CYCLES=4 (with --threads=1): what could be shared out counts a quarter,
	// as four threads that all have a core would take it.
	static double Cycles() {
#if defined(__APPLE__)
		rusage_info_v4 use{};
		proc_pid_rusage(getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&use));
		static const bool instructions = std::getenv("BARSIM_SCALE_INSTRUCTIONS") != nullptr;   // (at 11 a nanosecond: steadier still, blind to the memory)
		return instructions ? double(use.ri_instructions) / 11.0e9 : double(use.ri_cycles) / 4.4e9;
#else
		return 0.0;
#endif
	}
	double Now() const {
#if defined(__APPLE__)
		if (cores_ > 0) return Cycles() - ((pool_ != nullptr) ? pool_->Shared() * (1.0 - 1.0 / double(cores_)) : 0.0);
#endif
		return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}
	int cores_ = std::getenv("BARSIM_SCALE_CYCLES") != nullptr ? std::atoi(std::getenv("BARSIM_SCALE_CYCLES")) : 0;
	WorkerPool* pool_ = nullptr;
	struct Slot { int id; int back; };
	static double At(std::vector<double> all, double q) {
		std::sort(all.begin(), all.end());
		return 1000.0 * all[size_t(q * double(all.size() - 1))];
	}
	bool Fighting() const { return mode_ == "fight" || mode_ == "battle"; }
	int Ordered() const { return (count_ + 199) / 200 + 60; }
	int From() const { return Ordered() + warmup_; }

	void SystemDone(size_t system) {
		const double now = Now();
		sums_[system] += now - last_;
		last_ = now;
		if (pool_ != nullptr) { shares_[system] += pool_->Shared() - lastShared_; lastShared_ = pool_->Shared(); }
	}

	// Where slot `i` stands. Two blocks of 120 a file, or (march) one.
	// Who comes after whom has nothing to do with who stands next to whom, as in a match:
	// every frame updates a fifteenth of the units slowly, in the order they were made.
	int PlaceOf(int i) const {
		const int of = (mode_ == "march") ? count_ : std::max(1, count_ / 2);
		int step = 2399;
		while (std::gcd(step, of) != 1) ++step;
		return int(int64_t((mode_ == "march") ? i : i / 2) * step % of);
	}
	void Spot(const Sim& sim, int i, int& team, float& x, float& z) const {
		const float wide = float(sim.GetMap().mapx * 8), deep = float(sim.GetMap().mapy * 8);
		team = (mode_ == "march") ? 0 : i % 2;
		const int place = PlaceOf(i);
		constexpr int FILE = 120;
		const float back = float(place / FILE);
		z = deep * 0.5f + (float(place % FILE) - 59.5f) * 45.0f;
		if (mode_ == "march") { x = wide * 0.47f - back * 44.0f; return; }
		const float gap = (mode_ == "idle") ? 1400.0f : 350.0f;
		x = wide * 0.5f + (team == 0 ? -1.0f : 1.0f) * (gap + back * 44.0f);
	}

	void Place(Sim& sim, int i) {
		int team;
		float x, z;
		Spot(sim, i, team, x, z);
		const int place = PlaceOf(i);
		slots_[size_t(i)].id = sim.CreateUnit(defs_[size_t((place / 4 + place / 20) % int(defs_.size()))], team, x, z, int16_t(team == 0 ? 16384 : -16384));
	}

	void Order(Sim& sim, int i) {
		if (mode_ == "idle" || slots_[size_t(i)].id < 0) return;
		if (mode_ == "battle" && PlaceOf(i) >= count_ / 8) return;
		int team;
		float x, z;
		Spot(sim, i, team, x, z);
		const float wide = float(sim.GetMap().mapx * 8);
		x = (mode_ == "march") ? x + wide * 0.5f : wide - x;
		if (mode_ == "orders" && (frame_ / 30) % 2 == 0) x = std::clamp(wide - x + (team == 0 ? -800.0f : 800.0f), 100.0f, wide - 100.0f);
		Command c = Command::Move(x, sim.GetMap().HeightReal(x, z), z);
		if (Fighting()) c.id = CMD_FIGHT;
		sim.GiveOrder(slots_[size_t(i)].id, c);
	}

	int count_ = 0, frames_ = 600, warmup_ = 300, frame_ = 0;
	std::string mode_;
	std::vector<int> defs_;
	std::vector<Slot> slots_;
	double madeSeconds_ = 0.0, orderFrame_ = 0.0, projectiles_ = 0.0, alive_ = 0.0, deaths_ = 0.0;
	double begun_ = 0.0, last_ = 0.0;
	double lastShared_ = 0.0;
	std::array<double, Sim::SYSTEM_COUNT> shares_{}, sharesFrom_{};   // of each system, what is shared out (in one thread's time)
	std::array<double, Sim::SYSTEM_COUNT> sums_{};
	std::array<std::vector<double>, Sim::SYSTEM_COUNT> systems_;
	std::vector<double> steps_;
};

}  // namespace barsim
