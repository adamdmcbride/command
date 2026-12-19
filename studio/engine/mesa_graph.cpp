// The Mesa WSI owns one choice per swapchain. Only the externally
// synchronized KosmicKrisp queue may drive it. No client callback is needed.
#include "../binding/geometry_choice.h"
#include "mesa_present.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

extern "C" const char *command_present_source() {
	return command_present_shader;
}

namespace {
struct Presentation {
	uint32_t width, height;
	int mode;
	bool trace;
	adaptive::PassChoice choice{};
	int64_t previous = 0, first = 0;
	uint64_t presents = 0, trials = 0, fused = 0, failed = 0;
	bool eligible = false;

	// Only the present queue owns the trial. Acquisition may be concurrent
	// and receives an immutable ticket for the specific image it encodes.
	adaptive::PassChoice copy{};
	std::atomic<uint64_t> request{0};
	uint64_t generation = 0, recorded = 0, metal = 0, declined = 0;
	int64_t cost = 0;
	bool native = false;
	int frames = 0;
	double elapsed = 0, encoding = 0;

	void clear_window() {
		frames = 0;
		elapsed = encoding = 0;
	}

	void publish() {
		request.store((++generation << 1) | uint64_t(copy.alternate()), std::memory_order_relaxed);
	}

	void withdraw(double now) {
		clear_window();
		request.store(0, std::memory_order_relaxed);
		if (copy.active() || copy.settled()) copy.reset(now);
	}

	void observe_copy(double now, int64_t interval_ns) {
		const auto current = request.load(std::memory_order_relaxed);
		if (!choice.settled()) {
			if (current) withdraw(now);
			return;
		}
		if (!current) {
			publish();
			return;
		}
		if (!recorded) {
			clear_window();
			if (copy.active() || copy.settled()) withdraw(now);
			return;
		}
		if (recorded != current) {
			clear_window();
			return;
		}
		if (native != copy.alternate()) {
			++declined;
			withdraw(now);
			return;
		}
		// Queueing can produce a burst followed by a wait. Compare the
		// cost per frame across four consecutive matching presentations.
		// Never let a group mask a missed 60 Hz deadline during a trial.
		constexpr int64_t deadline_ns = (1000000000LL + 59) / 60;
		if (interval_ns > deadline_ns || cost <= 0) {
			clear_window();
			if (copy.measuring()) withdraw(now);
			return;
		}
		elapsed += double(interval_ns) * 1e-6;
		encoding += double(cost) * 1e-6;
		if (++frames < 4) return;
		const auto before = copy.epoch;
		const auto prior = copy.comparisons;
		const bool measuring = copy.measuring();
		copy.observe_submission(now, elapsed / frames, encoding / frames);
		clear_window();
		if (measuring != copy.measuring() || copy.epoch != before ||
				native != copy.alternate()) publish();
		if (trace && prior != copy.comparisons) {
			std::fprintf(stderr, "COMMAND_MESA_COPY width=%u height=%u mode=%d metal=%llu "
					"meta_us=%.3f metal_us=%.3f meta_frame_ms=%.4f metal_frame_ms=%.4f provider=%s\n",
					width, height, mode, (unsigned long long)metal, copy.baseline_ms * 1000,
					copy.alternate_ms * 1000, copy.baseline_frame_ms, copy.alternate_frame_ms,
					copy.alternate() ? "metal" : "mesa");
		}
	}
};
}

extern "C" void *command_graph_create(uint32_t width, uint32_t height, int mode) {
	const char *enabled = std::getenv("COMMAND_MESA_GRAPH");
	if (enabled && std::strcmp(enabled, "0") == 0) return nullptr;
	const char *trace = std::getenv("COMMAND_MESA_TRACE");
	return new (std::nothrow) Presentation{width, height, mode, trace && std::strcmp(trace, "1") == 0};
}

extern "C" uint64_t command_graph_copy_ticket(void *state) {
	return static_cast<Presentation *>(state)->request.load(std::memory_order_relaxed);
}

extern "C" void command_graph_copy_record(void *state, uint64_t ticket, int64_t cost, bool native) {
	auto &graph = *static_cast<Presentation *>(state);
	graph.recorded = ticket;
	graph.cost = cost;
	graph.native = native;
}

extern "C" void command_graph_interrupt(void *state, int64_t now) {
	auto &graph = *static_cast<Presentation *>(state);
	graph.first = graph.previous = 0;
	graph.eligible = false;
	graph.withdraw(double(now) * 1e-9);
	graph.choice.reset(double(now) * 1e-9);
}

extern "C" bool command_graph_begin(void *state, bool eligible) {
	auto &graph = *static_cast<Presentation *>(state);
	graph.eligible = eligible;
	graph.recorded = 0;
	return eligible && graph.choice.alternate();
}

extern "C" void command_graph_end(void *state, int64_t begin, int64_t end, bool success) {
	auto &graph = *static_cast<Presentation *>(state);
	const double now = double(end) * 1e-9;
	if (!success) ++graph.failed;
	else ++graph.presents;
	if (!success || !graph.eligible || begin <= 0 || end <= begin || begin < graph.previous) {
		graph.first = graph.previous = 0;
		graph.withdraw(now);
		if (graph.choice.active() || graph.choice.settled()) graph.choice.reset(now);
		return;
	}
	++graph.trials;
	if (graph.recorded && graph.native) ++graph.metal;
	if (graph.choice.alternate()) ++graph.fused;
	// Keep the cold swapchain and initial pipeline creation out of both
	// windows, even for a fast client that submits dozens of frames at once.
	if (!graph.first) graph.first = end;
	if (graph.previous && end - graph.first >= 250000000) {
		const int prior = graph.choice.comparisons;
		const double interval = double(end - graph.previous) * 1e-6;
		if (interval >= 500) {
			graph.first = end;
			graph.choice.reset(now);
		} else graph.choice.observe_submission(now, interval, double(end - begin) * 1e-6);
		graph.observe_copy(now, end - graph.previous);
		// A client can exit without destroying its swapchain.
		if (graph.trace && prior != graph.choice.comparisons) {
			std::fprintf(stderr, "COMMAND_MESA_CHOICE width=%u height=%u mode=%d eligible=%llu "
					"fused=%llu decision=%s\n", graph.width, graph.height, graph.mode,
					(unsigned long long)graph.trials, (unsigned long long)graph.fused, graph.choice.reason);
		}
	}
	graph.previous = end;
}

extern "C" void command_graph_destroy(void *state) {
	auto *graph = static_cast<Presentation *>(state);
	if (graph && graph->trace) {
		const auto &choice = graph->choice;
		std::fprintf(stderr, "COMMAND_MESA_SUMMARY width=%u height=%u mode=%d presents=%llu eligible=%llu "
				"fused=%llu failed=%llu comparisons=%d split_us=%.3f fused_us=%.3f "
				"split_frame_ms=%.4f fused_frame_ms=%.4f decision=%s metal=%llu declined=%llu provider=%s\n",
				graph->width, graph->height, graph->mode, (unsigned long long)graph->presents,
				(unsigned long long)graph->trials, (unsigned long long)graph->fused, (unsigned long long)graph->failed,
				choice.comparisons, choice.baseline_ms * 1000, choice.alternate_ms * 1000,
				choice.baseline_frame_ms, choice.alternate_frame_ms, choice.reason,
				(unsigned long long)graph->metal, (unsigned long long)graph->declined,
				graph->copy.settled() && graph->copy.alternate() ? "metal" : "mesa");
	}
	delete graph;
}
