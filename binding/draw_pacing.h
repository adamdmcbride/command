#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace adaptive {
// A fixed tick cap can still alternate long and short draw intervals when
// every other tick runs simulation. Spend part of the existing idle time
// before rendering, leaving room for the remaining CPU and GPU work.
struct DrawPacing {
	uint64_t owner = 0;
	uint32_t offset = 0;
	std::array<uint32_t, 60> work{};
	unsigned count = 0;

	uint32_t delay(uint64_t match, uint64_t elapsed_us, double budget_ms, double draw_ms, double gpu_ms, double whole_ms) {
		if (owner != match || !match || elapsed_us > 100000) {
			owner = match;
			offset = count = 0;
			return 0;
		}
		if (!(budget_ms > 16 && budget_ms < 17 && gpu_ms > 0 && draw_ms >= 0 && whole_ms > 0)) return 0;
		work[count++] = uint32_t(elapsed_us);
		if (count == work.size()) {
			count = 0;
			std::sort(work.begin(), work.end());
			// Nearest-rank p95 plus a small allowance for wakeup jitter.
			offset = std::min(uint32_t(budget_ms * 1000 / 3), work[56] + 250);
		}
		if (whole_ms > 1.25 * budget_ms || elapsed_us >= offset) return 0;
		const double slack = budget_ms - draw_ms - gpu_ms - 1;
		if (!(slack > 0)) return 0;
		const auto limit = std::min(offset, uint32_t(1000 * slack));
		return limit > elapsed_us + 100 ? uint32_t(limit - elapsed_us) : 0;
	}
};
} // namespace adaptive
