// Standalone line-of-sight comparison. Build with core/src/los_map.cpp and the simulation FP flags.
#include "barsim/los_handler.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

namespace {
using namespace barsim;
constexpr int width = 257, height = 193;

void Measure(bool edge, bool rough) {
	std::vector<float> ground(width * height);
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			if (rough) ground[y * width + x] = float((x * 31 + y * 13 + (x ^ y) * 89) % 173 - 10);
		}
	}
	CLosMap map;
	map.Init(width, height, width, height, &ground, &ground);
	std::vector<SLosInstance> sensors(192);
	for (int i = 0; auto& s : sensors) {
		s.radius = std::array{7, 15, 23, 32, 47, 64}[i % 6];
		s.basePosX = edge ? (i * 7 % 39 - 12) : (64 + i * 73 % (width - 128));
		s.basePosY = edge ? (i * 43 % (height + 20) - 10) : (64 + i * 29 % (height - 128));
		s.baseHeight = 180.0f;
		++i;
	}

	std::array<long long, 11> samples{};
	uint64_t expected = 0;
	for (int round = -1; round < int(samples.size()); ++round) {
		for (auto& s : sensors) s.squares.clear();
		const auto start = std::chrono::steady_clock::now();
		for (auto& s : sensors) {
			map.PrepareRaycast(s);
			map.AddRaycast(s, 1);
		}
		const auto elapsed = std::chrono::steady_clock::now() - start;
		if (round >= 0) samples[round] = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();

		uint64_t trace = 0;
		const auto record = [&](uint64_t word) { trace = (trace ^ word) * 1099511628211ULL; };
		for (const auto& s : sensors) {
			record(s.squares.size());
			for (const auto& run : s.squares) {
				record(run.start);
				record(run.length);
			}
		}
		for (auto count : map.GetLosMap()) record(count);
		if (round == -1) expected = trace;
		if (trace != expected) std::abort();
		for (const auto& s : sensors) map.AddRaycast(s, -1);
		for (auto count : map.GetLosMap()) if (count != 0) std::abort();
	}
	std::sort(samples.begin(), samples.end());
	std::printf("stage=%s-%s median_ns=%lld max_ns=%lld trace=%016llx\n", edge ? "edge" : "center",
		rough ? "rough" : "flat", samples[5], samples[10], static_cast<unsigned long long>(expected));
}

// Compare exact spans for clipping, rounding close to the initial horizon, and observers below ground.
uint64_t Check() {
	uint64_t trace = 0;
	for (int kind = 0; kind < 4; ++kind) {
		const int w = kind == 3 ? 1 : 71, h = 53;
		std::vector<float> ground(w * h);
		for (int i = 0; i < w * h; ++i)
			ground[i] = kind == 0 ? 3.0f : kind == 1 ? -2.0f : float((i * 11 ^ (i >> 4)) % 113) - 25.0f;
		CLosMap map;
		map.Init(w, h, w, h, &ground, &ground);
		for (int radius : {0, 1, 2, 3, 5, 8, 13, 19, 25, 33, 64}) {
			for (int x : {-4, 0, 1, w / 2, w - 1, w + 4}) {
				for (int y : {-1, 0, h / 2, h - 1, h + 1}) {
					for (float altitude : {-3.0f, 3.0f, 4.0f, 7.99f, 8.0f, 8.01f, 125.0f, 1e8f}) {
						SLosInstance s;
						s.radius = radius;
						s.basePosX = x;
						s.basePosY = y;
						s.baseHeight = altitude;
						map.PrepareRaycast(s);
						trace = trace * 1099511628211ULL + s.squares.size();
						for (const auto& run : s.squares) {
							if (run.start < 0 || run.start + run.length > ground.size()) std::abort();
							trace = trace * 1099511628211ULL + run.start;
							trace = trace * 1099511628211ULL + run.length;
						}
					}
				}
			}
		}
	}
	// Recorded from the original raycaster at 98d454a24.
	if (trace != 0x435726cf407038f4ULL) std::abort();
	return trace;
}
} // namespace

int main(int argc, char** argv) {
	if (argc == 2 && std::string_view(argv[1]) == "--check") {
		std::printf("sight=%016llx\n", static_cast<unsigned long long>(Check()));
		return 0;
	}
	if (argc == 2 && std::string_view(argv[1]) == "--parallel") {
		std::array<uint64_t, 4> traces{};
		{
			std::vector<std::jthread> workers;
			for (auto& trace : traces) workers.emplace_back([&trace] { trace = Check(); });
		}
		for (auto trace : traces) if (trace != traces.front()) std::abort();
		std::printf("sight=%016llx\n", static_cast<unsigned long long>(traces.front()));
		return 0;
	}
	for (bool edge : {false, true})
		for (bool rough : {false, true})
			Measure(edge, rough);
}
