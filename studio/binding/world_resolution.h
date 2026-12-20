#pragma once
#include <algorithm>
#include <cmath>
#include <string_view>

namespace world_resolution {
enum class Floor { Standard, Low };

// World only. Keep the aspect ratio and never enlarge an undersized output.
inline float floor_scale(int width, int height, Floor floor = Floor::Standard) {
	const int min_width = floor == Floor::Low ? 960 : 1280;
	const int min_height = floor == Floor::Low ? 540 : 720;
	if (width <= min_width || height <= 720) {
		return 1.0f;
	}
	float factor = std::max(float(min_width) / width, float(min_height) / height);
	// The viewport stores a float and truncates the product to integer pixels.
	if (int(width * factor) < min_width || int(height * factor) < min_height) {
		factor = std::nextafter(factor, 1.0f);
	}
	return factor;
}

inline float bounded(int width, int height, float requested, Floor floor = Floor::Standard) {
	return std::max(floor_scale(width, height, floor), requested);
}

// A fixed Pi run delegates the actual scale to the game's main viewport slot.
// Do not infer ownership from the renderer alone or treat a missing pin as 1.
inline bool pi_route(bool vulkan, std::string_view level) {
	return vulkan && (level == "pi" || level == "pi4" || level == "pi5");
}

inline Floor floor_for(bool vulkan, std::string_view tier) {
	return tier == "low" || pi_route(vulkan, tier) ? Floor::Low : Floor::Standard;
}

inline bool fixed_run(bool pi, double pin, bool hdr) {
	return pi && !hdr && pin > 0 && pin <= 1;
}

inline bool hold_rate(bool pi, bool fixed, std::string_view target) {
	return pi && (fixed || target == "60");
}

template <typename Governor>
inline void rates(Governor &keeper, double screen, int own, bool hold) {
	keeper.rates.clear();
	keeper.rate = 0;
	keeper.most_looks = 0;
	if (own > 0 || hold) {
		// Budget only. Never write a player's cap, or synthesize 60 FPS.
		keeper.rates.push_back(1000.0 / std::min(screen, own > 0 ? double(own) : 60.0));
		return;
	}
	for (int part = 1; part == 1 || screen / part >= 29; part++) {
		const double rate = screen / part;
		keeper.rates.push_back(1000 / rate);
		if (rate >= 50) {
			keeper.most_looks = part - 1;
		}
	}
}

// The controller records its own writes. A different cap came from the game
// or its player, including a return to automatic (zero) after a manual limit.
template <class Governor>
inline void sync_cap(Governor &keeper, int &observed, int current, double screen, bool hold, double at) {
	if (current != observed) {
		observed = current;
		rates(keeper, screen, current, hold);
		keeper.forget(at);
	}
}
} // namespace world_resolution
