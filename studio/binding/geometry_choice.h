#pragma once
#include "steady.h"
#include <array>
#include <cmath>
#include <cstdint>

namespace adaptive {
// Compare two ways to draw exactly the same view. The renderer decides
// whether the current attachments and hardware allow both layouts.
struct PassChoice {
	// RenderingDevice::StudioTask order is part of the player/kit ABI.
	enum class Task { Geometry, Lighting, Depth, Post, Transfer, MetalCopy,
		ShadowOrder, ReflectionHistory, FogTransfer, FogMetal, Trace, Integrate, Atlas, NativeShadow, SsilGather, SsaoGather, Sky, Count };
	Task task = Task::Geometry;
	uint64_t epoch = 0;
	int comparisons = 0;
	int budget_stops = 0;
	int encoded = 0;
	double baseline_ms = 0, alternate_ms = 0;
	double baseline_frame_ms = 0, alternate_frame_ms = 0;
	const char *reason = "waiting";

	bool measuring() const { return phase >= 0; }
	bool alternate() const { return measuring() ? (phase == 1 || phase == 2) : selected; }
	bool active() const { return measuring() || selected; }
	bool settled() const { return !measuring() && baseline_ms > 0 && alternate_ms > 0; }
	static bool spike(const Steady::Frame &frame, double budget) {
		return std::max({ frame.whole, frame.cpu, frame.gpu }) > 1.5 * budget;
	}
	void pause(double at) {
		if (measuring()) reset(at);
		next = std::max(next, at + 3);
	}

	void reset(double at) {
		selected = false;
		retrying = confirming = false;
		phase = -1;
		baseline_ms = alternate_ms = 0;
		baseline_frame_ms = alternate_frame_ms = 0;
		reason = "waiting";
		next = at + 3;
	}

	void observe(Steady::Frame frame, double budget, double sample, bool allowed, bool may_start = true, bool throughput = false) {
		const double at = frame.at;
		const double limit = throughput ? 500 : 250;
		const bool ready = frame.whole > 0 && frame.whole < limit && frame.cpu > 0 && std::isfinite(frame.cpu) &&
				frame.gpu > 0 && std::isfinite(frame.gpu) && frame.game_cpu_during_compile < 0;
		const bool late = frame.whole > 1.1 * budget || std::max(frame.gpu, frame.cpu) > budget;
		observe_cost(at, frame.whole, budget, sample, allowed, may_start, throughput, ready, late, spike(frame, budget), false);
	}

