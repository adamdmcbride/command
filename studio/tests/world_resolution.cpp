// c++ -std=c++20 -O2 tests/world_resolution.cpp -o /tmp/world-resolution && /tmp/world-resolution
#include "../binding/steady.h"
#include "../binding/world_resolution.h"

#include <cassert>
#include <cstdio>
#include <limits>

namespace {
using namespace world_resolution;
void late_frames(double hz, int manual, bool hold, int expected) {
	Steady governor;
	rates(governor, hz, manual, hold);
	for (int i = 0; i < 11; ++i) {
		Steady::Step step;
		step.kind = i;
		governor.steps.push_back(step);
	}
	// Consistent misses with no measured GPU time, as on Pi. Check every decision.
	int cap = manual;
	for (int i = 0; i < 900; ++i) {
		if (governor.frame({ 10 + i * 0.04, 40, 3, 0 }) && governor.rates.size() > 1) {
			cap = governor.rate ? int(std::round(1000 / governor.rates[governor.rate])) : 0;
		}
		if (manual || hold) {
			assert(cap == manual && governor.rate == 0);
		}
	}
	std::printf("screen %.0f manual %d hold %d final_cap %d\n", hz, manual, hold, cap);
	assert(cap == expected);
}
} // namespace

int main() {
	using namespace world_resolution;
	for (int width = 1; width <= 8192; ++width) {
		for (int height : { 0, 719, 720, 721, 800, 900, 1001, 1080, 1200, 1440, 1600, 2160, 4320 }) {
			for (float requested : { 0.2f, 0.5f, 0.59f, 0.67f, 0.77f, 0.85f, 1.0f }) {
				const float scale = bounded(width, height, requested);
				const float low = bounded(width, height, requested, Floor::Low);
				assert(low >= requested && low <= scale);
				if (width <= 960 || height <= 720) {
					assert(low == 1);
				} else {
					assert(int(width * low) >= 960 && int(height * low) >= 540);
				}
				assert(scale >= requested && scale <= 1);
				if (width < 1280 || height < 720) {
					assert(scale == 1);
				} else {
					assert(int(width * scale) >= 1280 && int(height * scale) >= 720);
				}
			}
		}
	}
	assert(bounded(1920, 1080, 0.5f) == 2.0f / 3.0f);
	assert(bounded(1920, 1080, 0.5f, Floor::Low) == 0.5f);
	assert(bounded(1280, 1080, 0.5f, Floor::Low) == 0.75f);
	assert(floor_for(true, "low") == Floor::Low && floor_for(false, "low") == Floor::Low);
	assert(floor_for(true, "medium") == Floor::Standard && floor_for(true, "") == Floor::Standard);
	assert(bounded(1920, 1080, 0.85f) == 0.85f);
	assert(bounded(3840, 2160, 0.5f) == 0.5f);
	assert(bounded(2560, 720, 0.5f) == 1.0f);
	for (const char *level : { "pi", "pi4", "pi5" }) {
		assert(pi_route(true, level) && !pi_route(false, level));
		assert(floor_for(true, level) == Floor::Low && floor_for(false, level) == Floor::Standard);
	}
	assert(!pi_route(true, "") && !pi_route(true, "high"));
	for (double scale : { -1., 0., 1.1, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN() }) {
		assert(!fixed_run(true, scale, false));
	}
	assert(!fixed_run(false, 1, false) && !fixed_run(true, 1, true));
	assert(fixed_run(true, 1, false) && fixed_run(true, 2. / 3., false));
	assert(hold_rate(true, true, "") && hold_rate(true, false, "60"));
	assert(!hold_rate(false, false, "60") && !hold_rate(true, false, "") && !hold_rate(true, false, "30"));
	for (bool hold : { false, true }) {
		Steady keeper;
		int observed = 45;
		rates(keeper, 120, observed, hold);
		for (int cap : { 45, 30, 0, 45, 0 }) {
			sync_cap(keeper, observed, cap, 120, hold, 10);
			assert(observed == cap && keeper.rate == 0);
			assert(keeper.rates.size() == (cap || hold ? 1 : 4));
			assert(keeper.rates[0] == 1000.0 / (cap ? cap : hold ? 60 : 120));
		}
		if (!hold) {
			keeper.rate = 1;
			observed = 60; // controller's own write
			sync_cap(keeper, observed, 60, 120, false, 11);
			assert(keeper.rate == 1 && keeper.rates.size() == 4);
			sync_cap(keeper, observed, 30, 120, false, 12);
			assert(keeper.rate == 0 && keeper.rates.size() == 1);
		}
	}
	late_frames(60, 0, false, 30);
	late_frames(60, 0, true, 0);
	late_frames(120, 0, true, 0);
	late_frames(60, 30, true, 30);
	late_frames(60, 30, false, 30);
	late_frames(120, 75, true, 75);
}