	// Queue submission is measured on the host. There is no pass GPU clock
	// in an uninstrumented client. Guard the trial with real present intervals.
	void observe_submission(double at, double interval, double submit) {
		constexpr double budget = 50;
		const bool valid = interval > 0 && interval < 500 && submit > 0 && submit <= interval;
		observe_cost(at, interval, budget, submit, valid, true, true, valid,
				interval > budget, interval > 1.5 * budget, true);
	}

private:
	void observe_cost(double at, double whole, double budget, double sample, bool allowed, bool may_start,
			bool throughput, bool ready, bool late, bool stalled, bool submission) {
		const double limit = throughput ? 500 : 250;
		if (!allowed || (!throughput && budget > 50)) {
			if (active() || settled()) reset(at);
			return;
		}
		if (active() && sample < 0) {
			reset(at);
			next = at + 10;
			reason = "ineligible";
			return;
		}
		if (!measuring() && at < next) return;
		if (!measuring()) {
			if (!may_start || !ready || late) return;
			selected = false;
			baseline_ms = alternate_ms = 0;
			baseline_frame_ms = alternate_frame_ms = 0;
			reason = "comparing";
			started = at;
			misses = 0;
			advance();
			return;
		}
		misses = late ? misses + 1 : 0;
		// At 20-30 FPS allow 44 tagged samples plus query latency.
		const double deadline = std::max(2.0, 72 * budget / 1000);
		const bool over_budget = misses >= 2 || stalled;
		if (over_budget || whole >= limit || at - started > deadline) {
			const bool repeated = retrying;
			reset(at);
			if (over_budget) ++budget_stops;
			// One quick retry for a cold pipeline. If even a warm
			// comparison stalls, leave this view alone for a minute.
			retrying = true;
			next = at + (repeated ? 60 : 10);
			reason = over_budget ? "frame_budget" : "interrupted";
			return;
		}
		if (!ready || !(sample > 0 && sample < limit)) return;
		if (++count <= 2) return; // discard the first two tagged results after a switch
		values[count - 3] = sample;
		intervals[count - 3] = whole;
		if (count < int(values.size()) + 2) return;
		results[phase] = cost(values);
		draws[phase] = cost(intervals);
		if (phase < 3) {
			advance();
			return;
		}
		// Try the two paths in both orders. A one-way change in scene cost
		// cannot by itself win both pairs. Keep the default on noise.
		baseline_ms = (results[0].middle + results[3].middle) / 2;
		alternate_ms = (results[1].middle + results[2].middle) / 2;
		baseline_frame_ms = (draws[0].middle + draws[3].middle) / 2;
		alternate_frame_ms = (draws[1].middle + draws[2].middle) / 2;
		const bool ordering = task == Task::ShadowOrder;
		const auto &principal = ordering ? draws : results;
		const auto &guard = ordering ? results : draws;
		const double minimum = submission ? 0.0015 : 0.1;
		selected = wins(principal[1], principal[0], minimum) && wins(principal[2], principal[3], minimum);
		// A depth load/store, sky pass or gather is a fraction of the viewport.
		// Accept a smaller gain if both clocks and both orders
		// independently agree and even the slowest frame does not regress.
		const bool layout = task == Task::Atlas || task == Task::SsilGather || task == Task::SsaoGather || task == Task::Sky;
		const bool native = task == Task::NativeShadow || task == Task::Trace || task == Task::Integrate ||
				task == Task::ReflectionHistory || task == Task::FogMetal || task == Task::MetalCopy;
		bool confirm_native = false;
		if ((!selected && (layout || native)) || (native && confirming)) {
			const auto consistent = [](Cost candidate, Cost baseline) {
				const double noise = std::max({ 0.05, baseline.middle * 0.005,
						3 * baseline.deviation, 3 * candidate.deviation });
				return baseline.middle - candidate.middle > noise;
			};
			const auto improved = [&](const auto &costs) {
				if (!consistent(costs[1], costs[0]) || !consistent(costs[2], costs[3])) return false;
				if (costs[1].tail <= costs[0].tail && costs[2].tail <= costs[3].tail) return true;
				// Only a fresh sky confirmation can compare the worst frames
				// across both orders together. Still veto either pair regressing.
				return confirming && task == Task::Sky &&
						!regresses(costs[1], costs[0]) && !regresses(costs[2], costs[3]) &&
						std::max(costs[1].tail, costs[2].tail) <= std::max(costs[0].tail, costs[3].tail);
			};
			// Small native wins must repeat in a fresh comparison on both clocks,
			// even if the second trial alone would clear the usual 5% threshold.
			const bool repeatable = improved(results) && improved(draws);
			confirm_native = native && !confirming && repeatable;
			selected = repeatable && !confirm_native;
		}
		// A handoff may move work to the CPU or add queue waits. Reject a
		// faster shader if delivered frames regress outside measurement noise.
		const bool slower = regresses(guard[1], guard[0]) || regresses(guard[2], guard[3]);
		const bool veto = selected && slower;
		if (veto) selected = false;
		++comparisons;
		// One extra independent comparison for a small layout saving obscured
		// by jitter. Never retry a reversal or a regression. Hold dependent
		// trials until the fresh windows pass the same test or fail closed.
		if (confirm_native || (!selected && !confirming && !veto && (task == Task::Sky || task == Task::Atlas))) {
			const auto promising = [](const auto &costs) {
				return costs[1].middle < costs[0].middle && costs[2].middle < costs[3].middle &&
						costs[0].middle + costs[3].middle - costs[1].middle - costs[2].middle > 0.1 &&
						!regresses(costs[1], costs[0]) && !regresses(costs[2], costs[3]);
			};
			if (promising(results) && promising(draws)) {
				confirming = true;
				reason = "confirming";
				started = at;
				phase = -1;
				advance();
				return;
			}
		}
		retrying = confirming = false;
		switch (task) {
			case Task::Lighting: reason = selected ? "faster_lists" : "keep_clusters"; break;
			case Task::Depth: reason = selected ? "faster_combined" : "keep_prepass"; break;
			case Task::Post: reason = selected ? "faster_separate" : "keep_subpass"; break;
			case Task::Transfer: reason = selected ? "faster_transfer" : "keep_shader"; break;
			case Task::MetalCopy: reason = selected ? "faster_metal_copy" : "keep_vulkan"; break;
			case Task::ShadowOrder: reason = selected ? "faster_cached_order" : "keep_sort"; break;
			case Task::ReflectionHistory: reason = selected ? "faster_metal_history" : "keep_shader"; break;
			case Task::FogTransfer: reason = selected ? "faster_volume_transfer" : "keep_shader"; break;
			case Task::FogMetal: reason = selected ? "faster_metal_volume" : "keep_vulkan"; break;
			case Task::Trace: reason = selected ? "faster_metal_trace" : "keep_vulkan"; break;
			case Task::Integrate: reason = selected ? "faster_metal_integration" : "keep_vulkan"; break;
			case Task::NativeShadow: reason = selected ? "faster_native_shadow" : "keep_vulkan"; break;
			case Task::Sky: reason = selected ? "faster_grouped_sky" : "keep_separate"; break;
			case Task::SsilGather:
			case Task::SsaoGather: reason = selected ? "faster_fixed_gather" : "keep_generic"; break;
			case Task::Atlas: reason = selected ? "faster_single_pass" : "keep_cascades"; break;
			default: reason = selected ? "faster_split" : "keep_tile"; break;
		}
		if (submission) reason = selected ? "fused" : "split";
		if (veto) reason = ordering ? "gpu_regression" : "frame_regression";
		phase = -1;
		++epoch;
		next = at + 60;
	}

	struct Cost { double middle, tail, deviation; };
	std::array<Cost, 4> results{}, draws{};
	std::array<double, 9> values{}, intervals{};
	double next = 0, started = 0;
	int phase = -1, count = 0, misses = 0;
	bool selected = false, retrying = false, confirming = false;

	void advance() {
		++phase;
		++epoch; // reject delayed results, even between the two split windows
		count = 0;
	}
	static Cost cost(std::array<double, 9> &samples) {
		std::sort(samples.begin(), samples.end());
		const double middle = samples[4], tail = samples.back();
		for (double &v : samples) v = std::abs(v - middle);
		std::sort(samples.begin(), samples.end());
		return { middle, tail, samples[4] };
	}
	static bool regresses(Cost candidate, Cost baseline) {
		const double noise = std::max({ 0.1, baseline.middle * .03, baseline.deviation * 2 });
		return candidate.middle > baseline.middle + noise || candidate.tail > baseline.tail + 2 * noise;
	}
	static bool wins(Cost candidate, Cost baseline, double minimum) {
		const double margin = std::max({ minimum, baseline.middle * 0.05, 2 * baseline.deviation, 2 * candidate.deviation });
		return baseline.middle - candidate.middle > margin && candidate.tail <= baseline.tail;
	}
};
} // namespace adaptive
